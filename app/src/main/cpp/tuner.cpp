#include "tuner.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <vector>

namespace model110 {
namespace {

constexpr double tau = 6.2831853071795864769;
constexpr double lowWindowHz = 265.0;   // Use 4096-sample high-res FFT across 6E2..2B3 for +3 dB SNR & zero harmonic bleed.
constexpr double subLowWindowHz = 26.0;
constexpr double minDbfs = -120.0;
constexpr std::size_t ringSize = 16384;
constexpr std::size_t spscCapacity = 65536;  // Power of two (~1.36 s @ 48 kHz mono).
constexpr std::size_t shortSize = 1024;
constexpr std::size_t middleSize = 2048;
constexpr std::size_t longSize = 4096;
constexpr std::size_t ultraSize = 8192;
constexpr std::size_t maxHarmonics = 16;

double cents(double hz, double target) {
    return 1200.0 * std::log2(hz / target);
}

double linearToDbfs(double linear) {
    if (linear <= 1e-6) return minDbfs;
    return std::max(minDbfs, 20.0 * std::log10(linear));
}

Pitch tracked(double hz, double target) {
    return {Detection::tracked, target, hz, cents(hz, target)};
}

struct FreezeMask {
    std::array<double, maxPolyStrings> hz{};
    std::size_t count = 0;
};

struct Peak {
    double hz = 0.0;
    double amplitude = 0.0;
    double snr = 1.0;        // Narrowband local prominence (amplitude / harmonic-safe noise floor).
    double coherence = 0.65; // Frame-to-frame phase-advance predictability in [0, 1] (tones ~0.9, noise/bumps <0.4).
};

struct PeakFrame {
    const std::vector<Peak>& peaks;
    double bin;
    double strongest;
    double spectralRms;      // Stationary-whitened clean spectral RMS.
    double rawSpectralRms;   // Pre-whitened raw spectral RMS.
    double highBandRms;      // Clean spectral RMS >= 185 Hz (covers 3G3, 2B3, 1E4 + harmonics).
    double onsetFluxRms;     // Half-wave rectified narrowband positive spectral flux (>= 95 Hz).
    double bgNoiseRatio;     // Broadband background bin RMS / rawSpectralRms in [0, 1].
    double maxSnr;
};

class Spectrum {
public:
    explicit Spectrum(std::size_t size)
        : size_(size), reverse_(size), window_(size), real_(size), imag_(size),
          cosine_(size / 2), sine_(size / 2), amplitude_(size / 2), cleanAmp_(size / 2),
          envAmp_(size / 2, 0.0), floorAmp_(size / 2, 0.0), prevCleanAmp_(size / 2, 0.0),
          prefixCleanAmp_(size / 2 + 1), previousPhase_(size / 2),
          frozenBin_(size / 2, 0) {
        peaks_.reserve(size / 2);
        for (std::size_t i = 0; i < size; ++i) {
            reverse_[i] = (reverse_[i >> 1] >> 1) | ((i & 1) * size / 2);
            window_[i] = 0.5 - 0.5 * std::cos(tau * i / size);
        }
        for (std::size_t i = 0; i < size / 2; ++i) {
            cosine_[i] = std::cos(-tau * i / size);
            sine_[i] = std::sin(-tau * i / size);
        }
    }

    void reset() noexcept {
        previousEnd_ = 0;
        floorSeeded_ = false;
        bootSettleHops_ = 0;
        std::fill(envAmp_.begin(), envAmp_.end(), 0.0);
        std::fill(floorAmp_.begin(), floorAmp_.end(), 0.0);
        std::fill(prevCleanAmp_.begin(), prevCleanAmp_.end(), 0.0);
    }

    bool isFloorSeeded() const noexcept { return floorSeeded_; }
    bool isSettling() const noexcept { return !floorSeeded_ || bootSettleHops_ > 0; }
    std::size_t windowSize() const noexcept { return size_; }
    const std::vector<double>& floorAmp() const noexcept { return floorAmp_; }

    void seedFloorFrom(const Spectrum& other) noexcept {
        if (floorSeeded_ || !other.floorSeeded_) return;
        const std::size_t dstHalf = size_ / 2;
        const std::size_t srcHalf = other.size_ / 2;
        if (dstHalf == 0 || srcHalf == 0) return;
        // Compromise factor between narrowband tone (1.0) and broadband density (sqrt(src/dst)):
        const double scale = std::clamp(std::pow(static_cast<double>(other.size_) / static_cast<double>(size_), 0.35), 0.65, 1.45);
        for (std::size_t k = 0; k < dstHalf; ++k) {
            const double srcPos = static_cast<double>(k) * static_cast<double>(srcHalf) / static_cast<double>(dstHalf);
            const std::size_t idx = std::min(srcHalf - 1, static_cast<std::size_t>(std::lround(srcPos)));
            floorAmp_[k] = other.floorAmp_[idx] * scale;
            envAmp_[k] = floorAmp_[k];
        }
        floorSeeded_ = true;
        bootSettleHops_ = 2;
    }

    PeakFrame analyse(const std::array<float, ringSize>& ring, std::uint64_t end,
                      double rate, std::size_t nominalHop = 0, double lowerHz = 16.0,
                      const FreezeMask& freeze = {}, bool onsetActive = false,
                      NoiseSuppression nsMode = NoiseSuppression::standard,
                      InputProfile inputProfile = InputProfile::mic,
                      double baseGate = 0.0005) {
        const double bin = rate / size_;
        const bool wasContinuous = previousEnd_ != 0 && (end - previousEnd_) <= size_ / 2;
        if (!wasContinuous && nominalHop > 0 && nominalHop <= size_ / 2 && end >= size_ + nominalHop) {
            const std::uint64_t prevEnd = end - nominalHop;
            loadZeroMeanWindow(ring, prevEnd);
            transform();
            for (std::size_t k = 1; k < size_ / 2; ++k) {
                previousPhase_[k] = std::atan2(imag_[k], real_[k]) / tau;
            }
            previousEnd_ = prevEnd;
        }
        loadZeroMeanWindow(ring, end);
        transform();

        const std::size_t half = size_ / 2;
        const double rumbleCutHz = std::clamp(lowerHz * 0.76, 12.0, 46.0);
        const std::size_t rumbleCutBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(rumbleCutHz / bin)));
        const std::size_t highStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(185.0 / bin)));
        const double fluxLowHz = std::clamp(lowerHz * 0.85, 28.0, 95.0);
        const std::size_t fluxStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(fluxLowHz / bin)));
        const std::size_t fluxEndBin = std::min<std::size_t>(half - 1, static_cast<std::size_t>(std::ceil(2800.0 / bin)));

        double rawPowerSum = 0.0;
        double activeAmpSum = 0.0;
        std::size_t activeBinCnt = 0;
        amplitude_[0] = 0.0;
        for (std::size_t k = 1; k < half; ++k) {
            amplitude_[k] = std::hypot(real_[k], imag_[k]) * 4.0 / size_;
            if (k >= 2) {
                rawPowerSum += (amplitude_[k] * amplitude_[k]) / 3.0;
            }
            if (k >= rumbleCutBin) {
                activeAmpSum += amplitude_[k];
                ++activeBinCnt;
            }
        }
        const double rawSpectralRms = std::sqrt(rawPowerSum);
        const double meanAmp = (activeBinCnt > 0) ? (activeAmpSum / static_cast<double>(activeBinCnt)) : 0.0;

        // Estimate broadband background occupancy (distinguishes fan/appliance roar ~0.75 from clean chords/tones <0.08!)
        double bgPowerSum = 0.0;
        double bgAmpSum = 0.0;
        std::size_t bgCnt = 0;
        const double bgCap = meanAmp * 1.85 + 1e-12;
        for (std::size_t k = rumbleCutBin; k < half; ++k) {
            if (amplitude_[k] <= bgCap) {
                bgPowerSum += (amplitude_[k] * amplitude_[k]) / 3.0;
                bgAmpSum += amplitude_[k];
                ++bgCnt;
            }
        }
        const double bgScale = (bgCnt > 0 && activeBinCnt > 0)
            ? (static_cast<double>(activeBinCnt) / static_cast<double>(bgCnt))
            : 1.0;
        const double bgRms = std::sqrt(bgPowerSum * bgScale);
        const double bgMeanAmp = (bgCnt > 0) ? (bgAmpSum / static_cast<double>(bgCnt)) : 0.0;
        const double bgNoiseRatio = (rawSpectralRms > 1e-9)
            ? std::clamp(bgRms / rawSpectralRms, 0.0, 1.0)
            : 0.0;

        // Mark harmonic guard bins around active tracked note(s) so long sustain / wind long-tones never get learned as noise!
        std::fill(frozenBin_.begin(), frozenBin_.end(), 0);
        for (std::size_t v = 0; v < freeze.count; ++v) {
            const double f0 = freeze.hz[v];
            if (f0 <= 0.0) continue;
            for (int h = 1; h <= 12; ++h) {
                const double fh = f0 * static_cast<double>(h);
                if (fh >= rate * 0.48) break;
                const int center = static_cast<int>(std::lround(fh / bin));
                const int tol = std::max(2, static_cast<int>(std::ceil(fh * 0.0095 / bin)));
                const int b0 = std::max(1, center - tol);
                const int b1 = std::min(static_cast<int>(half) - 1, center + tol);
                for (int b = b0; b <= b1; ++b) {
                    frozenBin_[static_cast<std::size_t>(b)] = 1;
                }
            }
        }

        const bool strongMode = (nsMode == NoiseSuppression::strong);
        if (!floorSeeded_) {
            if (bgNoiseRatio >= 0.30) {
                for (std::size_t k = 1; k < half; ++k) {
                    envAmp_[k] = amplitude_[k];
                    floorAmp_[k] = frozenBin_[k] ? bgMeanAmp : (amplitude_[k] * 0.92);
                }
                bootSettleHops_ = 10;
            } else {
                for (std::size_t k = 1; k < half; ++k) {
                    envAmp_[k] = amplitude_[k];
                    floorAmp_[k] = std::min(amplitude_[k], bgMeanAmp);
                }
                bootSettleHops_ = 0;
            }
            floorSeeded_ = true;
        } else {
            const bool ultraCleanSignal = (bgNoiseRatio < 0.18);
            const bool settling = (bootSettleHops_ > 0 && !onsetActive && freeze.count == 0);
            const double baseAlphaUp = settling ? 0.20 : (strongMode ? 0.046 : 0.026);
            const double alphaDown = settling ? 0.16 : 0.042;  // Balanced with alphaUp so Rayleigh dips never erode mean floor!
            if (settling) --bootSettleHops_;

            for (std::size_t k = 1; k < half; ++k) {
                const double a = amplitude_[k];
                const double prevEnv = envAmp_[k];
                envAmp_[k] = prevEnv * 0.70 + a * 0.30;
                const double targetEnv = envAmp_[k];
                const double localRef = (k > 6 && k + 6 < half)
                    ? std::min(floorAmp_[k - 6], floorAmp_[k + 6])
                    : bgMeanAmp;
                // Do not absorb actively swelling narrowband musical entrances (flute/bowed fade-in)!
                const bool swellingEntrance = (!settling && targetEnv > prevEnv * 1.035 && targetEnv > localRef * 2.2);
                if (!frozenBin_[k]) {
                    if (targetEnv < floorAmp_[k]) {
                        floorAmp_[k] += alphaDown * (targetEnv - floorAmp_[k]);
                    } else if (!onsetActive && !swellingEntrance) {
                        const double effAlpha = (ultraCleanSignal && a > bgMeanAmp * 6.0) ? 0.005 : baseAlphaUp;
                        floorAmp_[k] += effAlpha * (targetEnv - floorAmp_[k]);
                    }
                }
            }
        }

        // Adaptive noise-floor scaling:
        // - Full stationary whitening (1.50x / 1.80x) in noisy rooms (fan/AC/dehumidifier)
        // - Smooth auto-bypass (~0.06x) in quiet rooms or clean piezo/pickup direct input so long 10s+ sustain is never eroded!
        double floorPowerSum = 0.0;
        for (std::size_t k = rumbleCutBin; k < half; ++k) {
            floorPowerSum += (floorAmp_[k] * floorAmp_[k]) / 3.0;
        }
        const double floorRms = std::sqrt(floorPowerSum);
        const double quietScale = std::clamp((floorRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.65), 0.06, 1.0);
        const double broadbandScale = (inputProfile == InputProfile::pickup)
            ? (strongMode ? std::min(0.38, quietScale) : 0.06)
            : quietScale;
        const double fullBeta = strongMode ? 1.80 : 1.50;
        double strongest = 0.0;
        double cleanPowerSum = 0.0;
        double highPowerSum = 0.0;
        double fluxPowerSum = 0.0;
        cleanAmp_[0] = 0.0;
        prefixCleanAmp_[0] = 0.0;

        for (std::size_t k = 1; k < half; ++k) {
            const double nbFloor = std::max({
                floorAmp_[k],
                (k > 1) ? floorAmp_[k - 1] * 0.78 : 0.0,
                (k + 1 < half) ? floorAmp_[k + 1] * 0.78 : 0.0
            });
            const double localRef = (k > 6 && k + 6 < half)
                ? std::min(floorAmp_[k - 6], floorAmp_[k + 6])
                : bgMeanAmp;
            const bool isStationarySpur = (!frozenBin_[k] && nbFloor > std::max(1e-12, localRef) * 2.10 && floorRms > baseGate * 0.25);
            const double effScale = (inputProfile == InputProfile::pickup && isStationarySpur)
                ? 1.0
                : broadbandScale;
            const double sub = (fullBeta * effScale) * nbFloor;
            const double c = std::max(0.0, amplitude_[k] - sub);
            cleanAmp_[k] = c;
            prefixCleanAmp_[k] = prefixCleanAmp_[k - 1] + c;
            if (k >= 2) {
                strongest = std::max(strongest, c);
                const double p = (c * c) / 3.0;
                cleanPowerSum += p;
                if (k >= highStartBin) highPowerSum += p;
                if (k >= fluxStartBin && k <= fluxEndBin) {
                    const double prevC = prevCleanAmp_[k];
                    if (c > prevC * 1.42 && c > floorAmp_[k] * 0.45) {
                        fluxPowerSum += (c * c - prevC * prevC) / 3.0;
                    }
                }
            }
            prevCleanAmp_[k] = c;
        }
        prefixCleanAmp_[half] = prefixCleanAmp_[half - 1];

        const double spectralRms = std::sqrt(cleanPowerSum);
        const double highBandRms = std::sqrt(highPowerSum);
        const double onsetFluxRms = std::sqrt(fluxPowerSum);

        peaks_.clear();
        double maxSnr = 1.0;
        const double absFloor = 1e-8;
        const auto hop = end - previousEnd_;
        const bool continuous = previousEnd_ != 0 && hop <= half;
        const double rayleighFactor = strongMode ? 0.90 : 0.86;

        for (std::size_t k = 1; k < half; ++k) {
            const double angle = std::atan2(imag_[k], real_[k]) / tau;
            const double cleanA = cleanAmp_[k];
            if (k > 1 && k + 2 < half && cleanA >= absFloor &&
                cleanA >= cleanAmp_[k - 1] && cleanA > cleanAmp_[k + 1]) {
                const std::size_t guard = 3;
                const std::size_t span = 15;
                const std::size_t minFloorBin = (k > rumbleCutBin + guard + 3) ? rumbleCutBin : 1;

                double leftMean = -1.0;
                std::size_t lCnt = 0;
                if (k > minFloorBin + guard) {
                    const std::size_t l1 = k - guard;
                    const std::size_t l0 = (l1 > minFloorBin + span) ? (l1 - span) : minFloorBin;
                    if (l1 > l0) {
                        lCnt = l1 - l0;
                        leftMean = (prefixCleanAmp_[l1 - 1] - prefixCleanAmp_[l0 - 1]) / static_cast<double>(lCnt);
                    }
                }

                double rightMean = -1.0;
                std::size_t rCnt = 0;
                if (k + guard + 1 < half) {
                    const std::size_t r0 = k + guard + 1;
                    const std::size_t r1 = std::min(half - 1, r0 + span - 1);
                    if (r1 >= r0) {
                        rCnt = r1 - r0 + 1;
                        rightMean = (prefixCleanAmp_[r1] - prefixCleanAmp_[r0 - 1]) / static_cast<double>(rCnt);
                    }
                }

                double localFloor = spectralRms;
                if (lCnt >= 4 && rCnt >= 4) {
                    const double avgBoth = (leftMean * static_cast<double>(lCnt) + rightMean * static_cast<double>(rCnt))
                                           / static_cast<double>(lCnt + rCnt);
                    localFloor = std::min(avgBoth, std::min(leftMean, rightMean) * 1.14);
                } else if (lCnt > 0 && rCnt > 0) {
                    localFloor = (leftMean * static_cast<double>(lCnt) + rightMean * static_cast<double>(rCnt))
                                 / static_cast<double>(lCnt + rCnt);
                } else if (rCnt > 0) {
                    localFloor = rightMean;
                } else if (lCnt > 0) {
                    localFloor = leftMean;
                }
                // Rayleigh variance guard prevents isolated noise speckles from producing artificial high SNR
                const double floorGuardScale = (bgNoiseRatio >= 0.28) ? 1.0 : std::max(0.22, broadbandScale);
                localFloor = std::max({1e-9, localFloor, floorAmp_[k] * rayleighFactor * floorGuardScale});

                // Compute frequency offset from gently-debiased mainlobe so neither flank clips to zero!
                const double debias = 0.85 * broadbandScale;
                const double gentleC  = std::max(1e-12, amplitude_[k]     - debias * floorAmp_[k]);
                const double gentleL  = std::max(1e-12, amplitude_[k - 1] - debias * floorAmp_[k - 1]);
                const double gentleR  = std::max(1e-12, amplitude_[k + 1] - debias * floorAmp_[k + 1]);
                const double left = std::log(gentleL / gentleC);
                const double right = std::log(gentleR / gentleC);
                const double denom = left + right;
                const double offset = (denom < -1e-12) ? std::clamp(0.5 * (left - right) / denom, -0.5, 0.5) : 0.0;
                const double trueAmp = cleanA * std::exp(std::clamp(-0.25 * (left - right) * offset, 0.0, 0.45));
                const double snr = trueAmp / localFloor;
                if (trueAmp >= strongest * 0.0020 || snr >= 2.40) {
                    const double interpHz = (k + offset) * bin;
                    double hz = interpHz;
                    double coh = 0.62;
                    if (continuous) {
                        const double advance = angle - previousPhase_[k] - k * static_cast<double>(hop) / size_;
                        const double phaseHz = k * bin + (advance - std::round(advance)) * rate / hop;
                        const double errBins = std::abs(phaseHz - interpHz) / std::max(1e-9, bin);
                        coh = std::clamp(1.0 - errBins / 0.72, 0.06, 1.0);
                        if (amplitude_[k] >= floorAmp_[k] * 1.32 && errBins < 0.62) {
                            hz = phaseHz;
                        }
                    }
                    if (hz >= minAnalysisHz * 0.92) {
                        peaks_.push_back({hz, trueAmp, snr, coh});
                        if (hz >= 28.0) maxSnr = std::max(maxSnr, snr);
                    }
                }
            }
            previousPhase_[k] = angle;
        }
        previousEnd_ = end;
        std::sort(peaks_.begin(), peaks_.end(), [](const Peak& a, const Peak& b) { return a.hz < b.hz; });
        return {peaks_, bin, strongest, spectralRms, rawSpectralRms, highBandRms, onsetFluxRms, bgNoiseRatio, maxSnr};
    }

private:
    void loadZeroMeanWindow(const std::array<float, ringSize>& ring, std::uint64_t end) noexcept {
        double sum = 0.0;
        for (std::size_t i = 0; i < size_; ++i) {
            sum += ring[(end - size_ + i) & (ringSize - 1)];
        }
        const double mean = sum / static_cast<double>(size_);
        for (std::size_t i = 0; i < size_; ++i) {
            const double centered = ring[(end - size_ + i) & (ringSize - 1)] - mean;
            real_[reverse_[i]] = centered * window_[i];
            imag_[reverse_[i]] = 0.0;
        }
    }

    void transform() {
        for (std::size_t span = 2; span <= size_; span *= 2) {
            const std::size_t half = span / 2;
            const std::size_t step = size_ / span;
            for (std::size_t start = 0; start < size_; start += span) {
                for (std::size_t j = 0; j < half; ++j) {
                    const std::size_t a = start + j, b = a + half, k = j * step;
                    const double re = real_[b] * cosine_[k] - imag_[b] * sine_[k];
                    const double im = real_[b] * sine_[k] + imag_[b] * cosine_[k];
                    real_[b] = real_[a] - re;
                    imag_[b] = imag_[a] - im;
                    real_[a] += re;
                    imag_[a] += im;
                }
            }
        }
    }

    std::size_t size_;
    std::vector<std::size_t> reverse_;
    std::vector<double> window_, real_, imag_, cosine_, sine_;
    std::vector<double> amplitude_, cleanAmp_, envAmp_, floorAmp_, prevCleanAmp_, prefixCleanAmp_, previousPhase_;
    std::vector<std::uint8_t> frozenBin_;
    std::vector<Peak> peaks_;
    std::uint64_t previousEnd_ = 0;
    bool floorSeeded_ = false;
    unsigned bootSettleHops_ = 0;
};

// ============================================================================
// Stage 1: Clean-Room Band-Limited & Stationary-Whitened NSDF Detector
// Computes exact Normalized Square Difference Function n(tau) in [-1, +1] via
// zero-phase spectral stationary-noise subtraction + Wiener-Khinchin FFT.
// Unmasks quiet treble strings (2B3/1E4) even inside loud compressor/fan noise
// while preserving 0.00-cent time-domain accuracy in quiet rooms.
// ============================================================================
struct NsdfKeyMax {
    double lag = 0.0;
    double hz = 0.0;
    double clarity = 0.0;
};

struct NsdfResult {
    bool valid = false;
    double hz = 0.0;
    double clarity = 0.0;
    double maxClarity = 0.0;
    std::vector<NsdfKeyMax> maxima;
};

class NsdfDetector {
public:
    explicit NsdfDetector(std::size_t maxWindowSize)
        : maxW_(maxWindowSize),
          fftCap_(maxWindowSize * 2),
          reverse_(fftCap_),
          cosine_(fftCap_ / 2),
          sine_(fftCap_ / 2),
          real_(fftCap_),
          imag_(fftCap_),
          specRe_(fftCap_),
          specIm_(fftCap_),
          buf_(maxWindowSize),
          prefixSq_(maxWindowSize + 1),
          nsdf_(maxWindowSize),
          env2048_(2049, 0.0),
          env4096_(4097, 0.0),
          floor2048_(2049, 0.0),
          floor4096_(4097, 0.0),
          frozenBin_(4097, 0) {
        for (std::size_t i = 0; i < fftCap_ / 2; ++i) {
            cosine_[i] = std::cos(-tau * i / fftCap_);
            sine_[i] = std::sin(-tau * i / fftCap_);
        }
    }

    void reset() noexcept {
        seeded2048_ = false;
        seeded4096_ = false;
        settleHops2048_ = 0;
        settleHops4096_ = 0;
        std::fill(env2048_.begin(), env2048_.end(), 0.0);
        std::fill(env4096_.begin(), env4096_.end(), 0.0);
        std::fill(floor2048_.begin(), floor2048_.end(), 0.0);
        std::fill(floor4096_.begin(), floor4096_.end(), 0.0);
    }

    NsdfResult analyse(const std::array<float, ringSize>& ring,
                       std::uint64_t end,
                       std::size_t winSize,
                       double rate,
                       double lowerHz,
                       double upperHz,
                       const FreezeMask& freeze = {},
                       bool onsetActive = false,
                       NoiseSuppression nsMode = NoiseSuppression::standard,
                       InputProfile inputProfile = InputProfile::mic,
                       double baseGate = 0.0005,
                       bool allowInfrasonic = false,
                       bool upperHarmonicBandOnly = false) {
        NsdfResult out;
        const std::size_t W = std::min(winSize, maxW_);
        if (W < 256 || end < W) return out;
        const std::size_t N = W * 2;

        // 4th-order Butterworth High-Pass Filter removes room/desk/VBUS infrasonic rumble BEFORE NSDF.
        // When upperHarmonicBandOnly is active, cuts <142 Hz low-frequency fan/compressor roar so 6E2/5A2/Bass
        // overtones (2f..8f) recover clean T0 periodicity without 50-130 Hz rumble inflating m(tau)!
        const double minHpFloor = (allowInfrasonic || inputProfile == InputProfile::pickup) ? 11.0 : 25.5;
        const double hpHz = upperHarmonicBandOnly
            ? 142.0
            : std::clamp(lowerHz * 0.72, minHpFloor, 54.0);
        const double w0 = tau * hpHz / rate;
        const double cosW0 = std::cos(w0);
        const double alpha = std::sin(w0) / 1.4142135623730951;
        const double invA0 = 1.0 / (1.0 + alpha);
        const double b0 = 0.5 * (1.0 + cosW0) * invA0;
        const double b1 = -(1.0 + cosW0) * invA0;
        const double b2 = b0;
        const double a1 = (-2.0 * cosW0) * invA0;
        const double a2 = (1.0 - alpha) * invA0;

        // Gentle 1-pole low-pass at 2900 Hz keeps thermal HF hiss out of m(tau)
        const double lpCut = std::min(rate * 0.42, 2900.0);
        const double lpAlpha = 1.0 - std::exp(-tau * lpCut / rate);

        struct BiquadState {
            double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
            double step(double x, double cb0, double cb1, double cb2, double ca1, double ca2) noexcept {
                const double y = cb0 * x + cb1 * x1 + cb2 * x2 - ca1 * y1 - ca2 * y2;
                x2 = x1; x1 = x;
                y2 = y1; y1 = y;
                return y;
            }
        } s1{}, s2{};
        double lpState = 0.0;

        const std::size_t preWarm = static_cast<std::size_t>(std::min<std::uint64_t>(128, end - W));
        const std::uint64_t warmStart = end - W - preWarm;
        for (std::size_t i = 0; i < preWarm; ++i) {
            const double raw = ring[(warmStart + i) & (ringSize - 1)];
            const double h = s2.step(s1.step(raw, b0, b1, b2, a1, a2), b0, b1, b2, a1, a2);
            lpState += lpAlpha * (h - lpState);
        }

        double mean = 0.0;
        const std::uint64_t startIdx = end - W;
        for (std::size_t i = 0; i < W; ++i) {
            const double raw = ring[(startIdx + i) & (ringSize - 1)];
            const double h = s2.step(s1.step(raw, b0, b1, b2, a1, a2), b0, b1, b2, a1, a2);
            lpState += lpAlpha * (h - lpState);
            buf_[i] = lpState;
            mean += lpState;
        }
        mean /= static_cast<double>(W);

        double rawSqSum = 0.0;
        for (std::size_t i = 0; i < W; ++i) {
            buf_[i] -= mean;
            rawSqSum += buf_[i] * buf_[i];
        }
        if (rawSqSum <= 1e-16) return out;

        // Forward FFT of zero-padded filtered waveform
        ensureBitReverse(N);
        for (std::size_t i = 0; i < N; ++i) {
            real_[reverse_[i]] = (i < W) ? buf_[i] : 0.0;
            imag_[reverse_[i]] = 0.0;
        }
        fftTransform(N);

        // Stationary spectral whitening when N == 4096 (W=2048) or N == 8192 (W=4096):
        // Reconstructs exact zero-phase whitened waveform buf_[0..W-1] so NSDF bounds [-1, +1] remain exact!
        const bool canWhiten = (N == 4096 || N == 8192);
        if (canWhiten) {
            auto& envVec = (N == 8192) ? env4096_ : env2048_;
            auto& floorVec = (N == 8192) ? floor4096_ : floor2048_;
            bool& seeded = (N == 8192) ? seeded4096_ : seeded2048_;
            unsigned& settleHops = (N == 8192) ? settleHops4096_ : settleHops2048_;
            if (!seeded) {
                if (N == 8192 && seeded2048_) {
                    for (std::size_t k = 0; k <= 4096; ++k) {
                        floor4096_[k] = floor2048_[k / 2] * 1.55;
                        env4096_[k] = floor4096_[k];
                    }
                    seeded = true;
                    settleHops = 2;
                } else if (N == 4096 && seeded4096_) {
                    for (std::size_t k = 0; k <= 2048; ++k) {
                        floor2048_[k] = floor4096_[k * 2] * 0.65;
                        env2048_[k] = floor2048_[k];
                    }
                    seeded = true;
                    settleHops = 2;
                }
            }

            const std::size_t half = N / 2;
            const double binHz = rate / static_cast<double>(N);
            const std::size_t bLow = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(hpHz / binHz)));
            const std::size_t bHigh = std::min<std::size_t>(half, static_cast<std::size_t>(std::ceil(lpCut / binHz)));

            double bandPowSum = 0.0;
            double bandMagSum = 0.0;
            std::size_t bandCnt = 0;
            if (powerScratch_.size() < half + 1) powerScratch_.resize(half + 1, 0.0);
            for (std::size_t k = 0; k <= half; ++k) {
                const double mag = std::hypot(real_[k], imag_[k]);
                powerScratch_[k] = mag;
                if (k >= bLow && k <= bHigh) {
                    bandPowSum += mag * mag;
                    bandMagSum += mag;
                    ++bandCnt;
                }
            }
            const double bandRms = std::sqrt(bandPowSum);
            const double meanMag = (bandCnt > 0) ? (bandMagSum / static_cast<double>(bandCnt)) : 0.0;

            double bgPowSum = 0.0;
            double bgMagSum = 0.0;
            std::size_t bgCnt = 0;
            const double bgCap = meanMag * 1.85 + 1e-12;
            for (std::size_t k = bLow; k <= bHigh; ++k) {
                const double mag = powerScratch_[k];
                if (mag <= bgCap) {
                    bgPowSum += mag * mag;
                    bgMagSum += mag;
                    ++bgCnt;
                }
            }
            const double bgScale = (bgCnt > 0 && bandCnt > 0)
                ? (static_cast<double>(bandCnt) / static_cast<double>(bgCnt))
                : 1.0;
            const double bgNoiseRatio = (bandRms > 1e-12)
                ? std::clamp(std::sqrt(bgPowSum * bgScale) / bandRms, 0.0, 1.0)
                : 0.0;
            const double bgMeanMag = (bgCnt > 0) ? (bgMagSum / static_cast<double>(bgCnt)) : 0.0;

            std::fill(frozenBin_.begin(), frozenBin_.begin() + static_cast<std::ptrdiff_t>(half + 1), 0);
            for (std::size_t v = 0; v < freeze.count; ++v) {
                const double f0 = freeze.hz[v];
                if (f0 <= 0.0) continue;
                for (int h = 1; h <= 12; ++h) {
                    const double fh = f0 * static_cast<double>(h);
                    if (fh >= lpCut * 1.05) break;
                    const int center = static_cast<int>(std::lround(fh / binHz));
                    const int tol = std::max(3, static_cast<int>(std::ceil(fh * 0.010 / binHz)));
                    const int k0 = std::max(1, center - tol);
                    const int k1 = std::min(static_cast<int>(half), center + tol);
                    for (int b = k0; b <= k1; ++b) {
                        frozenBin_[static_cast<std::size_t>(b)] = 1;
                    }
                }
            }

            const bool strongMode = (nsMode == NoiseSuppression::strong);
            if (upperHarmonicBandOnly && seeded) {
                // Read-only floor usage on auxiliary upper-band pass so wideband floor state is never altered
            } else if (!seeded) {
                if (bgNoiseRatio >= 0.30) {
                    for (std::size_t k = 0; k <= half; ++k) {
                        envVec[k] = powerScratch_[k];
                        floorVec[k] = frozenBin_[k] ? bgMeanMag : (powerScratch_[k] * 0.92);
                    }
                    settleHops = 10;
                } else {
                    for (std::size_t k = 0; k <= half; ++k) {
                        envVec[k] = powerScratch_[k];
                        floorVec[k] = std::min(powerScratch_[k], bgMeanMag);
                    }
                    settleHops = 0;
                }
                seeded = true;
            } else {
                const bool ultraClean = (bgNoiseRatio < 0.18);
                const bool settling = (settleHops > 0 && !onsetActive && freeze.count == 0);
                const double baseAlphaUp = settling ? 0.20 : (strongMode ? 0.046 : 0.026);
                const double alphaDown = settling ? 0.16 : 0.042;
                if (settling) --settleHops;
                for (std::size_t k = 0; k <= half; ++k) {
                    const double m = powerScratch_[k];
                    const double prevEnv = envVec[k];
                    envVec[k] = prevEnv * 0.70 + m * 0.30;
                    const double targetEnv = envVec[k];
                    const double localRef = (k > 8 && k + 8 <= half)
                        ? std::min(floorVec[k - 8], floorVec[k + 8])
                        : bgMeanMag;
                    const bool swellingEntrance = (!settling && targetEnv > prevEnv * 1.035 && targetEnv > localRef * 2.2);
                    if (!frozenBin_[k]) {
                        if (targetEnv < floorVec[k]) {
                            floorVec[k] += alphaDown * (targetEnv - floorVec[k]);
                        } else if (!onsetActive && !swellingEntrance) {
                            const double effAlpha = (ultraClean && m > bgMeanMag * 6.0) ? 0.005 : baseAlphaUp;
                            floorVec[k] += effAlpha * (targetEnv - floorVec[k]);
                        }
                    }
                }
            }

            // Reconstruct zero-phase whitened time-domain buffer:
            // Auto-bypasses broadband subtraction in quiet rooms / piezo while keeping stationary motor-line notches!
            double floorBandPow = 0.0;
            for (std::size_t k = bLow; k <= bHigh; ++k) {
                floorBandPow += floorVec[k] * floorVec[k];
            }
            const double floorTimeRms = std::sqrt((2.0 * floorBandPow) / (static_cast<double>(N) * static_cast<double>(W)));
            const double quietScale = std::clamp((floorTimeRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.65), 0.06, 1.0);
            const double broadbandScale = (inputProfile == InputProfile::pickup)
                ? (strongMode ? std::min(0.38, quietScale) : 0.06)
                : quietScale;
            const double fullSubBeta = strongMode ? 1.78 : 1.52;
            const double minBroadbandG = strongMode ? 0.11 : 0.13;
            const double broadbandFloorG = 1.0 - broadbandScale * (1.0 - minBroadbandG);
            specRe_[0] = 0.0;
            specIm_[0] = 0.0;
            specRe_[half] = 0.0;
            specIm_[half] = 0.0;
            for (std::size_t k = 1; k < half; ++k) {
                const double mag = powerScratch_[k];
                const double nbFloor = std::max({
                    floorVec[k],
                    floorVec[k - 1] * 0.78,
                    (k + 1 <= half) ? floorVec[k + 1] * 0.78 : 0.0
                });
                const double localBase = (k > 8 && k + 8 <= half)
                    ? std::min(floorVec[k - 8], floorVec[k + 8])
                    : bgMeanMag;
                const bool isStationaryToneBin = (nbFloor > std::max(1e-12, localBase) * 1.95 && floorTimeRms > baseGate * 0.32);
                const double effScale = isStationaryToneBin
                    ? ((inputProfile == InputProfile::pickup) ? std::max(broadbandScale, strongMode ? 0.90 : 0.58) : std::max(0.55, quietScale))
                    : broadbandScale;
                const double sub = (fullSubBeta * effScale) * nbFloor;
                const double rawG = (mag > sub && mag > 1e-15) ? ((mag - sub) / mag) : 0.0;
                const double g = isStationaryToneBin ? rawG : std::max(broadbandFloorG, rawG);
                const double re = real_[k] * g;
                const double im = imag_[k] * g;
                // Conjugate spectrum for exact IFFT via forward fftTransform(N):
                specRe_[k] = re;
                specIm_[k] = -im;
                specRe_[N - k] = re;
                specIm_[N - k] = im;
            }
            for (std::size_t k = 0; k < N; ++k) {
                real_[reverse_[k]] = specRe_[k];
                imag_[reverse_[k]] = specIm_[k];
            }
            fftTransform(N);

            const double invN = 1.0 / static_cast<double>(N);
            double cleanMean = 0.0;
            for (std::size_t i = 0; i < W; ++i) {
                buf_[i] = real_[i] * invN;
                cleanMean += buf_[i];
            }
            cleanMean /= static_cast<double>(W);
            prefixSq_[0] = 0.0;
            for (std::size_t i = 0; i < W; ++i) {
                buf_[i] -= cleanMean;
                prefixSq_[i + 1] = prefixSq_[i] + buf_[i] * buf_[i];
            }
            if (prefixSq_[W] <= 1e-16) return out;

            // Forward FFT of clean finite-support buf_[0..W-1] for exact linear autocorrelation
            for (std::size_t i = 0; i < N; ++i) {
                real_[reverse_[i]] = (i < W) ? buf_[i] : 0.0;
                imag_[reverse_[i]] = 0.0;
            }
            fftTransform(N);
        } else {
            prefixSq_[0] = 0.0;
            for (std::size_t i = 0; i < W; ++i) {
                prefixSq_[i + 1] = prefixSq_[i] + buf_[i] * buf_[i];
            }
        }

        if (powerScratch_.size() < N) powerScratch_.resize(N, 0.0);
        for (std::size_t k = 0; k < N; ++k) {
            powerScratch_[k] = real_[k] * real_[k] + imag_[k] * imag_[k];
        }
        for (std::size_t k = 0; k < N; ++k) {
            real_[reverse_[k]] = powerScratch_[k];
            imag_[reverse_[k]] = 0.0;
        }
        fftTransform(N);

        const double effUpperHz = std::min(upperHz, std::min(1350.0, rate * 0.25));
        if (effUpperHz <= lowerHz * 1.02) return out;

        const std::size_t minLag = std::max<std::size_t>(4, static_cast<std::size_t>(std::floor(rate / effUpperHz)));
        const std::size_t maxLag = std::min<std::size_t>(
            (W * 3) / 4,
            static_cast<std::size_t>(std::ceil(rate / std::max(12.0, lowerHz * 0.92))) + 2
        );
        if (maxLag <= minLag + 2) return out;

        const double invN = 1.0 / static_cast<double>(N);
        const double totalSq = prefixSq_[W];
        nsdf_[0] = 1.0;
        for (std::size_t lag = 1; lag <= maxLag + 1 && lag < W; ++lag) {
            const double r = real_[lag] * invN;
            const double m = prefixSq_[W - lag] + (totalSq - prefixSq_[lag]);
            nsdf_[lag] = (m > 1e-18) ? std::clamp(2.0 * r / m, -1.0, 1.0) : 0.0;
        }

        // Extract positive-lobe Key Maxima after first zero crossing
        std::size_t lag = 1;
        while (lag <= maxLag && nsdf_[lag] > 0.0) ++lag;

        bool inPositiveLobe = false;
        std::size_t bestLagInLobe = 0;
        double bestValInLobe = -1.0;
        out.maxima.clear();

        for (; lag <= maxLag; ++lag) {
            const double v = nsdf_[lag];
            if (v > 0.0) {
                if (!inPositiveLobe) {
                    inPositiveLobe = true;
                    bestLagInLobe = lag;
                    bestValInLobe = v;
                } else if (v > bestValInLobe) {
                    bestLagInLobe = lag;
                    bestValInLobe = v;
                }
            } else if (inPositiveLobe) {
                recordKeyMax(bestLagInLobe, minLag, maxLag, rate, out);
                inPositiveLobe = false;
            }
        }
        if (inPositiveLobe && bestLagInLobe > 0 && bestLagInLobe < maxLag &&
            nsdf_[bestLagInLobe] >= nsdf_[bestLagInLobe - 1] &&
            nsdf_[bestLagInLobe] >= nsdf_[bestLagInLobe + 1]) {
            recordKeyMax(bestLagInLobe, minLag, maxLag, rate, out);
        }

        if (out.maxima.empty()) return out;

        // First Key Maximum >= k * maxClarity (prevents sub-octave 2*T0 drops while locking onto true period T0)
        const double kThresh = out.maxClarity * 0.86;
        for (const auto& km : out.maxima) {
            if (km.clarity >= kThresh) {
                out.valid = true;
                out.hz = km.hz;
                out.clarity = km.clarity;
                break;
            }
        }
        return out;
    }

    // Direct clarity lookup near a specific expected fundamental (used for sustaining continuity lock!)
    double clarityNearHz(const NsdfResult& res, double targetHz, double maxCentsTol = 58.0) const noexcept {
        double best = 0.0;
        for (const auto& km : res.maxima) {
            if (std::abs(cents(km.hz, targetHz)) <= maxCentsTol) {
                best = std::max(best, km.clarity);
            }
        }
        return best;
    }

private:
    void ensureBitReverse(std::size_t N) {
        if (activeN_ == N) return;
        activeN_ = N;
        reverse_[0] = 0;
        for (std::size_t i = 1; i < N; ++i) {
            reverse_[i] = (reverse_[i >> 1] >> 1) | ((i & 1) * (N / 2));
        }
    }

    void fftTransform(std::size_t N) {
        const std::size_t twiddleStride = fftCap_ / N;
        for (std::size_t span = 2; span <= N; span *= 2) {
            const std::size_t half = span / 2;
            const std::size_t step = (N / span) * twiddleStride;
            for (std::size_t start = 0; start < N; start += span) {
                for (std::size_t j = 0; j < half; ++j) {
                    const std::size_t a = start + j, b = a + half, k = j * step;
                    const double re = real_[b] * cosine_[k] - imag_[b] * sine_[k];
                    const double im = real_[b] * sine_[k] + imag_[b] * cosine_[k];
                    real_[b] = real_[a] - re;
                    imag_[b] = imag_[a] - im;
                    real_[a] += re;
                    imag_[a] += im;
                }
            }
        }
    }

    void recordKeyMax(std::size_t pk, std::size_t minLag, std::size_t maxLag, double rate, NsdfResult& out) const {
        if (pk < minLag || pk > maxLag) return;
        const double y1 = nsdf_[pk - 1];
        const double y2 = nsdf_[pk];
        const double y3 = nsdf_[pk + 1];
        const double denom = y1 - 2.0 * y2 + y3;
        double delta = 0.0;
        double peakVal = y2;
        if (std::abs(denom) > 1e-12) {
            delta = std::clamp(0.5 * (y1 - y3) / denom, -0.5, 0.5);
            peakVal = std::clamp(y2 - 0.25 * (y1 - y3) * delta, 0.0, 1.0);
        }
        const double refinedLag = static_cast<double>(pk) + delta;
        if (refinedLag <= 0.0) return;
        const double hz = rate / refinedLag;
        out.maxima.push_back({refinedLag, hz, peakVal});
        out.maxClarity = std::max(out.maxClarity, peakVal);
    }

    std::size_t maxW_ = 4096;
    std::size_t fftCap_ = 8192;
    std::size_t activeN_ = 0;
    std::vector<std::size_t> reverse_;
    std::vector<double> cosine_, sine_, real_, imag_, specRe_, specIm_, buf_, prefixSq_, nsdf_, powerScratch_;
    std::vector<double> env2048_, env4096_, floor2048_, floor4096_;
    std::vector<std::uint8_t> frozenBin_;
    bool seeded2048_ = false;
    bool seeded4096_ = false;
    unsigned settleHops2048_ = 0;
    unsigned settleHops4096_ = 0;
};

const Peak* nearestPeak(const PeakFrame& frame, double hz, double tolerance) {
    const auto& peaks = frame.peaks;
    const auto next = std::lower_bound(peaks.begin(), peaks.end(), hz,
        [](const Peak& peak, double value) { return peak.hz < value; });
    const Peak* candidate = next == peaks.end() ? nullptr : &*next;
    if (next != peaks.begin() && (!candidate || hz - (next - 1)->hz < candidate->hz - hz)) {
        candidate = &*(next - 1);
    }
    return candidate && std::abs(candidate->hz - hz) <= tolerance ? candidate : nullptr;
}

const Peak* nearestStiffPeak(const PeakFrame& frame, double expected, double harmonic) {
    const double lowTol = std::max(0.68 * frame.bin, expected * 0.0045);
    const double highTol = std::max(0.68 * frame.bin, expected * (0.0038 + 0.00024 * harmonic * harmonic));
    const double minHz = expected - lowTol;
    const double maxHz = expected + highTol;
    const auto& peaks = frame.peaks;
    auto it = std::lower_bound(peaks.begin(), peaks.end(), minHz,
        [](const Peak& p, double v) { return p.hz < v; });
    const Peak* best = nullptr;
    double bestMetric = -1.0;
    for (; it != peaks.end() && it->hz <= maxHz; ++it) {
        const double distPenalty = 1.0 / (1.0 + std::abs(it->hz - expected) / std::max(1.0, expected * 0.005));
        const double m = it->snr * distPenalty;
        if (m > bestMetric) {
            bestMetric = m;
            best = &*it;
        }
    }
    return best;
}

struct Fit {
    double hz = 0.0;
    double score = 0.0;
    double snrScore = 0.0;
    double coherentScore = 0.0;
    unsigned evidence = 0;
    unsigned snrCount = 0;
    unsigned coherentCount = 0;
    std::array<const Peak*, maxHarmonics> peaks{};
};

bool hasUnitHarmonicGcd(unsigned evidence) noexcept {
    if (evidence & 1u) return true;
    int g = 0;
    int cnt = 0;
    for (int h = 2; h <= 14; ++h) {
        if (evidence & (1u << (h - 1))) {
            ++cnt;
            g = (g == 0) ? h : std::gcd(g, h);
        }
    }
    return cnt >= 2 && g == 1;
}

Fit fitAt(double hz, const PeakFrame& frame, std::size_t count) {
    Fit fit;
    fit.hz = hz;
    unsigned evidence = 0;
    unsigned snrCount = 0;
    unsigned coherentCount = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const double harmonic = static_cast<double>(i + 1);
        const double expected = hz * harmonic;
        const auto* peak = nearestStiffPeak(frame, expected, harmonic);
        fit.peaks[i] = peak;
        if (!peak) continue;
        if ((peak->amplitude > frame.strongest * 0.024 && peak->snr >= 3.2) ||
            (peak->snr >= 2.75 && peak->coherence >= 0.68 && peak->amplitude > frame.strongest * 0.018) ||
            peak->snr >= 4.4) {
            evidence |= 1u << i;
        }
        if (peak->snr >= 3.05 && peak->amplitude >= frame.strongest * 0.035) {
            ++snrCount;
        }
        if (peak->snr >= 2.35 && peak->coherence >= 0.52 && peak->amplitude >= frame.strongest * 0.016) {
            ++coherentCount;
        }
    }

    for (std::size_t i = 0; i < count; ++i) {
        const auto* peak = fit.peaks[i];
        if (!peak) continue;
        const double harmonic = static_cast<double>(i + 1);
        fit.score += peak->amplitude / std::sqrt(harmonic);
        const double excessSnr = std::max(0.0, peak->snr - 2.05);
        fit.snrScore += excessSnr / std::pow(harmonic, 0.42);
        if (peak->coherence >= 0.46) {
            fit.coherentScore += (std::max(0.0, peak->snr - 1.75) * peak->coherence) / std::pow(harmonic, 0.36);
        }
    }

    for (int subM : {2, 3, 4}) {
        double multSum = 0.0, nonMultSum = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            if (!fit.peaks[i]) continue;
            const double w = std::max(0.0, fit.peaks[i]->snr - 2.1) / std::pow(i + 1.0, 0.42);
            if (((i + 1) % static_cast<std::size_t>(subM)) == 0) multSum += w;
            else nonMultSum += w;
        }
        if (multSum > 0.0 && nonMultSum < multSum * 0.22 && hz * subM > 155.0) {
            fit.score *= 0.38;
            fit.snrScore *= 0.38;
        }
    }

    fit.evidence = evidence;
    fit.snrCount = snrCount;
    fit.coherentCount = coherentCount;
    if (!hasUnitHarmonicGcd(evidence)) {
        fit.score *= 0.28;
        fit.snrScore *= 0.28;
        fit.coherentScore *= 0.28;
    }
    return fit;
}

double harmonicPowerRms(const Fit& fit, std::size_t count = 10) noexcept {
    double sumSq = 0.0;
    const std::size_t lim = std::min(count, fit.peaks.size());
    for (std::size_t i = 0; i < lim; ++i) {
        if (fit.peaks[i]) {
            const double a = fit.peaks[i]->amplitude;
            sumSq += 0.5 * a * a;
        }
    }
    return std::sqrt(sumSq);
}

using Partials = std::array<double, maxHarmonics>;

// Stage 2: Smooth, branch-free Phase-Vocoder Harmonic Pitch Refiner!
double estimateHz(const Fit& fit, const Partials* residual = nullptr) {
    std::array<Peak, 12> estimates{};
    std::size_t count = 0;
    double total = 0.0;
    for (std::size_t i = 0; i < estimates.size(); ++i) {
        const auto* p = fit.peaks[i];
        if (!p) continue;
        double weight = 0.0;
        const double cohBoost = 0.35 + 0.65 * p->coherence;
        if (residual) {
            // Favor clean fundamental (i==0) in POLY so sharp upper partials on G3/D3 strums don't bias lanes sharp
            const double rootPri = (i == 0 && p->snr >= 3.0 && p->coherence >= 0.58) ? 1.65 : 1.0;
            weight = ((*residual)[i] * cohBoost * rootPri) / std::pow(i + 1.0, 1.65);
        } else {
            const double ex = std::max(0.0, p->snr - 1.9);
            weight = (p->amplitude * (0.20 + ex * ex) * cohBoost) / std::pow(i + 1.0, 1.45);
        }
        if (weight <= 0.0) continue;
        const double k = static_cast<double>(i + 1);
        const double rawEst = p->hz / k;
        std::size_t insert = count++;
        while (insert > 0 && estimates[insert - 1].hz > rawEst) {
            estimates[insert] = estimates[insert - 1];
            --insert;
        }
        estimates[insert] = {rawEst, weight, 1.0, p->coherence};
        total += weight;
    }

    double medianHz = fit.hz;
    if (count > 0 && total > 0.0) {
        double acc = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            acc += estimates[i].amplitude;
            if (acc >= total * 0.5) {
                medianHz = estimates[i].hz;
                break;
            }
        }
        // Smooth Tukey biweight inlier mean around weighted median:
        // Eliminates +-2c discrete step discontinuities when room reflections shift 1f/2f/3f relative weights,
        // while keeping exact 0.0 weight for outliers beyond +-11 cents!
        if (count >= 2 && medianHz > 0.0) {
            constexpr double kTukeyRadiusCents = 11.0;
            double wSum = 0.0;
            double dcSum = 0.0;
            for (std::size_t i = 0; i < count; ++i) {
                const double dc = cents(estimates[i].hz, medianHz);
                if (std::abs(dc) < kTukeyRadiusCents) {
                    const double u = dc / kTukeyRadiusCents;
                    const double om = 1.0 - u * u;
                    const double w = estimates[i].amplitude * (om * om);
                    wSum += w;
                    dcSum += w * dc;
                }
            }
            if (wSum > 0.0) {
                medianHz *= std::exp2((dcSum / wSum) / 1200.0);
            }
        }
    }
    if (residual) return medianHz;

    // Smooth Fletcher k^2 de-stretching whenever upper harmonics outweigh 1f (e.g. unplugged electric guitar!)
    const double amp1 = fit.peaks[0] ? fit.peaks[0]->amplitude : 0.0;
    double maxUpperAmp = 0.0;
    for (std::size_t i = 1; i < 8; ++i) {
        if (fit.peaks[i]) maxUpperAmp = std::max(maxUpperAmp, fit.peaks[i]->amplitude);
    }
    const double domRatio = (maxUpperAmp > 1e-12) ? (amp1 / maxUpperAmp) : 1.0;
    const double fundamentalBlend = std::clamp((domRatio - 0.25) / 0.65, 0.0, 1.0);
    if (fundamentalBlend >= 0.99) return medianHz;

    double sw = 0.0, sx = 0.0, sy = 0.0, sxx = 0.0, syy = 0.0, sxy = 0.0;
    int nPts = 0;
    for (std::size_t i = 0; i < 10; ++i) {
        const auto* p = fit.peaks[i];
        if (!p || p->snr < 4.8) continue;
        const double k = static_cast<double>(i + 1);
        const double y = p->hz / k;
        if (std::abs(cents(y, medianHz)) > 35.0) continue;
        const double x = k * k - 1.0;
        const double ex = p->snr - 2.5;
        const double w = (ex * ex) / std::pow(k, 0.9);
        sw += w;
        sx += w * x;
        sy += w * y;
        sxx += w * x * x;
        syy += w * y * y;
        sxy += w * x * y;
        ++nPts;
    }
    if (nPts >= 3 && sw > 0.0) {
        const double meanX = sx / sw;
        const double meanY = sy / sw;
        const double varX = sxx / sw - meanX * meanX;
        const double varY = std::max(0.0, syy / sw - meanY * meanY);
        if (varX > 16.0 && varY > 1e-10) {
            const double covXY = sxy / sw - meanX * meanY;
            const double rSq = (covXY > 0.0) ? ((covXY * covXY) / (varX * varY)) : 0.0;
            if (rSq >= 0.74) {
                const double maxBHalf = (medianHz < 95.0) ? 0.000035 : 0.00020;
                const double slope = std::clamp(covXY / varX, 0.0, meanY * maxBHalf);
                const double fletcherHz = meanY - slope * meanX;
                if (std::abs(cents(fletcherHz, medianHz)) <= 20.0) {
                    return fundamentalBlend * medianHz + (1.0 - fundamentalBlend) * fletcherHz;
                }
            }
        }
    }
    return medianHz;
}

double coverage(double hz, const PeakFrame& frame, double minPeakHz = 0.0, bool whitened = false) {
    double total = 0.0, matched = 0.0;
    for (const auto& peak : frame.peaks) {
        if (peak.hz < minPeakHz) continue;
        double energy = 0.0;
        if (whitened) {
            if (peak.snr < 2.2) continue;
            const double ex = peak.snr - 1.8;
            energy = ex * ex;
        } else {
            if (peak.amplitude < frame.strongest * 0.035) continue;
            energy = peak.amplitude * peak.amplitude;
        }
        const double harmonic = std::round(peak.hz / hz);
        total += energy;
        const double lowTol = std::min(hz * 0.20, std::max(frame.bin * 0.85, peak.hz * 0.0045));
        const double highTol = std::min(hz * 0.22,
            std::max(frame.bin * 0.85, peak.hz * (0.0038 + 0.00024 * harmonic * harmonic)));
        const double diff = peak.hz - harmonic * hz;
        if (harmonic >= 1 && diff >= -lowTol && diff <= highTol) {
            matched += energy;
        }
    }
    return total > 0.0 ? matched / total : 0.0;
}

Fit monoFit(const PeakFrame& frame, double lowerHz, double upperHz, InputProfile profile) {
    std::vector<Peak> pool;
    pool.reserve(frame.peaks.size());
    for (const auto& p : frame.peaks) {
        if (p.hz >= lowerHz * 0.90) pool.push_back(p);
    }
    std::array<Peak, 20> candidates{};
    const auto end = std::partial_sort_copy(pool.begin(), pool.end(),
        candidates.begin(), candidates.end(),
        [](const Peak& a, const Peak& b) { return a.snr > b.snr; });

    const double minResolvableHz = std::max(lowerHz, frame.bin * 2.5);
    Fit best;
    double bestRank = 0.0;
    std::array<long, 160> seen{};
    auto used = seen.begin();
    for (auto peak = candidates.begin(); peak != end; ++peak) {
        for (int harmonic = 1; harmonic <= 12; ++harmonic) {
            const double stiff = (profile == InputProfile::mic && harmonic >= 5) ? (1.0 + 0.00011 * (harmonic * harmonic - 1)) : 1.0;
            const double hz = peak->hz / (harmonic * stiff);
            if (hz < minResolvableHz || hz > upperHz) continue;
            const long group = std::lround(300.0 * std::log2(hz));
            if (std::find(seen.begin(), used, group) != used) continue;
            if (used == seen.end()) break;
            *used++ = group;
            const auto fit = fitAt(hz, frame, 12);
            double rank = fit.snrScore + 0.55 * fit.coherentScore;
            if (rank > 0.0) {
                const double wCov = coverage(hz, frame, lowerHz * 0.90, true);
                rank *= (0.60 + 0.40 * wCov);
                if (!(fit.evidence & 1u) && hasUnitHarmonicGcd(fit.evidence) && hz < 210.0 &&
                    (fit.snrCount >= 2 || fit.coherentCount >= 2)) {
                    rank *= 1.24;
                }
            }
            if (rank > bestRank) {
                bestRank = rank;
                best = fit;
            }
        }
    }
    return best;
}

std::array<Harmonic, harmonicCount> extractHarmonics(
    double f0, double targetF0, const PeakFrame& frame, double upperHz) {
    std::array<Harmonic, harmonicCount> out{};
    const double minAmp = std::max(1e-8, frame.strongest * 0.010);
    for (std::size_t i = 0; i < harmonicCount; ++i) {
        const unsigned order = static_cast<unsigned>(i + 1);
        const double targetHarmonicHz = targetF0 * order;
        out[i].order = order;
        out[i].targetHz = targetHarmonicHz;
        const double expectedHz = f0 * order;
        if (expectedHz < minAnalysisHz || expectedHz > upperHz) continue;
        const double tolerance = std::max(frame.bin * 0.85, expectedHz * 0.021);
        const auto* peak = nearestPeak(frame, expectedHz, tolerance);
        if (!peak || (peak->amplitude < minAmp && peak->snr < 2.8)) continue;
        out[i].detection = Detection::tracked;
        out[i].hz = peak->hz;
        out[i].cents = cents(peak->hz, targetHarmonicHz);
        out[i].amplitude = peak->amplitude;
    }
    return out;
}

Fit targetFit(double hz, const PeakFrame& frame) {
    Fit best = fitAt(hz, frame, maxHarmonics);
    const int maxScanH = (hz < 105.0) ? 9 : 7;
    for (int harmonic = 1; harmonic <= maxScanH; ++harmonic) {
        const double partial = hz * harmonic;
        const auto* peak = nearestPeak(frame, partial, partial * 0.049);
        if (!peak) continue;
        const double candidate = peak->hz / harmonic;
        if (std::abs(cents(candidate, hz)) > 82.0) continue;
        const Fit fit = fitAt(candidate, frame, maxHarmonics);
        if (fit.score > best.score) best = fit;
    }
    return best;
}

struct Profile {
    Partials ratios{};
    bool learned = false;
};

struct Voice {
    std::size_t slot = 0;
    Fit fit{};
    double hz = 0.0;
    double coherence = 0.0;
    double root = 0.0;
};

double expectedPartial(const Voice& voice, const Profile& profile, int harmonic) {
    if (profile.learned && harmonic <= static_cast<int>(maxHarmonics)) {
        return std::max(voice.root * profile.ratios[harmonic - 1] * 1.42,
                        voice.root * 0.035 / std::sqrt(harmonic));
    }

    int before = 0, after = 0;
    for (int distance = 1; distance <= 3; ++distance) {
        const int left = harmonic - distance, right = harmonic + distance;
        if (!before && left >= 1 && left <= static_cast<int>(maxHarmonics) && voice.fit.peaks[left - 1]) {
            before = left;
        }
        if (!after && right <= static_cast<int>(maxHarmonics) && voice.fit.peaks[right - 1]) {
            after = right;
        }
    }
    double predicted = voice.root / harmonic;
    if (before && after) {
        const double t = static_cast<double>(harmonic - before) / (after - before);
        predicted = std::pow(voice.fit.peaks[before - 1]->amplitude, 1.0 - t) *
                    std::pow(voice.fit.peaks[after - 1]->amplitude, t);
    } else if (before || after) {
        const int neighbor = before ? before : after;
        predicted = voice.fit.peaks[neighbor - 1]->amplitude * neighbor / harmonic;
    }
    const double cap = (voice.coherence > 0.82 && before && after)
        ? (voice.root * 4.2 / std::pow(harmonic, 0.45))
        : (voice.root * 1.18 / std::pow(harmonic, 0.97));
    const double envelope = std::min(predicted, cap);
    return std::max(envelope * 1.48, voice.root * 0.13 / std::sqrt(harmonic));
}

class StringTracker {
public:
    explicit StringTracker(const Config& config) {
        configureTargets(config, false);
    }

    void updateConfig(const Config& config) {
        configureTargets(config, true);
    }

    void reset() noexcept {
        hits_.fill(0);
        missGrace_.fill(0);
        lastHz_.fill(0.0);
        stage1Hz_.fill(0.0);
        smoothHz_.fill(0.0);
        profiles_.fill({});
    }

    void lostSignal() noexcept {
        hits_.fill(0);
        missGrace_.fill(0);
        lastHz_.fill(0.0);
        stage1Hz_.fill(0.0);
        smoothHz_.fill(0.0);
    }

    bool hasActiveStrings() const noexcept {
        for (std::size_t i = 0; i < count_; ++i) {
            if (hits_[i] >= 1 && lastHz_[i] > 0.0) return true;
        }
        return false;
    }

    void fillFreezeMask(FreezeMask& mask, bool protectAllTargets = false) const noexcept {
        mask.count = 0;
        for (std::size_t i = 0; i < count_ && mask.count < maxPolyStrings; ++i) {
            if (hits_[i] >= 1 && lastHz_[i] > 0.0) {
                mask.hz[mask.count++] = lastHz_[i];
            } else if (protectAllTargets && targets_[i] > 0.0) {
                mask.hz[mask.count++] = targets_[i];
            }
        }
    }

    void restorePublished(Frame& result) const noexcept {
        for (std::size_t i = 0; i < count_ && i < maxPolyStrings; ++i) {
            if (hits_[i] >= 2 && smoothHz_[i] > 0.0) {
                result.strings[i] = tracked(smoothHz_[i], targets_[i]);
            }
        }
    }

    void analyse(const PeakFrame& frame, InputProfile inputProfile, NoiseSuppression nsMode,
                 ResponseMode responseMode, Frame& result) {
        const double refRms = std::max(1e-9, frame.spectralRms);
        const bool noisyBroadband = (frame.bgNoiseRatio >= 0.32);
        const double minMaxSnr = (nsMode == NoiseSuppression::strong)
            ? (noisyBroadband ? 7.2 : 6.2)
            : (inputProfile == InputProfile::pickup ? 5.1 : (noisyBroadband ? 6.4 : 5.5));
        // Balanced 6-string strum in clean air/piezo spreads energy across ~35-50 harmonics (strongest/refRms ~0.16..0.24),
        // whereas in heavy broadband fan roar (bgNoiseRatio >= 0.32) keeping 0.25 blocks idle stationary fan lines!
        const double minCrest = noisyBroadband
            ? 0.25
            : ((inputProfile == InputProfile::pickup) ? 0.145 : 0.155);
        if (frame.maxSnr < minMaxSnr || frame.strongest < refRms * minCrest) {
            lostSignal();
            return;
        }

        const bool wasAnyActive = hasActiveStrings();
        std::array<Voice, maxPolyStrings> voices{};
        std::size_t found = 0;
        std::array<bool, maxPolyStrings> reproduced{};
        for (std::size_t i = 0; i < count_;) {
            const auto slot = order_[i];
            const auto begin = i++;
            while (i < count_ && std::abs(cents(targets_[order_[i]], targets_[slot])) < 0.001) ++i;
            const double target = targets_[slot];
            const bool isBassStr = (target < 122.0);  // Covers 6E2 (82.4 Hz), 5A2 (110 Hz), and all Bass strings!
            // Frequency-decoupled floor: loud mid/high strings (4D3/3G3/1E4) must NEVER starve 6E2 or 5A2!
            const double relFloor = isBassStr
                ? ((inputProfile == InputProfile::pickup) ? 0.0065 : 0.0075)
                : ((inputProfile == InputProfile::pickup) ? 0.020  : 0.024);
            const double floor = std::max(frame.strongest * relFloor, 0.000010);

            const Fit fit = targetFit(target, frame);
            const Partials residual = subtractShared(fit, frame, voices, found);
            const double root = residual[0];
            const double snr1 = fit.peaks[0] ? fit.peaks[0]->snr : 0.0;
            double snrEven = std::max(fit.peaks[1] ? fit.peaks[1]->snr : 0.0,
                                      fit.peaks[3] ? fit.peaks[3]->snr : 0.0);
            double snrOdd = std::max(fit.peaks[2] ? fit.peaks[2]->snr : 0.0,
                                     fit.peaks[4] ? fit.peaks[4]->snr : 0.0);
            double resEven = std::max(residual[1], residual[3]);
            double resOdd = std::max(residual[2], residual[4]);
            if (isBassStr) {
                snrEven = std::max(snrEven, fit.peaks[5] ? fit.peaks[5]->snr : 0.0);
                snrOdd  = std::max(snrOdd,  fit.peaks[6] ? fit.peaks[6]->snr : 0.0);
                resEven = std::max(resEven, residual[5]);
                resOdd  = std::max(resOdd,  residual[6]);
            }

            // Measure phase-advance coherence across candidate partials (rejects phone-handling thumps like 02:45!)
            double cohWeightedSum = 0.0;
            double cohWeightTot = 0.0;
            double bestPartialCoh = 0.0;
            for (std::size_t hIdx = 0; hIdx < (isBassStr ? 7u : 5u); ++hIdx) {
                const auto* pk = fit.peaks[hIdx];
                if (pk && pk->snr >= 2.15 && residual[hIdx] > floor * 0.55) {
                    const double w = pk->snr / std::sqrt(static_cast<double>(hIdx + 1));
                    cohWeightedSum += pk->coherence * w;
                    cohWeightTot += w;
                    bestPartialCoh = std::max(bestPartialCoh, pk->coherence);
                }
            }
            const double meanCoh = (cohWeightTot > 0.0) ? (cohWeightedSum / cohWeightTot) : 0.0;
            if (bestPartialCoh < 0.48 || meanCoh < 0.44) continue;

            // In noisy rooms (high bgNoiseRatio), require genuine upper partials alongside 1f so stationary motor lines never trigger POLY!
            const bool noisySingleLine = (frame.bgNoiseRatio >= 0.30 &&
                                          ((std::max(snrEven, snrOdd) < 2.85 && snr1 < 16.0) ||
                                           (std::min(snrEven, snrOdd) < 2.15 && snr1 < 9.5)));
            const bool validRoot = !noisySingleLine && (root >= floor) &&
                                   (snr1 >= 2.35 || (snr1 >= 1.90 && std::max(snrEven, snrOdd) >= 2.50));
            const double missMul = isBassStr ? 0.95 : 1.18;
            const double missSnr = isBassStr ? 2.08 : 2.25;
            const bool missingRoot = (resEven > floor * missMul && snrEven >= missSnr) &&
                                     (resOdd  > floor * missMul && snrOdd  >= missSnr);
            if (!validRoot && !missingRoot) continue;

            const double hz = estimateHz(fit, &residual);
            if (std::abs(cents(hz, target)) > 82.0) continue;
            // Reject single-hop dying-tail noise jumps on an already-tracked POLY string in loud ambient noise
            if (i - begin == 1 && hits_[slot] >= 2 && smoothHz_[slot] > 0.0 &&
                frame.bgNoiseRatio >= 0.26 && std::abs(cents(hz, smoothHz_[slot])) > 10.5) {
                continue;
            }
            if (begin > 0 && hz <= std::sqrt(target * targets_[order_[begin - 1]])) continue;
            if (i < count_ && hz > std::sqrt(target * targets_[order_[i]])) continue;
            bool maskedByLowerHarmonic = false;
            for (std::size_t v = 0; v < found; ++v) {
                if (voices[v].coherence <= 0.80) continue;
                const double ratio = std::round(hz / voices[v].hz);
                if (ratio >= 2 && std::abs(cents(hz, voices[v].hz * ratio)) < 20.0) {
                    const bool extraEvidence = root > frame.strongest * 0.12 &&
                        residual[1] > frame.strongest * 0.075 && residual[2] > frame.strongest * 0.065;
                    if (!extraEvidence) {
                        maskedByLowerHarmonic = true;
                        break;
                    }
                }
            }
            if (maskedByLowerHarmonic) continue;

            const double voiceCoh = std::max({coverage(hz, frame), coverage(fit.hz, frame), coverage(target, frame)});
            // Reject broadband handling bumps / cable rustle where background occupancy is high and harmonic coherence is poor
            if (frame.bgNoiseRatio >= 0.34 && std::max(snrEven, snrOdd) < 2.45 && snr1 < 7.5) continue;
            if (frame.bgNoiseRatio >= 0.40 && voiceCoh < 0.13 && snr1 < 5.5) continue;

            const double lastVoiceMeanCoh = meanCoh;
            voices[found++] = {slot, fit, hz, voiceCoh, std::max({root, residual[1] * 0.9, isBassStr ? residual[2] * 0.85 : 0.0})};
            const unsigned reqHits = ((frame.bgNoiseRatio >= 0.40 && voiceCoh < 0.24) || (!wasAnyActive && lastVoiceMeanCoh < 0.60))
                ? 3u
                : 2u;
            // Critically-damped 2-pole continuous smoothing (no threshold jumps!)
            const double poleAlpha = (responseMode == ResponseMode::fast)
                ? 0.62
                : ((responseMode == ResponseMode::stable)
                    ? (inputProfile == InputProfile::mic ? 0.16 : 0.20)
                    : (inputProfile == InputProfile::mic ? 0.28 : 0.36));
            for (std::size_t j = begin; j < i; ++j) {
                const std::size_t index = order_[j];
                reproduced[index] = true;
                lastHz_[index] = hz;
                if (hits_[index] < 6) ++hits_[index];
                missGrace_[index] = (hits_[index] >= reqHits) ? (isBassStr ? 3u : 2u) : 0u;
                if (smoothHz_[index] <= 0.0 || stage1Hz_[index] <= 0.0) {
                    stage1Hz_[index] = hz;
                    smoothHz_[index] = hz;
                } else {
                    stage1Hz_[index] += (hz - stage1Hz_[index]) * poleAlpha;
                    smoothHz_[index] += (stage1Hz_[index] - smoothHz_[index]) * poleAlpha;
                }
                if (hits_[index] < reqHits) continue;
                if (i - begin == 1) result.strings[index] = tracked(smoothHz_[index], targets_[index]);
                else result.strings[index].detection = Detection::ambiguous;
            }
        }
        // Extra handling-thump guard: an isolated 1-string brief bump from complete silence with poor coverage is suppressed
        if (!wasAnyActive && found == 1 && frame.bgNoiseRatio >= 0.30 && voices[0].coherence < 0.18) {
            const std::size_t sIdx = voices[0].slot;
            if (hits_[sIdx] < 3) {
                result.strings[sIdx] = {Detection::missing, targets_[sIdx], 0.0, 0.0};
            }
        }

        for (std::size_t i = 0; i < count_; ++i) {
            if (!reproduced[i]) {
                if (missGrace_[i] > 0 && smoothHz_[i] > 0.0) {
                    --missGrace_[i];
                    result.strings[i] = tracked(smoothHz_[i], targets_[i]);
                } else {
                    hits_[i] = 0;
                    lastHz_[i] = 0.0;
                    smoothHz_[i] = 0.0;
                }
            }
        }
        if (found == 1) learn(voices.front(), frame.strongest);
    }

private:
    void configureTargets(const Config& config, bool preserveUnchanged) {
        const std::size_t nextCount = (config.mode == Mode::poly)
            ? std::min(config.stringCount, maxPolyStrings)
            : 0;
        std::array<unsigned, maxPolyStrings> nextHits{};
        std::array<unsigned, maxPolyStrings> nextMissGrace{};
        std::array<double, maxPolyStrings> nextLastHz{};
        std::array<double, maxPolyStrings> nextStage1Hz{};
        std::array<double, maxPolyStrings> nextSmoothHz{};
        std::array<Profile, maxPolyStrings> nextProfiles{};

        if (preserveUnchanged && nextCount == count_) {
            for (std::size_t i = 0; i < nextCount; ++i) {
                if (targets_[i] > 0.0 && config.targetsHz[i] > 0.0 &&
                    std::abs(cents(config.targetsHz[i], targets_[i])) < 0.05) {
                    nextHits[i] = hits_[i];
                    nextMissGrace[i] = missGrace_[i];
                    nextLastHz[i] = lastHz_[i];
                    nextStage1Hz[i] = stage1Hz_[i];
                    nextSmoothHz[i] = smoothHz_[i];
                    nextProfiles[i] = profiles_[i];
                }
            }
        }

        count_ = nextCount;
        targets_.fill(0.0);
        for (std::size_t i = 0; i < count_; ++i) {
            targets_[i] = config.targetsHz[i];
            order_[i] = i;
        }
        std::stable_sort(order_.begin(), order_.begin() + count_,
            [&](std::size_t a, std::size_t b) { return targets_[a] < targets_[b]; });
        hits_ = nextHits;
        missGrace_ = nextMissGrace;
        lastHz_ = nextLastHz;
        stage1Hz_ = nextStage1Hz;
        smoothHz_ = nextSmoothHz;
        profiles_ = nextProfiles;
    }

    Partials subtractShared(const Fit& fit, const PeakFrame& frame,
                            const std::array<Voice, maxPolyStrings>& voices, std::size_t count) const {
        Partials residual{};
        for (std::size_t i = 0; i < fit.peaks.size(); ++i) {
            const auto* peak = fit.peaks[i];
            if (!peak) continue;
            double sharedPower = 0.0;
            for (std::size_t j = 0; j < count; ++j) {
                const auto& voice = voices[j];
                const double ratio = peak->hz / voice.hz;
                if (ratio < 1.5 || ratio >= 32.5) continue;
                const int harmonic = static_cast<int>(std::lround(ratio));
                const double tolerance = std::max(frame.bin * 1.18,
                    peak->hz * (0.0035 + 0.0002 * harmonic));
                if (std::abs(peak->hz - voice.hz * harmonic) < tolerance) {
                    const double estimate = expectedPartial(voice, profiles_[voice.slot], harmonic);
                    sharedPower += estimate * estimate;
                }
            }
            residual[i] = std::max(0.0, peak->amplitude - std::sqrt(sharedPower));
        }
        return residual;
    }

    void learn(const Voice& voice, double strongest) {
        const auto* fundamental = voice.fit.peaks[0];
        if (voice.coherence <= 0.975 || !fundamental || fundamental->amplitude <= strongest * 0.17) return;
        auto& profile = profiles_[voice.slot];
        for (std::size_t i = 0; i < profile.ratios.size(); ++i) {
            const auto* peak = voice.fit.peaks[i];
            const double ratio = peak ? peak->amplitude / fundamental->amplitude : 0.0;
            profile.ratios[i] = profile.learned ? 0.90 * profile.ratios[i] + 0.10 * ratio : ratio;
        }
        profile.learned = true;
    }

    std::array<double, maxPolyStrings> targets_{};
    std::size_t count_ = 0;
    std::array<std::size_t, maxPolyStrings> order_{};
    std::array<unsigned, maxPolyStrings> hits_{};
    std::array<unsigned, maxPolyStrings> missGrace_{};
    std::array<double, maxPolyStrings> lastHz_{};
    std::array<double, maxPolyStrings> stage1Hz_{};
    std::array<double, maxPolyStrings> smoothHz_{};
    std::array<Profile, maxPolyStrings> profiles_{};
};

// ============================================================================
// Clean-Room 4-Track Heterodyne Lock-In Amplifier (1f, 2f, 3f, 4f)
// Demodulates incoming decimated PCM directly against absolute-sample-clock
// reference oscillators exp(-j * 2*pi * m * f_target * t), followed by an exact
// 1-period sliding comb null filter (zeros all other harmonics k != m) and a
// causal 2-pole complex low-pass (+-72 cents passband) + sub-hop phase unwrapper.
// ============================================================================
class LockInStrobeBank {
public:
    static constexpr std::size_t kMaxComb = 512;
    static constexpr std::size_t kSubStep = 30;  // 2.5 ms @ 12 kHz -> 400 Hz sub-rate (zero 60fps strobe aliasing)

    void reset() noexcept {
        targetF0_ = 0.0;
        lastProcessedEnd_ = 0;
        samplesOnTarget_ = 0;
        combLen_ = 64;
        combHead_ = 0;
        subCounter_ = 0;
        for (std::size_t m = 0; m < harmonicCount; ++m) {
            sumRe_[m] = sumIm_[m] = 0.0;
            w1Re_[m] = w1Im_[m] = w2Re_[m] = w2Im_[m] = 0.0;
            prevPsi_[m] = 0.0;
            hasPrevPsi_[m] = false;
            omega1_[m] = omega2_[m] = 0.0;
            coh_[m] = 0.0;
            confidence_[m] = 0.0;
            mag_[m] = 0.0;
            cents_[m] = 0.0;
        }
    }

    bool isLockedTo(double targetF0) const noexcept {
        return targetF0_ > 0.0 && targetF0 > 0.0 && std::abs(cents(targetF0, targetF0_)) <= 6.0;
    }

    double maxConfidence() const noexcept {
        double best = 0.0;
        for (double c : confidence_) best = std::max(best, c);
        return best;
    }

    double trackConfidence(std::size_t idx) const noexcept { return confidence_[idx]; }
    double trackCents(std::size_t idx) const noexcept { return cents_[idx]; }
    double trackPhaseRad(std::size_t idx) const noexcept { return strobePhase_[idx]; }
    double trackMagnitude(std::size_t idx) const noexcept { return mag_[idx]; }

    void stepHop(double targetF0,
                 const std::array<float, ringSize>& ring,
                 std::uint64_t end,
                 std::size_t hop,
                 double rate,
                 ResponseMode resp,
                 InputProfile profile,
                 double baseGate) noexcept {
        if (targetF0 <= 0.0 || rate <= 1000.0 || end == 0) return;

        const bool sameTarget = isLockedTo(targetF0);
        std::uint64_t startSample = (end > hop) ? (end - hop) : 0;

        if (!sameTarget) {
            targetF0_ = targetF0;
            combLen_ = static_cast<std::size_t>(std::clamp<long>(std::lround(rate / targetF0_), 6, static_cast<long>(kMaxComb)));
            combHead_ = 0;
            samplesOnTarget_ = 0;
            subCounter_ = 0;
            for (std::size_t m = 0; m < harmonicCount; ++m) {
                combRingRe_[m].fill(0.0f);
                combRingIm_[m].fill(0.0f);
                sumRe_[m] = sumIm_[m] = 0.0;
                w1Re_[m] = w1Im_[m] = w2Re_[m] = w2Im_[m] = 0.0;
                prevPsi_[m] = 0.0;
                hasPrevPsi_[m] = false;
                omega1_[m] = omega2_[m] = 0.0;
                coh_[m] = 0.0;
                confidence_[m] = 0.0;
                mag_[m] = 0.0;
                cents_[m] = 0.0;
            }
            // Pre-warm across ~80 ms of the already-buffered note in ring_ so lock-in has 0 ms cold-start lag!
            const std::uint64_t preWarm = std::min<std::uint64_t>(end, std::max<std::size_t>(hop, std::min<std::size_t>(960, combLen_ * 3)));
            startSample = end - preWarm;
        } else {
            targetF0_ = targetF0;
            if (lastProcessedEnd_ > 0 && end > lastProcessedEnd_ && (end - lastProcessedEnd_) <= hop * 4) {
                startSample = lastProcessedEnd_;
            }
        }
        lastProcessedEnd_ = end;

        (void)profile;
        const double tauOmega = (resp == ResponseMode::fast) ? 0.022 : (resp == ResponseMode::stable ? 0.045 : 0.032);
        const double dtSub = static_cast<double>(kSubStep) / rate;
        const double alphaOmega = 1.0 - std::exp(-dtSub / tauOmega);
        const double invComb = 1.0 / static_cast<double>(combLen_);

        std::array<double, harmonicCount> phaseInc{};
        std::array<double, harmonicCount> alphaIq{};
        std::array<bool, harmonicCount> activeBand{};
        for (std::size_t m = 0; m < harmonicCount; ++m) {
            const double fm = targetF0_ * static_cast<double>(m + 1);
            activeBand[m] = (fm < rate * 0.45);
            phaseInc[m] = tau * fm / rate;
            // +-74 cent single-track lock-in passband around m * targetF0
            const double fcIq = std::clamp(0.044 * fm, 2.8, 22.0);
            alphaIq[m] = 1.0 - std::exp(-tau * fcIq / rate);
        }

        // Initialize or keep continuous sample-clock oscillator phase
        for (std::uint64_t s = startSample; s < end; ++s) {
            const double x = static_cast<double>(ring[s & (ringSize - 1)]);
            for (std::size_t m = 0; m < harmonicCount; ++m) {
                if (!activeBand[m]) continue;
                oscPhase_[m] += phaseInc[m];
                if (oscPhase_[m] >= tau) oscPhase_[m] -= tau;
                const double zRe =  x * std::cos(oscPhase_[m]);
                const double zIm = -x * std::sin(oscPhase_[m]);

                const double oldRe = static_cast<double>(combRingRe_[m][combHead_]);
                const double oldIm = static_cast<double>(combRingIm_[m][combHead_]);
                combRingRe_[m][combHead_] = static_cast<float>(zRe);
                combRingIm_[m][combHead_] = static_cast<float>(zIm);
                sumRe_[m] += zRe - oldRe;
                sumIm_[m] += zIm - oldIm;

                const double uRe = sumRe_[m] * invComb;
                const double uIm = sumIm_[m] * invComb;
                w1Re_[m] += alphaIq[m] * (uRe - w1Re_[m]);
                w1Im_[m] += alphaIq[m] * (uIm - w1Im_[m]);
                w2Re_[m] += alphaIq[m] * (w1Re_[m] - w2Re_[m]);
                w2Im_[m] += alphaIq[m] * (w1Im_[m] - w2Im_[m]);
            }
            if (++combHead_ >= combLen_) combHead_ = 0;
            ++samplesOnTarget_;

            if (++subCounter_ >= kSubStep) {
                subCounter_ = 0;
                if (samplesOnTarget_ < combLen_) continue;
                for (std::size_t m = 0; m < harmonicCount; ++m) {
                    if (!activeBand[m]) {
                        confidence_[m] = 0.0;
                        continue;
                    }
                    const double mag = 2.0 * std::hypot(w2Re_[m], w2Im_[m]);
                    mag_[m] = 0.82 * mag_[m] + 0.18 * mag;
                    const double psi = std::atan2(w2Im_[m], w2Re_[m]);
                    if (!hasPrevPsi_[m]) {
                        prevPsi_[m] = psi;
                        hasPrevPsi_[m] = true;
                        continue;
                    }
                    const double dPsi = std::remainder(psi - prevPsi_[m], tau);
                    prevPsi_[m] = psi;

                    const double instOmega = dPsi / dtSub;
                    omega1_[m] += alphaOmega * (instOmega - omega1_[m]);
                    omega2_[m] = omega1_[m];

                    const double phaseResidual = std::clamp(dPsi - omega2_[m] * dtSub, -3.14159265, 3.14159265);
                    coh_[m] = 0.90 * coh_[m] + 0.10 * std::cos(phaseResidual);

                    const double ampGate = std::clamp((mag_[m] - baseGate * 0.14) / std::max(1e-7, baseGate * 0.36), 0.0, 1.0);
                    const double cohConf = std::clamp((coh_[m] - 0.36) / 0.46, 0.0, 1.0);
                    confidence_[m] = ampGate * cohConf;

                    const double fm = targetF0_ * static_cast<double>(m + 1);
                    const double df = omega2_[m] / tau;
                    const double ratio = std::clamp(1.0 + df / std::max(1.0, fm), 0.90, 1.10);
                    cents_[m] = 1200.0 * std::log2(ratio);

                    // Advance continuous demodulated strobe phase smoothly
                    strobePhase_[m] = std::remainder(strobePhase_[m] + omega2_[m] * dtSub, tau);
                }
            }
        }
    }

    // Blends active lock-in tracks (de-stretched by measured harmonic offsets) into a single ultra-steady fundamental cent offset
    bool blendedFundamentalCents(const std::array<double, harmonicCount>& stretchCents,
                                 double& outCents,
                                 double& outWeight) const noexcept {
        double wSum = 0.0;
        double cSum = 0.0;
        double bestConf = 0.0;
        for (std::size_t m = 0; m < harmonicCount; ++m) {
            const double conf = confidence_[m];
            if (conf < 0.38) continue;
            bestConf = std::max(bestConf, conf);
            const double w = (mag_[m] + 1e-6) * (conf * conf) / std::pow(static_cast<double>(m + 1), 1.15);
            wSum += w;
            cSum += w * (cents_[m] - stretchCents[m]);
        }
        if (wSum <= 0.0) {
            outWeight = 0.0;
            return false;
        }
        outCents = cSum / wSum;
        outWeight = std::clamp((bestConf - 0.38) / 0.42, 0.0, 0.86);
        return true;
    }

private:
    double targetF0_ = 0.0;
    std::uint64_t lastProcessedEnd_ = 0;
    std::size_t samplesOnTarget_ = 0;
    std::size_t combLen_ = 64;
    std::size_t combHead_ = 0;
    std::size_t subCounter_ = 0;

    std::array<std::array<float, kMaxComb>, harmonicCount> combRingRe_{};
    std::array<std::array<float, kMaxComb>, harmonicCount> combRingIm_{};
    std::array<double, harmonicCount> oscPhase_{};
    std::array<double, harmonicCount> sumRe_{}, sumIm_{};
    std::array<double, harmonicCount> w1Re_{}, w1Im_{}, w2Re_{}, w2Im_{};
    std::array<double, harmonicCount> prevPsi_{};
    std::array<bool, harmonicCount> hasPrevPsi_{};
    std::array<double, harmonicCount> omega1_{}, omega2_{};
    std::array<double, harmonicCount> coh_{}, confidence_{}, mag_{}, cents_{}, strobePhase_{};
};

Config validate(Config config) {
    if (config.sampleRate < 8000 || config.sampleRate > 192000 ||
        !std::isfinite(config.referenceHz) ||
        config.referenceHz < minReferenceHz || config.referenceHz > maxReferenceHz ||
        !std::isfinite(config.gateDbfs) || config.gateDbfs > 0.0 || config.gateDbfs < -120.0 ||
        !std::isfinite(config.lockedTargetHz) || config.lockedTargetHz < 0.0 ||
        !std::isfinite(config.monoSnapRangeCents) || config.monoSnapRangeCents < 0.0) {
        throw std::invalid_argument("invalid sample rate, A4 reference, gate, or lock parameter");
    }
    if (config.mode == Mode::poly) {
        if (config.stringCount < 2 || config.stringCount > maxPolyStrings) {
            throw std::invalid_argument("POLY requires two to eight strings");
        }
    } else if (config.stringCount > maxMonoStrings) {
        throw std::invalid_argument("MONO supports at most 49 preset string targets");
    }

    const double limit = std::min(maxAnalysisHz, config.sampleRate * 0.40);
    if (config.lockedTargetHz > 0.0 &&
        (config.lockedTargetHz < minAnalysisHz || config.lockedTargetHz > limit)) {
        throw std::invalid_argument("locked target Hz is outside the supported input range");
    }
    for (std::size_t i = 0; i < config.stringCount; ++i) {
        const double hz = config.targetsHz[i];
        if (!std::isfinite(hz) || hz < minAnalysisHz || hz > limit) {
            throw std::invalid_argument("string target is outside the supported input range");
        }
    }
    return config;
}

bool computeLowPolyWindow(const Config& config) noexcept {
    const double thresh = (config.mode == Mode::poly) ? 61.0 : lowWindowHz;
    const std::size_t n = std::min(config.stringCount, maxMonoStrings);
    for (std::size_t i = 0; i < n; ++i) {
        if (config.targetsHz[i] > 0.0 && config.targetsHz[i] < thresh) return true;
    }
    if (config.lockedTargetHz > 0.0 && config.lockedTargetHz < thresh) return true;
    return false;
}

double computeEffectiveLowerHz(const Config& config) noexcept {
    if (config.mode == Mode::mono && config.lockedTargetHz > 0.0) {
        return std::max(minAnalysisHz, config.lockedTargetHz * 0.50);
    }
    if (config.stringCount > 0) {
        double minTarget = config.targetsHz[0];
        for (std::size_t i = 1; i < config.stringCount; ++i) {
            if (config.targetsHz[i] > 0.0) minTarget = std::min(minTarget, config.targetsHz[i]);
        }
        if (minTarget > 0.0) return std::max(minAnalysisHz, minTarget * 0.74);
    }
    // Chromatic built-in mic floor at 26.5 Hz covers 88-key Piano A0 (27.50 Hz) & 5-string Bass B0 (30.87 Hz)
    // while blocking <25 Hz desk/hand/footstep infrasonic thumps; piezo/pickup keeps full 16.0 Hz sub-contrabass range.
    return (config.inputProfile == InputProfile::mic) ? 26.5 : minAnalysisHz;
}

bool isHarmonicRelation(double hzA, double hzB, double tolCents = 55.0) noexcept {
    if (hzA <= 0.0 || hzB <= 0.0) return false;
    for (int m : {1, 2, 3, 4}) {
        if (std::abs(cents(hzA, hzB * static_cast<double>(m))) <= tolCents) return true;
        if (m >= 2 && std::abs(cents(hzB, hzA * static_cast<double>(m))) <= tolCents) return true;
    }
    return false;
}

}  // namespace

class Tuner::Impl {
public:
    explicit Impl(Config config)
        : config_(validate(config)),
          factor_(std::max(1, config_.sampleRate / 12000)),
          rate_(config_.sampleRate / static_cast<double>(factor_)),
          hop_(static_cast<std::size_t>(std::lround(rate_ / 42.0))),
          gate_(std::pow(10.0, config_.gateDbfs / 20.0)),
          strings_(config_),
          filter_(factor_ == 1 ? 1 : 16 * factor_ + 1),
          delay_(filter_.size()),
          useLowPolyWindow_(computeLowPolyWindow(config_)) {
        buildDecimationFilter();
    }

    void updateConfig(Config next) {
        next = validate(next);
        if (next.sampleRate != config_.sampleRate) {
            const bool keepMute = muted_;
            config_ = next;
            factor_ = std::max(1, config_.sampleRate / 12000);
            rate_ = config_.sampleRate / static_cast<double>(factor_);
            hop_ = static_cast<std::size_t>(std::lround(rate_ / 42.0));
            gate_ = std::pow(10.0, config_.gateDbfs / 20.0);
            filter_.assign(factor_ == 1 ? 1 : 16 * factor_ + 1, 0.0);
            delay_.assign(filter_.size(), 0.0f);
            buildDecimationFilter();
            strings_.updateConfig(config_);
            useLowPolyWindow_ = computeLowPolyWindow(config_);
            reset();
            muted_ = keepMute;
            return;
        }

        const Mode prevMode = config_.mode;
        config_ = next;
        gate_ = std::pow(10.0, config_.gateDbfs / 20.0);
        useLowPolyWindow_ = computeLowPolyWindow(config_);
        strings_.updateConfig(config_);
        if (prevMode != config_.mode) {
            clearMonoTrackState();
        }
    }

    const Config& config() const noexcept { return config_; }

    void setMuted(bool muted) noexcept {
        if (muted && !muted_) {
            strings_.lostSignal();
            clearMonoTrackState();
        }
        muted_ = muted;
    }

    bool isMuted() const noexcept { return muted_; }

    template <typename EmitFn>
    void pushImpl(const float* pcm, std::size_t count, EmitFn&& emit) {
        for (std::size_t i = 0; i < count; ++i) {
            const float clean = std::isfinite(pcm[i]) ? std::clamp(pcm[i], -1.0f, 1.0f) : 0.0f;
            const double absSample = std::abs(static_cast<double>(clean));
            hopPeak_ = std::max(hopPeak_, absSample);
            if (absSample >= 0.999) hopClipped_ = true;

            delay_[delayIndex_] = clean;
            if (++delayIndex_ == delay_.size()) delayIndex_ = 0;
            if (++inputSamples_ % factor_ != 0) continue;

            std::size_t index = delayIndex_;
            double filtered = 0.0;
            for (double tap : filter_) {
                if (index == 0) index = delay_.size();
                filtered += tap * delay_[--index];
            }
            ring_[end_++ & (ringSize - 1)] = static_cast<float>(filtered);
            hopSum_ += filtered;
            energy_ += filtered * filtered;
            if (end_ % hop_ == 0) {
                const double hopMean = hopSum_ / static_cast<double>(hop_);
                const double acVariance = std::max(0.0, energy_ / static_cast<double>(hop_) - hopMean * hopMean);
                const double rms = std::sqrt(acVariance);
                const double peak = hopPeak_;
                const bool clipped = hopClipped_;
                hopSum_ = 0.0;
                energy_ = 0.0;
                hopPeak_ = 0.0;
                hopClipped_ = false;
                emit(analyse(rms, peak, clipped));
            }
        }
    }

    void push(const float* pcm, std::size_t count, const Receiver& receive) {
        if ((!pcm && count) || !receive) throw std::invalid_argument("PCM buffer and receiver required");
        pushImpl(pcm, count, receive);
    }

    void push(const float* pcm, std::size_t count, FrameCallback callback, void* userData) {
        if ((!pcm && count) || !callback) throw std::invalid_argument("PCM buffer and callback required");
        pushImpl(pcm, count, [&](const Frame& frame) { callback(frame, userData); });
    }

    void reset() {
        ring_.fill(0.0f);
        std::fill(delay_.begin(), delay_.end(), 0.0f);
        short_.reset();
        middle_.reset();
        long_.reset();
        ultra_.reset();
        nsdf_.reset();
        strings_.reset();
        sequence_ = inputSamples_ = end_ = 0;
        delayIndex_ = 0;
        prevRms_ = envRms_ = prevHighBandRms_ = prevCleanSpecRms_ = lastBgNoiseRatio_ = hopSum_ = energy_ = hopPeak_ = 0.0;
        releaseAnchorHz_ = releaseRms_ = 0.0;
        releaseCooldownHops_ = polyFreezeTailHops_ = 0;
        hopClipped_ = false;
        clearMonoTrackState();
    }

private:
    struct MonoCandidate {
        bool valid = false;
        double hz = 0.0;
        double targetHz = 0.0;
        double clarity = 0.0;
        double cov = 0.0;
        int matchedString = -1;
    };

    void clearMonoTrackState() noexcept {
        if (anchorMonoHz_ > 0.0) {
            releaseAnchorHz_ = anchorMonoHz_;
            releaseRms_ = std::max(prevCleanSpecRms_, 1e-6);
            releaseCooldownHops_ = 46;
        }
        lastMonoHz_ = 0.0;
        anchorMonoHz_ = 0.0;
        settledMonoHz_ = 0.0;
        peakNoteRms_ = 0.0;
        prevTailRms_ = 0.0;
        deepTailFlatHops_ = 0;
        lastTargetHz_ = 0.0;
        lastClarity_ = 0.0;
        lastMatchedString_ = -1;
        pendingMonoHz_ = 0.0;
        pendingStreak_ = 0;
        acqCount_ = 0;
        acqBuf_.fill(0.0);
        monoHoldGrace_ = 0;
        attackBlankHops_ = 0;
        onsetActiveHops_ = 0;
        repluckClampHops_ = 0;
        sustainHops_ = 0;
        pitchHistCount_ = 0;
        pitchHistHead_ = 0;
        noteTrackHops_ = 0;
        filtStage1Cents_ = 0.0;
        filtStage2Cents_ = 0.0;
        filtTargetHz_ = 0.0;
        harmonicStretchCents_.fill(0.0);
        pitchHist_.fill(0.0);
        lockIn_.reset();
        lastHarmonics_ = {};
        populateEmptyHarmonics(lastHarmonics_);
    }

    static void populateEmptyHarmonics(std::array<Harmonic, harmonicCount>& h) noexcept {
        for (std::size_t i = 0; i < harmonicCount; ++i) {
            h[i] = {Detection::missing, static_cast<unsigned>(i + 1), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
        }
    }

    void buildDecimationFilter() {
        if (factor_ == 1) {
            filter_[0] = 1.0;
            return;
        }
        const double cutoff = 0.445 / factor_;
        const auto middle = filter_.size() / 2;
        double sum = 0.0;
        for (std::size_t i = 0; i < filter_.size(); ++i) {
            const double x = static_cast<double>(i) - middle;
            const double sinc = x == 0 ? 2.0 * cutoff : std::sin(tau * cutoff * x) / (tau * x / 2.0);
            filter_[i] = sinc * (0.54 - 0.46 * std::cos(tau * i / (filter_.size() - 1)));
            sum += filter_[i];
        }
        for (auto& tap : filter_) tap /= sum;
    }

    bool resolveMonoTarget(double hz, double& outTargetHz, int& outMatchedString) const {
        if (config_.mode == Mode::mono && config_.lockedTargetHz > 0.0) {
            const double diff = std::abs(cents(hz, config_.lockedTargetHz));
            if (config_.monoSnapRangeCents > 0.0 && diff > config_.monoSnapRangeCents) return false;
            outTargetHz = config_.lockedTargetHz;
            outMatchedString = -1;
            for (std::size_t i = 0; i < config_.stringCount; ++i) {
                if (std::abs(cents(config_.targetsHz[i], config_.lockedTargetHz)) < 0.05) {
                    outMatchedString = static_cast<int>(i);
                    break;
                }
            }
            return true;
        }

        if (config_.stringCount > 0) {
            std::size_t bestIdx = 0;
            double bestAbs = std::abs(cents(hz, config_.targetsHz[0]));
            for (std::size_t i = 1; i < config_.stringCount; ++i) {
                const double c = std::abs(cents(hz, config_.targetsHz[i]));
                if (c < bestAbs - 1e-6) {
                    bestAbs = c;
                    bestIdx = i;
                }
            }
            if (config_.monoSnapRangeCents > 0.0 && bestAbs > config_.monoSnapRangeCents) return false;
            outTargetHz = config_.targetsHz[bestIdx];
            outMatchedString = static_cast<int>(bestIdx);
            return true;
        }

        const double semitones = std::round(12.0 * std::log2(hz / config_.referenceHz));
        outTargetHz = config_.referenceHz * std::exp2(semitones / 12.0);
        outMatchedString = -1;
        return true;
    }

    static bool candIsSubLow(double hz) noexcept { return hz < 32.0; }

    double minDistanceToTargets(double hz) const noexcept {
        if (config_.mode == Mode::mono && config_.lockedTargetHz > 0.0) {
            return std::abs(cents(hz, config_.lockedTargetHz));
        }
        double best = 1e9;
        for (std::size_t i = 0; i < config_.stringCount; ++i) {
            best = std::min(best, std::abs(cents(hz, config_.targetsHz[i])));
        }
        return best;
    }

    // Disambiguates true low wound strings (6E2, 5A2, Bass) whose 2f/3f/4f overtones are stronger than 1f,
    // EVEN when 3*5A2 (330 Hz) or 4*6E2 (329.6 Hz) lands directly on top of 1st string E4 (329.63 Hz)!
    double disambiguateSubHarmonic(double candHz,
                                   double candClarity,
                                   const NsdfResult& nsdf,
                                   const PeakFrame& peaks,
                                   double lowerHz) const {
        const bool hasTargets = (config_.stringCount > 0) || (config_.mode == Mode::mono && config_.lockedTargetHz > 0.0);
        const auto* candPk = nearestPeak(peaks, candHz, std::max(peaks.bin * 1.2, candHz * 0.025));
        const double candAmp = candPk ? candPk->amplitude : 0.0;
        double bestHz = candHz;
        double bestMetric = 0.0;

        for (int div : {2, 3, 4, 5, 6}) {
            const double subHz = candHz / static_cast<double>(div);
            if (subHz < lowerHz) continue;
            // Divisors 5 & 6 recover phone-mic Bass fundamentals (B0..D#2 < 78 Hz) where 5f/6f dominate 1f/2f!
            if (div >= 5 && subHz >= 78.0) continue;
            if (hasTargets && minDistanceToTargets(subHz) > 80.0) continue;

            const double subClarity = nsdf_.clarityNearHz(nsdf, subHz, 45.0);
            const std::size_t fitHarmCnt = (subHz < 85.0) ? 14 : 12;
            const std::size_t scanHarmCnt = (subHz < 85.0) ? 12 : 10;
            const Fit subFit = fitAt(subHz, peaks, fitHarmCnt);

            int nonMultStrong = 0;
            int nonMultMild = 0;
            double nonMultSnrSum = 0.0;
            for (std::size_t i = 0; i < scanHarmCnt; ++i) {
                const int h = static_cast<int>(i + 1);
                if ((h % div) == 0) continue;  // Skip harmonics shared with candHz!
                const auto* p = subFit.peaks[i];
                if (!p) continue;
                // Require genuine partial amplitude relative to candHz (blocks random background speckles from dividing 1E4 -> 5A2/6E2!)
                if (candAmp > 0.0 && p->amplitude < candAmp * 0.11) continue;
                if (p->snr >= 3.35) ++nonMultStrong;
                if (p->snr >= 2.55) {
                    ++nonMultMild;
                    nonMultSnrSum += (p->snr - 2.0) / std::sqrt(static_cast<double>(h));
                }
            }

            const bool orphanOvertone = hasTargets &&
                                        minDistanceToTargets(candHz) > 82.0 &&
                                        minDistanceToTargets(subHz) <= 75.0 &&
                                        (subClarity >= 0.42 || subFit.snrCount >= 1);

            const bool strongerSubPeriod = (candClarity > 0.0 && subClarity > candClarity + 0.012 && nonMultMild >= 1);

            const bool provenSubSeries = (nonMultStrong >= 1 && nonMultMild >= 2 && (subClarity >= candClarity * 0.76 || candHz > 200.0)) ||
                                         (nonMultStrong >= 2 && nonMultSnrSum >= 3.2);

            if (orphanOvertone || strongerSubPeriod || provenSubSeries) {
                const double metric = subClarity * 4.0 + nonMultSnrSum + (orphanOvertone ? 2.0 : 0.0);
                if (metric > bestMetric) {
                    bestMetric = metric;
                    const double refined = estimateHz(subFit);
                    bestHz = (std::abs(cents(refined, subHz)) <= 35.0) ? refined : subHz;
                }
            }
        }
        return bestHz;
    }

    // Sustaining Harmonic Continuity Tracker:
    // Tracks surviving harmonics (1f..6f) + NSDF period down to SNR ~2.55 / Clarity >= 0.40 without overtone flips!
    MonoCandidate evaluateSustainingHold(const NsdfResult& nsdf,
                                         const PeakFrame& peaks,
                                         double heldHz,
                                         double lowerHz) const {
        MonoCandidate out;
        if (heldHz <= 0.0) return out;

        const bool strongMode = (config_.noiseSuppression == NoiseSuppression::strong);
        const bool isPickup = (config_.inputProfile == InputProfile::pickup);
        const double heldClarity = nsdf_.clarityNearHz(nsdf, heldHz, 55.0);
        const std::size_t maxHoldHarm = (heldHz < 130.0) ? 10 : 6;
        const Fit fit = fitAt(heldHz, peaks, std::max<std::size_t>(10, maxHoldHarm));

        double weightedHzSum = 0.0;
        double weightSum = 0.0;
        double coherentWeightSum = 0.0;
        double bestPartialSnr = 0.0;
        int validPartialCnt = 0;
        int coherentPartialCnt = 0;
        int strongPartialCnt = 0;
        const double minPartSnr = strongMode ? 2.55 : (isPickup ? 2.50 : 2.30);
        const bool has1f = (fit.peaks[0] && fit.peaks[0]->snr >= (strongMode ? 2.85 : (isPickup ? 2.75 : 2.50)) &&
                            std::abs(cents(fit.peaks[0]->hz, heldHz)) <= 48.0);
        for (std::size_t i = 0; i < maxHoldHarm; ++i) {
            const auto* p = fit.peaks[i];
            if (!p || p->snr < minPartSnr) continue;
            const double k = static_cast<double>(i + 1);
            const double estF0 = p->hz / k;
            if (std::abs(cents(estF0, heldHz)) > 48.0) continue;
            ++validPartialCnt;
            if (p->snr >= 3.65) ++strongPartialCnt;
            bestPartialSnr = std::max(bestPartialSnr, p->snr);
            const double ex = p->snr - 1.75;
            const double w = (ex * ex * (0.4 + 0.6 * p->coherence)) / std::pow(k, 1.40);
            weightedHzSum += estF0 * w;
            weightSum += w;
            if (p->coherence >= 0.52) {
                ++coherentPartialCnt;
                coherentWeightSum += (ex * p->coherence) / std::pow(k, 0.45);
            }
        }

        const double minHoldClarity = strongMode ? 0.44 : (isPickup ? 0.43 : 0.38);
        const bool aliveByNsdf = (heldClarity >= minHoldClarity && bestPartialSnr >= (strongMode ? 2.55 : 2.28)) ||
                                 (heldClarity >= (strongMode ? 0.60 : 0.50) && validPartialCnt >= 1);
        const bool aliveByPhase = (bestPartialSnr >= (strongMode ? 2.95 : 2.50) && weightSum > 0.22);
        // Subharmonic phase-coherent stack keeps 6E2/5A2/Bass alive through 2f..8f even when 50-130 Hz fan roar buries 1f!
        const bool aliveByCoherentStack = (coherentPartialCnt >= 2 && coherentWeightSum >= (strongMode ? 1.25 : 0.95));
        const bool aliveByLockIn = (lastTargetHz_ > 0.0 && lockIn_.isLockedTo(lastTargetHz_) &&
                                    lockIn_.maxConfidence() >= (strongMode ? 0.55 : 0.48) && validPartialCnt >= 1);
        if (!aliveByNsdf && !aliveByPhase && !aliveByCoherentStack && !aliveByLockIn) return out;

        double refinedHz = heldHz;
        double nsdfNearHeld = 0.0;
        for (const auto& km : nsdf.maxima) {
            if (std::abs(cents(km.hz, heldHz)) <= 42.0) {
                nsdfNearHeld = km.hz;
                break;
            }
        }
        if (has1f || validPartialCnt >= 2) {
            const double phaseHz = estimateHz(fit);
            if (std::abs(cents(phaseHz, heldHz)) <= 48.0) {
                const double binsPerHarm = heldHz / std::max(1e-6, peaks.bin);
                if (heldHz < 98.0 && sustainHops_ < 16 && heldClarity >= 0.76 && nsdfNearHeld > 0.0 && binsPerHarm < 15.0) {
                    const double fillW = std::clamp((static_cast<double>(sustainHops_) - 8.0) / 8.0, 0.0, 1.0);
                    refinedHz = nsdfNearHeld * std::exp2((cents(phaseHz, nsdfNearHeld) * fillW) / 1200.0);
                } else {
                    refinedHz = phaseHz;
                }
            } else if (weightSum > 0.0) refinedHz = weightedHzSum / weightSum;
        } else if (weightSum > 0.0) {
            refinedHz = weightedHzSum / weightSum;
        } else {
            for (const auto& km : nsdf.maxima) {
                if (std::abs(cents(km.hz, heldHz)) <= 48.0) {
                    refinedHz = km.hz;
                    break;
                }
            }
        }
        if (refinedHz < lowerHz) return out;

        // Dying-Tail USB/Phase Spur Brake (Natural Downward Pluck-Relaxation Safe!):
        // Never compare against a sharp frame-0 pluck spike (+7..+11c): compare only against settledMonoHz_
        // in the true single-partial dying whisper (validPartialCnt <= 1 && deepTail), so 6E2/5A2 relaxing
        // naturally from +7c -> -3c sustains for its full 8-10s lifetime while +21.8c (333.8 Hz) USB spurs are blocked!
        const double refSettled = (settledMonoHz_ > 0.0) ? settledMonoHz_ : heldHz;
        const bool deepTail = (peakNoteRms_ > 0.0 && peaks.spectralRms < peakNoteRms_ * 0.14);
        if (std::abs(cents(refinedHz, heldHz)) > 11.0) {
            return out;
        }
        const bool decayedSingleTail = (strongPartialCnt <= 1) &&
            ((peakNoteRms_ > 0.0 && peaks.spectralRms < peakNoteRms_ * 0.24) || bestPartialSnr < 5.4);
        if ((validPartialCnt <= 1 && decayedSingleTail) || deepTail) {
            const double driftFromSettled = cents(refinedHz, refSettled);
            // Block sharp upward spur snaps (> +3.0c, e.g. +11.4c phase kick / +21.8c 333.8 Hz USB spur)
            // while allowing gentle natural downward string relaxation down to -8.5c!
            if (driftFromSettled > 3.0 || driftFromSettled < -8.5 || std::abs(cents(refinedHz, heldHz)) > 3.2) {
                return out;
            }
        }
        if (isPickup && validPartialCnt <= 1 && deepTail && deepTailFlatHops_ > 40) {
            return out;  // Break stationary ADC idle spur hold after real piezo string finished decaying
        }

        double targetHz = 0.0;
        int matchedStr = -1;
        if (!resolveMonoTarget(refinedHz, targetHz, matchedStr)) return out;

        const double snrClarity = std::clamp((bestPartialSnr - 2.1) / 8.0, 0.0, 1.0);
        out.valid = true;
        out.hz = refinedHz;
        out.targetHz = targetHz;
        out.clarity = std::clamp(std::max(heldClarity, snrClarity), 0.35, 1.0);
        out.cov = std::max(0.25, coverage(refinedHz, peaks, lowerHz * 0.90, true));
        out.matchedString = matchedStr;
        return out;
    }

    MonoCandidate evaluateFreshMono(const NsdfResult& nsdf,
                                    const PeakFrame& peaks,
                                    double lowerHz,
                                    double upperHz,
                                    double heldHz,
                                    bool onsetActive) const {
        MonoCandidate out;
        double coarseHz = 0.0;
        double clarity = 0.0;
        const bool strongMode = (config_.noiseSuppression == NoiseSuppression::strong);

        // Stage 1 Primary: Stationary-Whitened Band-Limited NSDF Periodicity Detector (16 Hz .. 1350 Hz)
        if (nsdf.valid && nsdf.clarity >= (strongMode ? 0.49 : 0.46)) {
            const double cand = disambiguateSubHarmonic(nsdf.hz, nsdf.clarity, nsdf, peaks, lowerHz);
            bool supportedBySpectrum = (cand < 32.0);
            if (!supportedBySpectrum) {
                const Fit chk = fitAt(cand, peaks, 8);
                const bool hasLowPartial = (chk.peaks[0] != nullptr) || (chk.peaks[1] != nullptr) || (chk.peaks[2] != nullptr);
                supportedBySpectrum = hasLowPartial && (hasUnitHarmonicGcd(chk.evidence) || chk.peaks[0] != nullptr || cand < 260.0);
            }
            if (supportedBySpectrum) {
                coarseHz = cand;
                clarity = std::max(nsdf.clarity, nsdf_.clarityNearHz(nsdf, coarseHz, 45.0));
            }
        }

        // Fallback / Ultra-High-Note (> 1200 Hz up to 4800 Hz, or extreme missing-1f) Spectral Fit
        if (coarseHz <= 0.0 && !peaks.peaks.empty()) {
            const double refRms = std::max(1e-9, peaks.spectralRms);
            if (peaks.strongest >= refRms * 0.19 || peaks.maxSnr >= 4.2) {
                const Fit specFit = monoFit(peaks, lowerHz, upperHz, config_.inputProfile);
                const bool passesCoherentStack = (specFit.coherentCount >= 3 && specFit.coherentScore >= (strongMode ? 4.8 : 4.0) &&
                                                  hasUnitHarmonicGcd(specFit.evidence));
                const bool passesSpec = passesCoherentStack ||
                                        (specFit.snrCount >= 3 && specFit.snrScore >= 4.8) ||
                                        (specFit.snrCount >= 2 && specFit.snrScore >= 6.0) ||
                                        (specFit.snrCount >= 1 && specFit.snrScore >= (strongMode ? 8.6 : 7.6));
                if (passesSpec) {
                    const double specHz = estimateHz(specFit);
                    if (specHz >= lowerHz) {
                        const double cand = disambiguateSubHarmonic(specHz, 0.0, nsdf, peaks, lowerHz);
                        const double nsdfAtCand = nsdf_.clarityNearHz(nsdf, cand, 55.0);
                        const Fit candFit = fitAt(cand, peaks, 10);
                        const bool lowStringCoherentOverNoise = (cand < 155.0 && candFit.coherentCount >= 3 &&
                                                                 candFit.coherentScore >= (strongMode ? 5.0 : 4.2) &&
                                                                 hasUnitHarmonicGcd(candFit.evidence));
                        if (cand > 1150.0 || nsdfAtCand >= (strongMode ? 0.40 : 0.36) ||
                            specFit.snrScore >= 14.0 || lowStringCoherentOverNoise) {
                            coarseHz = cand;
                            clarity = (cand > 1150.0)
                                ? std::clamp(0.42 + specFit.snrScore * 0.055, 0.52, 0.98)
                                : std::max(nsdfAtCand, std::clamp(0.36 + specFit.snrScore * 0.035, 0.42, 0.88));
                        }
                    }
                }
            }
        }

        if (coarseHz < lowerHz || coarseHz > upperHz) return out;

        // Guard against decaying-string overtone flip when heldCand dipped for 1 hop without an onset
        if (heldHz > 0.0 && !onsetActive) {
            for (int mult : {2, 3, 4}) {
                if (std::abs(cents(coarseHz, heldHz * static_cast<double>(mult))) <= 42.0) {
                    coarseHz /= static_cast<double>(mult);
                    break;
                }
            }
        }

        // Stage 2: Refine coarse fundamental to +-0.01 cent strobe precision via FFT Phase Vocoder.
        // For low bass (<95 Hz) during the initial window-fill hops (sustainHops_ < 16) where FFT harmonic spacing
        // (coarseHz / peaks.bin) is <14 bins, high-clarity time-domain NSDF has zero window-edge partial interference!
        const Fit refinedFit = fitAt(coarseHz, peaks, 12);
        double finalHz = coarseHz;
        if (refinedFit.snrCount >= 1 || (refinedFit.peaks[0] && refinedFit.peaks[0]->snr >= 2.5)) {
            const double phaseEst = estimateHz(refinedFit);
            if (std::abs(cents(phaseEst, coarseHz)) <= 42.0) {
                const double binsPerHarm = coarseHz / std::max(1e-6, peaks.bin);
                if (coarseHz < 98.0 && sustainHops_ < 16 && clarity >= 0.76 && binsPerHarm < 15.0) {
                    const double fillW = std::clamp((static_cast<double>(sustainHops_) - 8.0) / 8.0, 0.0, 1.0) *
                                         std::clamp((binsPerHarm - 5.0) / 10.0, 0.0, 1.0);
                    finalHz = coarseHz * std::exp2((cents(phaseEst, coarseHz) * fillW) / 1200.0);
                } else {
                    finalHz = phaseEst;
                }
            }
        }

        // Block isolated single-partial mechanical hum sitting inside broadband fan/appliance noise when idle:
        // Genuine pure tones (tuning fork, flute, sine calibrator) have high whitened purity or high clarity,
        // while plucked/bowed/reed instruments have >= 2 harmonics or a dynamic onset!
        const double harmRms = harmonicPowerRms(refinedFit, 10);
        const double rawPurity = harmRms / std::max(1e-9, peaks.rawSpectralRms);
        const double cleanPurity = harmRms / std::max(1e-9, peaks.spectralRms);
        // Reject single-bin turbulent fan/motor spikes even when narrowbandFluxJump tripped onsetActive!
        if (peaks.bgNoiseRatio >= 0.30 && refinedFit.snrCount <= 1 && !candIsSubLow(finalHz)) {
            if (config_.stringCount > 0 && heldHz <= 0.0 && minDistanceToTargets(finalHz) > 30.0) {
                return out;  // Real plucked strings have >=2 harmonics; off-target 1-bin spikes in fan roar are turbulence!
            }
            const bool highConfidencePure = (clarity >= (strongMode ? 0.84 : 0.80) &&
                                             (rawPurity >= 0.50 || (cleanPurity >= 0.62 && refinedFit.snrScore >= 5.5)));
            if (!highConfidencePure) return out;
        }
        if (!onsetActive && heldHz <= 0.0 && refinedFit.snrCount <= 1 && !candIsSubLow(finalHz)) {
            if (releaseCooldownHops_ > 0 && releaseAnchorHz_ > 0.0 &&
                std::abs(cents(finalHz, releaseAnchorHz_)) <= 75.0 &&
                peaks.spectralRms <= releaseRms_ * 1.65) {
                return out;  // Block non-rising single-partial dying residue / USB spur right after note release!
            }
            const bool isPickup = (config_.inputProfile == InputProfile::pickup);
            const double minIdlePureSnr = isPickup ? 8.5 : 3.8;
            const bool genuinePureTone = (!isPickup && rawPurity >= (strongMode ? 0.62 : 0.45) && clarity >= (strongMode ? 0.82 : 0.75) && refinedFit.snrScore >= 4.2) ||
                                         (cleanPurity >= (isPickup ? 0.78 : 0.58) && clarity >= (isPickup ? 0.88 : 0.76) && refinedFit.snrScore >= minIdlePureSnr && peaks.spectralRms >= gate_ * (isPickup ? 1.85 : 1.0));
            if (!genuinePureTone) return out;
        }

        const double rawCov = coverage(finalHz, peaks, lowerHz * 0.90, false);
        const double wCov = coverage(finalHz, peaks, lowerHz * 0.90, true);
        const double cov = std::max(rawCov, wCov);

        const double reqClarity = strongMode ? 0.67 : 0.65;
        const bool cleanPeriodicEntry = (clarity >= reqClarity && (peaks.maxSnr >= (strongMode ? 5.1 : 4.8) || candIsSubLow(finalHz)));
        const bool harmonicLineEntry = (clarity >= (strongMode ? 0.50 : 0.47) &&
                                        (refinedFit.snrScore >= (strongMode ? 5.0 : 4.5) ||
                                         (refinedFit.snrCount >= 2 && refinedFit.snrScore >= (strongMode ? 4.0 : 3.7))));
        const bool coherentStackEntry = (refinedFit.coherentCount >= 3 &&
                                         refinedFit.coherentScore >= (strongMode ? 4.9 : 4.1) &&
                                         hasUnitHarmonicGcd(refinedFit.evidence));
        if (!cleanPeriodicEntry && !harmonicLineEntry && !coherentStackEntry &&
            refinedFit.snrScore < (strongMode ? 6.8 : 6.2)) return out;
        if (cov < 0.20 && clarity < 0.74) return out;

        double targetHz = 0.0;
        int matchedStr = -1;
        if (!resolveMonoTarget(finalHz, targetHz, matchedStr)) return out;

        out.valid = true;
        out.hz = finalHz;
        out.targetHz = targetHz;
        out.clarity = std::clamp(clarity, 0.0, 1.0);
        out.cov = cov;
        out.matchedString = matchedStr;
        return out;
    }

    MonoCandidate evaluateMono(const NsdfResult& nsdf,
                               const PeakFrame& peaks,
                               double lowerHz,
                               double upperHz,
                               double heldHz,
                               bool onsetActive) const {
        if (heldHz > 0.0 && onsetActive && peaks.bgNoiseRatio >= 0.28) {
            const MonoCandidate heldCand = evaluateSustainingHold(nsdf, peaks, heldHz, lowerHz);
            const MonoCandidate freshCand = evaluateFreshMono(nsdf, peaks, lowerHz, upperHz, heldHz, true);
            if (heldCand.valid) {
                if (!freshCand.valid) return heldCand;
                if (std::abs(cents(freshCand.hz, heldHz)) > 14.0) {
                    const Fit freshFit = fitAt(freshCand.hz, peaks, 10);
                    if (freshFit.snrCount <= 1 || (isHarmonicRelation(freshCand.hz, heldHz, 58.0) && freshCand.hz > heldHz * 1.5)) {
                        return heldCand;
                    }
                }
            }
            return freshCand;
        }
        if (heldHz > 0.0 && !onsetActive) {
            const MonoCandidate heldCand = evaluateSustainingHold(nsdf, peaks, heldHz, lowerHz);
            const MonoCandidate freshCand = evaluateFreshMono(nsdf, peaks, lowerHz, upperHz, 0.0, false);
            if (heldCand.valid) {
                // Allow a clearly dominant NON-HARMONIC new note (e.g. soft finger pluck of 2B3/1E4 over background)
                // to take over immediately without ever permitting 2f/3f/4f harmonic jumps on a decaying string!
                if (freshCand.valid && !isHarmonicRelation(freshCand.hz, heldHz, 58.0)) {
                    const Fit freshFit = fitAt(freshCand.hz, peaks, 10);
                    const Fit heldFit = fitAt(heldHz, peaks, 10);
                    const bool hasStrong1f = (freshFit.peaks[0] && freshFit.peaks[0]->snr >= 5.0);
                    if (hasStrong1f && freshFit.snrCount >= 2 &&
                        freshFit.snrScore > std::max(5.2, heldFit.snrScore * 2.15) &&
                        freshCand.clarity >= heldCand.clarity + 0.06) {
                        return freshCand;
                    }
                }
                return heldCand;
            }
            // heldCand just expired or tripped the dying-tail excursion brake with NO new pluck onset:
            // Only switch if a genuinely new multi-harmonic non-related note is strongly playing;
            // never re-latch onto a weak single-partial USB/phase spur near the dying string!
            if (freshCand.valid && !isHarmonicRelation(freshCand.hz, heldHz, 65.0)) {
                const Fit freshFit = fitAt(freshCand.hz, peaks, 10);
                if (freshFit.snrCount >= 2 && freshFit.snrScore >= 5.5) {
                    return freshCand;
                }
            }
            return MonoCandidate{};
        }
        return evaluateFreshMono(nsdf, peaks, lowerHz, upperHz, heldHz, onsetActive);
    }

    double filterSustainingHz(double rawHz, double targetHz, double clarity,
                              bool continuesSameNote, bool onsetActive) noexcept {
        const bool isMic = (config_.inputProfile == InputProfile::mic);
        const ResponseMode resp = config_.responseMode;

        const bool sameTarget = (filtTargetHz_ > 0.0 && targetHz > 0.0 && std::abs(cents(targetHz, filtTargetHz_)) <= 6.0);
        if (!continuesSameNote || lastMonoHz_ <= 0.0 || !sameTarget) {
            // Strip initial sharp pick-displacement stretch right at birth:
            // If acquisition samples show monotone downward pluck-tension relaxation (acqBuf_[0] > acqBuf_[n-1]),
            // project one exponential decay constant toward the resting asymptote so frame 1 never starts +10c sharp!
            double seedHz = rawHz;
            double relaxDeBiasCents = 0.0;
            if (acqCount_ >= 2 && resp != ResponseMode::fast) {
                const std::size_t n = std::min(acqCount_, acqBuf_.size());
                const double firstHz = acqBuf_[0];
                const double lastAcqHz = acqBuf_[n - 1];
                std::array<double, 4> tmp{};
                for (std::size_t k = 0; k < n; ++k) tmp[k] = acqBuf_[k];
                std::sort(tmp.begin(), tmp.begin() + static_cast<std::ptrdiff_t>(n));
                seedHz = (cents(firstHz, lastAcqHz) > 0.8) ? tmp[n / 3] : tmp[n / 2];
                const double rawSeedC = (targetHz > 0.0) ? cents(seedHz, targetHz) : 0.0;
                const double dropCents = cents(firstHz, lastAcqHz);
                if (dropCents > 0.20 && rawSeedC > 2.4) {
                    const double projMul = (resp == ResponseMode::stable) ? 2.45 : 1.25;
                    relaxDeBiasCents = std::min(rawSeedC * 0.80, std::clamp(dropCents * projMul, 0.0, 8.0));
                }
            }
            const double initC = ((targetHz > 0.0) ? cents(seedHz, targetHz) : 0.0) - relaxDeBiasCents;
            filtTargetHz_ = targetHz;
            filtStage1Cents_ = initC;
            filtStage2Cents_ = initC;
            pitchHist_.fill(initC);
            pitchHistCount_ = 1;
            pitchHistHead_ = 1;
            noteTrackHops_ = 1;
            repluckClampHops_ = 0;
            harmonicStretchCents_.fill(0.0);
            return (targetHz > 0.0) ? (targetHz * std::exp2(initC / 1200.0)) : seedHz;
        }

        if (std::abs(cents(rawHz, lastMonoHz_)) > 18.0 && clarity < 0.56) {
            rawHz = lastMonoHz_;
        }

        // Same-string re-pluck transient clamp: ONLY when re-plucking an already-settled note (noteTrackHops_ > 14)!
        if (onsetActive && noteTrackHops_ > 14 && resp != ResponseMode::fast) {
            repluckClampHops_ = (resp == ResponseMode::stable) ? 14u : 8u;
        }

        double detCents = cents(rawHz, targetHz);
        if (repluckClampHops_ > 0) {
            --repluckClampHops_;
            const double maxUp   = (resp == ResponseMode::stable) ? 0.70 : 1.40;
            const double maxDown = (resp == ResponseMode::stable) ? 1.40 : 2.20;
            detCents = std::clamp(detCents, filtStage2Cents_ - maxDown, filtStage2Cents_ + maxUp);
        } else if (noteTrackHops_ <= 5 && resp != ResponseMode::fast) {
            // During the first ~120 ms after entry, allow fast downward relaxation toward true pitch
            // while damping upward attack-swell surges!
            const double maxUp = (resp == ResponseMode::stable) ? 0.85 : 1.35;
            if (detCents > filtStage2Cents_ + maxUp) {
                detCents = filtStage2Cents_ + maxUp;
            }
        }

        pitchHist_[pitchHistHead_] = detCents;
        pitchHistHead_ = (pitchHistHead_ + 1) % pitchHist_.size();
        if (pitchHistCount_ < pitchHist_.size()) ++pitchHistCount_;
        if (noteTrackHops_ < 10000) ++noteTrackHops_;

        // Median spike filter (3-pt / 5-pt / 7-pt)
        const std::size_t medWin = (resp == ResponseMode::fast)
            ? 1u
            : ((resp == ResponseMode::stable) ? (isMic ? 7u : 5u) : (isMic ? 5u : 3u));
        const std::size_t avail = std::min(medWin, pitchHistCount_);
        double medCents = detCents;
        if (avail >= 3) {
            std::array<double, 7> tmp{};
            for (std::size_t k = 0; k < avail; ++k) {
                tmp[k] = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 1 - k) % pitchHist_.size()];
            }
            std::sort(tmp.begin(), tmp.begin() + static_cast<std::ptrdiff_t>(avail));
            medCents = tmp[avail / 2];
        }

        // Fuse Stage 2 median cents with Heterodyne Lock-In demodulated phase-rate cents inside +-52c!
        double fusedCents = medCents;
        double lockCents = 0.0;
        double lockWeight = 0.0;
        if (noteTrackHops_ >= 5 && std::abs(medCents) <= 52.0 && repluckClampHops_ == 0 &&
            lockIn_.isLockedTo(targetHz) &&
            lockIn_.blendedFundamentalCents(harmonicStretchCents_, lockCents, lockWeight)) {
            if (std::abs(lockCents - medCents) <= 5.5) {
                fusedCents = (1.0 - lockWeight) * medCents + lockWeight * lockCents;
            }
        }

        // Continuous 2-Pole Critically-Damped Time Filter (combined with Lock-in demodulator = ~55 / 195 / 400 ms):
        const double dt = std::max(0.005, static_cast<double>(hop_) / rate_);
        double tauResp = (resp == ResponseMode::fast)
            ? 0.038
            : ((resp == ResponseMode::stable) ? (isMic ? 0.340 : 0.260) : (isMic ? 0.135 : 0.095));
        // Smooth peg-turn follow ONLY on an already-settled note (noteTrackHops_ > 18, zero pluck onset!)
        // when the user turns the tuning peg past +-4.6c (never fires on +-4c vibrato, room multipath, or pluck transients!):
        const double calmDelta = std::abs(fusedCents - filtStage2Cents_);
        if (noteTrackHops_ > 18 && !onsetActive && repluckClampHops_ == 0 && calmDelta > 3.14) {
            const double pegShrink = 1.0 + 2.85 * (calmDelta - 3.14);
            tauResp = std::max(0.028, tauResp / pegShrink);
        }
        double poleAlpha = 1.0 - std::exp(-dt / std::max(0.008, 0.5 * tauResp));
        if (clarity < 0.55) {
            poleAlpha *= std::clamp((clarity - 0.30) / 0.25, 0.35, 1.0);
        }
        // During the first ~280 ms (12 hops) after pluck entry, let downward tension relaxation settle swiftly
        // to the true resting pitch so any residual sharp attack bias disappears immediately!
        if (noteTrackHops_ <= 12 && resp != ResponseMode::fast && fusedCents < filtStage2Cents_) {
            poleAlpha = std::min(0.58, poleAlpha * 2.50);
        }
        filtStage1Cents_ += poleAlpha * (fusedCents - filtStage1Cents_);
        filtStage2Cents_ += poleAlpha * (filtStage1Cents_ - filtStage2Cents_);
        return targetHz * std::exp2(filtStage2Cents_ / 1200.0);
    }

    Frame analyse(double rms, double peak, bool clipped) {
        Frame result;
        result.sequence = ++sequence_;
        result.inputSamples = result.centerSample = inputSamples_;
        result.rms = rms;
        result.rmsDbfs = linearToDbfs(rms);
        result.peakDbfs = linearToDbfs(peak);
        result.clipped = clipped;
        result.muted = muted_;
        result.mode = config_.mode;
        result.activeMode = config_.mode;
        populateEmptyHarmonics(result.harmonics);

        if (config_.mode == Mode::poly) {
            result.stringCount = std::min(config_.stringCount, maxPolyStrings);
            for (std::size_t i = 0; i < result.stringCount; ++i) {
                result.strings[i].targetHz = config_.targetsHz[i];
            }
        }

        // Track decaying envelope & detect fresh broadband pluck attacks
        if (!muted_) {
            const bool fromSilence = (envRms_ <= 0.00015 && rms > 0.0022);
            const bool sharpJump = (envRms_ > 0.00012 && rms > envRms_ * 2.45 && rms > 0.0018);
            const bool risingHardCross = (prevRms_ <= 0.015 && rms > 0.020 && lastMonoHz_ <= 0.0);
            if (fromSilence || sharpJump || risingHardCross) {
                const bool isHard = (rms > 0.015);
                unsigned monoBlank = 2u;
                if (isHard) {
                    monoBlank = (config_.responseMode == ResponseMode::stable) ? 6u
                              : (config_.responseMode == ResponseMode::standard ? 3u : 1u);
                } else if (config_.responseMode == ResponseMode::stable && lastMonoHz_ <= 0.0) {
                    monoBlank = 4u;
                }
                attackBlankHops_ = (config_.mode == Mode::poly) ? 4u : std::max(attackBlankHops_, monoBlank);
                onsetActiveHops_ = (config_.mode == Mode::poly) ? 9u : 8u;
                sustainHops_ = 0;
            } else if (envRms_ > 1e-6 && rms > envRms_ * 1.48 && rms > 0.00035) {
                onsetActiveHops_ = 7;
                sustainHops_ = 0;
            }
        }
        prevRms_ = rms;
        envRms_ = (rms > envRms_) ? rms : (envRms_ * 0.92 + rms * 0.08);

        const bool strongMode = (config_.noiseSuppression == NoiseSuppression::strong);
        const bool isPickup = (config_.inputProfile == InputProfile::pickup);
        // Relative +6.0 dB (1.99526x) offset preserves full fine-tuning across the entire -75..-25 dB manual slider!
        const double baseGate = strongMode ? std::min(0.05623413 /* -25 dBFS */, gate_ * 1.9952623) : gate_;
        const double sustainGateMul = strongMode ? (isPickup ? 0.40 : 0.28) : (isPickup ? 0.34 : 0.15);
        const double idleMonoGateMul = strongMode ? 0.80 : (isPickup ? 0.78 : 0.68);
        const double effectiveGate = (config_.mode == Mode::mono && lastMonoHz_ > 0.0)
            ? std::max(1e-6, baseGate * sustainGateMul)
            : (config_.mode == Mode::mono ? baseGate * idleMonoGateMul : baseGate);

        if (muted_ || rms < effectiveGate || end_ < shortSize) {
            strings_.lostSignal();
            if (!muted_) {
                clearMonoTrackState();
            }
            return result;
        }

        const Spectrum& refSpec = useLowPolyWindow_ ? long_ : middle_;
        FreezeMask freeze{};
        if (config_.mode == Mode::poly) {
            const bool floorReady = !refSpec.isSettling();
            if (floorReady && (strings_.hasActiveStrings() || onsetActiveHops_ > 0)) {
                polyFreezeTailHops_ = 68;  // Hold freeze for ~1.6s through chord tail decay so repeated strums never self-cancel!
            } else if (polyFreezeTailHops_ > 0) {
                --polyFreezeTailHops_;
            }
            const bool protectTargets = floorReady &&
                                        ((onsetActiveHops_ > 0) ||
                                         strings_.hasActiveStrings() ||
                                         (polyFreezeTailHops_ > 0) ||
                                         (isPickup && rms > baseGate * 1.8) ||
                                         (lastBgNoiseRatio_ < 0.30 && rms > baseGate * 2.2));
            if (floorReady) {
                strings_.fillFreezeMask(freeze, protectTargets);
            }
        } else if (lastMonoHz_ > 0.0) {
            freeze.hz[0] = (anchorMonoHz_ > 0.0) ? anchorMonoHz_ : lastMonoHz_;
            freeze.count = 1;
        }

        const double lowerHz = computeEffectiveLowerHz(config_);
        const double upperHz = std::min(maxAnalysisHz, rate_ * 0.40);
        const bool allowInfrasonic = isPickup ||
                                     (config_.lockedTargetHz > 0.0 && config_.lockedTargetHz < 36.0) ||
                                     (config_.stringCount > 0 && lowerHz < 27.0);
        const bool subLow = (config_.mode != Mode::poly && lowerHz < subLowWindowHz &&
                             ((lastMonoHz_ > 0.0 && lastMonoHz_ < subLowWindowHz) ||
                              (config_.lockedTargetHz > 0.0 && config_.lockedTargetHz < subLowWindowHz)));
        ++sustainHops_;
        const bool freshAttack = (sustainHops_ <= 10 && lastMonoHz_ <= 0.0);
        const bool ultraDeepLocked = (config_.lockedTargetHz > 0.0 && config_.lockedTargetHz < 27.0) ||
                                     (config_.stringCount > 0 && lowerHz < 19.5);
        // Capture Bass (B0=30.87 Hz, E1=41.20 Hz) & Chromatic attacks rapidly on nimble 2048 window (170 ms),
        // then promote to 4096 (341 ms) immediately once locked (or in same hop via finishMonoFrame fallback)!
        const bool deepBass = (!freshAttack || ultraDeepLocked) &&
                              ((lowerHz < 45.0 && lastMonoHz_ > 0.0) || (lastMonoHz_ > 0.0 && lastMonoHz_ < 92.0) || ultraDeepLocked);
        const bool sustainLow = (config_.mode == Mode::mono && sustainHops_ >= 14 &&
                                 (useLowPolyWindow_ || (lastMonoHz_ > 0.0 && lastMonoHz_ < lowWindowHz)));
        const bool low = (config_.mode == Mode::poly ? useLowPolyWindow_ : (deepBass || sustainLow));
        std::size_t size = (end_ >= middleSize + hop_) ? middleSize : shortSize;
        if (low && end_ >= longSize + hop_) size = longSize;
        if (subLow && end_ >= ultraSize + hop_) size = ultraSize;

        Spectrum* specPtr = (size == ultraSize) ? &ultra_
                          : (size == longSize)  ? &long_
                          : (size == middleSize) ? &middle_ : &short_;
        if (specPtr == &long_ && !long_.isFloorSeeded() && middle_.isFloorSeeded()) {
            long_.seedFloorFrom(middle_);
        } else if (specPtr == &middle_ && !middle_.isFloorSeeded() && long_.isFloorSeeded()) {
            middle_.seedFloorFrom(long_);
        }

        PeakFrame peaks = specPtr->analyse(ring_, end_, rate_, hop_, lowerHz, freeze,
                                           onsetActiveHops_ > 0, config_.noiseSuppression,
                                           config_.inputProfile, baseGate);
        lastBgNoiseRatio_ = peaks.bgNoiseRatio;
        result.windowSamples = size * factor_;
        result.centerSample = inputSamples_ - (size / 2 - 1) * factor_ - filter_.size() / 2;

        // Detect whitened mid/treble pluck onset & narrowband spectral flux (immune to loud dehumidifier fan hiss!)
        const double minOnsetFloor = std::max(0.00036, baseGate * 0.82);
        const bool cleanTrebleJump = (prevHighBandRms_ > 1e-6 &&
                                      peaks.highBandRms > prevHighBandRms_ * 1.68 &&
                                      peaks.highBandRms > minOnsetFloor * 0.85);
        const double fluxRatioReq = (peaks.bgNoiseRatio >= 0.34) ? 0.92 : 0.68;
        const bool narrowbandFluxJump = (prevCleanSpecRms_ > 1e-6 &&
                                         peaks.onsetFluxRms > prevCleanSpecRms_ * fluxRatioReq &&
                                         peaks.onsetFluxRms > minOnsetFloor);
        const bool strongPolyRestrum = (config_.mode == Mode::poly && prevCleanSpecRms_ > 1e-6 &&
                                        peaks.onsetFluxRms > prevCleanSpecRms_ * 1.05 &&
                                        peaks.onsetFluxRms > minOnsetFloor * 1.25);
        if (!muted_ && (cleanTrebleJump || narrowbandFluxJump)) {
            if (config_.mode == Mode::poly && (!strings_.hasActiveStrings() || strongPolyRestrum)) {
                attackBlankHops_ = std::max(attackBlankHops_, 4u);
                onsetActiveHops_ = std::max(onsetActiveHops_, 9u);
            } else {
                onsetActiveHops_ = std::max(onsetActiveHops_, 7u);
            }
            sustainHops_ = 0;
            releaseCooldownHops_ = 0;
        }
        if (onsetActiveHops_ > 0 || (releaseCooldownHops_ > 0 && peaks.spectralRms > releaseRms_ * 1.65)) {
            releaseCooldownHops_ = 0;
        } else if (releaseCooldownHops_ > 0 && lastMonoHz_ <= 0.0) {
            --releaseCooldownHops_;
        }
        prevHighBandRms_ = (peaks.highBandRms > prevHighBandRms_)
            ? peaks.highBandRms
            : (prevHighBandRms_ * 0.86 + peaks.highBandRms * 0.14);
        prevCleanSpecRms_ = (peaks.spectralRms > prevCleanSpecRms_)
            ? peaks.spectralRms
            : (prevCleanSpecRms_ * 0.88 + peaks.spectralRms * 0.12);

        // If raw RMS passed effectiveGate solely due to stationary background roar and clean residual is silent:
        if (peaks.spectralRms < effectiveGate * 0.65 && peaks.maxSnr < 3.3) {
            strings_.lostSignal();
            if (monoHoldGrace_ > 0 && lastMonoHz_ > 0.0 && lastTargetHz_ > 0.0) {
                --monoHoldGrace_;
                lastClarity_ *= 0.80;
                result.clarity = lastClarity_;
                result.matchedString = lastMatchedString_;
                result.mono = tracked(lastMonoHz_, lastTargetHz_);
                result.harmonics = lastHarmonics_;
                return result;
            }
            clearMonoTrackState();
            return result;
        }

        if (config_.mode == Mode::poly) {
            if (onsetActiveHops_ > 0) --onsetActiveHops_;
            if (specPtr->isSettling() && peaks.bgNoiseRatio >= 0.30) {
                strings_.lostSignal();
                return result;
            }
            if (attackBlankHops_ > 0) {
                --attackBlankHops_;
                // Blank the pick-impact pitch stretch transient so POLY bars never flash sharp red on strum!
                strings_.restorePublished(result);
                return result;
            }
            strings_.analyse(peaks, config_.inputProfile, config_.noiseSuppression, config_.responseMode, result);
            return result;
        }

        // Run Stage 1 NSDF on nimble 2048 window during fresh attacks (even for 30.87 Hz 5B0 & 41.20 Hz 4E1!),
        // with instant same-hop promotion to 4096 if sub-48 Hz periodicity needs a longer window.
        const bool nimbleAttackWin = (sustainHops_ < 12 && lastMonoHz_ <= 0.0 && !ultraDeepLocked && end_ >= middleSize);
        const std::size_t nsdfWin = nimbleAttackWin ? middleSize : ((end_ >= longSize) ? longSize : size);
        NsdfResult nsdf = nsdf_.analyse(ring_, end_, nsdfWin, rate_, lowerHz, upperHz,
                                        freeze, onsetActiveHops_ > 0, config_.noiseSuppression,
                                        config_.inputProfile, baseGate, allowInfrasonic, false);
        if (!nsdf.valid && nsdfWin == middleSize && lowerHz < 52.0 && end_ >= longSize) {
            nsdf = nsdf_.analyse(ring_, end_, longSize, rate_, lowerHz, upperHz,
                                 freeze, onsetActiveHops_ > 0, config_.noiseSuppression,
                                 config_.inputProfile, baseGate, allowInfrasonic, false);
        }
        // High-band (>142 Hz) periodicity assist: if 50-135 Hz fan/compressor rumble buries 6E2/5A2/Bass 1f
        // and crushes wideband NSDF clarity, check T0 beat periodicity of the clean 2f..8f upper harmonics!
        const bool needLowRumbleAssist = (lowerHz < 125.0 && peaks.bgNoiseRatio >= 0.22) &&
            ((!nsdf.valid || nsdf.clarity < 0.56) ||
             (lastMonoHz_ > 0.0 && lastMonoHz_ < 138.0 && nsdf_.clarityNearHz(nsdf, lastMonoHz_, 55.0) < 0.54));
        if (needLowRumbleAssist) {
            const std::size_t assistWin = (end_ >= longSize) ? longSize : nsdfWin;
            const NsdfResult upperNsdf = nsdf_.analyse(ring_, end_, assistWin, rate_, lowerHz, upperHz,
                                                       freeze, onsetActiveHops_ > 0, config_.noiseSuppression,
                                                       config_.inputProfile, baseGate, false, true);
            if (upperNsdf.valid) {
                if (!nsdf.valid || upperNsdf.clarity > nsdf.clarity + 0.08) {
                    // Merge upper-band key maxima so both fresh low-string entry and sustaining hold see true T0 clarity!
                    NsdfResult merged = (upperNsdf.hz < 150.0 && (!nsdf.valid || upperNsdf.clarity > nsdf.clarity + 0.12))
                        ? upperNsdf
                        : nsdf;
                    for (const auto& km : upperNsdf.maxima) {
                        if (km.hz < 155.0) {
                            merged.maxima.push_back(km);
                            merged.maxClarity = std::max(merged.maxClarity, km.clarity);
                        }
                    }
                    nsdf = std::move(merged);
                }
            }
        }

        return finishMonoFrame(result, nsdf, peaks, size, lowerHz, upperHz, freeze, baseGate);
    }

    Frame finishMonoFrame(Frame& result,
                          const NsdfResult& nsdf,
                          const PeakFrame& peaks,
                          std::size_t size,
                          double lowerHz,
                          double upperHz,
                          const FreezeMask& freeze,
                          double baseGate) {
        const bool onsetActive = (onsetActiveHops_ > 0);
        const bool inAttackBlank = (attackBlankHops_ > 0);
        if (attackBlankHops_ > 0) --attackBlankHops_;
        if (onsetActiveHops_ > 0) --onsetActiveHops_;

        MonoCandidate monoCand = evaluateMono(nsdf, peaks, lowerHz, upperHz, lastMonoHz_, onsetActive);
        const PeakFrame* activeMonoPeaks = &peaks;
        std::optional<PeakFrame> promotedPeaks;

        if (!monoCand.valid && size != longSize && end_ >= longSize + hop_) {
            if (!long_.isFloorSeeded() && middle_.isFloorSeeded()) {
                long_.seedFloorFrom(middle_);
            }
            promotedPeaks.emplace(long_.analyse(ring_, end_, rate_, hop_, lowerHz, freeze, onsetActive,
                                                config_.noiseSuppression, config_.inputProfile, baseGate));
            const MonoCandidate retry = evaluateMono(nsdf, *promotedPeaks, lowerHz, upperHz, lastMonoHz_, onsetActive);
            if (retry.valid) {
                monoCand = retry;
                activeMonoPeaks = &*promotedPeaks;
                result.windowSamples = longSize * factor_;
                result.centerSample = inputSamples_ - (longSize / 2 - 1) * factor_ - filter_.size() / 2;
            }
        }

        bool continuesLast = false;
        if (monoCand.valid) {
            continuesLast = (lastMonoHz_ > 0.0 && std::abs(cents(monoCand.hz, lastMonoHz_)) <= 58.0);
            const bool ultraCleanGenerator = (!inAttackBlank &&
                                              config_.responseMode != ResponseMode::stable &&
                                              monoCand.clarity >= 0.92 &&
                                              activeMonoPeaks->maxSnr >= 45.0 &&
                                              monoCand.cov >= 0.85);
            if (continuesLast) {
                pendingMonoHz_ = monoCand.hz;
                pendingStreak_ = 4;
            } else if (inAttackBlank && config_.responseMode != ResponseMode::fast) {
                // Hold off seeding acquisition buffer while violent pick-impact stretch is still centered in the FFT window
                monoCand.valid = false;
            } else {
                if (pendingMonoHz_ > 0.0 && std::abs(cents(monoCand.hz, pendingMonoHz_)) <= 14.0) {
                    pendingMonoHz_ = 0.5 * pendingMonoHz_ + 0.5 * monoCand.hz;
                    if (acqCount_ < acqBuf_.size()) acqBuf_[acqCount_++] = monoCand.hz;
                    if (pendingStreak_ < 10) ++pendingStreak_;
                } else {
                    pendingMonoHz_ = monoCand.hz;
                    acqBuf_[0] = monoCand.hz;
                    acqCount_ = 1;
                    pendingStreak_ = 1;
                }
                const bool switchingStrings = (config_.stringCount > 0 && lastMatchedString_ >= 0 && monoCand.matchedString != lastMatchedString_);
                const unsigned defaultStreak = (config_.responseMode == ResponseMode::stable) ? 4u : 3u;
                const unsigned neededStreak = inAttackBlank
                    ? 4u
                    : (ultraCleanGenerator ? 1u : (switchingStrings ? defaultStreak : defaultStreak));
                if (pendingStreak_ < neededStreak) {
                    monoCand.valid = false;
                }
            }
        } else {
            pendingMonoHz_ = 0.0;
            pendingStreak_ = 0;
            acqCount_ = 0;
        }

        if (!monoCand.valid) {
            if (monoHoldGrace_ > 0 && lastMonoHz_ > 0.0 && lastTargetHz_ > 0.0) {
                --monoHoldGrace_;
                lastClarity_ *= 0.86;
                result.clarity = lastClarity_;
                result.matchedString = lastMatchedString_;
                result.mono = tracked(lastMonoHz_, lastTargetHz_);
                result.harmonics = lastHarmonics_;
                return result;
            }
            const double keepPendingHz = pendingMonoHz_;
            const unsigned keepStreak = pendingStreak_;
            const auto keepAcqBuf = acqBuf_;
            const std::size_t keepAcqCnt = acqCount_;
            clearMonoTrackState();
            pendingMonoHz_ = keepPendingHz;
            pendingStreak_ = keepStreak;
            acqBuf_ = keepAcqBuf;
            acqCount_ = keepAcqCnt;
            return result;
        }

        double prelimTarget = monoCand.targetHz;
        int prelimStr = monoCand.matchedString;
        if (prelimTarget <= 0.0 && !resolveMonoTarget(monoCand.hz, prelimTarget, prelimStr)) {
            return result;
        }

        // Step the 4-track Heterodyne Lock-In Amplifier directly on the continuous decimated PCM stream!
        lockIn_.stepHop(prelimTarget, ring_, end_, hop_, rate_, config_.responseMode, config_.inputProfile, baseGate);

        // Update slow physical string inharmonicity stretch offsets (2f..4f relative to 1f) ONLY after the full
        // 4096 analysis window has settled (sustainHops_ >= 18) and 1f is directly measured!
        const auto rawHarms = extractHarmonics(monoCand.hz, prelimTarget, *activeMonoPeaks, upperHz);
        harmonicStretchCents_[0] = 0.0;
        if (sustainHops_ >= 18 && rawHarms[0].detection == Detection::tracked) {
            const double c1 = rawHarms[0].cents;
            for (std::size_t k = 1; k < harmonicCount; ++k) {
                if (rawHarms[k].detection == Detection::tracked) {
                    const double instStretch = std::clamp(rawHarms[k].cents - c1, 0.0, 14.0);
                    harmonicStretchCents_[k] = 0.92 * harmonicStretchCents_[k] + 0.08 * instStretch;
                }
            }
        }

        const double filteredHz = filterSustainingHz(monoCand.hz, prelimTarget, monoCand.clarity, continuesLast, onsetActive);
        double resolvedTarget = prelimTarget;
        int resolvedStr = prelimStr;
        if (config_.stringCount == 0 && config_.lockedTargetHz <= 0.0) {
            // In Chromatic mode, keep target hysteresis (+-56c) so hovering near +-50c doesn't chatter between semitones
            if (lastTargetHz_ > 0.0 && std::abs(cents(filteredHz, lastTargetHz_)) <= 56.0) {
                resolvedTarget = lastTargetHz_;
            } else {
                resolveMonoTarget(filteredHz, resolvedTarget, resolvedStr);
            }
        } else if (!resolveMonoTarget(filteredHz, resolvedTarget, resolvedStr)) {
            resolvedTarget = prelimTarget;
            resolvedStr = prelimStr;
        }

        const double finalCents = cents(filteredHz, resolvedTarget);
        result.clarity = std::clamp(std::max(monoCand.clarity, lockIn_.maxConfidence()), 0.0, 1.0);
        result.matchedString = resolvedStr;
        result.mono = {Detection::tracked, resolvedTarget, filteredHz, finalCents};

        // Populate 1f..4f strobe bands from Lock-In tracks (smooth, phase-continuous, noise-faded!)
        result.harmonics = rawHarms;
        for (std::size_t k = 0; k < harmonicCount; ++k) {
            auto& h = result.harmonics[k];
            h.order = static_cast<unsigned>(k + 1);
            h.targetHz = resolvedTarget * static_cast<double>(k + 1);
            const double liConf = lockIn_.isLockedTo(resolvedTarget) ? lockIn_.trackConfidence(k) : 0.0;
            if (liConf >= 0.30 && std::abs(finalCents) <= 52.0) {
                h.detection = Detection::tracked;
                h.cents = finalCents + harmonicStretchCents_[k];
                h.hz = h.targetHz * std::exp2(h.cents / 1200.0);
                h.amplitude = std::max(h.amplitude, lockIn_.trackMagnitude(k));
                h.confidence = liConf;
                h.phaseRad = lockIn_.trackPhaseRad(k);
            } else if (h.detection == Detection::tracked && h.targetHz > 0.0) {
                h.cents = finalCents + harmonicStretchCents_[k];
                h.hz = h.targetHz * std::exp2(h.cents / 1200.0);
                h.confidence = std::max(0.35, liConf);
                h.phaseRad = lockIn_.trackPhaseRad(k);
            } else {
                h.confidence = liConf;
                h.phaseRad = lockIn_.trackPhaseRad(k);
            }
        }

        unsigned trackedHarmCnt = 0;
        for (const auto& h : result.harmonics) {
            if (h.detection == Detection::tracked) ++trackedHarmCnt;
        }
        const double curSpecRms = activeMonoPeaks->spectralRms;
        if (!continuesLast || anchorMonoHz_ <= 0.0) {
            anchorMonoHz_ = filteredHz;
            settledMonoHz_ = filteredHz;
            peakNoteRms_ = curSpecRms;
            prevTailRms_ = curSpecRms;
            deepTailFlatHops_ = 0;
        } else {
            if (onsetActive) {
                peakNoteRms_ = std::max(peakNoteRms_, curSpecRms);
                deepTailFlatHops_ = 0;
            } else {
                peakNoteRms_ = std::max(peakNoteRms_, curSpecRms);
                // Continuously follow natural string pitch relaxation (+7c -> -3c) whenever >=2 harmonics or real sustain energy remain,
                // but pin settledMonoHz_ once collapsed into a weak single-partial tail (<0.24 * peakNoteRms_) so 333.8 Hz USB spurs can't pull it!
                if ((trackedHarmCnt >= 2 && monoCand.clarity >= 0.45) ||
                    (curSpecRms >= peakNoteRms_ * 0.25 && monoCand.clarity >= 0.78)) {
                    settledMonoHz_ = (settledMonoHz_ > 0.0)
                        ? (0.85 * settledMonoHz_ + 0.15 * filteredHz)
                        : filteredHz;
                    anchorMonoHz_ = settledMonoHz_;
                }
                if (trackedHarmCnt <= 1 && peakNoteRms_ > 0.0 && curSpecRms < peakNoteRms_ * 0.14) {
                    if (curSpecRms >= prevTailRms_ * 0.965) {
                        if (deepTailFlatHops_ < 200) ++deepTailFlatHops_;
                    } else if (deepTailFlatHops_ > 0) {
                        --deepTailFlatHops_;
                    }
                } else {
                    deepTailFlatHops_ = 0;
                }
                prevTailRms_ = curSpecRms * 0.15 + prevTailRms_ * 0.85;
            }
        }

        lastMonoHz_ = filteredHz;
        lastTargetHz_ = resolvedTarget;
        lastClarity_ = result.clarity;
        lastMatchedString_ = resolvedStr;
        lastHarmonics_ = result.harmonics;
        monoHoldGrace_ = (config_.noiseSuppression == NoiseSuppression::strong) ? 6
                       : (config_.inputProfile == InputProfile::pickup ? 5 : 8);
        return result;
    }

    Config config_;
    int factor_ = 1;
    double rate_ = 48000.0;
    std::size_t hop_ = 286;
    double gate_ = 0.0005;
    StringTracker strings_;
    std::vector<double> filter_;
    std::vector<float> delay_;
    bool useLowPolyWindow_ = false;
    bool muted_ = false;
    std::size_t delayIndex_ = 0;
    std::uint64_t sequence_ = 0, inputSamples_ = 0, end_ = 0;
    double hopSum_ = 0.0, energy_ = 0.0, hopPeak_ = 0.0;
    double prevRms_ = 0.0, envRms_ = 0.0, prevHighBandRms_ = 0.0, prevCleanSpecRms_ = 0.0, lastBgNoiseRatio_ = 0.0;

    double lastMonoHz_ = 0.0, anchorMonoHz_ = 0.0, settledMonoHz_ = 0.0, peakNoteRms_ = 0.0, prevTailRms_ = 0.0;
    double releaseAnchorHz_ = 0.0, releaseRms_ = 0.0;
    double lastTargetHz_ = 0.0, lastClarity_ = 0.0, pendingMonoHz_ = 0.0;
    int lastMatchedString_ = -1;
    unsigned deepTailFlatHops_ = 0, releaseCooldownHops_ = 0, polyFreezeTailHops_ = 0;
    unsigned pendingStreak_ = 0;
    std::size_t acqCount_ = 0;
    std::array<double, 4> acqBuf_{};
    unsigned monoHoldGrace_ = 0;
    unsigned attackBlankHops_ = 0;
    unsigned onsetActiveHops_ = 0;
    unsigned repluckClampHops_ = 0;
    unsigned sustainHops_ = 0;
    std::array<double, 7> pitchHist_{};
    std::size_t pitchHistCount_ = 0, pitchHistHead_ = 0;
    unsigned noteTrackHops_ = 0;
    double filtStage1Cents_ = 0.0, filtStage2Cents_ = 0.0, filtTargetHz_ = 0.0;
    std::array<double, harmonicCount> harmonicStretchCents_{};
    std::array<Harmonic, harmonicCount> lastHarmonics_{};

    bool hopClipped_ = false;
    std::array<float, ringSize> ring_{};
    Spectrum short_{shortSize}, middle_{middleSize}, long_{longSize}, ultra_{ultraSize};
    NsdfDetector nsdf_{longSize};
    LockInStrobeBank lockIn_{};
};

Tuner::Tuner(Config config) : impl_(std::make_unique<Impl>(config)) {}
Tuner::~Tuner() = default;

void Tuner::push(const float* pcm, std::size_t count, const Receiver& receive) {
    impl_->push(pcm, count, receive);
}

void Tuner::push(const float* pcm, std::size_t count, FrameCallback callback, void* userData) {
    impl_->push(pcm, count, callback, userData);
}

void Tuner::updateConfig(Config config) {
    impl_->updateConfig(config);
}

const Config& Tuner::config() const noexcept {
    return impl_->config();
}

void Tuner::setMuted(bool muted) noexcept {
    impl_->setMuted(muted);
}

bool Tuner::isMuted() const noexcept {
    return impl_->isMuted();
}

void Tuner::reset() {
    impl_->reset();
}

// ============================================================================
// RealtimeTuner: Lock-Free SPSC Audio Ring + SeqLock Config & Frame Bridge
// ============================================================================
class RealtimeTuner::BridgeImpl {
public:
    explicit BridgeImpl(Config config)
        : tuner_(validate(config)), stagingConfig_(tuner_.config()) {}

    std::size_t writeAudioFloat(const float* interleavedPcm, std::size_t frames,
                                int channels, int selectedChannel) noexcept {
        if (!interleavedPcm || frames == 0 || channels < 1) return 0;
        const int chIdx = std::clamp(selectedChannel, 1, channels) - 1;
        std::size_t writePos = pcmWrite_.load(std::memory_order_relaxed);
        const std::size_t readPos = pcmRead_.load(std::memory_order_acquire);
        const std::size_t avail = spscCapacity - (writePos - readPos);
        const std::size_t toWrite = std::min(frames, avail);
        for (std::size_t i = 0; i < toWrite; ++i) {
            pcmRing_[(writePos + i) & (spscCapacity - 1)] =
                interleavedPcm[i * static_cast<std::size_t>(channels) + chIdx];
        }
        pcmWrite_.store(writePos + toWrite, std::memory_order_release);
        if (toWrite < frames) {
            droppedSamples_.fetch_add(frames - toWrite, std::memory_order_relaxed);
        }
        return toWrite;
    }

    std::size_t writeAudioInt16(const std::int16_t* interleavedPcm, std::size_t frames,
                                int channels, int selectedChannel) noexcept {
        if (!interleavedPcm || frames == 0 || channels < 1) return 0;
        const int chIdx = std::clamp(selectedChannel, 1, channels) - 1;
        std::size_t writePos = pcmWrite_.load(std::memory_order_relaxed);
        const std::size_t readPos = pcmRead_.load(std::memory_order_acquire);
        const std::size_t avail = spscCapacity - (writePos - readPos);
        const std::size_t toWrite = std::min(frames, avail);
        constexpr float inv32768 = 1.0f / 32768.0f;
        for (std::size_t i = 0; i < toWrite; ++i) {
            const std::int16_t s = interleavedPcm[i * static_cast<std::size_t>(channels) + chIdx];
            pcmRing_[(writePos + i) & (spscCapacity - 1)] = static_cast<float>(s) * inv32768;
        }
        pcmWrite_.store(writePos + toWrite, std::memory_order_release);
        if (toWrite < frames) {
            droppedSamples_.fetch_add(frames - toWrite, std::memory_order_relaxed);
        }
        return toWrite;
    }

    void updateConfig(Config config) {
        config = validate(config);
        const std::uint64_t seq = cfgSeq_.load(std::memory_order_relaxed);
        cfgSeq_.store(seq + 1, std::memory_order_release);  // Odd = writing
        stagingConfig_ = config;
        cfgSeq_.store(seq + 2, std::memory_order_release);  // Even = committed
    }

    void setMuted(bool muted) noexcept {
        desiredMuted_.store(muted, std::memory_order_release);
    }

    bool isMuted() const noexcept {
        return desiredMuted_.load(std::memory_order_acquire);
    }

    void requestReset() noexcept {
        resetRequested_.store(true, std::memory_order_release);
    }

    std::size_t processAvailable(std::size_t maxSamples) {
        if (resetRequested_.exchange(false, std::memory_order_acq_rel)) {
            pcmRead_.store(pcmWrite_.load(std::memory_order_acquire), std::memory_order_release);
            tuner_.reset();
            publishResetState();
        }

        const std::uint64_t latestCfgSeq = cfgSeq_.load(std::memory_order_acquire);
        if (latestCfgSeq != appliedCfgSeq_ && (latestCfgSeq & 1u) == 0u) {
            Config pulled;
            std::uint64_t s1 = 0, s2 = 0;
            do {
                s1 = cfgSeq_.load(std::memory_order_acquire);
                if (s1 & 1u) continue;
                pulled = stagingConfig_;
                s2 = cfgSeq_.load(std::memory_order_acquire);
            } while (s1 != s2 || (s1 & 1u));
            tuner_.updateConfig(pulled);
            appliedCfgSeq_ = s1;
        }

        tuner_.setMuted(desiredMuted_.load(std::memory_order_acquire));

        const std::size_t writePos = pcmWrite_.load(std::memory_order_acquire);
        std::size_t readPos = pcmRead_.load(std::memory_order_relaxed);
        const std::size_t avail = writePos - readPos;
        const std::size_t target = std::min(avail, maxSamples);
        if (target == 0) return 0;

        std::size_t remaining = target;
        while (remaining > 0) {
            const std::size_t offset = readPos & (spscCapacity - 1);
            const std::size_t chunk = std::min(remaining, spscCapacity - offset);
            tuner_.push(&pcmRing_[offset], chunk, &BridgeImpl::onFrameStatic, this);
            readPos += chunk;
            remaining -= chunk;
        }
        pcmRead_.store(readPos, std::memory_order_release);
        return target;
    }

    bool readLatestFrame(Frame& out) const noexcept {
        for (int attempt = 0; attempt < 8; ++attempt) {
            const std::uint64_t s1 = frameSeq_.load(std::memory_order_acquire);
            if (s1 == 0) return false;
            if (s1 & 1u) continue;
            const Frame copy = publishedFrame_;
            const std::uint64_t s2 = frameSeq_.load(std::memory_order_acquire);
            if (s1 == s2) {
                out = copy;
                return true;
            }
        }
        return false;
    }

    std::size_t queuedSamples() const noexcept {
        const std::size_t w = pcmWrite_.load(std::memory_order_acquire);
        const std::size_t r = pcmRead_.load(std::memory_order_acquire);
        return w - r;
    }

    std::uint64_t droppedSamples() const noexcept {
        return droppedSamples_.load(std::memory_order_relaxed);
    }

private:
    static void onFrameStatic(const Frame& frame, void* userData) {
        static_cast<BridgeImpl*>(userData)->publishFrame(frame);
    }

    void publishFrame(const Frame& frame) noexcept {
        const std::uint64_t s = frameSeq_.load(std::memory_order_relaxed);
        frameSeq_.store(s + 1, std::memory_order_release);  // Odd = writing
        publishedFrame_ = frame;
        frameSeq_.store(s + 2, std::memory_order_release);  // Even = committed (>= 2)
    }

    void publishResetState() noexcept {
        frameSeq_.store(0, std::memory_order_release);
    }

    Tuner tuner_;
    std::array<float, spscCapacity> pcmRing_{};
    alignas(64) std::atomic<std::size_t> pcmWrite_{0};
    alignas(64) std::atomic<std::size_t> pcmRead_{0};
    std::atomic<std::uint64_t> droppedSamples_{0};

    Config stagingConfig_{};
    std::atomic<std::uint64_t> cfgSeq_{0};
    std::uint64_t appliedCfgSeq_ = 0;

    std::atomic<bool> desiredMuted_{false};
    std::atomic<bool> resetRequested_{false};

    Frame publishedFrame_{};
    alignas(64) std::atomic<std::uint64_t> frameSeq_{0};
};

RealtimeTuner::RealtimeTuner(Config config)
    : bridge_(std::make_unique<BridgeImpl>(config)) {}

RealtimeTuner::~RealtimeTuner() = default;

std::size_t RealtimeTuner::writeAudioFloat(const float* interleavedPcm, std::size_t frames,
                                           int channels, int selectedChannel) noexcept {
    return bridge_->writeAudioFloat(interleavedPcm, frames, channels, selectedChannel);
}

std::size_t RealtimeTuner::writeAudioInt16(const std::int16_t* interleavedPcm, std::size_t frames,
                                            int channels, int selectedChannel) noexcept {
    return bridge_->writeAudioInt16(interleavedPcm, frames, channels, selectedChannel);
}

std::size_t RealtimeTuner::processAvailable(std::size_t maxSamples) {
    return bridge_->processAvailable(maxSamples);
}

void RealtimeTuner::updateConfig(Config config) {
    bridge_->updateConfig(config);
}

void RealtimeTuner::setMuted(bool muted) noexcept {
    bridge_->setMuted(muted);
}

bool RealtimeTuner::isMuted() const noexcept {
    return bridge_->isMuted();
}

void RealtimeTuner::requestReset() noexcept {
    bridge_->requestReset();
}

bool RealtimeTuner::readLatestFrame(Frame& out) const noexcept {
    return bridge_->readLatestFrame(out);
}

std::size_t RealtimeTuner::queuedSamples() const noexcept {
    return bridge_->queuedSamples();
}

std::uint64_t RealtimeTuner::droppedSamples() const noexcept {
    return bridge_->droppedSamples();
}

}  // namespace model110