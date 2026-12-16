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
constexpr std::size_t rawRingSize = 4096;
constexpr std::size_t spscCapacity = 65536;  // Power of two (~1.36 s @ 48 kHz mono).
constexpr std::size_t shortSize = 1024;
constexpr std::size_t middleSize = 2048;
constexpr std::size_t longSize = 4096;
constexpr std::size_t ultraSize = 8192;
constexpr std::size_t maxHarmonics = 20;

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
    double sharpness = 0.85; // Hann mainlobe Q-curvature in [0, 1] (high-Q tone ~0.95, low-Q body/Helmholtz formant <0.35).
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
    double musicalStrongest = 0.0; // Clean strongest peak >= 65 Hz (immune to 25-52 Hz room standing waves)
    double musicalRms = 0.0;       // Clean spectral RMS >= 65 Hz
    const std::vector<double>* cleanBins = nullptr;
    const std::vector<double>* floorBins = nullptr;
    const std::vector<double>* prefixCleanPower = nullptr;
    std::size_t cleanBinCount = 0;
    double liveWinFrac = 1.0;
    double rawHiFlatness = 0.0;  // Unclipped [1150..4500 Hz] spectral flatness (gm/am: friction ~0.60..0.80, tones ~0.08..0.35)

    // Fast O(1) clean L2 spectral RMS over [fLow, fHigh] for band-matched SWIPE' normalization
    double bandCleanRms(double fLow, double fHigh) const noexcept {
        if (!prefixCleanPower || cleanBinCount < 4 || bin <= 0.0 || fHigh <= fLow) return spectralRms;
        const std::size_t b0 = std::clamp<std::size_t>(static_cast<std::size_t>(std::floor(std::max(bin * 2.0, fLow) / bin)), 2, cleanBinCount - 1);
        const std::size_t b1 = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(fHigh / bin)), b0, cleanBinCount - 1);
        const double pDiff = std::max(0.0, (*prefixCleanPower)[b1] - (*prefixCleanPower)[b0 - 1]);
        return std::sqrt(pDiff);
    }

    // Maximum learned stationary background floor inside [fLow, fHigh] (detects 60Hz/motor spurs inside PLL passband!)
    double maxFloorInBand(double fLow, double fHigh) const noexcept {
        if (!floorBins || cleanBinCount < 6 || bin <= 0.0 || fHigh < fLow) return 0.0;
        const std::size_t b0 = std::clamp<std::size_t>(
            static_cast<std::size_t>(std::floor(std::max(bin, fLow) / bin)), 1, cleanBinCount - 1);
        const std::size_t b1 = std::clamp<std::size_t>(
            static_cast<std::size_t>(std::ceil(std::max(bin, fHigh) / bin)), b0, cleanBinCount - 1);
        double hi = 0.0;
        for (std::size_t b = b0; b <= b1; ++b) {
            hi = std::max(hi, (*floorBins)[b]);
        }
        return hi;
    }

    // Fast order-statistic background noise bin amplitude around centerHz (for narrowband PLL CNR)
    double rawFloorNearHz(double centerHz) const noexcept {
        if (!floorBins || cleanBinCount < 8 || bin <= 0.0 || centerHz <= 0.0) return 1e-7;
        const int cBin = std::clamp(static_cast<int>(std::lround(centerHz / bin)), 2, static_cast<int>(cleanBinCount) - 2);
        std::array<double, 16> ringVals{};
        std::size_t cnt = 0;
        for (int d = -8; d <= 8; ++d) {
            if (d >= -1 && d <= 1) continue;
            const int b = cBin + d;
            if (b >= 2 && b < static_cast<int>(cleanBinCount) && cnt < ringVals.size()) {
                ringVals[cnt++] = (*floorBins)[static_cast<std::size_t>(b)];
            }
        }
        if (cnt == 0) return (*floorBins)[static_cast<std::size_t>(cBin)];
        const std::size_t qIdx = (cnt * 40) / 100;
        std::nth_element(ringVals.begin(), ringVals.begin() + static_cast<std::ptrdiff_t>(qIdx),
                         ringVals.begin() + static_cast<std::ptrdiff_t>(cnt));
        return std::max(1e-8, ringVals[qIdx]);
    }

    // Fast O(1) peak whitened amplitude lookup within +-relTol around centerHz (for SWIPE' valley lobes)
    double cleanAmpNearHz(double centerHz, double relTol = 0.018) const noexcept {
        if (!cleanBins || cleanBinCount < 4 || bin <= 0.0 || centerHz <= 0.0) return 0.0;
        const double f0 = std::max(bin, centerHz * (1.0 - relTol) - 0.5 * bin);
        const double f1 = centerHz * (1.0 + relTol) + 0.5 * bin;
        const std::size_t b0 = std::clamp<std::size_t>(static_cast<std::size_t>(std::floor(f0 / bin)), 1, cleanBinCount - 1);
        const std::size_t b1 = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(f1 / bin)), b0, cleanBinCount - 1);
        double best = 0.0;
        for (std::size_t b = b0; b <= b1; ++b) {
            best = std::max(best, (*cleanBins)[b]);
        }
        return best;
    }

    // Order-Statistic CFAR (35th-percentile Rayleigh-unbiased continuum, scale = E[R]/Q_0.35(R) = 1.3503):
    // Immune to neighboring chord strings' discrete harmonic lines while capturing broadband friction & formant skirts.
    double continuumAroundHz(double centerHz, double halfSpanHz) const noexcept {
        if (!cleanBins || cleanBinCount < 6 || bin <= 0.0) return spectralRms;
        const double f0 = std::max(bin * 2.0, centerHz - std::max(bin * 3.0, halfSpanHz));
        const double f1 = centerHz + std::max(bin * 3.0, halfSpanHz);
        const std::size_t b0 = std::clamp<std::size_t>(static_cast<std::size_t>(std::floor(f0 / bin)), 2, cleanBinCount - 2);
        const std::size_t b1 = std::clamp<std::size_t>(static_cast<std::size_t>(std::ceil(f1 / bin)), b0, cleanBinCount - 2);
        const std::size_t span = b1 - b0 + 1;
        std::array<double, 48> sample{};
        std::size_t cnt = 0;
        const std::size_t stride = std::max<std::size_t>(1, (span + 47) / 48);
        for (std::size_t b = b0; b <= b1 && cnt < sample.size(); b += stride) {
            sample[cnt++] = (*cleanBins)[b];
        }
        if (cnt == 0) return 1e-8;
        const std::size_t qIdx = (cnt * 35) / 100;
        std::nth_element(sample.begin(), sample.begin() + static_cast<std::ptrdiff_t>(qIdx),
                         sample.begin() + static_cast<std::ptrdiff_t>(cnt));
        return std::max(1e-9, sample[qIdx] * 1.35026);
    }
};

class TrebleHarmonicSidecar {
public:
    static constexpr std::size_t kFftSize = 2048;
    static constexpr std::size_t kHalfSize = kFftSize / 2;

    struct SidecarPeak {
        bool valid = false;
        double hz = 0.0;
        double amplitude = 0.0;
        double snr = 0.0;
        double coherence = 0.65;
        double sharpness = 0.0;
        double stretchCents = 0.0;
        double phaseRad = 0.0;
    };

    struct VerifyResult {
        bool verified = false;
        int hitCount = 0;
        SidecarPeak h2{};
        SidecarPeak h3{};
        SidecarPeak h4{};
    };

    TrebleHarmonicSidecar() noexcept {
        for (std::size_t i = 0; i < kFftSize; ++i) {
            reverse_[i] = static_cast<std::uint16_t>((reverse_[i >> 1] >> 1) | ((i & 1u) * kHalfSize));
            window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(tau * static_cast<double>(i) / static_cast<double>(kFftSize)));
        }
        for (std::size_t i = 0; i < kHalfSize; ++i) {
            cosine_[i] = static_cast<float>(std::cos(-tau * static_cast<double>(i) / static_cast<double>(kFftSize)));
            sine_[i] = static_cast<float>(std::sin(-tau * static_cast<double>(i) / static_cast<double>(kFftSize)));
        }
        reset();
    }

    void reset() noexcept {
        previousRawEnd_ = 0;
        lastAnalysedRawEnd_ = 0;
        continuousHop_ = false;
        lastHopSamples_ = 0;
        amplitude_.fill(0.0f);
        phase_.fill(0.0f);
        previousPhase_.fill(0.0f);
        idleSpur_.fill(0.0f);
        spurDuty_.fill(0.0f);
    }

    bool isReadyFor(std::uint64_t syncRawEnd) const noexcept {
        return syncRawEnd != 0 && lastAnalysedRawEnd_ == syncRawEnd && maxScanBin_ > minScanBin_ + 8;
    }

    static double maxTrebleAlphaB(double f0) noexcept {
        const double t = std::clamp((f0 - 1100.0) / 3100.0, 0.0, 1.0);
        return 3.0 + 13.5 * std::pow(t, 1.15);
    }

    void learnIdle(const std::array<float, rawRingSize>& rawRing,
                   std::uint64_t syncRawEnd,
                   double sampleRate) noexcept {
        if (sampleRate < 24000.0 || syncRawEnd < kFftSize) return;
        configureBand(sampleRate);
        if (maxScanBin_ <= minScanBin_ + 8) return;
        if (loadZeroMeanWindow(rawRing, syncRawEnd) < 0.25) return;
        transform();
        constexpr float scale = 4.0f / static_cast<float>(kFftSize);
        double powSum = 0.0;
        for (std::size_t k = minScanBin_; k <= maxScanBin_; ++k) {
            const float re = real_[k];
            const float im = imag_[k];
            const float a = std::sqrt(re * re + im * im) * scale;
            amplitude_[k] = a;
            powSum += static_cast<double>(a) * static_cast<double>(a);
        }
        if (std::sqrt(powSum / static_cast<double>(maxScanBin_ - minScanBin_ + 1)) < 1e-7) return;
        for (std::size_t k = minScanBin_ + 2; k + 2 <= maxScanBin_; ++k) {
            const float a = amplitude_[k];
            const float wingRef = median6(
                amplitude_[std::max(minScanBin_, k - 8)],
                amplitude_[std::max(minScanBin_, k - 6)],
                amplitude_[std::max(minScanBin_, k - 4)],
                amplitude_[std::min(maxScanBin_, k + 4)],
                amplitude_[std::min(maxScanBin_, k + 6)],
                amplitude_[std::min(maxScanBin_, k + 8)]);
            const bool narrowSpur = (a >= amplitude_[k - 1] && a > amplitude_[k + 1] &&
                                     a > std::max(1e-10f, wingRef) * 2.55f);
            idleSpur_[k] = 0.90f * idleSpur_[k] + (narrowSpur ? 0.10f : 0.0f);
            spurDuty_[k] = 0.92f * spurDuty_[k] + (narrowSpur ? 0.08f : 0.0f);
        }
    }

    void analyse(const std::array<float, rawRingSize>& rawRing,
                 std::uint64_t syncRawEnd,
                 double sampleRate,
                 std::size_t nominalRawHop,
                 double activeFreezeF0 = 0.0) noexcept {
        if (sampleRate < 24000.0 || syncRawEnd < kFftSize) return;
        if (lastAnalysedRawEnd_ == syncRawEnd && syncRawEnd != 0) return;
        configureBand(sampleRate);
        if (maxScanBin_ <= minScanBin_ + 8) return;
        if (loadZeroMeanWindow(rawRing, syncRawEnd) < 0.20) return;
        transform();

        const std::uint64_t rawHop = (previousRawEnd_ != 0 && syncRawEnd > previousRawEnd_)
            ? (syncRawEnd - previousRawEnd_)
            : 0;
        continuousHop_ = (rawHop > 0 && rawHop <= std::max<std::size_t>(kHalfSize, nominalRawHop * 2));
        lastHopSamples_ = continuousHop_ ? static_cast<std::size_t>(rawHop) : 0;

        constexpr float scale = 4.0f / static_cast<float>(kFftSize);
        for (std::size_t k = minScanBin_; k <= maxScanBin_; ++k) {
            previousPhase_[k] = phase_[k];
            const float re = real_[k];
            const float im = imag_[k];
            amplitude_[k] = std::sqrt(re * re + im * im) * scale;
            phase_[k] = std::atan2(im, re);
        }

        for (std::size_t k = minScanBin_ + 2; k + 2 <= maxScanBin_; ++k) {
            const double binHz = static_cast<double>(k) * currentBin_;
            bool nearFrozenHarmonic = false;
            if (activeFreezeF0 >= 1100.0) {
                for (int h = 2; h <= 5; ++h) {
                    const double fh = activeFreezeF0 * static_cast<double>(h);
                    if (binHz >= fh * 0.96 && binHz <= fh * 1.14) {
                        nearFrozenHarmonic = true;
                        break;
                    }
                }
            }
            if (!nearFrozenHarmonic) {
                const float a = amplitude_[k];
                const float wingRef = median6(
                    amplitude_[std::max(minScanBin_, k - 8)],
                    amplitude_[std::max(minScanBin_, k - 6)],
                    amplitude_[std::max(minScanBin_, k - 4)],
                    amplitude_[std::min(maxScanBin_, k + 4)],
                    amplitude_[std::min(maxScanBin_, k + 6)],
                    amplitude_[std::min(maxScanBin_, k + 8)]);
                const bool narrowSpur = (a >= amplitude_[k - 1] && a > amplitude_[k + 1] &&
                                         a > std::max(1e-10f, wingRef) * 2.60f);
                spurDuty_[k] = 0.96f * spurDuty_[k] + (narrowSpur ? 0.04f : 0.0f);
            }
        }

        previousRawEnd_ = syncRawEnd;
        lastAnalysedRawEnd_ = syncRawEnd;
    }

    SidecarPeak findOvertone(double f0,
                             int order,
                             double minSnr,
                             double minSharpness,
                             double minAbsAmp = 1e-8) const noexcept {
        SidecarPeak best{};
        if (f0 <= 0.0 || order < 2 || maxScanBin_ <= minScanBin_ + 8) return best;
        const double maxAlpha = maxTrebleAlphaB(f0);
        const double cLo = -15.0;
        const double cHi = std::min(195.0, 18.0 + maxAlpha * static_cast<double>(order * order - 1));
        const double nominalHz = f0 * static_cast<double>(order);
        const double fLo = nominalHz * std::exp2(cLo / 1200.0);
        const double fHi = nominalHz * std::exp2(cHi / 1200.0);
        const double bandMinHz = std::max(4550.0, static_cast<double>(minScanBin_ + 2) * currentBin_);
        const double bandMaxHz = std::min(19000.0, static_cast<double>(maxScanBin_ - 3) * currentBin_);
        if (fHi < bandMinHz || fLo > bandMaxHz) return best;

        const std::size_t b0 = std::max(minScanBin_ + 2,
            static_cast<std::size_t>(std::floor(std::max(bandMinHz, fLo) / currentBin_)));
        const std::size_t b1 = std::min(maxScanBin_ - 3,
            static_cast<std::size_t>(std::ceil(std::min(bandMaxHz, fHi) / currentBin_)));
        if (b1 < b0) return best;

        for (std::size_t k = b0; k <= b1; ++k) {
            const double roughHz = static_cast<double>(k) * currentBin_;
            if (isStationarySpurBin(k, roughHz)) continue;
            const double a = static_cast<double>(amplitude_[k]);
            if (a < minAbsAmp || a < static_cast<double>(amplitude_[k - 1]) || a <= static_cast<double>(amplitude_[k + 1])) {
                continue;
            }

            std::array<double, 28> wings{};
            std::size_t wCnt = 0;
            const std::size_t lEnd = (k > minScanBin_ + 2) ? (k - 2) : minScanBin_;
            const std::size_t lBeg = (lEnd > minScanBin_ + 12) ? (lEnd - 12) : minScanBin_;
            for (std::size_t b = lBeg; b < lEnd && wCnt < wings.size(); ++b) {
                if (!isStationarySpurBin(b, static_cast<double>(b) * currentBin_)) {
                    wings[wCnt++] = static_cast<double>(amplitude_[b]);
                }
            }
            const std::size_t rBeg = std::min(maxScanBin_, k + 3);
            const std::size_t rEnd = std::min(maxScanBin_, rBeg + 12);
            for (std::size_t b = rBeg; b <= rEnd && wCnt < wings.size(); ++b) {
                if (!isStationarySpurBin(b, static_cast<double>(b) * currentBin_)) {
                    wings[wCnt++] = static_cast<double>(amplitude_[b]);
                }
            }
            if (wCnt < 8) continue;
            const std::size_t qIdx = (wCnt * 42) / 100;
            std::nth_element(wings.begin(), wings.begin() + static_cast<std::ptrdiff_t>(qIdx),
                             wings.begin() + static_cast<std::ptrdiff_t>(wCnt));
            const double localFloor = std::max(1e-9, wings[qIdx] * 1.201);

            const double aL = std::max(1e-12, static_cast<double>(amplitude_[k - 1]));
            const double aR = std::max(1e-12, static_cast<double>(amplitude_[k + 1]));
            const double left = std::log(aL / a);
            const double right = std::log(aR / a);
            const double denom = left + right;
            const double offset = (denom < -1e-12) ? std::clamp(0.5 * (left - right) / denom, -0.5, 0.5) : 0.0;
            const double trueAmp = a * std::exp(std::clamp(-0.25 * (left - right) * offset, 0.0, 0.45));
            const double snr = trueAmp / localFloor;
            if (snr < minSnr) continue;

            const double interpHz = (static_cast<double>(k) + offset) * currentBin_;
            double hz = interpHz;
            double coh = 0.64;
            if (continuousHop_ && lastHopSamples_ > 0) {
                const double curAng = static_cast<double>(phase_[k]) / tau;
                const double prevAng = static_cast<double>(previousPhase_[k]) / tau;
                const double advance = curAng - prevAng -
                    static_cast<double>(k) * static_cast<double>(lastHopSamples_) / static_cast<double>(kFftSize);
                const double phaseHz = static_cast<double>(k) * currentBin_ +
                    (advance - std::round(advance)) * currentRate_ / static_cast<double>(lastHopSamples_);
                const double errBins = std::abs(phaseHz - interpHz) / std::max(1e-9, currentBin_);
                coh = std::clamp(1.0 - errBins / 0.75, 0.08, 1.0);
                if (snr >= 5.0 && errBins < 0.55) {
                    hz = phaseHz;
                }
            }

            const double dc = cents(hz, nominalHz);
            if (dc < cLo || dc > cHi) continue;

            const double curvScore = std::clamp((-denom - 0.38) / 0.84, 0.0, 1.0);
            const double sk2 = 0.5 * (static_cast<double>(amplitude_[k - 2]) + static_cast<double>(amplitude_[k + 2])) / a;
            const double skirtScore = std::clamp((0.36 - sk2) / 0.23, 0.0, 1.0);
            double sharp = std::clamp(0.54 * curvScore + 0.46 * skirtScore, 0.0, 1.0);
            if (sharp < minSharpness && snr >= 7.5 && k >= minScanBin_ + 5 && k + 5 <= maxScanBin_) {
                const double outer = 0.5 * (static_cast<double>(amplitude_[k - 4]) + static_cast<double>(amplitude_[k + 4])) / a;
                if (outer < 0.28) {
                    sharp = std::max(sharp, std::clamp((0.36 - outer) / 0.24, 0.0, 0.82));
                }
            }
            if (sharp < minSharpness) continue;

            // Local +/-14-bin (~328 Hz) Wiener spectral flatness guard rejects broad sibilance/friction humps.
            const std::size_t nb0 = (k > minScanBin_ + 14) ? (k - 14) : minScanBin_;
            const std::size_t nb1 = std::min(maxScanBin_, k + 14);
            double logSum = 0.0;
            double arithSum = 0.0;
            std::size_t nbCnt = 0;
            for (std::size_t b = nb0; b <= nb1; ++b) {
                const double v = std::max(1e-12, static_cast<double>(amplitude_[b]));
                logSum += std::log(v);
                arithSum += v;
                ++nbCnt;
            }
            if (nbCnt >= 10) {
                const double locFlat = std::exp(logSum / static_cast<double>(nbCnt)) /
                                       std::max(1e-12, arithSum / static_cast<double>(nbCnt));
                if (locFlat >= 0.72) continue;
            }

            if (!best.valid || snr > best.snr) {
                best.valid = true;
                best.hz = hz;
                best.amplitude = trueAmp;
                best.snr = snr;
                best.coherence = coh;
                best.sharpness = sharp;
                best.stretchCents = dc;
                best.phaseRad = static_cast<double>(phase_[k]);
            }
        }
        return best;
    }

    VerifyResult verify(double f0,
                        double p0Snr,
                        double p0Amp,
                        bool hasMain2f) const noexcept {
        VerifyResult res{};
        if (f0 <= 1150.0 || maxScanBin_ <= minScanBin_ + 8) return res;
        const double minAbs = std::max(1e-8, p0Amp * 0.0010);
        res.h2 = findOvertone(f0, 2, 4.45, 0.53, minAbs);
        res.h3 = findOvertone(f0, 3, 4.20, 0.51, minAbs);
        res.h4 = findOvertone(f0, 4, 4.00, 0.51, minAbs);

        if (res.h2.valid && res.h3.valid && res.h3.stretchCents < res.h2.stretchCents - 12.0) {
            res.h3 = SidecarPeak{};
        }
        if (res.h3.valid && res.h4.valid && res.h4.stretchCents < res.h3.stretchCents - 14.0) {
            res.h4 = SidecarPeak{};
        }
        if (res.h2.valid && res.h4.valid && res.h4.stretchCents < res.h2.stretchCents - 12.0) {
            res.h4 = SidecarPeak{};
        }

        res.hitCount = (res.h2.valid ? 1 : 0) + (res.h3.valid ? 1 : 0) + (res.h4.valid ? 1 : 0);
        if (f0 >= 2300.0) {
            res.verified = res.h2.valid ||
                           (res.h3.valid && res.h4.valid) ||
                           (res.h3.valid && p0Snr >= 8.5 && res.h3.snr >= 5.2);
        } else {
            res.verified = (hasMain2f && (res.h3.valid || res.h4.valid)) ||
                           (res.h3.valid && res.h4.valid);
        }
        return res;
    }

    bool hasOddHarmonicEvidence(double fLo, double minAmp = 1e-8) const noexcept {
        if (fLo < 920.0 || maxScanBin_ <= minScanBin_ + 8) return false;
        const auto h3 = findOvertone(fLo, 3, 4.00, 0.50, minAmp);
        if (h3.valid) return true;
        const auto h5 = findOvertone(fLo, 5, 4.00, 0.50, minAmp);
        return h5.valid;
    }

private:
    static float median6(float a0, float a1, float a2, float a3, float a4, float a5) noexcept {
        std::array<float, 6> v{a0, a1, a2, a3, a4, a5};
        std::nth_element(v.begin(), v.begin() + 2, v.end());
        const float lo = v[2];
        std::nth_element(v.begin(), v.begin() + 3, v.end());
        return 0.5f * (lo + v[3]);
    }

    bool isStationarySpurBin(std::size_t k, double roughHz) const noexcept {
        if (k < minScanBin_ || k > maxScanBin_) return false;
        if (idleSpur_[k] >= 0.28f) return true;
        if (roughHz >= 13500.0 && spurDuty_[k] >= 0.34f) return true;
        if (k > minScanBin_ && idleSpur_[k - 1] >= 0.34f) return true;
        if (k + 1 <= maxScanBin_ && idleSpur_[k + 1] >= 0.34f) return true;
        return false;
    }

    void configureBand(double sampleRate) noexcept {
        currentRate_ = sampleRate;
        currentBin_ = sampleRate / static_cast<double>(kFftSize);
        const double maxHz = std::min(19200.0, sampleRate * 0.43);
        minScanBin_ = std::clamp<std::size_t>(
            static_cast<std::size_t>(std::floor(4500.0 / currentBin_)), 4, kHalfSize - 4);
        maxScanBin_ = std::clamp<std::size_t>(
            static_cast<std::size_t>(std::ceil(maxHz / currentBin_)), minScanBin_, kHalfSize - 3);
    }

    double loadZeroMeanWindow(const std::array<float, rawRingSize>& rawRing,
                              std::uint64_t syncRawEnd) noexcept {
        std::size_t liveCount = 0;
        float sum = 0.0f;
        float liveWinSum = 0.0f;
        const std::size_t baseIdx = static_cast<std::size_t>((syncRawEnd - kFftSize) & (rawRingSize - 1));
        for (std::size_t i = 0; i < kFftSize; ++i) {
            const float s = rawRing[(baseIdx + i) & (rawRingSize - 1)];
            if (std::abs(s) > 5e-7f) {
                sum += s;
                liveWinSum += window_[i];
                ++liveCount;
            }
        }
        if (liveCount == 0) {
            real_.fill(0.0f);
            imag_.fill(0.0f);
            return 0.0;
        }
        const float mean = sum / static_cast<float>(liveCount);
        for (std::size_t i = 0; i < kFftSize; ++i) {
            const float s = rawRing[(baseIdx + i) & (rawRingSize - 1)];
            real_[reverse_[i]] = (s - mean) * window_[i];
            imag_[reverse_[i]] = 0.0f;
        }
        return std::clamp(static_cast<double>(liveWinSum) / (0.5 * static_cast<double>(kFftSize)), 0.0, 1.0);
    }

    void transform() noexcept {
        for (std::size_t span = 2; span <= kFftSize; span *= 2) {
            const std::size_t half = span / 2;
            const std::size_t step = kFftSize / span;
            for (std::size_t start = 0; start < kFftSize; start += span) {
                for (std::size_t j = 0; j < half; ++j) {
                    const std::size_t a = start + j;
                    const std::size_t b = a + half;
                    const std::size_t k = j * step;
                    const float re = real_[b] * cosine_[k] - imag_[b] * sine_[k];
                    const float im = real_[b] * sine_[k] + imag_[b] * cosine_[k];
                    real_[b] = real_[a] - re;
                    imag_[b] = imag_[a] - im;
                    real_[a] += re;
                    imag_[a] += im;
                }
            }
        }
    }

    std::array<std::uint16_t, kFftSize> reverse_{};
    std::array<float, kFftSize> window_{}, real_{}, imag_{};
    std::array<float, kHalfSize> cosine_{}, sine_{};
    std::array<float, kHalfSize> amplitude_{}, phase_{}, previousPhase_{}, idleSpur_{}, spurDuty_{};
    std::uint64_t previousRawEnd_ = 0;
    std::uint64_t lastAnalysedRawEnd_ = 0;
    double currentRate_ = 48000.0;
    double currentBin_ = 23.4375;
    std::size_t minScanBin_ = 192;
    std::size_t maxScanBin_ = 820;
    std::size_t lastHopSamples_ = 0;
    bool continuousHop_ = false;
};

class Spectrum {
public:
    explicit Spectrum(std::size_t size)
        : size_(size), reverse_(size), window_(size), real_(size), imag_(size),
          cosine_(size / 2), sine_(size / 2), amplitude_(size / 2), cleanAmp_(size / 2),
          envAmp_(size / 2, 0.0), floorAmp_(size / 2, 0.0), prevCleanAmp_(size / 2, 0.0),
          prefixCleanAmp_(size / 2 + 1), prefixCleanPower_(size / 2 + 1), previousPhase_(size / 2),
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
        ambientCalibrated_ = false;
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
        if (ambientCalibrated_ || !other.ambientCalibrated_) return;
        const std::size_t dstHalf = size_ / 2;
        const std::size_t srcHalf = other.size_ / 2;
        if (dstHalf == 0 || srcHalf == 0) return;
        const double broadbandDensityScale = std::clamp(
            std::pow(static_cast<double>(other.size_) / static_cast<double>(size_), 0.35), 0.65, 1.45);
        for (std::size_t k = 0; k < dstHalf; ++k) {
            const double srcPos = static_cast<double>(k) * static_cast<double>(srcHalf) / static_cast<double>(dstHalf);
            const std::size_t idx = std::min(srcHalf - 1, static_cast<std::size_t>(std::lround(srcPos)));
            const double localCont = multiOffsetContinuumFloor(other.floorAmp_, idx, srcHalf, other.floorAmp_[idx]);
            const bool isNarrowSpur = (other.floorAmp_[idx] > std::max(1e-12, localCont) * 1.85);
            floorAmp_[k] = other.floorAmp_[idx] * (isNarrowSpur ? 1.0 : broadbandDensityScale);
            envAmp_[k] = floorAmp_[k];
        }
        floorSeeded_ = true;
        ambientCalibrated_ = (other.size_ >= size_);
        bootSettleHops_ = (other.size_ >= size_) ? 4 : 8;
    }

    PeakFrame analyse(const std::array<float, ringSize>& ring, std::uint64_t end,
                      double rate, std::size_t nominalHop = 0, double lowerHz = 16.0,
                      const FreezeMask& freeze = {}, bool onsetActive = false,
                      NoiseSuppression nsMode = NoiseSuppression::standard,
                      InputProfile inputProfile = InputProfile::mic,
                      double baseGate = 0.0005, bool probeFirstStrike = false) {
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
        const double liveWinFrac = loadZeroMeanWindow(ring, end);
        transform();

        const std::size_t half = size_ / 2;
        const double rumbleCutHz = std::clamp(lowerHz * 0.76, 12.0, 46.0);
        const std::size_t rumbleCutBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(rumbleCutHz / bin)));
        const std::size_t musicalStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(65.0 / bin)));
        const std::size_t highStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(185.0 / bin)));
        const double minFluxHz = (inputProfile == InputProfile::mic && lowerHz < 58.0) ? 68.0 : 28.0;
        const double fluxLowHz = std::clamp(lowerHz * 0.85, minFluxHz, 95.0);
        const std::size_t fluxStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(fluxLowHz / bin)));
        const std::size_t fluxEndBin = std::min<std::size_t>(half - 1, static_cast<std::size_t>(std::ceil(2800.0 / bin)));

        const std::size_t hiFlatStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(1150.0 / bin)));
        const std::size_t hiFlatEndBin = std::min<std::size_t>(
            half - 1, static_cast<std::size_t>(std::floor(std::min(4500.0, rate * 0.44) / bin)));
        double rawPowerSum = 0.0;
        double activeAmpSum = 0.0;
        std::size_t activeBinCnt = 0;
        double hiFlatLogSum = 0.0;
        double hiFlatArithSum = 0.0;
        std::size_t hiFlatCnt = 0;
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
            if (k >= hiFlatStartBin && k <= hiFlatEndBin) {
                const double aSafe = std::max(1e-12, amplitude_[k]);
                hiFlatLogSum += std::log(aSafe);
                hiFlatArithSum += aSafe;
                ++hiFlatCnt;
            }
        }
        const double rawSpectralRms = std::sqrt(rawPowerSum);
        double rawHiFlatness = 0.0;
        if (hiFlatCnt >= 6 && hiFlatArithSum > static_cast<double>(hiFlatCnt) * 1e-11) {
            const double gm = std::exp(hiFlatLogSum / static_cast<double>(hiFlatCnt));
            const double am = hiFlatArithSum / static_cast<double>(hiFlatCnt);
            rawHiFlatness = std::clamp(gm / std::max(1e-12, am), 0.0, 1.0);
        }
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
            for (int h = 1; h <= 16; ++h) {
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
        const bool deadSilence = (liveWinFrac < 0.18 || rawSpectralRms < 1e-6);
        const double fillComp = 1.0 / std::max(0.14, liveWinFrac);
        if (deadSilence) {
            // Hardware DMA / screen-recorder digital zero warmup: never calibrate ambient floor to 0.0!
        } else if (!floorSeeded_) {
            const bool micAmbientBoot = (inputProfile == InputProfile::mic && !onsetActive &&
                                         (bgNoiseRatio >= 0.10 || rawSpectralRms * fillComp < baseGate * 11.0));
            // Only the MONO short-window probe can request first-strike
            // protection. A partially filled transient is not a floor sample.
            if (!probeFirstStrike && (micAmbientBoot || bgNoiseRatio >= 0.30)) {
                for (std::size_t k = 1; k < half; ++k) {
                    const double compA = amplitude_[k] * fillComp;
                    envAmp_[k] = compA;
                    floorAmp_[k] = frozenBin_[k] ? (bgMeanAmp * fillComp) : (compA * 0.98);
                }
                bootSettleHops_ = 10;
                ambientCalibrated_ = (liveWinFrac >= 0.96);
            } else {
                for (std::size_t k = 1; k < half; ++k) {
                    envAmp_[k] = amplitude_[k];
                    floorAmp_[k] = std::min(amplitude_[k], bgMeanAmp);
                }
                bootSettleHops_ = 0;
                ambientCalibrated_ = false;
            }
            floorSeeded_ = true;
        } else if (!ambientCalibrated_ && !onsetActive && freeze.count == 0 &&
                   ((inputProfile == InputProfile::mic &&
                     (bgNoiseRatio >= 0.065 || rawSpectralRms * fillComp < baseGate * 1.45) &&
                     rawSpectralRms * fillComp < baseGate * ((bgNoiseRatio >= 0.20 && rawHiFlatness >= 0.45) ? 64.0 : 8.5)) ||
                    bgNoiseRatio >= 0.30)) {
            // Deferred / stream-wake ambient calibration (compensates partial Hann fill right as mic stream opens!)
            for (std::size_t k = 1; k < half; ++k) {
                const double compA = amplitude_[k] * fillComp;
                envAmp_[k] = compA;
                if (liveWinFrac >= 0.96) {
                    floorAmp_[k] = 0.30 * floorAmp_[k] + 0.70 * (compA * 0.98);
                } else {
                    floorAmp_[k] = std::max(floorAmp_[k] * 0.92, compA * 0.96);
                }
            }
            bootSettleHops_ = 10;
            if (liveWinFrac >= 0.96) ambientCalibrated_ = true;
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
                const double localRef = multiOffsetContinuumFloor(floorAmp_, k, half, bgMeanAmp);
                // Do not absorb actively swelling narrowband musical entrances (flute/bowed fade-in)!
                const bool swellingEntrance = (!settling && targetEnv > prevEnv * 1.035 && targetEnv > localRef * 2.2);
                if (!frozenBin_[k]) {
                    if (targetEnv < floorAmp_[k]) {
                        floorAmp_[k] += alphaDown * (targetEnv - floorAmp_[k]);
                    } else if (!onsetActive && !swellingEntrance) {
                        const bool sub55RoomBin = (inputProfile == InputProfile::mic && (k * bin) < 55.0);
                        const double effAlpha = (ultraCleanSignal && !sub55RoomBin && a > bgMeanAmp * 6.0) ? 0.005 : baseAlphaUp;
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
        const double quietScale = strongMode
            ? std::clamp((floorRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.38), 0.06, 1.0)
            : std::clamp((floorRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.65), 0.06, 1.0);
        const double broadbandScale = (inputProfile == InputProfile::pickup)
            ? 0.06
            : quietScale;
        const double fullBeta = (inputProfile == InputProfile::pickup) ? 1.50 : (strongMode ? 1.80 : 1.50);
        double strongest = 0.0;
        double musicalStrongest = 0.0;
        double cleanPowerSum = 0.0;
        double musicalPowerSum = 0.0;
        double highPowerSum = 0.0;
        double fluxPowerSum = 0.0;
        cleanAmp_[0] = 0.0;
        prefixCleanAmp_[0] = 0.0;
        prefixCleanPower_[0] = 0.0;

        const double spurBeta = strongMode ? 1.80 : 1.50;
        for (std::size_t k = 1; k < half; ++k) {
            const double nbFloor = std::max({
                floorAmp_[k],
                (k > 1) ? floorAmp_[k - 1] * 0.78 : 0.0,
                (k + 1 < half) ? floorAmp_[k + 1] * 0.78 : 0.0
            });
            const double localRef = multiOffsetContinuumFloor(floorAmp_, k, half, bgMeanAmp);
            // Full-spectrum narrowband stationary spur notch (covers 50/60 Hz mains and sub-synchronous motor harmonics!):
            // Keeps subtracting pre-learned room spurs even when frozenBin_[k] freezes floor updates during an active note!
            const bool isStationarySpur = (nbFloor > std::max(1e-12, localRef) * 1.95) &&
                                          (nbFloor > baseGate * 0.030 || floorRms > baseGate * 0.18);
            const double sub = isStationarySpur
                ? (spurBeta * nbFloor)
                : ((fullBeta * broadbandScale) * nbFloor);
            const double c = std::max(0.0, amplitude_[k] - sub);
            cleanAmp_[k] = c;
            prefixCleanAmp_[k] = prefixCleanAmp_[k - 1] + c;
            const double binPow = (k >= 2) ? ((c * c) / 3.0) : 0.0;
            prefixCleanPower_[k] = prefixCleanPower_[k - 1] + binPow;
            if (k >= 2) {
                strongest = std::max(strongest, c);
                const double p = binPow;
                cleanPowerSum += p;
                if (k >= musicalStartBin) {
                    musicalStrongest = std::max(musicalStrongest, c);
                    musicalPowerSum += p;
                }
                if (k >= highStartBin) highPowerSum += p;
                if (k >= fluxStartBin && k <= fluxEndBin) {
                    const double prevC = prevCleanAmp_[k];
                    const double fluxStepReq = (size_ >= 4096) ? 1.18 : 1.36;
                    if (c > prevC * fluxStepReq && c > floorAmp_[k] * 0.45) {
                        fluxPowerSum += (c * c - prevC * prevC) / 3.0;
                    }
                }
            }
            prevCleanAmp_[k] = c;
        }
        prefixCleanAmp_[half] = prefixCleanAmp_[half - 1];
        prefixCleanPower_[half] = prefixCleanPower_[half - 1];

        const double spectralRms = std::sqrt(cleanPowerSum);
        const double musicalRms = std::sqrt(musicalPowerSum);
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
                const double roughBinHz = k * bin;
                const std::size_t guard = (bin <= 2.20 || roughBinHz < 65.0) ? 2 : 3;
                const std::size_t span = 14;
                // Below 95 Hz on MIC, include sub-rumble bins down to bin 2 so 1/f room air pressure
                // is measured on the low side rather than dividing 35-60 Hz bumps by quiet 70-110 Hz bins.
                const std::size_t minFloorBin = (inputProfile == InputProfile::mic && roughBinHz < 95.0)
                    ? 2
                    : ((k > rumbleCutBin + guard + 3) ? rumbleCutBin : 1);

                // Order-Statistic CFAR (42nd-percentile Rayleigh-calibrated continuum, E[R]/Q_0.42(R) = 1.201):
                // Matches arithmetic mean on broadband & 1/f room noise while preventing closely-spaced
                // low-bass harmonics (C0 16.35 Hz, B0 30.87 Hz, 6E2 82.41 Hz) from masking each other's SNR!
                auto wingOrderFloor = [&](std::size_t b0, std::size_t b1) noexcept -> double {
                    std::array<double, 16> wing{};
                    std::size_t cnt = 0;
                    for (std::size_t b = b0; b <= b1 && cnt < wing.size(); ++b) {
                        wing[cnt++] = cleanAmp_[b];
                    }
                    if (cnt == 0) return -1.0;
                    if (cnt <= 3) {
                        double s = 0.0;
                        for (std::size_t i = 0; i < cnt; ++i) s += wing[i];
                        return s / static_cast<double>(cnt);
                    }
                    const std::size_t qIdx = (cnt * 42) / 100;
                    std::nth_element(wing.begin(), wing.begin() + static_cast<std::ptrdiff_t>(qIdx),
                                     wing.begin() + static_cast<std::ptrdiff_t>(cnt));
                    return wing[qIdx] * 1.201;
                };

                double leftMean = -1.0;
                std::size_t lCnt = 0;
                if (k > minFloorBin + guard) {
                    const std::size_t l1 = k - guard;
                    const std::size_t l0 = (l1 > minFloorBin + span) ? (l1 - span) : minFloorBin;
                    if (l1 > l0) {
                        lCnt = l1 - l0;
                        leftMean = wingOrderFloor(l0, l1 - 1);
                    }
                }

                double rightMean = -1.0;
                std::size_t rCnt = 0;
                if (k + guard + 1 < half) {
                    const std::size_t r0 = k + guard + 1;
                    const std::size_t r1 = std::min(half - 1, r0 + span - 1);
                    if (r1 >= r0) {
                        rCnt = r1 - r0 + 1;
                        rightMean = wingOrderFloor(r0, r1);
                    }
                }

                double localFloor = spectralRms;
                if (lCnt >= 4 && rCnt >= 4) {
                    const double avgBoth = (leftMean * static_cast<double>(lCnt) + rightMean * static_cast<double>(rCnt))
                                           / static_cast<double>(lCnt + rCnt);
                    if (inputProfile == InputProfile::mic && roughBinHz < 95.0) {
                        localFloor = std::max(avgBoth, leftMean * 0.90);
                    } else {
                        localFloor = std::min(avgBoth, std::min(leftMean, rightMean) * 1.14);
                    }
                } else if (lCnt > 0 && rCnt > 0) {
                    const double avgBoth = (leftMean * static_cast<double>(lCnt) + rightMean * static_cast<double>(rCnt))
                                           / static_cast<double>(lCnt + rCnt);
                    localFloor = (inputProfile == InputProfile::mic && roughBinHz < 95.0 && lCnt >= 2)
                        ? std::max(avgBoth, leftMean * 0.88)
                        : avgBoth;
                } else if (rCnt > 0) {
                    localFloor = (inputProfile == InputProfile::mic && roughBinHz < 72.0)
                        ? (rightMean * 1.35)
                        : rightMean;
                } else if (lCnt > 0) {
                    localFloor = leftMean;
                }
                // Rayleigh variance + -53 dB Hann-sidelobe dynamic-range guard
                const double floorGuardScale = (bgNoiseRatio >= 0.28) ? 1.0 : std::max(0.22, broadbandScale);
                localFloor = std::max({1e-9, strongest * 0.0022, localFloor, floorAmp_[k] * rayleighFactor * floorGuardScale});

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

                // Hann mainlobe Q-curvature invariant:
                // Ideal Hann sinusoid has -(left + right) in [1.386, 1.610] and +-2-bin skirt/peak <= 0.114,
                // whereas damped low-Q (Q ~ 8-15) guitar-body / soundhole Helmholtz formants exhibit wide skirts.
                const double curv = -denom;
                const double curvScore = std::clamp((curv - 0.38) / 0.84, 0.0, 1.0);
                double skirtScore = curvScore;
                if (k >= 3 && k + 2 < half) {
                    const double gentleL2 = std::max(1e-12, amplitude_[k - 2] - debias * floorAmp_[k - 2]);
                    const double gentleR2 = std::max(1e-12, amplitude_[k + 2] - debias * floorAmp_[k + 2]);
                    const double skirt2 = (roughBinHz < 55.0)
                        ? std::min(gentleL2, gentleR2)
                        : (0.5 * (gentleL2 + gentleR2));
                    const double skirtRatio = skirt2 / gentleC;
                    skirtScore = std::clamp((0.36 - skirtRatio) / 0.23, 0.0, 1.0);
                }
                double peakSharpness = std::clamp(0.54 * curvScore + 0.46 * skirtScore, 0.0, 1.0);
                // Out-of-unison piano tricord / multi-string course recovery (>=860 Hz, A5..C8):
                // Detuned unison strings (8..24c apart, +-1..3 bins in 2048/4096) flatten +-1..2 bin curvature
                // while dropping steeply outside the +-32c single-semitone cluster at high narrowband SNR.
                if (peakSharpness < 0.80 && roughBinHz >= 1145.0 && snr >= 9.0 &&
                    bgNoiseRatio < 0.27 && rawHiFlatness < 0.46) {
                    const std::size_t uSpan = std::clamp(
                        static_cast<std::size_t>(std::lround((roughBinHz * 0.019) / std::max(1e-6, bin))),
                        std::size_t(2), std::size_t(7));
                    if (k > uSpan && k + uSpan < half) {
                        const double gentleLu = std::max(1e-12, amplitude_[k - uSpan] - debias * floorAmp_[k - uSpan]);
                        const double gentleRu = std::max(1e-12, amplitude_[k + uSpan] - debias * floorAmp_[k + uSpan]);
                        const double outerRatio = 0.5 * (gentleLu + gentleRu) / gentleC;
                        const double maxOuter = std::max(gentleLu, gentleRu) / gentleC;
                        if (outerRatio < 0.28 && maxOuter < 0.38) {
                            // Ensure no lower harmonic-comb sibling sits 68..640 Hz below (above 340 Hz; protects guitar/bass 14f..24f!)
                            const double loHzFloor = std::max(340.0, roughBinHz - 640.0);
                            const std::size_t loCombMin = static_cast<std::size_t>(std::max(1.0, std::floor(loHzFloor / std::max(1e-6, bin))));
                            const std::size_t loCombMax = static_cast<std::size_t>(std::max(1.0, std::floor((roughBinHz - 68.0) / std::max(1e-6, bin))));
                            double maxLoSibling = 0.0;
                            if (loCombMax < k && loCombMin <= loCombMax) {
                                for (std::size_t j = loCombMin; j <= loCombMax; ++j) {
                                    maxLoSibling = std::max(maxLoSibling, amplitude_[j] - debias * floorAmp_[j]);
                                }
                            }
                            if (maxLoSibling < gentleC * 0.20) {
                                const double unisonSharp = std::clamp((0.36 - outerRatio) / 0.24, 0.0, 0.86);
                                peakSharpness = std::max(peakSharpness, unisonSharp);
                            }
                        }
                    }
                }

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
                        peaks_.push_back({hz, trueAmp, snr, coh, peakSharpness});
                        if (hz >= std::max(14.8, lowerHz * 0.94)) maxSnr = std::max(maxSnr, snr);
                    }
                }
            }
            previousPhase_[k] = angle;
        }
        previousEnd_ = end;
        std::sort(peaks_.begin(), peaks_.end(), [](const Peak& a, const Peak& b) { return a.hz < b.hz; });
        return {peaks_, bin, strongest, spectralRms, rawSpectralRms, highBandRms, onsetFluxRms, bgNoiseRatio, maxSnr, musicalStrongest, musicalRms, &cleanAmp_, &floorAmp_, &prefixCleanPower_, half, liveWinFrac, rawHiFlatness};
    }

    // Calibrates ambient background & stationary appliance spurs during pre-gate silence (rms < effectiveGate)
    void learnIdleFloor(const std::array<float, ringSize>& ring,
                        std::uint64_t end,
                        NoiseSuppression nsMode) noexcept {
        if (end < size_) return;
        const double liveWinFrac = loadZeroMeanWindow(ring, end);
        if (liveWinFrac < 0.18) return; // Ignore hardware digital-zero silence!
        transform();
        const std::size_t half = size_ / 2;
        double ampSum = 0.0;
        double powSum = 0.0;
        for (std::size_t k = 1; k < half; ++k) {
            amplitude_[k] = std::hypot(real_[k], imag_[k]) * 4.0 / size_;
            ampSum += amplitude_[k];
            if (k >= 2) powSum += (amplitude_[k] * amplitude_[k]) / 3.0;
        }
        if (std::sqrt(powSum) < 1e-6) return; // Ignore digital-zero silence (< -120 dBFS)
        const double fillComp = 1.0 / std::max(0.14, liveWinFrac);
        const double meanA = (half > 1) ? (ampSum / static_cast<double>(half - 1)) : 0.0;
        if (!floorSeeded_ || !ambientCalibrated_) {
            for (std::size_t k = 1; k < half; ++k) {
                const double compA = amplitude_[k] * fillComp;
                envAmp_[k] = compA;
                floorAmp_[k] = std::max(floorAmp_[k] * 0.92, compA * 0.95);
            }
            bootSettleHops_ = 8;
            floorSeeded_ = true;
            if (liveWinFrac >= 0.96) ambientCalibrated_ = true;
            return;
        }
        const bool strongMode = (nsMode == NoiseSuppression::strong);
        const double alphaUp = (bootSettleHops_ > 0) ? 0.22 : (strongMode ? 0.090 : 0.065);
        const double alphaDown = 0.055;
        if (bootSettleHops_ > 0) --bootSettleHops_;
        for (std::size_t k = 1; k < half; ++k) {
            const double a = amplitude_[k];
            envAmp_[k] = envAmp_[k] * 0.65 + a * 0.35;
            const double tEnv = envAmp_[k];
            const double alpha = (tEnv < floorAmp_[k]) ? alphaDown : alphaUp;
            floorAmp_[k] += alpha * (tEnv - floorAmp_[k]);
            (void)meanA;
        }
    }

private:
    // Evaluates minimum floor across coprime bin offsets {3, 4, 7, 9} so 30/60 Hz harmonic combs
    // (spaced ~5.2 bins apart at 2048/12kHz) never land on adjacent spurs at k+-6 simultaneously!
    static double multiOffsetContinuumFloor(const std::vector<double>& fl,
                                            std::size_t k,
                                            std::size_t half,
                                            double fallback) noexcept {
        double lo = 1e30;
        bool any = false;
        for (std::size_t d : {std::size_t(3), std::size_t(4), std::size_t(7), std::size_t(9)}) {
            if (k > d + 1) { lo = std::min(lo, fl[k - d]); any = true; }
            if (k + d < half) { lo = std::min(lo, fl[k + d]); any = true; }
        }
        return any ? lo : fallback;
    }

    double loadZeroMeanWindow(const std::array<float, ringSize>& ring, std::uint64_t end) noexcept {
        constexpr std::size_t kBlk = 16;
        std::size_t liveCount = 0;
        double sum = 0.0;
        double liveWinSum = 0.0;
        for (std::size_t b = 0; b < size_; b += kBlk) {
            float blkMax = 0.0f;
            for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
                blkMax = std::max(blkMax, std::abs(ring[(end - size_ + b + j) & (ringSize - 1)]));
            }
            if (blkMax > 5e-7f) {
                for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
                    sum += ring[(end - size_ + b + j) & (ringSize - 1)];
                    liveWinSum += window_[b + j];
                    ++liveCount;
                }
            }
        }
        if (liveCount == 0) {
            std::fill(real_.begin(), real_.end(), 0.0);
            std::fill(imag_.begin(), imag_.end(), 0.0);
            return 0.0;
        }
        const double mean = sum / static_cast<double>(liveCount);
        for (std::size_t b = 0; b < size_; b += kBlk) {
            float blkMax = 0.0f;
            for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
                blkMax = std::max(blkMax, std::abs(ring[(end - size_ + b + j) & (ringSize - 1)]));
            }
            const bool live = (blkMax > 5e-7f);
            for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
                const std::size_t i = b + j;
                if (!live) {
                    real_[reverse_[i]] = 0.0;
                    imag_[reverse_[i]] = 0.0;
                } else {
                    const double centered = ring[(end - size_ + i) & (ringSize - 1)] - mean;
                    real_[reverse_[i]] = centered * window_[i];
                    imag_[reverse_[i]] = 0.0;
                }
            }
        }
        return std::clamp(liveWinSum / (0.5 * static_cast<double>(size_)), 0.0, 1.0);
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
    std::vector<double> amplitude_, cleanAmp_, envAmp_, floorAmp_, prevCleanAmp_, prefixCleanAmp_, prefixCleanPower_, previousPhase_;
    std::vector<std::uint8_t> frozenBin_;
    std::vector<Peak> peaks_;
    std::uint64_t previousEnd_ = 0;
    bool floorSeeded_ = false;
    bool ambientCalibrated_ = false;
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
    double hnrDb = 0.0;
    double periodRetention = 1.0;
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
        ambientCal2048_ = false;
        ambientCal4096_ = false;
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
                       bool upperHarmonicBandOnly = false,
                       double customHpHz = 0.0) {
        NsdfResult out;
        const std::size_t W = std::min(winSize, maxW_);
        if (W < 256 || end < W) return out;
        const std::size_t N = W * 2;

        // 4th-order Butterworth High-Pass Filter removes room/desk/VBUS infrasonic rumble BEFORE NSDF.
        // When upperHarmonicBandOnly is active, cuts <142 Hz low-frequency fan/compressor roar so 6E2/5A2/Bass
        // overtones (2f..8f) recover clean T0 periodicity without 50-130 Hz rumble inflating m(tau)!
        const double minHpFloor = (allowInfrasonic || inputProfile == InputProfile::pickup) ? 11.0 : 14.5;
        const double hpHz = (customHpHz > 0.0)
            ? customHpHz
            : (upperHarmonicBandOnly ? 142.0 : std::clamp(lowerHz * 0.72, minHpFloor, 54.0));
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
        constexpr std::size_t kBlk = 16;
        std::size_t liveSamples = 0;
        for (std::size_t b = 0; b < W; b += kBlk) {
            double blkMax = 0.0;
            for (std::size_t j = 0; j < kBlk && (b + j) < W; ++j) {
                blkMax = std::max(blkMax, std::abs(static_cast<double>(ring[(startIdx + b + j) & (ringSize - 1)])));
            }
            if (blkMax > 5e-7) liveSamples += std::min<std::size_t>(kBlk, W - b);
        }
        for (std::size_t i = 0; i < W; ++i) {
            const double raw = ring[(startIdx + i) & (ringSize - 1)];
            const double h = s2.step(s1.step(raw, b0, b1, b2, a1, a2), b0, b1, b2, a1, a2);
            lpState += lpAlpha * (h - lpState);
            buf_[i] = lpState;
            mean += lpState;
        }
        const double nsdfLiveFrac = std::clamp(static_cast<double>(liveSamples) / static_cast<double>(W), 0.0, 1.0);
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
            bool& ambientCal = (N == 8192) ? ambientCal4096_ : ambientCal2048_;
            unsigned& settleHops = (N == 8192) ? settleHops4096_ : settleHops2048_;
            if (!ambientCal && !upperHarmonicBandOnly) {
                if (!seeded && N == 8192 && seeded2048_ && ambientCal2048_) {
                    for (std::size_t k = 0; k <= 4096; ++k) {
                        floor4096_[k] = floor2048_[k / 2] * 1.55;
                        env4096_[k] = floor4096_[k];
                    }
                    seeded = true;
                    ambientCal = false;
                    settleHops = 8;
                } else if (N == 4096 && seeded4096_ && ambientCal4096_) {
                    for (std::size_t k = 0; k <= 2048; ++k) {
                        floor2048_[k] = floor4096_[k * 2] * 0.65;
                        env2048_[k] = floor2048_[k];
                    }
                    seeded = true;
                    ambientCal = true;
                    settleHops = 4;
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
            const double rawTimeRms = std::sqrt(std::max(0.0, rawSqSum) / static_cast<double>(W));
            const double nsdfFillComp = 1.0 / std::max(0.14, nsdfLiveFrac);
            if (nsdfLiveFrac < 0.18 || rawTimeRms < 1e-6) {
                // Ignore dead digital-zero warmup frames
            } else if (upperHarmonicBandOnly && seeded) {
                // Read-only floor usage on auxiliary upper-band pass so wideband floor state is never altered
            } else if (!seeded) {
                const bool micAmbientBoot = (inputProfile == InputProfile::mic && !onsetActive &&
                                             (bgNoiseRatio >= 0.10 || rawTimeRms * nsdfFillComp < baseGate * 11.0));
                if (micAmbientBoot || bgNoiseRatio >= 0.30) {
                    for (std::size_t k = 0; k <= half; ++k) {
                        const double compM = powerScratch_[k] * nsdfFillComp;
                        envVec[k] = compM;
                        floorVec[k] = frozenBin_[k] ? (bgMeanMag * nsdfFillComp) : (compM * 0.98);
                    }
                    settleHops = 10;
                    ambientCal = (nsdfLiveFrac >= 0.96);
                } else {
                    for (std::size_t k = 0; k <= half; ++k) {
                        envVec[k] = powerScratch_[k];
                        floorVec[k] = std::min(powerScratch_[k], bgMeanMag);
                    }
                    settleHops = 0;
                    ambientCal = false;
                }
                seeded = true;
            } else if (!ambientCal && !upperHarmonicBandOnly && !onsetActive && freeze.count == 0 &&
                       ((inputProfile == InputProfile::mic &&
                         (bgNoiseRatio >= 0.065 || rawTimeRms * nsdfFillComp < baseGate * 1.35) &&
                         rawTimeRms * nsdfFillComp < baseGate * ((bgNoiseRatio >= 0.20) ? 64.0 : 8.5)) ||
                        bgNoiseRatio >= 0.30)) {
                for (std::size_t k = 0; k <= half; ++k) {
                    const double compM = powerScratch_[k] * nsdfFillComp;
                    envVec[k] = compM;
                    if (nsdfLiveFrac >= 0.96) {
                        floorVec[k] = 0.30 * floorVec[k] + 0.70 * (compM * 0.98);
                    } else {
                        floorVec[k] = std::max(floorVec[k] * 0.92, compM * 0.96);
                    }
                }
                settleHops = 10;
                if (nsdfLiveFrac >= 0.96) ambientCal = true;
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
                    double localRef = 1e30;
                    bool anyRef = false;
                    for (std::size_t d : {std::size_t(6), std::size_t(8), std::size_t(13), std::size_t(17)}) {
                        if (k > d + 1) { localRef = std::min(localRef, floorVec[k - d]); anyRef = true; }
                        if (k + d <= half) { localRef = std::min(localRef, floorVec[k + d]); anyRef = true; }
                    }
                    if (!anyRef) localRef = bgMeanMag;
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
            const double quietScale = strongMode
                ? std::clamp((floorTimeRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.38), 0.06, 1.0)
                : std::clamp((floorTimeRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.65), 0.06, 1.0);
            const double broadbandScale = (inputProfile == InputProfile::pickup)
                ? 0.06
                : quietScale;
            const double fullSubBeta = (inputProfile == InputProfile::pickup) ? 1.52 : (strongMode ? 1.78 : 1.52);
            const double minBroadbandG = strongMode ? 0.11 : 0.13;
            const double broadbandFloorG = 1.0 - broadbandScale * (1.0 - minBroadbandG);
            specRe_[0] = 0.0;
            specIm_[0] = 0.0;
            specRe_[half] = 0.0;
            specIm_[half] = 0.0;
            const double spurSubBeta = strongMode ? 1.78 : 1.52;
            for (std::size_t k = 1; k < half; ++k) {
                const double mag = powerScratch_[k];
                const double nbFloor = std::max({
                    floorVec[k],
                    floorVec[k - 1] * 0.78,
                    (k + 1 <= half) ? floorVec[k + 1] * 0.78 : 0.0
                });
                double localBase = 1e30;
                bool anyBase = false;
                for (std::size_t d : {std::size_t(6), std::size_t(8), std::size_t(13), std::size_t(17)}) {
                    if (k > d + 1) { localBase = std::min(localBase, floorVec[k - d]); anyBase = true; }
                    if (k + d <= half) { localBase = std::min(localBase, floorVec[k + d]); anyBase = true; }
                }
                if (!anyBase) localBase = bgMeanMag;
                const bool isStationaryToneBin = (nbFloor > std::max(1e-12, localBase) * 1.95) &&
                                                 (floorTimeRms > baseGate * 0.14 || nbFloor > bgMeanMag * 2.3);
                const double sub = isStationaryToneBin
                    ? (spurSubBeta * nbFloor)
                    : ((fullSubBeta * broadbandScale) * nbFloor);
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
                recordKeyMax(bestLagInLobe, minLag, maxLag, W, invN, totalSq, rate, out);
                inPositiveLobe = false;
            }
        }
        if (inPositiveLobe && bestLagInLobe > 0 && bestLagInLobe < maxLag &&
            nsdf_[bestLagInLobe] >= nsdf_[bestLagInLobe - 1] &&
            nsdf_[bestLagInLobe] >= nsdf_[bestLagInLobe + 1]) {
            recordKeyMax(bestLagInLobe, minLag, maxLag, W, invN, totalSq, rate, out);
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

    // Direct clarity lookup near a specific expected fundamental
    double clarityNearHz(const NsdfResult& res, double targetHz, double maxCentsTol = 58.0) const noexcept {
        double best = 0.0;
        for (const auto& km : res.maxima) {
            if (std::abs(cents(km.hz, targetHz)) <= maxCentsTol) {
                best = std::max(best, km.clarity);
            }
        }
        return best;
    }

    // Two-period correlation retention r'(2*tau0)/r'(tau0) lookup near targetHz
    double retentionNearHz(const NsdfResult& res, double targetHz, double maxCentsTol = 58.0) const noexcept {
        double best = -1.0;
        for (const auto& km : res.maxima) {
            if (std::abs(cents(km.hz, targetHz)) <= maxCentsTol) {
                best = std::max(best, km.periodRetention);
            }
        }
        return (best >= 0.0) ? best : 0.90;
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

    double evalNsdfAtLag(std::size_t W, double invN, double totalSq, double lagF) const noexcept {
        if (lagF < 1.0) return 1.0;
        const std::size_t idx = static_cast<std::size_t>(std::floor(lagF));
        if (idx + 1 >= W) return 0.0;
        const double frac = lagF - static_cast<double>(idx);
        const double m0 = prefixSq_[W - idx] + (totalSq - prefixSq_[idx]);
        const double n0 = (m0 > 1e-18) ? std::clamp(2.0 * (real_[idx] * invN) / m0, -1.0, 1.0) : 0.0;
        const double m1 = prefixSq_[W - (idx + 1)] + (totalSq - prefixSq_[idx + 1]);
        const double n1 = (m1 > 1e-18) ? std::clamp(2.0 * (real_[idx + 1] * invN) / m1, -1.0, 1.0) : 0.0;
        return (1.0 - frac) * n0 + frac * n1;
    }

    void recordKeyMax(std::size_t pk, std::size_t minLag, std::size_t maxLag,
                      std::size_t W, double invN, double totalSq,
                      double rate, NsdfResult& out) const {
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

        const double rClamped = std::clamp(peakVal, 1e-4, 0.9995);
        const double hnrDb = 10.0 * std::log10(rClamped / (1.0 - rClamped));

        double retention = 0.95;
        const double lag2 = refinedLag * 2.0;
        if (lag2 + 2.0 < static_cast<double>((W * 7) / 8)) {
            const double n2 = std::max({
                evalNsdfAtLag(W, invN, totalSq, lag2 - 1.0),
                evalNsdfAtLag(W, invN, totalSq, lag2),
                evalNsdfAtLag(W, invN, totalSq, lag2 + 1.0)
            });
            retention = (peakVal > 0.05) ? std::clamp(n2 / peakVal, 0.0, 1.05) : 0.0;
        }
        out.maxima.push_back({refinedLag, hz, peakVal, hnrDb, retention});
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
    bool ambientCal2048_ = false;
    bool ambientCal4096_ = false;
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
    const double f0 = expected / std::max(1.0, harmonic);
    if (harmonic >= 2.0 && frame.bin > 0.28 * f0) return nullptr;
    const double lowTol = std::min(0.14 * f0, std::max(0.62 * frame.bin, expected * 0.0048));
    const double stiffSlope = (f0 < 68.0) ? 0.00026 : ((f0 < 155.0) ? 0.00084 : 0.00042);
    const double highTol = std::min(0.30 * f0, std::max(0.62 * frame.bin,
        expected * std::min(0.042, 0.0045 + stiffSlope * std::max(0.0, harmonic * harmonic - 1.0))));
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
    for (int h = 2; h <= static_cast<int>(maxHarmonics); ++h) {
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
            (peak->snr >= 3.00 && peak->sharpness >= 0.44 && peak->coherence >= 0.50) ||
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
        if (multSum > 0.0 && nonMultSum < multSum * 0.20 && hz * subM > 75.0) {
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

double maxPhysicalFletcherAlphaB(double f0) noexcept {
    // At k=4 (k^2-1 = 15): allows up to +21c on wound bass (<150 Hz), +13.5c mid, +22.5c high treble
    if (f0 < 150.0) return 1.40;
    if (f0 < 360.0) return 0.90;
    return 1.50;
}

// Unified 1f..14f Huber + Weak-Prior Fletcher Dispersion Estimator for Frame-1 Pitch Refinement:
// Separates true fundamental offset c_1 from physical string stiffness c_k = c_1 + alpha_B * (k^2 - 1)
// BEFORE taking the Tukey biweight median, eliminating +8..+14c sharp bias on hard-plucked 6E2/5A2!
double estimateFletcherAlphaFromFit(const Fit& fit) noexcept {
    constexpr std::size_t kMaxRegOrder = 14;
    const std::size_t regLim = std::min<std::size_t>(kMaxRegOrder, maxHarmonics);

    // 1. Low-order-prioritized coarse fundamental anchor (1 / k^2.1 weight favors 1f..3f over stretched 8f..14f)
    std::array<std::pair<double, double>, kMaxRegOrder> coarse{};
    std::size_t cCnt = 0;
    double cTot = 0.0;
    for (std::size_t i = 0; i < regLim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p || p->snr < 2.35) continue;
        const double k = static_cast<double>(i + 1);
        const double ex = std::clamp(p->snr - 1.8, 0.1, 32.0);
        const double w = (ex * ex * (0.35 + 0.65 * p->coherence)) / std::pow(k, 2.10);
        coarse[cCnt++] = {p->hz / k, w};
        cTot += w;
    }
    double coarseHz = fit.hz;
    if (cCnt > 0 && cTot > 0.0) {
        std::sort(coarse.begin(), coarse.begin() + static_cast<std::ptrdiff_t>(cCnt),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        double acc = 0.0;
        for (std::size_t i = 0; i < cCnt; ++i) {
            acc += coarse[i].second;
            if (acc >= cTot * 0.5) {
                coarseHz = coarse[i].first;
                break;
            }
        }
    }
    if (coarseHz <= 0.0) return 0.0;

    // Cap single-frame pre-lock slope at 0.36 c/(k^2-1) (B ~ 4.2e-4: covers 100% of real guitar/bass 7f..14f
    // dispersion on frame 1 while preventing dual-polarization beat dipoles from over-destretching hop 1;
    // multi-hop crest-gated FletcherStiffStringModel handles extreme B up to maxPhysicalFletcherAlphaB = 1.40!).
    const double maxAlpha = std::min(0.36, maxPhysicalFletcherAlphaB(coarseHz));
    struct RegPt { double x; double c; double w; int k; };
    std::array<RegPt, kMaxRegOrder> pts{};
    std::size_t nPts = 0;
    int minK = 99;
    double minX = 1e9, maxX = -1e9;

    for (std::size_t i = 0; i < regLim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p || p->snr < 2.65 || p->sharpness < 0.40 || p->coherence < 0.30) continue;
        const int kInt = static_cast<int>(i + 1);
        const double k = static_cast<double>(kInt);
        const double x = k * k - 1.0;
        const double ck = cents(p->hz / k, coarseHz);
        if (ck < -34.0 || ck > 26.0 + maxAlpha * x) continue;
        const double ex = std::clamp(p->snr - 1.9, 0.1, 32.0);
        const double w = (ex * ex * (0.35 + 0.65 * p->coherence) * (0.30 + 0.70 * p->sharpness)) / std::pow(k, 0.55);
        pts[nPts++] = {x, ck, w, kInt};
        minK = std::min(minK, kInt);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
    }

    // Pure data regression (zero prior bias on B=0 vocals/winds/lab-tones) whenever 1f, 2f, or 3f is present;
    // weak physical wound-string prior ONLY when 1f..3f are completely missing on a <165 Hz bass/guitar attack.
    const bool needUnanchoredPrior = (minK >= 4 && coarseHz < 165.0);
    const double priorAlpha = needUnanchoredPrior ? 0.080 : 0.0;
    const double priorLambda = needUnanchoredPrior ? 28.0 : 0.0;

    if (nPts < 3 || (maxX - minX) < 8.0) {
        return (nPts >= 1 && minK >= 5 && coarseHz < 155.0) ? 0.075 : 0.0;
    }

    auto solveWeighted = [&](const std::array<double, kMaxRegOrder>& mult, double& outAlpha, double& outC1) noexcept -> bool {
        double sw = 0.0, sx = 0.0, sc = 0.0, sxx = 0.0, sxc = 0.0;
        for (std::size_t i = 0; i < nPts; ++i) {
            const double w = pts[i].w * mult[i];
            sw  += w;
            sx  += w * pts[i].x;
            sc  += w * pts[i].c;
            sxx += w * pts[i].x * pts[i].x;
            sxc += w * pts[i].x * pts[i].c;
        }
        if (sw <= 1e-12) return false;
        const double meanX = sx / sw;
        const double meanC = sc / sw;
        const double varX = sxx / sw - meanX * meanX;
        if (varX < 2.0 && priorLambda <= 0.0) return false;
        double scc = 0.0;
        for (std::size_t i = 0; i < nPts; ++i) {
            const double w = pts[i].w * mult[i];
            scc += w * pts[i].c * pts[i].c;
        }
        const double varC = std::max(0.0, scc / sw - meanC * meanC);
        const double covXC = sxc / sw - meanX * meanC;
        const double rSq = (covXC > 0.0 && varX > 1e-9 && varC > 1e-9) ? ((covXC * covXC) / (varX * varC)) : 0.0;
        if (!needUnanchoredPrior && rSq < 0.34) return false;
        const double denom = varX + priorLambda / std::max(1.0, sw);
        if (denom <= 1e-9) return false;
        const double numer = covXC + (priorLambda / std::max(1.0, sw)) * priorAlpha;
        outAlpha = std::clamp(numer / denom, 0.0, maxAlpha);
        outC1 = meanC - outAlpha * meanX;
        return true;
    };

    std::array<double, kMaxRegOrder> mult{};
    mult.fill(1.0);
    double alpha = 0.0, c1 = 0.0;
    if (!solveWeighted(mult, alpha, c1)) {
        return needUnanchoredPrior ? 0.075 : 0.0;
    }
    if (nPts >= 3) {
        for (std::size_t i = 0; i < nPts; ++i) {
            const double resid = std::abs(pts[i].c - (c1 + alpha * pts[i].x));
            mult[i] = (resid <= 3.6) ? 1.0 : (3.6 / resid);
        }
        solveWeighted(mult, alpha, c1);
    }
    return alpha;
}

// Stage 2: Smooth, branch-free Phase-Vocoder Harmonic Pitch Refiner!
double estimateHz(const Fit& fit, const Partials* residual = nullptr, double knownAlphaB = -1.0) {
    const double effAlphaB = residual
        ? 0.0
        : ((knownAlphaB >= 0.0) ? knownAlphaB : estimateFletcherAlphaFromFit(fit));

    std::array<Peak, maxHarmonics> estimates{};
    std::size_t count = 0;
    double total = 0.0;
    const std::size_t lim = residual ? std::min<std::size_t>(12, maxHarmonics) : maxHarmonics;
    for (std::size_t i = 0; i < lim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p) continue;
        double weight = 0.0;
        const double cohBoost = 0.35 + 0.65 * p->coherence;
        if (residual) {
            // Favor clean fundamental (i==0) in POLY so sharp upper partials on G3/D3 strums don't bias lanes sharp
            const double rootPri = (i == 0 && p->snr >= 3.0 && p->coherence >= 0.58) ? 1.65 : 1.0;
            weight = ((*residual)[i] * cohBoost * rootPri) / std::pow(i + 1.0, 1.65);
        } else {
            const double ex = std::clamp(p->snr - 1.9, 0.0, 32.0);
            weight = (p->amplitude * (0.20 + ex * ex) * cohBoost) / std::pow(i + 1.0, 1.35);
        }
        if (weight <= 0.0) continue;
        const double k = static_cast<double>(i + 1);
        const double stretchC = (!residual) ? (effAlphaB * (k * k - 1.0)) : 0.0;
        const double rawEst = (p->hz / k) * std::exp2(-stretchC / 1200.0);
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
        // Smooth Tukey biweight inlier mean around de-stretched weighted median:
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
        return std::max(voice.root * profile.ratios[harmonic - 1] * 1.16,
                        voice.root * 0.030 / std::sqrt(harmonic));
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
        ? (voice.root * 3.4 / std::pow(harmonic, 0.50))
        : (voice.root * 1.08 / std::pow(harmonic, 0.97));
    const double envelope = std::min(predicted, cap);
    return std::max(envelope * 1.15, voice.root * 0.085 / std::sqrt(harmonic));
}

// ============================================================================
// Power-SNR Gated Critically-Damped Pitch Loop (TuneLab PLL / Casiez 1-Euro Principle)
// - Loop gain scales directly with absolute Carrier-to-Noise power ratio (gammaSnr01):
//   when signal fades toward the noise floor (even on soft midnight plucks), loop torque -> 0
//   so the oscillator coasts dead-still without mid-note wander or late-decay whip.
// - Mode-free continuous speed law gives viscous hydraulic damping on micro-peg nudges near 0c
//   and responsive zero-overshoot tracking on coarse peg turns.
// ============================================================================
struct KalmanOneEuroTracker {
    static constexpr std::size_t kTrailLen = 12;
    bool initialized = false;
    double x = 0.0;          // Tracked pitch offset in cents
    double p = 2.2;          // Posterior estimation error variance (cents^2)
    double vel = 0.0;        // Power-gated signed drift velocity (cents/sec)
    double dirDrift = 0.0;   // Unbiased 0.68s directional innovation mean
    double envPeak = 0.0;    // Short-term crest tracker (catches 0.3-1.5 Hz polarization beat nodes)
    double peakAmp = 0.0;    // Note-lifetime peak amplitude
    double cleanMeas = 0.0;  // Power-trusted trajectory pre-filter
    std::array<double, kTrailLen> trail_{};
    std::size_t trailHead_ = 0;
    std::size_t trailCount_ = 0;
    unsigned hops = 0;

    void reset() noexcept {
        initialized = false;
        x = 0.0;
        p = 2.2;
        vel = 0.0;
        dirDrift = 0.0;
        envPeak = 0.0;
        peakAmp = 0.0;
        cleanMeas = 0.0;
        trail_.fill(0.0);
        trailHead_ = 0;
        trailCount_ = 0;
        hops = 0;
    }

    void seed(double initCents, double initAmp, double initVar = 1.8) noexcept {
        initialized = true;
        x = initCents;
        p = initVar;
        vel = 0.0;
        dirDrift = 0.0;
        cleanMeas = initCents;
        const double a = std::max(1e-7, initAmp);
        envPeak = a;
        peakAmp = a;
        trail_.fill(initCents);
        trailHead_ = 1;
        trailCount_ = 1;
        hops = 1;
    }

    // Changing the cents origin across semitone boundaries or A4 updates must preserve absolute pitch, velocity, and covariance.
    void shiftReference(double offset) noexcept {
        if (!initialized) return;
        x += offset;
        cleanMeas += offset;
        for (double& c : trail_) c += offset;
    }

    double step(double measCents,
                double amp,
                double gammaSnr01,
                double dt,
                InputProfile profile,
                double fcMinHz = 0.030,
                double betaSpeed = 0.165,
                double extPegSlew01 = 0.0) noexcept {
        if (!initialized) {
            seed(measCents, amp);
            return x;
        }
        if (hops < 10000) ++hops;
        const double safeDt = std::clamp(dt, 0.004, 0.100);
        const double cleanAmp = std::max(1e-8, amp);
        const double snrQ = std::clamp(gammaSnr01, 0.015, 1.0);
        if (hops <= 10 && cleanAmp < peakAmp && snrQ >= 0.62) {
            // Re-anchor high-SNR initial pick-attack burst onto steady post-attack tonal carrier envelope
            peakAmp = 0.80 * peakAmp + 0.20 * cleanAmp;
            envPeak = 0.75 * envPeak + 0.25 * cleanAmp;
        } else {
            peakAmp = std::max(peakAmp, cleanAmp);
            if (cleanAmp >= envPeak) {
                envPeak = cleanAmp;
            } else {
                envPeak *= std::exp(-safeDt / 2.20);
            }
        }
        const double envRatio = std::clamp(cleanAmp / std::max(1e-8, envPeak), 0.04, 1.0);
        const double lifeRatio = std::clamp(cleanAmp / std::max(1e-8, peakAmp), 0.02, 1.0);

        const bool isMic = (profile == InputProfile::mic);
        const double rBase = isMic ? 0.52 : 0.10;
        const double slew01 = std::clamp(extPegSlew01, 0.0, 1.0);

        // 1. Inverse Carrier-to-Noise Power Variance R_k:
        // Keeps 100% of battle-tested stationary beat-node & decay-tail damping when peg is untouched (slew01 == 0),
        // while releasing decay/beat brakes proportionally when multi-harmonic coherent peg slew (slew01 > 0) is active!
        const double effSnrQ = std::max(snrQ, 0.80 * slew01);
        const double snrVarScale = 1.0 / (effSnrQ * effSnrQ);
        const bool attackSettling = (hops <= 26 && fcMinHz >= 0.75 && snrQ >= 0.62);
        const double rawBeatScale = (envRatio < 0.78)
            ? std::pow(0.78 / std::max(0.06, envRatio), 3.4)
            : 1.0;
        const double rawTailScale = (lifeRatio < 0.28)
            ? std::pow(0.28 / std::max(0.025, lifeRatio), 2.4)
            : 1.0;
        double beatNodeScale = attackSettling ? std::min(rawBeatScale, 1.6) : rawBeatScale;
        double tailDecayScale = attackSettling ? 1.0 : rawTailScale;
        if (slew01 > 0.0) {
            const double keepExp = std::clamp(1.0 - slew01, 0.0, 1.0);
            beatNodeScale = std::pow(std::max(1.0, beatNodeScale), keepExp);
            tailDecayScale = std::pow(std::max(1.0, tailDecayScale), keepExp);
        }
        const double R = std::clamp(rBase * snrVarScale * beatNodeScale * tailDecayScale, 0.02, 20000.0);
        const double wTrust = std::clamp((1.15 * rBase) / (rBase + 0.60 * R), 0.0005, 1.0);

        // 2. Smooth Huber soft-saturation clips isolated beating-node phase dipoles
        const double rawInnov = measCents - x;
        const double huberDelta = 1.20 + (18.0 + 10.0 * slew01) * wTrust;
        const double effInnov = rawInnov / std::sqrt(1.0 + (rawInnov / huberDelta) * (rawInnov / huberDelta));

        // 3. Critically-Damped Continuous Hydraulic Slew Law
        const double cleanAlpha = std::clamp((0.52 + 0.34 * slew01) * wTrust, 0.0003, 0.88);
        cleanMeas += cleanAlpha * ((x + effInnov) - cleanMeas);
        trail_[trailHead_] = cleanMeas;
        trailHead_ = (trailHead_ + 1) % kTrailLen;
        if (trailCount_ < kTrailLen) ++trailCount_;

        double straightness = 0.0;
        double netMove = 0.0;
        if (trailCount_ >= 4) {
            const std::size_t span = std::min<std::size_t>(trailCount_, 8);
            const double newest = trail_[(trailHead_ + kTrailLen - 1) % kTrailLen];
            const double oldest = trail_[(trailHead_ + kTrailLen - span) % kTrailLen];
            netMove = newest - oldest;
            double pathLen = 1e-6;
            for (std::size_t i = 1; i < span; ++i) {
                const double p0 = trail_[(trailHead_ + kTrailLen - span + i - 1) % kTrailLen];
                const double p1 = trail_[(trailHead_ + kTrailLen - span + i) % kTrailLen];
                pathLen += std::abs(p1 - p0);
            }
            straightness = std::clamp(std::abs(netMove) / pathLen, 0.0, 1.0);
        }

        double instVel = 0.0;
        if (trailCount_ >= 3) {
            const double prev2 = trail_[(trailHead_ + kTrailLen - 3) % kTrailLen];
            instVel = std::clamp((cleanMeas - prev2) / (2.0 * safeDt), -260.0, 260.0);
        }
        const double alphaVel = (1.0 - std::exp(-tau * 2.40 * safeDt)) * wTrust;
        vel += alphaVel * (instVel - vel);

        const double alphaDrift = (1.0 - std::exp(-safeDt / 0.68)) * (wTrust * wTrust);
        dirDrift += alphaDrift * (effInnov - dirDrift);

        const double dirAlign = (vel * effInnov > 0.0 && netMove * effInnov >= 0.0)
            ? (straightness * straightness)
            : 0.0;
        const double coherentSpeed = dirAlign * std::abs(vel);

        const double d = (dirDrift * effInnov > 0.0) ? std::abs(dirDrift) : 0.0;
        const double d0Sq = isMic ? (0.44 * 0.44) : (0.20 * 0.20);
        const double microRestore = 4.5 * (d * d * d) / (d0Sq + d * d);

        const double vEff = (1.30 * coherentSpeed + microRestore) * wTrust;
        const double pegBoostFc = (slew01 > 0.08)
            ? (slew01 * std::clamp(2.85 + 0.85 * std::abs(effInnov), 2.85, 9.60))
            : 0.0;
        const double fc = std::clamp(fcMinHz + betaSpeed * std::pow(vEff, 1.48) + pegBoostFc, fcMinHz, 12.5);
        const double alpha1E = std::clamp(1.0 - std::exp(-tau * fc * safeDt), 0.0008, 0.86);
        const double Q = rBase * (alpha1E * alpha1E) / std::max(1e-4, 1.0 - alpha1E);

        const double pPrior = p + Q;
        const double K = pPrior / (pPrior + R);
        x += K * effInnov;
        p = (1.0 - K) * pPrior;
        return x;
    }
};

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
        for (auto& kt : polyKalman_) kt.reset();
        profiles_.fill({});
    }

    void lostSignal() noexcept {
        hits_.fill(0);
        missGrace_.fill(0);
        lastHz_.fill(0.0);
        stage1Hz_.fill(0.0);
        smoothHz_.fill(0.0);
        for (auto& kt : polyKalman_) kt.reset();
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
                 ResponseMode responseMode, double baseGate, Frame& result) {
        const double refRms = std::max(1e-9, frame.spectralRms);
        const bool wasAnyActive = hasActiveStrings();
        unsigned prevActiveCount = 0;
        for (std::size_t k = 0; k < count_; ++k) {
            if (hits_[k] >= 2 && smoothHz_[k] > 0.0) ++prevActiveCount;
        }

        const bool noisyBroadband = (frame.bgNoiseRatio >= 0.32);
        const double minMaxSnr = (nsMode == NoiseSuppression::strong)
            ? (noisyBroadband ? 7.2 : 6.2)
            : (inputProfile == InputProfile::pickup
                ? 5.1
                : (noisyBroadband ? 6.4 : (wasAnyActive ? 4.8 : 5.8)));
        const double minCrest = noisyBroadband
            ? 0.25
            : ((inputProfile == InputProfile::pickup) ? 0.145 : (wasAnyActive ? 0.135 : 0.165));
        const double minCleanRms = (inputProfile == InputProfile::mic && !wasAnyActive)
            ? (baseGate * 0.92)
            : (baseGate * 0.35);
        (void)responseMode;
        if (frame.maxSnr < minMaxSnr || frame.strongest < refRms * minCrest || frame.spectralRms < minCleanRms) {
            // Let established chord strings ride out brief beating dips via missGrace_ instead of hard-wiping all 6 bars
            if (prevActiveCount >= 2 && frame.spectralRms >= baseGate * 0.28) {
                for (std::size_t i = 0; i < count_; ++i) {
                    if (missGrace_[i] > 0 && smoothHz_[i] > 0.0) {
                        --missGrace_[i];
                        result.strings[i] = tracked(smoothHz_[i], targets_[i]);
                    } else {
                        hits_[i] = 0;
                        lastHz_[i] = 0.0;
                        stage1Hz_[i] = 0.0;
                        smoothHz_[i] = 0.0;
                        polyKalman_[i].reset();
                    }
                }
                return;
            }
            lostSignal();
            return;
        }

        std::array<Voice, maxPolyStrings> voices{};
        std::size_t found = 0;
        std::array<bool, maxPolyStrings> reproduced{};
        std::array<unsigned, maxPolyStrings> slotReqHits{};
        slotReqHits.fill(2u);

        for (std::size_t i = 0; i < count_;) {
            const auto slot = order_[i];
            const auto begin = i++;
            while (i < count_ && std::abs(cents(targets_[order_[i]], targets_[slot])) < 0.001) ++i;
            const double target = targets_[slot];
            const bool isBassStr = (target < 135.0);  // Covers 6E2 (82.4 Hz), 5A2 (110 Hz), and all Bass strings!
            const bool alreadyLit = (hits_[slot] >= 2 && smoothHz_[slot] > 0.0);

            // Schmitt-trigger hysteresis: firmer entry floor blocks idle 5A room ghosts,
            // gentler hold floor keeps active strings alive through dual-polarization chord beating!
            const double baseRelFloor = isBassStr
                ? ((inputProfile == InputProfile::pickup) ? 0.0065 : (alreadyLit ? 0.0068 : 0.0115))
                : ((inputProfile == InputProfile::pickup) ? 0.0190 : (alreadyLit ? 0.0165 : 0.0240));
            const double absMinFloor = (inputProfile == InputProfile::mic && !alreadyLit)
                ? std::max(0.000025, baseGate * 0.16)
                : 0.000010;
            const double floor = std::max(frame.strongest * baseRelFloor, absMinFloor);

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

            // Phase-advance coherence check (with sustain hysteresis for already-lit chord strings)
            double cohWeightedSum = 0.0;
            double cohWeightTot = 0.0;
            double bestPartialCoh = 0.0;
            const double minCohSnr = alreadyLit ? 1.95 : 2.15;
            for (std::size_t hIdx = 0; hIdx < (isBassStr ? 7u : 5u); ++hIdx) {
                const auto* pk = fit.peaks[hIdx];
                if (pk && pk->snr >= minCohSnr && residual[hIdx] > floor * (alreadyLit ? 0.42 : 0.55)) {
                    const double w = pk->snr / std::sqrt(static_cast<double>(hIdx + 1));
                    cohWeightedSum += pk->coherence * w;
                    cohWeightTot += w;
                    bestPartialCoh = std::max(bestPartialCoh, pk->coherence);
                }
            }
            const double meanCoh = (cohWeightTot > 0.0) ? (cohWeightedSum / cohWeightTot) : 0.0;
            const double reqBestCoh = alreadyLit ? 0.40 : 0.48;
            const double reqMeanCoh = alreadyLit ? 0.36 : 0.44;
            if (bestPartialCoh < reqBestCoh || meanCoh < reqMeanCoh) continue;

            // Multi-Harmonic Subspace vs. Inter-Harmonic Continuum GLRT:
            const std::size_t maxSubHarm = isBassStr ? 7u : 5u;
            double llrUpper = 0.0;
            unsigned sharpUpperCnt = 0;
            for (std::size_t hIdx = 1; hIdx < maxSubHarm; ++hIdx) {
                const auto* pk = fit.peaks[hIdx];
                const double resA = residual[hIdx];
                if (!pk || resA <= 1e-9 || pk->snr < (alreadyLit ? 1.85 : 2.05)) continue;
                const double centerHz = target * static_cast<double>(hIdx + 1);
                const double contFloor = std::max({1e-8, floor * 0.42, frame.continuumAroundHz(centerHz, target * 0.42)});
                const double powerRatio = (resA * resA) / (contFloor * contFloor);
                if (powerRatio <= 1.2) continue;
                const double qW = std::clamp(0.25 + 0.75 * pk->sharpness, 0.20, 1.0);
                const double cW = std::clamp(0.20 + 0.80 * pk->coherence, 0.20, 1.0);
                const double hW = 1.0 / std::pow(static_cast<double>(hIdx + 1), 0.35);
                llrUpper += hW * qW * cW * std::log(1.0 + powerRatio);
                if (pk->sharpness >= 0.46 && pk->coherence >= 0.46 && pk->snr >= (alreadyLit ? 2.15 : 2.38)) {
                    ++sharpUpperCnt;
                }
            }
            if (inputProfile == InputProfile::mic && isBassStr) {
                const double pk0Sharp = fit.peaks[0] ? fit.peaks[0]->sharpness : 0.0;
                if (!alreadyLit) {
                    const bool singleModeCavity = (sharpUpperCnt == 0 || llrUpper < 1.10) &&
                                                  !(snr1 >= 18.0 && pk0Sharp >= 0.80 && bestPartialCoh >= 0.86);
                    if (singleModeCavity) continue;
                } else if (sharpUpperCnt == 0 && llrUpper < 0.45) {
                    if (pk0Sharp < 0.62 || snr1 < 6.5 || root < baseGate * 1.35) {
                        continue;
                    }
                }
            }

            const bool noisySingleLine = (frame.bgNoiseRatio >= 0.30 &&
                                          ((std::max(snrEven, snrOdd) < 2.85 && snr1 < 16.0) ||
                                           (std::min(snrEven, snrOdd) < 2.15 && snr1 < 9.5)));
            const double reqSnr1 = alreadyLit ? 2.05 : 2.35;
            const bool validRoot = !noisySingleLine && (root >= floor) &&
                                   (snr1 >= reqSnr1 || (snr1 >= (alreadyLit ? 1.72 : 1.90) && std::max(snrEven, snrOdd) >= (alreadyLit ? 2.20 : 2.50)));
            const double missMul = alreadyLit ? (isBassStr ? 0.78 : 0.92) : (isBassStr ? 0.95 : 1.18);
            const double missSnr = alreadyLit ? (isBassStr ? 1.90 : 2.02) : (isBassStr ? 2.08 : 2.25);
            const bool missingRoot = (resEven > floor * missMul && snrEven >= missSnr) &&
                                     (resOdd  > floor * missMul && snrOdd  >= missSnr);
            if (!validRoot && !missingRoot) continue;

            const double hz = estimateHz(fit, &residual);
            if (std::abs(cents(hz, target)) > 82.0) continue;
            if (i - begin == 1 && alreadyLit &&
                frame.bgNoiseRatio >= 0.26 && std::abs(cents(hz, smoothHz_[slot])) > 10.5) {
                continue;
            }
            if (begin > 0 && hz <= std::sqrt(target * targets_[order_[begin - 1]])) continue;
            if (i < count_ && hz > std::sqrt(target * targets_[order_[i]])) continue;

            bool maskedByLowerHarmonic = false;
            for (std::size_t v = 0; v < found; ++v) {
                // Keep strict harmonic masking when only 1-2 strings are plucked (so plucking 6E2 alone never lights 2B3/1E4!),
                // but once an upper string is already actively lit inside a >=4-string strummed chord, allow it to sustain
                // as long as its own independent upper partials (2f/3f) remain above floor!
                const bool inActiveChord = (alreadyLit && prevActiveCount >= 4);
                if (!inActiveChord && voices[v].coherence <= 0.80) continue;
                const double ratio = std::round(hz / voices[v].hz);
                if (ratio >= 2 && std::abs(cents(hz, voices[v].hz * ratio)) < 20.0) {
                    const bool extraEvidence = inActiveChord
                        ? ((root > floor * 0.95 || residual[1] > floor * 1.10) &&
                           (residual[1] > floor * 0.95 || residual[2] > floor * 0.85))
                        : (root > frame.strongest * 0.12 &&
                           residual[1] > frame.strongest * 0.075 &&
                           residual[2] > frame.strongest * 0.065);
                    if (!extraEvidence) {
                        maskedByLowerHarmonic = true;
                        break;
                    }
                }
            }
            if (maskedByLowerHarmonic) continue;

            const double voiceCoh = std::max({coverage(hz, frame), coverage(fit.hz, frame), coverage(target, frame)});
            if (frame.bgNoiseRatio >= 0.34 && std::max(snrEven, snrOdd) < 2.45 && snr1 < 7.5) continue;
            if (frame.bgNoiseRatio >= 0.40 && voiceCoh < 0.13 && snr1 < 5.5) continue;

            const double lastVoiceMeanCoh = meanCoh;
            voices[found++] = {slot, fit, hz, voiceCoh, std::max({root, residual[1] * 0.9, isBassStr ? residual[2] * 0.85 : 0.0})};
            const unsigned reqHits = ((frame.bgNoiseRatio >= 0.40 && voiceCoh < 0.24) || (!wasAnyActive && lastVoiceMeanCoh < 0.60))
                ? 3u
                : 2u;
            for (std::size_t j = begin; j < i; ++j) {
                const std::size_t index = order_[j];
                reproduced[index] = true;
                slotReqHits[index] = reqHits;
                lastHz_[index] = hz;
            }
        }

        // If transitioning from complete idle (!wasAnyActive) with ONLY 1 isolated string detected on MIC,
        // require 3 consecutive hits (~71 ms) to prevent momentary single-string room/body resonance ghosts,
        // while multi-string strums (found >= 2) light up immediately at 2 hits!
        if (!wasAnyActive && found == 1 && inputProfile == InputProfile::mic) {
            slotReqHits[voices[0].slot] = std::max(slotReqHits[voices[0].slot], 3u);
        }

        const double polyFcMin = (inputProfile == InputProfile::pickup) ? 0.34 : 0.20;

        for (std::size_t v = 0; v < found; ++v) {
            const std::size_t slot = voices[v].slot;
            const double hz = voices[v].hz;
            const double voiceAmp = std::max(1e-7, voices[v].root);
            const double snr1 = voices[v].fit.peaks[0] ? voices[v].fit.peaks[0]->snr : 2.5;
            const double voiceQual = std::clamp(0.35 * voices[v].coherence + 0.65 * std::clamp((snr1 - 1.8) / 8.0, 0.15, 1.0), 0.15, 1.0);
            const bool isBassStr = (targets_[slot] < 122.0);
            const unsigned reqHits = slotReqHits[slot];

            std::size_t dupCnt = 0;
            for (std::size_t k = 0; k < count_; ++k) {
                if (std::abs(cents(targets_[k], targets_[slot])) < 0.001) ++dupCnt;
            }
            for (std::size_t k = 0; k < count_; ++k) {
                if (std::abs(cents(targets_[k], targets_[slot])) >= 0.001) continue;
                if (hits_[k] < 8) ++hits_[k];
                missGrace_[k] = (hits_[k] >= 3)
                    ? (isBassStr ? 7u : 6u)
                    : ((hits_[k] >= reqHits) ? (isBassStr ? 4u : 3u) : 0u);
                const double rawLaneCents = cents(hz, targets_[k]);
                if (smoothHz_[k] <= 0.0 || !polyKalman_[k].initialized) {
                    polyKalman_[k].seed(rawLaneCents, voiceAmp, 2.2);
                    stage1Hz_[k] = hz;
                    smoothHz_[k] = hz;
                } else {
                    const double filtCents = polyKalman_[k].step(rawLaneCents, voiceAmp, voiceQual, 0.0238,
                                                                 inputProfile, polyFcMin, 0.12);
                    smoothHz_[k] = targets_[k] * std::exp2(filtCents / 1200.0);
                    stage1Hz_[k] = smoothHz_[k];
                }
                if (hits_[k] < reqHits) continue;
                if (dupCnt == 1) result.strings[k] = tracked(smoothHz_[k], targets_[k]);
                else result.strings[k].detection = Detection::ambiguous;
            }
        }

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
                    stage1Hz_[i] = 0.0;
                    smoothHz_[i] = 0.0;
                    polyKalman_[i].reset();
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
        std::array<KalmanOneEuroTracker, maxPolyStrings> nextKalman{};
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
                    nextKalman[i] = polyKalman_[i];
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
        polyKalman_ = nextKalman;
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
    std::array<KalmanOneEuroTracker, maxPolyStrings> polyKalman_{};
    std::array<Profile, maxPolyStrings> profiles_{};
};

// ============================================================================
// Clean-Room 6-Track Carrier-Tracking Quadrature PLL & Strobe Demodulator (1f..6f)
// Mixes incoming decimated PCM against a continuous instantaneous-fundamental NCO
// exp(-j * 2*pi * m * f_NCO(t) * t) with group-delay-matched frequency cancellation,
// 1-period sliding comb nulling, 2-pole narrowband IQ filtering, and Tretter/Kay
// |Z|^2-weighted unwrapped-phase regression. Keeps harmonics centered at 0 Hz
// baseband across multi-semitone peg turns, vocal glides, and single-partial tails!
// ============================================================================
class LockInStrobeBank {
public:
    static constexpr std::size_t kTrackHarmonics = 8;
    static constexpr std::size_t kMaxComb = 1024;      // Power of 2 for wrap-free comb resizing
    static constexpr std::size_t kCombMask = kMaxComb - 1;
    static constexpr std::size_t kSubStep = 30;        // 2.5 ms @ 12 kHz -> 400 Hz sub-rate
    static constexpr std::size_t kRegCap  = 72;        // 180 ms unwrapped-phase CRLB regression horizon

    void reset() noexcept {
        ncoF0_ = 0.0;
        displayTargetF0_ = 0.0;
        lastProcessedEnd_ = 0;
        sampleCounter_ = 0;
        samplesOnTarget_ = 0;
        combLen_ = 64;
        subCounter_ = 0;
        sumF0_ = 0.0;
        surgeDetected_ = false;
        pegSlewStrength_ = 0.0;
        coDirSign_ = 0;
        coDirHops_ = 0;
        shortHoldHops_ = 0;
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            sumRe_[m] = sumIm_[m] = 0.0;
            w1Re_[m] = w1Im_[m] = w2Re_[m] = w2Im_[m] = 0.0;
            f1Nco_[m] = f2Nco_[m] = 0.0;
            effNcoPhaseAcc_[m] = 0.0;
            prevPsi_[m] = 0.0;
            unwrappedPsi_[m] = 0.0;
            hasPrevPsi_[m] = false;
            effNco1PhaseAcc_[m] = 0.0;
            prevPsi1_[m] = 0.0;
            unwrappedPsi1_[m] = 0.0;
            regHead_[m] = 0;
            regCount_[m] = 0;
            instHz_[m] = trackHz_[m] = prevTrackHz_[m] = 0.0;
            histShortHz_[m].fill(0.0);
            phaseResid_[m] = 1.0;
            coh_[m] = cnr_[m] = confidence_[m] = 0.0;
            mag_[m] = cleanMag_[m] = spurRatio_[m] = crestMag_[m] = slewCrestMag_[m] = peakTrackMag_[m] = minDecayMag_[m] = 0.0;
            cents_[m] = 0.0;
            strobePhase_[m] = 0.0;
        }
    }

    bool isActive() const noexcept {
        return ncoF0_ > 0.0 && samplesOnTarget_ >= combLen_;
    }

    double carrierF0() const noexcept { return ncoF0_; }

    bool isNearFundamental(double f0, double tolCents = 88.0) const noexcept {
        return ncoF0_ > 0.0 && f0 > 0.0 && std::abs(cents(f0, ncoF0_)) <= tolCents;
    }

    double maxConfidence() const noexcept {
        double bestCore = 0.0;
        const std::size_t coreLim = std::min<std::size_t>(5, kTrackHarmonics);
        for (std::size_t m = 0; m < coreLim; ++m) {
            bestCore = std::max(bestCore, confidence_[m]);
        }
        if (ncoF0_ >= 55.0 && bestCore < 0.36) {
            return bestCore;
        }
        double best = bestCore;
        for (std::size_t m = coreLim; m < kTrackHarmonics; ++m) {
            best = std::max(best, confidence_[m]);
        }
        return best;
    }

    double compositeCarrierRms() const noexcept {
        double sumSq = 0.0;
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (confidence_[m] >= 0.25) {
                sumSq += 0.5 * cleanMag_[m] * cleanMag_[m];
            }
        }
        return std::sqrt(sumSq);
    }

    bool hasPartialSurge() const noexcept { return surgeDetected_; }
    double pegSlewStrength() const noexcept { return pegSlewStrength_; }

    double trackConfidence(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? confidence_[idx] : 0.0; }
    double trackHz(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? trackHz_[idx] : 0.0; }
    double trackCnr(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? cnr_[idx] : 0.0; }
    double trackCents(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? cents_[idx] : 0.0; }
    double trackCentsRelativeTo(std::size_t idx, double refTargetF0) const noexcept {
        if (idx >= kTrackHarmonics || trackHz_[idx] <= 0.0 || refTargetF0 <= 0.0) return 0.0;
        return cents(trackHz_[idx], refTargetF0 * static_cast<double>(idx + 1));
    }
    double trackPhaseRad(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? strobePhase_[idx] : 0.0; }
    double trackMagnitude(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? mag_[idx] : 0.0; }
    bool trackAtCrest(std::size_t idx) const noexcept {
        return idx < kTrackHarmonics && crestMag_[idx] > 1e-9 && mag_[idx] >= crestMag_[idx] * 0.78;
    }
    bool trackOnSlewCrest(std::size_t idx) const noexcept {
        return idx < kTrackHarmonics && slewCrestMag_[idx] > 1e-9 &&
               mag_[idx] >= slewCrestMag_[idx] * 0.62 &&
               phaseResid_[idx] < 0.14 && spurRatio_[idx] < 0.16;
    }

    void setDisplayTarget(double refTargetF0) noexcept {
        if (refTargetF0 > 0.0 && refTargetF0 != displayTargetF0_) {
            displayTargetF0_ = refTargetF0;
        }
        if (displayTargetF0_ > 0.0) {
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                if (trackHz_[m] > 0.0) {
                    cents_[m] = cents(trackHz_[m], displayTargetF0_ * static_cast<double>(m + 1));
                }
            }
        }
    }

    void stepHop(double seedOrGuideF0,
                 double displayTargetF0,
                 const std::array<float, ringSize>& ring,
                 std::uint64_t end,
                 std::size_t hop,
                 double rate,
                 InputProfile profile,
                 double baseGate,
                 const PeakFrame* peaks,
                 double alphaB,
                 bool forceReseed) noexcept {
        isMic_ = (profile == InputProfile::mic);
        const double initF0 = (seedOrGuideF0 > 0.0) ? seedOrGuideF0 : displayTargetF0;
        if ((ncoF0_ <= 0.0 && initF0 <= 0.0) || rate <= 1000.0 || end == 0) return;

        const bool needReseed = forceReseed || (ncoF0_ <= 0.0) ||
                                (seedOrGuideF0 > 0.0 && std::abs(cents(seedOrGuideF0, ncoF0_)) > 96.0);
        std::uint64_t startSample = (end > hop) ? (end - hop) : 0;

        if (needReseed) {
            ncoF0_ = (displayTargetF0 > 0.0 && initF0 >= 55.0 && std::abs(cents(initF0, displayTargetF0)) <= 24.0)
                ? displayTargetF0
                : initF0;
            displayTargetF0_ = (displayTargetF0 > 0.0) ? displayTargetF0 : initF0;
            combLen_ = static_cast<std::size_t>(std::clamp<long>(std::lround(rate / ncoF0_), 6, static_cast<long>(kMaxComb - 2)));
            sampleCounter_ = 0;
            samplesOnTarget_ = 0;
            subCounter_ = 0;
            combRingF0_.fill(0.0f);
            sumF0_ = 0.0;
            surgeDetected_ = false;
            pegSlewStrength_ = 0.0;
            coDirSign_ = 0;
            coDirHops_ = 0;
            shortHoldHops_ = 0;
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                const double fm = ncoF0_ * static_cast<double>(m + 1);
                combRingRe_[m].fill(0.0f);
                combRingIm_[m].fill(0.0f);
                sumRe_[m] = sumIm_[m] = 0.0;
                w1Re_[m] = w1Im_[m] = w2Re_[m] = w2Im_[m] = 0.0;
                f1Nco_[m] = f2Nco_[m] = fm;
                effNcoPhaseAcc_[m] = 0.0;
                prevPsi_[m] = 0.0;
                unwrappedPsi_[m] = 0.0;
                hasPrevPsi_[m] = false;
                effNco1PhaseAcc_[m] = 0.0;
                prevPsi1_[m] = 0.0;
                unwrappedPsi1_[m] = 0.0;
                regHead_[m] = 0;
                regCount_[m] = 0;
                instHz_[m] = trackHz_[m] = prevTrackHz_[m] = fm;
                histShortHz_[m].fill(fm);
                phaseResid_[m] = 1.0;
                coh_[m] = cnr_[m] = confidence_[m] = 0.0;
                mag_[m] = cleanMag_[m] = spurRatio_[m] = crestMag_[m] = slewCrestMag_[m] = peakTrackMag_[m] = minDecayMag_[m] = 0.0;
                cents_[m] = 0.0;
                strobePhase_[m] = 0.0;
            }
            const std::uint64_t preWarm = std::min<std::uint64_t>(end, std::max<std::size_t>(hop, std::min<std::size_t>(2208, combLen_ * 3)));
            startSample = end - preWarm;
        } else {
            if (displayTargetF0 > 0.0 && displayTargetF0 != displayTargetF0_) {
                displayTargetF0_ = displayTargetF0;
            }
            if (lastProcessedEnd_ == end) {
                setDisplayTarget(displayTargetF0_);
                return;
            }
            if (lastProcessedEnd_ > 0 && end > lastProcessedEnd_ && (end - lastProcessedEnd_) <= hop * 4) {
                startSample = lastProcessedEnd_;
            }
            // Smoothly resize 1-period comb null filter without resetting IQ lowpass or unwrapped phase history!
            const std::size_t desiredComb = static_cast<std::size_t>(
                std::clamp<long>(std::lround(rate / ncoF0_), 6, static_cast<long>(kMaxComb - 2)));
            if (desiredComb != combLen_ && sampleCounter_ >= desiredComb) {
                sumF0_ = 0.0;
                for (std::size_t k = 1; k <= desiredComb; ++k) {
                    sumF0_ += static_cast<double>(combRingF0_[(sampleCounter_ - k) & kCombMask]);
                }
                for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                    double sRe = 0.0, sIm = 0.0;
                    for (std::size_t k = 1; k <= desiredComb; ++k) {
                        const std::size_t idx = (sampleCounter_ - k) & kCombMask;
                        sRe += static_cast<double>(combRingRe_[m][idx]);
                        sIm += static_cast<double>(combRingIm_[m][idx]);
                    }
                    sumRe_[m] = sRe;
                    sumIm_[m] = sIm;
                }
                combLen_ = desiredComb;
            }
        }
        lastProcessedEnd_ = end;

        const double dtSub = static_cast<double>(kSubStep) / rate;
        const double invComb = 1.0 / static_cast<double>(combLen_);
        const double dispF0 = (displayTargetF0_ > 0.0) ? displayTargetF0_ : ncoF0_;

        std::array<double, kTrackHarmonics> phaseInc{};
        std::array<double, kTrackHarmonics> targetPhaseInc{};
        std::array<double, kTrackHarmonics> alphaIq{};
        std::array<double, kTrackHarmonics> bandFcHz{};
        std::array<bool, kTrackHarmonics> activeBand{};
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            const double k = static_cast<double>(m + 1);
            const double fm = ncoF0_ * k;
            const double minPllHz = (profile == InputProfile::mic && ncoF0_ < 45.0) ? 54.0 : 14.0;
            const bool allowOrder = (m < 6) || (ncoF0_ > 0.0 && ncoF0_ < 68.0);
            activeBand[m] = allowOrder && (fm < rate * 0.45 && fm >= minPllHz);
            phaseInc[m] = tau * fm / rate;
            targetPhaseInc[m] = tau * (dispF0 * k) / rate;
            // Because ncoF0_ tracks the live carrier directly at 0 Hz baseband, we keep a tight, high-SNR IQ bandwidth!
            const double trackOffsetC = (trackHz_[m] > 0.0) ? std::abs(cents(trackHz_[m], fm)) : 0.0;
            const double maxSafeFc = (ncoF0_ < 68.0)
                ? std::min(16.0, ncoF0_ * 0.21)
                : std::min(42.0, ncoF0_ * 0.34);
            const double fcNarrow = std::clamp(0.022 * fm, std::min(3.4, ncoF0_ * 0.10), std::min(9.8, maxSafeFc));
            const double fcWide   = std::clamp(0.046 * fm, std::min(3.0, ncoF0_ * 0.09), maxSafeFc);
            // Smooth C^0 bandwidth interpolation (never toggles near the +-10c NCO deadzone -> zero IIR pole chatter!)
            const double lockBlend = (samplesOnTarget_ > combLen_ * 3)
                ? (std::clamp((coh_[m] - 0.52) / 0.20, 0.0, 1.0) * (1.0 - std::clamp((trackOffsetC - 14.5) / 18.0, 0.0, 1.0)))
                : 0.0;
            const double fcIq = fcWide + lockBlend * (fcNarrow - fcWide);
            bandFcHz[m] = fcIq;
            alphaIq[m] = 1.0 - std::exp(-tau * fcIq / rate);
        }

        // Precompute complex rotation phasors per harmonic track (re-anchored every 64 samples to <1e-15 drift)
        std::array<double, kTrackHarmonics> rotCos{};
        std::array<double, kTrackHarmonics> rotSin{};
        std::array<double, kTrackHarmonics> oscCos{};
        std::array<double, kTrackHarmonics> oscSin{};
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (!activeBand[m]) continue;
            rotCos[m] = std::cos(phaseInc[m]);
            rotSin[m] = std::sin(phaseInc[m]);
            oscCos[m] = std::cos(oscPhase_[m]);
            oscSin[m] = std::sin(oscPhase_[m]);
        }
        if (end > startSample) {
            const double spanSamples = static_cast<double>(end - startSample);
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                if (!activeBand[m]) continue;
                targetOscPhase_[m] = std::fmod(targetOscPhase_[m] + targetPhaseInc[m] * spanSamples, tau);
                if (targetOscPhase_[m] < 0.0) targetOscPhase_[m] += tau;
            }
        }

        std::size_t reanchorTick = 0;
        for (std::uint64_t s = startSample; s < end; ++s) {
            const double x = static_cast<double>(ring[s & (ringSize - 1)]);
            const std::size_t writeIdx = static_cast<std::size_t>(sampleCounter_ & kCombMask);
            const std::size_t oldIdx = static_cast<std::size_t>((sampleCounter_ - combLen_) & kCombMask);

            const double oldF0 = static_cast<double>(combRingF0_[oldIdx]);
            combRingF0_[writeIdx] = static_cast<float>(ncoF0_);
            sumF0_ += ncoF0_ - oldF0;
            const double uF0 = (samplesOnTarget_ + 1 >= combLen_) ? (sumF0_ * invComb) : ncoF0_;

            const bool reanchorNow = ((++reanchorTick & 63u) == 0u);
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                if (!activeBand[m]) continue;
                oscPhase_[m] += phaseInc[m];
                if (oscPhase_[m] >= tau) oscPhase_[m] -= tau;

                double cVal = 0.0;
                double sVal = 0.0;
                if (reanchorNow) {
                    cVal = std::cos(oscPhase_[m]);
                    sVal = std::sin(oscPhase_[m]);
                } else {
                    cVal = oscCos[m] * rotCos[m] - oscSin[m] * rotSin[m];
                    sVal = oscSin[m] * rotCos[m] + oscCos[m] * rotSin[m];
                }
                oscCos[m] = cVal;
                oscSin[m] = sVal;

                const double zRe =  x * cVal;
                const double zIm = -x * sVal;

                const double oldRe = static_cast<double>(combRingRe_[m][oldIdx]);
                const double oldIm = static_cast<double>(combRingIm_[m][oldIdx]);
                combRingRe_[m][writeIdx] = static_cast<float>(zRe);
                combRingIm_[m][writeIdx] = static_cast<float>(zIm);
                sumRe_[m] += zRe - oldRe;
                sumIm_[m] += zIm - oldIm;

                const double uRe = sumRe_[m] * invComb;
                const double uIm = sumIm_[m] * invComb;
                w1Re_[m] += alphaIq[m] * (uRe - w1Re_[m]);
                w1Im_[m] += alphaIq[m] * (uIm - w1Im_[m]);
                w2Re_[m] += alphaIq[m] * (w1Re_[m] - w2Re_[m]);
                w2Im_[m] += alphaIq[m] * (w1Im_[m] - w2Im_[m]);

                // Identical cascade on NCO frequency cancels NCO slewing group delay identically!
                const double uFm = uF0 * static_cast<double>(m + 1);
                f1Nco_[m] += alphaIq[m] * (uFm - f1Nco_[m]);
                f2Nco_[m] += alphaIq[m] * (f1Nco_[m] - f2Nco_[m]);
            }
            ++sampleCounter_;
            ++samplesOnTarget_;

            if (++subCounter_ >= kSubStep) {
                subCounter_ = 0;
                if (samplesOnTarget_ < combLen_) continue;
                for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                    if (!activeBand[m]) {
                        confidence_[m] = 0.0;
                        continue;
                    }
                    effNcoPhaseAcc_[m] += tau * f2Nco_[m] * dtSub;
                    const double mag = 2.0 * std::hypot(w2Re_[m], w2Im_[m]);
                    mag_[m] = (mag_[m] <= 0.0) ? mag : (0.80 * mag_[m] + 0.20 * mag);
                    crestMag_[m] = (mag_[m] >= crestMag_[m]) ? mag_[m] : (crestMag_[m] * 0.99886);
                    // 0.26s short-horizon crest follows fast natural decay (up to ~35 dB/s) while catching sharp V-shaped beat troughs
                    const double slewDecay = std::exp(-dtSub / 0.26);
                    slewCrestMag_[m] = (mag_[m] >= slewCrestMag_[m]) ? mag_[m] : (slewCrestMag_[m] * slewDecay);
                    if (mag_[m] >= peakTrackMag_[m]) {
                        peakTrackMag_[m] = mag_[m];
                        minDecayMag_[m] = mag_[m];
                    } else {
                        minDecayMag_[m] = (minDecayMag_[m] > 0.0) ? std::min(minDecayMag_[m], mag_[m]) : mag_[m];
                    }

                    effNco1PhaseAcc_[m] += tau * f1Nco_[m] * dtSub;
                    const double mag1 = 2.0 * std::hypot(w1Re_[m], w1Im_[m]);
                    const double psi1 = std::atan2(w1Im_[m], w1Re_[m]);
                    const double psi = std::atan2(w2Im_[m], w2Re_[m]);
                    if (!hasPrevPsi_[m]) {
                        prevPsi_[m] = psi;
                        unwrappedPsi_[m] = psi;
                        prevPsi1_[m] = psi1;
                        unwrappedPsi1_[m] = psi1;
                        hasPrevPsi_[m] = true;
                        instHz_[m] = f2Nco_[m];
                    } else {
                        const double dPsi = std::remainder(psi - prevPsi_[m], tau);
                        prevPsi_[m] = psi;
                        unwrappedPsi_[m] += dPsi;
                        const double dPsi1 = std::remainder(psi1 - prevPsi1_[m], tau);
                        prevPsi1_[m] = psi1;
                        unwrappedPsi1_[m] += dPsi1;
                        const double instF = f2Nco_[m] + (dPsi / dtSub) / tau;
                        instHz_[m] = 0.84 * instHz_[m] + 0.16 * instF;
                    }
                    const std::size_t slot = regHead_[m];
                    psiRing_[m][slot] = effNcoPhaseAcc_[m] + unwrappedPsi_[m];
                    weightRing_[m][slot] = std::max(1e-14, mag * mag);
                    psi1Ring_[m][slot] = effNco1PhaseAcc_[m] + unwrappedPsi1_[m];
                    weight1Ring_[m][slot] = std::max(1e-14, mag1 * mag1);
                    regHead_[m] = (slot + 1) % kRegCap;
                    if (regCount_[m] < kRegCap) ++regCount_[m];

                    // Zero-drift optical strobe phase relative to displayTargetF0_
                    const double totalMod = std::remainder(oscPhase_[m] + psi, tau);
                    strobePhase_[m] = std::remainder(totalMod - targetOscPhase_[m], tau);
                }
            }
        }

        // Fit |Z|^2-weighted unwrapped-phase linear regression (Tretter 1985 / Kay 1989 CRLB O(1/L^3) variance!)
        surgeDetected_ = false;
        double domMag = 0.0;
        bool domSurged = false;
        const double pllGateRef = isMic_ ? std::min(baseGate, 0.000505) : baseGate;
        std::array<double, kTrackHarmonics> fullHzArr{};
        std::array<double, kTrackHarmonics> shortHzArr{};
        std::array<double, kTrackHarmonics> fast1HzArr{};
        std::array<double, kTrackHarmonics> residFullArr{};
        std::array<double, kTrackHarmonics> residShortArr{};
        std::array<double, kTrackHarmonics> residFast1Arr{};
        std::array<double, kTrackHarmonics> signedLeadArr{};
        std::array<double, kTrackHarmonics> span3ShortArr{};
        std::array<double, kTrackHarmonics> straight5Arr{};
        double maxCleanCarrier = 0.0;

        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (!activeBand[m] || regCount_[m] < 4) {
                confidence_[m] = 0.0;
                phaseResid_[m] = 1.0;
                continue;
            }
            const double k = static_cast<double>(m + 1);
            const double fmAnchor = ncoF0_ * k;
            const double omegaAnchor = tau * fmAnchor;

            double dOmegaFull = 0.0;
            double rmsResidFull = 1.0;
            const bool okFull = fitWeightedPhaseSlope(psiRing_[m], weightRing_[m], m, regCount_[m], dtSub, 0.978, omegaAnchor, dOmegaFull, rmsResidFull);

            double dOmegaShort = dOmegaFull;
            double rmsResidShort = rmsResidFull;
            const std::size_t shortLen = std::min<std::size_t>(regCount_[m], 14);
            if (regCount_[m] >= 16) {
                fitWeightedPhaseSlope(psiRing_[m], weightRing_[m], m, shortLen, dtSub, 0.952, omegaAnchor, dOmegaShort, rmsResidShort);
            }

            double dOmegaFast1 = dOmegaShort;
            double rmsResidFast1 = rmsResidShort;
            const std::size_t fast1Len = std::min<std::size_t>(regCount_[m], 12);
            if (regCount_[m] >= 16) {
                fitWeightedPhaseSlope(psi1Ring_[m], weight1Ring_[m], m, fast1Len, dtSub, 0.945, omegaAnchor, dOmegaFast1, rmsResidFast1);
            }

            const double fullHz = okFull ? (fmAnchor + dOmegaFull / tau) : instHz_[m];
            const double shortHz = (regCount_[m] >= 16) ? (fmAnchor + dOmegaShort / tau) : fullHz;
            const double fast1Hz = (regCount_[m] >= 16 && rmsResidFast1 < 0.28) ? (fmAnchor + dOmegaFast1 / tau) : shortHz;
            fullHzArr[m] = fullHz;
            shortHzArr[m] = shortHz;
            fast1HzArr[m] = fast1Hz;
            residFullArr[m] = rmsResidFull;
            residShortArr[m] = rmsResidShort;
            residFast1Arr[m] = rmsResidFast1;
            signedLeadArr[m] = (regCount_[m] >= 16)
                ? (1200.0 * (dOmegaShort - dOmegaFull) / (tau * std::max(1.0, fmAnchor) * 0.693147))
                : 0.0;

            for (std::size_t hk = 0; hk < 5; ++hk) histShortHz_[m][hk] = histShortHz_[m][hk + 1];
            histShortHz_[m][5] = shortHz;
            span3ShortArr[m] = (histShortHz_[m][3] > 0.0 && regCount_[m] >= 20)
                ? cents(shortHz, histShortHz_[m][3])
                : 0.0;
            if (histShortHz_[m][1] > 0.0 && regCount_[m] >= 24) {
                const double net4 = std::abs(cents(histShortHz_[m][5], histShortHz_[m][1]));
                double path4 = 1e-6;
                for (std::size_t hk = 1; hk < 5; ++hk) {
                    path4 += std::abs(cents(histShortHz_[m][hk + 1], histShortHz_[m][hk]));
                }
                straight5Arr[m] = std::clamp(net4 / path4, 0.0, 1.0);
            } else {
                straight5Arr[m] = 0.0;
            }

            // Compute stationary full-window trackHz_[m] first so per-bin noise-floor lookup stays consistent before peg-slew promotion
            double baseChosenHz = fullHz;
            const bool baseHealthy = (mag_[m] >= crestMag_[m] * 0.68) && (mag_[m] >= baseGate * 0.14);
            if (regCount_[m] >= 16 && baseHealthy) {
                const double diffCents = std::abs(signedLeadArr[m]);
                if (diffCents > 1.35 && rmsResidShort <= rmsResidFull * 0.86 && rmsResidShort < 0.38) {
                    const double slewBlend = std::clamp((diffCents - 1.35) / 3.2, 0.0, 1.0);
                    baseChosenHz = (1.0 - slewBlend) * baseChosenHz + slewBlend * shortHz;
                }
            }
            trackHz_[m] = std::clamp(baseChosenHz, fmAnchor * 0.88, fmAnchor * 1.12);

            const double effResid = std::min(rmsResidFull, rmsResidShort * 1.12);
            phaseResid_[m] = effResid;
            const double linCoh = std::exp(-effResid * effResid * 1.40);
            coh_[m] = (coh_[m] <= 0.0) ? linCoh : (0.70 * coh_[m] + 0.30 * linCoh);

            const double localNoise = peaks ? peaks->rawFloorNearHz(trackHz_[m]) : (baseGate * 0.06);
            const double passbandHalfHz = std::max(4.4, bandFcHz[m] * 1.85);
            const double inBandFloor = peaks
                ? std::max(peaks->maxFloorInBand(fmAnchor - passbandHalfHz, fmAnchor + passbandHalfHz),
                           peaks->maxFloorInBand(trackHz_[m] - passbandHalfHz * 0.85, trackHz_[m] + passbandHalfHz * 0.85))
                : localNoise;
            const bool hasInBandSpur = (inBandFloor > localNoise * 1.88 && inBandFloor > baseGate * 0.030);
            const double spurSub = hasInBandSpur ? (inBandFloor * 1.62) : 0.0;
            cleanMag_[m] = std::max(0.0, mag_[m] - spurSub);
            spurRatio_[m] = hasInBandSpur ? (inBandFloor / std::max(1e-8, cleanMag_[m])) : 0.0;
            const double effNoiseRef = std::max(1e-8, hasInBandSpur ? std::max(localNoise, inBandFloor * 0.92) : localNoise);
            cnr_[m] = cleanMag_[m] / effNoiseRef;
            const double cnrGate = std::clamp((cnr_[m] - 1.75) / 1.85, 0.0, 1.0);
            const double absGate = std::clamp((cleanMag_[m] - pllGateRef * 0.060) / std::max(1e-7, pllGateRef * 0.18), 0.0, 1.0);
            const double cohConf = std::clamp((coh_[m] - 0.34) / 0.46, 0.0, 1.0);
            confidence_[m] = absGate * cnrGate * cohConf;
            if (confidence_[m] >= 0.38) {
                maxCleanCarrier = std::max(maxCleanCarrier, cleanMag_[m]);
            }
        }

        // Common-Mode Coherent Peg-Turn Detector across dominant surviving harmonics:
        // - Active after 0.45s initial attack settling
        // - Only dominant clean partials (cleanMag >= 0.18 * maxCleanCarrier) vote
        // - 5-hop straightness >= 0.72 excludes 5-7 Hz sinusoidal vocal vibrato & bidirectional jitter
        // - Opposite-sign partial motion vetoes polarization beats, NEVER vetoing same-sign partials!
        int posVoters = 0, negVoters = 0;
        int posOppose = 0, negOppose = 0;
        int survivingCleanCnt = 0;
        bool singleCarrierUltraClean = false;
        double minVoterSpan = 1e9, maxVoterSpan = -1e9, maxVoterLead = 0.0;
        if (samplesOnTarget_ >= static_cast<std::size_t>(rate * 0.48) && maxCleanCarrier > 1e-9) {
            const double minSpanReq = isMic_ ? 0.36 : 0.26;
            const double minLeadReq = isMic_ ? 0.16 : 0.12;
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                if (!activeBand[m] || regCount_[m] < 24 || confidence_[m] < 0.40) continue;
                if (cleanMag_[m] < maxCleanCarrier * 0.18) continue;
                if (spurRatio_[m] >= 0.18 || residShortArr[m] >= 0.15) continue;
                ++survivingCleanCnt;
                if (mag_[m] < slewCrestMag_[m] * 0.58) continue;

                const double leadC = signedLeadArr[m];
                const double span2C = span3ShortArr[m];
                if (span2C > 0.22 || leadC > 0.22) ++posOppose;
                if (span2C < -0.22 || leadC < -0.22) ++negOppose;

                // Strict monotonic straightness >= 0.78 (no high-lead bypass!) blocks 5-7 Hz vocal vibrato 100%!
                if (straight5Arr[m] < 0.78) continue;

                const bool soloCrestOk = !isMic_ || (crestMag_[m] > 1e-9 && mag_[m] >= crestMag_[m] * 0.62);
                const bool soloQual = (soloCrestOk && confidence_[m] >= 0.72 && cnr_[m] >= 8.0 &&
                                       spurRatio_[m] < 0.08 && residShortArr[m] < 0.09 &&
                                       mag_[m] >= slewCrestMag_[m] * 0.72 && straight5Arr[m] >= 0.88 &&
                                       std::abs(span2C) >= (isMic_ ? 0.48 : 0.28));
                if (span2C >= minSpanReq && leadC >= minLeadReq) {
                    ++posVoters;
                    if (soloQual) singleCarrierUltraClean = true;
                    minVoterSpan = std::min(minVoterSpan, span2C);
                    maxVoterSpan = std::max(maxVoterSpan, span2C);
                    maxVoterLead = std::max(maxVoterLead, std::max(leadC, span2C * 0.90));
                } else if (span2C <= -minSpanReq && leadC <= -minLeadReq) {
                    ++negVoters;
                    if (soloQual) singleCarrierUltraClean = true;
                    minVoterSpan = std::min(minVoterSpan, span2C);
                    maxVoterSpan = std::max(maxVoterSpan, span2C);
                    maxVoterLead = std::max(maxVoterLead, std::max(-leadC, -span2C * 0.90));
                }
            }
        }
        const double meanAbsSpan = 0.5 * std::abs(minVoterSpan + maxVoterSpan);
        const bool tightHarmonicAgreement = (maxVoterSpan >= minVoterSpan) &&
            ((maxVoterSpan - minVoterSpan) <= (0.65 + 0.42 * meanAbsSpan));
        const bool allowSingleTailVote = (survivingCleanCnt == 1 && singleCarrierUltraClean);
        const int reqVoters = allowSingleTailVote ? 1 : 2;
        const int hopDir = (!tightHarmonicAgreement) ? 0
                         : ((posVoters >= reqVoters && negOppose == 0) ? 1
                         : ((negVoters >= reqVoters && posOppose == 0) ? -1 : 0));
        if (hopDir != 0) {
            if (hopDir == coDirSign_) {
                if (coDirHops_ < 16) ++coDirHops_;
            } else {
                coDirSign_ = hopDir;
                coDirHops_ = 1;
            }
            const int maxVoters = std::max(posVoters, negVoters);
            const unsigned reqCoHops = allowSingleTailVote ? 3u : 2u;
            if (coDirHops_ >= reqCoHops || (maxVoters >= 3 && maxVoterLead >= 0.85)) {
                const double strength = std::clamp((maxVoterLead - 0.15) / 0.75, 0.82, 1.0);
                pegSlewStrength_ = std::max(pegSlewStrength_ * 0.82, strength);
                if (pegSlewStrength_ >= 0.65) {
                    shortHoldHops_ = 7u;
                }
            }
        } else {
            coDirHops_ = 0;
            if (shortHoldHops_ > 0) --shortHoldHops_;
            pegSlewStrength_ *= 0.45;
            if (pegSlewStrength_ < 0.05) pegSlewStrength_ = 0.0;
        }

        // Upgrade trackHz_[m] to 35ms shortHz while verified pegSlewStrength_ >= 0.35 or post-turn 180ms flush is active!
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (!activeBand[m] || regCount_[m] < 4) continue;
            const double k = static_cast<double>(m + 1);
            const double fmAnchor = ncoF0_ * k;
            const double shortOffC = std::abs(cents(shortHzArr[m], fmAnchor));
            const bool inNarrowLockZone = (shortOffC <= 22.0);
            const bool activeShortTrack = (pegSlewStrength_ >= 0.35) || (inNarrowLockZone && shortHoldHops_ > 0);
            if (activeShortTrack && regCount_[m] >= 16 &&
                mag_[m] >= slewCrestMag_[m] * 0.58 &&
                mag_[m] >= pllGateRef * 0.055 &&
                spurRatio_[m] < 0.24 && residShortArr[m] < 0.24) {
                const double diffCents = std::abs(signedLeadArr[m]);
                double slewBlend = 0.0;
                if (pegSlewStrength_ >= 0.35) {
                    slewBlend = std::clamp(pegSlewStrength_ * std::clamp((diffCents - 0.18) / 1.05, 0.45, 1.0), 0.0, 1.0);
                }
                if (inNarrowLockZone && shortHoldHops_ > 0 && residShortArr[m] < 0.22) {
                    const double holdBlend = 0.88 * (static_cast<double>(shortHoldHops_) / 7.0);
                    slewBlend = std::max(slewBlend, holdBlend);
                }
                const double fast1DiffC = std::abs(cents(fast1HzArr[m], shortHzArr[m]));
                const double wFast1 = (inNarrowLockZone && residFast1Arr[m] < 0.18 && fast1DiffC <= 7.5)
                    ? std::clamp((0.18 - residFast1Arr[m]) / 0.11, 0.0, 0.82)
                    : 0.0;
                const double targetSlewHz = (1.0 - wFast1) * shortHzArr[m] + wFast1 * fast1HzArr[m];
                const double chosenHz = (1.0 - slewBlend) * trackHz_[m] + slewBlend * targetSlewHz;
                trackHz_[m] = std::clamp(chosenHz, fmAnchor * 0.88, fmAnchor * 1.12);
            }
            prevTrackHz_[m] = trackHz_[m];

            if (m >= 1 && confidence_[m] >= 0.40 && mag_[m] > domMag) {
                domMag = mag_[m];
                domSurged = (minDecayMag_[m] > 0.0 && peakTrackMag_[m] > minDecayMag_[m] * 1.40 &&
                             mag_[m] > minDecayMag_[m] * 1.85 + baseGate * 0.16);
            }
            cents_[m] = cents(trackHz_[m], dispF0 * k);
        }
        surgeDetected_ = domSurged;

        // Closed-loop NCO carrier update with +-10c crystal-reference deadzone (zero IIR pole chatter!)
        if (samplesOnTarget_ >= combLen_ * 4) {
            double pllF0 = 0.0, pllConf = 0.0;
            int activeCnt = 0;
            if (estimateFundamentalHz(alphaB, pllF0, pllConf, activeCnt) && pllConf >= 0.46) {
                const double rawErrC = cents(pllF0, ncoF0_);
                if (std::abs(rawErrC) > 18.0) {
                    shortHoldHops_ = 0;
                }
                if (std::abs(rawErrC) > 10.0) {
                    const double excessC = (rawErrC > 0.0) ? (rawErrC - 10.0) : (rawErrC + 10.0);
                    const double stepC = std::clamp(excessC, -38.0, 38.0);
                    const double gain = std::clamp(0.50 + 0.42 * pllConf, 0.50, 0.90);
                    ncoF0_ *= std::exp2((gain * stepC) / 1200.0);
                }
            }
        }
    }

    // De-stretches active 1f..8f quadrature tracks via Fletcher dispersion f_k = k * f_1 * 2^(alphaB*(k^2-1)/1200):
    // Preserves crestRatio^4 anti-node polarization-beat immunity and cleanMag^2 weighting across >=55 Hz strings,
    // while adding 50/60 Hz mains-hum guard + weighted-median consensus for <55 Hz deep bass!
    bool estimateFundamentalHz(double alphaB,
                               double& outF0,
                               double& outConfidence,
                               int& outActiveTracks) const noexcept {
        if (!isActive()) {
            outConfidence = 0.0;
            outActiveTracks = 0;
            return false;
        }
        struct HarmEst {
            double dc;
            double w;
        };
        std::array<HarmEst, kTrackHarmonics> est{};
        std::size_t cnt = 0;
        double bestUpperConf = 0.0;
        for (std::size_t m = 1; m < kTrackHarmonics; ++m) {
            bestUpperConf = std::max(bestUpperConf, confidence_[m]);
        }
        if (ncoF0_ >= 55.0) {
            double bestCore = 0.0;
            const std::size_t coreLim = std::min<std::size_t>(5, kTrackHarmonics);
            for (std::size_t m = 0; m < coreLim; ++m) {
                bestCore = std::max(bestCore, confidence_[m]);
            }
            if (bestCore < 0.36) {
                outConfidence = 0.0;
                outActiveTracks = 0;
                return false;
            }
        }
        const bool loneSub102Mic1f = (isMic_ && ncoF0_ > 0.0 && ncoF0_ < 102.0 && bestUpperConf < 0.38);
        const bool isSub55Bass = (ncoF0_ > 0.0 && ncoF0_ < 55.0);
        const double orderDecayExp = isSub55Bass ? 0.45 : 0.75;
        double wSum = 0.0;
        double cSum = 0.0;
        double bestConf = 0.0;
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            const double conf = confidence_[m];
            if (conf < 0.38 || trackHz_[m] <= 0.0) continue;
            bestConf = std::max(bestConf, conf);
            const double k = static_cast<double>(m + 1);
            const double crestRatio = std::clamp(mag_[m] / std::max(1e-9, crestMag_[m]), 0.08, 1.0);
            const double antiNodeW = crestRatio * crestRatio * crestRatio * crestRatio;
            const double spurPurity = 1.0 / (1.0 + 6.5 * spurRatio_[m] * spurRatio_[m]);
            const double fm = trackHz_[m];
            const bool nearMainsHum = isSub55Bass &&
                (std::abs(fm - 50.0) < 2.3 || std::abs(fm - 60.0) < 2.3 ||
                 std::abs(fm - 100.0) < 2.1 || std::abs(fm - 120.0) < 2.1);
            const double humGuard = (nearMainsHum && bestUpperConf >= 0.50) ? 0.12 : 1.0;
            const double phasePurity = isSub55Bass ? (1.0 / (1.0 + 14.0 * phaseResid_[m] * phaseResid_[m])) : 1.0;
            const double power = (isSub55Bass && isMic_) ? cleanMag_[m] : (cleanMag_[m] * cleanMag_[m]);
            const double w = humGuard * phasePurity * spurPurity * power *
                             antiNodeW * (conf * conf * conf) / std::pow(k, orderDecayExp);
            if (w <= 1e-18) continue;
            const double deStretchedF0 = (trackHz_[m] / k) * std::exp2((-alphaB * (k * k - 1.0)) / 1200.0);
            const double dc = cents(deStretchedF0, ncoF0_);
            if (std::abs(dc) > 85.0) continue;
            est[cnt++] = {dc, w};
            wSum += w;
            cSum += w * dc;
        }
        if (cnt == 0 || wSum <= 1e-18) {
            outConfidence = 0.0;
            outActiveTracks = 0;
            return false;
        }

        double meanC = cSum / wSum;
        if (isSub55Bass && cnt >= 3) {
            std::array<HarmEst, kTrackHarmonics> sorted = est;
            for (std::size_t i = 1; i < cnt; ++i) {
                const HarmEst key = sorted[i];
                std::size_t j = i;
                while (j > 0 && sorted[j - 1].dc > key.dc) {
                    sorted[j] = sorted[j - 1];
                    --j;
                }
                sorted[j] = key;
            }
            double accW = 0.0;
            for (std::size_t i = 0; i < cnt; ++i) {
                accW += sorted[i].w;
                if (accW >= wSum * 0.5) {
                    meanC = sorted[i].dc;
                    break;
                }
            }
        }
        if (cnt >= 2) {
            double rwSum = 0.0, rcSum = 0.0;
            const double huberRad = isSub55Bass ? 2.2 : 3.5;
            for (std::size_t i = 0; i < cnt; ++i) {
                const double d = std::abs(est[i].dc - meanC);
                const double huber = isSub55Bass
                    ? (1.0 / (1.0 + (d / huberRad) * (d / huberRad)))
                    : ((d <= huberRad) ? 1.0 : (huberRad / d));
                const double rw = est[i].w * huber;
                rwSum += rw;
                rcSum += rw * est[i].dc;
            }
            if (rwSum > 1e-18) meanC = rcSum / rwSum;
        }
        const bool verifiedSolo1f = (confidence_[0] >= 0.68 && cnr_[0] >= 7.0 &&
                                     spurRatio_[0] < 0.10 && phaseResid_[0] < 0.12 &&
                                     slewCrestMag_[0] > 1e-9 && mag_[0] >= slewCrestMag_[0] * 0.65 &&
                                     !surgeDetected_);
        if (loneSub102Mic1f && !verifiedSolo1f && pegSlewStrength_ < 0.35) {
            meanC = std::clamp(meanC, -2.2, 2.2);
        }
        outF0 = ncoF0_ * std::exp2(meanC / 1200.0);
        outConfidence = bestConf;
        outActiveTracks = static_cast<int>(cnt);
        return true;
    }

    bool blendedFundamentalCents(double refTargetF0,
                                 double alphaB,
                                 double& outCents,
                                 double& outWeight) const noexcept {
        double estF0 = 0.0, bestConf = 0.0;
        int activeCnt = 0;
        if (refTargetF0 <= 0.0 || !estimateFundamentalHz(alphaB, estF0, bestConf, activeCnt)) {
            outWeight = 0.0;
            return false;
        }
        outCents = cents(estF0, refTargetF0);
        outWeight = std::clamp((bestConf - 0.36) / 0.38, 0.0, 0.94);
        return true;
    }

private:
    bool fitWeightedPhaseSlope(const std::array<double, kRegCap>& pRing,
                               const std::array<double, kRegCap>& wRing,
                               std::size_t m,
                               std::size_t len,
                               double dtSub,
                               double decayGamma,
                               double omegaAnchor,
                               double& outDeltaOmega,
                               double& outRmsResidual) const noexcept {
        if (len < 4) return false;
        const std::size_t startIdx = (regHead_[m] + kRegCap - len) % kRegCap;
        const double psiRef = pRing[startIdx];

        double sw = 0.0, st = 0.0, sy = 0.0, stt = 0.0, sty = 0.0;
        double gammaPow = 1.0;
        for (std::size_t age = 0; age < len; ++age) {
            const std::size_t i = len - 1 - age;
            const std::size_t slot = (startIdx + i) % kRegCap;
            const double w = wRing[slot] * gammaPow;
            gammaPow *= decayGamma;
            const double t = static_cast<double>(i) * dtSub;
            const double y = (pRing[slot] - psiRef) - omegaAnchor * t;
            sw  += w;
            st  += w * t;
            sy  += w * y;
            stt += w * t * t;
            sty += w * t * y;
        }
        if (sw <= 1e-18) return false;
        const double meanT = st / sw;
        const double meanY = sy / sw;
        const double varT = stt / sw - meanT * meanT;
        if (varT <= 1e-12) return false;

        const double covTY = sty / sw - meanT * meanY;
        const double dOmega = covTY / varT;
        const double intercept = meanY - dOmega * meanT;

        double wErrSq = 0.0;
        gammaPow = 1.0;
        for (std::size_t age = 0; age < len; ++age) {
            const std::size_t i = len - 1 - age;
            const std::size_t slot = (startIdx + i) % kRegCap;
            const double w = wRing[slot] * gammaPow;
            gammaPow *= decayGamma;
            const double t = static_cast<double>(i) * dtSub;
            const double y = (pRing[slot] - psiRef) - omegaAnchor * t;
            const double err = y - (intercept + dOmega * t);
            wErrSq += w * err * err;
        }
        outDeltaOmega = dOmega;
        outRmsResidual = std::sqrt(std::max(0.0, wErrSq / sw));
        return true;
    }

    double ncoF0_ = 0.0;
    double displayTargetF0_ = 0.0;
    std::uint64_t lastProcessedEnd_ = 0;
    std::uint64_t sampleCounter_ = 0;
    std::size_t samplesOnTarget_ = 0;
    std::size_t combLen_ = 64;
    std::size_t subCounter_ = 0;
    double sumF0_ = 0.0;
    bool surgeDetected_ = false;
    bool isMic_ = true;
    double pegSlewStrength_ = 0.0;
    int coDirSign_ = 0;
    unsigned coDirHops_ = 0;
    unsigned shortHoldHops_ = 0;

    std::array<float, kMaxComb> combRingF0_{};
    std::array<std::array<float, kMaxComb>, kTrackHarmonics> combRingRe_{};
    std::array<std::array<float, kMaxComb>, kTrackHarmonics> combRingIm_{};
    std::array<std::array<double, kRegCap>, kTrackHarmonics> psiRing_{}, psi1Ring_{};
    std::array<std::array<double, kRegCap>, kTrackHarmonics> weightRing_{}, weight1Ring_{};
    std::array<std::size_t, kTrackHarmonics> regHead_{};
    std::array<std::size_t, kTrackHarmonics> regCount_{};
    std::array<double, kTrackHarmonics> oscPhase_{}, targetOscPhase_{};
    std::array<double, kTrackHarmonics> sumRe_{}, sumIm_{};
    std::array<double, kTrackHarmonics> w1Re_{}, w1Im_{}, w2Re_{}, w2Im_{};
    std::array<double, kTrackHarmonics> f1Nco_{}, f2Nco_{}, effNcoPhaseAcc_{}, effNco1PhaseAcc_{};
    std::array<double, kTrackHarmonics> prevPsi_{}, unwrappedPsi_{}, prevPsi1_{}, unwrappedPsi1_{};
    std::array<bool, kTrackHarmonics> hasPrevPsi_{};
    std::array<double, kTrackHarmonics> instHz_{}, trackHz_{}, prevTrackHz_{}, phaseResid_{};
    std::array<std::array<double, 6>, kTrackHarmonics> histShortHz_{};
    std::array<double, kTrackHarmonics> coh_{}, cnr_{}, confidence_{};
    std::array<double, kTrackHarmonics> mag_{}, cleanMag_{}, spurRatio_{}, crestMag_{}, slewCrestMag_{}, peakTrackMag_{}, minDecayMag_{}, cents_{}, strobePhase_{};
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
    // Full 16.0 Hz (C0 = 16.35 Hz) analysis range across both MIC and Pickup:
    // Sub-bass MIC candidates are verified via parallel 3 kHz high-resolution consecutive harmonic ladders,
    // rejecting isolated <52 Hz HVAC/standing-wave rumble without cutting off real C0..B0 instruments.
    return minAnalysisHz;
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
        buildSubDecimationFilter();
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
            buildSubDecimationFilter();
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
            attackHoldHops_ = 0;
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

            rawRing_[static_cast<std::size_t>(rawEnd_++) & (rawRingSize - 1)] = clean;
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
            subDelay_[subDelayIndex_] = static_cast<float>(filtered);
            if (++subDelayIndex_ == subDelay_.size()) subDelayIndex_ = 0;
            if ((end_ & 3u) == 0u) {
                std::size_t sIdx = subDelayIndex_;
                double subFiltered = 0.0;
                for (double tap : subFilter_) {
                    if (sIdx == 0) sIdx = subDelay_.size();
                    subFiltered += tap * subDelay_[--sIdx];
                }
                subRing_[subEnd_++ & (ringSize - 1)] = static_cast<float>(subFiltered);
            }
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
        rawRing_.fill(0.0f);
        subRing_.fill(0.0f);
        std::fill(delay_.begin(), delay_.end(), 0.0f);
        subDelay_.fill(0.0f);
        short_.reset();
        middle_.reset();
        long_.reset();
        overlapMiddle_.reset();
        overlapMidNsdf_.reset();
        overlapLong_.reset();
        ultra_.reset();
        subSpec1024_.reset();
        subSpec2048_.reset();
        trebleSidecar_.reset();
        nsdf_.reset();
        subNsdf_.reset();
        strings_.reset();
        sequence_ = inputSamples_ = end_ = rawEnd_ = subEnd_ = 0;
        streamLive_ = false;
        delayIndex_ = subDelayIndex_ = 0;
        prevRms_ = envRms_ = envMusicalRms_ = ambientEnvRms_ = prevHighBandRms_ = prevShortHiRms_ = prevMusicalSpecRms_ = prevCleanSpecRms_ = lastBgNoiseRatio_ = hopSum_ = energy_ = hopPeak_ = 0.0;
        onsetActiveHops_ = 0;
        semitoneOverlapHops_ = 0;
        polyFreezeTailHops_ = 0;
        attackHoldHops_ = 0;
        idleSilenceHops_ = 0;
        liveSignalHops_ = 0;
        hmm_.reset();
        fletcher_.reset();
        hopClipped_ = false;
        clearMonoTrackState();
    }

private:
    // ========================================================================
    // LAYER 1: SWIPE'-Inspired Prime-Weighted Peak-Minus-Valley Comb Scorer
    //          (Camacho & Harris, JASA 2008 + Boersma 1993 Lag Persistence)
    // Scores all candidate fundamentals in a single unified generative model:
    // - Prime harmonics (1, 2, 3, 5, 7, 11) receive full 1/sqrt(k) weight;
    //   composites receive reduced weight.
    // - Parseval harmonic-subspace concentration & coprime 2-note dyad checks
    //   prevent sub-octaves, sympathetic 1/4 flashes (1E4 -> 6E2), and unmuted
    //   two-string 4th/5th beat periods (5A2+4D3 -> D1/D2, G3+D4 -> G2).
    // - Inter-harmonic valleys ((k - 0.5)*f) & unexplained non-harmonic peaks
    //   subtract directly, eliminating fractional subharmonics (e.g. 6E2 -> C1 2/5)
    //   and wide low-Q body/Helmholtz rubs.
    // ========================================================================
    struct SwipeCandidate {
        bool valid = false;
        int stateIdx = 0;        // 1..kMaxHmmVoices voiced state index
        int matchedString = -1;
        double hz = 0.0;
        double targetHz = 0.0;
        double score = 0.0;      // Unified SWIPE' + lag observation score
        double clarity = 0.0;
        double snrProm = 0.0;    // Normalized harmonic SNR prominence in [0, 1]
    };

    // ========================================================================
    // LAYER 2: Causal Voiced/Unvoiced Hidden Markov Model (Online Viterbi)
    //          (Mauch & Dixon 2014 pYIN + Boersma 1993 Praat Path Finder)
    // State 0 = Unvoiced; States 1..108 = Chromatic MIDI semitones 12..119
    // (or States 1..stringCount when snapping to instrument preset strings).
    // Replaces ad-hoc streak/grace/cooldown/cage counters with a single MAP
    // state trajectory that never drops out & zombie-reseeds mid-decay.
    // ========================================================================
    struct CausalPitchHmm {
        static constexpr int kMaxVoices = 116;
        std::array<double, kMaxVoices + 1> logPost_{};
        int activeState_ = 0;
        double activeHz_ = 0.0;
        double activeTargetHz_ = 0.0;
        double activeClarity_ = 0.0;
        int activeMatchedStr_ = -1;
        double releaseEnvRms_ = 0.0;
        double minPostReleaseRms_ = 0.0;
        double voicedPeakRms_ = 0.0;
        double lastNotePeakRms_ = 0.0;
        double releaseAnchorHz_ = 0.0;
        unsigned releaseAnchorHops_ = 0;
        unsigned releaseGuardHops_ = 0;
        double prevNoteHz_ = 0.0;
        unsigned prevNoteHops_ = 0;
        unsigned voicedHops_ = 0;

        void reset() noexcept {
            logPost_.fill(-6.0);
            logPost_[0] = 0.0;
            activeState_ = 0;
            activeHz_ = 0.0;
            activeTargetHz_ = 0.0;
            activeClarity_ = 0.0;
            activeMatchedStr_ = -1;
            releaseEnvRms_ = 0.0;
            voicedPeakRms_ = 0.0;
            lastNotePeakRms_ = 0.0;
            releaseAnchorHz_ = 0.0;
            releaseAnchorHops_ = 0;
            releaseGuardHops_ = 0;
            minPostReleaseRms_ = 0.0;
            prevNoteHz_ = 0.0;
            prevNoteHops_ = 0;
            voicedHops_ = 0;
        }

        bool isVoiced() const noexcept { return activeState_ > 0 && activeHz_ > 0.0; }

        static bool isUpperIntegerOvertone(double fNew, double fBase) noexcept {
            if (fBase <= 0.0 || fNew <= fBase * 1.75) return false;
            const double r = std::round(fNew / fBase);
            if (r < 2.0 || r > 24.0) return false;
            const double dc = cents(fNew, fBase * r);
            // Allow modest upward stiff-string stretch on high overtones (e.g. 16f..22f of 6E2!)
            return (dc >= -55.0 && dc <= 58.0 + std::min(22.0, r * 0.8));
        }

        static bool isIntegerHarmonicOrSub(double fNew, double fOld) noexcept {
            if (fNew <= 0.0 || fOld <= 0.0) return false;
            if (isUpperIntegerOvertone(fNew, fOld) || isUpperIntegerOvertone(fOld, fNew)) return true;
            return false;
        }

        static bool isHarmonicOrSubRatio(double fNew, double fOld) noexcept {
            if (isIntegerHarmonicOrSub(fNew, fOld)) return true;
            if (fNew <= 0.0 || fOld <= 0.0) return false;
            constexpr double kFracRatios[] = {
                0.40 /* 2/5 */, 0.60 /* 3/5 */, 0.6666667 /* 2/3 */, 1.50 /* 3/2 */, 2.50 /* 5/2 */
            };
            for (double r : kFracRatios) {
                if (std::abs(cents(fNew, fOld * r)) <= 55.0) return true;
            }
            return false;
        }

        void tickIdleSilence(double idleRms) noexcept {
            if (releaseAnchorHops_ > 0) {
                if (--releaseAnchorHops_ == 0) releaseAnchorHz_ = 0.0;
            }
            if (releaseGuardHops_ > 0) {
                if (--releaseGuardHops_ == 0) {
                    releaseEnvRms_ = 0.0;
                    minPostReleaseRms_ = 0.0;
                }
            } else {
                releaseEnvRms_ = 0.0;
                minPostReleaseRms_ = 0.0;
            }
            if (releaseEnvRms_ > 0.0) {
                minPostReleaseRms_ = (minPostReleaseRms_ > 0.0) ? std::min(minPostReleaseRms_, idleRms) : idleRms;
            }
            if (prevNoteHops_ > 0) {
                if (--prevNoteHops_ == 0) prevNoteHz_ = 0.0;
            }
        }

        void forceUnvoiced(double currentSpecRms) noexcept {
            if (activeState_ > 0) {
                releaseEnvRms_ = std::max(releaseEnvRms_, currentSpecRms);
                releaseAnchorHz_ = activeHz_;
                releaseAnchorHops_ = 72u;
                releaseGuardHops_ = 24u;
                minPostReleaseRms_ = currentSpecRms;
            }
            logPost_.fill(-6.0);
            logPost_[0] = 0.0;
            activeState_ = 0;
            activeHz_ = 0.0;
            activeTargetHz_ = 0.0;
            activeClarity_ = 0.0;
            activeMatchedStr_ = -1;
            voicedHops_ = 0;
        }

        SwipeCandidate step(const std::array<SwipeCandidate, kMaxVoices + 1>& obs,
                            int numVoiceStates,
                            bool onsetActive,
                            bool hardPluckOnset,
                            bool inAttackBlank,
                            bool strongMode,
                            bool chromaticMode,
                            double spectralRms,
                            double baseGate,
                            bool semitoneOverlapSwitch = false,
                            bool confirmedTrebleRestrike = false,
                            double verifiedOctaveUpHz = 0.0,
                            int verifiedLegatoState = 0) noexcept {
            const int maxS = std::clamp(numVoiceStates, 1, kMaxVoices);
            if (!isVoiced()) {
                if (releaseAnchorHops_ > 0) {
                    if (--releaseAnchorHops_ == 0) releaseAnchorHz_ = 0.0;
                }
                if (releaseGuardHops_ > 0) {
                    if (--releaseGuardHops_ == 0) {
                        releaseEnvRms_ = 0.0;
                        minPostReleaseRms_ = 0.0;
                    }
                } else {
                    releaseEnvRms_ = 0.0;
                    minPostReleaseRms_ = 0.0;
                }
            }
            if (!isVoiced() && releaseEnvRms_ > 0.0) {
                minPostReleaseRms_ = (minPostReleaseRms_ > 0.0)
                    ? std::min(minPostReleaseRms_, spectralRms)
                    : spectralRms;
            }
            const bool freshEnergyRise = (minPostReleaseRms_ > 0.0 &&
                                          spectralRms > minPostReleaseRms_ * 1.18 + baseGate * 0.04);
            const double muteCeilRms = std::min(baseGate * 3.40, std::max(baseGate * 1.90, lastNotePeakRms_ * 0.12));
            const bool energeticNewImpact = (spectralRms >= muteCeilRms);
            const bool clearPluckImpact = energeticNewImpact && (hardPluckOnset ||
                                          (minPostReleaseRms_ > 0.0 && spectralRms > minPostReleaseRms_ * 1.90 + baseGate * 0.14) ||
                                          (releaseEnvRms_ > 0.0 && spectralRms > releaseEnvRms_ * 1.60));
            if (onsetActive || freshEnergyRise || (releaseEnvRms_ > 0.0 && spectralRms > releaseEnvRms_ * 1.45)) {
                releaseEnvRms_ = 0.0;
                releaseGuardHops_ = 0;
                minPostReleaseRms_ = 0.0;
            }
            const bool briefBeatTroughSwell =
                (!isVoiced() && releaseAnchorHz_ > 0.0 && releaseAnchorHz_ < 880.0 &&
                 releaseAnchorHops_ >= 52u && !onsetActive && !hardPluckOnset &&
                 lastNotePeakRms_ > 0.0 && spectralRms < lastNotePeakRms_ * 0.72);
            if (clearPluckImpact && !briefBeatTroughSwell) {
                releaseAnchorHz_ = 0.0;
                releaseAnchorHops_ = 0;
                lastNotePeakRms_ = 0.0;
                if (onsetActive && voicedHops_ >= 10) {
                    prevNoteHz_ = 0.0;
                    prevNoteHops_ = 0;
                }
            }
            if (isVoiced()) {
                voicedPeakRms_ = std::max(voicedPeakRms_, spectralRms);
                lastNotePeakRms_ = voicedPeakRms_;
                releaseEnvRms_ = std::max(releaseEnvRms_ * 0.96, spectralRms);
                minPostReleaseRms_ = spectralRms;
                releaseAnchorHz_ = activeHz_;
                releaseAnchorHops_ = 72u;
                releaseGuardHops_ = 24u;
            } else {
                voicedPeakRms_ = 0.0;
            }

            // During brief pick-impact blanking (3-4 hops), hold existing voiced state without corrupting posterior
            if (inAttackBlank) {
                SwipeCandidate held{};
                if (isVoiced()) {
                    held.valid = true;
                    held.stateIdx = activeState_;
                    held.matchedString = activeMatchedStr_;
                    held.hz = activeHz_;
                    held.targetHz = activeTargetHz_;
                    held.clarity = activeClarity_;
                    held.snrProm = 0.5;
                }
                return held;
            }

            const double thetaHold  = strongMode ? 1.02 : 0.88;
            const double thetaEnter = strongMode ? 1.78 : 1.58;

            // Time-bounded (<= 0.57s) post-release tail guard: blocks dying remnants of a just-released string
            // without ever locking out subsequent soft midnight plucks!
            const bool zombieTailBlocked = (activeState_ == 0 && !onsetActive && releaseEnvRms_ > 0.0 &&
                                            (spectralRms <= releaseEnvRms_ * 1.45));

            std::array<double, kMaxVoices + 1> nextLog{};
            nextLog.fill(-12.0);

            // State 0 (Unvoiced) transition update:
            const double cExit = 2.55; // Bridges 3-6 hops of dual-polarization beating zero-crossings seamlessly
            const double bestVoiced = *std::max_element(logPost_.begin() + 1, logPost_.begin() + maxS + 1);
            nextLog[0] = std::max(logPost_[0], bestVoiced - cExit); // l_obs(Unvoiced) == 0.0

            bool hasEarlySubFundReplacement = false;
            if (activeState_ > 0 && voicedHops_ <= 64 && activeHz_ > 70.0 && activeHz_ <= 215.0 &&
                !obs[static_cast<std::size_t>(activeState_)].valid) {
                for (int s = 1; s <= maxS; ++s) {
                    const auto& cSub = obs[static_cast<std::size_t>(s)];
                    if (cSub.valid && cSub.hz >= 26.0 && cSub.hz < 68.0 &&
                        (activeHz_ >= 85.5 || cSub.hz < 38.0) && cSub.score >= thetaHold &&
                        isUpperIntegerOvertone(activeHz_, cSub.hz)) {
                        hasEarlySubFundReplacement = true;
                        break;
                    }
                }
            }
            // States 1..maxS (Voiced) Viterbi recursion:
            for (int s = 1; s <= maxS; ++s) {
                const auto& cand = obs[static_cast<std::size_t>(s)];
                double lObs = (hasEarlySubFundReplacement && s == activeState_) ? -6.50 : -1.15;
                if (cand.valid) {
                    const bool isContinuing = (s == activeState_) ||
                        (chromaticMode && activeState_ > 0 && std::abs(s - activeState_) == 1 &&
                         activeHz_ > 0.0 && std::abs(cents(cand.hz, activeHz_)) <= 72.0);
                    const bool earlySubFundHandoff = (activeState_ > 0 && voicedHops_ <= 64 &&
                                                      activeHz_ > 70.0 && activeHz_ <= 215.0 &&
                                                      !obs[static_cast<std::size_t>(activeState_)].valid &&
                                                      cand.hz >= 26.0 && cand.hz < 68.0 &&
                                                      (activeHz_ >= 85.5 || cand.hz < 38.0) && cand.score >= thetaHold &&
                                                      isUpperIntegerOvertone(activeHz_, cand.hz));
                    const bool genuineDownwardPluck = ((onsetActive && activeState_ > 0 && activeHz_ > 0.0 &&
                                                        cand.hz < activeHz_ * 0.78 && cand.score >= thetaEnter) ||
                                                       earlySubFundHandoff);
                    const double refAnchor = (activeState_ > 0 && activeHz_ > 0.0) ? activeHz_ : releaseAnchorHz_;
                    const bool fromLowMidAnchor = (refAnchor > 0.0 && refAnchor < 1100.0 &&
                                                   ((activeState_ > 0 && voicedHops_ >= 4) ||
                                                    (activeState_ == 0 && releaseAnchorHops_ > 0)));
                    const bool verifiedTrebleStrike = (cand.valid && cand.hz >= 880.0 &&
                                                       cand.clarity >= ((cand.hz > 1150.0) ? 0.70 : 0.66) &&
                                                       cand.score >= thetaEnter + ((cand.hz > 1150.0) ? 0.35 : 0.30) &&
                                                       (!fromLowMidAnchor || cand.hz >= refAnchor * 0.94 ||
                                                        (onsetActive && (energeticNewImpact || !isUpperIntegerOvertone(cand.hz, refAnchor)))) &&
                                                       (releaseAnchorHz_ <= 0.0 ||
                                                        std::abs(cents(cand.hz, releaseAnchorHz_)) > 65.0 ||
                                                        onsetActive ||
                                                        confirmedTrebleRestrike ||
                                                        (cand.hz <= 1150.0 && cand.clarity >= 0.66 && cand.score >= thetaEnter + 0.36) ||
                                                        (cand.hz > 1150.0 && releaseAnchorHops_ <= 68u &&
                                                         cand.clarity >= 0.70 && cand.score >= thetaEnter + 0.36)));
                    const bool isVerifiedOctaveUp = (verifiedOctaveUpHz > 0.0 &&
                        std::abs(1200.0 * std::log2(std::max(1e-9, cand.hz) / verifiedOctaveUpHz)) <= 45.0);
                    const bool isVerifiedLegato = (verifiedLegatoState > 0 && s == verifiedLegatoState &&
                        cand.score >= thetaEnter);
                    const bool weakMuteSqueak = (!isContinuing && !verifiedTrebleStrike &&
                                                 !isVerifiedOctaveUp && !isVerifiedLegato &&
                                                 refAnchor > 0.0 && cand.hz > refAnchor * 1.45 &&
                                                 lastNotePeakRms_ > 0.0 && !energeticNewImpact &&
                                                 ((activeState_ > 0 && voicedHops_ >= 6) || (activeState_ == 0 && releaseAnchorHops_ > 32)));
                    const bool releaseHarmOrSubGhost = (activeState_ == 0 && releaseAnchorHz_ > 0.0 && !isVerifiedOctaveUp &&
                        (isUpperIntegerOvertone(cand.hz, releaseAnchorHz_) ||
                         (releaseAnchorHops_ > 48 && !onsetActive &&
                          cand.hz < releaseAnchorHz_ * 0.78 && cand.hz >= releaseAnchorHz_ * 0.155 &&
                          isHarmonicOrSubRatio(cand.hz, releaseAnchorHz_))));
                    const bool unpluckedHarmGhost = (!isContinuing && !isVerifiedOctaveUp && !isVerifiedLegato &&
                        (!hardPluckOnset || !energeticNewImpact) && !genuineDownwardPluck &&
                        ((activeState_ > 0 && activeHz_ > 0.0 && isHarmonicOrSubRatio(cand.hz, activeHz_)) ||
                         releaseHarmOrSubGhost));
                    const bool dyingMidToLowGhost = (!isContinuing && !onsetActive && !energeticNewImpact &&
                        cand.hz < 185.0 &&
                        !(cand.clarity >= 0.84 && cand.score >= thetaEnter + 0.80) &&
                        ((activeState_ > 0 && activeHz_ >= 280.0 && voicedHops_ >= 5) ||
                         (activeState_ == 0 && releaseAnchorHz_ >= 280.0 && releaseAnchorHops_ > 44)));
                    const bool effZombieTail = zombieTailBlocked && !verifiedTrebleStrike;
                    if ((effZombieTail || unpluckedHarmGhost || weakMuteSqueak || dyingMidToLowGhost) && !isContinuing) {
                        lObs = -1.60;
                    } else {
                        const double quietNoOnsetMargin = (!isContinuing && activeState_ == 0 && !onsetActive &&
                                                           spectralRms < baseGate * 2.15 && cand.clarity < 0.72)
                            ? 0.26
                            : 0.0;
                        const double theta = isContinuing ? thetaHold : (thetaEnter + quietNoOnsetMargin);
                        lObs = std::clamp(cand.score - theta, -1.35, 3.40);
                    }
                }

                // Self-transition (s -> s): zero cost
                double bestPrior = logPost_[s];

                // Transition from Unvoiced (0 -> s):
                // Only valid when the HMM is actually in State 0, or on a fresh onset (except when an active >=840 Hz
                // high note is ringing and a <260 Hz keybed-thud/subharmonic candidate tries to tunnel around cJump!)
                const bool blockTrebleToLowTunnel = (activeState_ > 0 && activeHz_ >= 840.0 &&
                                                     cand.valid && cand.hz < 260.0 &&
                                                     !(energeticNewImpact && cand.clarity >= 0.80 && cand.score >= thetaEnter + 0.75));
                if ((activeState_ == 0 || onsetActive) && !blockTrebleToLowTunnel) {
                    const bool ultraCleanLabTone = (activeState_ == 0 && releaseEnvRms_ <= 0.0 &&
                                                    cand.valid && cand.clarity >= 0.93 && cand.score >= 3.55);
                    const bool crispHighRegisterPing = (cand.valid &&
                                                        ((cand.hz > 1150.0 &&
                                                          (onsetActive || confirmedTrebleRestrike ||
                                                           (spectralRms >= baseGate * 2.8 && cand.score >= thetaEnter + 0.75) ||
                                                           (releaseAnchorHz_ > 1150.0 && releaseAnchorHops_ > 0 && releaseAnchorHops_ <= 68u &&
                                                            spectralRms >= baseGate * 2.1 &&
                                                            cand.score >= (strongMode ? 2.20 : ((cand.hz >= 1950.0) ? 1.94 : 2.12)))) &&
                                                          cand.clarity >= 0.72 &&
                                                          cand.score >= (strongMode ? 2.15 : ((cand.hz >= 2300.0 || (releaseAnchorHz_ > 1950.0 && releaseAnchorHops_ > 0 && releaseAnchorHops_ <= 68u && std::abs(cents(cand.hz, releaseAnchorHz_)) <= 65.0)) ? 1.94 : 2.12))) ||
                                                         (cand.hz >= 880.0 && cand.hz <= 1150.0 &&
                                                          (onsetActive || (spectralRms >= baseGate * 2.4 && cand.score >= thetaEnter + 0.50)) &&
                                                          cand.clarity >= 0.68 &&
                                                          cand.score >= (strongMode ? 2.15 : 2.02))));
                    const bool crispMidStrike = (cand.valid && !strongMode && activeState_ == 0 &&
                                                 onsetActive && cand.hz >= 220.0 && cand.hz < 880.0 &&
                                                 cand.clarity >= 0.80 && cand.score >= thetaEnter + 0.65);
                    const double cEnter = ultraCleanLabTone
                        ? 0.15
                        : (crispHighRegisterPing
                            ? (((strongMode && cand.hz >= 2020.0) || (!strongMode && cand.hz >= 2300.0)) ? 0.34 : 0.52)
                            : (crispMidStrike ? 1.12 : 1.85));
                    bestPrior = std::max(bestPrior, logPost_[0] - cEnter);
                }

                // Linear O(N) cross-note transition evaluation:
                // Ordinary jump cost depends only on target candidate s, so bestVoiced suffices globally,
                // while adjacent chromatic semitones (s +- 1) additionally receive the low 0.28 glide cost.
                if (chromaticMode && cand.valid && activeHz_ > 0.0 &&
                    std::abs(cents(cand.hz, activeHz_)) <= 78.0) {
                    if (s > 1 && logPost_[s - 1] > -11.5) {
                        bestPrior = std::max(bestPrior, logPost_[s - 1] - 0.28);
                    }
                    if (s < maxS && logPost_[s + 1] > -11.5) {
                        bestPrior = std::max(bestPrior, logPost_[s + 1] - 0.28);
                    }
                }
                if (bestVoiced > -11.5 && bestVoiced > bestPrior) {
                    double cJump = 4.20;
                    const bool matchVerifiedLegatoJump = (verifiedLegatoState > 0 && s == verifiedLegatoState);
                    if (((semitoneOverlapSwitch && std::abs(s - activeState_) <= 2) || matchVerifiedLegatoJump) &&
                        chromaticMode && activeState_ > 0 && s != activeState_ &&
                        cand.valid && cand.score >= thetaEnter) {
                        cJump = 0.65;
                    } else if (cand.valid && activeHz_ > 0.0 && isHarmonicOrSubRatio(cand.hz, activeHz_)) {
                        // Require an actual physical pluck impact (hardPluckOnset) to jump onto an integer harmonic/subharmonic
                        // of the currently ringing note; for multi-octave drops from >=840 Hz into <260 Hz (e.g. B6/13=Eb3, G6/11=D3),
                        // require energeticNewImpact + >=0.78 clarity so keybed/damper thuds never hijack active high notes!
                        const bool deepTrebleSubDrop = (activeHz_ >= 880.0 && cand.hz < 260.0);
                        const bool stalePostAttackHarmJump = (cand.hz > activeHz_ * 1.45 && cand.hz <= 1150.0 &&
                                                              voicedHops_ >= 6 && !onsetActive);
                        const bool matchOctaveUpJump = (verifiedOctaveUpHz > 0.0 &&
                            std::abs(1200.0 * std::log2(std::max(1e-9, cand.hz) / verifiedOctaveUpHz)) <= 45.0);
                        const bool allowHarmJump = deepTrebleSubDrop
                            ? (energeticNewImpact && onsetActive && cand.clarity >= 0.78 && cand.score >= thetaEnter + 0.65)
                            : (matchOctaveUpJump
                                ? true
                                : (stalePostAttackHarmJump
                                    ? false
                                    : (hardPluckOnset || (onsetActive && activeHz_ > 880.0 && cand.hz < activeHz_ * 0.56 &&
                                                          cand.clarity >= 0.62 && cand.score >= thetaEnter + 0.25))));
                        cJump = allowHarmJump ? 1.30 : 10.50;
                    } else if (cand.valid &&
                               ((activeHz_ >= 75.0 && cand.hz < 74.0) ||
                                (activeHz_ >= 280.0 && cand.hz < 185.0 && !energeticNewImpact)) &&
                               (!onsetActive || spectralRms < baseGate * 1.35) &&
                               !(cand.clarity >= 0.86 && cand.score >= thetaEnter + 0.95 &&
                                 releaseEnvRms_ > 0.0 && spectralRms > releaseEnvRms_ * 1.55)) {
                        // Block dying notes (>=75 Hz -> <74 Hz, or >=280 Hz -> <185 Hz) from tunneling into room-noise chimeras on decay!
                        cJump = 7.60;
                    } else if (cand.valid && activeHz_ > 0.0 && cand.hz > activeHz_ * 1.45 &&
                               voicedHops_ >= 6 && lastNotePeakRms_ > 0.0 && !energeticNewImpact &&
                               !(activeHz_ >= 1100.0 && cand.hz > 1150.0 && cand.clarity >= 0.70 && cand.score >= thetaEnter + 0.35)) {
                        // Block near-gate finger-mute damping squeaks (e.g. 6E2 -> C5 / B3) from stealing display on release!
                        cJump = 8.80;
                    } else if (cand.valid &&
                               ((activeHz_ > 1150.0 && cand.hz < 350.0) || (activeHz_ >= 840.0 && cand.hz < 260.0)) &&
                               !(energeticNewImpact && cand.clarity >= 0.82 && cand.score >= thetaEnter + 0.80)) {
                        // Block 1-2 hop mechanical keybed/damper thumps (<260..350 Hz) from hijacking an active >=840 Hz high note
                        cJump = 6.80;
                    } else if (onsetActive) {
                        cJump = 1.25;
                    } else if (cand.valid && releaseEnvRms_ > 0.0 &&
                               spectralRms < releaseEnvRms_ * 0.30 && cand.clarity < 0.64) {
                        // Late low-clarity decay tail without onset: release cleanly to State 0 instead of cross-note drift
                        cJump = 6.50;
                    } else {
                        cJump = 3.60;
                    }
                    bestPrior = std::max(bestPrior, bestVoiced - cJump);
                }

                nextLog[s] = bestPrior + lObs;
            }

            // 1. Find true MAP argmax BEFORE capping lead over Unvoiced (capping beforehand created artificial ties
            //    at unvoicedRef + 3.80 that biased lower MIDI indices over higher newly-plucked strings like 2B3 -> 1E4!)
            const double unvoicedRef = nextLog[0];
            double rawMaxVal = unvoicedRef;
            int bestState = 0;
            for (int s = 1; s <= maxS; ++s) {
                if (nextLog[s] > rawMaxVal) {
                    rawMaxVal = nextLog[s];
                    bestState = s;
                }
            }
            // 2. Cap Voiced lead over Unvoiced while preserving relative ordering among Voiced states
            double maxVal = unvoicedRef;
            if (rawMaxVal > unvoicedRef + 3.80) {
                const double excess = rawMaxVal - (unvoicedRef + 3.80);
                for (int s = 1; s <= maxS; ++s) {
                    nextLog[s] -= excess;
                }
                maxVal = unvoicedRef + 3.80;
            } else {
                maxVal = rawMaxVal;
            }
            for (int s = 0; s <= maxS; ++s) {
                logPost_[s] = std::max(-10.0, nextLog[s] - maxVal);
            }

            if (bestState == 0) {
                if (activeState_ > 0) {
                    releaseEnvRms_ = std::max(releaseEnvRms_, spectralRms);
                    releaseAnchorHz_ = activeHz_;
                    releaseAnchorHops_ = 72u;
                    releaseGuardHops_ = 24u;
                    minPostReleaseRms_ = spectralRms;
                }
                activeState_ = 0;
                activeHz_ = 0.0;
                activeTargetHz_ = 0.0;
                activeClarity_ = 0.0;
                activeMatchedStr_ = -1;
                voicedHops_ = 0;
                return SwipeCandidate{};
            }

            if (prevNoteHops_ > 0) {
                if (--prevNoteHops_ == 0) prevNoteHz_ = 0.0;
            }
            const auto& win = obs[static_cast<std::size_t>(bestState)];
            if (bestState == activeState_) {
                if (voicedHops_ < 10000) ++voicedHops_;
            } else {
                if (activeState_ > 0 && activeHz_ > 0.0 &&
                    (!win.valid || std::abs(cents(win.hz, activeHz_)) > 75.0)) {
                    prevNoteHz_ = activeHz_;
                    prevNoteHops_ = 68u;
                }
                activeState_ = bestState;
                voicedHops_ = 1;
            }

            if (win.valid) {
                activeHz_ = win.hz;
                activeTargetHz_ = win.targetHz;
                activeClarity_ = win.clarity;
                activeMatchedStr_ = win.matchedString;
                return win;
            }

            // Viterbi bridged a brief 1-4 hop beating zero-crossing where obs[bestState] momentarily missed:
            // Keep activeState_ alive without resetting Fletcher stiffness or PLL state!
            SwipeCandidate bridged{};
            bridged.valid = true;
            bridged.stateIdx = activeState_;
            bridged.matchedString = activeMatchedStr_;
            bridged.hz = activeHz_;
            bridged.targetHz = activeTargetHz_;
            bridged.clarity = activeClarity_ * 0.88;
            bridged.snrProm = 0.02; // Near-zero measurement weight -> PLL coasts dead-still!
            activeClarity_ = bridged.clarity;
            return bridged;
        }
    };

    // ========================================================================
    // LAYER 3: Fletcher Stiff-String Dispersion Estimator (Rauhala et al. 2007)
    // Jointly separates fundamental offset c_1 from physical stiffness slope
    // alpha_B >= 0 in c_k = c_1 + alpha_B * (k^2 - 1), EVEN when 1f is weak/missing!
    // Freezes alpha_B once multi-harmonic SNR fades so harmonic decay order never pulls c_1.
    // ========================================================================
    struct FletcherStiffStringModel {
        double alphaB = 0.0;   // Cents per unit of (k^2 - 1), strictly >= 0
        double peakRms = 0.0;
        bool seeded = false;

        void reset() noexcept {
            alphaB = 0.0;
            peakRms = 0.0;
            seeded = false;
        }

        static double maxPhysicalAlphaB(double targetF0) noexcept {
            return maxPhysicalFletcherAlphaB(targetF0);
        }

        void update(double targetF0,
                    const LockInStrobeBank& lockIn,
                    const PeakFrame& peaks,
                    double baseGate) noexcept {
            const double refF0 = (lockIn.isActive() && lockIn.maxConfidence() >= 0.46)
                ? lockIn.carrierF0()
                : targetF0;
            if (refF0 <= 0.0) return;
            peakRms = std::max(peakRms, peaks.spectralRms);
            const bool deep = (refF0 < 55.0);
            if (deep && lockIn.pegSlewStrength() >= 0.35) return;
            // Scale-invariant freeze once pluck decays >9 dB below its own peak (or near baseGate) so tail beating never inflates alpha_B!
            if (seeded && (peaks.spectralRms < baseGate * (deep ? 0.85 : 1.85) ||
                           peaks.spectralRms < peakRms * (deep ? 0.16 : 0.36))) return;
            if (!seeded && peaks.spectralRms < baseGate * 1.25 && lockIn.maxConfidence() < 0.62) return;

            constexpr std::size_t kMaxFletcherOrder = 14;
            const double maxAlpha = maxPhysicalAlphaB(refF0);
            struct Pt { double x; double c; double w; bool fromPll; };
            std::array<Pt, kMaxFletcherOrder> pts{};
            std::size_t nPartials = 0;
            std::size_t nPllPartials = 0;
            double minX = 1e9, maxX = -1e9;

            // Below 26 Hz (ultra-long window), use a single spectral frame so PLL vs FFT window-age mismatch never mimics stiffness.
            const bool spectrumOnly = (refF0 < subLowWindowHz);
            for (std::size_t m = 0; m < kMaxFletcherOrder; ++m) {
                const double k = static_cast<double>(m + 1);
                const double x = k * k - 1.0;
                const double expected = refF0 * k;
                double measC = 0.0;
                double w = 0.0;
                bool fromPll = false;

                if (!spectrumOnly && m < LockInStrobeBank::kTrackHarmonics && lockIn.isActive() &&
                    lockIn.trackConfidence(m) >= 0.56 && (lockIn.trackAtCrest(m) || (deep && lockIn.trackCnr(m) >= 6.0)) &&
                    lockIn.trackMagnitude(m) >= baseGate * 0.40) {
                    measC = cents(lockIn.trackHz(m), expected);
                    const double conf = lockIn.trackConfidence(m);
                    w = (conf * conf) * lockIn.trackMagnitude(m) / std::pow(k, 0.35);
                    fromPll = true;
                } else {
                    const auto* pk = nearestStiffPeak(peaks, expected, k);
                    if (pk && pk->snr >= 5.20 && pk->coherence >= 0.54 && pk->sharpness >= 0.55) {
                        measC = cents(pk->hz, expected);
                        w = (pk->amplitude * 0.60) * pk->coherence / std::pow(k, 0.48);
                    }
                }

                if (w <= 1e-12 || measC < -34.0 || measC > 30.0 + maxAlpha * x) continue;
                pts[nPartials++] = {x, measC, w, fromPll};
                if (fromPll) ++nPllPartials;
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
            }

            if (nPartials < 2 || (nPartials == 2 && nPllPartials < 2) || (maxX - minX) < 3.0) return;

            auto fitPass = [&](const std::array<double, kMaxFletcherOrder>& mult,
                               double& outSlope, double& outIntercept, double& outRSq) noexcept -> bool {
                double sw = 0.0, sx = 0.0, sc = 0.0, sxx = 0.0, sxc = 0.0;
                for (std::size_t i = 0; i < nPartials; ++i) {
                    const double w = pts[i].w * mult[i];
                    sw  += w;
                    sx  += w * pts[i].x;
                    sc  += w * pts[i].c;
                    sxx += w * pts[i].x * pts[i].x;
                    sxc += w * pts[i].x * pts[i].c;
                }
                if (sw <= 1e-12) return false;
                const double meanX = sx / sw;
                const double meanC = sc / sw;
                const double varX = sxx / sw - meanX * meanX;
                if (varX < 2.0) return false;
                const double covXC = sxc / sw - meanX * meanC;
                const double ridge = (nPartials == 2) ? 12.0 : 3.0;
                outSlope = std::clamp(covXC / (varX + ridge), 0.0, maxAlpha);
                outIntercept = meanC - outSlope * meanX;
                double ssTot = 0.0, ssRes = 0.0;
                for (std::size_t i = 0; i < nPartials; ++i) {
                    const double w = pts[i].w * mult[i];
                    const double dTot = pts[i].c - meanC;
                    const double dRes = pts[i].c - (outIntercept + outSlope * pts[i].x);
                    ssTot += w * dTot * dTot;
                    ssRes += w * dRes * dRes;
                }
                outRSq = (ssTot > 1e-9) ? (1.0 - ssRes / ssTot) : 1.0;
                return true;
            };

            std::array<double, kMaxFletcherOrder> mult{};
            mult.fill(1.0);
            double instAlpha = 0.0, c1 = 0.0, rSq = 0.0;
            if (!fitPass(mult, instAlpha, c1, rSq)) return;
            if (nPartials >= 3) {
                for (std::size_t i = 0; i < nPartials; ++i) {
                    const double resid = std::abs(pts[i].c - (c1 + instAlpha * pts[i].x));
                    mult[i] = (resid <= 3.5) ? 1.0 : (3.5 / resid);
                }
                fitPass(mult, instAlpha, c1, rSq);
                if (deep && (rSq < 0.78 || nPartials < 4)) instAlpha = 0.0;
                else if (instAlpha > 0.22 && rSq < 0.34) return;
            }
            if (deep && nPartials < 3) return;
            alphaB = seeded ? (0.80 * alphaB + 0.20 * instAlpha) : instAlpha;
            seeded = true;
        }

        double stretchAtOrder(std::size_t harmonicIdx) const noexcept {
            const double k = static_cast<double>(harmonicIdx + 1);
            return alphaB * (k * k - 1.0);
        }
    };

    // A ringing A2 followed by E3 and a missing-root A1 both contain 110
    // and 165 Hz. Only the former has an established upper, followed later
    // by a different, independently supported harmonic series. Preserve
    // that history when the HMM changes notes or briefly goes unvoiced.
    // Indices: 0 = old 2f / new 3f, 1 = old 3f / new 2f,
    // 2 = old 1.5f / new 2f. All are relative to the putative bass f.
    struct BassAntecedent {
        double hz = 0.0;
        std::array<double, 3> level{};
        std::array<std::uint64_t, 3> alone{};
        std::uint64_t seen = 0;
    };

    static double bassLine(const PeakFrame& pf, double hz) noexcept {
        const auto* p = nearestPeak(pf, hz, std::max(0.85 * pf.bin, 0.016 * hz));
        return p && p->snr >= 2.6 && p->sharpness >= 0.38 ? p->amplitude : 0.0;
    }

    void rememberBassSource(const PeakFrame& pf) noexcept {
        if (!hmm_.isVoiced() || hmm_.voicedHops_ < 3) return;
        const double f = hmm_.activeHz_;
        if (f < 24.0 || f > 210.0) return;
        auto& src = bassPrior_[0];
        // 104 analysis hops ~= 2.5 s at the app's usual rates.
        if (src.hz <= 0.0 || std::abs(cents(f, src.hz)) > 45.0 || sequence_ - src.seen > 104u) {
            bassPrior_[2] = bassPrior_[1];
            bassPrior_[1] = src;
            src = BassAntecedent{};
        }
        src.hz = f;
        src.seen = sequence_;
        // Independently observed before the fifth above / below, or
        // fourth above (the incumbent's second harmonic supplies 3f).
        const double old = bassLine(pf, f);
        const double old2 = bassLine(pf, 2.0 * f);
        const auto save = [&](std::size_t idx, double level, double other) noexcept {
            if (level > 0.0 && bassLine(pf, other) <= std::max(0.12 * level, 0.035 * pf.strongest)) {
                // Do not absorb a coincident re-attack into the old note's
                // baseline while the other peak is still resolving.
                const double prev = src.level[idx];
                src.level[idx] = prev > 0.0 ? std::clamp(level, prev * 0.94, prev * 1.035) : level;
                src.alone[idx] = sequence_;
            }
        };
        save(0, old, f * 1.5);
        save(1, old, f * (2.0 / 3.0));
        save(2, old2, f * (4.0 / 3.0));
    }

    // A negative freshIndex checks both observation paths for aliases;
    // a specific index requires a newly entering partner within 12 hops.
    bool splitBassPair(const PeakFrame& pf, double f, int freshIndex = -1) noexcept {
        if (f <= 0.0 || f >= 68.0) return false;
        for (auto& src : bassPrior_) {
            if (src.hz <= 0.0 || sequence_ - src.seen > 104u) continue;
            const std::size_t idx = (src.hz > 2.5 * f) ? 1 : (src.hz < 1.75 * f ? 2 : 0);
            if (freshIndex >= 0 && (idx != static_cast<std::size_t>(freshIndex) ||
                                    &src != &bassPrior_[0] || sequence_ - src.alone[idx] > 12u)) continue;
            const double expect = f * ((idx == 0) ? 2.0 : ((idx == 1) ? 3.0 : 1.5));
            if (src.level[idx] <= 0.0 || std::abs(cents(src.hz, expect)) > 38.0) continue;
            const double a2 = bassLine(pf, 2.0 * f);
            const double a3 = bassLine(pf, 3.0 * f);
            const double a4 = bassLine(pf, 4.0 * f);
            const double a9 = bassLine(pf, 9.0 * f);
            const double a8 = bassLine(pf, 8.0 * f);
            const double a10 = bassLine(pf, 10.0 * f);
            const double upper = std::max({a2, a3, a4, a8, a9, a10});
            if (upper <= 0.0 || std::max(a2, a4) < upper * 0.025 ||
                std::max(a3, a9) < upper * 0.025) continue;
            // Require an additional partial of the entering note not
            // shared with the incumbent. A bare 2f+3f attack can be EP.
            const double secondSeries = std::max({a2, a8, a10});
            if ((idx == 0 ? std::min(a3, a9) : std::min(a4, secondSeries)) < upper * 0.035) continue;
            // Let a simultaneous re-attack, real root or separate series win.
            if ((idx == 0 ? a2 : a3) > src.level[idx] * 1.55) {
                src.level[idx] = 0.0;
                continue;
            }
            if (bassLine(pf, f) > upper * 0.055 || bassLine(pf, 5.0 * f) > upper * 0.065 ||
                bassLine(pf, 7.0 * f) > upper * 0.065 || bassLine(pf, 11.0 * f) > upper * 0.065) continue;
            return true;
        }
        return false;
    }

    struct SuppressedLegatoNote {
        double hz = 0.0;
        double minAmp = 0.0;
        unsigned hops = 0;
    };

    bool isSuppressedLegatoFundamental(double fTest, double tolCents = 46.0) const noexcept {
        if (fTest <= 0.0) return false;
        for (const auto& sl : suppressedLegato_) {
            if (sl.hops > 0 && sl.hz > 0.0 && std::abs(cents(fTest, sl.hz)) <= tolCents) {
                return true;
            }
        }
        return false;
    }

    void recordSuppressedLegatoNote(double oldHz, double curAmp, unsigned holdHops = 104u) noexcept {
        if (oldHz <= 0.0 || curAmp <= 0.0) return;
        for (auto& sl : suppressedLegato_) {
            if (sl.hops > 0 && sl.hz > 0.0 && std::abs(cents(oldHz, sl.hz)) <= 48.0) {
                sl.hz = oldHz;
                sl.minAmp = std::min(sl.minAmp, curAmp);
                sl.hops = std::max(sl.hops, holdHops);
                return;
            }
        }
        std::size_t bestIdx = 0;
        unsigned minRem = suppressedLegato_[0].hops;
        for (std::size_t i = 1; i < suppressedLegato_.size(); ++i) {
            if (suppressedLegato_[i].hops < minRem) {
                minRem = suppressedLegato_[i].hops;
                bestIdx = i;
            }
        }
        suppressedLegato_[bestIdx] = {oldHz, curAmp, holdHops};
    }

    // A new high line can belong to a lower note entering under the
    // incumbent's tail. Look for a separate, co-rising lower series before
    // letting the short-frame detector override the mid-frame nomination.
    static double freshLowerSeries(const PeakFrame& fast, const PeakFrame& slow,
                                   const Peak& high, double activeHz) noexcept {
        if (activeHz >= 860.0) return 0.0;
        for (int n = 10; n >= 2; --n) {
            const double root = high.hz / static_cast<double>(n);
            if (root < 90.0 || root > 1150.0 || std::abs(cents(root, activeHz)) < 68.0 ||
                CausalPitchHmm::isUpperIntegerOvertone(root, activeHz)) continue;
            auto fresh = [&](int h) noexcept {
                const double hz = h * root;
                const double nearOld = std::max(1.0, std::round(hz / activeHz)) * activeHz;
                if (std::abs(cents(hz, nearOld)) < 42.0) return false;
                const auto* p = nearestPeak(fast, hz, std::max(fast.bin * 0.85, hz * 0.016));
                return p && p->snr >= 3.0 && p->sharpness >= 0.40 &&
                    p->amplitude >= std::max(high.amplitude * (h == 1 ? 0.065 : 0.16),
                                             slow.cleanAmpNearHz(hz) * 1.24);
            };
            if (!fresh(1)) continue;
            for (int h = 2; h <= 6; ++h) {
                if (h % n != 0 && fresh(h)) return root;
            }
        }
        return 0.0;
    }

    static bool isIsolatedWoodenActionKnock(const PeakFrame& pf,
                                            const PeakFrame* altPf,
                                            double pkHz,
                                            double candTrebleHz) noexcept {
        if (candTrebleHz < 1850.0 || pkHz < 360.0 || pkHz > 1145.0 || pkHz >= candTrebleHz * 0.48) {
            return false;
        }
        for (int k : {2, 3}) {
            if (std::abs(cents(candTrebleHz, pkHz * static_cast<double>(k))) <= 46.0) {
                return false;
            }
        }
        if (pkHz < 850.0 && std::abs(cents(candTrebleHz, pkHz * 4.0)) <= 42.0) {
            const double lowThud = pf.bandCleanRms(68.0, 260.0);
            const double pkAmp = std::max(1e-9, pf.cleanAmpNearHz(pkHz));
            if (lowThud < pkAmp * 0.45) {
                return false;
            }
        }
        auto hasHarmIn = [&](const PeakFrame& f, double hHz) noexcept -> bool {
            if (hHz >= 4780.0 || std::abs(cents(hHz, candTrebleHz)) <= 55.0) return false;
            const auto* ph = nearestPeak(f, hHz, std::max(f.bin * 1.25, hHz * 0.022));
            return (ph && ph->snr >= 2.65 && ph->sharpness >= 0.38);
        };
        if (hasHarmIn(pf, pkHz * 2.0) || hasHarmIn(pf, pkHz * 3.0)) return false;
        if (altPf && (hasHarmIn(*altPf, pkHz * 2.0) || hasHarmIn(*altPf, pkHz * 3.0))) return false;

        const PeakFrame& checkPf = altPf ? *altPf : pf;
        for (int divM = 2; divM <= 7; ++divM) {
            const double f0 = pkHz / static_cast<double>(divM);
            if (f0 < 60.0) break;
            if (f0 > 480.0) continue;
            int sibHits = 0;
            for (int m = 1; m <= 6; ++m) {
                if (m == divM) continue;
                const double fm = f0 * static_cast<double>(m);
                const auto* pm = nearestPeak(checkPf, fm, std::max(checkPf.bin * 1.15, fm * 0.020));
                if (pm && pm->snr >= 2.75 && pm->sharpness >= 0.38) {
                    if (++sibHits >= 2) return false;
                }
            }
        }
        return true;
    }

    static bool matchesPassiveNoteHarmonic(double fTest, double candHz, double refOldHz, int maxOrder = 7) noexcept {
        if (fTest <= 0.0 || candHz <= 0.0 || refOldHz <= 0.0) return false;
        if (std::abs(cents(candHz, refOldHz)) < 68.0) return false;
        if (CausalPitchHmm::isIntegerHarmonicOrSub(candHz, refOldHz)) return false;
        const double rCand = std::round(fTest / candHz);
        if (rCand >= 1.0 && rCand <= 5.0 && std::abs(cents(fTest, candHz * rCand)) <= 42.0) {
            return false;
        }
        const double rOld = std::round(fTest / refOldHz);
        if (rOld < 1.0 || rOld > static_cast<double>(maxOrder)) return false;
        const double stiffExpect = refOldHz * rOld * std::sqrt(1.0 + 0.00012 * std::max(0.0, rOld * rOld - 1.0));
        return (std::abs(cents(fTest, refOldHz * rOld)) <= 45.0 ||
                std::abs(cents(fTest, stiffExpect)) <= 45.0);
    }

    void clearMonoTrackState() noexcept {
        prevLineHz_ = 0.0;
        prevLineSnr_ = 0.0;
        lastSlowPreLockCents_ = 0.0;
        prevOctBaseHz_ = 0.0;
        prevOctSh1f_.fill(0.0);
        prevOctSh2f_.fill(0.0);
        upwardOctaveHops_ = 0;
        upwardOctaveTargetHz_ = 0.0;
        suppressedLegato_.fill(SuppressedLegatoNote{});
        bassPrior_.fill(BassAntecedent{});
        legatoPrevMidBaseHz_ = 0.0;
        legatoPrevShBaseHz_ = 0.0;
        prevMidStateAmp0_.fill(0.0);
        prevMidStateAmp1_.fill(0.0);
        maxMidStateAmp_.fill(0.0);
        prevShStateAmp0_.fill(0.0);
        prevShStateAmp1_.fill(0.0);
        maxShStateAmp_.fill(0.0);
        legatoSwitchHops_ = 0;
        legatoTargetHz_ = 0.0;
        weakWakeHops_ = 0;
        semitoneOverlapHops_ = 0;
        for (std::size_t i = 0; i <= CausalPitchHmm::kMaxVoices; ++i) {
            prevTrebleAge_[i] = 0;
            prevTrebleCandHz_[i] = 0.0;
            prevTrebleCandScore_[i] = 0.0;
        }
        if (recentTrebleHoldHops_ > 0) --recentTrebleHoldHops_;
        hmm_.forceUnvoiced(prevCleanSpecRms_);
        resetNoteLoopOnly();
    }

    void resetNoteLoopOnly() noexcept {
        lastMonoHz_ = 0.0;
        lastTargetHz_ = 0.0;
        lastClarity_ = 0.0;
        lastMatchedString_ = -1;
        attackBlankHops_ = 0;
        hardOnsetHops_ = 0;
        repluckClampHops_ = 0;
        sustainHops_ = 0;
        acqCount_ = 0;
        acqBuf_.fill(0.0);
        pitchHistCount_ = 0;
        pitchHistHead_ = 0;
        noteTrackHops_ = 0;
        pllCoastHops_ = 0;
        pegCatchupHops_ = 0;
        slowPegVotes_ = 0;
        lastSlowPegDelta_ = 0.0;
        lastPegSlew01_ = 0.0;
        lowPersistHz_ = 0.0;
        pendingLowPersistHz_ = 0.0;
        pendingLowPersistScore_ = 0.0;
        lowPersistHops_ = 0;
        filtTargetHz_ = 0.0;
        trackedStateIdx_ = 0;
        monoKalman_.reset();
        for (auto& hk : harmKalman_) hk.reset();
        fletcher_.reset();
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

    void buildSubDecimationFilter() noexcept {
        constexpr double cutoff = 0.106;  // 4:1 anti-alias low-pass (~1270 Hz @ 12 kHz -> 3 kHz sub-band)
        const double middle = static_cast<double>(subFilter_.size() / 2);
        double sum = 0.0;
        for (std::size_t i = 0; i < subFilter_.size(); ++i) {
            const double x = static_cast<double>(i) - middle;
            const double sinc = (x == 0.0) ? (2.0 * cutoff) : (std::sin(tau * cutoff * x) / (tau * x / 2.0));
            subFilter_[i] = sinc * (0.54 - 0.46 * std::cos(tau * static_cast<double>(i) / static_cast<double>(subFilter_.size() - 1)));
            sum += subFilter_[i];
        }
        for (double& tap : subFilter_) tap /= sum;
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
            const double snapLim = (hmm_.isVoiced() && hmm_.activeMatchedStr_ == static_cast<int>(bestIdx))
                ? (config_.monoSnapRangeCents + 12.0)
                : config_.monoSnapRangeCents;
            if (config_.monoSnapRangeCents > 0.0 && bestAbs > snapLim) return false;
            outTargetHz = config_.targetsHz[bestIdx];
            outMatchedString = static_cast<int>(bestIdx);
            return true;
        }

        // Check the physical limit before rounding. C8 is the last chromatic
        // target; keep the measured Hz and true cents throughout its +56c margin.
        if (hz > config_.referenceHz * std::exp2(39.56 / 12.0)) return false;
        const double semitones = std::min(39.0, std::round(12.0 * std::log2(hz / config_.referenceHz)));
        outTargetHz = config_.referenceHz * std::exp2(semitones / 12.0);
        outMatchedString = -1;
        return true;
    }

    int resolveHmmStateIndex(double hz, int matchedString) const noexcept {
        if (config_.mode == Mode::mono && config_.lockedTargetHz > 0.0) {
            return 1;
        }
        if (config_.stringCount > 0 && matchedString >= 0) {
            return std::clamp(matchedString + 1, 1, CausalPitchHmm::kMaxVoices);
        }
        // The state must agree with the last valid chromatic target (MIDI 108).
        const int midi = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(std::max(1.0, hz) / config_.referenceHz)));
        return std::clamp(midi - 7, 1, 108 - 7);
    }

    int activeHmmVoiceCount() const noexcept {
        if (config_.mode == Mode::mono && config_.lockedTargetHz > 0.0) return 1;
        if (config_.stringCount > 0) {
            return std::clamp(static_cast<int>(config_.stringCount), 1, CausalPitchHmm::kMaxVoices);
        }
        return CausalPitchHmm::kMaxVoices;
    }

    static bool isPrimeOrUnitHarmonic(int k) noexcept {
        return k == 1 || k == 2 || k == 3 || k == 5 || k == 7 || k == 11 || k == 13 || k == 17 || k == 19;
    }

    // Checks whether a missing-1f candidate f0 is actually the linear superposition of two simultaneously
    // ringing musical notes p*f0 and q*f0 (e.g. unmuted 4th {3,4} or 5th {2,3} where >91% of power is in {p*k} U {q*k}).
    static bool isTwoNoteDyadSuperposition(const Fit& fit,
                                           std::size_t count,
                                           double candHz,
                                           double prevHz,
                                           double lingerOldHz,
                                           unsigned prevVoicedHops) noexcept {
        double totalPow = 0.0;
        const std::size_t lim = std::min<std::size_t>(maxHarmonics, count);
        for (std::size_t i = 0; i < lim; ++i) {
            if (fit.peaks[i] && fit.peaks[i]->snr >= 2.25) {
                const double a = fit.peaks[i]->amplitude;
                totalPow += a * a;
            }
        }
        if (totalPow <= 1e-16) return false;

        struct DyadPair { int p; int q; };
        constexpr DyadPair kDyads[] = {{2, 3}, {3, 4}, {3, 5}, {4, 5}, {2, 5}};
        for (const auto& d : kDyads) {
            double powPOnly = 0.0;
            double powQOnly = 0.0;
            double powUnion = 0.0;
            int cleanOutsidePeaks = 0;
            for (std::size_t i = 0; i < lim; ++i) {
                const auto* pk = fit.peaks[i];
                if (!pk || pk->snr < 2.25) continue;
                const int h = static_cast<int>(i + 1);
                const double p2 = pk->amplitude * pk->amplitude;
                const bool divP = ((h % d.p) == 0);
                const bool divQ = ((h % d.q) == 0);
                if (divP || divQ) {
                    powUnion += p2;
                    if (divP && !divQ) powPOnly += p2;
                    if (divQ && !divP) powQOnly += p2;
                } else if (pk->snr >= 3.10 && pk->sharpness >= 0.45 && pk->coherence >= 0.46) {
                    // Genuine narrowband partial outside {p*k} U {q*k} (e.g. 7f=579 Hz or 5f=413 Hz on bright 6E2!)
                    // cannot be synthesized by two linear strings p*f0 and q*f0!
                    ++cleanOutsidePeaks;
                }
            }
            if (cleanOutsidePeaks >= 1) continue;

            const double outsideRatio = (totalPow - powUnion) / totalPow;
            const double maxOutside = (d.p == 2) ? 0.038 : 0.090;
            if (outsideRatio <= maxOutside && powPOnly >= totalPow * 0.022 && powQOnly >= totalPow * 0.022) {
                if (d.p == 2 && d.q == 3) {
                    // Only treat 2*f0 or 3*f0 as an already-ringing separate string if it rang stably (>=12 hops),
                    // preventing a brief 1-3 hop 3f (B3) overtone flash from reverse-locking out true 6E2!
                    const auto matchesStableNote = [&](double fNote) noexcept {
                        return (prevHz > 0.0 && prevVoicedHops >= 12 && std::abs(cents(fNote, prevHz)) <= 65.0) ||
                               (lingerOldHz > 0.0 && std::abs(cents(fNote, lingerOldHz)) <= 65.0);
                    };
                    const bool componentAlreadyRinging = matchesStableNote(candHz * 2.0) || matchesStableNote(candHz * 3.0);
                    const auto* pk2 = fit.peaks[1];
                    const auto* pk3 = fit.peaks[2];
                    const auto* pk4 = fit.peaks[3];
                    const auto* pk6 = (lim >= 6) ? fit.peaks[5] : nullptr;
                    const auto* pk8 = (lim >= 8) ? fit.peaks[7] : nullptr;
                    const auto* pk9 = (lim >= 9) ? fit.peaks[8] : nullptr;
                    const double pow24 = (pk2 ? pk2->amplitude * pk2->amplitude : 0.0) +
                                         (pk4 ? pk4->amplitude * pk4->amplitude : 0.0);
                    const bool bridgePicked89Pair = (!componentAlreadyRinging &&
                                                     pk3 && pk3->snr >= 2.80 &&
                                                     pk8 && pk8->snr >= 3.00 &&
                                                     pk9 && pk9->snr >= 3.00 &&
                                                     pow24 < powPOnly * 0.40);
                    if (bridgePicked89Pair) {
                        continue;
                    }
                    // Speaker-attenuated <66 Hz bass (e.g. soft EP G1 49 Hz): 2f (<115 Hz) is rolled off >=2.4x below 4f
                    // while 3f & 4f are phase-locked harmonics -- physically impossible for a {2*f0, 3*f0} two-key dyad!
                    const bool speakerCut2fUnder34 = (candHz < 66.0 && pk2 && pk3 && pk4 &&
                                                      pk2->snr >= 2.35 && pk3->snr >= 3.20 && pk4->snr >= 2.75 &&
                                                      pk4->amplitude >= pk2->amplitude * 2.4 &&
                                                      pk4->amplitude >= pk3->amplitude * 0.075 &&
                                                      std::abs(cents(pk4->hz * 0.25, pk3->hz / 3.0)) <= 16.0);
                    if (speakerCut2fUnder34) {
                        continue;
                    }
                    if (!componentAlreadyRinging &&
                        pk2 && pk2->snr >= 2.55 &&
                        pk3 && pk3->snr >= 2.55) {
                        const double f2Base = pk2->hz * 0.5;
                        const double c32 = cents(pk3->hz / 3.0, f2Base);
                        if (((pk4 && pk4->snr >= 2.40) || (pk6 && pk6->snr >= 2.65)) &&
                            c32 >= -1.75 && c32 <= 22.0) {
                            continue;
                        }
                        // Hollow Electric Piano (Rhodes / tine) sub-bass (<68 Hz): strong 2f+3f locked to single tine
                        // (c32 >= -1.15c excludes two-key 12-TET fifths at -1.955c) with 4f & 6f absent.
                        if (candHz < 68.0 && pk2->snr >= 2.90 && pk3->snr >= 2.90 &&
                            pk2->sharpness >= 0.44 && pk3->sharpness >= 0.44 &&
                            c32 >= -1.15 && c32 <= 18.0) {
                            continue;
                        }
                    }
                }
                return true;
            }
        }
        return false;
    }

    // Short-window evidence, independent of the slower NSDF / full-window
    // score. Never nominate a missing fundamental from this test. Require
    // several *observed* low orders before vetoing a louder integer overtone.
    static double resolvedLowLadder(const PeakFrame& pf) noexcept {
        for (const auto& root : pf.peaks) {
            if (root.hz > 1150.0) break;
            if (root.hz < 4.0 * pf.bin || root.snr < 3.25 ||
                (root.sharpness < 0.30 && root.snr < 8.0) ||
                root.amplitude < pf.strongest * 0.075) continue;
            int hits = 1;
            // Refit the spacing as each order arrives. Multiplying the
            // short-window 1f bin error by k loses valid 4f..7f peaks.
            double sumKF = root.hz, sumKK = 1.0;
            for (int k = 2; k <= 7; ++k) {
                const double expected = k * (sumKF / sumKK);
                const auto* pk = nearestPeak(pf, expected, std::max(0.90 * pf.bin, 0.009 * expected));
                if (pk && pk->snr >= 3.0 && (pk->sharpness >= 0.28 || pk->snr >= 8.0 ||
                    (pk->coherence >= 0.75 && pk->sharpness >= 0.20)) &&
                    pk->amplitude >= std::max(pf.strongest * 0.025, root.amplitude * 0.07)) {
                    sumKF += k * pk->hz;
                    sumKK += k * k;
                    if (++hits >= 5 || (hits == 4 && root.hz >= 880.0)) return sumKF / sumKK;
                } else if (k <= 3) break;
            }
        }
        return 0.0;
    }

    // A fading upper note can temporarily lend all its energy to a
    // subharmonic candidate. Demand independent lower-order evidence before
    // switching down while that same strong upper line is still present.
    static bool hasIndependentLowerNote(const PeakFrame& pf, double f0, const Peak& upper) noexcept {
        const auto order = static_cast<int>(std::lround(upper.hz / f0));
        if (order < 2) return true;
        int independent = 0;
        for (int k = 1; k <= 7; ++k) {
            if (k % order == 0) continue;
            const auto* p = nearestStiffPeak(pf, k * f0, k);
            if (!p || p->snr < 3.5 || p->sharpness < 0.38 ||
                p->amplitude < upper.amplitude * 0.08) continue;
            if (k == 1 && p->amplitude >= upper.amplitude * 0.62 && p->snr >= 5.0)
                return true;
            if (++independent >= 2) return true;
        }
        return false;
    }

    // Observe the dominant short-window line *before* SWIPE vetoes. The
    // previous frame can corroborate one marginal frame, never replace it.
    // Neither stored Hz nor this test alone can publish a note.
    double confirmTrebleLine(const PeakFrame& pf,
                             const PeakFrame& mainPf,
                             double upperHz,
                             double gate,
                             double passiveActiveHz = 0.0,
                             double legatoTargetHz = 0.0) noexcept {
        auto isPassivePriorPeak = [&](double pkHz, double candRefHz) noexcept -> bool {
            if (candRefHz > 0.0) {
                if (passiveActiveHz > 0.0 && legatoTargetHz > 0.0 &&
                    std::abs(cents(candRefHz, legatoTargetHz)) <= 48.0 &&
                    matchesPassiveNoteHarmonic(pkHz, candRefHz, passiveActiveHz, 4)) {
                    return true;
                }
                for (const auto& sl : suppressedLegato_) {
                    if (sl.hops > 0 && sl.hz > 0.0 &&
                        matchesPassiveNoteHarmonic(pkHz, candRefHz, sl.hz, 4)) {
                        return true;
                    }
                }
            } else {
                for (const auto& sl : suppressedLegato_) {
                    if (sl.hops > 0 && sl.hz > 0.0 &&
                        (std::abs(cents(pkHz, sl.hz)) <= 46.0 ||
                         (std::abs(cents(pkHz, sl.hz * 2.0)) <= 45.0 &&
                          pf.cleanAmpNearHz(pkHz) <= mainPf.cleanAmpNearHz(pkHz) * 1.15))) {
                        return true;
                    }
                }
            }
            return false;
        };

        const Peak* best = nullptr;
        const Peak* bestLegato = nullptr;
        const bool quietTopRoom = (pf.bgNoiseRatio < 0.24 && pf.rawHiFlatness < 0.66);
        for (const auto& p : pf.peaks) {
            const bool ultraPureTopOct =
                (p.hz >= 3200.0 && p.snr >= 5.2 && p.coherence >= 0.88 && p.sharpness >= 0.80) ||
                (quietTopRoom && p.hz >= 2800.0 && p.snr >= 5.0 && p.coherence >= 0.74 && p.sharpness >= 0.64);
            if (p.hz <= 1150.0 || p.hz > upperHz || (p.snr < 7.0 && !ultraPureTopOct) ||
                p.amplitude < gate * (ultraPureTopOct ? 0.42 : 0.50)) continue;
            if (isPassivePriorPeak(p.hz, 0.0)) continue;
            if (legatoTargetHz > 1150.0 && std::abs(cents(p.hz, legatoTargetHz)) <= 45.0) {
                if (!bestLegato || p.amplitude > bestLegato->amplitude) bestLegato = &p;
            }
            if (!best || p.amplitude > best->amplitude) best = &p;
        }
        if (bestLegato) best = bestLegato;

        double verified = 0.0;
        const bool bestUltraPureTop = (best &&
            ((best->hz >= 3200.0 && best->snr >= 5.2 && best->coherence >= 0.88 && best->sharpness >= 0.80) ||
             (quietTopRoom && best->hz >= 2800.0 && best->snr >= 5.0 && best->coherence >= 0.74 && best->sharpness >= 0.64)));
        double adjHiBandRms = pf.bandCleanRms(1150.0, upperHz);
        if (best) {
            double passivePowSq = 0.0;
            for (const auto& p : pf.peaks) {
                if (p.hz <= 1150.0 || p.hz > upperHz) continue;
                if (isPassivePriorPeak(p.hz, best->hz)) {
                    passivePowSq += 0.54 * p.amplitude * p.amplitude;
                }
            }
            if (passivePowSq > 0.0) {
                adjHiBandRms = std::sqrt(std::max(1e-12, adjHiBandRms * adjHiBandRms - passivePowSq));
            }
        }
        if (best && pf.rawHiFlatness < 0.68 && pf.bgNoiseRatio < 0.46 &&
            (best->amplitude >= 0.56 * adjHiBandRms ||
             ((best->snr >= 16.0 || bestUltraPureTop) && best->amplitude >= (bestUltraPureTop ? 0.68 : 0.78) * pf.bandCleanRms(
                 best->hz * 0.88, std::min(upperHz, best->hz * 1.12))))) {
            const double dcPrev = (prevLineHz_ > 0.0) ? std::abs(cents(best->hz, prevLineHz_)) : 999.0;
            const bool standardPair = (best->snr >= 9.0 && best->sharpness >= 0.46 &&
                (best->sharpness >= 0.62 || prevLineSharp_ >= 0.62 ||
                 (std::min(best->coherence, prevLineCoh_) >= 0.70 && dcPrev <= 8.0)) &&
                std::max(best->coherence, prevLineCoh_) >= 0.66);
            const bool topOctPurePair =
                (best->hz >= 3200.0 && dcPrev <= 6.0 &&
                 std::min(best->snr, prevLineSnr_) >= 5.2 &&
                 std::max(best->snr, prevLineSnr_) >= 8.5 &&
                 std::min(best->coherence, prevLineCoh_) >= 0.88 &&
                 std::min(best->sharpness, prevLineSharp_) >= 0.80) ||
                (quietTopRoom && best->hz >= 2800.0 && dcPrev <= 10.0 &&
                 std::min(best->snr, prevLineSnr_) >= 5.0 &&
                 std::max(best->snr, prevLineSnr_) >= 6.4 &&
                 std::min(best->coherence, prevLineCoh_) >= 0.72 &&
                 std::max(best->coherence, prevLineCoh_) >= 0.78 &&
                 std::min(best->sharpness, prevLineSharp_) >= 0.64);
            if (prevLineSeq_ + 1 == sequence_ && prevLineHz_ > 0.0 &&
                dcPrev <= 18.0 && (standardPair || topOctPurePair)) {
                verified = best->hz;
                for (const auto& p : pf.peaks) {
                    if (p.snr < 3.6 || p.sharpness < 0.40 ||
                        std::abs(cents(p.hz, best->hz)) <= 26.0) continue;
                    if (p.hz <= 1145.0 && isIsolatedWoodenActionKnock(pf, &mainPf, p.hz, best->hz)) continue;
                    const bool possibleRoot = p.hz >= best->hz / 6.2 &&
                        CausalPitchHmm::isUpperIntegerOvertone(best->hz, p.hz);
                    if (!possibleRoot && isPassivePriorPeak(p.hz, best->hz)) continue;
                    if (p.amplitude >= best->amplitude * (possibleRoot ? 0.20 : 0.80) &&
                        (possibleRoot || (p.hz >= 330.0 && p.snr >= best->snr * 0.25))) {
                        verified = 0.0;
                        break;
                    }
                }
                // Veto high-order string overtones (7f..26f) when the fine-bin main
                // spectrum resolves >=3 lower harmonics of that common fundamental,
                // even when 1f or a pluck-node partial is absent.
                if (verified > 0.0) {
                    for (int divM = 8; divM <= 25 && verified > 0.0; ++divM) {
                        if (best->hz / static_cast<double>(divM) < 55.0) break;
                        if (best->hz / static_cast<double>(divM) > 265.0) continue;
                        for (double bStiff : {0.0, 0.00009}) {
                            const double f0Est = best->hz /
                                (static_cast<double>(divM) * std::sqrt(1.0 + bStiff * static_cast<double>(divM * divM - 1)));
                            int mainHits = 0;
                            int mainLowHits = 0;
                            int shortHiHits = 0;
                            for (int m = 1; m < divM && m <= 19; ++m) {
                                const double fm = f0Est * static_cast<double>(m) *
                                    std::sqrt(1.0 + bStiff * static_cast<double>(m * m - 1));
                                const auto* pm = nearestPeak(mainPf, fm, std::max(mainPf.bin * 0.95, fm * 0.013));
                                if (pm && pm->snr >= 3.00 && pm->sharpness >= 0.38) {
                                    ++mainHits;
                                    if (m <= 7) ++mainLowHits;
                                }
                                if (fm >= 420.0 && std::abs(cents(fm, best->hz)) > 35.0) {
                                    const auto* ps = nearestPeak(pf, fm, std::max(pf.bin * 0.65, fm * 0.012));
                                    if (ps && ps->snr >= 4.20 && ps->sharpness >= 0.48) {
                                        ++shortHiHits;
                                    }
                                }
                            }
                            if ((mainHits >= 4 && mainLowHits >= 2) || shortHiHits >= 5) {
                                verified = 0.0;
                                break;
                            }
                        }
                    }
                }
            }
            prevLineSeq_ = sequence_;
            prevLineHz_ = best->hz;
            prevLineSnr_ = best->snr;
            prevLineCoh_ = best->coherence;
            prevLineSharp_ = best->sharpness;
        }
        return verified;
    }

    // Evaluates all plausible fundamental hypotheses using SWIPE' prime-weighted peak-minus-valley scoring
    void evaluateSwipeCandidates(const NsdfResult& nsdf,
                                 const PeakFrame& peaks,
                                 double lowerHz,
                                 double upperHz,
                                 double baseGate,
                                 bool onsetActive,
                                 std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1>& outStates,
                                 double confirmedLineHz = 0.0,
                                 double liveOctaveUpHz = 0.0,
                                 double legatoTargetHz = 0.0) const {
        for (auto& s : outStates) s = SwipeCandidate{};
        if (peaks.spectralRms <= 1e-9) return;

        // 1. Collect deduplicated fundamental hypotheses (zero heap allocations):
        //    Push direct spectral peaks & shortest-lag NSDF maxima FIRST before subharmonic divisions
        //    so high-frequency tones (e.g. C7 where NSDF has 70+ multiple-period lobes) are never crowded out!
        std::array<double, 96> rawPool{};
        std::size_t rawCnt = 0;
        const double mergeRatio = std::exp2(22.0 / 1200.0);
        auto pushCand = [&](double f, bool measured = false) {
            if (f < lowerHz || f > upperHz || !std::isfinite(f) || rawCnt >= rawPool.size()) return;
            const double lo = f / mergeRatio, hi = f * mergeRatio;
            for (std::size_t i = 0; i < rawCnt; ++i) {
                if (rawPool[i] >= lo && rawPool[i] <= hi) {
                    // A guide can be inside the 22c de-dup radius yet outside
                    // fitAt's much narrower 1f tolerance. Keep the actual line.
                    if (measured && f >= 880.0 && !nearestStiffPeak(peaks, rawPool[i], 1.0))
                        rawPool[i] = f;
                    return;
                }
            }
            rawPool[rawCnt++] = f;
        };

        if (hmm_.isVoiced()) {
            if (lockIn_.isActive() && lockIn_.maxConfidence() >= 0.45) pushCand(lockIn_.carrierF0());
            pushCand(hmm_.activeHz_);
        }
        if (config_.lockedTargetHz > 0.0) pushCand(config_.lockedTargetHz);

        std::array<Peak, 12> topPeaks{};
        const auto topEnd = std::partial_sort_copy(
            peaks.peaks.begin(), peaks.peaks.end(),
            topPeaks.begin(), topPeaks.end(),
            [](const Peak& a, const Peak& b) { return a.snr > b.snr; });

        // 1a. Direct high-SNR spectral peaks (d == 1) + McLeod primary NSDF period
        if (nsdf.valid && nsdf.clarity >= 0.28) {
            pushCand(nsdf.hz);
        }
        for (auto it = topPeaks.begin(); it != topEnd; ++it) {
            if (it->snr < 2.45) break;
            pushCand(it->hz, true);
        }
        if (upperHz > 1150.0) {
            double midHi1Hz = 0.0, midHi1Snr = 0.0;
            double midHi2Hz = 0.0, midHi2Snr = 0.0;
            double ultHi1Hz = 0.0, ultHi1Snr = 0.0;
            double ultHi2Hz = 0.0, ultHi2Snr = 0.0;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz <= 1150.0 || pk.hz > upperHz) continue;
                if (pk.snr < 2.55 || pk.sharpness < 0.46) continue;
                if (pk.hz < 2850.0) {
                    if (pk.snr > midHi1Snr) {
                        midHi2Snr = midHi1Snr; midHi2Hz = midHi1Hz;
                        midHi1Snr = pk.snr;    midHi1Hz = pk.hz;
                    } else if (pk.snr > midHi2Snr) {
                        midHi2Snr = pk.snr;    midHi2Hz = pk.hz;
                    }
                } else {
                    if (pk.snr > ultHi1Snr) {
                        ultHi2Snr = ultHi1Snr; ultHi2Hz = ultHi1Hz;
                        ultHi1Snr = pk.snr;    ultHi1Hz = pk.hz;
                    } else if (pk.snr > ultHi2Snr) {
                        ultHi2Snr = pk.snr;    ultHi2Hz = pk.hz;
                    }
                }
            }
            if (midHi1Hz > 0.0) pushCand(midHi1Hz, true);
            if (midHi2Hz > 0.0) pushCand(midHi2Hz, true);
            if (ultHi1Hz > 0.0) pushCand(ultHi1Hz, true);
            if (ultHi2Hz > 0.0) pushCand(ultHi2Hz, true);
        }

        // 1b. First 12 shortest-lag (highest-Hz) NSDF maxima + Top-12 highest-clarity long-lag NSDF maxima
        //     (ensures C0/B0 T0 lags beyond 16th overtone ripple are NEVER truncated!)
        std::size_t nsdfPushed = 0;
        for (const auto& km : nsdf.maxima) {
            if (km.clarity < 0.28) continue;
            pushCand(km.hz);
            if (++nsdfPushed >= 12) break;
        }
        if (nsdf.maxima.size() > 12) {
            std::array<NsdfKeyMax, 14> bestLobes{};
            const auto lobeEnd = std::partial_sort_copy(
                nsdf.maxima.begin(), nsdf.maxima.end(),
                bestLobes.begin(), bestLobes.end(),
                [](const NsdfKeyMax& a, const NsdfKeyMax& b) { return a.clarity > b.clarity; });
            for (auto it = bestLobes.begin(); it != lobeEnd; ++it) {
                if (it->clarity < 0.28) break;
                pushCand(it->hz);
            }
        }

        // 1c. Pairwise Harmonic Difference-Frequency Comb (Delta f = f_{j} - f_{i}):
        //     Directly recovers missing-1f..5f sub-bass fundamentals (C0 16.35 Hz, B0 30.87 Hz, 6E2 82.41 Hz)
        //     from upper overtone spacing (e.g. C0 6f..15f = 98.1, 114.5, 130.8, 147.2 Hz -> Delta f = 16.35 Hz!)
        //     without blind 1/5..1/12 single-peak divisions that would spawn room/chimera ghosts.
        if (lowerHz < 165.0 && peaks.peaks.size() >= 3) {
            std::array<Peak, 28> lowTonal{};
            std::size_t ltCnt = 0;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz > 1750.0) break;
                if (pk.hz >= std::max(30.0, lowerHz * 0.95) && pk.snr >= 2.38 && pk.sharpness >= 0.38) {
                    lowTonal[ltCnt++] = pk;
                    if (ltCnt >= lowTonal.size()) break;
                }
            }
            if (ltCnt >= 3) {
                for (std::size_t i = 0; i + 1 < ltCnt; ++i) {
                    for (std::size_t j = i + 1; j <= std::min<std::size_t>(ltCnt - 1, i + 3); ++j) {
                        const double rawDiff = lowTonal[j].hz - lowTonal[i].hz;
                        for (int divStep : {1, 2}) {
                            const double df = rawDiff / static_cast<double>(divStep);
                            if (df < lowerHz * 0.96 || df > std::min(upperHz, 165.0)) continue;
                            std::array<double, 16> implied{};
                            std::size_t impCnt = 0;
                            int g = 0;
                            for (std::size_t m = 0; m < ltCnt && impCnt < implied.size(); ++m) {
                                const int ord = static_cast<int>(std::lround(lowTonal[m].hz / df));
                                if (ord < 1 || ord > static_cast<int>(maxHarmonics)) continue;
                                const double expected = df * static_cast<double>(ord);
                                if (std::abs(lowTonal[m].hz - expected) <= std::max(peaks.bin * 0.65, expected * 0.028)) {
                                    implied[impCnt++] = lowTonal[m].hz / static_cast<double>(ord);
                                    g = (g == 0) ? ord : std::gcd(g, ord);
                                }
                            }
                            if (impCnt >= 3 && g == 1) {
                                std::nth_element(implied.begin(),
                                                 implied.begin() + static_cast<std::ptrdiff_t>(impCnt / 2),
                                                 implied.begin() + static_cast<std::ptrdiff_t>(impCnt));
                                pushCand(implied[impCnt / 2]);
                            }
                        }
                    }
                }
            }
        }

        // 1d. Sub-harmonic divisions d in {2, 3, 4} for direct low-order partials
        nsdfPushed = 0;
        for (const auto& km : nsdf.maxima) {
            if (km.clarity < 0.28) continue;
            for (int d : {2, 3, 4}) {
                pushCand(km.hz / static_cast<double>(d));
            }
            if (++nsdfPushed >= 14) break;
        }
        for (auto it = topPeaks.begin(); it != topEnd; ++it) {
            if (it->snr < 2.45) break;
            for (int d : {2, 3, 4}) {
                pushCand(it->hz / static_cast<double>(d));
            }
        }

        const bool strongMode = (config_.noiseSuppression == NoiseSuppression::strong);
        const bool isMic = (config_.inputProfile == InputProfile::mic);
        const double prevHz = (hmm_.isVoiced() && lockIn_.isActive() && lockIn_.maxConfidence() >= 0.46)
            ? lockIn_.carrierF0()
            : (hmm_.isVoiced() ? hmm_.activeHz_ : 0.0);
        const double lingerOldHz = (hmm_.prevNoteHops_ > 0) ? hmm_.prevNoteHz_ : 0.0;
        auto matchesLingeringNoteHarmonic = [&](double fTest, double candHz, bool candIsActiveCont,
                                                double subPkAmp = 0.0, double cand1fAmp = 0.0, int candUpperHarms = 1) noexcept -> bool {
            // Never exempt the old string we just switched away from (prevents onset ping-pong bounce-back!)
            if (lingerOldHz > 0.0 && std::abs(cents(candHz, lingerOldHz)) <= 65.0) {
                return false;
            }
            if (onsetActive && !candIsActiveCont && prevHz > 0.0 && std::abs(cents(candHz, prevHz)) > 65.0) {
                if (candHz > 1150.0 && candUpperHarms == 0 &&
                    CausalPitchHmm::isUpperIntegerOvertone(candHz, prevHz) &&
                    cand1fAmp > 0.0 && subPkAmp >= cand1fAmp * 0.10) {
                    return false;
                }
                const double r = std::round(fTest / prevHz);
                if (r >= 1.0 && r <= 12.0 && std::abs(cents(fTest, prevHz * r)) <= 42.0) return true;
            }
            if (candIsActiveCont && lingerOldHz > 0.0 && std::abs(cents(candHz, lingerOldHz)) > 65.0) {
                const double r = std::round(fTest / lingerOldHz);
                if (r >= 1.0 && r <= 12.0 && std::abs(cents(fTest, lingerOldHz * r)) <= 42.0) return true;
            }
            return false;
        };
        const double fullNormDenom = std::max(1e-9, peaks.spectralRms * 1.41421356);
        const double musNormDenom = (peaks.musicalRms > 1e-8)
            ? std::max(1e-9, peaks.musicalRms * 1.41421356)
            : fullNormDenom;

        // Pre-identify dominant isolated >1150 Hz treble sinusoid (if any) to veto 1/5..1/68 NSDF subharmonic chimeras
        // (f_treble / M landing in the bass/midrange for M = 5..68, e.g. E6 / 13 -> G#2) even over loud <360 Hz keybed thuds!
        double isoTrebleHz = 0.0;
        double isoTrebleAmp = 0.0;
        int isoMidOvertones = 0;
        if (isMic && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0) {
            double bestTrScore = 0.0;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz <= 1150.0 || pk.hz > upperHz) continue;
                if (pk.snr >= 3.85 && pk.sharpness >= 0.58 && (pk.coherence >= 0.52 || (onsetActive && pk.snr >= 5.2))) {
                    const double sc = pk.snr * (0.4 + 0.6 * pk.sharpness);
                    if (sc > bestTrScore) {
                        bestTrScore = sc;
                        isoTrebleHz = pk.hz;
                        isoTrebleAmp = pk.amplitude;
                    }
                }
            }
            if (isoTrebleHz > 1150.0) {
                const double midCeil = std::min(1100.0, isoTrebleHz * 0.86);
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < 360.0) continue;
                    if (pk.hz > midCeil) break;
                    if (pk.snr >= 3.00 && pk.sharpness >= 0.45 && pk.amplitude >= isoTrebleAmp * 0.055) {
                        ++isoMidOvertones;
                    }
                }
            }
        }

        double pureUpperNoteHz = 0.0;
        double pureUpperNoteAmp = 0.0;
        if (isMic && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0) {
            double bestPureSc = 0.0;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < 740.0 || pk.hz > upperHz) continue;
                const bool qualPureHi = (pk.snr >= 5.20 && pk.sharpness >= 0.54 &&
                                         (pk.coherence >= 0.48 || (onsetActive && pk.snr >= 6.80))) ||
                                        (pk.hz >= 1150.0 && pk.snr >= 3.85 && pk.sharpness >= 0.58 && pk.coherence >= 0.55);
                if (!qualPureHi ||
                    pk.amplitude < std::max(baseGate * 0.40, peaks.musicalStrongest * 0.08)) {
                    continue;
                }
                bool hasLowerSubRoot = false;
                for (int divK : {2, 3, 4, 5}) {
                    const double subF = pk.hz / static_cast<double>(divK);
                    if (subF < 185.0) continue;
                    const auto* subPk = nearestPeak(peaks, subF, std::max(peaks.bin * 1.25, subF * 0.024));
                    if (subPk && subPk->snr >= 3.20 && subPk->sharpness >= 0.42 &&
                        subPk->amplitude >= pk.amplitude * 0.12 &&
                        !(pk.hz >= 1850.0 && subPk->hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, subPk->hz, pk.hz))) {
                        hasLowerSubRoot = true;
                        break;
                    }
                }
                if (hasLowerSubRoot) continue;
                const double pSc = pk.amplitude * std::min(24.0, pk.snr);
                if (pSc > bestPureSc) {
                    bestPureSc = pSc;
                    pureUpperNoteHz = pk.hz;
                    pureUpperNoteAmp = pk.amplitude;
                }
            }
        }

        double highBandStrongest950 = 0.0;
        if (isMic && upperHz > 1150.0) {
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < 950.0) continue;
                if (pk.hz > upperHz) break;
                if (pk.snr >= 2.60) highBandStrongest950 = std::max(highBandStrongest950, pk.amplitude);
            }
        }

        double bestMultiHarmLowScore = 0.0;
        // 2. Score every hypothesis uniformly with SWIPE' prime-comb minus inter-harmonic valley kernel
        for (std::size_t idx = 0; idx < rawCnt; ++idx) {
            const double seedF = rawPool[idx];
            const std::size_t fitCount = (seedF < 165.0) ? maxHarmonics : 12;
            const Fit initialFit = fitAt(seedF, peaks, fitCount);

            const bool has1fSeed = (initialFit.peaks[0] && initialFit.peaks[0]->snr >= 2.35);
            const bool pllBackedCont = (hmm_.isVoiced() && hmm_.voicedHops_ >= 4 && !onsetActive &&
                                        prevHz > 0.0 && std::abs(cents(seedF, prevHz)) <= 62.0 &&
                                        lockIn_.isActive() && lockIn_.maxConfidence() >= 0.46 &&
                                        !lockIn_.hasPartialSurge() &&
                                        ((initialFit.peaks[1] && initialFit.peaks[1]->snr >= 2.35) ||
                                         (initialFit.peaks[2] && initialFit.peaks[2]->snr >= 2.35) ||
                                         (initialFit.peaks[3] && initialFit.peaks[3]->snr >= 2.35)));
            if (!has1fSeed && !hasUnitHarmonicGcd(initialFit.evidence) && !pllBackedCont) {
                continue;
            }

            const double lagClarSeed = nsdf_.clarityNearHz(nsdf, seedF, 48.0);
            double refinedHz = seedF;
            if (initialFit.snrCount >= 1 || has1fSeed) {
                const bool sameAsTracked = (prevHz > 0.0 && std::abs(cents(seedF, prevHz)) <= 62.0);
                const double useAlphaB = (sameAsTracked && fletcher_.seeded) ? fletcher_.alphaB : -1.0;
                const double oldAdjRef = (prevHz > 0.0 && (!sameAsTracked || onsetActive))
                    ? prevHz
                    : ((lingerOldHz > 0.0) ? lingerOldHz : ((hmm_.releaseAnchorHops_ > 44u) ? hmm_.releaseAnchorHz_ : 0.0));
                Fit estFit = initialFit;
                bool strippedOverlap1f = false;
                const bool isVerifiedBassWholetone = (legatoTargetHz >= 91.0 && seedF >= 91.0 &&
                    std::abs(cents(seedF, legatoTargetHz)) <= 48.0);
                if ((!sameAsTracked || onsetActive || isVerifiedBassWholetone) &&
                    (seedF >= 95.0 || isVerifiedBassWholetone) && oldAdjRef > 0.0) {
                    const double adjSepC = std::abs(cents(seedF, oldAdjRef));
                    const double adjSepHz = std::abs(seedF - oldAdjRef);
                    const double minCleanSepHz = std::max(22.5, peaks.bin * 3.8);
                    if (((adjSepC > 36.0 && adjSepC <= 145.0 && seedF >= 95.0) ||
                         (adjSepC >= 165.0 && adjSepC <= 235.0 && (seedF >= 120.0 || isVerifiedBassWholetone))) &&
                        adjSepHz < minCleanSepHz) {
                        Fit wideUpperFit = estFit;
                        int cleanUpperCnt = 0;
                        for (std::size_t hk = 1; hk < std::min<std::size_t>(8, fitCount); ++hk) {
                            const double ord = static_cast<double>(hk + 1);
                            if (ord * adjSepHz < minCleanSepHz) continue;
                            const Peak* pkU = wideUpperFit.peaks[hk];
                            if (!pkU) {
                                const double expHk = seedF * ord;
                                if (expHk < upperHz) {
                                    // 1f mainlobe pull can bias seedF by up to 28c toward oldAdjRef; search 44c (0.026)
                                    // strictly on the non-oldAdjRef side so separated 2f..8f of the new semitone are recovered!
                                    const auto* candPk = nearestPeak(peaks, expHk, std::max(peaks.bin * 1.1, expHk * 0.026));
                                    if (candPk && std::abs(cents(candPk->hz / ord, oldAdjRef)) >= 72.0) {
                                        pkU = candPk;
                                        wideUpperFit.peaks[hk] = candPk;
                                    }
                                }
                            }
                            if (pkU && pkU->snr >= 2.75 && pkU->sharpness >= 0.36) {
                                ++cleanUpperCnt;
                                if (pkU->snr >= 3.80 && pkU->sharpness >= 0.46) ++cleanUpperCnt;
                            }
                        }
                        if (cleanUpperCnt >= 2) {
                            estFit = wideUpperFit;
                            strippedOverlap1f = true;
                            for (std::size_t hk = 0; hk < fitCount; ++hk) {
                                if (static_cast<double>(hk + 1) * adjSepHz < minCleanSepHz) {
                                    estFit.peaks[hk] = nullptr;
                                }
                            }
                        }
                    }
                }
                const double effEstAlphaB = strippedOverlap1f ? 0.0 : useAlphaB;
                const double phaseEst = estimateHz(estFit, nullptr, effEstAlphaB);
                if (std::abs(cents(phaseEst, seedF)) <= 42.0) {
                    const double binsPerHarm = seedF / std::max(1e-6, peaks.bin);
                    const bool dom1f = (initialFit.peaks[0] && initialFit.peaks[0]->amplitude >= peaks.strongest * 0.48);
                    if (dom1f && seedF < 98.0 && sustainHops_ < 16 && lagClarSeed >= 0.76 && binsPerHarm < 15.0) {
                        double nsdfHz = seedF;
                        for (const auto& km : nsdf.maxima) {
                            if (std::abs(cents(km.hz, seedF)) <= 40.0) { nsdfHz = km.hz; break; }
                        }
                        const double fillW = std::clamp((static_cast<double>(sustainHops_) - 8.0) / 8.0, 0.0, 1.0);
                        refinedHz = nsdfHz * std::exp2((cents(phaseEst, nsdfHz) * fillW) / 1200.0);
                    } else {
                        refinedHz = phaseEst;
                    }
                }
            }
            if (refinedHz < lowerHz || refinedHz > upperHz) continue;

            double targetHz = 0.0;
            int matchedStr = -1;
            if (!resolveMonoTarget(refinedHz, targetHz, matchedStr)) continue;

            const Fit fit = fitAt(refinedHz, peaks, fitCount);
            const bool matchesLiveLegatoTarget = (legatoTargetHz > 0.0 &&
                std::abs(cents(refinedHz, legatoTargetHz)) <= 48.0);
            const bool candHasReal1fForOverlap = (fit.peaks[0] != nullptr &&
                fit.peaks[0]->snr >= 3.05 && fit.peaks[0]->amplitude >= baseGate * 0.26);
            const bool contForOverlap = (prevHz > 0.0 && std::abs(cents(refinedHz, prevHz)) <= 62.0);
            auto isExemptPassiveOverlapPeak = [&](double pkHz) noexcept -> bool {
                if (!candHasReal1fForOverlap) return false;
                if (matchesLiveLegatoTarget && prevHz > 0.0 &&
                    matchesPassiveNoteHarmonic(pkHz, refinedHz, prevHz, 8)) {
                    return true;
                }
                if (contForOverlap || matchesLiveLegatoTarget) {
                    if (lingerOldHz > 0.0 && matchesPassiveNoteHarmonic(pkHz, refinedHz, lingerOldHz, 8)) {
                        return true;
                    }
                    for (const auto& sl : suppressedLegato_) {
                        if (sl.hops > 0 && sl.hz > 0.0 &&
                            matchesPassiveNoteHarmonic(pkHz, refinedHz, sl.hz, 8)) {
                            return true;
                        }
                    }
                }
                return false;
            };
            double exemptHiTrebleBandSq = 0.0;
            double exemptHi815BandSq = 0.0;
            double exemptAbove1150Sq = 0.0;
            if (isMic && refinedHz >= 1850.0 && candHasReal1fForOverlap) {
                const double lo750k = std::max(750.0, refinedHz * 0.65);
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < lo750k) continue;
                    if (pk.hz > 1145.0) break;
                    if (isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz)) {
                        exemptHiTrebleBandSq += 0.56 * pk.amplitude * pk.amplitude;
                    }
                }
            }
            if (isMic && refinedHz >= 880.0 && candHasReal1fForOverlap &&
                (matchesLiveLegatoTarget || contForOverlap)) {
                const double lo750 = std::max(750.0, refinedHz * 0.65);
                const double lo580 = std::max(580.0, refinedHz * 0.65);
                const double loAbv = std::max(1150.0, refinedHz * 1.18);
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < lo580) continue;
                    if (pk.hz > upperHz) break;
                    if (isExemptPassiveOverlapPeak(pk.hz)) {
                        const double pSq = 0.56 * pk.amplitude * pk.amplitude;
                        exemptHi815BandSq += pSq;
                        if (pk.hz >= lo750) exemptHiTrebleBandSq += pSq;
                        if (pk.hz >= loAbv) exemptAbove1150Sq += pSq;
                    }
                }
            }
            const bool useMusicalBandRef = (isMic && refinedHz >= 65.0 && peaks.musicalStrongest > 1e-8);
            const double effStrongest = useMusicalBandRef ? peaks.musicalStrongest : peaks.strongest;
            const double effSpecRms = useMusicalBandRef ? std::max(1e-9, peaks.musicalRms) : peaks.spectralRms;
            const std::size_t maxK = (refinedHz < 165.0) ? std::min<std::size_t>(18, fitCount) : 10;
            const bool isHighTrebleMic = (useMusicalBandRef && refinedHz > 1150.0);
            const double bandLowHz = isHighTrebleMic ? std::max(1080.0, refinedHz * 0.82) : (useMusicalBandRef ? 65.0 : 14.0);
            const double bandHighHz = std::min(upperHz, refinedHz * (static_cast<double>(maxK) + 0.8));
            const double localCompHighHz = std::min(upperHz, refinedHz * 1.22);
            double maxOtherHiPeakAmp = 0.0;
            double hiDiscretePeakSq = 0.0;
            if (isHighTrebleMic) {
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < bandLowHz) continue;
                    if (pk.hz > bandHighHz) break;
                    if (isExemptPassiveOverlapPeak(pk.hz)) continue;
                    if (pk.snr >= 2.35 && pk.sharpness >= 0.38) {
                        if (pk.hz <= localCompHighHz || std::abs(cents(pk.hz, refinedHz * 2.0)) <= 55.0) {
                            hiDiscretePeakSq += 0.5 * pk.amplitude * pk.amplitude;
                        }
                        if (pk.hz <= localCompHighHz &&
                            std::abs(cents(pk.hz, refinedHz)) > 48.0 &&
                            std::abs(cents(pk.hz, refinedHz * 2.0)) > 55.0 &&
                            pk.snr >= 2.75 && pk.sharpness >= 0.46) {
                            maxOtherHiPeakAmp = std::max(maxOtherHiPeakAmp, pk.amplitude);
                        }
                    }
                }
            }
            const double gapFloor950 = (refinedHz < 1650.0) ? (highBandStrongest950 * 0.28) : 0.0;
            const double bandDenom = isHighTrebleMic
                ? std::max({1e-9, std::sqrt(hiDiscretePeakSq) * 1.41421356, gapFloor950,
                            baseGate * (strongMode ? ((refinedHz >= 2020.0) ? 0.38 : 0.54) : 0.36)})
                : std::max(1e-9, peaks.bandCleanRms(bandLowHz, bandHighHz) * 1.41421356);
            const double globalDenom = useMusicalBandRef ? musNormDenom : fullNormDenom;
            // Band-matched SWIPE' kernel normalization: prevents 1.7-2.2 kHz (21f+) bridge-pick spikes from starving 6E2,
            // and prevents 70-320 Hz mechanical piano keybed thuds (+30 dB) & broadband hammer clicks from starving D6..C8!
            const double normDenom = std::max(bandDenom, globalDenom * (isHighTrebleMic ? (strongMode ? ((refinedHz >= 2020.0) ? 0.0014 : 0.0026) : 0.0012) : 0.25));
            auto swipeRatio = [&](double a) noexcept -> double {
                if (a <= 0.0) return 0.0;
                return std::pow(a / normDenom, 0.74);
            };

            // Candidate's own 1f..10f band reference (floored gently at 4.2% of effStrongest):
            double candBandStrongest = std::max(baseGate * 1.20, effStrongest * 0.042);
            double fitMax1 = 0.0;
            double fitMax2 = 0.0;
            for (std::size_t i = 0; i < std::min<std::size_t>(10, fitCount); ++i) {
                if (fit.peaks[i] && fit.peaks[i]->snr >= 2.35) {
                    const double a = fit.peaks[i]->amplitude;
                    candBandStrongest = std::max(candBandStrongest, a);
                    if (fit.peaks[i]->snr >= 2.45) {
                        if (a > fitMax1) {
                            fitMax2 = fitMax1;
                            fitMax1 = a;
                        } else if (a > fitMax2) {
                            fitMax2 = a;
                        }
                    }
                }
            }
            // Prevent a single cabinet-resonant overtone (e.g. G1 3f = 147 Hz on <115 Hz small speakers)
            // from starving 2f & 5f..8f presence/upperHarmCnt when 4f and sibling harmonics have high SNR:
            double harmCountRef = candBandStrongest;
            if (isMic && refinedHz >= 26.0 && refinedHz < 53.0 && peaks.bgNoiseRatio < 0.24 &&
                fit.peaks[2] && fit.peaks[2]->snr >= 4.50 &&
                fitMax2 > 0.0 && fitMax1 > fitMax2 * 2.4) {
                harmCountRef = std::max({baseGate * 1.20, fitMax1 * 0.14, std::min(fitMax1, fitMax2 * 1.85)});
            }

            const double lagClarity = std::max(lagClarSeed, nsdf_.clarityNearHz(nsdf, refinedHz, 48.0));
            const double periodRet = (refinedHz <= 1150.0) ? nsdf_.retentionNearHz(nsdf, refinedHz, 52.0) : 0.96;

            const double harmRms = harmonicPowerRms(fit, std::min<std::size_t>(16, fitCount));
            const double rawPurity = harmRms / std::max(1e-9, peaks.rawSpectralRms);
            const double cleanPurity = harmRms / std::max(1e-9, effSpecRms);

            int tonalHarmCnt = 0;
            int glideHarmCnt = 0;
            int upperHarmCnt = 0;
            int lowUpperHarmCnt = 0;
            int low1to4HarmCnt = 0;
            int oddLowUpperCnt = 0;
            int primeHits = 0;
            int coprime6Hits = 0;  // Harmonics k >= 5 coprime to both 2 and 3 ({5, 7, 11, 13, 17, 19})
            int consecutiveSteps = 0;
            int curRun = 0;
            int maxConsecutiveRun = 0;
            bool prevPresent = false;
            double sharpWSum = 0.0, sharpWTot = 0.0;
            double fisherSum = 0.0;
            std::array<bool, maxHarmonics> harmPresent{};

            for (std::size_t i = 0; i < fitCount; ++i) {
                const int k = static_cast<int>(i + 1);
                const auto* pk = fit.peaks[i];
                const bool present = (pk && pk->snr >= 2.40 && pk->amplitude >= harmCountRef * 0.022 && pk->sharpness >= 0.36);
                harmPresent[i] = present;
                if (present) {
                    curRun = prevPresent ? (curRun + 1) : 1;
                    maxConsecutiveRun = std::max(maxConsecutiveRun, curRun);
                    if (prevPresent) ++consecutiveSteps;
                } else {
                    curRun = 0;
                }
                prevPresent = present;
                if (!present) continue;

                const double exW = std::clamp(pk->snr - 1.8, 0.0, 28.0);
                const double w = exW / std::sqrt(static_cast<double>(k));
                sharpWSum += pk->sharpness * w;
                sharpWTot += w;
                const double minUhSnr = (!strongMode && refinedHz < 74.8) ? 2.45 : 2.60;
                const double minUhAmp = (!strongMode && refinedHz < 74.8) ? 0.032 : 0.038;
                if (k <= 4 && pk->snr >= 2.45 && pk->sharpness >= 0.38 && pk->amplitude >= harmCountRef * 0.028) {
                    ++low1to4HarmCnt;
                }
                if (k >= 2 && pk->snr >= minUhSnr && pk->amplitude >= harmCountRef * minUhAmp) {
                    ++upperHarmCnt;
                    if (k <= 5) {
                        ++lowUpperHarmCnt;
                        if ((k % 2) == 1) ++oddLowUpperCnt;
                    }
                }
                if (k >= 5 && (k % 2) != 0 && (k % 3) != 0 && pk->snr >= 2.52 && pk->sharpness >= 0.39) {
                    ++coprime6Hits;
                }
                if (pk->snr >= 2.58 && pk->sharpness >= 0.43 && pk->coherence >= 0.45) {
                    ++tonalHarmCnt;
                    if (k <= 13 && isPrimeOrUnitHarmonic(k)) ++primeHits;
                } else if (onsetActive && pk->snr >= 2.62 && pk->sharpness >= 0.36 && pk->coherence >= 0.20) {
                    ++glideHarmCnt;
                    if (k <= 13 && isPrimeOrUnitHarmonic(k)) ++primeHits;
                }
                if (pk->snr > 2.0) {
                    const double ex = std::clamp(pk->snr - 2.0, 0.0, 30.0);
                    const double effCoh = onsetActive ? std::max(0.55, pk->coherence) : pk->coherence;
                    const double cq = effCoh * (0.35 + 0.65 * pk->sharpness);
                    fisherSum += (ex * ex * cq * cq) / std::sqrt(static_cast<double>(k));
                }
            }

            if (onsetActive && upperHarmCnt >= 2 && hasUnitHarmonicGcd(fit.evidence)) {
                tonalHarmCnt += glideHarmCnt;
            }

            // Unified Broadband Consecutive Harmonic Ladder (applies seamlessly from C0 16.35 Hz through E2/A2/D3!):
            // - Strict sub-68 Hz ladder requires >=2 coprime (6n+-1) hits for >=4 run (or >=1 for >=5 run) to block room hum/dyads.
            // - Broadband >=68 Hz ladder accepts >=4 consecutive harmonics (with coprime hit or 2f..5f support) OR
            //   >=3 consecutive steps + >=2 prime hits + NSDF/multi-harmonic agreement (e.g. bright 6E2 2f,3f + 6f,7f,8f,9f!).
            const bool hasSubBassLadder =
                ((maxConsecutiveRun >= 4 && coprime6Hits >= 2) ||
                 (maxConsecutiveRun >= 5 && coprime6Hits >= 1)) &&
                hasUnitHarmonicGcd(fit.evidence);
            const bool hasBroadbandLadder = hasSubBassLadder ||
                (refinedHz >= 68.0 && hasUnitHarmonicGcd(fit.evidence) &&
                 ((maxConsecutiveRun >= 4 && (coprime6Hits >= 1 || lowUpperHarmCnt >= 2)) ||
                  (maxConsecutiveRun >= 3 && coprime6Hits >= 1 && upperHarmCnt >= 3) ||
                  (consecutiveSteps >= 3 && primeHits >= 2 && upperHarmCnt >= 4) ||
                  (coprime6Hits >= 1 && upperHarmCnt >= 4 && lagClarity >= 0.58) ||
                  (consecutiveSteps >= 1 && upperHarmCnt >= 3 && lagClarity >= 0.64)));

            // Parseval Subharmonic Power-Concentration Invariant:
            // Rejects passive sympathetic open-string ghosts (e.g. -28 dB 6E2 under 1E4 pluck where upper non-multiples == 0)
            // while NEVER killing a real bright string (e.g. 6E2 where 3f+9f resonate strongly alongside high-SNR 2f, 7f, 8f)!
            bool dominatedByUpperFundamental = false;
            double pow1to4 = 0.0;
            double pow2to5 = 0.0;
            double pow2to8 = 0.0;
            double maxSingle9to16Pow = 0.0;
            double powAll = 0.0;
            int mid2to6TonalCnt = 0;
            for (std::size_t i = 0; i < fitCount; ++i) {
                if (const auto* pk = fit.peaks[i]; pk && pk->snr >= 2.20) {
                    const double p2 = pk->amplitude * pk->amplitude;
                    powAll += p2;
                    if (i < 4) pow1to4 += p2;
                    if (i >= 1 && i < 5) pow2to5 += p2;
                    if (i >= 1 && i < 8) pow2to8 += p2;
                    if (i >= 8) maxSingle9to16Pow = std::max(maxSingle9to16Pow, p2);
                    if (i >= 1 && i < 7 && pk->snr >= 2.60 && pk->sharpness >= 0.38 &&
                        pk->amplitude >= candBandStrongest * 0.038) {
                        ++mid2to6TonalCnt;
                    }
                }
            }
            const double meanSharpness = (sharpWTot > 0.0) ? (sharpWSum / sharpWTot) : 0.0;
            const double p0Sharp = fit.peaks[0] ? fit.peaks[0]->sharpness : 0.0;
            const bool matchesLiveOctaveUp = (liveOctaveUpHz > 0.0 &&
                std::abs(cents(refinedHz, liveOctaveUpHz)) <= 45.0);
            const bool dyingHalfOfOctaveUp = (liveOctaveUpHz > 0.0 &&
                std::abs(cents(refinedHz, liveOctaveUpHz * 0.5)) <= 45.0);
            if (dyingHalfOfOctaveUp) continue;
            const bool confirmedLine = (confirmedLineHz > 0.0 && fit.peaks[0] &&
                fit.peaks[0]->hz == confirmedLineHz && std::abs(cents(refinedHz, confirmedLineHz)) <= 12.0) ||
                (matchesLiveOctaveUp && fit.peaks[0] && fit.peaks[0]->snr >= 5.0);
            const bool isActiveContinuation = (!dyingHalfOfOctaveUp && prevHz > 0.0 &&
                std::abs(cents(refinedHz, prevHz)) <= 62.0);

            if (!isActiveContinuation || onsetActive) {
                // Single high-order harmonic (9f..16f) monopoly check: rejects 1/9..1/16 subharmonic locks onto an upper-register tone
                // (>=65% of comb power concentrated in one 9f..16f partial with <18% across 2f..8f, unlike real A0..E3 bass strings!):
                // A bright isolated high partial is not a monopoly if a real
                // 1f and a resolved, consecutive low ladder are also present.
                const bool independentLowLadder =
                    fit.peaks[0] && p0Sharp >= 0.36 && low1to4HarmCnt >= 3 && maxConsecutiveRun >= 5 &&
                    mid2to6TonalCnt >= 4 && fit.peaks[0]->snr >= 3.25 &&
                    fit.peaks[0]->amplitude >= candBandStrongest * 0.08;
                if (isMic && refinedHz < 260.0 && powAll > 1e-16 && !independentLowLadder &&
                    maxSingle9to16Pow >= powAll * 0.65 && pow2to8 < powAll * 0.18) {
                    dominatedByUpperFundamental = true;
                }
                const bool emptyLow1to4 = (refinedHz >= 68.0 && (low1to4HarmCnt == 0 || pow1to4 < powAll * 0.020));
                for (int subM : {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}) {
                    if (dominatedByUpperFundamental) break;
                    if (refinedHz * static_cast<double>(subM) > upperHz) continue;
                    double multPow = 0.0;
                    double nonMultPow = 0.0;
                    int highSnrNonMultAbove = 0;
                    int highSnrNonMultTotal = 0;
                    for (std::size_t i = 0; i < fitCount; ++i) {
                        const auto* pk = fit.peaks[i];
                        if (!pk || pk->snr < 2.20) continue;
                        const double p2 = pk->amplitude * pk->amplitude;
                        if (((i + 1) % static_cast<std::size_t>(subM)) == 0) {
                            multPow += p2;
                        } else {
                            nonMultPow += p2;
                            if (pk->snr >= 3.25 && pk->sharpness >= 0.44) {
                                ++highSnrNonMultTotal;
                                if (static_cast<int>(i + 1) > subM) ++highSnrNonMultAbove;
                            }
                        }
                    }
                    // Sympathetic open-string coupling cannot excite >=2 distinct non-multiple modes above subM*f0!
                    const bool genuineOwnModes = (!emptyLow1to4 && highSnrNonMultTotal >= 3 && highSnrNonMultAbove >= 2);
                    // Unmuted upward string switch onto an integer harmonic string (e.g. ringing 5A2 -> freshly plucked 1E4 = 3*5A2):
                    const auto* subRootPk = (static_cast<std::size_t>(subM - 1) < fitCount)
                        ? fit.peaks[static_cast<std::size_t>(subM - 1)]
                        : nullptr;
                    const bool unmutedUpperStringPluck = (isActiveContinuation && hardOnsetHops_ > 0 &&
                                                          hmm_.voicedHops_ >= 18 && subM <= 4 &&
                                                          subRootPk && subRootPk->amplitude >= effStrongest * 0.38 &&
                                                          multPow > 1e-16 && nonMultPow < multPow * 0.11);
                    const bool emptyMid2to5UnderHighSub = (isMic && subM >= 6 && refinedHz >= 64.0 && refinedHz < 210.0 &&
                                                           upperHarmCnt <= 2 && pow2to5 < powAll * 0.06 && mid2to6TonalCnt == 0);
                    const double nonMultCeil = emptyMid2to5UnderHighSub ? 0.32 : (emptyLow1to4 ? 0.16 : 0.0095);
                    if (unmutedUpperStringPluck || (!genuineOwnModes && multPow > 1e-16 && nonMultPow < multPow * nonMultCeil)) {
                        dominatedByUpperFundamental = true;
                        break;
                    }
                }
            }
            // Universal Coprime Fractional-Comb Veto for <66 Hz fundamentals (A0..C2) played through band-limited (<115 Hz) speakers
            // (preventing 2f/3f/4f overtone locks such as E1 -> B2 or F1 -> C3 when 1f..2f are rolled off):
            // Even when 1f & 2f are attenuated <-36 dB by speaker roll-off and 6f/9f/12f give 3f its own upperHarmCnt>=2,
            // the presence of >=3 non-multiple harmonics k*(f_cand/M) (k % M != 0) including at least one prime k in {5,7,11}
            // coprime to M proves mathematical period f0 = f_cand / M (impossible for a single note or {2,3}/{3,4} dyad!).
            const bool isSmoothPegGlide = (!onsetActive && prevHz > 0.0 && std::abs(cents(refinedHz, prevHz)) <= 96.0);
            if (!dominatedByUpperFundamental && isMic && (!isActiveContinuation || onsetActive) &&
                !isSmoothPegGlide && refinedHz >= 54.0 && refinedHz <= 160.0) {
                const double p0AmpFrac = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                if (p0AmpFrac > 1e-9) {
                    const bool coarseFrac = (peaks.bin > 4.0);
                    for (int divM : {2, 3, 4, 5}) {
                        const double f0Sub = refinedHz / static_cast<double>(divM);
                        const bool extHalfOct = (divM == 2 && f0Sub >= 42.8 && f0Sub <= 70.0);
                        if (f0Sub < 26.0 || (divM == 2 ? (f0Sub > 38.0 && !extHalfOct) : (f0Sub > 53.0))) continue;
                        if (extHalfOct && (!fit.peaks[0] || fit.peaks[0]->snr < 2.60 ||
                                           p0AmpFrac < candBandStrongest * 0.22 ||
                                           repeatingLineWave(50.0) || repeatingLineWave(60.0))) continue;
                        int nonMultHits = 0;
                        int coprimePrimeHits = 0;
                        int strongCoprimeHits = 0;
                        bool hasUnitStep = false;
                        double k2Amp = 0.0;
                        double k3Amp = 0.0;
                        double k4Amp = 0.0;
                        bool k3TightLocked = false;
                        bool k24TightLocked = true;
                        bool hitK[13] = {};
                        for (int m = 1; m * divM <= 12; ++m) {
                            const auto* mPk = (static_cast<std::size_t>(m - 1) < fitCount)
                                ? fit.peaks[static_cast<std::size_t>(m - 1)]
                                : nullptr;
                            if (m == 1 || (mPk && mPk->snr >= 2.55)) {
                                hitK[m * divM] = true;
                            }
                        }
                        const int kStart = extHalfOct ? 1 : 2;
                        for (int k = kStart; k <= 12; ++k) {
                            if ((k % divM) == 0) continue;
                            const double fk = f0Sub * static_cast<double>(k);
                            if (fk >= upperHz) break;
                            const double tol = extHalfOct
                                ? std::max(peaks.bin * (coarseFrac ? 0.34 : 0.28), fk * (coarseFrac ? 0.0125 : 0.0078))
                                : std::max(peaks.bin * (coarseFrac ? 0.46 : 0.38), fk * (coarseFrac ? 0.018 : 0.012));
                            const auto* pk = nearestPeak(peaks, fk, tol);
                            if (!pk) continue;
                            const double minRelFrac = (divM == 3) ? 0.0032 : (extHalfOct ? 0.012 : 0.009);
                            const double refFracAmp = std::max(p0AmpFrac, candBandStrongest * 0.45);
                            if (pk->snr < (coarseFrac ? 2.55 : 2.75) ||
                                pk->sharpness < (coarseFrac ? 0.34 : 0.38) ||
                                pk->amplitude < std::max(baseGate * 0.24, refFracAmp * minRelFrac)) {
                                continue;
                            }
                            if (extHalfOct && std::abs(cents(pk->hz, fk)) > (coarseFrac ? 21.0 : 13.5)) {
                                continue;
                            }
                            if (prevHz >= 75.0 && fit.peaks[0] && fit.peaks[0]->snr >= 2.40 &&
                                matchesLingeringNoteHarmonic(pk->hz, refinedHz, isActiveContinuation,
                                                             pk->amplitude, p0AmpFrac, upperHarmCnt)) {
                                continue;
                            }
                            ++nonMultHits;
                            hitK[k] = true;
                            if (k == 2) {
                                k2Amp = pk->amplitude;
                                if (std::abs(cents(pk->hz, fk)) > (coarseFrac ? 26.0 : 14.0)) k24TightLocked = false;
                            } else if (k == 3) {
                                k3Amp = pk->amplitude;
                                k3TightLocked = true;
                            } else if (k == 4) {
                                k4Amp = pk->amplitude;
                                if (std::abs(cents(pk->hz, fk)) > (coarseFrac ? 24.0 : 14.0)) k24TightLocked = false;
                            }
                            const bool isCoprimePrime = ((k == 5 && divM != 5) || k == 7 || k == 11);
                            if (isCoprimePrime) {
                                ++coprimePrimeHits;
                                const double minStrongRel = (divM == 3) ? 0.0038 : 0.014;
                                if (pk->snr >= 2.50 && pk->amplitude >= std::max(p0AmpFrac, candBandStrongest * 0.45) * minStrongRel) {
                                    ++strongCoprimeHits;
                                }
                            }
                        }
                        for (int k = 2; k < 12; ++k) {
                            if (hitK[k] && hitK[k + 1]) {
                                hasUnitStep = true;
                                break;
                            }
                        }
                        if (extHalfOct) {
                            const bool towering3fOver2f = (k3TightLocked && k3Amp >= p0AmpFrac * 1.35 && nonMultHits >= 2);
                            const bool fullOddHalfComb = (k3TightLocked && k3Amp >= p0AmpFrac * 0.22 &&
                                                          nonMultHits >= 3 && coprimePrimeHits >= 1);
                            if (towering3fOver2f || fullOddHalfComb) {
                                dominatedByUpperFundamental = true;
                                break;
                            }
                            continue;
                        }
                        // Speaker-rolled-off soft EP triad {2f, 3f, 4f} (e.g. soft G1 -> D3): 2f (<115 Hz) is present
                        // (ruling out {D3+G3}) yet rolled off >=2.4x below 4f (ruling out {G2+D3})!
                        const bool speakerCut234Triad = (divM == 3 && hitK[2] && hitK[4] && k24TightLocked &&
                                                         fit.peaks[0] && fit.peaks[0]->snr >= 3.00 &&
                                                         p0AmpFrac >= candBandStrongest * 0.35 &&
                                                         k4Amp >= p0AmpFrac * 0.08 && k2Amp > 0.0 &&
                                                         k4Amp >= k2Amp * 2.4);
                        const int strongAdjCoprimePair = (hasUnitStep && strongCoprimeHits >= 1) ? 1 : 0;
                        if ((nonMultHits >= 3 && coprimePrimeHits >= 1) ||
                            (nonMultHits >= 2 && strongAdjCoprimePair >= 1) ||
                            speakerCut234Triad) {
                            dominatedByUpperFundamental = true;
                            break;
                        }
                    }
                }
            }
            // Guard 54..215 Hz on MIC against hollow electric-piano/bass 2f (octave), 3f (twelfth, +1.96c), and 4f overtone hijacks
            // when 1f is missing or attenuated below transducer roll-off (26.5..66 Hz fundamentals, A0..C2):
            // Real E2..G#3 notes have their own 2f/3f strobe rings lit and NEVER produce a 2/3*f or 3/4*f sub-partial!
            if (!dominatedByUpperFundamental && isMic && (!isActiveContinuation || onsetActive) &&
                !isSmoothPegGlide && refinedHz >= 54.0 && refinedHz <= 215.0) {
                const double p0AmpEp = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                const bool hollowUpper =
                    (upperHarmCnt == 0) ||
                    (upperHarmCnt == 1 &&
                     (!fit.peaks[1] || fit.peaks[1]->amplitude < p0AmpEp * 0.20) &&
                     (!fit.peaks[2] || fit.peaks[2]->snr < 2.50));
                if (hollowUpper && p0AmpEp > 1e-9) {
                    const bool coarse2048 = (peaks.bin > 4.0);
                    const double minLock32 = coarse2048 ? -32.0 : -1.25;
                    const double maxLock32 = coarse2048 ? 38.0 : 20.0;
                    const double maxLock21 = coarse2048 ? 52.0 : 16.0;
                    const auto findSubTone = [&](double targetSubHz) -> const Peak* {
                        if (targetSubHz < 26.0 || targetSubHz >= refinedHz * 0.92) return nullptr;
                        const double tol = std::max(peaks.bin * 0.48, targetSubHz * 0.028);
                        return nearestPeak(peaks, targetSubHz, tol);
                    };
                    // (a) Candidate is 3f (twelfth) of f0 = refinedHz / 3 in [26.5..66.0 Hz]: check 2f = (2/3)*refinedHz
                    const double f0From3 = refinedHz / 3.0;
                    if (f0From3 >= 26.5 && f0From3 <= 66.0) {
                        const auto* pk2OfBass = findSubTone(f0From3 * 2.0);
                        if (pk2OfBass && pk2OfBass->snr >= (coarse2048 ? 2.65 : 2.85) &&
                            pk2OfBass->sharpness >= (coarse2048 ? 0.36 : 0.44) &&
                            pk2OfBass->amplitude >= p0AmpEp * 0.09) {
                            const double cLock = cents(refinedHz / 3.0, pk2OfBass->hz * 0.5);
                            if (cLock >= minLock32 && cLock <= maxLock32) {
                                dominatedByUpperFundamental = true;
                            }
                        }
                    }
                    // (b) Candidate is 4f (double octave) of f0 = refinedHz / 4 in [26.5..53.0 Hz]: check 2f & 3f
                    const double f0From4 = refinedHz / 4.0;
                    if (!dominatedByUpperFundamental && f0From4 >= 26.5 && f0From4 <= 53.0) {
                        const auto* pk2OfBass = findSubTone(f0From4 * 2.0);
                        const auto* pk3OfBass = findSubTone(f0From4 * 3.0);
                        if (pk2OfBass && pk2OfBass->snr >= 2.75 && pk2OfBass->sharpness >= (coarse2048 ? 0.36 : 0.42) &&
                            pk2OfBass->amplitude >= p0AmpEp * 0.08 &&
                            pk3OfBass && pk3OfBass->snr >= 2.75 && pk3OfBass->sharpness >= (coarse2048 ? 0.36 : 0.42) &&
                            pk3OfBass->amplitude >= p0AmpEp * 0.08) {
                            dominatedByUpperFundamental = true;
                        }
                    }
                    // (c) Candidate is hollow 2f (octave, upperHarmCnt == 0) of f0 = refinedHz / 2 in [26.5..65.5 Hz]
                    const double f0From2 = refinedHz * 0.5;
                    if (!dominatedByUpperFundamental && upperHarmCnt == 0 &&
                        f0From2 >= 26.5 && f0From2 <= 65.5 &&
                        !repeatingLineWave(50.0) && !repeatingLineWave(60.0)) {
                        const auto* pk1OfBass = findSubTone(f0From2);
                        const auto* pk3OfBass = nearestPeak(peaks, f0From2 * 3.0,
                                                            std::max(peaks.bin * 0.48, f0From2 * 3.0 * 0.028));
                        const bool has3fHalf = (pk3OfBass && pk3OfBass->snr >= (coarse2048 ? 2.65 : 2.85) &&
                                                pk3OfBass->sharpness >= (coarse2048 ? 0.36 : 0.44) &&
                                                pk3OfBass->amplitude >= p0AmpEp * 0.08 &&
                                                cents(pk3OfBass->hz / 3.0, f0From2) >= minLock32 &&
                                                cents(pk3OfBass->hz / 3.0, f0From2) <= maxLock32);
                        bool coarse1fProminent = false;
                        if (coarse2048 && (!isActiveContinuation || onsetActive) &&
                            !(hmm_.activeHz_ >= 75.0 && !onsetActive)) {
                            if (peaks.cleanBins && peaks.cleanBinCount > 24 && peaks.bin > 0.0) {
                                const double amp1 = peaks.cleanAmpNearHz(f0From2, 0.045);
                                const std::size_t kLo = std::clamp<std::size_t>(
                                    static_cast<std::size_t>(std::lround((f0From2 * 0.62) / peaks.bin)),
                                    1, peaks.cleanBinCount - 1);
                                const std::size_t kMid = std::clamp<std::size_t>(
                                    static_cast<std::size_t>(std::lround((f0From2 * 1.36) / peaks.bin)),
                                    1, peaks.cleanBinCount - 1);
                                const double valLo = (*peaks.cleanBins)[kLo];
                                const double valMid = (*peaks.cleanBins)[kMid];
                                if (amp1 >= std::max(baseGate * 0.38, p0AmpEp * 0.052) &&
                                    p0AmpEp >= amp1 * 1.45 &&
                                    amp1 >= valLo * 2.60 && amp1 >= valMid * 2.00) {
                                    coarse1fProminent = true;
                                }
                            }
                        }
                        const bool has1fOct = ((!isActiveContinuation || onsetActive) &&
                                               !(hmm_.activeHz_ >= 75.0 && !onsetActive) &&
                                               (coarse1fProminent ||
                                                (pk1OfBass && pk1OfBass->snr >= (coarse2048 ? 2.40 : 3.05) &&
                                                 pk1OfBass->sharpness >= (coarse2048 ? 0.28 : 0.45) &&
                                                 pk1OfBass->amplitude >= p0AmpEp * (coarse2048 ? 0.052 : 0.075) &&
                                                 p0AmpEp >= pk1OfBass->amplitude * 1.45 &&
                                                 std::abs(cents(f0From2, pk1OfBass->hz)) <= maxLock21)));
                        if (has3fHalf || has1fOct) {
                            dominatedByUpperFundamental = true;
                        }
                    }
                }
            }
            if (!dominatedByUpperFundamental && isMic && !isActiveContinuation &&
                refinedHz >= 75.0 && refinedHz < 480.0) {
                // Evaluate 1f..15f subspace (strictly below 17f, where 2^(1/12) ~= 17/16 creates cross-semitone
                // coincidences 17*(f/3) ~= 6*f_adj and 17*(f/2) ~= 8*f_adj, while preserving bright 8f+9f bass strings!):
                double pow1to15 = 0.0;
                double mult3Pow1to15 = 0.0;
                double evenPow1to15 = 0.0;
                bool anyNon3In1to15 = false;
                bool anyOddIn1to15 = false;
                const std::size_t lim15 = std::min<std::size_t>(15, fitCount);
                for (std::size_t hi = 0; hi < lim15; ++hi) {
                    const int kOrd = static_cast<int>(hi + 1);
                    const auto* pkH = fit.peaks[hi];
                    if (pkH && pkH->snr >= 2.20) {
                        const double pSq = pkH->amplitude * pkH->amplitude;
                        pow1to15 += pSq;
                        if ((kOrd % 3) == 0) mult3Pow1to15 += pSq;
                        if ((kOrd % 2) == 0) evenPow1to15 += pSq;
                    }
                    if (pkH && pkH->snr >= 2.45) {
                        if ((kOrd % 3) != 0 && kOrd != 1) anyNon3In1to15 = true;
                        if ((kOrd % 2) == 1) anyOddIn1to15 = true;
                    }
                }
                if (fit.peaks[2] && fit.peaks[2]->snr >= ((refinedHz >= 260.0) ? 4.8 : 4.2)) {
                    const double p1Sq = (fit.peaks[0] && fit.peaks[0]->snr >= 2.20)
                        ? (fit.peaks[0]->amplitude * fit.peaks[0]->amplitude)
                        : 0.0;
                    const bool weakOrNo1f = (!fit.peaks[0] || fit.peaks[0]->snr < 2.45 ||
                                             (refinedHz >= 260.0 && p1Sq < mult3Pow1to15 * 0.08));
                    if (weakOrNo1f && !anyNon3In1to15 && pow1to15 > 1e-16 && mult3Pow1to15 >= pow1to15 * 0.88) {
                        dominatedByUpperFundamental = true;
                    }
                }
                if (!dominatedByUpperFundamental && fit.peaks[1] && fit.peaks[1]->snr >= 4.0) {
                    if (!anyOddIn1to15 && pow1to15 > 1e-16 && evenPow1to15 >= pow1to15 * 0.90) {
                        dominatedByUpperFundamental = true;
                    }
                }
            }
            // Guard >=880 Hz against 1/2 sub-octave false locks where broadband attack impact creates a weak or
            // low-coherence ripple at f/2 while 3*(f/2) is absent, preserving genuine off-axis fundamentals:
            if (!dominatedByUpperFundamental && (!isActiveContinuation || onsetActive) &&
                (refinedHz >= 1160.0 || (refinedHz >= 880.0 && peaks.bin > 8.0))) {
                const auto* p1 = fit.peaks[0];
                const auto* p2 = fit.peaks[1];
                const auto* p3 = fit.peaks[2];
                const bool missing3f = (!p3 || p3->snr < 2.55 || p3->amplitude < (p2 ? p2->amplitude * 0.09 : 0.0));
                const bool threeFInBand = (refinedHz * 3.0 <= upperHz * 0.98);
                const double min1fTo2fRatio = threeFInBand ? 0.30 : 0.16;
                const bool genuineSharp1f =
                    (p1 && p1->snr >= 4.20 && p1->sharpness >= 0.55 &&
                     p1->amplitude >= (p2 ? p2->amplitude * min1fTo2fRatio : 0.0) &&
                     (!p2 || !missing3f || p2->amplitude <= p1->amplitude * 2.15 || p1->coherence >= 0.54));
                if (!genuineSharp1f && p2 && p2->snr >= 3.40 && p2->sharpness >= 0.54 && missing3f &&
                    (!p1 || p2->amplitude > p1->amplitude * (threeFInBand ? 3.33 : 4.10) ||
                     (p1->coherence < 0.54 && p2->amplitude > p1->amplitude * 2.15))) {
                    dominatedByUpperFundamental = true;
                }
            }
            if (dominatedByUpperFundamental) continue;
            // Periodic buzzing-string harmonic comb (lever/fret buzz on 55..480 Hz strings):
            // Once-per-period string contact against a fret or lever either populates a dense consecutive low-order
            // harmonic comb, or modulates a high metallic resonance into symmetric f_carrier +- m*f0 sidebands.
            bool hasPeriodicBuzzSidebands = false;
            const double bzBaseSnr = strongMode ? 2.65 : 3.10;
            const double bzCarSnr  = strongMode ? 3.40 : 4.20;
            const double bzSbSnr   = strongMode ? 2.75 : 3.40;
            if (isMic && refinedHz >= 55.0 && refinedHz < 480.0 &&
                fit.peaks[0] && fit.peaks[0]->snr >= bzBaseSnr && fit.peaks[0]->sharpness >= 0.40 &&
                (fit.peaks[0]->coherence >= 0.42 || onsetActive) &&
                fit.peaks[0]->amplitude >= effStrongest * 0.12 &&
                fit.peaks[1] && fit.peaks[1]->snr >= bzBaseSnr && fit.peaks[1]->sharpness >= 0.40 &&
                (fit.peaks[1]->coherence >= 0.42 || onsetActive) &&
                fit.peaks[1]->amplitude >= fit.peaks[0]->amplitude * 0.25 &&
                fit.peaks[0]->amplitude >= fit.peaks[1]->amplitude * 0.20) {
                const Peak* hiBuzzCarrier = nullptr;
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < std::max(950.0, refinedHz * 5.0)) continue;
                    if (pk.hz > upperHz) break;
                    if (pk.snr >= bzCarSnr && pk.sharpness >= 0.42 &&
                        pk.amplitude >= fit.peaks[0]->amplitude * 0.32 &&
                        (!hiBuzzCarrier || pk.amplitude > hiBuzzCarrier->amplitude)) {
                        hiBuzzCarrier = &pk;
                    }
                }
                if (hiBuzzCarrier) {
                    const double sbTol = std::max(peaks.bin * 1.35, refinedHz * 0.032);
                    int sbHits = 0;
                    bool hitM1 = false;
                    bool hitP1 = false;
                    for (int m : {-2, -1, 1, 2}) {
                        const double fSb = hiBuzzCarrier->hz + static_cast<double>(m) * refinedHz;
                        if (fSb < 400.0 || fSb > upperHz) continue;
                        const auto* sb = nearestPeak(peaks, fSb, sbTol);
                        if (sb && sb->snr >= bzSbSnr && sb->sharpness >= 0.41 &&
                            (sb->coherence >= 0.42 || onsetActive) &&
                            sb->amplitude >= hiBuzzCarrier->amplitude * 0.28) {
                            ++sbHits;
                            if (m == -1) hitM1 = true;
                            if (m == 1) hitP1 = true;
                        }
                    }
                    if (hitM1 && hitP1 && sbHits >= 3) {
                        hasPeriodicBuzzSidebands = true;
                    }
                }
            }
            // Reject <55 Hz MIC 1/3 or 1/4 subharmonic chimeras of buzzing 130..215 Hz strings
            // where 1f and 2f are both absent and only 3f (with 6f) or 4f (with 8f) carries the low spectrum
            // (preserving hollow A0..G1 bass notes which always carry 2f+3f+4f or consecutive 3f+4f+5f!):
            if (isMic && !isActiveContinuation && refinedHz >= 34.0 && refinedHz < 55.0 &&
                !hasSubBassLadder && maxConsecutiveRun < 5 &&
                (!fit.peaks[0] || fit.peaks[0]->snr < 2.30) &&
                (!fit.peaks[1] || fit.peaks[1]->snr < 2.30) &&
                (!fit.peaks[3] || fit.peaks[3]->snr < 2.40 || !fit.peaks[4] || fit.peaks[4]->snr < 2.40)) {
                continue;
            }
            const bool denseHighOrderBuzzRun =
                (strongMode && upperHarmCnt >= 7 && maxConsecutiveRun >= 6 && low1to4HarmCnt >= 2);
            const double bzLadSnr0 = strongMode ? 2.65 : 2.80;
            const double bzLadSnr12 = strongMode ? 2.75 : 2.85;
            const bool hasMultiHarmBuzzLadder =
                (((fit.peaks[0] && fit.peaks[0]->snr >= bzLadSnr0 && upperHarmCnt >= 4 && low1to4HarmCnt >= 3) ||
                  (coprime6Hits >= 2 && upperHarmCnt >= 5 && low1to4HarmCnt >= 2) ||
                  denseHighOrderBuzzRun) &&
                 fit.peaks[1] && fit.peaks[1]->snr >= bzLadSnr12 &&
                 fit.peaks[2] && fit.peaks[2]->snr >= bzLadSnr12 &&
                 (denseHighOrderBuzzRun || (tonalHarmCnt >= 3 && mid2to6TonalCnt >= 3)) &&
                 maxConsecutiveRun >= 4 &&
                 hasUnitHarmonicGcd(fit.evidence) &&
                 powAll > 1e-16 &&
                 (denseHighOrderBuzzRun || (pow2to8 >= powAll * 0.14 && maxSingle9to16Pow < powAll * 0.58)));
            const auto* subOctaveCheck = (refinedHz >= 110.0)
                ? nearestPeak(peaks, refinedHz * 0.5, std::max(peaks.bin * 1.35, refinedHz * 0.018))
                : nullptr;
            const double p0BzAmp = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
            const bool is2fOfLowerString =
                (subOctaveCheck && subOctaveCheck->snr >= 3.20 && subOctaveCheck->sharpness >= 0.46 &&
                 subOctaveCheck->coherence >= 0.48 &&
                 subOctaveCheck->amplitude >= p0BzAmp * 0.35);
            const bool hasMetallicBuzzBand =
                (peaks.musicalRms >= baseGate * 4.2 &&
                 peaks.bandCleanRms(1150.0, upperHz) >= peaks.musicalRms * 0.16 &&
                 (peaks.bgNoiseRatio >= 0.18 || peaks.rawHiFlatness >= 0.44 || hasPeriodicBuzzSidebands));
            const bool hasBuzzingHarmonicComb =
                (isMic && refinedHz >= 55.0 && refinedHz < 480.0 &&
                 !is2fOfLowerString && hasMetallicBuzzBand &&
                 (hasPeriodicBuzzSidebands || hasMultiHarmBuzzLadder));
            if (isMic && !isActiveContinuation && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0 &&
                refinedHz < 900.0 && peaks.musicalRms > 1e-8) {
                const double trebleDomStart = std::max(1150.0, refinedHz * 4.5);
                if (!hasBuzzingHarmonicComb && trebleDomStart < upperHz) {
                    const double trebleDomRms = peaks.bandCleanRms(trebleDomStart, upperHz);
                    const double musPow = peaks.musicalRms * peaks.musicalRms;
                    const double treblePow = trebleDomRms * trebleDomRms;
                    // Real bright bass strings (like bridgeward 6E2 with 21f) have >=5 coherent harmonics below 1080 Hz;
                    // pure piano F6..C8 strikes have >=72% power in one treble peak and <8% in candidate 1f..4f!
                    if (treblePow >= musPow * 0.72 && pow1to4 < musPow * 0.08 &&
                        (tonalHarmCnt < 5 || upperHarmCnt < 5 || primeHits < 2)) {
                        continue;
                    }
                }
                // Even when a heavy <360 Hz keybed thud dominates musPow (so treblePow/musPow < 0.72),
                // block 1/9..1/68 NSDF subharmonic chimeras (f_treble / M landing below 260 Hz)
                // whenever an isolated >1150 Hz sinusoid exists and the <260 Hz candidate lacks its own 2f+3f harmonic series!
                if (!hasBuzzingHarmonicComb && isoTrebleHz > 1150.0 && isoMidOvertones == 0 && refinedHz < 260.0 &&
                    upperHarmCnt <= 1 && tonalHarmCnt <= 2) {
                    const double divRatio = isoTrebleHz / std::max(1.0, refinedHz);
                    const double nearDiv = std::round(divRatio);
                    if (nearDiv >= 9.0 && nearDiv <= 68.0 && std::abs(divRatio - nearDiv) <= 0.035) {
                        continue;
                    }
                }
                // Block isolated mechanical keybed/damper bottoming & release thuds in [64..210 Hz] (C2..G#3)
                // whenever a pure upper-register note (>=740 Hz, F#5..C8) is simultaneously ringing
                // and the low candidate lacks both a genuine 2f+3f harmonic pair and a >=3-overtone 2f..6f series!
                if (!hasBuzzingHarmonicComb && pureUpperNoteHz >= 740.0 && refinedHz >= 64.0 && refinedHz < 210.0 &&
                    pureUpperNoteHz > refinedHz * 4.5) {
                    int siblingSidebandCnt = 0;
                    for (int step : {-2, -1, 1, 2}) {
                        const double sbHz = pureUpperNoteHz + static_cast<double>(step) * refinedHz;
                        if (sbHz < 160.0 || sbHz > upperHz) continue;
                        const auto* sbPk = nearestPeak(peaks, sbHz, std::max(peaks.bin * 1.35, refinedHz * 0.055));
                        if (sbPk && sbPk->snr >= 2.75 && sbPk->sharpness >= 0.40 &&
                            sbPk->amplitude >= pureUpperNoteAmp * 0.12) {
                            ++siblingSidebandCnt;
                        }
                    }
                    const bool hasSiblingSideband = (siblingSidebandCnt >= 1);
                    if (!hasSiblingSideband) {
                        const double p0RefA = (fit.peaks[0] && fit.peaks[0]->snr >= 2.40) ? fit.peaks[0]->amplitude : (baseGate * 0.5);
                        const bool hasOdd135 = (fit.peaks[0] && fit.peaks[0]->snr >= 2.65) ||
                                               (fit.peaks[2] && fit.peaks[2]->snr >= 2.70) ||
                                               (fit.peaks[4] && fit.peaks[4]->snr >= 2.70);
                        const bool hasGenuine2fAnd3f =
                            (fit.peaks[1] && fit.peaks[1]->snr >= 3.00 && fit.peaks[1]->sharpness >= 0.42 &&
                             fit.peaks[1]->amplitude >= p0RefA * 0.08 &&
                             fit.peaks[2] && fit.peaks[2]->snr >= 2.85 && fit.peaks[2]->sharpness >= 0.40 &&
                             fit.peaks[2]->amplitude >= p0RefA * 0.06);
                        const double pureHiPow = pureUpperNoteAmp * pureUpperNoteAmp;
                        const bool hasRich2to8Series = (mid2to6TonalCnt >= 2 && hasOdd135 && powAll > 1e-16 &&
                                                        pow2to8 >= powAll * 0.18 && pow1to4 >= pureHiPow * 0.10);
                        if (!hasGenuine2fAnd3f && !hasRich2to8Series &&
                            pureUpperNoteAmp >= p0RefA * 0.20) {
                            continue;
                        }
                    }
                }
            }

            // Physical Resonator & Open-Air Radiation Checks on MIC:
            if (isMic) {
                if (weakWakeHops_ > 0 && !hmm_.isVoiced()) {
                    if (refinedHz <= 1150.0) {
                        if (tonalHarmCnt < 3 || upperHarmCnt < 2 || lagClarity < 0.54 ||
                            meanSharpness < 0.52 || cleanPurity < 0.68 || peaks.bgNoiseRatio > 0.30) continue;
                    } else if (p0Sharp < 0.66 || peaks.bgNoiseRatio > 0.30) {
                        continue;
                    }
                }
                if (tonalHarmCnt == 0 && !isActiveContinuation) continue;
                // Reject broadband handling/cloth/chair friction thumps & rubs across 65..450 Hz (C2..A4)
                // where intense HF friction coexists with weak NSDF and no periodic buzzing-string comb is present:
                const double fricBgReq  = strongMode ? 0.28 : 0.30;
                const double fricHflReq = strongMode ? 0.60 : 0.62;
                if (!isActiveContinuation && refinedHz >= 65.0 && refinedHz < 450.0 &&
                    !hasSubBassLadder && !hasBuzzingHarmonicComb &&
                    peaks.bgNoiseRatio >= fricBgReq && peaks.rawHiFlatness >= fricHflReq && lagClarity < 0.62 &&
                    (cleanPurity < 0.52 || (strongMode && rawPurity < 0.28) ||
                     peaks.bandCleanRms(1150.0, upperHz) >= peaks.musicalRms * (strongMode ? 0.19 : 0.22))) {
                    continue;
                }
                // Reject zero-attack broadband/motor noise coincidences lacking harmonic ladder support
                if (!isActiveContinuation && !onsetActive && refinedHz >= 150.0 && refinedHz <= 1150.0 &&
                    !hasSubBassLadder && !hasBroadbandLadder && !hasBuzzingHarmonicComb) {
                    if (peaks.bgNoiseRatio >= 0.28 && peaks.rawHiFlatness >= 0.48 && upperHarmCnt <= 2 &&
                        (lagClarity < 0.56 || cleanPurity < 0.42 || (strongMode && rawPurity < 0.24))) {
                        continue;
                    }
                    if (refinedHz < 880.0 && upperHarmCnt <= 1 && tonalHarmCnt <= 2 && lagClarity < 0.46) {
                        continue;
                    }
                }
                if (tonalHarmCnt <= 1 && fit.coherentCount <= 1 && !isActiveContinuation) {
                    const auto* p0Single = fit.peaks[0];
                    // Guard Strong mode against 1.80x floor-clipping turning a single low-Q broadband friction bump into fake cleanPurity>=0.50:
                    if (strongMode && refinedHz < 880.0 && rawPurity < 0.25 && lagClarity < 0.84) {
                        continue;
                    }
                    const double rawHiBand815Rms = (refinedHz >= 880.0)
                        ? peaks.bandCleanRms(std::max(580.0, refinedHz * 0.65), upperHz)
                        : effSpecRms;
                    const double hiBand815Rms = (refinedHz >= 880.0)
                        ? std::max(1e-9, std::sqrt(std::max(0.0, rawHiBand815Rms * rawHiBand815Rms - exemptHi815BandSq)))
                        : effSpecRms;
                    const double localNb815Rms = (refinedHz >= 880.0)
                        ? std::max(1e-9, peaks.bandCleanRms(refinedHz * 0.86, std::min(upperHz, refinedHz * 1.16)))
                        : effSpecRms;
                    const double rawAboveToneHissRms = (refinedHz >= 880.0)
                        ? peaks.bandCleanRms(std::max(1150.0, refinedHz * 1.18), upperHz)
                        : 0.0;
                    const double aboveToneHissRms = (refinedHz >= 880.0)
                        ? std::sqrt(std::max(0.0, rawAboveToneHissRms * rawAboveToneHissRms - exemptAbove1150Sq))
                        : 0.0;
                    const bool crispSingle815to1150 =
                        (refinedHz >= 880.0 && refinedHz <= 1150.0 && p0Single &&
                         p0Single->snr >= (strongMode ? 4.35 : 3.80) &&
                         p0Sharp >= 0.58 &&
                         p0Single->amplitude >= baseGate * 0.30 &&
                         (p0Single->amplitude / localNb815Rms) >= ((peaks.bin > 8.0) ? 0.43 : 0.54) &&
                         aboveToneHissRms < p0Single->amplitude * (strongMode ? 0.95 : 1.25) &&
                         (harmRms / hiBand815Rms) >= (strongMode ? 0.24 : 0.21) &&
                         (p0Single->coherence >= 0.46 || (onsetActive && p0Single->snr >= 4.85) || p0Single->snr >= 7.50));
                    const bool cleanMidHigh1f = (refinedHz >= 480.0 && refinedHz <= 1150.0 &&
                                                 p0Single && p0Single->snr >= 4.20 && p0Sharp >= 0.60 &&
                                                 cleanPurity >= 0.56);
                    const bool sharpMainlobe = (std::max(meanSharpness, p0Sharp) >= ((cleanMidHigh1f || crispSingle815to1150) ? 0.58 : 0.62));
                    const double reqSingleLag = strongMode ? (cleanMidHigh1f ? 0.73 : 0.80) : 0.75;
                    const bool periodicPersist = (refinedHz > 1150.0) || crispSingle815to1150 ||
                                                 (lagClarity >= reqSingleLag && periodRet >= 0.82);
                    const double rawHiTrebleRms1 = (refinedHz > 1150.0)
                        ? peaks.bandCleanRms(std::max(750.0, refinedHz * 0.65), upperHz)
                        : effSpecRms;
                    const double hiTrebleRms = (refinedHz > 1150.0)
                        ? std::max(1e-9, std::sqrt(std::max(0.0, rawHiTrebleRms1 * rawHiTrebleRms1 - exemptHiTrebleBandSq)))
                        : effSpecRms;
                    const bool cleanStrongLegato = (matchesLiveLegatoTarget && peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.52);
                    const double minDiscSnr = strongMode
                        ? (((refinedHz >= 2020.0 && peaks.bgNoiseRatio < 0.29) || cleanStrongLegato)
                            ? 3.65
                            : ((peaks.bgNoiseRatio >= 0.32 || (peaks.bgNoiseRatio >= 0.29 && peaks.rawHiFlatness >= 0.58)) ? 6.40 : 4.72))
                        : ((refinedHz >= 3200.0) ? 3.45 : 3.85);
                    const double minDiscSharp = (refinedHz >= 3200.0) ? 0.56 : 0.60;
                    const bool prominentDiscreteTreble = (isHighTrebleMic && p0Single &&
                                                          (harmRms / hiTrebleRms) >= 0.24 &&
                                                          p0Single->snr >= minDiscSnr &&
                                                          (p0Single->coherence >= 0.52 ||
                                                           (onsetActive && p0Single->snr >= minDiscSnr + 1.15 && p0Sharp >= 0.62)) &&
                                                          p0Single->amplitude >= maxOtherHiPeakAmp * 0.76);
                    const bool confirmedTopOctave = (confirmedLine && refinedHz >= 2300.0 && p0Single &&
                                                     p0Single->coherence >= 0.72 && p0Single->sharpness >= 0.62);
                    const bool cleanTrebleBand = ((refinedHz > 1150.0) &&
                                                  (p0Sharp >= minDiscSharp || confirmedLine) &&
                                                  (((harmRms / hiTrebleRms) >= 0.56) || prominentDiscreteTreble || confirmedTopOctave)) ||
                                                 crispSingle815to1150;
                    const bool cleanConcentration = ((cleanPurity >= 0.50) &&
                                                     ((!strongMode && peaks.bgNoiseRatio >= 0.28) || rawPurity >= 0.42 || cleanMidHigh1f)) ||
                                                    cleanTrebleBand;
                    if ((!sharpMainlobe && !confirmedLine) || !periodicPersist || !cleanConcentration) continue;
                    if (peaks.bgNoiseRatio >= 0.30 && config_.stringCount > 0 &&
                        std::abs(cents(refinedHz, targetHz)) > 30.0 && lagClarity < 0.86) {
                        continue;
                    }
                } else if (!isActiveContinuation && !hasBuzzingHarmonicComb) {
                    if (strongMode && !hasBroadbandLadder && peaks.bgNoiseRatio >= 0.28 &&
                        peaks.rawHiFlatness >= 0.62 && rawPurity < 0.28 && upperHarmCnt <= 2 && lagClarity < 0.64) {
                        continue;
                    }
                    const bool sharpComb = (tonalHarmCnt >= 2 && meanSharpness >= 0.60 && hasUnitHarmonicGcd(fit.evidence)) ||
                                           hasBroadbandLadder ||
                                           (onsetActive && upperHarmCnt >= 2 && fit.snrCount >= 2 &&
                                            meanSharpness >= 0.38 && hasUnitHarmonicGcd(fit.evidence));
                    const bool isAdjacentGlide = (prevHz > 0.0 && std::abs(cents(refinedHz, prevHz)) <= 92.0);
                    const double minSharpReq = isAdjacentGlide ? 0.31 : (onsetActive ? 0.38 : (hasBroadbandLadder ? 0.41 : 0.45));
                    if (meanSharpness < minSharpReq ||
                        (!sharpComb && refinedHz <= 1150.0 && periodRet < 0.74 && fit.coherentCount < 3)) {
                        continue;
                    }
                }

                // Sub-75 Hz open-air smartphone MIC acoustic radiation check (entry & sustain):
                // Smartphone MEMS mics roll off steeply below 75-100 Hz; real bass instruments & slack guitar strings
                // radiate upper harmonics above 112 Hz (3f..12f) pointing consistently to the same period across frames,
                // whereas breath gusts, desk thumps, and 50/60 Hz mains/motor subharmonics lack persistent upper-harmonic radiation!
                int radiatedAbove112Cnt = 0;
                int highestHarmOrder = 0;
                for (std::size_t hi = 1; hi < fitCount; ++hi) {
                    const auto* hpk = fit.peaks[hi];
                    if (hpk && hpk->snr >= 2.40 && hpk->sharpness >= 0.38 && hpk->amplitude >= candBandStrongest * 0.030) {
                        highestHarmOrder = static_cast<int>(hi + 1);
                        if (hpk->hz >= 112.0) ++radiatedAbove112Cnt;
                    }
                }
                const bool coherentLowPeriod =
                    hasUnitHarmonicGcd(fit.evidence) &&
                    upperHarmCnt >= ((refinedHz < 52.0 && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0) ? 3 : 2) &&
                    tonalHarmCnt >= 2 &&
                    (refinedHz >= 52.0 || lowUpperHarmCnt >= 1 || maxConsecutiveRun >= 3) &&
                    highestHarmOrder >= ((refinedHz < 38.0) ? 4 : 3) &&
                    radiatedAbove112Cnt >= ((refinedHz < 52.0 && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0) ? 2 : 1) &&
                    (lagClarity >= ((refinedHz < 52.0 && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0) ? 0.56 : 0.46) ||
                     maxConsecutiveRun >= 3 || (upperHarmCnt >= 4 && consecutiveSteps >= 2));
                const double lowSupport = fit.snrScore * (0.25 + 0.75 * lagClarity);
                if (refinedHz < 74.8 && coherentLowPeriod && meanSharpness >= 0.48 && cleanPurity >= 0.52 &&
                    lowSupport > pendingLowPersistScore_) {
                    pendingLowPersistHz_ = refinedHz;
                    pendingLowPersistScore_ = lowSupport;
                }
                const double upperRefAnchorHz = hmm_.isVoiced() ? hmm_.activeHz_ : hmm_.releaseAnchorHz_;
                const bool dominant3fOver2f = (fit.peaks[2] && fit.peaks[2]->snr >= 3.20 &&
                                               (!fit.peaks[1] || fit.peaks[2]->amplitude >= fit.peaks[1]->amplitude * 1.35));
                const bool speakerRolled234 =
                    (refinedHz >= 26.0 && refinedHz < 53.0 &&
                     fit.peaks[1] && fit.peaks[2] && fit.peaks[3] &&
                     fit.peaks[1]->snr >= 2.40 && fit.peaks[2]->snr >= 3.40 && fit.peaks[3]->snr >= 2.85 &&
                     fit.peaks[3]->amplitude >= fit.peaks[1]->amplitude * 2.4 &&
                     fit.peaks[3]->amplitude >= fit.peaks[2]->amplitude * 0.08 &&
                     std::abs(cents(fit.peaks[3]->hz * 0.25, fit.peaks[2]->hz / 3.0)) <= 16.0);
                const bool selfOvertoneAnchor =
                    (isMic && refinedHz >= 26.0 && refinedHz < 70.0 && (upperHarmCnt >= 3 || speakerRolled234) &&
                     (coprime6Hits >= 1 || speakerRolled234 || (fit.peaks[2] && fit.peaks[3] && fit.peaks[3]->snr >= 2.85)) &&
                     upperRefAnchorHz >= 75.0 && upperRefAnchorHz <= 215.0 &&
                     (upperRefAnchorHz >= refinedHz * 2.7 || refinedHz < 38.0 || dominant3fOver2f ||
                      (refinedHz >= 53.0 && coprime6Hits >= 1)) &&
                     CausalPitchHmm::isUpperIntegerOvertone(upperRefAnchorHz, refinedHz));
                const bool freshVerifiedBassStrike =
                    (isMic && onsetActive && refinedHz >= 26.0 && refinedHz < 53.0 &&
                     peaks.bgNoiseRatio < 0.25 &&
                     recentTrebleHoldHops_ == 0 && (upperHarmCnt >= 3 || speakerRolled234) &&
                     (coprime6Hits >= 1 || speakerRolled234) &&
                     hasUnitHarmonicGcd(fit.evidence));
                const bool decayingFromUpperNote =
                    (hmm_.activeHz_ >= 75.0 || hmm_.releaseAnchorHz_ >= 75.0) &&
                    !selfOvertoneAnchor && !freshVerifiedBassStrike;
                const bool mainsLocked5060 = (refinedHz >= 48.5 && refinedHz <= 62.5) &&
                                             (repeatingLineWave(50.0) || repeatingLineWave(60.0));
                const bool epPair23 =
                    (isMic && refinedHz >= 26.5 && refinedHz < 66.0 &&
                     (!decayingFromUpperNote || onsetActive) &&
                     recentTrebleHoldHops_ == 0 && !mainsLocked5060 &&
                     peaks.bgNoiseRatio < 0.28 && cleanPurity >= 0.52 &&
                     powAll > 1e-16 && pow1to4 >= powAll * 0.70 &&
                     lagClarity >= (strongMode ? 0.58 : 0.50) &&
                     fit.peaks[1] && fit.peaks[1]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                     fit.peaks[1]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                     fit.peaks[1]->amplitude >= candBandStrongest * 0.08 &&
                     fit.peaks[2] && fit.peaks[2]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                     fit.peaks[2]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                     fit.peaks[2]->amplitude >= candBandStrongest * 0.08 &&
                     cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) >= (peaks.bin > 4.0 ? -30.0 : -1.15) &&
                     cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) <= (peaks.bin > 4.0 ? 36.0 : 18.0));
                const bool coarseEpBin = (peaks.bin > 4.0);
                const bool epPair12 =
                    (isMic && refinedHz >= 26.5 && refinedHz < 66.0 &&
                     (!decayingFromUpperNote || onsetActive) &&
                     recentTrebleHoldHops_ == 0 && !mainsLocked5060 &&
                     peaks.spectralRms >= baseGate * 2.8 &&
                     peaks.bgNoiseRatio < 0.27 && cleanPurity >= 0.56 &&
                     powAll > 1e-16 && pow1to4 >= powAll * 0.82 &&
                     lagClarity >= (strongMode ? 0.66 : 0.60) &&
                     fit.peaks[0] && fit.peaks[0]->snr >= (coarseEpBin ? 2.55 : 3.05) &&
                     fit.peaks[0]->sharpness >= (coarseEpBin ? 0.30 : 0.45) &&
                     fit.peaks[0]->amplitude >= candBandStrongest * (coarseEpBin ? 0.055 : 0.075) &&
                     fit.peaks[1] && fit.peaks[1]->snr >= 3.20 &&
                     fit.peaks[1]->sharpness >= (coarseEpBin ? 0.40 : 0.47) &&
                     fit.peaks[1]->amplitude >= std::max(candBandStrongest * 0.35, fit.peaks[0]->amplitude * 1.45) &&
                     std::abs(cents(fit.peaks[1]->hz * 0.5, fit.peaks[0]->hz)) <= (coarseEpBin ? 48.0 : 16.0) &&
                     (!fit.peaks[3] || fit.peaks[3]->amplitude < fit.peaks[1]->amplitude * 0.18) &&
                     (!fit.peaks[5] || fit.peaks[5]->amplitude < fit.peaks[1]->amplitude * 0.12));
                const bool isEpHollowBassComb = epPair23 || epPair12;
                if (refinedHz < 74.8 && isEpHollowBassComb && meanSharpness >= 0.46 &&
                    lowSupport > pendingLowPersistScore_) {
                    pendingLowPersistHz_ = refinedHz;
                    pendingLowPersistScore_ = lowSupport;
                }
                const bool persistedLowComb = (coherentLowPeriod || isEpHollowBassComb) &&
                    meanSharpness >= 0.46 && cleanPurity >= 0.50 &&
                    !decayingFromUpperNote &&
                    (lowPersistHops_ >= 2 && lowPersistHz_ > 0.0 && std::abs(cents(refinedHz, lowPersistHz_)) <= 20.0);

                const bool freeChromaticMic = (config_.stringCount == 0 && config_.lockedTargetHz <= 0.0);
                const double subCheckCeilHz = freeChromaticMic ? 74.8 : 68.0;
                if (refinedHz < subCheckCeilHz) {
                    if (!isActiveContinuation) {
                        if (refinedHz < 52.0 && freeChromaticMic) {
                            const bool deepComb = hasSubBassLadder ||
                                                  isEpHollowBassComb ||
                                                  (persistedLowComb && (recentTrebleHoldHops_ == 0 || lagClarity >= 0.68)) ||
                                                  (!decayingFromUpperNote &&
                                                   recentTrebleHoldHops_ == 0 &&
                                                   lagClarity >= 0.52 &&
                                                   ((upperHarmCnt >= 3 &&
                                                     (maxConsecutiveRun >= 3 || (coprime6Hits >= 1 && consecutiveSteps >= 1))) ||
                                                    (speakerRolled234 && !mainsLocked5060)) &&
                                                   radiatedAbove112Cnt >= 1 &&
                                                   (oddLowUpperCnt >= 1 || coprime6Hits >= 1) &&
                                                   hasUnitHarmonicGcd(fit.evidence));
                            if (!deepComb) continue;
                        } else {
                            if (freeChromaticMic && refinedHz >= 52.0 && refinedHz < 64.0 &&
                                upperHarmCnt >= 1 && !hasSubBassLadder && maxConsecutiveRun < 3 &&
                                (!fit.peaks[1] || fit.peaks[1]->snr < 2.55) &&
                                (!fit.peaks[2] || fit.peaks[2]->snr < 2.55)) {
                                continue;
                            }
                            const int reqLowUpper = (refinedHz < 52.0) ? 2 : (freeChromaticMic ? 2 : 1);
                            const bool missingOddLow = (refinedHz < 52.0 && oddLowUpperCnt == 0);
                            const double minLagSub75 = strongMode ? 0.58 : 0.54;
                            const double minLagTonal = strongMode ? 0.72 : 0.66;
                            const double minPow14    = strongMode ? 0.20 : 0.12;
                            const bool periodicSub75 = (!freeChromaticMic || lagClarity >= minLagSub75);
                            const bool hasUpperRadiation = (!strongMode && !decayingFromUpperNote &&
                                                            radiatedAbove112Cnt >= 2 && upperHarmCnt >= 3 &&
                                                            hasUnitHarmonicGcd(fit.evidence));
                            const bool hasLowAnchor = (periodicSub75 && (lowUpperHarmCnt >= reqLowUpper || hasUpperRadiation) && !missingOddLow &&
                                                       (!freeChromaticMic || (tonalHarmCnt >= 2 && (maxConsecutiveRun >= 3 || lagClarity >= minLagTonal || hasUpperRadiation))) &&
                                                       powAll > 1e-16 && (pow1to4 >= powAll * minPow14 || hasUpperRadiation));
                            const double hiMidDomRms = (peaks.musicalRms > 1e-8)
                                ? peaks.bandCleanRms(440.0, upperHz)
                                : 0.0;
                            const bool upperMidDominatedNo1to4 = (freeChromaticMic && low1to4HarmCnt == 0 &&
                                                                  peaks.musicalRms > 1e-8 &&
                                                                  (hiMidDomRms * hiMidDomRms) >= (peaks.musicalRms * peaks.musicalRms) * 0.80);
                            if (upperMidDominatedNo1to4) continue;
                            const bool allowSub75Broadband = (low1to4HarmCnt >= 1 && powAll > 1e-16 && pow1to4 >= powAll * 0.024);
                            const bool allowLadder = persistedLowComb ||
                                                     (periodicSub75 && ((refinedHz < 52.0 || !allowSub75Broadband)
                                                         ? hasSubBassLadder
                                                         : (hasSubBassLadder || hasBroadbandLadder || hasUpperRadiation)));
                            if (!hasLowAnchor && !allowLadder && !isEpHollowBassComb) {
                                const bool sineCalibrator = (refinedHz >= 52.0 && upperHarmCnt == 0 &&
                                                             lagClarity >= 0.91 && rawPurity >= 0.74 &&
                                                             cleanPurity >= 0.80 && fit.snrScore >= 11.5 &&
                                                             peaks.spectralRms >= baseGate * 4.2);
                                if (!sineCalibrator) continue;
                            }
                        }
                    } else if (lowUpperHarmCnt == 0 && maxConsecutiveRun < 2 && radiatedAbove112Cnt == 0 &&
                               (refinedHz < 52.0 || peaks.spectralRms < baseGate * 2.4)) {
                        continue;
                    }
                }
            }

            // Missing-1f verification across the entire spectrum (C0 16.35 Hz -> 6E2 82.41 Hz -> 5A2 110 Hz):
            // Accepts a low-anchored 2f/3f series, a verified Consecutive Harmonic Ladder, OR a multi-frame persisted low comb!
            const bool epHollowMissing1f = (isMic && refinedHz >= 26.5 && refinedHz < 66.0 &&
                                            hasUnitHarmonicGcd(fit.evidence) &&
                                            !(hmm_.activeHz_ >= 75.0 && !onsetActive) &&
                                            recentTrebleHoldHops_ == 0 &&
                                            !(refinedHz >= 48.5 && refinedHz <= 62.5 &&
                                              (repeatingLineWave(50.0) || repeatingLineWave(60.0))) &&
                                            peaks.bgNoiseRatio < 0.28 && cleanPurity >= 0.52 &&
                                            powAll > 1e-16 && pow1to4 >= powAll * 0.70 &&
                                            lagClarity >= (strongMode ? 0.58 : 0.50) &&
                                            fit.peaks[1] && fit.peaks[1]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                                            fit.peaks[1]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                                            fit.peaks[1]->amplitude >= candBandStrongest * 0.08 &&
                                            fit.peaks[2] && fit.peaks[2]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                                            fit.peaks[2]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                                            fit.peaks[2]->amplitude >= candBandStrongest * 0.08 &&
                                            cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) >= (peaks.bin > 4.0 ? -30.0 : -1.15) &&
                                            cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) <= (peaks.bin > 4.0 ? 36.0 : 18.0));
            const bool persistedMissing1fLow = epHollowMissing1f ||
                                               (refinedHz < 74.8 && hasUnitHarmonicGcd(fit.evidence) &&
                                                upperHarmCnt >= 2 && tonalHarmCnt >= 2 &&
                                                ((!isMic && (maxConsecutiveRun >= 2 || upperHarmCnt >= 3)) ||
                                                 (lowPersistHops_ >= 1 && lowPersistHz_ > 0.0 &&
                                                  std::abs(cents(refinedHz, lowPersistHz_)) <= 20.0)));
            const bool pllSinglePartialHold = (isActiveContinuation && !onsetActive &&
                                               hmm_.voicedHops_ >= 4 && lockIn_.isActive() &&
                                               lockIn_.maxConfidence() >= 0.46 && !lockIn_.hasPartialSurge() &&
                                               upperHarmCnt >= 1);
            const bool hasReal1f = (fit.peaks[0] && fit.peaks[0]->snr >= 2.40 &&
                                    fit.peaks[0]->amplitude >= candBandStrongest * 0.035);
            const double anchorHiMid = (prevHz >= 280.0)
                ? prevHz
                : ((hmm_.releaseAnchorHops_ > 44 && hmm_.releaseAnchorHz_ >= 280.0) ? hmm_.releaseAnchorHz_ : 0.0);
            if (!isActiveContinuation && !onsetActive && anchorHiMid >= 280.0 &&
                refinedHz >= 55.0 && refinedHz < 185.0) {
                const bool hasGenuineLow12 = (hasReal1f && fit.peaks[1] &&
                                              fit.peaks[1]->snr >= 2.65 && fit.peaks[1]->sharpness >= 0.44);
                if (!hasGenuineLow12) continue;
            }
            if (!hasReal1f) {
                if (!hasUnitHarmonicGcd(fit.evidence) && !pllSinglePartialHold) continue;
                const double anchorMid = (prevHz >= 125.0)
                    ? prevHz
                    : ((hmm_.releaseAnchorHops_ > 48 && hmm_.releaseAnchorHz_ >= 125.0) ? hmm_.releaseAnchorHz_ : 0.0);
                if (!isActiveContinuation && !onsetActive && anchorMid >= 125.0 && refinedHz >= 65.0 &&
                    ((refinedHz > anchorMid && CausalPitchHmm::isHarmonicOrSubRatio(refinedHz, anchorMid)) ||
                     (refinedHz >= anchorMid * 0.155 && refinedHz < anchorMid * 0.78 &&
                      CausalPitchHmm::isHarmonicOrSubRatio(refinedHz, anchorMid)))) {
                    continue;
                }
                const bool activeSustainHold = (isActiveContinuation && !onsetActive &&
                                                upperHarmCnt >= 2 && (tonalHarmCnt >= 2 || consecutiveSteps >= 1)) ||
                                               pllSinglePartialHold;
                const bool speakerCutLow234 = (isMic && refinedHz >= 26.0 && refinedHz < 53.0 &&
                                               fit.peaks[1] && fit.peaks[2] && fit.peaks[3] &&
                                               fit.peaks[1]->snr >= 2.40 && fit.peaks[2]->snr >= 3.40 && fit.peaks[3]->snr >= 2.85 &&
                                               fit.peaks[3]->amplitude >= fit.peaks[1]->amplitude * 2.4 &&
                                               fit.peaks[3]->amplitude >= fit.peaks[2]->amplitude * 0.08 &&
                                               lagClarity >= 0.52 &&
                                               std::abs(cents(fit.peaks[3]->hz * 0.25, fit.peaks[2]->hz / 3.0)) <= 16.0);
                const bool lowMultiOvertones = (refinedHz < 74.8 && hasUnitHarmonicGcd(fit.evidence) &&
                                                ((upperHarmCnt >= 3 && (maxConsecutiveRun >= 3 || (consecutiveSteps >= 2 && primeHits >= 1))) ||
                                                 speakerCutLow234));
                // Physical >=74.8 Hz MIC Invariant: 2f..4f (150..740 Hz) sit at peak smartphone MEMS sensitivity;
                // a candidate >=74.8 Hz with 0% energy across ALL of 1f..4f (all 4 strobe rings dark) is a 1/5..1/14 subharmonic chimera!
                if (isMic && !isActiveContinuation && refinedHz >= 74.8 &&
                    (low1to4HarmCnt == 0 || powAll <= 1e-16 ||
                     pow1to4 < powAll * (hasBuzzingHarmonicComb ? 0.008 : 0.024))) {
                    continue;
                }
                const bool verifiedLadder = persistedMissing1fLow || lowMultiOvertones ||
                                            (hasBuzzingHarmonicComb && upperHarmCnt >= 5 && coprime6Hits >= 2) ||
                                            ((refinedHz < 52.0) ? hasSubBassLadder : (hasSubBassLadder || hasBroadbandLadder));
                if (!verifiedLadder && !activeSustainHold) {
                    if (primeHits < 2 && consecutiveSteps < 2) continue;
                    if (primeHits == 1 && consecutiveSteps < 3) continue;
                    const double min23Snr = hasBuzzingHarmonicComb ? 2.55 : 2.65;
                    const double min4Snr  = hasBuzzingHarmonicComb ? 2.35 : 2.40;
                    const double min4Amp  = hasBuzzingHarmonicComb ? 0.045 : 0.055;
                    const bool hasStrong2fOr3f =
                        (fit.peaks[1] && fit.peaks[1]->snr >= min23Snr && fit.peaks[1]->amplitude >= candBandStrongest * (hasBuzzingHarmonicComb ? 0.045 : 0.085)) ||
                        (fit.peaks[2] && fit.peaks[2]->snr >= min23Snr && fit.peaks[2]->amplitude >= candBandStrongest * (hasBuzzingHarmonicComb ? 0.050 : 0.095) &&
                         ((fit.peaks[3] && fit.peaks[3]->snr >= min4Snr && fit.peaks[3]->amplitude >= candBandStrongest * min4Amp) ||
                          upperHarmCnt >= 3));
                    if (!hasStrong2fOr3f) continue;
                    if (powAll <= 1e-16 || pow1to4 < powAll * (hasBuzzingHarmonicComb ? 0.025 : 0.14)) continue;
                }
                if (!activeSustainHold &&
                    isTwoNoteDyadSuperposition(fit, fitCount, refinedHz, prevHz, lingerOldHz, hmm_.voicedHops_)) {
                    continue;
                }
            }

            // Compute Camacho & Harris (2008) SWIPE' Square-Root Compressed Prime-Comb Score:
            double posSum = 0.0;
            double negSum = 0.0;
            double highBuzzChatterPen = 0.0;
            for (std::size_t i = 0; i < maxK; ++i) {
                const int k = static_cast<int>(i + 1);
                const bool adjLadder = ((i > 0 && harmPresent[i - 1]) || (i + 1 < fitCount && harmPresent[i + 1]));
                const double baseWk = isPrimeOrUnitHarmonic(k)
                    ? 1.00
                    : ((adjLadder && hasBroadbandLadder) ? 0.72 : 0.46);
                const double wK = baseWk / std::sqrt(static_cast<double>(k));

                if (const auto* pk = fit.peaks[i]; pk && pk->snr >= 2.25) {
                    const double effCoh = (onsetActive && upperHarmCnt >= 2) ? std::max(0.62, pk->coherence) : pk->coherence;
                    const double qC = (0.28 + 0.72 * pk->sharpness) * (0.42 + 0.58 * effCoh);
                    const double snrG = std::clamp((pk->snr - 1.90) / 2.80, 0.0, 1.0);
                    posSum += wK * swipeRatio(pk->amplitude) * qC * snrG;
                }

                // Half-integer valley lobe at (k - 0.5) * f:
                const double fVal = (static_cast<double>(k) - 0.5) * refinedHz;
                const bool canExemptLingering = hasReal1f ||
                    (isMic && prevHz > 0.0 && prevHz < 68.0 &&
                     refinedHz >= 26.0 && refinedHz < 53.0 &&
                     !CausalPitchHmm::isHarmonicOrSubRatio(refinedHz * 2.0, prevHz) &&
                     upperHarmCnt >= 3 && hasUnitHarmonicGcd(fit.evidence));
                if (fVal >= lowerHz * 0.88 && fVal < upperHz) {
                    const bool isOldStringHarmonic = (canExemptLingering &&
                        matchesLingeringNoteHarmonic(fVal, refinedHz, isActiveContinuation)) ||
                        isExemptPassiveOverlapPeak(fVal);
                    if (!isOldStringHarmonic) {
                        const double valAmp = peaks.cleanAmpNearHz(fVal, 0.018);
                        const double valCont = peaks.continuumAroundHz(fVal, refinedHz * 0.28);
                        const double excessVal = std::max(0.0, valAmp - valCont * 1.30);
                        if (excessVal > effStrongest * 0.042) {
                            const double vPen = 0.86 * wK * swipeRatio(excessVal);
                            const double p0ValRef = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                            if (hasBuzzingHarmonicComb && k >= 5) {
                                highBuzzChatterPen += vPen;
                            } else if (k == 1 && refinedHz >= 880.0 && fit.peaks[0] &&
                                       fit.peaks[0]->snr >= 4.0 && p0Sharp >= 0.58 &&
                                       valAmp < p0ValRef * 0.22) {
                                // Weak 0.5*f0 sympathetic octave hum (<22% of sharp high-SNR >=880 Hz 1f) goes to capped sympathetic pool
                                highBuzzChatterPen += vPen;
                            } else {
                                negSum += vPen;
                            }
                        }
                    }
                }
            }

            // Universal Sub-Fundamental & Tight Inter-Harmonic Unexplained-Peak Penalty (over full peaks.peaks!):
            // 1. Any genuine tonal peak strictly below candidate fundamental (u < 0.945, >=64 Hz on MIC to ignore 30 Hz fans)
            //    proves refinedHz is an upper overtone (eliminating 8f=E5, 9f=F#5, 4f=A4, 3f=B3, 2f=E5 hijacks!).
            // 2. Above refinedHz (u >= 0.945), tight stiff-compensated deadzone delta > 0.055 (+-95c) catches adjacent
            //    high-order overtone neighbors like 7f (7/8 = 0.875, delta=0.125) and 9f (9/8 = 1.125, delta=0.125) around 8f!
            const double minSubCheckHz = isMic ? std::max(64.0, lowerHz * 0.95) : (lowerHz * 0.95);
            const double maxCheckHz = std::min(upperHz, refinedHz * 12.5);
            const double minSubAmp = std::max(baseGate * 0.20, effStrongest * 0.006);
            int subTonalCount = 0;
            double subTonalSqSum = 0.0;
            // Guard 46..64 Hz bass fundamentals (F#1..C2) on MIC against +1 octave (2f = 92..128 Hz) locks
            // when both coherent 0.5x fundamental (not stationary 50/60 Hz hum) and 1.5x (3f of true bass) exist:
            if (isMic && !isActiveContinuation && refinedHz >= 92.0 && refinedHz <= 136.0 &&
                !repeatingLineWave(50.0) && !repeatingLineWave(60.0)) {
                const auto* pkHalf = nearestPeak(peaks, refinedHz * 0.5, refinedHz * 0.016);
                const auto* pkThreeHalf = nearestPeak(peaks, refinedHz * 1.5, refinedHz * 0.032);
                if (pkHalf && pkHalf->hz >= 45.5 && pkHalf->snr >= 3.20 &&
                    pkHalf->sharpness >= 0.50 && pkHalf->coherence >= 0.50 &&
                    pkHalf->amplitude >= effStrongest * 0.045 &&
                    pkThreeHalf && pkThreeHalf->snr >= 2.50 && pkThreeHalf->sharpness >= 0.42) {
                    ++subTonalCount;
                    subTonalSqSum += pkHalf->amplitude * pkHalf->amplitude;
                    negSum += 1.08 * swipeRatio(pkHalf->amplitude);
                }
            }
            int midRangeCoherentSubCnt = 0;
            int lowThudBandCoherentCnt = 0;
            const double keyThudCeilHz = (refinedHz >= 2850.0) ? 880.0 : 360.0;
            if (isHighTrebleMic) {
                const double p0RefAmpPre = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                const double relFloor = (refinedHz >= 2850.0) ? 0.55 : (strongMode ? 0.018 : 0.045);
                const double minMidSnr = (refinedHz >= 2850.0) ? 4.10 : 3.15;
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < minSubCheckHz) continue;
                    if (pk.hz >= refinedHz * 0.945) break;
                    if (isExemptPassiveOverlapPeak(pk.hz)) continue;
                    if (pk.hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz)) continue;
                    if (pk.hz >= keyThudCeilHz) {
                        if (pk.snr >= minMidSnr && pk.sharpness >= 0.52 &&
                            (pk.coherence >= 0.55 || (pk.snr >= 4.80 && pk.amplitude >= p0RefAmpPre * relFloor)) &&
                            pk.amplitude >= std::max(baseGate * 0.18, p0RefAmpPre * relFloor)) {
                            ++midRangeCoherentSubCnt;
                        }
                    } else if (pk.snr >= 3.00 && pk.sharpness >= 0.50 && pk.coherence >= 0.50 &&
                               pk.amplitude >= std::max(minSubAmp, p0RefAmpPre * (strongMode ? 0.018 : 0.032))) {
                        ++lowThudBandCoherentCnt;
                    }
                }
            }
            double nonDivisorSympSubPen = 0.0;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < minSubCheckHz) continue;
                if (pk.hz > maxCheckHz) break;
                if (pk.snr < 2.45 || pk.sharpness < 0.40 || pk.amplitude < minSubAmp) continue;
                const double candP0Amp = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                const bool canExemptLingeringPk = hasReal1f ||
                    (isMic && prevHz > 0.0 && prevHz < 68.0 &&
                     refinedHz >= 26.0 && refinedHz < 53.0 &&
                     !CausalPitchHmm::isHarmonicOrSubRatio(refinedHz * 2.0, prevHz) &&
                     upperHarmCnt >= 3 && hasUnitHarmonicGcd(fit.evidence));
                if ((canExemptLingeringPk && matchesLingeringNoteHarmonic(pk.hz, refinedHz, isActiveContinuation,
                                                                          pk.amplitude, candP0Amp, upperHarmCnt)) ||
                    isExemptPassiveOverlapPeak(pk.hz) ||
                    (refinedHz >= 1850.0 && pk.hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz))) {
                    continue;
                }
                const double u = pk.hz / refinedHz;
                if (u < 0.945) {
                    if (pk.coherence < 0.40 && pk.snr < 3.5) continue;
                    const double invU = refinedHz / std::max(1.0, pk.hz);
                    const double nearSubK = std::round(invU);
                    if (refinedHz > 1150.0) {
                        const double p0RefAmp = candP0Amp;
                        const double minRelSub = (refinedHz >= 2850.0 && midRangeCoherentSubCnt == 0)
                            ? 0.55
                            : (strongMode ? 0.015 : 0.032);
                        const double minSubSnr = (refinedHz >= 2850.0 && midRangeCoherentSubCnt == 0) ? 4.10 : 3.00;
                        const bool strongOnsetSubFund = (pk.hz >= 260.0 && nearSubK >= 2.0 && nearSubK <= 12.0 &&
                                                         std::abs(invU - nearSubK) <= 0.045 &&
                                                         pk.snr >= 3.40 && pk.sharpness >= 0.48 &&
                                                         pk.amplitude >= p0RefAmp * ((nearSubK <= 3.0) ? 0.16 : 0.45));
                        // Unrelated weak resonances do not get a full
                        // subharmonic penalty against a confirmed high line.
                        if (confirmedLine && !strongOnsetSubFund && pk.snr < fit.peaks[0]->snr * 0.25) {
                            nonDivisorSympSubPen += 0.06 * swipeRatio(pk.amplitude);
                            continue;
                        }
                        if (!strongOnsetSubFund &&
                            (pk.amplitude < p0RefAmp * minRelSub ||
                             pk.snr < minSubSnr || pk.coherence < 0.50 || pk.sharpness < 0.50)) {
                            continue;
                        }
                        if (isHighTrebleMic && pk.hz < keyThudCeilHz && midRangeCoherentSubCnt == 0 &&
                            (refinedHz >= 2850.0 || lowThudBandCoherentCnt <= 2)) {
                            continue;
                        }
                    } else if (refinedHz >= 880.0) {
                        const double p0RefAmp = candP0Amp;
                        // A genuine lower fundamental whose k-th harmonic lands in [880..1150 Hz] is either:
                        //  - direct 1/2 sub-octave (nearSubK == 2) at >= 20% of 1f, or
                        //  - 1/3..1/12 sub-fundamental backed by its own 2*f_sub harmonic (distinguishing real lower notes like E4
                        //    from unplucked single-partial sympathetic harp strings ringing only at their own fundamental!).
                        bool hasOwn2fComb = false;
                        if (nearSubK >= 3.0 && nearSubK <= 12.0 && std::abs(invU - nearSubK) <= 0.045) {
                            const auto* pk2Sub = nearestPeak(peaks, pk.hz * 2.0, std::max(peaks.bin * 1.35, pk.hz * 0.032));
                            if (pk2Sub && pk2Sub->snr >= 2.85 && pk2Sub->sharpness >= 0.44 &&
                                pk2Sub->amplitude >= std::min(pk.amplitude * 0.18, p0RefAmp * 0.14)) {
                                hasOwn2fComb = true;
                            }
                        }
                        const bool verifiedSubFund =
                            (nearSubK >= 2.0 && nearSubK <= 12.0 && std::abs(invU - nearSubK) <= 0.045 &&
                             pk.snr >= 3.30 && pk.sharpness >= 0.46 &&
                             ((nearSubK == 2.0 && pk.amplitude >= p0RefAmp * 0.20) ||
                              (nearSubK >= 3.0 && hasOwn2fComb && pk.amplitude >= p0RefAmp * ((nearSubK <= 3.0) ? 0.16 : 0.35))));
                        if (!verifiedSubFund &&
                            (pk.amplitude < p0RefAmp * (strongMode ? 0.015 : 0.032) ||
                             pk.snr < 3.00 || pk.coherence < 0.50 || pk.sharpness < 0.50)) {
                            continue;
                        }
                        if (!verifiedSubFund && fit.peaks[0] && fit.peaks[0]->snr >= 3.9 && p0Sharp >= 0.58 &&
                            pk.amplitude < p0RefAmp * 0.96) {
                            nonDivisorSympSubPen += 0.06 * swipeRatio(pk.amplitude);
                            continue;
                        }
                    }
                    ++subTonalCount;
                    subTonalSqSum += pk.amplitude * pk.amplitude;
                    bool rationalSub = false;
                    for (int dSub = 2; dSub <= 24 && !rationalSub; ++dSub) {
                        const double mNear = std::round(u * static_cast<double>(dSub));
                        if (mNear >= 1.0 && mNear < static_cast<double>(dSub) &&
                            std::abs(u - mNear / static_cast<double>(dSub)) <= 0.022) {
                            rationalSub = true;
                        }
                    }
                    const double subW = rationalSub ? 0.94 : 0.64;
                    negSum += subW * swipeRatio(pk.amplitude);
                } else {
                    if (pk.snr < 3.05 || pk.amplitude < effStrongest * 0.055) continue;
                    const double nearK = std::max(1.0, std::round(u));
                    const double bEst = (isActiveContinuation && fletcher_.seeded)
                        ? (2.0 * fletcher_.alphaB * 0.00057762265)
                        : ((refinedHz < 68.0) ? 0.00012 : ((refinedHz < 155.0) ? 0.00022 : 0.00018));
                    const double stiffU = u / std::sqrt(1.0 + bEst * std::max(0.0, nearK * nearK - 1.0));
                    const double delta = std::clamp(std::abs(stiffU - std::round(stiffU)), 0.0, 0.5);
                    const double deadzone = 0.055 + ((refinedHz >= 68.0 && nearK > 7.0) ? std::min(0.065, (nearK - 7.0) * 0.011) : 0.0);
                    if (delta > deadzone) {
                        const double sinPen = std::sin(3.14159265358979323846 * delta);
                        // Strongly penalize 2/3 (or 8f/3 = 60 Hz) fractional subharmonics when a dominant peak sits right at 1.5x!
                        const double penW = (!isActiveContinuation && stiffU >= 1.43 && stiffU <= 1.57 &&
                                             pk.coherence >= 0.48 && pk.amplitude >= candBandStrongest * 0.42)
                            ? 1.18
                            : 0.50;
                        const double termPen = penW * swipeRatio(pk.amplitude) * sinPen / std::pow(nearK, 0.22);
                        if (hasBuzzingHarmonicComb && u >= 3.6) {
                            highBuzzChatterPen += termPen;
                        } else {
                            negSum += termPen;
                        }
                    }
                }
            }
            if (nonDivisorSympSubPen > 0.0) {
                negSum += std::min(nonDivisorSympSubPen, posSum * 0.24);
            }
            if (highBuzzChatterPen > 0.0) {
                negSum += std::min(highBuzzChatterPen, posSum * 0.24);
            }
            if (subTonalCount >= 3) {
                negSum += 0.68 * swipeRatio(std::sqrt(subTonalSqSum));
            }
            // Block >1150 Hz 2f/3f overtones (including 1f+2f+4f strings above 960 Hz like C6 -> C7!)
            // whenever the true fundamental is simultaneously ringing strongly in the same spectrum!
            if (isMic && refinedHz > 1150.0 && upperHarmCnt <= 1 && !isActiveContinuation && !matchesLiveOctaveUp) {
                const double p0AmpCheck = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                bool activeUpperMidHarmonicPair = false;
                for (int divK : {2, 3}) {
                    if (upperHarmCnt == 1 && divK != 2) continue;
                    const double subExpect = refinedHz / static_cast<double>(divK);
                    if (subExpect < ((upperHarmCnt == 0) ? 480.0 : 960.0)) continue;
                    const auto* subPk = nearestPeak(peaks, subExpect, std::max(peaks.bin * 1.15, subExpect * 0.022));
                    const double minAbsSub = (refinedHz >= 3200.0) ? (baseGate * 0.72) : (baseGate * 0.35);
                    if (upperHarmCnt == 0) {
                        if (subPk && subPk->snr >= ((refinedHz >= 3200.0) ? 4.10 : 3.20) && subPk->sharpness >= 0.45 &&
                            subPk->amplitude >= std::max(minAbsSub, p0AmpCheck * 0.15)) {
                            activeUpperMidHarmonicPair = true;
                            break;
                        }
                    } else {
                        if (subPk && subPk->snr >= 4.20 && subPk->sharpness >= 0.54 && subPk->coherence >= 0.50 &&
                            subPk->amplitude >= std::max(minAbsSub, p0AmpCheck * 0.65)) {
                            activeUpperMidHarmonicPair = true;
                            break;
                        }
                    }
                }
                if (activeUpperMidHarmonicPair) continue;
            }
            // Block >1150 Hz low-amplitude random 1f+2f hiss/friction peak coincidences near the noise floor
            if (isMic && refinedHz > 1150.0 && !isActiveContinuation) {
                const auto* p0Pre = fit.peaks[0];
                const auto* p1Pre = fit.peaks[1];
                const bool cleanStrongLegatoP0 = (matchesLiveLegatoTarget && peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.52);
                const double minP0SnrReq = strongMode ? (((refinedHz >= 2020.0 && peaks.bgNoiseRatio < 0.29) || cleanStrongLegatoP0) ? 3.65 : 4.50)
                                                      : ((refinedHz >= 3200.0) ? 3.45 : 3.85);
                const bool strongTrue2f = (peaks.rawHiFlatness < 0.58 && p0Pre && p0Pre->amplitude >= baseGate * 0.24 &&
                                           p1Pre && p1Pre->snr >= 4.60 && p1Pre->sharpness >= 0.56 && p1Pre->coherence >= 0.62);
                if ((!p0Pre || p0Pre->amplitude < baseGate * 0.30 || p0Pre->snr < minP0SnrReq) && !strongTrue2f) {
                    continue;
                }
            }
            // Block >1150 Hz isolated single-partial high overtone spikes (e.g. ~20f+ bridge-pick harmonics of open bass strings!),
            // broadband cloth/paper rustling, and pharyngeal breath/sigh ripples (hfl >= 0.56 & 280..950 Hz continuum),
            // while passing genuine D6..C8 piano/wind treble notes over <250 Hz wooden keybed/stand thuds!
            const bool hasStrongTreble2f = (peaks.rawHiFlatness < 0.58 && upperHarmCnt >= 1 &&
                                            fit.peaks[0] && fit.peaks[0]->amplitude >= baseGate * 0.30 &&
                                            fit.peaks[1] && fit.peaks[1]->snr >= 4.60 &&
                                            fit.peaks[1]->sharpness >= 0.56 && fit.peaks[1]->coherence >= 0.62);
            if (isMic && refinedHz >= 880.0 && refinedHz <= 1150.0 && upperHarmCnt == 0 && !hasStrongTreble2f && !isActiveContinuation) {
                const auto* p0Mid = fit.peaks[0];
                if (p0Mid) {
                    const double localNb815 = std::max(1e-9, peaks.bandCleanRms(
                        refinedHz * 0.86, std::min(upperHz, refinedHz * 1.16)));
                    const double aboveBandSq = std::pow(peaks.bandCleanRms(std::max(1150.0, refinedHz * 1.18), upperHz), 2.0);
                    double ownOverPow = 0.0;
                    for (std::size_t hi = 1; hi < fitCount; ++hi) {
                        if (fit.peaks[hi] && fit.peaks[hi]->hz >= std::max(1150.0, refinedHz * 1.18)) {
                            ownOverPow += fit.peaks[hi]->amplitude * fit.peaks[hi]->amplitude;
                        }
                    }
                    const double nonHarmAboveHiss = std::sqrt(std::max(0.0, aboveBandSq - ownOverPow * 1.35 - exemptAbove1150Sq * 2.0));
                    const double minNbConc = (peaks.bin > 8.0) ? 0.43 : 0.53;
                    if ((p0Mid->amplitude / localNb815) < minNbConc ||
                        ((p0Mid->amplitude / localNb815) < 0.66 && (peaks.bgNoiseRatio >= 0.14 || peaks.rawHiFlatness >= 0.42) &&
                         nonHarmAboveHiss >= p0Mid->amplitude * 0.45) ||
                        ((peaks.bgNoiseRatio >= 0.15 || peaks.rawHiFlatness >= 0.44) &&
                         nonHarmAboveHiss >= p0Mid->amplitude * (strongMode ? 0.58 : 0.65))) {
                        continue;
                    }
                }
            }
            if (isMic && refinedHz > 1150.0 && !hasStrongTreble2f && !isActiveContinuation) {
                const double lowBodyRms = peaks.bandCleanRms(68.0, 620.0);
                const double highSpikeCeil = std::max(2600.0, std::min(upperHz, refinedHz * 1.30));
                const double highSpikeRms = std::max(1e-9, peaks.bandCleanRms(1150.0, highSpikeCeil));
                const auto* p0 = fit.peaks[0];
                if (!p0 || p0->amplitude < baseGate * 0.30) continue;
                const double localNbRms = std::max(1e-9, peaks.bandCleanRms(
                    std::max(900.0, refinedHz * 0.88), std::min(upperHz, refinedHz * 1.14)));
                if ((peaks.bgNoiseRatio >= 0.24 && peaks.rawHiFlatness >= 0.60 &&
                     (p0->amplitude / localNbRms) < 0.50 && p0->snr < 6.00) ||
                    (peaks.bgNoiseRatio >= 0.40 && peaks.rawHiFlatness >= 0.70 && p0->snr < 6.40)) {
                    continue;
                }
                const double keyThudLowRms = peaks.bandCleanRms(68.0, 250.0);
                const double breathFormantRms = peaks.bandCleanRms(280.0, 950.0);
                if (strongMode && peaks.bgNoiseRatio >= 0.19 && peaks.rawHiFlatness >= 0.56 &&
                    keyThudLowRms < breathFormantRms * 2.20 && p0->snr < 8.20) {
                    continue;
                }
                const bool extremeMidRumbleOverTinyTreble = (peaks.rawHiFlatness >= 0.58 &&
                                                             peaks.bgNoiseRatio >= 0.12 &&
                                                             keyThudLowRms < breathFormantRms * 1.35 &&
                                                             breathFormantRms > highSpikeRms * 10.0 &&
                                                             p0->amplitude < breathFormantRms * 0.035 &&
                                                             p0->snr < 5.50);
                const bool nearGateMicroFlicker = (peaks.musicalRms < baseGate * 4.8);
                const bool midContinuumDominated = extremeMidRumbleOverTinyTreble ||
                                                   ((!onsetActive || peaks.rawHiFlatness >= 0.56 || nearGateMicroFlicker) &&
                                                    peaks.bgNoiseRatio >= 0.19 &&
                                                    keyThudLowRms < breathFormantRms * (peaks.rawHiFlatness >= 0.56 ? 2.45 : 1.65) &&
                                                    breathFormantRms > highSpikeRms * (peaks.rawHiFlatness >= 0.56 ? 1.55 : 2.10) &&
                                                    p0->amplitude < breathFormantRms * (peaks.rawHiFlatness >= 0.56 ? 0.34 : 0.30) &&
                                                    p0->snr < (peaks.rawHiFlatness >= 0.56 ? 10.50 : 8.50));
                if (midContinuumDominated) {
                    continue;
                }
                const double p0RefAmp = p0 ? p0->amplitude : effStrongest;
                int subRawLowCount = 0;
                int coherentLowTonalCnt = 0;
                int midAbove360TonalCnt = 0;
                const double coherentLowCeil = refinedHz * 0.89;
                for (const auto& pk : peaks.peaks) {
                    if (pk.hz < minSubCheckHz) continue;
                    if (pk.hz >= refinedHz * 0.89) break;
                    if (isExemptPassiveOverlapPeak(pk.hz)) continue;
                    if (refinedHz >= 1850.0 && pk.hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz)) continue;
                    if (pk.snr >= 2.05 && pk.sharpness >= 0.34 &&
                        pk.amplitude >= std::max(gate_ * 0.045, effStrongest * 0.0035)) {
                        ++subRawLowCount;
                        if (pk.hz <= coherentLowCeil &&
                            pk.amplitude >= std::max(gate_ * 0.075, p0RefAmp * (strongMode ? 0.015 : 0.028)) &&
                            pk.snr >= 3.00 && pk.sharpness >= 0.50 && pk.coherence >= 0.50) {
                            ++coherentLowTonalCnt;
                        }
                        // Any sharp high-SNR musical overtone in [keyThudCeilHz, 0.89*f0) (even during onset before phase coherence settles,
                        // e.g. adjacent high-order string partials below a dominant upper harmonic!) cannot be a wooden keybed/hammer-rail thud!
                        if (pk.hz >= keyThudCeilHz && pk.hz <= coherentLowCeil &&
                            pk.amplitude >= std::max(gate_ * 0.16, p0RefAmp * ((refinedHz >= 2850.0) ? 0.55 : 0.065)) &&
                            pk.snr >= ((refinedHz >= 2850.0) ? 4.10 : 3.25) && pk.sharpness >= 0.50) {
                            ++midAbove360TonalCnt;
                        }
                    }
                }
                const double rawHiTrebleRms2 = peaks.bandCleanRms(std::max(750.0, refinedHz * 0.65), upperHz);
                const double hiTrebleRms = std::max(1e-9, std::sqrt(std::max(0.0, rawHiTrebleRms2 * rawHiTrebleRms2 - exemptHiTrebleBandSq)));
                const double minHiToLoRatio = (refinedHz >= 2850.0) ? 0.0045 : ((refinedHz >= 2000.0) ? 0.0090 : 0.022);
                const bool cleanStrongLegatoGen = (matchesLiveLegatoTarget && peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.52);
                const double minGenSnr = strongMode ? (((refinedHz >= 2020.0 && peaks.bgNoiseRatio < 0.29) || cleanStrongLegatoGen) ? 3.65 : ((peaks.bgNoiseRatio >= 0.32) ? 6.40 : 4.72)) : ((refinedHz >= 3200.0) ? 3.45 : 3.85);
                const double minGenSharp = (refinedHz >= 3200.0) ? 0.56 : 0.60;
                const bool strongSubGuardOk = !strongMode || subRawLowCount <= 2 || (refinedHz >= 2850.0 && midAbove360TonalCnt == 0) || (p0 && p0->snr >= 7.2);
                const bool cleanDiscreteHiPeak = ((harmRms / hiTrebleRms) >= 0.56) ||
                                                 (isHighTrebleMic && (harmRms / hiTrebleRms) >= 0.24 &&
                                                  p0 && p0->snr >= minGenSnr &&
                                                  p0->amplitude >= maxOtherHiPeakAmp * 0.76);
                const bool noMidOvertoneComb = (midRangeCoherentSubCnt == 0 && midAbove360TonalCnt == 0 &&
                                                (refinedHz >= 2850.0 || lowThudBandCoherentCnt <= (strongMode ? 1 : 2)));
                const double minOnsetSnr = strongMode ? ((refinedHz >= 2600.0) ? 4.9 : 5.7) : ((refinedHz >= 2850.0) ? 4.8 : 5.6);
                const double minOnsetSharp = (refinedHz >= 2850.0) ? 0.60 : 0.64;
                const bool pureHighOverKeyThud = (refinedHz >= 2300.0 && subTonalCount == 0 && p0 &&
                                                  (!strongMode || p0->snr >= 4.7) && p0->snr >= 4.5 &&
                                                  p0->coherence >= 0.65 && p0->sharpness >= 0.65 &&
                                                  p0->amplitude >= baseGate * 0.42);
                const bool genuineTrebleNote = (p0 && p0->snr >= minGenSnr && p0->sharpness >= minGenSharp &&
                                                strongSubGuardOk &&
                                                (p0->coherence >= 0.50 || (onsetActive && p0->snr >= minOnsetSnr && p0->sharpness >= minOnsetSharp)) &&
                                                cleanDiscreteHiPeak &&
                                                noMidOvertoneComb && subTonalCount <= 1 &&
                                                (pureHighOverKeyThud ||
                                                 highSpikeRms >= lowBodyRms * minHiToLoRatio ||
                                                 (p0->snr >= minGenSnr + 0.8 && p0->coherence >= 0.68 && p0->amplitude >= lowBodyRms * 0.0035)));
                // Distinguish a persistent isolated treble line above the
                // keybed transient from an actual coherent lower comb.
                const bool independentTreble = confirmedLine && cleanDiscreteHiPeak && subTonalCount <= 1;
                if (!genuineTrebleNote && !independentTreble &&
                    (subTonalCount >= 2 || subRawLowCount >= 1 || lowBodyRms >= highSpikeRms * 0.14)) {
                    continue;
                }
            }

            double combScore = std::max(0.0, posSum - negSum);
            if (confirmedLine && fit.peaks[0] && subTonalCount <= 1 &&
                ((refinedHz >= 3200.0 && fit.peaks[0]->snr >= 8.5 &&
                  fit.peaks[0]->coherence >= 0.88 && fit.peaks[0]->sharpness >= 0.80) ||
                 (refinedHz >= 2300.0 && fit.peaks[0]->snr >= 5.20 &&
                  fit.peaks[0]->coherence >= 0.72 && fit.peaks[0]->sharpness >= 0.62 &&
                  peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.66))) {
                const double hiBandRef = std::max(1e-6, peaks.bandCleanRms(
                    refinedHz * 0.88, std::min(upperHz, refinedHz * 1.12)));
                const double localRatio = std::clamp(fit.peaks[0]->amplitude / (hiBandRef * 1.08), 0.0, 1.0);
                combScore = std::max(combScore, 0.62 * localRatio);
            }
            if (combScore <= 0.05) continue;

            // Gate lag clarity by spectral comb support; derive comb-backed periodicity for >=815 Hz treble
            // (where sympathetic lower strings swamp wideband 12 kHz NSDF) and verified multi-harmonic buzzing strings!
            const double combGate = std::clamp(combScore / 0.34, 0.10, 1.0);
            const double synLag = std::clamp(combScore * 0.96, 0.0, 0.98);
            const bool cleanHighSinusoid815 = (refinedHz >= 880.0 && refinedHz <= 1150.0 && fit.peaks[0] &&
                                               fit.peaks[0]->snr >= 3.85 && p0Sharp >= 0.58);
            const double buzzCombLagFloor = hasBuzzingHarmonicComb
                ? std::min(0.74, combScore * 0.88 + 0.04 * std::min(6, std::max(2, upperHarmCnt)))
                : 0.0;
            const double effLagTerm = (refinedHz > 1150.0)
                ? synLag
                : (cleanHighSinusoid815
                    ? std::max(lagClarity * combGate, synLag)
                    : ((refinedHz > 880.0)
                        ? std::max(lagClarity * combGate, synLag * ((refinedHz - 880.0) / 270.0))
                        : std::max(lagClarity * combGate, buzzCombLagFloor)));
            const double effClarity = (refinedHz > 1150.0)
                ? std::clamp(0.48 + fit.snrScore * 0.05, 0.55, 0.98)
                : (cleanHighSinusoid815
                    ? std::clamp(0.48 + fit.snrScore * 0.05, 0.58, 0.98)
                    : (hasBuzzingHarmonicComb
                        ? std::max(effLagTerm, std::clamp(0.46 + combScore * 0.44, 0.0, 0.92))
                        : std::max(effLagTerm, std::clamp(0.32 + combScore * 0.42, 0.0, 0.90))));

            double totalScore = 1.70 * combScore +
                                1.25 * effLagTerm +
                                0.12 * std::min(15.0, fit.snrScore) * combGate;

            // Fresh pluck onset bonus for newly excited string (never for the old string we just left!)
            const bool isJustLeftOldNote = (lingerOldHz > 0.0 && std::abs(cents(refinedHz, lingerOldHz)) <= 65.0);
            const bool reStrikeOfActiveSub55Bass = (isMic && prevHz >= 26.0 && prevHz < 54.0 &&
                                                    refinedHz <= 165.0 &&
                                                    CausalPitchHmm::isUpperIntegerOvertone(refinedHz, prevHz) &&
                                                    nearestPeak(peaks, prevHz * 4.0, std::max(peaks.bin * 0.5, prevHz * 0.08)) != nullptr);
            const bool dominantNewFundamentalOnImpact = (onsetActive && !reStrikeOfActiveSub55Bass &&
                                                         ((refinedHz > prevHz * 1.80 &&
                                                           fit.peaks[0] && fit.peaks[0]->amplitude >= effStrongest * 0.28 &&
                                                           upperHarmCnt >= 1) ||
                                                          (prevHz > 900.0 && refinedHz < prevHz * 0.56 &&
                                                           hasReal1f &&
                                                           (upperHarmCnt >= 2 || (refinedHz >= 700.0 && upperHarmCnt >= 1)))));
            const bool bandLimitedSingleTreble = (refinedHz > 2300.0 && hasReal1f && fit.peaks[0] &&
                                                  fit.peaks[0]->snr >= ((strongMode && refinedHz < 2600.0) ? 4.4 : 4.0) &&
                                                  fit.peaks[0]->sharpness >= 0.58 && subTonalCount == 0);
            if (onsetActive && prevHz > 0.0 && !isActiveContinuation && !isJustLeftOldNote &&
                (!CausalPitchHmm::isIntegerHarmonicOrSub(refinedHz, prevHz) || dominantNewFundamentalOnImpact) &&
                (hasReal1f || upperHarmCnt >= 3 || hasBroadbandLadder) &&
                (tonalHarmCnt >= 2 || bandLimitedSingleTreble)) {
                totalScore += 0.52;
            }

            const int stateIdx = resolveHmmStateIndex(refinedHz, matchedStr);
            auto& slot = outStates[static_cast<std::size_t>(stateIdx)];
            if (!slot.valid || totalScore > slot.score) {
                slot.valid = true;
                slot.stateIdx = stateIdx;
                slot.matchedString = matchedStr;
                slot.hz = refinedHz;
                slot.targetHz = targetHz;
                slot.score = totalScore;
                slot.clarity = std::clamp(effClarity, 0.0, 1.0);
                slot.snrProm = std::clamp(fisherSum / (fisherSum + 14.0), 0.02, 1.0);
            }
            if (refinedHz < 1145.0 && (upperHarmCnt >= 2 || hasBuzzingHarmonicComb || (refinedHz >= 700.0 && upperHarmCnt >= 1 && hasReal1f)) && (hasUnitHarmonicGcd(fit.evidence) || hasReal1f) &&
                (lagClarity >= 0.46 || hasBroadbandLadder || hasBuzzingHarmonicComb) && totalScore > bestMultiHarmLowScore) {
                bestMultiHarmLowScore = totalScore;
            }
        }
        // If a genuine multi-harmonic periodic note (<950 Hz, e.g. guitar 6E2..1E4) is decisively resolved in this frame,
        // suppress isolated <2850 Hz single-partial overtone spikes (e.g. 4f=E6 on 1E4, 21f=A6 on 6E2)!
        if (isMic && bestMultiHarmLowScore >= (strongMode ? 1.55 : 1.85)) {
            for (auto& st : outStates) {
                if (!st.valid || st.hz <= 1150.0 || st.hz >= 2850.0) continue;
                if (prevHz > 0.0 && std::abs(cents(st.hz, prevHz)) <= 62.0) continue;
                if (legatoTargetHz > 0.0 && std::abs(cents(st.hz, legatoTargetHz)) <= 48.0) continue;
                const Fit hiFit = fitAt(st.hz, peaks, 4);
                const bool hasReal2f = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.80 &&
                                        hiFit.peaks[0] && hiFit.peaks[1]->amplitude >= hiFit.peaks[0]->amplitude * 0.05);
                if (!hasReal2f) {
                    st = SwipeCandidate{};
                }
            }
        }
    }

    // An isolated treble tone may have only 1f inside the decimated
    // bandwidth. Check its phase in disjoint half-hop Hann blocks. Folding
    // a phase reversal modulo pi makes a symmetric beating null a change
    // of sign, not a pitch step. Reject low-energy blocks and require a
    // majority of matching slopes close to the current spectral line.
    bool trebleCarrier(double guide, double gate, double& hz) const noexcept {
        const std::size_t n = hop_ / 2;
        if (n < 32 || end_ < 6 * n) return false;
        const double step = tau * guide / rate_;
        const double c = std::cos(step), s = std::sin(step);
        const double cw = std::cos(tau / n), sw = std::sin(tau / n);
        double cr = 1.0, si = 0.0, prevRe = 0.0, prevIm = 0.0;
        std::array<double, 5> slopes{};
        unsigned count = 0;
        bool prevGood = false;
        for (std::size_t b = 0; b < 6; ++b) {
            double re = 0.0, im = 0.0, power = 0.0, wr = 1.0, wi = 0.0;
            const auto start = end_ - (6 - b) * n;
            for (std::size_t j = 0; j < n; ++j) {
                const double x = ring_[(start + j) & (ringSize - 1)];
                const double v = (1.0 - wr) * x;
                re += v * cr;
                im -= v * si;
                power += v * x;
                const double next = cr * c - si * s;
                si = cr * s + si * c;
                cr = next;
                const double nextW = wr * cw - wi * sw;
                wi = wr * sw + wi * cw;
                wr = nextW;
            }
            const double p = re * re + im * im;
            const bool good = p > 0.20 * n * power && p > 0.04 * n * n * gate * gate;
            if (good && prevGood) {
                const double dot = re * prevRe + im * prevIm;
                const double cross = im * prevRe - re * prevIm;
                const double angle = std::atan2(dot < 0.0 ? -cross : cross, std::abs(dot));
                slopes[count++] = guide + angle * rate_ / (tau * n);
            }
            prevGood = good;
            prevRe = re;
            prevIm = im;
        }
        if (count < 3) return false;
        auto mid = slopes.begin() + count / 2;
        std::nth_element(slopes.begin(), mid, slopes.begin() + count);
        double sum = 0.0;
        unsigned agree = 0;
        for (unsigned i = 0; i < count; ++i) {
            if (std::abs(cents(slopes[i], *mid)) <= 0.35) {
                sum += slopes[i];
                ++agree;
            }
        }
        if (agree < 3 || std::abs(cents(*mid, guide)) > 4.0) return false;
        hz = sum / agree;
        return true;
    }

    struct SustainPhase {
        double cents = 0.0;
        unsigned inliers = 0, crests = 0;
    };

    // At a beat minimum the FFT centroid moves even when the phases of the
    // underlying partials do not. One vote per resolved carrier prevents one
    // loud, beating partial from outweighing the others. This is measurement
    // validation, not permission to open the tracking bandwidth.
    SustainPhase sustainPhase(double target) const noexcept {
        SustainPhase result;
        if (noteTrackHops_ < 10 || semitoneOverlapHops_ > 0 || !lockIn_.isActive()) return result;
        constexpr auto N = LockInStrobeBank::kTrackHarmonics;
        std::array<double, N> values{};
        std::array<bool, N> crest{};
        unsigned n = 0;
        for (std::size_t i = 0; i < N; ++i) {
            if (lockIn_.trackConfidence(i) < 0.60 || lockIn_.trackCnr(i) < 4.0 ||
                lockIn_.trackHz(i) <= 0.0) continue;
            const double val = lockIn_.trackCentsRelativeTo(i, target) - fletcher_.stretchAtOrder(i);
            if (std::abs(val - monoKalman_.x) > 32.0) continue;
            values[n] = val;
            crest[n++] = lockIn_.trackOnSlewCrest(i);
        }
        if (n < 3) return result;
        auto sorted = values;
        const auto mid = sorted.begin() + n / 2;
        std::nth_element(sorted.begin(), mid, sorted.begin() + n);
        const double center = *mid;
        const double radius = target < 68.0 ? 0.70 : 0.48;
        for (unsigned i = 0; i < n; ++i) {
            if (std::abs(values[i] - center) > radius) continue;
            result.cents += values[i];
            ++result.inliers;
            if (crest[i]) ++result.crests;
        }
        if (result.inliers < 3 || result.inliers * 2 <= n) return {};
        result.cents /= result.inliers;
        return result;
    }

    double stepQuadraturePitchLoop(const SwipeCandidate& cand,
                                   double prelimTarget,
                                   const PeakFrame& activePeaks,
                                   double noiseFloorRms,
                                   double baseGate,
                                   bool sameNoteTrack,
                                   bool onsetActive) noexcept {
        const bool isMic = (config_.inputProfile == InputProfile::mic);
        const double dt = std::max(0.005, static_cast<double>(hop_) / rate_);
        const double spectralRms = activePeaks.spectralRms;
        const double carrierBandRms = (prelimTarget > 0.0)
            ? std::max(1e-8, activePeaks.bandCleanRms(prelimTarget * 0.82, std::min(rate_ * 0.45, prelimTarget * 6.4)))
            : spectralRms;

        if (!sameNoteTrack || lastMonoHz_ <= 0.0 || !monoKalman_.initialized) {
            const double recentOldHz = (hmm_.prevNoteHz_ > 0.0) ? hmm_.prevNoteHz_
                                     : ((hmm_.releaseAnchorHops_ > 44u) ? hmm_.releaseAnchorHz_ : 0.0);
            const bool fromAdjacentSemitone =
                (recentOldHz > 0.0 && prelimTarget > 0.0 &&
                 std::abs(cents(prelimTarget, recentOldHz)) > 55.0 &&
                 std::abs(cents(prelimTarget, recentOldHz)) <= 145.0);
            if (fromAdjacentSemitone) {
                acqCount_ = 0;
            }
            double seedHz = cand.hz;
            double relaxDeBiasCents = 0.0;
            if (acqCount_ >= 2 && std::abs(cents(acqBuf_[acqCount_ - 1], cand.hz)) <= 18.0) {
                const std::size_t n = std::min(acqCount_, acqBuf_.size());
                const double firstHz = acqBuf_[0];
                const double lastAcqHz = acqBuf_[n - 1];
                std::array<double, 4> tmp{};
                for (std::size_t k = 0; k < n; ++k) tmp[k] = acqBuf_[k];
                // Four entries at most; keep the partial range explicit for strict GCC builds.
                for (std::size_t k = 1; k < n; ++k) {
                    const double value = tmp[k];
                    std::size_t j = k;
                    while (j > 0 && tmp[j - 1] > value) {
                        tmp[j] = tmp[j - 1];
                        --j;
                    }
                    tmp[j] = value;
                }
                if (n == 2) {
                    seedHz = (cents(firstHz, lastAcqHz) > 0.8 && cents(lastAcqHz, prelimTarget > 0.0 ? prelimTarget : lastAcqHz) > -6.0)
                        ? std::sqrt(tmp[0] * tmp[1])
                        : tmp[1];
                } else {
                    seedHz = (cents(firstHz, lastAcqHz) > 0.8) ? tmp[n / 3] : tmp[n / 2];
                }
                if ((fletcher_.seeded && fletcher_.alphaB > 0.15 && cents(seedHz, cand.hz) > 1.5) ||
                    (cand.snrProm >= 0.55 && cents(seedHz, cand.hz) < -2.2)) {
                    seedHz = cand.hz;
                }
                const double rawSeedC = (prelimTarget > 0.0) ? cents(seedHz, prelimTarget) : 0.0;
                const double dropCents = cents(firstHz, lastAcqHz);
                if (dropCents > 0.20 && rawSeedC > 2.2) {
                    relaxDeBiasCents = std::min(rawSeedC * 0.80, std::clamp(dropCents * 1.65, 0.0, 8.0));
                }
            }
            acqCount_ = 0;
            double initC = ((prelimTarget > 0.0) ? cents(seedHz, prelimTarget) : 0.0) - relaxDeBiasCents;
            double hop1LockC = 0.0, hop1LockW = 0.0;
            if (prelimTarget > 0.0 && lockIn_.isActive() &&
                lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, hop1LockC, hop1LockW)) {
                if (isMic && prelimTarget < 105.0) {
                    double bestUpper = 0.0;
                    for (std::size_t m = 1; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                        bestUpper = std::max(bestUpper, lockIn_.trackConfidence(m));
                    }
                    if (bestUpper < 0.42) hop1LockW = 0.0;
                }
                if (cand.snrProm >= 0.60 && hop1LockC < initC - 2.5) {
                    hop1LockW = 0.0;
                }
                if (hop1LockW >= 0.32 && std::abs(hop1LockC - initC) <= 38.0) {
                    const double w0 = std::clamp(hop1LockW * 0.64, 0.0, 0.60);
                    initC = (1.0 - w0) * initC + w0 * hop1LockC;
                }
            }
            const double pllSeedRms = lockIn_.compositeCarrierRms();
            const bool highSnrSeed = (spectralRms >= baseGate * 3.2);
            const double seedCarrierAmp = highSnrSeed
                ? ((pllSeedRms > 1e-7) ? std::max(pllSeedRms, carrierBandRms * 0.35) : (carrierBandRms * 0.55))
                : ((pllSeedRms > 1e-7) ? std::max(pllSeedRms, spectralRms * 0.20) : (spectralRms * 0.35));
            filtTargetHz_ = prelimTarget;
            monoKalman_.seed(initC, seedCarrierAmp, 1.8);
            for (auto& hk : harmKalman_) hk.reset();
            pitchHist_.fill(initC);
            pitchHistCount_ = 1;
            pitchHistHead_ = 1;
            noteTrackHops_ = 1;
            repluckClampHops_ = 0;
            pegCatchupHops_ = 0;
            slowPegVotes_ = 0;
            lastSlowPegDelta_ = 0.0;
            lastPegSlew01_ = 0.0;
            return (prelimTarget > 0.0) ? (prelimTarget * std::exp2(initC / 1200.0)) : seedHz;
        }

        // Re-target smoothly if Chromatic peg bend stepped into adjacent semitone or A4 reference changed
        if (filtTargetHz_ > 0.0 && prelimTarget > 0.0 && prelimTarget != filtTargetHz_) {
            const double shiftC = cents(filtTargetHz_, prelimTarget);
            monoKalman_.shiftReference(shiftC);
            for (double& v : pitchHist_) v += shiftC;
            filtTargetHz_ = prelimTarget;
        }

        double rawHz = cand.hz;
        if (std::abs(cents(rawHz, lastMonoHz_)) > 18.0 && cand.clarity < 0.56) {
            rawHz = lastMonoHz_;
        }

        const auto phase = sustainPhase(prelimTarget);
        double trebleHz = 0.0;
        const auto* treblePeak = (prelimTarget >= 880.0 && noteTrackHops_ >= 8 &&
            semitoneOverlapHops_ == 0)
            ? nearestStiffPeak(activePeaks, cand.hz, 1.0) : nullptr;
        const double minTrebleCarrierSnr = (config_.noiseSuppression == NoiseSuppression::strong) ? 5.2 : 8.0;
        const bool cleanTreble = treblePeak && treblePeak->snr >= minTrebleCarrierSnr &&
            treblePeak->amplitude >= baseGate * 0.50 &&
            trebleCarrier(treblePeak->hz, baseGate, trebleHz);
        const bool phaseAgrees = cleanTreble || phase.inliers >= 3;
        // A rising envelope alone is not another pluck. Keep the original
        // clamp for ambiguous attacks; release it on independent agreement.
        if (phaseAgrees) repluckClampHops_ = 0;
        else if (onsetActive && noteTrackHops_ > 14) repluckClampHops_ = 9u;

        double preLockCents = cleanTreble ? cents(trebleHz, prelimTarget) : phase.cents;
        double preLockWeight = phaseAgrees ? 0.96 : 0.0;
        const bool preValidLock = phaseAgrees ||
            (noteTrackHops_ >= 2 && repluckClampHops_ == 0 && lockIn_.isActive() &&
             lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, preLockCents, preLockWeight));
        // In a common envelope null, every usable mode has fallen off
        // its crest. Do not carry the preceding turn's open bandwidth into
        // the phase reversal. A new verified motion can re-arm it normally.
        const bool commonNull = !cleanTreble && phase.crests == 0 &&
            (phaseAgrees || (pegCatchupHops_ > 0 && prelimTarget < 880.0)) &&
            !lockIn_.trackOnSlewCrest(0) && !lockIn_.trackOnSlewCrest(1) &&
            !lockIn_.trackOnSlewCrest(2);
        if (commonNull) pegCatchupHops_ = 0;
        const double pllPegSlew = commonNull ? 0.0 : lockIn_.pegSlewStrength();
        if (pllPegSlew >= 0.65) {
            pegCatchupHops_ = 14u; // Keep Kalman convergence open for ~330ms after peg stops until state lands!
            slowPegVotes_ = 0;
        } else if (pegCatchupHops_ > 0) {
            --pegCatchupHops_;
        } else if (preValidLock && noteTrackHops_ >= (cleanTreble ? 10u : 16u) &&
                   (!onsetActive || phase.crests >= 3 || cleanTreble) && preLockWeight >= 0.52 &&
                   (!lockIn_.hasPartialSurge() || phase.crests >= 3 || cleanTreble) &&
                   spectralRms >= baseGate * 1.45) {
            // Dual-domain (FFT peak + PLL phase) slow/late-decay peg consensus:
            // Requires non-beating envelope crest + tight FFT-vs-PLL agreement across consecutive hops.
            int cleanCrestTracks = 0;
            for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                if (lockIn_.trackConfidence(m) >= 0.48 && lockIn_.trackOnSlewCrest(m)) {
                    ++cleanCrestTracks;
                }
            }
            const double rawCandC = cents(cand.hz, prelimTarget);
            const double deltaPll = preLockCents - monoKalman_.x;
            const double deltaSpec = rawCandC - monoKalman_.x;
            const double dist = std::abs(deltaPll);
            const bool loneMicPartial = (isMic && cleanCrestTracks == 1);
            const bool strongSustainSnr = (spectralRms >= baseGate * 3.2);
            const double minSlowDist = (strongSustainSnr && (phase.crests >= 3 || cleanTreble)) ? 0.58 :
                                       (loneMicPartial ? 2.85 : 1.35);
            const double minSlowClarity = loneMicPartial ? 0.78 : 0.56;
            const double agreeTol = loneMicPartial
                ? std::clamp(0.24 + 0.12 * dist, 0.28, 0.85)
                : std::clamp(0.32 + 0.18 * dist, 0.38, 1.45);
            const bool dualDomain = cleanCrestTracks >= 1 && deltaPll * deltaSpec > 0.0 &&
                std::abs(rawCandC - preLockCents) <= agreeTol &&
                cand.snrProm >= (loneMicPartial ? 0.45 : 0.22) && cand.clarity >= minSlowClarity &&
                (!loneMicPartial || lockIn_.trackAtCrest(0) || lockIn_.trackAtCrest(1));
            const bool trebleMove = cleanTreble && deltaPll * deltaSpec > 0.0 &&
                std::abs(rawCandC - preLockCents) <= std::min(2.4, 0.36 + 0.32 * dist);
            const bool multipleCrests = strongSustainSnr && phase.crests >= 4 && dist <= 18.0;
            if (dist >= minSlowDist && dist <= 48.0 && (dualDomain || trebleMove || multipleCrests)) {
                const bool stagnantWhisperTail = (hmm_.voicedPeakRms_ < baseGate * 18.0 &&
                                                  spectralRms < baseGate * 1.85 && dist < 2.20 &&
                                                  slowPegVotes_ >= 1u &&
                                                  std::abs(preLockCents - lastSlowPreLockCents_) < 0.035);
                if (deltaPll * lastSlowPegDelta_ <= 0.0 || dist + 0.20 < std::abs(lastSlowPegDelta_)) {
                    slowPegVotes_ = 1u;
                } else if (!stagnantWhisperTail) {
                    ++slowPegVotes_;
                }
                lastSlowPreLockCents_ = preLockCents;
                lastSlowPegDelta_ = deltaPll;
                const unsigned needVotes = (trebleMove || multipleCrests ||
                                            (cleanCrestTracks >= 2 && dist >= 2.2)) ? 3u
                                          : ((cleanCrestTracks >= 2) ? 4u : 5u);
                if (slowPegVotes_ >= needVotes) {
                    pegCatchupHops_ = 11u;
                    slowPegVotes_ = 0u;
                }
            } else {
                slowPegVotes_ = 0u;
                lastSlowPegDelta_ = 0.0;
            }
        } else {
            slowPegVotes_ = 0u;
            lastSlowPegDelta_ = 0.0;
        }
        const bool pegActiveOrCatchingUp = (semitoneOverlapHops_ == 0) && ((pllPegSlew >= 0.35) || (pegCatchupHops_ > 0));

        double detCents = cents(rawHz, prelimTarget);
        if (repluckClampHops_ > 0) {
            --repluckClampHops_;
            detCents = std::clamp(detCents, monoKalman_.x - 1.60, monoKalman_.x + 0.95);
        } else if (noteTrackHops_ <= 5 && detCents > monoKalman_.x + 1.10) {
            detCents = monoKalman_.x + 1.10;
        } else if (!onsetActive && noteTrackHops_ > 18 && spectralRms < baseGate * 2.2 &&
                   !pegActiveOrCatchingUp &&
                   (cand.snrProm < 0.42 || lockIn_.maxConfidence() < 0.48)) {
            detCents = std::clamp(detCents, monoKalman_.x - 0.85, monoKalman_.x + 0.85);
        }

        pitchHist_[pitchHistHead_] = detCents;
        pitchHistHead_ = (pitchHistHead_ + 1) % pitchHist_.size();
        if (pitchHistCount_ < pitchHist_.size()) ++pitchHistCount_;
        if (noteTrackHops_ < 10000) ++noteTrackHops_;

        double medCents = detCents;
        if (pitchHistCount_ >= 3) {
            const double a = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 1) % pitchHist_.size()];
            const double b = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 2) % pitchHist_.size()];
            const double c = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 3) % pitchHist_.size()];
            medCents = std::max(std::min(a, b), std::min(std::max(a, b), c));
            if (pegActiveOrCatchingUp && ((a > b && b > c) || (a < b && b < c))) {
                medCents = 0.72 * a + 0.28 * b;
            }
        }

        // Fuse spectral estimate with Fletcher-destretched Carrier-Tracking PLL consensus
        double fusedCents = medCents;
        double lockCents = 0.0;
        double lockWeight = 0.0;
        bool hasValidLock = false;
        if (phaseAgrees) {
            hasValidLock = true;
            lockCents = preLockCents;
            lockWeight = preLockWeight;
            // Do not invert trust as the FFT leaves a coherent phase cluster.
            // Preserve normal beat-node damping until a genuine slew is verified.
            fusedCents = lockCents;
        } else if (noteTrackHops_ >= 2 && repluckClampHops_ == 0 &&
                   lockIn_.isActive() &&
                   lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, lockCents, lockWeight)) {
            hasValidLock = true;
            if (isMic && prelimTarget < 105.0) {
                double bestUpperHarmConf = 0.0;
                for (std::size_t m = 1; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                    bestUpperHarmConf = std::max(bestUpperHarmConf, lockIn_.trackConfidence(m));
                }
                if (bestUpperHarmConf < 0.38) {
                    lockWeight = std::min(lockWeight, 0.24);
                }
            }
            int pllActiveTracksNow = 0;
            for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                if (lockIn_.trackConfidence(m) >= 0.42) ++pllActiveTracksNow;
            }
            double effLockW = lockWeight;
            if ((noteTrackHops_ < 9 || onsetActive) && (pllActiveTracksNow < 2 || lockCents < medCents - 1.5)) {
                const double atkRamp = std::clamp(static_cast<double>(noteTrackHops_ - 1) / 8.0, 0.12, 1.0);
                effLockW *= atkRamp * (onsetActive ? 0.38 : 1.0);
            }
            const double diffLM = std::abs(lockCents - medCents);
            if (semitoneOverlapHops_ > 0 && diffLM > 2.0) {
                effLockW *= 0.12;
            }
            const double pllDistFromKal = std::abs(lockCents - monoKalman_.x);
            const double medDistFromKal = std::abs(medCents - monoKalman_.x);
            const bool pllLeadingPeg = pegActiveOrCatchingUp &&
                                       ((pllDistFromKal > medDistFromKal) ||
                                        (pegCatchupHops_ > 0 && (std::abs(medCents) <= 22.0 || medDistFromKal <= pllDistFromKal + 4.5)));
            const double specTrust = std::clamp((cand.snrProm - 0.10) / 0.52, 0.0, 1.0) * (pllLeadingPeg ? 0.10 : 1.0);
            if (diffLM <= 1.25 || (pllLeadingPeg && diffLM <= 24.0)) {
                const double leadW = (pllLeadingPeg && pllActiveTracksNow >= 2)
                    ? std::max(effLockW, 0.96)
                    : effLockW;
                fusedCents = (1.0 - leadW) * medCents + leadW * lockCents;
            } else if (diffLM <= 2.60) {
                const double tBlend = (diffLM - 1.25) / 1.35;
                const double w = effLockW * (1.0 - 0.62 * specTrust * tBlend);
                fusedCents = (1.0 - w) * medCents + w * lockCents;
            } else if (diffLM <= 28.0 && cand.snrProm > 0.08) {
                const double huberRatio = 2.60 / diffLM;
                const double w = effLockW * huberRatio * (1.0 - 0.62 * specTrust);
                fusedCents = (1.0 - w) * medCents + w * lockCents;
            } else if (cand.snrProm <= 0.08 && lockWeight >= 0.45) {
                fusedCents = lockCents;
            }
        }

        // Clear catch-up latch immediately once monoKalman_.x lands within 0.15c of new post-turn pitch!
        if (pegCatchupHops_ > 0 && pllPegSlew < 0.35) {
            const double targetRef = hasValidLock ? lockCents : fusedCents;
            // A fast turn can end before the phase filters reach the new
            // frequency. Let several agreeing crest observations settle first.
            if ((std::abs(targetRef - monoKalman_.x) <= 0.15 &&
                 ((!cleanTreble && phase.crests < 3) || pegCatchupHops_ <= 5)) || lockIn_.maxConfidence() < 0.38) {
                pegCatchupHops_ = 0;
            }
        }
        const double verifiedPegFollow01 = pegActiveOrCatchingUp ? 1.0 : 0.0;
        lastPegSlew01_ = verifiedPegFollow01;

        // Carrier-Envelope & PLL-Coherence Gated Bandwidth
        const double liMaxConf = lockIn_.maxConfidence();
        const double pllCarrierRms = lockIn_.compositeCarrierRms();
        const bool highSnrAttackWindow = (noteTrackHops_ <= 26 && spectralRms >= baseGate * 3.2);
        const double kalmanCarrierAmp = highSnrAttackWindow
            ? ((pllCarrierRms > 1e-7) ? std::max(pllCarrierRms, carrierBandRms * 0.30) : (carrierBandRms * 0.55))
            : ((pllCarrierRms > 1e-7) ? std::max(pllCarrierRms, spectralRms * 0.20) : spectralRms);

        const double absRefFloor = std::max(baseGate * 0.90, noiseFloorRms * 1.15);
        const double margin01 = std::clamp((spectralRms - absRefFloor * 0.72) / std::max(1e-7, absRefFloor * 1.85), 0.02, 1.0);
        const double lifeCarrier = (monoKalman_.peakAmp > 1e-8)
            ? std::clamp(kalmanCarrierAmp / (monoKalman_.peakAmp * 0.28), 0.08, 1.0)
            : 1.0;
        if (!onsetActive && noteTrackHops_ > 16 && spectralRms < baseGate * 1.35 && verifiedPegFollow01 < 0.25) {
            fusedCents = std::clamp(fusedCents, monoKalman_.x - 0.14, monoKalman_.x + 0.14);
        }
        int activePllCnt = 0;
        for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
            if (lockIn_.trackConfidence(m) >= 0.42) ++activePllCnt;
        }
        if (!onsetActive && noteTrackHops_ >= 6 && activePllCnt <= 1 && verifiedPegFollow01 < 0.25) {
            fusedCents = std::clamp(fusedCents, monoKalman_.x - 2.6, monoKalman_.x + 2.6);
        }
        // Keep wide excursion check strictly for pllTailScale,
        // passing ONLY verifiedPegFollow01 into monoKalman_.step so vibrato/spurs/beats never lose damping!
        const bool activePegExcursion = (verifiedPegFollow01 >= 0.35) ||
                                        (lockWeight >= 0.50 && spectralRms >= baseGate * 1.55 &&
                                         ((activePllCnt >= 2 && std::abs(fusedCents - monoKalman_.x) > 4.6) ||
                                          (activePllCnt >= 1 && std::abs(monoKalman_.vel) > 11.0)));
        const double pllTailScale = activePegExcursion
            ? 1.0
            : ((lifeCarrier * lifeCarrier) + verifiedPegFollow01 * (1.0 - lifeCarrier * lifeCarrier));
        const double pllProm = (liMaxConf >= 0.46)
            ? ((0.30 + 0.70 * liMaxConf * liMaxConf) * pllTailScale)
            : 0.0;
        const double effProm = std::max(cand.snrProm * (margin01 * margin01), pllProm);
        const double gammaSnr = std::clamp(effProm * (0.45 + 0.55 * std::max(cand.clarity, liMaxConf)),
                                           0.015, 1.0);

        const double baseFcMin = isMic ? 0.026 : 0.10;
        const bool cleanHighSnrBass = (prelimTarget >= 68.0 && prelimTarget < 115.0 &&
                                       activePllCnt >= 2 && spectralRms >= baseGate * 3.2);
        const unsigned settleHops = (prelimTarget < 68.0) ? 30u : (cleanHighSnrBass ? 28u : 15u);
        const bool initialConverging = (noteTrackHops_ <= settleHops) &&
            !(noteTrackHops_ >= 6 && activePllCnt <= 1 && monoKalman_.x < -4.0) &&
            (fusedCents < monoKalman_.x || (noteTrackHops_ >= 3 && std::abs(fusedCents - monoKalman_.x) > (cleanHighSnrBass ? 0.85 : 2.0)));
        const double settlePeakFc = cleanHighSnrBass ? 2.95 : 1.85;
        const double fcMin = initialConverging
            ? (baseFcMin + (settlePeakFc - baseFcMin) * gammaSnr)
            : baseFcMin;
        const double betaSpeed = isMic ? 0.165 : 0.185;

        const double prevKalX = monoKalman_.x;
        double outCents = monoKalman_.step(fusedCents, kalmanCarrierAmp, gammaSnr, dt,
                                           config_.inputProfile, fcMin, betaSpeed, verifiedPegFollow01);
        if (noteTrackHops_ <= 12) {
            const double loBound = std::min(prevKalX, fusedCents);
            const double hiBound = std::max(prevKalX, fusedCents);
            if (outCents < loBound) {
                outCents = loBound;
                monoKalman_.x = outCents;
                monoKalman_.vel *= 0.25;
            } else if (outCents > hiBound) {
                outCents = hiBound;
                monoKalman_.x = outCents;
                monoKalman_.vel *= 0.25;
            }
        }
        return prelimTarget * std::exp2(outCents / 1200.0);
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

        const double liveStreamMin = std::max(4e-5, gate_ * 0.22);
        if (rms < 1e-6) {
            liveSignalHops_ = 0;
        } else if (liveSignalHops_ < 10000u) {
            ++liveSignalHops_;
        }
        if (rms < liveStreamMin) {
            streamLive_ = false;
        }
        // Protect quiet plucks arriving immediately after hardware digital-zero mic gating from being learned as room noise
        const bool weakWake = (config_.mode == Mode::mono && config_.inputProfile == InputProfile::mic &&
                               !muted_ && !streamLive_ && idleSilenceHops_ >= 10 && prevRms_ < 1e-6 &&
                               rms >= gate_ * 1.35 && rms < std::max(0.0038, gate_ * 7.5));
        if (weakWake) {
            weakWakeHops_ = 15;
            envRms_ = rms;
            prevRms_ = rms;
        } else if (weakWakeHops_ > 0) {
            --weakWakeHops_;
        }
        const bool ambientStreamWake = !weakWake && (!streamLive_ && rms >= liveStreamMin && rms < std::max(0.0038, gate_ * 7.5));
        if (rms >= liveStreamMin) {
            streamLive_ = true;
        }
        if (sequence_ <= 2 || ambientStreamWake) {
            envRms_ = rms;
            prevRms_ = rms;
        }
        if (!muted_ && sequence_ > 2 && !ambientStreamWake) {
            const double gateOnsetMin = std::max(0.00032, gate_ * 1.15);
            const bool fromSilence = (envRms_ <= std::max(0.00015, gate_ * 0.55) && rms > gateOnsetMin * 1.35);
            const bool sharpJump = (envRms_ > 1e-6 && rms > envRms_ * 2.05 && rms > gateOnsetMin);
            const bool risingHardCross = (prevRms_ <= 0.015 && rms > 0.020 && !hmm_.isVoiced());
            if (fromSilence || sharpJump || risingHardCross) {
                const bool isHard = (rms > 0.015);
                const unsigned monoBlank = hmm_.isVoiced() ? (isHard ? 3u : 2u) : 1u;
                attackBlankHops_ = (config_.mode == Mode::poly) ? 4u : std::max(attackBlankHops_, monoBlank);
                onsetActiveHops_ = (config_.mode == Mode::poly) ? 9u : 14u;
                hardOnsetHops_ = 16u;
                if (config_.mode == Mode::mono && rms > gate_ * 1.75) {
                    attackHoldHops_ = std::max(attackHoldHops_, 16u);
                }
                sustainHops_ = 0;
            } else if (envRms_ > 1e-6 && rms > envRms_ * 1.42 && rms > 0.00035) {
                onsetActiveHops_ = std::max(onsetActiveHops_, 13u);
                if (rms > envRms_ * 1.72) {
                    hardOnsetHops_ = std::max(hardOnsetHops_, 15u);
                }
                if (config_.mode == Mode::mono && rms > gate_ * 1.75) {
                    attackHoldHops_ = std::max(attackHoldHops_, 16u);
                }
                sustainHops_ = 0;
            }
        }
        prevRms_ = rms;
        envRms_ = (rms > envRms_) ? rms : (envRms_ * 0.92 + rms * 0.08);

        const bool strongMode = (config_.noiseSuppression == NoiseSuppression::strong);
        const bool isPickup = (config_.inputProfile == InputProfile::pickup);
        const double baseGate = strongMode ? std::min(0.05623413, gate_ * 1.50) : gate_;
        const double timeGateBase = (config_.mode == Mode::mono && strongMode)
            ? std::min(0.05623413, gate_ * 1.08)
            : baseGate;
        const bool pllHighConfSustain = (config_.mode == Mode::mono && hmm_.isVoiced() && !isPickup &&
                                         lockIn_.isActive() && lockIn_.maxConfidence() >= (strongMode ? 0.48 : 0.52));
        const double sustainGateMul = pllHighConfSustain
            ? (strongMode ? 0.088 : 0.086)
            : (strongMode ? (isPickup ? 0.36 : 0.140) : (isPickup ? 0.34 : 0.145));
        const bool attackBridging = (config_.mode == Mode::mono && strongMode && !hmm_.isVoiced() && attackHoldHops_ > 0);
        if (attackHoldHops_ > 0) --attackHoldHops_;
        const double idleMonoGateMul = attackBridging
            ? (isPickup ? 0.58 : 0.58)
            : (strongMode ? 0.88 : (isPickup ? 0.78 : 0.90));
        const double effectiveGate = (config_.mode == Mode::mono && hmm_.isVoiced())
            ? std::max(1e-6, timeGateBase * sustainGateMul)
            : (config_.mode == Mode::mono ? timeGateBase * idleMonoGateMul : baseGate);

        const std::size_t minReadySamples = (config_.mode == Mode::mono && config_.inputProfile == InputProfile::mic)
            ? middleSize
            : shortSize;
        if (muted_ || rms < effectiveGate || end_ < minReadySamples) {
            strings_.lostSignal();
            if (!muted_) {
                if (idleSilenceHops_ < 10000u) ++idleSilenceHops_;
                const bool fastCalibrating = (idleSilenceHops_ <= 30u || middle_.isSettling() || long_.isSettling());
                clearMonoTrackState();
                hmm_.tickIdleSilence(rms);
                prevCleanSpecRms_ *= 0.82;
                prevMusicalSpecRms_ *= 0.82;
                prevHighBandRms_ *= 0.82;
                prevShortHiRms_ *= 0.82;
                envMusicalRms_ *= 0.85;
                if (rms > 1e-6 && end_ >= shortSize) {
                    ambientEnvRms_ = (ambientEnvRms_ <= 0.0)
                        ? (rms * 0.82)
                        : ((rms < ambientEnvRms_)
                            ? (0.85 * ambientEnvRms_ + 0.15 * rms)
                            : std::min(0.015, 0.985 * ambientEnvRms_ + 0.015 * rms));
                }
                if (end_ >= shortSize && (fastCalibrating || (sequence_ & 3u) == 1u)) {
                    short_.learnIdleFloor(ring_, end_, config_.noiseSuppression);
                }
                if (end_ >= middleSize && (fastCalibrating || (sequence_ & 3u) == 0u)) {
                    middle_.learnIdleFloor(ring_, end_, config_.noiseSuppression);
                }
                if (end_ >= longSize && (fastCalibrating ? ((sequence_ & 1u) == 0u) : ((sequence_ & 7u) == 2u))) {
                    long_.learnIdleFloor(ring_, end_, config_.noiseSuppression);
                }
                if (fastCalibrating ? ((sequence_ & 3u) == 0u) : ((sequence_ & 15u) == 4u)) {
                    if (subEnd_ >= 2048) {
                        subSpec2048_.learnIdleFloor(subRing_, subEnd_, config_.noiseSuppression);
                    } else if (subEnd_ >= 1024) {
                        subSpec1024_.learnIdleFloor(subRing_, subEnd_, config_.noiseSuppression);
                    }
                }
                if (config_.mode == Mode::mono && config_.sampleRate >= 24000 &&
                    (fastCalibrating ? ((sequence_ & 3u) == 3u) : ((sequence_ & 15u) == 9u))) {
                    const std::uint64_t syncIdleRaw = (rawEnd_ > filter_.size() / 2)
                        ? (rawEnd_ - filter_.size() / 2)
                        : 0;
                    if (syncIdleRaw >= TrebleHarmonicSidecar::kFftSize) {
                        trebleSidecar_.learnIdle(rawRing_, syncIdleRaw, static_cast<double>(config_.sampleRate));
                    }
                }
                if (config_.mode == Mode::mono && config_.inputProfile == InputProfile::mic) {
                    const std::uint64_t nsdfMask = fastCalibrating ? 3u : 15u;
                    if (end_ >= middleSize && (sequence_ & nsdfMask) == 1u) {
                        (void)nsdf_.analyse(ring_, end_, middleSize, rate_, 16.0, 1200.0,
                                            {}, false, config_.noiseSuppression, config_.inputProfile, baseGate, false, false);
                    }
                    if (end_ >= longSize && (sequence_ & nsdfMask) == (fastCalibrating ? 2u : 6u)) {
                        (void)nsdf_.analyse(ring_, end_, longSize, rate_, 16.0, 1200.0,
                                            {}, false, config_.noiseSuppression, config_.inputProfile, baseGate, false, false);
                    }
                    if (subEnd_ >= 1024 && (sequence_ & nsdfMask) == (fastCalibrating ? 3u : 11u)) {
                        const std::size_t sWin = (subEnd_ >= 2048) ? 2048 : 1024;
                        (void)subNsdf_.analyse(subRing_, subEnd_, sWin, rate_ * 0.25, 16.0, 1200.0,
                                               {}, false, config_.noiseSuppression, config_.inputProfile, baseGate, true, false, 0.0);
                    }
                }
            }
            return result;
        }
        idleSilenceHops_ = 0;

        const Spectrum& refSpec = useLowPolyWindow_ ? long_ : middle_;
        FreezeMask freeze{};
        if (config_.mode == Mode::poly) {
            const bool floorReady = !refSpec.isSettling();
            if (floorReady && (strings_.hasActiveStrings() || onsetActiveHops_ > 0)) {
                polyFreezeTailHops_ = 68;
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
        } else if (hmm_.isVoiced()) {
            freeze.hz[0] = (lastMonoHz_ > 0.0) ? lastMonoHz_ : hmm_.activeHz_;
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
        const bool freshAttack = (sustainHops_ <= 6 && (!hmm_.isVoiced() || onsetActiveHops_ > 0));
        const bool ultraDeepLocked = (config_.lockedTargetHz > 0.0 && config_.lockedTargetHz < 27.0) ||
                                     (config_.stringCount > 0 && lowerHz < 19.5);
        const bool fastPitchGlide = (hmm_.isVoiced() && monoKalman_.initialized && std::abs(monoKalman_.vel) > 52.0 && lastMonoHz_ >= 102.0);
        const bool deepBass = (!freshAttack || ultraDeepLocked) && !fastPitchGlide &&
                              ((lowerHz < 45.0 && hmm_.isVoiced()) || (lastMonoHz_ > 0.0 && lastMonoHz_ < 115.0) || ultraDeepLocked);
        const bool sustainLow = (config_.mode == Mode::mono && sustainHops_ >= 8 && !fastPitchGlide &&
                                 (useLowPolyWindow_ || (lastMonoHz_ > 0.0 && lastMonoHz_ < lowWindowHz)));
        const bool low = (config_.mode == Mode::poly ? useLowPolyWindow_ : (deepBass || sustainLow));
        std::size_t size = (end_ >= middleSize + hop_) ? middleSize : shortSize;
        if (low && end_ >= longSize + hop_) size = longSize;
        if (subLow && end_ >= ultraSize + hop_) size = ultraSize;

        Spectrum* specPtr = (size == ultraSize) ? &ultra_
                          : (size == longSize)  ? &long_
                          : (size == middleSize) ? &middle_ : &short_;
        if (specPtr == &ultra_ && !ultra_.isFloorSeeded() && long_.isFloorSeeded()) {
            ultra_.seedFloorFrom(long_);
        } else if (specPtr == &long_ && !long_.isFloorSeeded() && middle_.isFloorSeeded()) {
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

        const double minOnsetFloor = std::max(0.00032, baseGate * 0.68);
        const double refMusPrev = (!isPickup && prevMusicalSpecRms_ > 1e-6) ? prevMusicalSpecRms_ : prevCleanSpecRms_;
        const bool cleanTrebleJump = (prevHighBandRms_ > 1e-6 &&
                                      peaks.highBandRms > prevHighBandRms_ * 1.68 &&
                                      peaks.highBandRms > minOnsetFloor * 0.80);
        const bool musicalEnvJump = (!isPickup &&
                                     ((prevMusicalSpecRms_ <= minOnsetFloor * 0.50 && peaks.musicalRms > minOnsetFloor * 0.92) ||
                                      (prevMusicalSpecRms_ > 1e-6 && peaks.musicalRms > prevMusicalSpecRms_ * 1.52 && peaks.musicalRms > minOnsetFloor) ||
                                      (envMusicalRms_ > 1e-6 && peaks.musicalRms > envMusicalRms_ * 1.62 && peaks.musicalRms > minOnsetFloor)));
        envMusicalRms_ = (peaks.musicalRms > envMusicalRms_)
            ? peaks.musicalRms
            : (envMusicalRms_ * 0.90 + peaks.musicalRms * 0.10);
        const double fluxRatioReq = (peaks.bgNoiseRatio >= 0.34) ? 0.92 : ((peaks.bgNoiseRatio < 0.24) ? 0.50 : 0.68);
        const bool narrowbandFluxJump = (refMusPrev > 1e-6 &&
                                         peaks.onsetFluxRms > refMusPrev * fluxRatioReq &&
                                         peaks.onsetFluxRms > minOnsetFloor * 0.85);
        const bool strongMusicalJump = (!isPickup && peaks.musicalRms > minOnsetFloor * 1.55 &&
                                        (prevMusicalSpecRms_ <= minOnsetFloor * 0.55 || peaks.musicalRms > prevMusicalSpecRms_ * 1.68));
        const bool genuineHarmonicImpact = strongMusicalJump ||
                                           (refMusPrev > 1e-6 && peaks.onsetFluxRms > refMusPrev * 1.15 && peaks.onsetFluxRms > minOnsetFloor * 1.35) ||
                                           (peaks.highBandRms > prevHighBandRms_ * 1.92 && peaks.highBandRms > minOnsetFloor * 1.65 &&
                                            peaks.onsetFluxRms > minOnsetFloor * 1.10);
        const bool strongPolyRestrum = (config_.mode == Mode::poly && refMusPrev > 1e-6 &&
                                        peaks.onsetFluxRms > refMusPrev * 1.05 &&
                                        peaks.onsetFluxRms > minOnsetFloor * 1.25);
        const bool dmaBroadbandWake = (config_.inputProfile == InputProfile::mic &&
                                       !hmm_.isVoiced() &&
                                       weakWakeHops_ == 0 &&
                                       peaks.liveWinFrac < 0.96 &&
                                       liveSignalHops_ <= 18u &&
                                       peaks.bgNoiseRatio >= 0.20 &&
                                       peaks.rawHiFlatness >= 0.45);
        if (dmaBroadbandWake) {
            onsetActiveHops_ = 0;
            hardOnsetHops_ = 0;
            attackBlankHops_ = 0;
        }
        const bool ambientWindowFilling = dmaBroadbandWake ||
                                          (config_.inputProfile == InputProfile::mic &&
                                           !hmm_.isVoiced() &&
                                           peaks.liveWinFrac < 0.96 &&
                                           peaks.rawSpectralRms < std::max(0.0035, baseGate * 6.8));
        if (!muted_ && !ambientWindowFilling && rms >= timeGateBase * 0.85 &&
            (cleanTrebleJump || narrowbandFluxJump || musicalEnvJump)) {
            if (config_.mode == Mode::poly && (!strings_.hasActiveStrings() || strongPolyRestrum)) {
                attackBlankHops_ = std::max(attackBlankHops_, 4u);
                onsetActiveHops_ = std::max(onsetActiveHops_, 9u);
            } else {
                onsetActiveHops_ = std::max(onsetActiveHops_, 10u);
                if (genuineHarmonicImpact) {
                    hardOnsetHops_ = std::max(hardOnsetHops_, 16u);
                }
            }
            sustainHops_ = 0;
        }
        prevHighBandRms_ = (peaks.highBandRms > prevHighBandRms_)
            ? peaks.highBandRms
            : (prevHighBandRms_ * 0.86 + peaks.highBandRms * 0.14);
        prevCleanSpecRms_ = (peaks.spectralRms > prevCleanSpecRms_)
            ? peaks.spectralRms
            : (prevCleanSpecRms_ * 0.88 + peaks.spectralRms * 0.12);
        prevMusicalSpecRms_ = (peaks.musicalRms > prevMusicalSpecRms_)
            ? peaks.musicalRms
            : (prevMusicalSpecRms_ * 0.86 + peaks.musicalRms * 0.14);
        if (config_.mode == Mode::mono && config_.inputProfile == InputProfile::mic &&
            !hmm_.isVoiced() && onsetActiveHops_ == 0 && weakWakeHops_ == 0 &&
            peaks.liveWinFrac >= 0.96 && peaks.musicalRms > 1e-7) {
            if (ambientEnvRms_ <= 0.0) {
                if (peaks.bgNoiseRatio >= 0.24 && peaks.musicalRms < std::max(0.010, baseGate * 20.0)) {
                    ambientEnvRms_ = peaks.musicalRms;
                }
            } else if (peaks.musicalRms < ambientEnvRms_) {
                ambientEnvRms_ = 0.85 * ambientEnvRms_ + 0.15 * peaks.musicalRms;
            } else if (peaks.bgNoiseRatio >= 0.24 && peaks.rawHiFlatness >= 0.42) {
                ambientEnvRms_ = std::min(0.015, 0.992 * ambientEnvRms_ + 0.008 * peaks.musicalRms);
            }

        }

        if (config_.mode == Mode::poly) {
            if (peaks.spectralRms < effectiveGate * 0.65 && peaks.maxSnr < 3.3) {
                strings_.lostSignal();
                return result;
            }
            if (onsetActiveHops_ > 0) --onsetActiveHops_;
            if (specPtr->isSettling() && peaks.bgNoiseRatio >= 0.30) {
                strings_.lostSignal();
                return result;
            }
            if (attackBlankHops_ > 0) {
                --attackBlankHops_;
                strings_.restorePublished(result);
                return result;
            }
            strings_.analyse(peaks, config_.inputProfile, config_.noiseSuppression, config_.responseMode, baseGate, result);
            return result;
        }

        // During a digital-zero -> piano attack the partly filled main
        // window can classify the first strike as ambient. Probe the existing
        // short bank once; only a prominent upper line can enter scoring early.
        std::optional<PeakFrame> bootShort;
        const bool anyMainSettling = specPtr->isSettling() || (end_ >= longSize && long_.isSettling());
        const bool settlingMic = config_.inputProfile == InputProfile::mic && !hmm_.isVoiced() &&
            onsetActiveHops_ == 0 && anyMainSettling &&
            (peaks.bgNoiseRatio >= 0.10 || peaks.rawSpectralRms < baseGate * 11.0);
        if (settlingMic && !strongMode && config_.stringCount == 0 && config_.lockedTargetHz <= 0.0 &&
            size != shortSize && upperHz > 1150.0 && liveSignalHops_ <= 18u) {
            bootShort.emplace(short_.analyse(ring_, end_, rate_, hop_, lowerHz, freeze, true,
                                             config_.noiseSuppression, config_.inputProfile, baseGate, true));
            const double minLine = std::max(baseGate * 0.50, bootShort->bandCleanRms(1150.0, upperHz) * 0.56);
            for (const auto& p : bootShort->peaks) {
                if (p.hz > 1150.0 && p.hz <= upperHz && p.snr >= 7.0 && p.amplitude >= minLine) {
                    onsetActiveHops_ = 2;
                    break;
                }
            }
        }
        if (settlingMic && onsetActiveHops_ == 0) {
            if (specPtr != &long_ && end_ >= longSize) {
                long_.learnIdleFloor(ring_, end_, config_.noiseSuppression);
            }
            if (end_ >= middleSize) {
                (void)nsdf_.analyse(ring_, end_, (end_ >= longSize) ? longSize : middleSize, rate_, lowerHz, upperHz,
                                    freeze, false, config_.noiseSuppression, config_.inputProfile, baseGate, allowInfrasonic, false);
            }
            if (subEnd_ >= 1024) {
                const bool useS2048 = (subEnd_ >= 2048);
                if (useS2048) subSpec2048_.learnIdleFloor(subRing_, subEnd_, config_.noiseSuppression);
                else subSpec1024_.learnIdleFloor(subRing_, subEnd_, config_.noiseSuppression);
                const double subR = rate_ * 0.25;
                (void)subNsdf_.analyse(subRing_, subEnd_, useS2048 ? 2048 : 1024, subR, lowerHz, std::min(upperHz, subR * 0.44),
                                       freeze, false, config_.noiseSuppression, config_.inputProfile, baseGate, lowerHz < 36.0, false, 0.0);
            }
            return result;
        }

        // Stage 1 Periodicity Analysis (2048 nimble attack -> 4096 high-resolution sustain)
        const bool nimbleAttackWin = (sustainHops_ < 12 && (!hmm_.isVoiced() || onsetActiveHops_ > 0) && !ultraDeepLocked && end_ >= middleSize);
        const std::size_t nsdfWin = nimbleAttackWin ? middleSize : ((end_ >= longSize) ? longSize : size);
        NsdfResult nsdf = nsdf_.analyse(ring_, end_, nsdfWin, rate_, lowerHz, upperHz,
                                        freeze, onsetActiveHops_ > 0, config_.noiseSuppression,
                                        config_.inputProfile, baseGate, allowInfrasonic, false);
        if (!nsdf.valid && nsdfWin == middleSize && lowerHz < 52.0 && end_ >= longSize) {
            nsdf = nsdf_.analyse(ring_, end_, longSize, rate_, lowerHz, upperHz,
                                 freeze, onsetActiveHops_ > 0, config_.noiseSuppression,
                                 config_.inputProfile, baseGate, allowInfrasonic, false);
        }
        const bool subBassDominated = (!isPickup && peaks.musicalRms > baseGate * 0.35 &&
                                       peaks.musicalRms < peaks.rawSpectralRms * 0.76);
        const bool needLowRumbleAssist = (lowerHz < 125.0 && (peaks.bgNoiseRatio >= 0.22 || subBassDominated)) &&
            ((!nsdf.valid || nsdf.clarity < 0.58 || subBassDominated) ||
             (lastMonoHz_ > 0.0 && lastMonoHz_ < 360.0 && nsdf_.clarityNearHz(nsdf, lastMonoHz_, 55.0) < 0.56));
        if (needLowRumbleAssist) {
            const std::size_t assistWin = (end_ >= longSize) ? longSize : nsdfWin;
            const NsdfResult upperNsdf = nsdf_.analyse(ring_, end_, assistWin, rate_, lowerHz, upperHz,
                                                       freeze, onsetActiveHops_ > 0, config_.noiseSuppression,
                                                       config_.inputProfile, baseGate, false, true);
            if (upperNsdf.valid && (!nsdf.valid || subBassDominated || upperNsdf.clarity > nsdf.clarity + 0.06)) {
                NsdfResult merged = nsdf;
                for (const auto& km : upperNsdf.maxima) {
                    if (lastMonoHz_ > 0.0 && km.hz < lastMonoHz_ * 0.88 && !subBassDominated) continue;
                    if (km.hz < 1150.0) {
                        merged.maxima.push_back(km);
                        merged.maxClarity = std::max(merged.maxClarity, km.clarity);
                    }
                }
                if (!merged.valid && upperNsdf.valid) {
                    merged.valid = true;
                    merged.hz = upperNsdf.hz;
                    merged.clarity = upperNsdf.clarity;
                }
                nsdf = std::move(merged);
            }
        }

        return finishMonoFrame(result, nsdf, peaks, size, lowerHz, upperHz, freeze, baseGate, effectiveGate,
                               bootShort ? &*bootShort : nullptr);
    }

    // Detects a pure stationary 50/60 Hz mains waveform across two AC line cycles (also covering 25/30 Hz motor subharmonics)
    // on unvoiced free-chromatic MIC entry without creating frequency deadzones for decaying musical notes.
    bool repeatingLineWave(double lineHz) const noexcept {
        const double lag = rate_ * 2.0 / lineHz;
        const auto whole = static_cast<std::size_t>(lag);
        const double frac = lag - static_cast<double>(whole);
        const auto span = static_cast<std::size_t>(rate_ * 0.045);
        if (end_ < span + whole + 1) return false;
        double pa = 0.0, pb = 0.0, diff = 0.0;
        for (std::size_t j = 0; j < span; ++j) {
            const auto i = end_ - 1 - j;
            const double a = ring_[i & (ringSize - 1)];
            const double b = (1.0 - frac) * ring_[(i - whole) & (ringSize - 1)] +
                             frac * ring_[(i - whole - 1) & (ringSize - 1)];
            pa += a * a;
            pb += b * b;
            diff += (a - b) * (a - b);
        }
        const double total = pa + pb;
        return total > 1e-12 && diff < 0.0035 * total && std::abs(pa - pb) < 0.013 * total;
    }

    Frame finishMonoFrame(Frame& result,
                          const NsdfResult& nsdf,
                          const PeakFrame& peaks,
                          std::size_t size,
                          double lowerHz,
                          double upperHz,
                          const FreezeMask& freeze,
                          double baseGate,
                          double effectiveGate,
                          const PeakFrame* bootShort) {
        const bool chromaticMode = (config_.stringCount == 0 && config_.lockedTargetHz <= 0.0);
        const bool strongMode = (config_.noiseSuppression == NoiseSuppression::strong);
        const bool onsetActive = (onsetActiveHops_ > 0);
        const bool hardPluckOnset = (hardOnsetHops_ > 0);
        const bool inAttackBlank = (attackBlankHops_ > 0);
        if (attackBlankHops_ > 0) --attackBlankHops_;
        if (onsetActiveHops_ > 0) --onsetActiveHops_;
        if (hardOnsetHops_ > 0) --hardOnsetHops_;
        if (semitoneOverlapHops_ > 0) --semitoneOverlapHops_;
        bool semitoneSwitchOnset = false;
        bool shortTrebleRestrike = false;
        bool confirmedTrebleRestrike = false;

        // Pre-HMM Carrier-Tracking PLL Step:
        // Demodulates 1f..6f continuously BEFORE candidate scoring so late single-partial tails (e.g. 2f or 3f alone
        // on 6E2/D2/C#2 after 0.7s) and live cross-semitone peg turns remain phase-locked down to the true CNR floor!
        bool pllSteppedPreHmm = false;
        double prePllF0 = 0.0;
        double prePllConf = 0.0;
        int prePllTracks = 0;
        if (hmm_.isVoiced() && lockIn_.isActive() && !inAttackBlank) {
            const double refTarget = (lastTargetHz_ > 0.0) ? lastTargetHz_ : hmm_.activeTargetHz_;
            lockIn_.stepHop(0.0, refTarget, ring_, end_, hop_, rate_, config_.inputProfile, baseGate, &peaks, fletcher_.alphaB, false);
            pllSteppedPreHmm = true;
            lockIn_.estimateFundamentalHz(fletcher_.alphaB, prePllF0, prePllConf, prePllTracks);
        }

        const bool pllHoldingMusical = (pllSteppedPreHmm && prePllConf >= (strongMode ? 0.45 : 0.48) &&
                                        prePllF0 >= 40.0 && !lockIn_.hasPartialSurge());
        if (config_.inputProfile == InputProfile::mic && hmm_.isVoiced() &&
            hmm_.activeHz_ >= 68.0 && !pllHoldingMusical &&
            peaks.musicalRms < effectiveGate * (strongMode ? 0.28 : 0.42) && !onsetActive) {
            clearMonoTrackState();
            return result;
        }

        pendingLowPersistHz_ = 0.0;
        pendingLowPersistScore_ = 0.0;

        const PeakFrame* activeMonoPeaks = &peaks;
        std::optional<PeakFrame> shortTreblePeaks;
        std::optional<PeakFrame> promotedPeaks;
        std::optional<PeakFrame> subBassPeaks;
        std::array<bool, CausalPitchHmm::kMaxVoices + 1> fromSubBass{};
        std::array<bool, CausalPitchHmm::kMaxVoices + 1> fromShortTreble{};

        bool hasCloseLowMidSuppressed = false;
        if (hmm_.isVoiced() && hmm_.activeHz_ >= 62.0 && hmm_.activeHz_ <= 950.0) {
            for (const auto& sl : suppressedLegato_) {
                if (sl.hops > 0 && sl.hz > 0.0 && sl.hz < 950.0 &&
                    std::abs(cents(hmm_.activeHz_, sl.hz)) <= 260.0 &&
                    peaks.cleanAmpNearHz(sl.hz) >= baseGate * 0.30) {
                    hasCloseLowMidSuppressed = true;
                    break;
                }
            }
        }
        // Optional nimble 2048-pt (170.7 ms) frame when main spectrum is on 4096-pt (341.3 ms)
        // during voiced low/mid sustain and fresh narrowband spectral flux or close overlap arrives:
        std::optional<PeakFrame> nimbleMidLegPeaks;
        if (size == longSize && end_ >= middleSize + hop_ &&
            chromaticMode && config_.inputProfile == InputProfile::mic &&
            hmm_.isVoiced() &&
            hmm_.activeHz_ >= 80.0 && hmm_.activeHz_ <= 1150.0) {
            if (!overlapMiddle_.isFloorSeeded()) {
                if (middle_.isFloorSeeded()) overlapMiddle_.seedFloorFrom(middle_);
                else if (long_.isFloorSeeded()) overlapMiddle_.seedFloorFrom(long_);
            }
            nimbleMidLegPeaks.emplace(overlapMiddle_.analyse(ring_, end_, rate_, hop_, lowerHz, freeze, onsetActive,
                                                             config_.noiseSuppression, config_.inputProfile, baseGate));
        }
        const PeakFrame& fastMidPf = nimbleMidLegPeaks.has_value() ? *nimbleMidLegPeaks : peaks;
        const bool trackBassOverlap = chromaticMode && config_.inputProfile == InputProfile::mic && lowerHz < 68.0;
        if (trackBassOverlap) rememberBassSource(peaks);

        if (!hmm_.isVoiced()) {
            legatoSwitchHops_ = 0;
            legatoTargetHz_ = 0.0;
        } else if (legatoSwitchHops_ > 0) {
            if (legatoTargetHz_ > 0.0 && std::abs(cents(hmm_.activeHz_, legatoTargetHz_)) <= 48.0) {
                legatoSwitchHops_ = 0;
                legatoTargetHz_ = 0.0;
            } else if (--legatoSwitchHops_ == 0) {
                legatoTargetHz_ = 0.0;
            }
        }

        // Update abandoned overlapping legato tails on consistent slow-window scale & release immediately if re-struck:
        double restruckLowMidHz = 0.0;
        for (auto& sl : suppressedLegato_) {
            if (sl.hops == 0 || sl.hz <= 0.0) continue;
            if (--sl.hops == 0) {
                sl = SuppressedLegatoNote{};
                continue;
            }
            if (sl.hz < 880.0) {
                if (sl.hops < 54u && (onsetActiveHops_ >= 6u || hardOnsetHops_ >= 10u)) {
                    sl = SuppressedLegatoNote{};
                    continue;
                }
                const bool useUpperForCloseBass = (sl.hz < 160.0 && hmm_.isVoiced() &&
                    std::abs(hmm_.activeHz_ - sl.hz) < 24.0);
                const double curSlow = useUpperForCloseBass
                    ? 0.5 * (peaks.cleanAmpNearHz(sl.hz * 2.0) + peaks.cleanAmpNearHz(sl.hz * 3.0))
                    : peaks.cleanAmpNearHz(sl.hz);
                const double curFast = useUpperForCloseBass
                    ? 0.5 * (fastMidPf.cleanAmpNearHz(sl.hz * 2.0) + fastMidPf.cleanAmpNearHz(sl.hz * 3.0))
                    : fastMidPf.cleanAmpNearHz(sl.hz);
                if (curFast < baseGate * 0.09 && curSlow < baseGate * 0.10) {
                    sl = SuppressedLegatoNote{};
                } else if ((nimbleMidLegPeaks.has_value() &&
                            curFast >= curSlow * 1.18 &&
                            curFast >= sl.minAmp * 1.32 + baseGate * 0.14) ||
                           (curSlow >= sl.minAmp * 1.48 + baseGate * 0.16)) {
                    restruckLowMidHz = sl.hz;
                    sl = SuppressedLegatoNote{};
                } else {
                    sl.minAmp = std::min(sl.minAmp, curSlow);
                }
            }
        }

        // Per-pitch causal low/mid (65..1150 Hz) legato attack detector:
        bool midActPassivelyDecaying = false;
        if (chromaticMode && config_.inputProfile == InputProfile::mic) {
            const int nVMid = activeHmmVoiceCount();
            std::array<double, CausalPitchHmm::kMaxVoices + 1> curMidAmp{};
            for (const auto& pk : fastMidPf.peaks) {
                if (pk.hz < 60.0) continue;
                if (pk.hz > 1160.0) break;
                if (pk.snr < 2.85 || pk.sharpness < 0.40) continue;
                int dStr = -1;
                const int sIdx = resolveHmmStateIndex(pk.hz, dStr);
                if (sIdx >= 1 && sIdx <= nVMid) {
                    const auto uIdx = static_cast<std::size_t>(sIdx);
                    curMidAmp[uIdx] = std::max(curMidAmp[uIdx], pk.amplitude);
                }
            }
            auto midToLongCombRatio = [&](double f0, double exclActHz = 0.0) noexcept -> double {
                if (!nimbleMidLegPeaks.has_value()) return 1.15;
                double numSq = 0.0, denSq = 0.0;
                for (int hk = 1; hk <= 6; ++hk) {
                    const double fk = f0 * static_cast<double>(hk);
                    if (fk >= upperHz) break;
                    if (exclActHz > 0.0) {
                        const double rEx = std::max(1.0, std::round(fk / exclActHz));
                        if (std::abs(fk - exclActHz * rEx) < fastMidPf.bin * 3.10) continue;
                    }
                    const double w = (hk == 1 && f0 < 140.0) ? 0.50 : 1.0;
                    const double aF = fastMidPf.cleanAmpNearHz(fk);
                    const double aS = peaks.cleanAmpNearHz(fk);
                    numSq += w * aF * aF;
                    denSq += w * aS * aS;
                }
                return (denSq > 1e-16) ? std::sqrt(numSq / denSq) : 1.15;
            };
            if (!hmm_.isVoiced() || legatoPrevMidBaseHz_ <= 0.0 ||
                std::abs(cents(hmm_.activeHz_, legatoPrevMidBaseHz_)) > 58.0) {
                legatoPrevMidBaseHz_ = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
                legatoSwitchHops_ = 0;
                legatoTargetHz_ = 0.0;
                prevMidStateAmp0_ = curMidAmp;
                prevMidStateAmp1_ = curMidAmp;
                maxMidStateAmp_ = curMidAmp;
            } else {
                const double fAct = hmm_.activeHz_;
                const auto uAct = static_cast<std::size_t>(std::clamp(hmm_.activeState_, 1, nVMid));
                const double curAct = (fAct <= 1150.0)
                    ? std::max(curMidAmp[uAct], fastMidPf.cleanAmpNearHz(fAct))
                    : fastMidPf.cleanAmpNearHz(fAct);
                const double refPrevAct = std::max(prevMidStateAmp0_[uAct], prevMidStateAmp1_[uAct]);
                const double rActML = (fAct <= 1150.0) ? midToLongCombRatio(fAct) : 0.95;
                const bool strictMidActDecaying = (refPrevAct <= 0.0 || curAct <= refPrevAct * 1.06) &&
                                                  (!nimbleMidLegPeaks.has_value() || rActML <= 1.05);
                bool closeMainlobeHarm23Decaying = false;
                if (!strictMidActDecaying && fAct < 160.0 &&
                    (refPrevAct <= 0.0 || curAct <= refPrevAct * 1.18)) {
                    int dTmp = -1;
                    const int s2Act = resolveHmmStateIndex(fAct * 2.0, dTmp);
                    const int s3Act = resolveHmmStateIndex(fAct * 3.0, dTmp);
                    if (s2Act >= 1 && s2Act <= nVMid && s3Act >= 1 && s3Act <= nVMid) {
                        const double cur23 = fastMidPf.cleanAmpNearHz(fAct * 2.0) + fastMidPf.cleanAmpNearHz(fAct * 3.0);
                        const double prev23 = prevMidStateAmp0_[static_cast<std::size_t>(s2Act)] +
                                              prevMidStateAmp0_[static_cast<std::size_t>(s3Act)];
                        if (prev23 >= baseGate * 0.45 && cur23 <= prev23 * 1.03) {
                            closeMainlobeHarm23Decaying = true;
                        }
                    }
                    if (!closeMainlobeHarm23Decaying && nimbleMidLegPeaks.has_value()) {
                        const double fast23 = fastMidPf.cleanAmpNearHz(fAct * 2.0) + fastMidPf.cleanAmpNearHz(fAct * 3.0);
                        const double slow23 = peaks.cleanAmpNearHz(fAct * 2.0) + peaks.cleanAmpNearHz(fAct * 3.0);
                        if (slow23 >= baseGate * 0.45 && fast23 <= slow23 * 1.03) {
                            closeMainlobeHarm23Decaying = true;
                        }
                    }
                }
                midActPassivelyDecaying = strictMidActDecaying;
                if (restruckLowMidHz > 0.0 && hmm_.voicedHops_ >= 2 && midActPassivelyDecaying &&
                    std::abs(cents(restruckLowMidHz, fAct)) >= 68.0) {
                    legatoSwitchHops_ = 12u;
                    legatoTargetHz_ = restruckLowMidHz;
                }
                if (hmm_.voicedHops_ >= 6 && (strictMidActDecaying || closeMainlobeHarm23Decaying) &&
                    curAct >= baseGate * 0.30 && fastMidPf.bgNoiseRatio < 0.34) {
                    double bestNewAmp = 0.0;
                    double bestNewHz = 0.0;
                    for (const auto& pk : fastMidPf.peaks) {
                        if (pk.hz < std::max(65.0, lowerHz)) continue;
                        if (pk.hz > std::min(1150.0, upperHz)) break;
                        const double minPkSnr = (pk.hz < 300.0) ? 2.95 : 3.45;
                        if (pk.snr < minPkSnr || pk.sharpness < 0.42) continue;
                        if (pk.amplitude < std::max(baseGate * 0.32, curAct * 0.09)) continue;
                        if (std::abs(cents(pk.hz, fAct)) < 68.0) continue;
                        if (CausalPitchHmm::isUpperIntegerOvertone(pk.hz, fAct)) continue;
                        if (isSuppressedLegatoFundamental(pk.hz, 46.0)) continue;
                        bool coincidesWithActHarm = false;
                        for (int hk = 2; hk <= 20; ++hk) {
                            const double fHk = fAct * static_cast<double>(hk) *
                                std::sqrt(1.0 + 0.00015 * static_cast<double>(hk * hk - 1));
                            if (fHk > 1240.0) break;
                            if (std::abs(cents(pk.hz, fAct * static_cast<double>(hk))) <= 78.0 ||
                                std::abs(cents(pk.hz, fHk)) <= 78.0) {
                                coincidesWithActHarm = true;
                                break;
                            }
                        }
                        const double nearActOrder = std::max(1.0, std::round(pk.hz / fAct));
                        if (std::abs(pk.hz - fAct * nearActOrder) < fastMidPf.bin * 3.10) {
                            coincidesWithActHarm = true;
                        }
                        if (coincidesWithActHarm) continue;
                        bool hasOwnIndependentUpper = false;
                        for (int uk = 2; uk <= 5; ++uk) {
                            const double fUk = pk.hz * static_cast<double>(uk);
                            if (fUk >= upperHz) break;
                            const auto* pU = nearestPeak(fastMidPf, fUk, std::max(fastMidPf.bin * 1.15, fUk * 0.018));
                            if (pU && pU->snr >= 2.75 && pU->sharpness >= 0.38) {
                                const double rActU = std::round(fUk / fAct);
                                const bool sharedWithAct = (rActU >= 1.0 && rActU <= 16.0 &&
                                    std::abs(cents(fUk, fAct * rActU)) <= 40.0);
                                if (!sharedWithAct || (pk.snr >= 5.00 && pk.amplitude >= baseGate * 0.60)) {
                                    hasOwnIndependentUpper = true;
                                    break;
                                }
                            }
                        }
                        if (!hasOwnIndependentUpper && !(pk.hz >= 780.0 && pk.snr >= 5.00 && pk.sharpness >= 0.56)) {
                            continue;
                        }
                        // General divisor root reduction (subK = 6..2): detects when pk is ANY upper harmonic
                        // (including 3f = 247 Hz of 6E2 or 3f = 262 Hz of F2, 4f, 5f, 6f, or 2f = 247 Hz of B2!)
                        // of a lower attacking fundamental fRoot = pk.hz / subK, even when 1f is rolled off!
                        bool isUpperOfFreshLowerRoot = false;
                        double redirectedSubRootHz = 0.0;
                        for (int subK : {4, 3, 2}) {
                            const double fRoot = pk.hz / static_cast<double>(subK);
                            if (fRoot < std::max(38.0, lowerHz)) continue;
                            if (std::abs(cents(fRoot, fAct)) < 68.0) continue;
                            if (CausalPitchHmm::isUpperIntegerOvertone(fRoot, fAct) ||
                                isSuppressedLegatoFundamental(fRoot, 46.0)) continue;
                            if (fRoot >= 62.0) {
                                const auto* pSub = nearestPeak(fastMidPf, fRoot, std::max(fastMidPf.bin * 1.15, fRoot * 0.020));
                                if (pSub && pSub->snr >= 2.75 && pSub->sharpness >= 0.38 &&
                                    pSub->amplitude >= pk.amplitude * 0.28) {
                                    int dRoot = -1;
                                    const int sRoot = resolveHmmStateIndex(pSub->hz, dRoot);
                                    if (sRoot >= 1 && sRoot <= nVMid && sRoot != hmm_.activeState_) {
                                        const double prevRoot = prevMidStateAmp0_[static_cast<std::size_t>(sRoot)];
                                        if (pSub->amplitude >= std::max(baseGate * 0.30, prevRoot * 1.35)) {
                                            const double nearActR = std::max(1.0, std::round(fRoot / fAct));
                                            const bool rootInsideMainlobe =
                                                (std::abs(fRoot - fAct * nearActR) < fastMidPf.bin * 3.10);
                                            if (fRoot < 91.0 || rootInsideMainlobe) {
                                                redirectedSubRootHz = fRoot;
                                            } else {
                                                isUpperOfFreshLowerRoot = true;
                                            }
                                            break;
                                        }
                                    }
                                }
                            }
                            if (fRoot <= 360.0) {
                                auto gcdInt = [](int a, int b) noexcept -> int {
                                    while (b != 0) { const int t = a % b; a = b; b = t; }
                                    return a;
                                };
                                int presentSiblings = 0;
                                int freshSiblings = 0;
                                int runningGcd = subK;
                                for (int m = 2; m <= 7; ++m) {
                                    if (m == subK) continue;
                                    const double fm = fRoot * static_cast<double>(m);
                                    if (fm >= upperHz) break;
                                    const double rActM = std::max(1.0, std::round(fm / fAct));
                                    if (std::abs(fm - fAct * rActM) < fastMidPf.bin * 3.10 ||
                                        (rActM <= 18.0 && std::abs(cents(fm, fAct * rActM)) <= 52.0)) continue;
                                    const auto* pm = nearestPeak(fastMidPf, fm, std::max(fastMidPf.bin * 1.15, fm * 0.019));
                                    if (pm && pm->snr >= 2.65 && pm->sharpness >= 0.36 &&
                                        pm->amplitude >= pk.amplitude * 0.15) {
                                        ++presentSiblings;
                                        runningGcd = gcdInt(runningGcd, m);
                                        int dm = -1;
                                        const int sm = resolveHmmStateIndex(pm->hz, dm);
                                        if (sm >= 1 && sm <= nVMid) {
                                            const auto um = static_cast<std::size_t>(sm);
                                            if (pm->amplitude >= std::max({baseGate * 0.24, prevMidStateAmp0_[um] * 1.36, maxMidStateAmp_[um] * 1.22})) {
                                                ++freshSiblings;
                                            }
                                        }
                                    }
                                }
                                if (presentSiblings >= 2 && freshSiblings >= 1 && runningGcd == 1) {
                                    redirectedSubRootHz = fRoot;
                                    break;
                                }
                            }
                        }
                        if (redirectedSubRootHz > 0.0 && redirectedSubRootHz < 91.0) {
                            // A <91 Hz bass note (e.g. 6E2 82.4 Hz, F2 87.3 Hz, C2 65.4 Hz) is attacking;
                            // leave resolution to the 4096-pt / sub-bass pipeline instead of latching 2f/3f/4f!
                            bestNewHz = 0.0;
                            break;
                        }
                        if (isUpperOfFreshLowerRoot) continue;
                        const double candFundHz = (redirectedSubRootHz > 0.0) ? redirectedSubRootHz : pk.hz;
                        if (candFundHz < 91.0) {
                            bestNewHz = 0.0;
                            break;
                        }
                        if (fAct < 102.0 && !(redirectedSubRootHz >= 91.0 && redirectedSubRootHz < 108.0)) {
                            continue;
                        }
                        if (!strictMidActDecaying &&
                            !(closeMainlobeHarm23Decaying && redirectedSubRootHz >= 91.0 &&
                              std::abs(candFundHz - fAct) < fastMidPf.bin * 3.20)) {
                            continue;
                        }
                        // Never let <260 Hz wooden keybed/damper thumps hijack an active >=620 Hz upper-mid/treble note:
                        if (fAct >= 620.0 && candFundHz < 260.0) continue;
                        if (candFundHz < fAct && CausalPitchHmm::isHarmonicOrSubRatio(candFundHz, fAct)) {
                            const auto* p1Down = nearestPeak(fastMidPf, candFundHz,
                                                             std::max(fastMidPf.bin * 1.10, candFundHz * 0.018));
                            const double slow1fDown = peaks.cleanAmpNearHz(candFundHz);
                            if (!p1Down || p1Down->snr < 4.20 || p1Down->sharpness < 0.46 ||
                                p1Down->amplitude < std::max(baseGate * 0.45, curAct * 0.22) ||
                                (nimbleMidLegPeaks.has_value() && p1Down->amplitude < slow1fDown * 1.18)) {
                                continue;
                            }
                        }
                        int dStr = -1;
                        const int sMeas = resolveHmmStateIndex(pk.hz, dStr);
                        const int sCand = resolveHmmStateIndex(candFundHz, dStr);
                        if (sMeas < 1 || sMeas > nVMid || sCand < 1 || sCand > nVMid || sCand == hmm_.activeState_) continue;
                        const auto uMeas = static_cast<std::size_t>(sMeas);
                        const auto uCand = static_cast<std::size_t>(sCand);
                        const double refPrevNew = prevMidStateAmp0_[uMeas];
                        const double maxEnvNew = maxMidStateAmp_[uMeas];
                        const double maxEnvCand = maxMidStateAmp_[uCand];
                        const double rNewML = midToLongCombRatio(candFundHz, fAct);
                        const bool freshVsLong = !nimbleMidLegPeaks.has_value() ||
                            (rNewML >= 1.12 && rNewML >= rActML * 1.18);
                        if (freshVsLong &&
                            pk.amplitude >= std::max({baseGate * 0.38, refPrevNew * 1.52, maxEnvNew * 1.32}) &&
                            (sCand == sMeas || std::abs(candFundHz - fAct) < fastMidPf.bin * 3.10 || curMidAmp[uCand] == 0.0 || curMidAmp[uCand] >= maxEnvCand * 1.25) &&
                            pk.amplitude > bestNewAmp) {
                            bestNewAmp = pk.amplitude;
                            bestNewHz = candFundHz;
                        }
                    }
                    if (bestNewHz > 0.0) {
                        legatoSwitchHops_ = 12u;
                        legatoTargetHz_ = bestNewHz;
                    }
                }
                for (int si = 1; si <= nVMid; ++si) {
                    const auto ui = static_cast<std::size_t>(si);
                    if (hmm_.voicedHops_ <= 2) {
                        maxMidStateAmp_[ui] = std::max(maxMidStateAmp_[ui], curMidAmp[ui]);
                    } else {
                        maxMidStateAmp_[ui] = std::max(maxMidStateAmp_[ui] * 0.988, curMidAmp[ui]);
                    }
                }
                prevMidStateAmp0_ = prevMidStateAmp1_;
                prevMidStateAmp1_ = curMidAmp;
            }
        } else {
            legatoPrevMidBaseHz_ = 0.0;
        }

        std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> stateObs{};
        evaluateSwipeCandidates(nsdf, peaks, lowerHz, upperHz, baseGate, onsetActive, stateObs,
                                0.0, 0.0, legatoTargetHz_);
        if (nimbleMidLegPeaks.has_value() &&
            ((legatoSwitchHops_ > 0 && legatoTargetHz_ >= 90.0 && legatoTargetHz_ <= 1150.0) || hasCloseLowMidSuppressed)) {
            std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> nimbleObs{};
            const NsdfResult midNsdf = overlapMidNsdf_.analyse(ring_, end_, middleSize, rate_, std::max(lowerHz, 85.0), upperHz,
                                                     freeze, onsetActive, config_.noiseSuppression,
                                                     config_.inputProfile, baseGate, false, false);
            evaluateSwipeCandidates(midNsdf, *nimbleMidLegPeaks, std::max(lowerHz, 85.0), upperHz, baseGate,
                                    onsetActive, nimbleObs,
                                    0.0, 0.0, legatoTargetHz_);
            const int nVNim = activeHmmVoiceCount();
            for (int s = 1; s <= nVNim; ++s) {
                const auto idx = static_cast<std::size_t>(s);
                const bool matchTarget = (legatoSwitchHops_ > 0 && legatoTargetHz_ >= 90.0 &&
                    nimbleObs[idx].valid && nimbleObs[idx].hz >= 90.0 &&
                    std::abs(cents(nimbleObs[idx].hz, legatoTargetHz_)) <= 48.0);
                const bool matchActiveClose = (hasCloseLowMidSuppressed && hmm_.isVoiced() &&
                    hmm_.activeHz_ >= 90.0 && s == hmm_.activeState_ && nimbleObs[idx].valid);
                if (matchTarget || matchActiveClose) {
                    if (!stateObs[idx].valid || nimbleObs[idx].score > stateObs[idx].score) {
                        stateObs[idx] = nimbleObs[idx];
                    }
                }
            }
        }

        // Nimble 85.3 ms (1024-sample @ 12 kHz) High-Register Assist (>1350 Hz, F6..C8):
        // Ultra-high piano keys (especially D7..C8) ring for only 60-110 ms, getting diluted -6 dB
        // inside a 171 ms (2048) or 341 ms (4096) Hann window. Scoring >1350 Hz on 1024 captures them at full crest!
        if (recentTrebleHoldHops_ > 0) --recentTrebleHoldHops_;
        double confirmedLineHz = 0.0;
        double shortLadderHz = 0.0;
        double liveOctaveUpHz = 0.0;
        if (upwardOctaveHops_ > 0) {
            if (hmm_.isVoiced() && upwardOctaveTargetHz_ > 0.0 &&
                std::abs(cents(hmm_.activeHz_, upwardOctaveTargetHz_)) <= 45.0) {
                upwardOctaveHops_ = 0;
                upwardOctaveTargetHz_ = 0.0;
            } else {
                --upwardOctaveHops_;
            }
        }
        const double shortMinHz = 1145.0;
        const double shortMidMinHz = 880.0;
        if (size != shortSize && end_ >= shortSize + hop_ && upperHz > shortMidMinHz &&
            (onsetActive || !hmm_.isVoiced() || hmm_.activeHz_ > 865.0 || peaks.highBandRms >= baseGate * 0.25)) {
            if (!short_.isFloorSeeded() && middle_.isFloorSeeded()) {
                short_.seedFloorFrom(middle_);
            }
            if (bootShort) shortTreblePeaks.emplace(*bootShort);
            else shortTreblePeaks.emplace(short_.analyse(ring_, end_, rate_, hop_, lowerHz, freeze, onsetActive,
                                                         config_.noiseSuppression, config_.inputProfile, baseGate));
            bool shActPassivelyDecaying = false;
            if (chromaticMode && config_.inputProfile == InputProfile::mic) {
                // Check treble abandoned-note slots on short_ for instant trill/re-strike release:
                double restruckTrebleHz = 0.0;
                for (auto& sl : suppressedLegato_) {
                    if (sl.hops == 0 || sl.hz < 880.0) continue;
                    const double shOld = shortTreblePeaks->cleanAmpNearHz(sl.hz);
                    const double mainOld = peaks.cleanAmpNearHz(sl.hz);
                    if (shOld < baseGate * 0.08 && mainOld < baseGate * 0.10) {
                        sl = SuppressedLegatoNote{};
                    } else if ((shOld >= sl.minAmp * 1.34 + baseGate * 0.12 && shOld >= mainOld * 1.06) ||
                               (shOld >= sl.minAmp * 1.54 + baseGate * 0.14)) {
                        restruckTrebleHz = sl.hz;
                        sl = SuppressedLegatoNote{};
                    } else {
                        sl.minAmp = std::min(sl.minAmp, shOld);
                    }
                }

                shortLadderHz = resolvedLowLadder(*shortTreblePeaks);

                // Per-pitch causal short-vs-main treble & upper-mid (880..4800 Hz) legato attack detector:
                const int nVShTrack = activeHmmVoiceCount();
                std::array<double, CausalPitchHmm::kMaxVoices + 1> curShAmp{};
                for (const auto& pk : shortTreblePeaks->peaks) {
                    if (pk.hz < 860.0) continue;
                    if (pk.hz > upperHz) break;
                    if (pk.snr < 3.40 || pk.sharpness < 0.46) continue;
                    int dStr = -1;
                    const int sIdx = resolveHmmStateIndex(pk.hz, dStr);
                    if (sIdx >= 1 && sIdx <= nVShTrack) {
                        const auto uIdx = static_cast<std::size_t>(sIdx);
                        curShAmp[uIdx] = std::max(curShAmp[uIdx], pk.amplitude);
                    }
                }
                if (!hmm_.isVoiced() || legatoPrevShBaseHz_ <= 0.0 ||
                    std::abs(cents(hmm_.activeHz_, legatoPrevShBaseHz_)) > 58.0) {
                    legatoPrevShBaseHz_ = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
                    prevShStateAmp0_ = curShAmp;
                    prevShStateAmp1_ = curShAmp;
                    maxShStateAmp_ = curShAmp;
                } else {
                    const double fAct = hmm_.activeHz_;
                    const auto uAct = static_cast<std::size_t>(std::clamp(hmm_.activeState_, 1, nVShTrack));
                    const double shAct = (fAct >= 860.0)
                        ? std::max(curShAmp[uAct], shortTreblePeaks->cleanAmpNearHz(fAct))
                        : fastMidPf.cleanAmpNearHz(fAct);
                    const double mainAct = peaks.cleanAmpNearHz(fAct);
                    const double refPrevShAct = std::max(prevShStateAmp0_[uAct], prevShStateAmp1_[uAct]);
                    shActPassivelyDecaying = (fAct >= 860.0)
                        ? (shAct <= mainAct * 1.06 && (refPrevShAct <= 0.0 || shAct <= refPrevShAct * 1.10))
                        : midActPassivelyDecaying;
                    if (restruckTrebleHz > 0.0 && hmm_.voicedHops_ >= 2 && shActPassivelyDecaying &&
                        std::abs(cents(restruckTrebleHz, fAct)) >= 68.0) {
                        legatoSwitchHops_ = 12u;
                        legatoTargetHz_ = restruckTrebleHz;
                    }
                    if (hmm_.voicedHops_ >= 3 && shActPassivelyDecaying && shAct >= baseGate * 0.30 &&
                        shortTreblePeaks->bgNoiseRatio < 0.34 && shortTreblePeaks->rawHiFlatness < 0.62) {
                        double bestHiAmp = 0.0;
                        double bestHiHz = 0.0;
                        for (const auto& pk : shortTreblePeaks->peaks) {
                            if (pk.hz < std::max(880.0, lowerHz)) continue;
                            if (pk.hz > upperHz) break;
                            const double minSnrReq = strongMode ? ((shortTreblePeaks->bgNoiseRatio < 0.24) ? 3.85 : 4.35) : 3.95;
                            if (pk.snr < minSnrReq || pk.sharpness < 0.52) continue;
                            if (pk.amplitude < std::max(baseGate * 0.38, shAct * 0.16)) continue;
                            if (std::abs(cents(pk.hz, fAct)) < 68.0) continue;
                            if (CausalPitchHmm::isUpperIntegerOvertone(pk.hz, fAct)) continue;
                            if (shortLadderHz > 0.0 && CausalPitchHmm::isUpperIntegerOvertone(pk.hz, shortLadderHz)) continue;
                            if (isSuppressedLegatoFundamental(pk.hz, 46.0)) continue;
                            bool isHighOrderActHarm = false;
                            for (int hk = 2; hk <= 25; ++hk) {
                                if (fAct * static_cast<double>(hk) > upperHz * 1.04) break;
                                for (double bS : {0.0, 0.00010}) {
                                    const double fHk = fAct * static_cast<double>(hk) *
                                        std::sqrt(1.0 + bS * static_cast<double>(hk * hk - 1));
                                    if (std::abs(cents(pk.hz, fHk)) <= 46.0) {
                                        isHighOrderActHarm = true;
                                        break;
                                    }
                                }
                                if (isHighOrderActHarm) break;
                            }
                            if (isHighOrderActHarm) continue;
                            int dStr = -1;
                            const int sCand = resolveHmmStateIndex(pk.hz, dStr);
                            if (sCand < 1 || sCand > nVShTrack || sCand == hmm_.activeState_) continue;
                            const auto uCand = static_cast<std::size_t>(sCand);
                            const double mainNew = peaks.cleanAmpNearHz(pk.hz);
                            const double refPrevShNew = prevShStateAmp0_[uCand];
                            if (pk.amplitude >= std::max(baseGate * 0.40, mainNew * 1.15) &&
                                pk.amplitude >= std::max(baseGate * 0.40, refPrevShNew * 1.55) &&
                                pk.amplitude > bestHiAmp) {
                                const double parent = freshLowerSeries(*shortTreblePeaks, peaks, pk, fAct);
                                // The independent bass handoff covers 3 x 68 Hz.
                                // A short window alone must not redirect below it.
                                if (parent > 0.0 && parent < 205.0) continue;
                                bestHiAmp = pk.amplitude;
                                bestHiHz = parent > 0.0 ? parent : pk.hz;
                            }
                        }
                        if (bestHiHz > 0.0) {
                            legatoSwitchHops_ = 12u;
                            legatoTargetHz_ = bestHiHz;
                        }
                    }
                    for (int si = 1; si <= nVShTrack; ++si) {
                        const auto ui = static_cast<std::size_t>(si);
                        if (hmm_.voicedHops_ <= 2) {
                            maxShStateAmp_[ui] = std::max(maxShStateAmp_[ui], curShAmp[ui]);
                        } else {
                            maxShStateAmp_[ui] = std::max(maxShStateAmp_[ui] * 0.962, curShAmp[ui]);
                        }
                    }
                    prevShStateAmp0_ = prevShStateAmp1_;
                    prevShStateAmp1_ = curShAmp;
                }

                const bool allowConfirm = !strongMode ||
                    (shortTreblePeaks->bgNoiseRatio < 0.28 && shortTreblePeaks->rawHiFlatness < 0.54);
                const double passiveActForLine = (hmm_.isVoiced() && hmm_.voicedHops_ >= 3 && shActPassivelyDecaying)
                    ? hmm_.activeHz_ : 0.0;
                if (allowConfirm && shortLadderHz <= 0.0)
                    confirmedLineHz = confirmTrebleLine(*shortTreblePeaks, peaks, upperHz, baseGate,
                                                        passiveActForLine, legatoTargetHz_);

                // Causal differential upward-octave strike detector (e.g. C6 -> C7, C7 -> C8):
                // A single bright note decays monotonically across 1f and 2f together, and a
                // same-key restrike surges 1f and 2f together. Only a fresh strike one octave
                // higher produces an impulsive >=1.95x short-window jump at 2*f0 above the longer
                // main window while 1f and 3f simultaneously decay and then collapse.
                if (hmm_.isVoiced() && hmm_.activeHz_ >= 400.0 && hmm_.activeHz_ * 2.0 <= upperHz * 1.005) {
                    const double fBase = hmm_.activeHz_;
                    const double sh1f = shortTreblePeaks->cleanAmpNearHz(fBase);
                    const double sh2f = shortTreblePeaks->cleanAmpNearHz(fBase * 2.0);
                    const double sh3f = (fBase * 3.0 <= upperHz)
                        ? shortTreblePeaks->cleanAmpNearHz(fBase * 3.0) : 0.0;
                    const double main1f = peaks.cleanAmpNearHz(fBase);
                    const double main2f = peaks.cleanAmpNearHz(fBase * 2.0);
                    if (prevOctBaseHz_ <= 0.0 || std::abs(cents(fBase, prevOctBaseHz_)) > 45.0) {
                        prevOctBaseHz_ = fBase;
                        prevOctSh1f_ = {sh1f, sh1f, sh1f};
                        prevOctSh2f_ = {sh2f, sh2f, sh2f};
                    } else {
                        const double refSh1f = std::max(prevOctSh1f_[0], prevOctSh1f_[1]);
                        const double refSh2f = std::min(prevOctSh2f_[0], prevOctSh2f_[1]);
                        if (hmm_.voicedHops_ >= 3 && refSh2f > 1e-7 && refSh1f >= baseGate * 0.25 &&
                            sh2f >= std::max(baseGate * 1.25, main2f * 1.50) &&
                            sh2f >= refSh2f * 1.95 &&
                            sh1f <= sh2f * 0.85 &&
                            sh1f <= std::max(main1f * 0.78, refSh1f * 0.85) &&
                            sh3f <= std::max(sh2f * 0.22, refSh1f * 0.65)) {
                            upwardOctaveHops_ = 22u;
                            upwardOctaveTargetHz_ = fBase * 2.0;
                            onsetActiveHops_ = std::max<unsigned>(onsetActiveHops_, 4u);
                        }
                        prevOctSh1f_[0] = prevOctSh1f_[1];
                        prevOctSh1f_[1] = prevOctSh1f_[2];
                        prevOctSh1f_[2] = sh1f;
                        prevOctSh2f_[0] = prevOctSh2f_[1];
                        prevOctSh2f_[1] = prevOctSh2f_[2];
                        prevOctSh2f_[2] = sh2f;
                    }
                } else if (!hmm_.isVoiced()) {
                    prevOctBaseHz_ = 0.0;
                }
                if (upwardOctaveHops_ > 0 && upwardOctaveTargetHz_ > 0.0) {
                    const double oldRoot = upwardOctaveTargetHz_ * 0.5;
                    const double curSh1f = shortTreblePeaks->cleanAmpNearHz(oldRoot);
                    const double curSh2f = shortTreblePeaks->cleanAmpNearHz(upwardOctaveTargetHz_);
                    const double curSh3f = (oldRoot * 3.0 <= upperHz)
                        ? shortTreblePeaks->cleanAmpNearHz(oldRoot * 3.0) : 0.0;
                    if (curSh2f >= baseGate * 0.80 && curSh1f <= curSh2f * 0.16 && curSh3f <= curSh2f * 0.10) {
                        liveOctaveUpHz = upwardOctaveTargetHz_;
                    }
                }
            }
            const double shHiBand = shortTreblePeaks->bandCleanRms(1150.0, upperHz);
            const double minShOnset = std::max(0.00028, baseGate * 0.52);
            double topDiscreteHiAmp = 0.0;
            for (const auto& pk : shortTreblePeaks->peaks) {
                if (pk.hz <= 1150.0) continue;
                if (pk.hz > upperHz) break;
                if (pk.snr >= 4.40 && pk.sharpness >= 0.58) {
                    topDiscreteHiAmp = std::max(topDiscreteHiAmp, pk.amplitude);
                }
            }
            if (config_.inputProfile == InputProfile::mic &&
                shortTreblePeaks->bgNoiseRatio < (strongMode ? 0.25 : 0.28) &&
                shortTreblePeaks->rawHiFlatness < 0.54 &&
                shHiBand > minShOnset &&
                topDiscreteHiAmp >= shHiBand * 0.52 &&
                ((prevShortHiRms_ <= minShOnset * 0.45 && shHiBand > minShOnset * 0.95) ||
                 (prevShortHiRms_ > 1e-7 && shHiBand > prevShortHiRms_ * 1.55))) {
                shortTrebleRestrike = true;
            }
            prevShortHiRms_ = (shHiBand > prevShortHiRms_)
                ? shHiBand
                : (prevShortHiRms_ * 0.80 + shHiBand * 0.20);
            const int nVShort = activeHmmVoiceCount();
            bool anyUpperShortPromoted = false;
            if (upperHz > shortMinHz) {
                std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> shortObs{};
                if (legatoSwitchHops_ > 0 && legatoTargetHz_ > shortMinHz) {
                    shortTrebleRestrike = true;
                }
                if (liveOctaveUpHz > 0.0) {
                    for (int s = 1; s <= nVShort; ++s) {
                        auto& cm = stateObs[static_cast<std::size_t>(s)];
                        if (cm.valid && std::abs(cents(cm.hz, liveOctaveUpHz * 0.5)) <= 45.0) {
                            cm = SwipeCandidate{};
                        }
                    }
                }
                evaluateSwipeCandidates(NsdfResult{}, *shortTreblePeaks, std::max(lowerHz, shortMinHz), upperHz,
                                        baseGate, onsetActive, shortObs, confirmedLineHz, liveOctaveUpHz, legatoTargetHz_);
                for (int s = 1; s <= nVShort; ++s) {
                    const auto idx = static_cast<std::size_t>(s);
                    bool is3rdHarmOfMid = false;
                    if (shortObs[idx].valid && shortObs[idx].hz >= 1145.0 && shortObs[idx].hz < 1420.0) {
                        const double fSub3 = shortObs[idx].hz / 3.0;
                        const auto* p1 = nearestPeak(peaks, fSub3, std::max(peaks.bin * 1.6, fSub3 * 0.025));
                        const auto* p2 = nearestPeak(peaks, fSub3 * 2.0, std::max(peaks.bin * 1.6, fSub3 * 0.050));
                        const auto* p3 = nearestPeak(peaks, shortObs[idx].hz, std::max(peaks.bin * 2.0, shortObs[idx].hz * 0.025));
                        const double ref3 = p3 ? p3->amplitude : baseGate;
                        if (p1 && p1->snr >= 3.0 && p2 && p2->snr >= 3.0 &&
                            p1->amplitude >= ref3 * 0.35 && p2->amplitude >= ref3 * 0.22) {
                            is3rdHarmOfMid = true;
                        }
                    }
                    bool hasTonalMid340to1145 = false;
                    if ((onsetActive || shortTrebleRestrike) && shortObs[idx].valid && shortObs[idx].hz >= 1950.0 && shortObs[idx].hz < 2300.0 &&
                        shortTreblePeaks->bgNoiseRatio < 0.22 && shortTreblePeaks->rawHiFlatness < 0.48) {
                        for (const auto& mpk : peaks.peaks) {
                            if (mpk.hz < 340.0) continue;
                            if (mpk.hz > 1145.0) break;
                            if (mpk.snr >= 3.25 && mpk.sharpness >= 0.46) {
                                hasTonalMid340to1145 = true;
                                break;
                            }
                        }
                    } else {
                        hasTonalMid340to1145 = true;
                    }
                    const bool isLiveOctUpShort = (liveOctaveUpHz > 0.0 && shortObs[idx].valid &&
                        std::abs(cents(shortObs[idx].hz, liveOctaveUpHz)) <= 45.0);
                    const bool isLiveLegatoShort = (legatoSwitchHops_ > 0 && legatoTargetHz_ > 0.0 &&
                        shortObs[idx].valid && !is3rdHarmOfMid &&
                        std::abs(cents(shortObs[idx].hz, legatoTargetHz_)) <= 48.0);
                    const bool blockShortMidOver = !isLiveOctUpShort && !isLiveLegatoShort && (
                        is3rdHarmOfMid ||
                        (shortObs[idx].hz < 2300.0 && hasTonalMid340to1145 &&
                         peaks.bandCleanRms(340.0, 1145.0) > std::max(1e-9, peaks.bandCleanRms(1150.0, upperHz)) * 2.10) ||
                        (shortObs[idx].hz < 1350.0 &&
                         peaks.bandCleanRms(480.0, 1145.0) > std::max(1e-9, peaks.bandCleanRms(1150.0, upperHz)) * 0.85));
                    if (!blockShortMidOver && shortObs[idx].valid && shortObs[idx].hz > shortMinHz) {
                        anyUpperShortPromoted = true;
                        if (!stateObs[idx].valid || shortObs[idx].score > stateObs[idx].score) {
                            stateObs[idx] = shortObs[idx];
                            fromShortTreble[idx] = true;
                        }
                    }
                }
            }
            bool anyMiddleAbove815 = false;
            for (int s = 1; s <= nVShort; ++s) {
                const auto& cm = stateObs[static_cast<std::size_t>(s)];
                if (cm.valid && cm.hz >= shortMidMinHz && cm.score >= 1.45) {
                    anyMiddleAbove815 = true;
                    break;
                }
            }
            // Rescue short 880..1145 Hz plucks (e.g. damped upper-mid harp strings) only when no >1145 Hz treble or middle_ >=880 Hz tone exists!
            const bool legatoTargetsShortMid = (legatoSwitchHops_ > 0 &&
                legatoTargetHz_ >= shortMidMinHz && legatoTargetHz_ <= shortMinHz);
            if ((!anyUpperShortPromoted || legatoTargetsShortMid) &&
                (!anyMiddleAbove815 || legatoTargetsShortMid) && lowerHz < shortMinHz) {
                std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> shortMidObs{};
                evaluateSwipeCandidates(NsdfResult{}, *shortTreblePeaks,
                                        std::max(lowerHz, shortMidMinHz), upperHz,
                                        baseGate, onsetActive, shortMidObs,
                                        0.0, liveOctaveUpHz, legatoTargetHz_);
                for (int s = 1; s <= nVShort; ++s) {
                    const auto idx = static_cast<std::size_t>(s);
                    if (!shortMidObs[idx].valid || shortMidObs[idx].hz < shortMidMinHz || shortMidObs[idx].hz > shortMinHz) continue;
                    const double shHz = shortMidObs[idx].hz;
                    const auto* shP0 = nearestPeak(*shortTreblePeaks, shHz, std::max(shortTreblePeaks->bin * 1.35, shHz * 0.025));
                    if (!shP0 || shP0->snr < 4.50 || shP0->sharpness < 0.58 || shP0->amplitude < baseGate * 0.38) {
                        continue;
                    }
                    const double shNb = std::max(1e-9, shortTreblePeaks->bandCleanRms(shHz * 0.86, std::min(upperHz, shHz * 1.16)));
                    double shHi = shortTreblePeaks->bandCleanRms(std::max(1150.0, shHz * 1.18), upperHz);
                    if (legatoTargetsShortMid && hmm_.isVoiced() && hmm_.activeHz_ > 1145.0 &&
                        std::abs(cents(shHz, legatoTargetHz_)) <= 48.0) {
                        const double actAmpSh = shortTreblePeaks->cleanAmpNearHz(hmm_.activeHz_);
                        shHi = std::sqrt(std::max(0.0, shHi * shHi - 0.56 * actAmpSh * actAmpSh));
                    }
                    if ((shP0->amplitude / shNb) < 0.43 || shHi >= shP0->amplitude * 0.85) {
                        continue;
                    }
                    bool isHarmOfLowerMid = false;
                    for (int divK = 2; divK <= 6; ++divK) {
                        const double fSub = shHz / static_cast<double>(divK);
                        if (fSub < 125.0) continue;
                        const auto* pSubMd = nearestPeak(peaks, fSub, std::max(peaks.bin * 1.25, fSub * 0.018));
                        const auto* pSubSh = nearestPeak(*shortTreblePeaks, fSub, std::max(shortTreblePeaks->bin * 1.20, fSub * 0.025));
                        const auto* p2SubMd = nearestPeak(peaks, fSub * 2.0, std::max(peaks.bin * 1.4, fSub * 0.032));
                        const auto* p2SubSh = nearestPeak(*shortTreblePeaks, fSub * 2.0, std::max(shortTreblePeaks->bin * 1.25, fSub * 0.032));
                        const bool mdComb = (pSubMd && pSubMd->snr >= 3.40 && pSubMd->sharpness >= 0.46 &&
                                             pSubMd->amplitude >= shP0->amplitude * ((divK <= 3) ? 0.35 : 0.25) &&
                                             (divK == 2 || (p2SubMd && p2SubMd->snr >= 3.00 && p2SubMd->amplitude >= shP0->amplitude * 0.20)));
                        const bool shComb = (pSubSh && pSubSh->snr >= 3.40 && pSubSh->sharpness >= 0.46 &&
                                             pSubSh->amplitude >= shP0->amplitude * ((divK <= 3) ? 0.32 : 0.24) &&
                                             (divK == 2 || (p2SubSh && p2SubSh->snr >= 3.00 && p2SubSh->amplitude >= shP0->amplitude * 0.20)));
                        if (mdComb || shComb) {
                            isHarmOfLowerMid = true;
                            break;
                        }
                    }
                    if (!isHarmOfLowerMid && (!stateObs[idx].valid || shortMidObs[idx].score > stateObs[idx].score)) {
                        stateObs[idx] = shortMidObs[idx];
                        fromShortTreble[idx] = true;
                    }
                }
            }
        } else {
            prevShortHiRms_ *= 0.85;
        }

        const int nActiveVoices = activeHmmVoiceCount();
        double bestMainScore = 0.0;
        for (int s = 1; s <= nActiveVoices; ++s) {
            const auto& cMain = stateObs[static_cast<std::size_t>(s)];
            if (cMain.valid && cMain.hz >= 880.0 && cMain.score >= 1.70) {
                recentTrebleHoldHops_ = std::max(recentTrebleHoldHops_, 20u);
            }
            // Never let >1150 Hz treble candidates prevent 4096-pt (2.93 Hz/bin) bass promotion,
            // while any valid <=1150 Hz note prevents false 1/7..1/8 sub-bass promotion!
            if (cMain.valid && cMain.hz <= 1150.0 &&
                (!fromShortTreble[static_cast<std::size_t>(s)] || cMain.score >= 1.60)) {
                bestMainScore = std::max(bestMainScore, cMain.score);
            }
        }
        // Dual-Window (2048 + 4096) Cold & Weak-Observation Promotion:
        // Never allow a weak 2048 candidate or a stray >1.5 kHz transient spike to block 4096 (2.93 Hz/bin) bass resolution!
        const double decisiveScore = !hmm_.isVoiced()
            ? ((sustainHops_ <= 6) ? (strongMode ? 1.92 : 1.72) : (strongMode ? 2.65 : 2.45))
            : (onsetActive ? 1.90 : 1.55);
        bool hasMidAdjSemitoneEvidence = false;
        if (chromaticMode && config_.inputProfile == InputProfile::mic &&
            (onsetActive || legatoSwitchHops_ > 0) &&
            hmm_.isVoiced() && hmm_.activeHz_ >= 115.0 && hmm_.activeHz_ <= 820.0 &&
            hmm_.activeState_ >= 1 && hmm_.activeState_ <= nActiveVoices) {
            const auto idxCur = static_cast<std::size_t>(hmm_.activeState_);
            const bool main1fPulled =
                (hmm_.activeHz_ >= 195.0 && stateObs[idxCur].valid &&
                 std::abs(cents(stateObs[idxCur].hz, hmm_.activeHz_)) >= 12.0);
            for (int dir : {-2, -1, 1, 2}) {
                const int sCandAdj = hmm_.activeState_ + dir;
                if (sCandAdj < 1 || sCandAdj > nActiveVoices) continue;
                const double fAdj = hmm_.activeHz_ * std::exp2(static_cast<double>(dir) / 12.0);
                const auto* p1Adj = nearestPeak(peaks, fAdj, std::max(peaks.bin * 0.95, fAdj * 0.022));
                const bool pulledTowardAdj =
                    (stateObs[idxCur].valid &&
                     static_cast<double>(dir) * cents(stateObs[idxCur].hz, hmm_.activeHz_) >= 5.5);
                if (!(p1Adj && p1Adj->snr >= 2.80) && !pulledTowardAdj) continue;
                int adjHits = 0;
                for (int hk = 2; hk <= 5; ++hk) {
                    const double fk = fAdj * static_cast<double>(hk);
                    if (fk >= upperHz) break;
                    const auto* pM = nearestPeak(peaks, fk, std::max(peaks.bin * 0.80, fk * 0.014));
                    if (pM && pM->snr >= 3.10 && pM->sharpness >= 0.44) ++adjHits;
                }
                if (adjHits >= 2 ||
                    (adjHits >= 1 && (main1fPulled || stateObs[static_cast<std::size_t>(sCandAdj)].valid))) {
                    hasMidAdjSemitoneEvidence = true;
                    break;
                }
            }
        }
        const bool activeMidLowOverlapCheck =
            (chromaticMode && config_.inputProfile == InputProfile::mic &&
             ((semitoneOverlapHops_ > 0) || hasMidAdjSemitoneEvidence));
        if ((bestMainScore < decisiveScore || activeMidLowOverlapCheck) && size != longSize && end_ >= longSize + hop_) {
            Spectrum& promoSpec = (bestMainScore < decisiveScore) ? long_ : overlapLong_;
            if (&promoSpec == &long_) {
                if (!long_.isFloorSeeded() && middle_.isFloorSeeded()) {
                    long_.seedFloorFrom(middle_);
                }
            } else if (!overlapLong_.isFloorSeeded()) {
                if (long_.isFloorSeeded()) overlapLong_.seedFloorFrom(long_);
                else if (middle_.isFloorSeeded()) overlapLong_.seedFloorFrom(middle_);
            }
            promotedPeaks.emplace(promoSpec.analyse(ring_, end_, rate_, hop_, lowerHz, freeze, onsetActive,
                                                    config_.noiseSuppression, config_.inputProfile, baseGate));
            std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> longObs{};
            evaluateSwipeCandidates(nsdf, *promotedPeaks, lowerHz, upperHz, baseGate, onsetActive, longObs,
                                    0.0, liveOctaveUpHz, legatoTargetHz_);
            bool promotedWonTop = false;
            bool handledSemitoneOverlap = false;

            if (activeMidLowOverlapCheck && hmm_.isVoiced() &&
                hmm_.activeState_ >= 1 && hmm_.activeState_ <= nActiveVoices) {
                auto hasDistinctLongComb = [&](const SwipeCandidate& lc) -> bool {
                    if (!lc.valid || lc.hz < 100.0 || lc.hz > 880.0) return false;
                    const auto* p1L = nearestPeak(*promotedPeaks, lc.hz, std::max(promotedPeaks->bin * 1.15, lc.hz * 0.016));
                    int upperHitsL = 0;
                    for (int hk = 2; hk <= 5; ++hk) {
                        const double fk = lc.hz * static_cast<double>(hk);
                        if (fk >= upperHz) break;
                        const auto* pkL = nearestPeak(*promotedPeaks, fk, std::max(promotedPeaks->bin * 1.25, fk * 0.016));
                        if (pkL && pkL->snr >= 2.70 && pkL->sharpness >= 0.40) ++upperHitsL;
                    }
                    if (p1L && p1L->snr >= 2.90 && p1L->sharpness >= 0.42) {
                        return (upperHitsL >= 1) || (p1L->snr >= 5.20 && p1L->sharpness >= 0.56);
                    }
                    return (lc.hz < 115.0 && upperHitsL >= 3);
                };
                auto recentToLongHarmRatio = [&](double f0) -> double {
                    double numSq = 0.0;
                    double denSq = 0.0;
                    for (int hk = 1; hk <= 6; ++hk) {
                        if (hk == 1 && f0 < 220.0) continue;
                        const double fk = f0 * static_cast<double>(hk);
                        if (fk >= upperHz) break;
                        const double w = (hk == 1) ? 0.35 : 1.0;
                        const double tolMid = (hk == 1)
                            ? std::max(peaks.bin * 0.62, fk * 0.014)
                            : std::max(peaks.bin * 0.85, fk * 0.016);
                        const double tolLng = std::max(promotedPeaks->bin * 1.10, fk * 0.015);
                        const auto* pMid = nearestPeak(peaks, fk, tolMid);
                        const auto* pLng = nearestPeak(*promotedPeaks, fk, tolLng);
                        const double aMid = (pMid && pMid->snr >= 2.40) ? pMid->amplitude : 0.0;
                        const double aLng = (pLng && pLng->snr >= 2.40) ? pLng->amplitude : 0.0;
                        if (aMid > 0.0 || aLng > 0.0) {
                            numSq += w * aMid * aMid;
                            denSq += w * aLng * aLng;
                        }
                    }
                    return (denSq > 1e-16) ? std::sqrt(numSq / denSq) : 1.0;
                };

                const int sAct = hmm_.activeState_;
                const auto idxAct = static_cast<std::size_t>(sAct);
                if (hasDistinctLongComb(longObs[idxAct])) {
                    int bestAdjState = -1;
                    for (int dir : {-2, -1, 1, 2}) {
                        const int sAdj = sAct + dir;
                        if (sAdj < 1 || sAdj > nActiveVoices) continue;
                        if (isSuppressedLegatoFundamental(hmm_.activeHz_ * std::exp2(static_cast<double>(dir) / 12.0), 42.0)) {
                            continue;
                        }
                        const auto idxAdj = static_cast<std::size_t>(sAdj);
                        if (!hasDistinctLongComb(longObs[idxAdj])) continue;
                        const double sepC = std::abs(cents(longObs[idxAdj].hz, longObs[idxAct].hz));
                        if (sepC >= 68.0 && sepC <= 245.0) {
                            if (bestAdjState < 0 || longObs[idxAdj].score > longObs[static_cast<std::size_t>(bestAdjState)].score) {
                                bestAdjState = sAdj;
                            }
                        }
                    }
                    if (bestAdjState > 0) {
                        const auto idxAdj = static_cast<std::size_t>(bestAdjState);
                        handledSemitoneOverlap = true;
                        promotedWonTop = true;
                        semitoneOverlapHops_ = 48u;
                        stateObs[idxAct] = longObs[idxAct];
                        stateObs[idxAdj] = longObs[idxAdj];
                        const double rAct = recentToLongHarmRatio(longObs[idxAct].hz);
                        const double rAdj = recentToLongHarmRatio(longObs[idxAdj].hz);
                        if (rAdj >= 1.06 && rAdj > rAct * 1.16) {
                            stateObs[idxAdj].score = std::max({stateObs[idxAdj].score,
                                                               stateObs[idxAct].score + 0.55,
                                                               strongMode ? 2.35 : 2.18});
                            stateObs[idxAct].score = std::min(stateObs[idxAct].score, strongMode ? 0.65 : 0.52);
                            semitoneSwitchOnset = true;
                            const double oldMidAmp = peaks.cleanAmpNearHz(longObs[idxAct].hz);
                            if (oldMidAmp >= baseGate * 0.25) {
                                recordSuppressedLegatoNote(longObs[idxAct].hz, oldMidAmp, 64u);
                            }
                        } else {
                            stateObs[idxAdj].score = std::min(stateObs[idxAdj].score,
                                                              std::min(stateObs[idxAct].score - 0.25,
                                                                       strongMode ? 0.78 : 0.65));
                        }
                    } else if (std::abs(cents(longObs[idxAct].hz, hmm_.activeHz_)) <= 6.0 &&
                               (!stateObs[idxAct].valid ||
                                std::abs(cents(stateObs[idxAct].hz, hmm_.activeHz_)) >= 7.5)) {
                        for (int dir : {-1, 1}) {
                            const double fAdjExpect = hmm_.activeHz_ * std::exp2(static_cast<double>(dir) / 12.0);
                            int adjOverHits = 0;
                            for (int hk = 2; hk <= 5; ++hk) {
                                const double fk = fAdjExpect * static_cast<double>(hk);
                                if (fk >= upperHz) break;
                                const auto* pMid = nearestPeak(peaks, fk, std::max(peaks.bin * 0.85, fk * 0.015));
                                if (pMid && pMid->snr >= 2.85 && pMid->sharpness >= 0.40) ++adjOverHits;
                            }
                            if (adjOverHits >= 2) {
                                handledSemitoneOverlap = true;
                                promotedWonTop = true;
                                semitoneOverlapHops_ = std::max(semitoneOverlapHops_, 8u);
                                stateObs[idxAct] = longObs[idxAct];
                                break;
                            }
                        }
                    }
                }
            }

            if (!handledSemitoneOverlap && bestMainScore < decisiveScore) {
                double topMerged = bestMainScore;
                for (int s = 1; s <= nActiveVoices; ++s) {
                    const auto idx = static_cast<std::size_t>(s);
                    if (!longObs[idx].valid) continue;
                    // On a sharp pluck switch away from an already-voiced note, don't let 4096's 341ms old-note tail override 2048!
                    if (hmm_.isVoiced() && hardPluckOnset && s == hmm_.activeState_ && bestMainScore >= 1.65) {
                        continue;
                    }
                    if (!stateObs[idx].valid || longObs[idx].score > stateObs[idx].score) {
                        stateObs[idx] = longObs[idx];
                        if (longObs[idx].score > topMerged) {
                            topMerged = longObs[idx].score;
                            promotedWonTop = true;
                        }
                    }
                }
            }
            if (promotedWonTop) {
                activeMonoPeaks = &*promotedPeaks;
                result.windowSamples = longSize * factor_;
                result.centerSample = inputSamples_ - (longSize / 2 - 1) * factor_ - filter_.size() / 2;
            }
        }

        // Reject only the unsupported common divisor, not its actual upper
        // notes. The main and decimated windows can each nominate it.
        if (trackBassOverlap) {
            for (auto& c : stateObs) {
                if (c.valid && splitBassPair(peaks, c.hz)) c = SwipeCandidate{};
            }
        }

        // Parallel 4:1 Decimated Sub-Bass Analyzer (~3 kHz rate, 1.465 Hz/bin @ 2048 or 2.93 Hz/bin @ 1024):
        // Runs continuously without waiting for lastMonoHz_ < 26 Hz, breaking the ultraSize deadlock so
        // cold-start C0 (16.35 Hz) and B0 (30.87 Hz) resolve every harmonic & T0 period immediately!
        const double subRate = rate_ * 0.25;
        const std::size_t subHop = std::max<std::size_t>(1, hop_ / 4);
        if (lowerHz < 68.0 && subEnd_ >= 1024 + subHop && subRate >= 1500.0) {
            const bool useSub2048 = (subEnd_ >= 2048 + subHop);
            Spectrum& activeSubSpec = useSub2048 ? subSpec2048_ : subSpec1024_;
            if (useSub2048 && !subSpec2048_.isFloorSeeded() && subSpec1024_.isFloorSeeded()) {
                subSpec2048_.seedFloorFrom(subSpec1024_);
            }
            subBassPeaks.emplace(activeSubSpec.analyse(subRing_, subEnd_, subRate, subHop, lowerHz, freeze,
                                                       onsetActive, config_.noiseSuppression,
                                                       config_.inputProfile, baseGate));
            const bool subSettlingNoise = ((activeSubSpec.isSettling() &&
                                            (subBassPeaks->bgNoiseRatio >= 0.10 || subBassPeaks->rawSpectralRms < baseGate * 11.0)) ||
                                           (chromaticMode && !hmm_.isVoiced() && sequence_ < 58 &&
                                            subBassPeaks->rawSpectralRms < baseGate * 3.2)) &&
                                          !onsetActive &&
                                          config_.inputProfile == InputProfile::mic;
            const std::size_t subWin = useSub2048 ? 2048 : 1024;
            const double subUpperHz = std::min(upperHz, subRate * 0.44);
            const bool allowSubInfra = (config_.inputProfile == InputProfile::pickup) || (lowerHz < 36.0);
            NsdfResult subNsdf = subNsdf_.analyse(subRing_, subEnd_, subWin, subRate, lowerHz, subUpperHz,
                                                  freeze, onsetActive, config_.noiseSuppression,
                                                  config_.inputProfile, baseGate, allowSubInfra, false, 0.0);
            // If <65 Hz room rumble dominates MIC, also run a >74 Hz overtone-band sub-NSDF pass that strips
            // <65 Hz fan/HVAC hum while recovering exact T0 periodicity from C0 (5f..18f) & B0 (3f..16f)!
            const bool subRumbleHeavy = (config_.inputProfile == InputProfile::mic) &&
                (subBassPeaks->musicalRms < subBassPeaks->rawSpectralRms * 0.78 || subBassPeaks->bgNoiseRatio >= 0.24);
            if (subRumbleHeavy) {
                const NsdfResult cleanOverNsdf = subNsdf_.analyse(subRing_, subEnd_, subWin, subRate, lowerHz, subUpperHz,
                                                                  freeze, onsetActive, config_.noiseSuppression,
                                                                  config_.inputProfile, baseGate, false, true, 74.0);
                for (const auto& km : cleanOverNsdf.maxima) {
                    if (km.hz < 95.0) {
                        subNsdf.maxima.push_back(km);
                        subNsdf.maxClarity = std::max(subNsdf.maxClarity, km.clarity);
                    }
                }
                if ((!subNsdf.valid || cleanOverNsdf.clarity > subNsdf.clarity) && cleanOverNsdf.valid) {
                    subNsdf.valid = true;
                    subNsdf.hz = cleanOverNsdf.hz;
                    subNsdf.clarity = cleanOverNsdf.clarity;
                }
            }

            std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> subObs{};
            evaluateSwipeCandidates(subNsdf, *subBassPeaks, lowerHz, subUpperHz, baseGate, onsetActive, subObs);

            // Identify strongest >= 68 Hz main-rate fundamental so sub-octaves of active guitar notes never intrude
            double bestUpperMainScore = 0.0;
            double bestUpperMainHz = 0.0;
            const int nVoices = activeHmmVoiceCount();
            for (int s = 1; s <= nVoices; ++s) {
                const auto& mc = stateObs[static_cast<std::size_t>(s)];
                if (mc.valid && mc.hz >= 68.0 && mc.score > bestUpperMainScore) {
                    bestUpperMainScore = mc.score;
                    bestUpperMainHz = mc.hz;
                }
            }

            for (int s = 1; s <= nVoices; ++s) {
                if (subSettlingNoise) break;
                const auto& sc = subObs[static_cast<std::size_t>(s)];
                if (!sc.valid || sc.hz >= 68.0) continue;
                // Do this before the EP recovery path can erase a real upper.
                if (trackBassOverlap && splitBassPair(peaks, sc.hz)) continue;
                // Suppress <55 Hz E0/F0/F#0 keybed/stand thud remnants in the 682ms sub-bass window right after high treble pings,
                // while passing intentional high-clarity bass strikes (e.g. F6 -> A0 / B0 with full ladder)!
                if (chromaticMode && recentTrebleHoldHops_ > 0 && sc.hz < 55.0 &&
                    !(sc.clarity >= 0.70 && sc.score >= 2.35)) {
                    continue;
                }
                // Block sub-harmonic ghosts of an already strong >= 68 Hz main-band note (e.g. 6E2 -> E1/E0, B3 -> B0, E6/60 -> F0),
                // EXCEPT when subBassPeaks proves sc.hz is a true EP/bass fundamental whose sibling harmonics (e.g. 2f under 3f,
                // or 1f/3f under hollow 2f) cannot be explained by bestUpperMainHz!
                bool provenEpSubFundamental = false;
                if (config_.inputProfile == InputProfile::mic &&
                    bestUpperMainHz >= 64.0 && bestUpperMainHz <= 215.0 && sc.hz >= 26.0 && sc.hz < 66.0) {
                    const double ratioCheck = bestUpperMainHz / std::max(1.0, sc.hz);
                    const double kNear = std::round(ratioCheck);
                    const int kInt = static_cast<int>(kNear);
                    const bool extSubHalf = (kInt == 2 && sc.hz >= 42.8 && sc.hz < 70.0);
                    if ((kInt == 2 ? (sc.hz < 38.0 || extSubHalf) : (sc.hz < 53.0)) && bestUpperMainHz <= 160.0 &&
                        (!extSubHalf || (!repeatingLineWave(50.0) && !repeatingLineWave(60.0))) &&
                        kInt >= 2 && kInt <= 5 && std::abs(ratioCheck - kNear) <= (extSubHalf ? 0.018 : 0.035)) {
                        const Fit mainF12 = fitAt(sc.hz, *activeMonoPeaks, 12);
                        const Fit subF12  = fitAt(sc.hz, *subBassPeaks, 12);
                        const auto* rootUpperPk = (static_cast<std::size_t>(kInt - 1) < 12)
                            ? mainF12.peaks[static_cast<std::size_t>(kInt - 1)]
                            : nullptr;
                        double maxUpperMultAmp = rootUpperPk ? rootUpperPk->amplitude : 0.0;
                        for (int mUp = 2; mUp * kInt <= 12; ++mUp) {
                            if (const auto* upPk = mainF12.peaks[static_cast<std::size_t>(mUp * kInt - 1)]) {
                                maxUpperMultAmp = std::max(maxUpperMultAmp, upPk->amplitude);
                            }
                        }
                        const bool upperHasRealRoot = (rootUpperPk && rootUpperPk->snr >= 2.85 &&
                                                       rootUpperPk->amplitude >= std::max(baseGate, maxUpperMultAmp * 0.22));
                        const double refM = std::max({baseGate, maxUpperMultAmp, activeMonoPeaks->spectralRms * 0.35});
                        int nmCnt = 0, cpCnt = 0;
                        double h2AmpMax = 0.0, h3AmpMax = 0.0, h4AmpMax = 0.0;
                        bool h2Hit = false, h3Locked = false, h4Hit = false;
                        for (int hOrd = (extSubHalf ? 1 : 2); hOrd <= 12; ++hOrd) {
                            if ((hOrd % kInt) == 0) continue;
                            const auto* mp = mainF12.peaks[static_cast<std::size_t>(hOrd - 1)];
                            const auto* sp = subF12.peaks[static_cast<std::size_t>(hOrd - 1)];
                            const double minRelM = (kInt == 3) ? 0.0032 : (extSubHalf ? 0.014 : 0.011);
                            const bool tightM = !extSubHalf || (mp && std::abs(cents(mp->hz, sc.hz * hOrd)) <= 14.0);
                            const bool tightS = !extSubHalf || (sp && std::abs(cents(sp->hz, sc.hz * hOrd)) <= 14.0);
                            const bool hitM = (mp && tightM && mp->snr >= 2.85 && mp->sharpness >= 0.40 &&
                                               mp->amplitude >= std::max(baseGate * 0.26, refM * minRelM));
                            const bool hitS = (sp && tightS && sp->snr >= 2.85 && sp->sharpness >= 0.40 &&
                                               sp->amplitude >= std::max(baseGate * 0.26, refM * minRelM));
                            if (hitM || hitS) {
                                ++nmCnt;
                                const double bestH = std::max(hitM ? mp->amplitude : 0.0, hitS ? sp->amplitude : 0.0);
                                if (hOrd == 2) { h2Hit = true; h2AmpMax = bestH; }
                                else if (hOrd == 3) { h3Locked = true; h3AmpMax = bestH; }
                                else if (hOrd == 4) { h4Hit = true; h4AmpMax = bestH; }
                                if ((hOrd == 5 && kInt != 5) || hOrd == 7 || hOrd == 11) ++cpCnt;
                            }
                        }
                        if (upperHasRealRoot && extSubHalf) {
                            if (h3Locked && ((h3AmpMax >= refM * 1.35 && nmCnt >= 2) ||
                                             (h3AmpMax >= refM * 0.22 && nmCnt >= 3 && cpCnt >= 1))) {
                                provenEpSubFundamental = true;
                            }
                        } else if (upperHasRealRoot &&
                                   ((nmCnt >= 3 && cpCnt >= 1) ||
                                    (kInt == 3 && nmCnt >= 2 && cpCnt >= 1) ||
                                    (kInt == 3 && h2Hit && h4Hit && h4AmpMax >= refM * 0.08 && h4AmpMax >= h2AmpMax * 2.4))) {
                            provenEpSubFundamental = true;
                        }
                    }
                    if (!provenEpSubFundamental &&
                        (kNear == 2.0 || kNear == 3.0 || kNear == 4.0) && std::abs(ratioCheck - kNear) <= 0.045) {
                        const Fit subF = fitAt(sc.hz, *subBassPeaks, 6);
                        const auto* sp1 = subF.peaks[0];
                        const auto* sp2 = subF.peaks[1];
                        const auto* sp3 = subF.peaks[2];
                        const auto* sp4 = subF.peaks[3];
                        const auto* sp6 = subF.peaks[5];
                        if (kNear == 3.0 && sp2 && sp3 && sp2->snr >= 2.90 && sp2->sharpness >= 0.44 &&
                            sp2->amplitude >= sp3->amplitude * 0.09 &&
                            cents(sp3->hz / 3.0, sp2->hz * 0.5) >= -1.25 &&
                            cents(sp3->hz / 3.0, sp2->hz * 0.5) <= 20.0) {
                            provenEpSubFundamental = true;
                        } else if (kNear == 4.0 && sp2 && sp3 && sp4 &&
                                   sp2->snr >= 2.80 && sp3->snr >= 2.80 &&
                                   sp2->amplitude >= sp4->amplitude * 0.08 &&
                                   sp3->amplitude >= sp4->amplitude * 0.08) {
                            provenEpSubFundamental = true;
                        } else if (kNear == 2.0 && sp2 &&
                                   !(hmm_.activeHz_ >= 75.0 && !onsetActive) &&
                                   (!sp4 || sp4->amplitude < sp2->amplitude * 0.18) &&
                                   (!sp6 || sp6->amplitude < sp2->amplitude * 0.12)) {
                            const bool subHas3 = (sp3 && sp3->snr >= 2.85 && sp3->sharpness >= 0.44 &&
                                                  sp3->amplitude >= sp2->amplitude * 0.08);
                            const bool subHas1 = (sp1 && sp1->snr >= 3.05 && sp1->sharpness >= 0.45 &&
                                                  sp1->amplitude >= sp2->amplitude * 0.075 &&
                                                  sp2->amplitude >= sp1->amplitude * 1.45 &&
                                                  !repeatingLineWave(50.0) && !repeatingLineWave(60.0));
                            if (subHas3 || subHas1) {
                                provenEpSubFundamental = true;
                            }
                        }
                    }
                    if (provenEpSubFundamental) {
                        for (int ms = 1; ms <= nVoices; ++ms) {
                            auto& mc = stateObs[static_cast<std::size_t>(ms)];
                            if (mc.valid && std::abs(cents(mc.hz, sc.hz * kNear)) <= 45.0) {
                                mc = SwipeCandidate{};
                            }
                        }
                    }
                }
                if (!provenEpSubFundamental && bestUpperMainHz >= 68.0 &&
                    bestUpperMainScore >= ((bestUpperMainHz >= 880.0) ? 1.25 : 1.45)) {
                    const double ratio = bestUpperMainHz / std::max(1.0, sc.hz);
                    const double nearInt = std::round(ratio);
                    if (nearInt >= 2.0 && nearInt <= 72.0 &&
                        std::abs(ratio - nearInt) <= std::min(0.18, std::max(0.045, nearInt * 0.0045))) {
                        continue;
                    }
                    if (bestUpperMainHz >= 880.0 && (sc.hz < 55.0 || sc.score < bestUpperMainScore + 0.95)) {
                        continue;
                    }
                    // On fresh string switch during rapid walk (>= 68 Hz onset) or two-note legato overlap in 682 ms sub-window
                    // (where overlapping mid-bass harmonics across 68..520 Hz can momentarily form a spurious <64 Hz difference-frequency comb),
                    // never let a non-harmonic <64 Hz sub-window chimera override a decisive brand-new >=68 Hz main note!
                    const bool twoMidBassNotesOverlapping =
                        (sc.hz < 64.0 && bestUpperMainHz >= 68.0 && bestUpperMainHz <= 520.0 &&
                         bestUpperMainScore >= 1.55 &&
                         hmm_.isVoiced() && hmm_.activeHz_ >= 68.0 && hmm_.activeHz_ <= 520.0 &&
                         std::abs(cents(bestUpperMainHz, hmm_.activeHz_)) > 65.0);
                    if (twoMidBassNotesOverlapping && sc.score < bestUpperMainScore + 0.85) {
                        continue;
                    }
                    if (onsetActive && sc.score < bestUpperMainScore + 0.45) {
                        continue;
                    }
                }
                auto& dst = stateObs[static_cast<std::size_t>(s)];
                if (!dst.valid || sc.score > dst.score) {
                    dst = sc;
                    fromSubBass[static_cast<std::size_t>(s)] = true;
                }
            }
        }

        // Do not let the faster short window acquire an overtone before
        // the low-frequency window has enough cycles to score its true root.
        if (shortLadderHz > 0.0 && !hmm_.isVoiced()) {
            for (auto& c : stateObs) {
                if (c.valid && CausalPitchHmm::isUpperIntegerOvertone(c.hz, shortLadderHz))
                    c = SwipeCandidate{};
            }
        }

        if (chromaticMode && config_.inputProfile == InputProfile::mic && shortTreblePeaks) {
            const double anchor = hmm_.isVoiced() ? hmm_.activeHz_ :
                (recentTrebleHoldHops_ > 0 && hmm_.releaseAnchorHops_ >= 48u ? hmm_.releaseAnchorHz_ : 0.0);
            if (anchor >= 880.0) {
                const auto& pf = *shortTreblePeaks;
                const auto* pk = nearestPeak(pf, anchor, std::max(pf.bin * 1.5, anchor * 0.022));
                if (pk && pk->snr >= 5.0 && pk->amplitude >= baseGate * 0.14) {
                    for (auto& c : stateObs) {
                        if (!c.valid || c.hz >= 0.75 * anchor) continue;
                        const bool subharmonic = CausalPitchHmm::isUpperIntegerOvertone(pk->hz, c.hz) &&
                            !hasIndependentLowerNote(pf, c.hz, *pk);
                        // A weak sympathetic line is not a fresh, lower
                        // pluck. The normal idle gate or an independently
                        // resolved series can establish the new note.
                        const bool weakTail = !strongMode && shortLadderHz <= 0.0 &&
                            pf.cleanAmpNearHz(c.hz) < baseGate * 0.90 &&
                            pf.bandCleanRms(c.hz * 0.96, c.hz * 1.04) < baseGate * 0.90;
                        if (subharmonic || weakTail) c = SwipeCandidate{};
                    }
                }
            }
        }

        const bool checkStationaryMains = chromaticMode && !hmm_.isVoiced() &&
            (config_.inputProfile == InputProfile::mic || peaks.rawSpectralRms < 0.038);
        if (checkStationaryMains) {
            for (double line : {50.0, 60.0}) {
                if (!repeatingLineWave(line)) continue;
                for (auto& c : stateObs) {
                    if (!c.valid || c.hz > 720.0) continue;
                    const double ratio2 = 2.0 * c.hz / line;
                    const double ratio3 = 3.0 * c.hz / line;
                    if (std::abs(ratio2 - std::round(ratio2)) < 0.042 ||
                        (c.hz < line && std::abs(ratio3 - std::round(ratio3)) < 0.042)) {
                        c = {};
                    }
                }
            }
        }

        // Advance multi-frame <74.8 Hz harmonic-period persistence once per hop
        if (pendingLowPersistHz_ > 0.0) {
            if (lowPersistHz_ > 0.0 && std::abs(cents(pendingLowPersistHz_, lowPersistHz_)) <= 20.0) {
                if (lowPersistHops_ < 100u) ++lowPersistHops_;
                lowPersistHz_ = 0.5 * lowPersistHz_ + 0.5 * pendingLowPersistHz_;
            } else {
                lowPersistHz_ = pendingLowPersistHz_;
                lowPersistHops_ = 1u;
            }
        } else if (!hmm_.isVoiced()) {
            lowPersistHz_ = 0.0;
            lowPersistHops_ = 0u;
        }

        // Buffer the highest-scoring pre-lock observation (not the lowest occupied MIDI state index!)
        if (!hmm_.isVoiced()) {
            const auto best = std::max_element(stateObs.begin() + 1, stateObs.begin() + nActiveVoices + 1,
                [](const SwipeCandidate& a, const SwipeCandidate& b) { return a.score < b.score; });
            if (!best->valid || (acqCount_ > 0 && std::abs(cents(best->hz, acqBuf_[acqCount_ - 1])) > 18.0)) {
                acqCount_ = 0;
            }
            if (best->valid) {
                if (acqCount_ == acqBuf_.size()) {
                    std::move(acqBuf_.begin() + 1, acqBuf_.end(), acqBuf_.begin());
                    --acqCount_;
                }
                acqBuf_[acqCount_++] = best->hz;
            }
        }

        // Carrier-Tracking PLL Sustain Coasting & Live Peg-Turn Observation Injection:
        // Once a note has been verified by multi-harmonic SWIPE'+HMM (>=4 hops), allow high-coherence narrowband
        // PLL tracks (even a single surviving 2f or 3f partial!) to sustain the note and glide smoothly across
        // chromatic semitones while turning the peg, yielding immediately if a fresh pluck onset excites another string!
        const unsigned maxPllCoastHops = strongMode ? 132u : 265u;
        if (hmm_.isVoiced() && hmm_.voicedHops_ >= 4 && !inAttackBlank && !hardPluckOnset && !onsetActive &&
            pllSteppedPreHmm && prePllConf >= (strongMode ? 0.46 : 0.50) && prePllF0 >= lowerHz && prePllF0 <= upperHz &&
            !lockIn_.hasPartialSurge() && pllCoastHops_ < maxPllCoastHops) {
            bool strongCompetingNewNote = false;
            const double compThresh = strongMode ? 1.62 : 1.45;
            for (int s = 1; s <= nActiveVoices; ++s) {
                const auto& c = stateObs[static_cast<std::size_t>(s)];
                if (c.valid && std::abs(cents(c.hz, prePllF0)) > ((onsetActive || semitoneOverlapHops_ > 0) ? 62.0 : 85.0) && c.score >= compThresh) {
                    if (CausalPitchHmm::isUpperIntegerOvertone(c.hz, prePllF0)) continue;
                    strongCompetingNewNote = true;
                    break;
                }
            }
            if (!strongCompetingNewNote) {
                double coastTarget = 0.0;
                int coastStr = -1;
                if (resolveMonoTarget(prePllF0, coastTarget, coastStr)) {
                    const int coastState = resolveHmmStateIndex(prePllF0, coastStr);
                    const bool validTrackStep = (coastState == hmm_.activeState_) ||
                        (chromaticMode && std::abs(coastState - hmm_.activeState_) <= 1);
                    if (validTrackStep && coastState >= 1 && coastState <= CausalPitchHmm::kMaxVoices) {
                        auto& slot = stateObs[static_cast<std::size_t>(coastState)];
                        const double selfHoldThresh = strongMode ? 1.25 : 1.10;
                        if (slot.valid && slot.score >= selfHoldThresh) {
                            pllCoastHops_ = 0;
                        } else {
                            ++pllCoastHops_;
                            double coastHz = prePllF0;
                            if (lastMonoHz_ > 0.0 && prePllTracks <= 2) {
                                const double maxStepC = (lockIn_.pegSlewStrength() >= 0.35)
                                    ? 16.0
                                    : ((pllCoastHops_ <= 3) ? 1.10 : 2.85);
                                const double dcCoast = std::clamp(cents(prePllF0, lastMonoHz_), -maxStepC, maxStepC);
                                coastHz = lastMonoHz_ * std::exp2(dcCoast / 1200.0);
                            }
                            slot.valid = true;
                            slot.stateIdx = coastState;
                            slot.matchedString = coastStr;
                            slot.hz = coastHz;
                            slot.targetHz = coastTarget;
                            slot.score = std::max(slot.score, (strongMode ? 1.22 : 1.08) + 0.65 * prePllConf);
                            slot.clarity = std::max(slot.clarity, prePllConf);
                            slot.snrProm = std::max(slot.snrProm, std::clamp(0.22 + 0.68 * prePllConf * prePllConf, 0.12, 0.88));
                        }
                    }
                }
            }
        }

        const double hmmEnvRms = (config_.inputProfile == InputProfile::mic && lowerHz >= 25.0)
            ? std::max(activeMonoPeaks->musicalRms, lockIn_.compositeCarrierRms())
            : activeMonoPeaks->spectralRms;
        // Post-merge (<1160 Hz middle/long vs >1150 Hz short/middle) overtone suppression,
        // non-overlapping hop click guard, and unified single-partial treble 2-hop accumulator:
        if (config_.inputProfile == InputProfile::mic) {
            if (chromaticMode && (!hmm_.isVoiced() || hmm_.activeHz_ >= 740.0)) {
                double fastPureHiHz = 0.0;
                double fastPureHiAmp = 0.0;
                auto scanPureHi = [&](const PeakFrame& pf) {
                    for (const auto& pk : pf.peaks) {
                        if (pk.hz < 740.0 || pk.hz > upperHz) continue;
                        const bool qualHi = (pk.snr >= 5.20 && pk.sharpness >= 0.54) ||
                                            (pk.hz >= 1150.0 && pk.snr >= 3.85 && pk.sharpness >= 0.58 && pk.coherence >= 0.55);
                        if (!qualHi ||
                            pk.amplitude < std::max(baseGate * 0.40, pf.musicalStrongest * 0.07)) {
                            continue;
                        }
                        bool subRoot = false;
                        for (int divK : {2, 3, 4, 5}) {
                            const double sf = pk.hz / static_cast<double>(divK);
                            if (sf < 185.0) continue;
                            const auto* spk1 = nearestPeak(pf, sf, std::max(pf.bin * 1.30, sf * 0.025));
                            const auto* spk2 = nearestPeak(*activeMonoPeaks, sf, std::max(activeMonoPeaks->bin * 1.30, sf * 0.025));
                            if ((spk1 && spk1->snr >= 3.10 && spk1->sharpness >= 0.40 && spk1->amplitude >= pk.amplitude * 0.12) ||
                                (spk2 && spk2->snr >= 3.10 && spk2->sharpness >= 0.40 && spk2->amplitude >= pk.amplitude * 0.12)) {
                                subRoot = true;
                                break;
                            }
                        }
                        if (!subRoot && pk.amplitude > fastPureHiAmp) {
                            fastPureHiHz = pk.hz;
                            fastPureHiAmp = pk.amplitude;
                        }
                    }
                };
                scanPureHi(peaks);
                if (activeMonoPeaks != &peaks) {
                    scanPureHi(*activeMonoPeaks);
                }
                if (shortTreblePeaks.has_value()) {
                    scanPureHi(*shortTreblePeaks);
                }
                if (fastPureHiHz >= 740.0) {
                    for (int s = 1; s <= nActiveVoices; ++s) {
                        auto& lc = stateObs[static_cast<std::size_t>(s)];
                        if (lc.valid && fastPureHiHz >= 780.0 && lc.hz >= 260.0 && lc.hz < 520.0 &&
                            std::abs(cents(fastPureHiHz, lc.hz * 3.0)) <= 48.0) {
                            const Fit lf3 = fitAt(lc.hz, *activeMonoPeaks, 4);
                            const double a1 = (lf3.peaks[0] && lf3.peaks[0]->snr >= 2.50) ? lf3.peaks[0]->amplitude : 0.0;
                            const double a2 = (lf3.peaks[1] && lf3.peaks[1]->snr >= 2.80) ? lf3.peaks[1]->amplitude : 0.0;
                            const double a3 = (lf3.peaks[2] && lf3.peaks[2]->snr >= 2.80) ? lf3.peaks[2]->amplitude : 0.0;
                            const double a4 = (lf3.peaks[3] && lf3.peaks[3]->snr >= 2.80) ? lf3.peaks[3]->amplitude : 0.0;
                            const Fit lf3Mid = fitAt(lc.hz, peaks, 4);
                            const double m1 = (lf3Mid.peaks[0] && lf3Mid.peaks[0]->snr >= 2.50) ? lf3Mid.peaks[0]->amplitude : 0.0;
                            const double m2 = (lf3Mid.peaks[1] && lf3Mid.peaks[1]->snr >= 2.80) ? lf3Mid.peaks[1]->amplitude : 0.0;
                            const double m3 = (lf3Mid.peaks[2] && lf3Mid.peaks[2]->snr >= 2.80) ? lf3Mid.peaks[2]->amplitude : 0.0;
                            const double m4 = (lf3Mid.peaks[3] && lf3Mid.peaks[3]->snr >= 2.80) ? lf3Mid.peaks[3]->amplitude : 0.0;
                            const double refMain3 = std::max(a3, baseGate);
                            const double refMid3  = std::max(m3, baseGate);
                            const bool hollowMain = (a3 > 0.0 && a1 < refMain3 * 0.55 && a2 < refMain3 * 0.10 && a4 < refMain3 * 0.10);
                            const bool hollowMid  = (m3 == 0.0) || (m1 < refMid3 * 0.55 && m2 < refMid3 * 0.10 && m4 < refMid3 * 0.10);
                            if (hollowMain && hollowMid) {
                                lc = SwipeCandidate{};
                                continue;
                            }
                        }
                        if (!lc.valid || lc.hz < 26.0 || lc.hz >= 210.0 || fastPureHiHz <= lc.hz * 4.5) continue;
                        int sbCnt = 0;
                        const auto* mainHiPk = nearestPeak(*activeMonoPeaks, fastPureHiHz,
                                                           std::max(activeMonoPeaks->bin * 2.2, fastPureHiHz * 0.024));
                        const double mainHiRefAmp = mainHiPk ? mainHiPk->amplitude : (fastPureHiAmp * 0.50);
                        const auto* midHiPk = nearestPeak(peaks, fastPureHiHz,
                                                          std::max(peaks.bin * 2.2, fastPureHiHz * 0.024));
                        const double midHiRefAmp = midHiPk ? midHiPk->amplitude : (fastPureHiAmp * 0.65);
                        for (int step : {-2, -1, 1, 2}) {
                            const double sbHz = fastPureHiHz + static_cast<double>(step) * lc.hz;
                            if (sbHz < 160.0 || sbHz > upperHz || std::abs(sbHz - fastPureHiHz) < 22.0) continue;
                            const double tolMain = std::max(activeMonoPeaks->bin * 1.6, lc.hz * 0.085);
                            const double tolMid  = std::max(peaks.bin * 1.6, lc.hz * 0.085);
                            const auto* sbMain = nearestPeak(*activeMonoPeaks, sbHz, tolMain);
                            const auto* sbMid  = nearestPeak(peaks, sbHz, tolMid);
                            bool hitSb = (sbMain && sbMain->snr >= 2.70 && sbMain->amplitude >= mainHiRefAmp * 0.12) ||
                                         (sbMid  && sbMid->snr  >= 2.85 && sbMid->amplitude  >= midHiRefAmp  * 0.14);
                            if (!hitSb && shortTreblePeaks.has_value() && lc.hz >= 78.0) {
                                const auto* sbSh = nearestPeak(*shortTreblePeaks, sbHz,
                                                               std::max(shortTreblePeaks->bin * 1.35, lc.hz * 0.085));
                                if (sbSh && sbSh->snr >= 4.20 && sbSh->amplitude >= fastPureHiAmp * 0.24) {
                                    hitSb = true;
                                }
                            }
                            if (hitSb) ++sbCnt;
                        }
                        if (sbCnt >= ((lc.hz < 64.0) ? 2 : 1)) continue;
                        if (lc.hz < 64.0) {
                            const PeakFrame& lowPf = (fromSubBass[static_cast<std::size_t>(s)] && subBassPeaks.has_value())
                                ? *subBassPeaks
                                : *activeMonoPeaks;
                            const Fit lfSub = fitAt(lc.hz, lowPf, 10);
                            double maxSubA = baseGate * 0.5;
                            double subPow = 0.0;
                            int subOwn2to10 = 0;
                            int curSubRun = 0, maxSubRun = 0;
                            for (std::size_t hi = 0; hi < 10; ++hi) {
                                if (lfSub.peaks[hi] && lfSub.peaks[hi]->snr >= 2.70 && lfSub.peaks[hi]->sharpness >= 0.40) {
                                    maxSubA = std::max(maxSubA, lfSub.peaks[hi]->amplitude);
                                    subPow += lfSub.peaks[hi]->amplitude * lfSub.peaks[hi]->amplitude;
                                    if (hi >= 1) ++subOwn2to10;
                                    ++curSubRun;
                                    maxSubRun = std::max(maxSubRun, curSubRun);
                                } else {
                                    curSubRun = 0;
                                }
                            }
                            const bool genuineSubBassLadder = (subOwn2to10 >= 4 && maxSubRun >= 3 &&
                                                               subPow >= (fastPureHiAmp * fastPureHiAmp) * 0.14);
                            if (!genuineSubBassLadder && fastPureHiAmp >= maxSubA * 0.16) {
                                lc = SwipeCandidate{};
                            }
                            continue;
                        }
                        const Fit lf4 = fitAt(lc.hz, *activeMonoPeaks, 10);
                        const double l0a = (lf4.peaks[0] && lf4.peaks[0]->snr >= 2.40) ? lf4.peaks[0]->amplitude : 0.0;
                        double maxLow16 = std::max(l0a, baseGate * 0.5);
                        double lowPow16 = l0a * l0a;
                        int own26 = 0;
                        int own7to10 = 0;
                        bool hasOdd135 = (lf4.peaks[0] && lf4.peaks[0]->snr >= 2.65);
                        for (std::size_t hi = 1; hi < 6; ++hi) {
                            if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.70) {
                                maxLow16 = std::max(maxLow16, lf4.peaks[hi]->amplitude);
                                lowPow16 += lf4.peaks[hi]->amplitude * lf4.peaks[hi]->amplitude;
                            }
                        }
                        for (std::size_t hi = 1; hi < 6; ++hi) {
                            if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.70 && lf4.peaks[hi]->amplitude >= maxLow16 * 0.06) {
                                ++own26;
                                if (hi == 2 || hi == 4) hasOdd135 = true;
                            }
                        }
                        for (std::size_t hi = 6; hi < 10; ++hi) {
                            if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.90 && lf4.peaks[hi]->sharpness >= 0.42 &&
                                lf4.peaks[hi]->amplitude >= maxLow16 * 0.06) {
                                ++own7to10;
                            }
                        }
                        const bool hasOwn23 =
                            (lf4.peaks[1] && lf4.peaks[1]->snr >= 3.00 && lf4.peaks[1]->amplitude >= maxLow16 * 0.08 &&
                             lf4.peaks[2] && lf4.peaks[2]->snr >= 2.85 && lf4.peaks[2]->amplitude >= maxLow16 * 0.06);
                        const bool richOwnSeries = ((own26 + own7to10) >= 4) ||
                                                   (own26 >= 2 && hasOdd135 && lowPow16 >= (mainHiRefAmp * mainHiRefAmp) * 0.10);
                        if (!hasOwn23 && !richOwnSeries && mainHiRefAmp >= maxLow16 * 0.18) {
                            lc = SwipeCandidate{};
                        }
                    }
                }
            }
            double bestMergedLowScore = 0.0;
            double domUpperMidPairPow = 0.0;
            int domUpperMidIdx = -1;
            for (int s = 1; s <= nActiveVoices; ++s) {
                const auto& c = stateObs[static_cast<std::size_t>(s)];
                if (c.valid && c.hz >= 65.0 && c.hz < 1160.0) {
                    bool skipIsolatedMidHiKnock = false;
                    if (c.hz >= 880.0 && c.hz <= 1150.0 &&
                        (!hmm_.isVoiced() || hmm_.activeHz_ >= 1145.0)) {
                        const PeakFrame& mhPf = (fromShortTreble[static_cast<std::size_t>(s)] && shortTreblePeaks.has_value())
                            ? *shortTreblePeaks
                            : *activeMonoPeaks;
                        const Fit mh4 = fitAt(c.hz, mhPf, 4);
                        const double p0A = mh4.peaks[0] ? mh4.peaks[0]->amplitude : (baseGate * 0.5);
                        const bool own23 =
                            (mh4.peaks[1] && mh4.peaks[1]->snr >= 2.95 && mh4.peaks[1]->sharpness >= 0.42 &&
                             mh4.peaks[1]->amplitude >= p0A * 0.045) ||
                            (mh4.peaks[2] && mh4.peaks[2]->snr >= 2.95 && mh4.peaks[2]->sharpness >= 0.42 &&
                             mh4.peaks[2]->amplitude >= p0A * 0.035);
                        if (!own23) {
                            for (int hs = 1; hs <= nActiveVoices; ++hs) {
                                const auto& hc = stateObs[static_cast<std::size_t>(hs)];
                                if (hc.valid && hc.hz > std::max(1480.0, c.hz * 1.55) &&
                                    std::abs(cents(hc.hz, c.hz * 2.0)) > 45.0 &&
                                    std::abs(cents(hc.hz, c.hz * 3.0)) > 45.0) {
                                    skipIsolatedMidHiKnock = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (!skipIsolatedMidHiKnock && c.score > bestMergedLowScore) bestMergedLowScore = c.score;
                    if (c.hz >= 480.0 && c.score >= 1.26) {
                        const Fit mFit = fitAt(c.hz, *activeMonoPeaks, 2);
                        if (mFit.peaks[0] && mFit.peaks[0]->snr >= 3.00 &&
                            mFit.peaks[1] && mFit.peaks[1]->snr >= 3.00) {
                            const double pairPow = mFit.peaks[0]->amplitude * mFit.peaks[0]->amplitude +
                                                   mFit.peaks[1]->amplitude * mFit.peaks[1]->amplitude;
                            if (pairPow > domUpperMidPairPow) {
                                domUpperMidPairPow = pairPow;
                                domUpperMidIdx = s;
                            }
                        }
                    }
                }
            }
            const double lowDomThresh = strongMode ? 1.55 : 1.75;
            if (bestMergedLowScore >= 1.26) {
                const double prevRef = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
                for (int s = 1; s <= nActiveVoices; ++s) {
                    auto& c = stateObs[static_cast<std::size_t>(s)];
                    if (!c.valid || c.hz <= 1150.0) continue;
                    const PeakFrame& hiFrame = (fromShortTreble[static_cast<std::size_t>(s)] && shortTreblePeaks.has_value())
                        ? *shortTreblePeaks
                        : *activeMonoPeaks;
                    const Fit hiFit = fitAt(c.hz, hiFrame, 4);
                    const double hi1fAmp = hiFit.peaks[0] ? hiFit.peaks[0]->amplitude : 0.0;
                    const bool hasReal2f = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.85 &&
                                            hiFit.peaks[0] && hiFit.peaks[1]->amplitude >= hiFit.peaks[0]->amplitude * 0.06);
                    bool integerOvertoneOfLow = false;
                    double lowBaseMaxAmp = 0.0;
                    double lowFund1fAmp = 0.0;
                    int bestLowIdx = -1;
                    for (int ls = 1; ls <= nActiveVoices; ++ls) {
                        const auto& lc = stateObs[static_cast<std::size_t>(ls)];
                        if (!lc.valid || lc.hz < 30.0 || lc.hz >= 1160.0 || lc.score < 1.26) continue;
                        if (CausalPitchHmm::isUpperIntegerOvertone(c.hz, lc.hz)) {
                            const Fit lFit = fitAt(lc.hz, *activeMonoPeaks, 4);
                            if (((lc.hz < 210.0 && c.hz > lc.hz * 7.5) ||
                                 (lc.hz >= 850.0 && c.hz > lc.hz * 3.5)) &&
                                !(lFit.peaks[1] && lFit.peaks[1]->snr >= 2.80) &&
                                !(lFit.peaks[2] && lFit.peaks[2]->snr >= 2.80)) {
                                continue;
                            }
                            if (lc.hz >= 360.0 && lc.hz < 520.0 && c.hz >= 1145.0 &&
                                std::abs(cents(c.hz, lc.hz * 3.0)) <= 48.0) {
                                const double same3Main = (lFit.peaks[2] && lFit.peaks[2]->snr >= 2.40)
                                    ? lFit.peaks[2]->amplitude : hi1fAmp;
                                const Fit lFitMid = fitAt(lc.hz, peaks, 4);
                                const double same3Mid = (lFitMid.peaks[2] && lFitMid.peaks[2]->snr >= 2.40)
                                    ? lFitMid.peaks[2]->amplitude : hi1fAmp;
                                const bool realLowMain =
                                    (lFit.peaks[1] && lFit.peaks[1]->snr >= 2.85 && lFit.peaks[1]->amplitude >= same3Main * 0.10) ||
                                    (lFit.peaks[0] && lFit.peaks[0]->snr >= 2.60 && lFit.peaks[0]->amplitude >= same3Main * 0.60);
                                const bool realLowMid =
                                    (lFitMid.peaks[1] && lFitMid.peaks[1]->snr >= 2.85 && lFitMid.peaks[1]->amplitude >= same3Mid * 0.10) ||
                                    (lFitMid.peaks[0] && lFitMid.peaks[0]->snr >= 2.60 && lFitMid.peaks[0]->amplitude >= same3Mid * 0.60);
                                if (!realLowMain && !realLowMid) {
                                    continue;
                                }
                            }
                            if (lFit.peaks[0] && lFit.peaks[0]->snr >= 3.10 && lFit.peaks[0]->sharpness >= 0.48) {
                                lowFund1fAmp = std::max(lowFund1fAmp, lFit.peaks[0]->amplitude);
                                if (bestLowIdx < 0 || lc.score > stateObs[static_cast<std::size_t>(bestLowIdx)].score) {
                                    bestLowIdx = ls;
                                }
                            }
                            if (lc.score >= 1.50 || (lFit.peaks[0] && lFit.peaks[0]->snr >= 3.40)) {
                                integerOvertoneOfLow = true;
                                for (int h = 0; h < 3; ++h) {
                                    if (lFit.peaks[h]) lowBaseMaxAmp = std::max(lowBaseMaxAmp, lFit.peaks[h]->amplitude);
                                }
                            }
                        }
                    }
                    const auto* sameWinHiPk = nearestPeak(*activeMonoPeaks, c.hz, std::max(activeMonoPeaks->bin * 1.6, c.hz * 0.024));
                    const double sameWinHi1fAmp = sameWinHiPk ? sameWinHiPk->amplitude : hi1fAmp;
                    const double lowBaseCandHz = (bestLowIdx > 0) ? stateObs[static_cast<std::size_t>(bestLowIdx)].hz : 0.0;
                    const bool directOctaveOfStrong1f =
                        (bestLowIdx > 0 && lowBaseCandHz >= 960.0 &&
                         std::abs(cents(c.hz, lowBaseCandHz * 2.0)) <= 45.0 &&
                         lowFund1fAmp >= std::max(baseGate * 0.35, sameWinHi1fAmp * 0.65));
                    const Fit bestLowFit3 = (bestLowIdx > 0) ? fitAt(lowBaseCandHz, *activeMonoPeaks, 3) : Fit{};
                    const bool suspectHalfClickUnderTreble =
                        (bestLowIdx > 0 && lowBaseCandHz >= 740.0 &&
                         std::abs(cents(c.hz, lowBaseCandHz * 2.0)) <= 48.0 &&
                         lowFund1fAmp < sameWinHi1fAmp * 0.42 &&
                         (!bestLowFit3.peaks[2] || bestLowFit3.peaks[2]->snr < 2.65) &&
                         (!bestLowFit3.peaks[0] || bestLowFit3.peaks[0]->coherence < 0.56));
                    // If a real <1160 Hz fundamental 1f (480..1160 Hz, B4..D6) is simultaneously ringing
                    // (even when 4f of a >=960 Hz string like C6 gives 2f C7 a non-zero second partial), suppress the 2f octave!
                    if (integerOvertoneOfLow &&
                        ((hi1fAmp < lowBaseMaxAmp * 2.20) ||
                         directOctaveOfStrong1f ||
                         (!hasReal2f && !suspectHalfClickUnderTreble && lowFund1fAmp >= hi1fAmp * 0.12))) {
                        if (bestLowIdx > 0 && stateObs[static_cast<std::size_t>(bestLowIdx)].score < (strongMode ? 1.88 : 1.72) &&
                            lowFund1fAmp >= hi1fAmp * 0.14) {
                            stateObs[static_cast<std::size_t>(bestLowIdx)].score =
                                std::max(stateObs[static_cast<std::size_t>(bestLowIdx)].score,
                                         std::min(c.score * 0.94, strongMode ? 1.96 : 1.82));
                        }
                        c = SwipeCandidate{};
                        continue;
                    }
                    const bool isVerifiedNonHarmLegato = (!integerOvertoneOfLow &&
                        legatoSwitchHops_ > 0 && legatoTargetHz_ > 1150.0 &&
                        std::abs(cents(c.hz, legatoTargetHz_)) <= 48.0);
                    const double hi2fAmp = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.60) ? hiFit.peaks[1]->amplitude : 0.0;
                    const double hiPairPow = hi1fAmp * hi1fAmp + hi2fAmp * hi2fAmp;
                    if (!isVerifiedNonHarmLegato && domUpperMidPairPow > 0.0 && hiPairPow < domUpperMidPairPow * 0.28 &&
                        !(prevRef > 1150.0 && std::abs(cents(c.hz, prevRef)) <= 62.0)) {
                        if (domUpperMidIdx > 0 && stateObs[static_cast<std::size_t>(domUpperMidIdx)].score < (strongMode ? 1.88 : 1.72)) {
                            stateObs[static_cast<std::size_t>(domUpperMidIdx)].score =
                                std::max(stateObs[static_cast<std::size_t>(domUpperMidIdx)].score,
                                         std::min(c.score * 0.94, strongMode ? 1.96 : 1.82));
                        }
                        c = SwipeCandidate{};
                        continue;
                    }
                    if (bestMergedLowScore < lowDomThresh) continue;
                    if (isVerifiedNonHarmLegato) continue;
                    if (prevRef > 1150.0 && std::abs(cents(c.hz, prevRef)) <= 62.0) continue;
                    if (!hasReal2f || bestMergedLowScore >= c.score * 0.85) {
                        c = SwipeCandidate{};
                    }
                }
            }
            {
                // Measure 2nd-order high-pass (4*sin^2(pi*f/fs): -48 dB @ 116 Hz thud, +6..10 dB @ 3..4.2 kHz)
                // across 4 non-overlapping hop_ (23.8 ms) blocks to reject 5..12 ms UI/keybed clicks that sit inside
                // overlapping 85.3 ms short_ windows without adding 1 ms of latency to real 55..110 ms B7/C8 strings!
                bool isTransientClickImpulse = false;
                if (hop_ >= 64 && end_ >= hop_ * 4 + 3) {
                    std::array<double, 4> blkPow{};
                    double sumPow = 0.0;
                    double maxPrevPow = 0.0;
                    for (std::size_t b = 0; b < 4; ++b) {
                        const std::uint64_t bStart = end_ - (4 - b) * hop_;
                        double acc = 0.0;
                        for (std::size_t j = 0; j < hop_; ++j) {
                            const std::uint64_t idxS = bStart + j;
                            const double x0 = ring_[idxS & (ringSize - 1)];
                            const double x1 = ring_[(idxS - 1) & (ringSize - 1)];
                            const double x2 = ring_[(idxS - 2) & (ringSize - 1)];
                            const double d2 = x0 - 2.0 * x1 + x2;
                            acc += d2 * d2;
                        }
                        blkPow[b] = acc / static_cast<double>(hop_);
                        sumPow += blkPow[b];
                        if (b < 3) maxPrevPow = std::max(maxPrevPow, blkPow[b]);
                    }
                    const double maxAllPow = std::max(maxPrevPow, blkPow[3]);
                    // On Hop 2 of a <=12 ms click, the impulse sits in blkPow[1] or blkPow[2] (>=82% of 95 ms HF power)
                    // while the brand-new non-overlapping 23.8 ms hop blkPow[3] has collapsed (<6.0% of peak power)!
                    if (sumPow > 1e-12 && maxPrevPow > 1e-12 &&
                        (maxAllPow / sumPow) >= 0.82 && blkPow[3] < maxPrevPow * 0.060) {
                        isTransientClickImpulse = true;
                    }
                }

                // Conditional 48 kHz Split-Band Treble-Overtone Sidecar Wake:
                // Evaluates 4.5..19.2 kHz 2f..4f stiff-string harmonics ONLY when >=1150 Hz treble candidates
                // or a voiced >=1145 Hz track exist, keeping <1150 Hz bass/midrange CPU impact near 0.00%.
                const std::uint64_t syncRawEnd = (rawEnd_ > filter_.size() / 2)
                    ? (rawEnd_ - filter_.size() / 2)
                    : 0;
                bool wantTrebleSidecar = (config_.sampleRate >= 24000 &&
                                          syncRawEnd >= TrebleHarmonicSidecar::kFftSize &&
                                          hmm_.isVoiced() && hmm_.activeHz_ >= 1145.0);
                if (!wantTrebleSidecar && config_.sampleRate >= 24000 &&
                    syncRawEnd >= TrebleHarmonicSidecar::kFftSize) {
                    for (int s = 1; s <= nActiveVoices; ++s) {
                        const auto& cs = stateObs[static_cast<std::size_t>(s)];
                        if (cs.valid && cs.hz > 1150.0) {
                            wantTrebleSidecar = true;
                            break;
                        }
                    }
                }
                if (wantTrebleSidecar) {
                    const double freezeF0 = hmm_.isVoiced()
                        ? ((lastMonoHz_ > 0.0) ? lastMonoHz_ : hmm_.activeHz_)
                        : 0.0;
                    trebleSidecar_.analyse(rawRing_, syncRawEnd, static_cast<double>(config_.sampleRate),
                                           static_cast<std::size_t>(factor_) * hop_, freezeF0);
                }
                const bool sidecarReady = trebleSidecar_.isReadyFor(syncRawEnd);

                // Disambiguate >=2300 Hz treble notes (D7..C8) from incoherent 1150..2200 Hz 1/2 sub-octave hammer-click ripples:
                // Only suppresses f_lo ~= f_hi/2 when f_hi has verified >4.6 kHz 2f/3f overtones while f_lo lacks odd harmonics
                // (3*f_lo, 5*f_lo) AND exhibits click-like low coherence (<0.56) and <38% amplitude relative to f_hi.
                if (sidecarReady) {
                    for (int sHi = 1; sHi <= nActiveVoices; ++sHi) {
                        const auto& cHi = stateObs[static_cast<std::size_t>(sHi)];
                        if (!cHi.valid || cHi.hz < 2300.0) continue;
                        const PeakFrame& hiPf = (fromShortTreble[static_cast<std::size_t>(sHi)] && shortTreblePeaks.has_value())
                            ? *shortTreblePeaks
                            : *activeMonoPeaks;
                        const auto* pkHi = nearestPeak(hiPf, cHi.hz, std::max(hiPf.bin * 1.5, cHi.hz * 0.022));
                        if (!pkHi || pkHi->snr < 5.0) continue;
                        const auto scHi = trebleSidecar_.verify(cHi.hz, pkHi->snr, pkHi->amplitude, false);
                        if (!scHi.verified) continue;
                        for (int sLo = 1; sLo <= nActiveVoices; ++sLo) {
                            if (sLo == sHi) continue;
                            auto& cLo = stateObs[static_cast<std::size_t>(sLo)];
                            if (!cLo.valid || cLo.hz <= 1150.0 || cLo.hz > 2250.0) continue;
                            if (std::abs(cents(cHi.hz, cLo.hz * 2.0)) > 48.0) continue;
                            if (hmm_.isVoiced() && std::abs(cents(cLo.hz, hmm_.activeHz_)) <= 60.0) continue;
                            const PeakFrame& loPf = (fromShortTreble[static_cast<std::size_t>(sLo)] && shortTreblePeaks.has_value())
                                ? *shortTreblePeaks
                                : *activeMonoPeaks;
                            const Fit loFit3 = fitAt(cLo.hz, loPf, 3);
                            const double lo1fAmp = loFit3.peaks[0] ? loFit3.peaks[0]->amplitude : 0.0;
                            const double lo1fCoh = loFit3.peaks[0] ? loFit3.peaks[0]->coherence : 0.0;
                            const bool hasMain3f = (loFit3.peaks[2] && loFit3.peaks[2]->snr >= 2.75);
                            const bool hasSidecarOdd = trebleSidecar_.hasOddHarmonicEvidence(
                                cLo.hz, std::max(1e-8, lo1fAmp * 0.0020));
                            if (!hasMain3f && !hasSidecarOdd && lo1fCoh < 0.56 && lo1fAmp < pkHi->amplitude * 0.44) {
                                cLo = SwipeCandidate{};
                            }
                        }
                    }
                }

                const bool noisyHissEnv = (activeMonoPeaks->bgNoiseRatio >= 0.30);
                const bool postLowReleaseTail = (!onsetActive && !hmm_.isVoiced() &&
                                                 hmm_.releaseAnchorHops_ > 40 &&
                                                 hmm_.releaseAnchorHz_ > 0.0 &&
                                                 hmm_.releaseAnchorHz_ < 1145.0);
                std::array<double, CausalPitchHmm::kMaxVoices + 1> nextTrHz{};
                std::array<double, CausalPitchHmm::kMaxVoices + 1> nextTrScore{};
                std::array<unsigned, CausalPitchHmm::kMaxVoices + 1> nextTrAge{};
                bool pendingCrispTrebleHop1 = false;
                for (int s = 1; s <= nActiveVoices; ++s) {
                    const auto idx = static_cast<std::size_t>(s);
                    auto& c = stateObs[idx];
                    if (c.valid && c.hz >= 880.0 && c.hz <= 1150.0) {
                        const bool isSameActiveMidHi = (hmm_.isVoiced() && hmm_.activeHz_ >= 875.0 &&
                                                        std::abs(cents(c.hz, hmm_.activeHz_)) <= 65.0);
                        if (fromShortTreble[idx] &&
                            ((isTransientClickImpulse && !isSameActiveMidHi) ||
                             (strongMode && activeMonoPeaks->bgNoiseRatio >= 0.28 && activeMonoPeaks->rawHiFlatness >= 0.56))) {
                            c = SwipeCandidate{};
                            continue;
                        }
                        if ((!hmm_.isVoiced() || hmm_.activeHz_ >= 1145.0) && !isSameActiveMidHi) {
                            const PeakFrame& midHiFrame = (fromShortTreble[idx] && shortTreblePeaks.has_value())
                                ? *shortTreblePeaks
                                : *activeMonoPeaks;
                            const Fit midHi4 = fitAt(c.hz, midHiFrame, 5);
                            const double cP0Amp = midHi4.peaks[0] ? midHi4.peaks[0]->amplitude : (baseGate * 0.5);
                            const bool hasAnyOwnHarm =
                                (midHi4.peaks[1] && midHi4.peaks[1]->snr >= 2.95 && midHi4.peaks[1]->sharpness >= 0.42 &&
                                 midHi4.peaks[1]->amplitude >= cP0Amp * 0.045) ||
                                (midHi4.peaks[2] && midHi4.peaks[2]->snr >= 2.95 && midHi4.peaks[2]->sharpness >= 0.42 &&
                                 midHi4.peaks[2]->amplitude >= cP0Amp * 0.035);
                            if (!hasAnyOwnHarm) {
                                const bool inOrAfterTrebleContext =
                                    (hmm_.activeHz_ >= 1800.0 ||
                                     (hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ >= 1800.0));
                                const double lowThud215 = activeMonoPeaks->bandCleanRms(68.0, 215.0);
                                auto hasSharpNonHarmUpperPeak = [&](const PeakFrame& pf) -> bool {
                                    for (const auto& pk : pf.peaks) {
                                        if (pk.hz <= std::max(1800.0, c.hz * 1.65)) continue;
                                        if (pk.hz > upperHz) break;
                                        const double minUpperAmp =
                                            (!inOrAfterTrebleContext && lowThud215 < cP0Amp * 0.85)
                                                ? std::max(baseGate * 0.18, cP0Amp * 0.16)
                                                : (baseGate * 0.14);
                                        if (pk.snr < 2.85 || pk.sharpness < 0.38 ||
                                            pk.amplitude < minUpperAmp) {
                                            continue;
                                        }
                                        const double ratioH = pk.hz / c.hz;
                                        const double nearH = std::round(ratioH);
                                        if (nearH >= 2.0 && nearH <= 5.0 &&
                                            std::abs(cents(pk.hz, c.hz * nearH)) <= (nearH <= 3.0 ? 45.0 : 38.0) &&
                                            (nearH <= 3.0 || (!inOrAfterTrebleContext && lowThud215 < cP0Amp * 1.25 && pk.amplitude < cP0Amp * 0.55))) {
                                            continue;
                                        }
                                        const double recentMidRef = hmm_.isVoiced()
                                            ? hmm_.activeHz_
                                            : ((hmm_.releaseAnchorHops_ > 0) ? hmm_.releaseAnchorHz_ : 0.0);
                                        if (recentMidRef >= 520.0 && recentMidRef < 1800.0 &&
                                            CausalPitchHmm::isUpperIntegerOvertone(pk.hz, recentMidRef)) {
                                            continue;
                                        }
                                        return true;
                                    }
                                    return false;
                                };
                                const bool hasConcurrentUpperTone =
                                    hasSharpNonHarmUpperPeak(*activeMonoPeaks) ||
                                    (shortTreblePeaks.has_value() && hasSharpNonHarmUpperPeak(*shortTreblePeaks));
                                const double cP0Coh = midHi4.peaks[0] ? midHi4.peaks[0]->coherence : 0.65;
                                const double mainMidHiAmp = activeMonoPeaks->cleanAmpNearHz(c.hz);
                                const double liveShortMidHiAmp = shortTreblePeaks.has_value()
                                    ? shortTreblePeaks->cleanAmpNearHz(c.hz)
                                    : mainMidHiAmp;
                                const bool postTrebleReleaseTail =
                                    (!hmm_.isVoiced() && !onsetActive &&
                                     hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ >= 1800.0);
                                const bool wasRecentMidHiVoice =
                                    ((hmm_.isVoiced() && hmm_.activeHz_ >= 700.0 && hmm_.activeHz_ < 1800.0) ||
                                     (hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ >= 700.0 && hmm_.releaseAnchorHz_ < 1800.0));
                                const bool staleLongWindowKnockGhost =
                                    (!wasRecentMidHiVoice &&
                                     shortTreblePeaks.has_value() && mainMidHiAmp > baseGate * 0.15 &&
                                     liveShortMidHiAmp < mainMidHiAmp * 0.48);
                                const bool thudDominatedActionKnock =
                                    (lowThud215 >= cP0Amp * 1.65 &&
                                     (cP0Coh < 0.52 || inOrAfterTrebleContext));
                                double maxLow215Pk = 0.0;
                                for (const auto& lpk : activeMonoPeaks->peaks) {
                                    if (lpk.hz < 65.0) continue;
                                    if (lpk.hz > 215.0) break;
                                    if (lpk.snr >= 2.60) maxLow215Pk = std::max(maxLow215Pk, lpk.amplitude);
                                }
                                if (hasConcurrentUpperTone || thudDominatedActionKnock ||
                                    postTrebleReleaseTail || staleLongWindowKnockGhost) {
                                    c = SwipeCandidate{};
                                    continue;
                                }
                                if (maxLow215Pk >= cP0Amp * 1.35) {
                                    double prevMidHiScore = 0.0;
                                    for (int ds = -1; ds <= 1; ++ds) {
                                        const int ps = s + ds;
                                        if (ps >= 1 && ps <= nActiveVoices) {
                                            const auto pidx = static_cast<std::size_t>(ps);
                                            if (prevTrebleAge_[pidx] > 0 && prevTrebleCandHz_[pidx] >= 880.0 &&
                                                std::abs(cents(c.hz, prevTrebleCandHz_[pidx])) <= 24.0) {
                                                prevMidHiScore = std::max(prevMidHiScore, prevTrebleCandScore_[pidx]);
                                            }
                                        }
                                    }
                                    nextTrHz[idx] = c.hz;
                                    nextTrScore[idx] = std::min(c.score, 2.25);
                                    nextTrAge[idx] = 1u;
                                    if (prevMidHiScore <= 0.0) {
                                        c.score = std::min(c.score, strongMode ? 1.74 : 1.54);
                                        continue;
                                    }
                                }
                            }
                        }
                    }
                    if (!c.valid || c.hz <= 1150.0) continue;
                    const PeakFrame& hiFrame = (fromShortTreble[idx] && shortTreblePeaks.has_value())
                        ? *shortTreblePeaks
                        : *activeMonoPeaks;
                    const Fit hi2 = fitAt(c.hz, hiFrame, 3);
                    const double p0AmpEarly = hi2.peaks[0] ? hi2.peaks[0]->amplitude : 0.0;
                    const double p0SnrEarly = hi2.peaks[0] ? hi2.peaks[0]->snr : 0.0;
                    const bool hasMain2fAnchor = (hi2.peaks[1] && hi2.peaks[1]->snr >= 3.30 &&
                                                  hi2.peaks[1]->sharpness >= 0.48 &&
                                                  p0AmpEarly > 0.0 && hi2.peaks[1]->amplitude >= p0AmpEarly * 0.05);
                    const auto scVerify = (sidecarReady && hi2.peaks[0] && p0SnrEarly >= 3.60 && hi2.peaks[0]->sharpness >= 0.46)
                        ? trebleSidecar_.verify(c.hz, p0SnrEarly, p0AmpEarly, hasMain2fAnchor)
                        : TrebleHarmonicSidecar::VerifyResult{};
                    bool hasMidSubHarm480to1160 = false;
                    if (scVerify.verified) {
                        for (int ls = 1; ls <= nActiveVoices; ++ls) {
                            const auto& lc = stateObs[static_cast<std::size_t>(ls)];
                            if (lc.valid && lc.hz >= 480.0 && lc.hz < c.hz * 0.60 && lc.score >= 1.22 &&
                                CausalPitchHmm::isUpperIntegerOvertone(c.hz, lc.hz)) {
                                hasMidSubHarm480to1160 = true;
                                break;
                            }
                        }
                        if (c.hz >= 2300.0) {
                            const double fHalf = c.hz * 0.5;
                            const auto* pkHalf = nearestPeak(hiFrame, fHalf, std::max(hiFrame.bin * 1.35, fHalf * 0.022));
                            if (pkHalf && pkHalf->snr >= 3.50 && pkHalf->sharpness >= 0.48 &&
                                pkHalf->amplitude >= p0AmpEarly * 0.18) {
                                const double f3Half = fHalf * 3.0;
                                const auto* pk3Half = (f3Half <= upperHz)
                                    ? nearestPeak(hiFrame, f3Half, std::max(hiFrame.bin * 1.45, f3Half * 0.026))
                                    : nullptr;
                                const bool has3HalfMain = (pk3Half && pk3Half->snr >= 3.00 && pk3Half->sharpness >= 0.44);
                                const bool hasOddSide = trebleSidecar_.hasOddHarmonicEvidence(
                                    fHalf, std::max(1e-8, pkHalf->amplitude * 0.0020));
                                const bool isLiveOctaveCand = (liveOctaveUpHz > 0.0 &&
                                    std::abs(cents(c.hz, liveOctaveUpHz)) <= 45.0);
                                const bool isLiveLegatoCand = (legatoSwitchHops_ > 0 && legatoTargetHz_ > 0.0 &&
                                    std::abs(cents(c.hz, legatoTargetHz_)) <= 48.0);
                                if (!isLiveOctaveCand && !isLiveLegatoCand && (has3HalfMain || hasOddSide)) {
                                    hasMidSubHarm480to1160 = true;
                                    if (pkHalf->coherence >= 0.52 && pkHalf->amplitude >= p0AmpEarly * 0.24 &&
                                        !(hmm_.isVoiced() && std::abs(cents(c.hz, hmm_.activeHz_)) <= 60.0)) {
                                        c = SwipeCandidate{};
                                        continue;
                                    }
                                }
                            }
                        }
                    }
                    const bool hasSidecarOvertone = (scVerify.verified &&
                                                     !hasMidSubHarm480to1160 &&
                                                     !isTransientClickImpulse &&
                                                     hiFrame.rawHiFlatness < 0.56 &&
                                                     activeMonoPeaks->bgNoiseRatio < (strongMode ? 0.34 : 0.33));
                    if (strongMode && fromShortTreble[idx] &&
                        ((c.hz < 2300.0 && activeMonoPeaks->bgNoiseRatio >= 0.29 &&
                          !(c.hz >= 1950.0 && hasSidecarOvertone && activeMonoPeaks->bgNoiseRatio < 0.34)) ||
                         (activeMonoPeaks->bgNoiseRatio >= 0.18 && activeMonoPeaks->rawHiFlatness >= 0.55 &&
                          activeMonoPeaks->bandCleanRms(68.0, 250.0) < activeMonoPeaks->bandCleanRms(280.0, 950.0) * 2.15 &&
                          activeMonoPeaks->bandCleanRms(280.0, 950.0) > activeMonoPeaks->bandCleanRms(2000.0, upperHz) * 1.15))) {
                        c = SwipeCandidate{};
                        continue;
                    }
                    const bool suspectHalfClick2f =
                        (hi2.peaks[0] && hi2.peaks[1] &&
                         (!hi2.peaks[2] || hi2.peaks[2]->snr < 2.65) &&
                         ((hi2.peaks[1]->amplitude > hi2.peaks[0]->amplitude * 2.85) ||
                          (hi2.peaks[1]->amplitude > hi2.peaks[0]->amplitude * 1.85 && hi2.peaks[0]->coherence < 0.55)));
                    const bool hasOwn2f = (hiFrame.rawHiFlatness < 0.58 &&
                                           !suspectHalfClick2f &&
                                           hi2.peaks[1] && hi2.peaks[1]->snr >= 4.50 && hi2.peaks[1]->sharpness >= 0.55 &&
                                           hi2.peaks[1]->coherence >= 0.60 &&
                                           hi2.peaks[0] && hi2.peaks[0]->snr >= 4.40 &&
                                           hi2.peaks[1]->amplitude >= hi2.peaks[0]->amplitude * 0.08);
                    if (postLowReleaseTail && !hasOwn2f && !hasSidecarOvertone) {
                        c = SwipeCandidate{};
                        continue;
                    }
                    const bool isSameActiveTreble = (hmm_.isVoiced() && hmm_.activeHz_ >= 1145.0 &&
                                                     std::abs(cents(c.hz, hmm_.activeHz_)) <= 65.0);
                    if (isTransientClickImpulse && !hasOwn2f && !hasSidecarOvertone && !isSameActiveTreble) {
                        c.score = std::min(c.score, strongMode ? 1.74 : 1.54);
                        continue;
                    }
                    if (!hmm_.isVoiced() && c.hz < 2300.0 &&
                        (!hi2.peaks[0] ||
                         (hi2.peaks[0]->amplitude < baseGate * 0.48 && hiFrame.rawHiFlatness >= 0.44))) {
                        c = SwipeCandidate{};
                        continue;
                    }
                    if (hasSidecarOvertone && !suspectHalfClick2f) {
                        const double scBonus = (scVerify.hitCount >= 2) ? 0.24 : 0.16;
                        c.score += scBonus;
                        c.clarity = std::max(c.clarity, (scVerify.hitCount >= 2) ? 0.78 : 0.74);
                    }
                    // Bypass Hop-2 wait on >=2300 Hz (D7..C8) ONLY when verified >4.8 kHz overtones give a decisive
                    // crispHighRegisterPing score on Hop 1, while still engaging pendingCrispTrebleHop1 thud clearing!
                    const bool verifiedHighCombHop1 =
                        (!noisyHissEnv &&
                         (!strongMode || (activeMonoPeaks->bgNoiseRatio < 0.27 && p0SnrEarly >= 6.20)) &&
                         hasSidecarOvertone && !suspectHalfClick2f && c.hz >= 2300.0 &&
                         (onsetActive || shortTrebleRestrike) &&
                         c.score >= (strongMode ? 2.16 : 2.02) && c.clarity >= 0.74 &&
                         p0SnrEarly >= 5.50 &&
                         ((scVerify.h2.valid && scVerify.h2.snr >= (strongMode ? 5.30 : 5.00)) || scVerify.hitCount >= 2));
                    const bool needTwoHopConfirm = (strongMode && !verifiedHighCombHop1) ||
                                                   ((c.hz >= 2300.0) && !verifiedHighCombHop1) ||
                                                   (!hasOwn2f && !verifiedHighCombHop1) ||
                                                   noisyHissEnv;
                    if (!needTwoHopConfirm) {
                        nextTrHz[idx] = c.hz;
                        nextTrScore[idx] = c.score;
                        nextTrAge[idx] = 1u;
                        if (verifiedHighCombHop1) {
                            if (!hmm_.isVoiced()) pendingCrispTrebleHop1 = true;
                            if (shortTrebleRestrike) {
                                c.score = std::max(c.score, 2.18);
                                confirmedTrebleRestrike = true;
                            }
                        }
                        continue;
                    }
                    const double rawCandScore = c.score;
                    const double p0Coh = hi2.peaks[0] ? hi2.peaks[0]->coherence : 0.0;
                    const double p0Snr = hi2.peaks[0] ? hi2.peaks[0]->snr : 0.0;
                    double matchedPrevScore = 0.0;
                    for (int ds = -1; ds <= 1; ++ds) {
                        const int ps = s + ds;
                        if (ps >= 1 && ps <= nActiveVoices) {
                            const auto pidx = static_cast<std::size_t>(ps);
                            if (prevTrebleAge_[pidx] > 0 && prevTrebleCandHz_[pidx] > 1150.0 &&
                                std::abs(cents(c.hz, prevTrebleCandHz_[pidx])) <= 20.0) {
                                matchedPrevScore = std::max(matchedPrevScore, prevTrebleCandScore_[pidx]);
                            }
                        }
                    }
                    nextTrHz[idx] = c.hz;
                    nextTrScore[idx] = rawCandScore;
                    nextTrAge[idx] = 1u;  // Strictly consecutive hop-to-hop match (no dead-hop bridging!)
                    const bool isContinuingActiveTreble =
                        (hmm_.isVoiced() && hmm_.activeHz_ >= 1145.0 &&
                         std::abs(cents(c.hz, hmm_.activeHz_)) <= 65.0);
                    if (!isContinuingActiveTreble) {
                        const bool shortPair = confirmedLineHz > 0.0 && fromShortTreble[idx] &&
                            !suspectHalfClick2f && !hasMidSubHarm480to1160 &&
                            std::abs(cents(c.hz, confirmedLineHz)) <= 12.0;
                        const bool coherentHop2 = ((matchedPrevScore > 0.0 || shortPair) && !isTransientClickImpulse &&
                                                   (p0Coh >= 0.46 ||
                                                    hasSidecarOvertone ||
                                                    (p0Snr >= 7.2 && p0Coh >= 0.34 && hiFrame.rawHiFlatness < 0.56)));
                        if (coherentHop2) {
                            if (!strongMode || (c.hz >= 2020.0 && activeMonoPeaks->bgNoiseRatio < 0.29) ||
                                (strongMode && c.hz < 2020.0 && !noisyHissEnv) ||
                                (strongMode && hasSidecarOvertone && activeMonoPeaks->bgNoiseRatio < 0.34)) {
                                c.score = std::max(c.score, 0.62 * matchedPrevScore + 0.52 * c.score);
                                if (shortPair && c.hz >= 2300.0 && p0Snr >= 5.20 && p0Coh >= 0.70 &&
                                    activeMonoPeaks->bgNoiseRatio < 0.24 && hiFrame.rawHiFlatness < 0.66) {
                                    c.score = std::max(c.score, strongMode ? 1.92 : 1.74);
                                    c.clarity = std::max(c.clarity, 0.72);
                                }
                                if (matchedPrevScore >= 2.05 || hasSidecarOvertone) {
                                    c.clarity = std::max(c.clarity, 0.76);
                                }
                                if ((shortTrebleRestrike && p0Snr >= 4.8 && p0Coh >= 0.52) ||
                                    (shortTrebleRestrike && hasSidecarOvertone)) {
                                    c.score = std::max(c.score, strongMode ? 2.28 : 2.18);
                                    confirmedTrebleRestrike = true;
                                }
                            }
                        } else {
                            if (!hmm_.isVoiced() && matchedPrevScore == 0.0 && rawCandScore >= 1.55 &&
                                !isTransientClickImpulse) {
                                pendingCrispTrebleHop1 = true;
                            }
                            c.score = std::min(c.score, strongMode ? 1.74 : 1.54);
                        }
                    }
                }

                if (pendingCrispTrebleHop1 && (!hmm_.isVoiced() || hmm_.activeHz_ >= 880.0)) {
                    // Prevent a simultaneous <500 Hz keybed thud or single-partial 880..1150 Hz mechanical impact knock
                    // from hijacking Hop 1 while a crisp >1150 Hz treble strike awaits its Hop-2 confirmation (+23.8 ms)!
                    for (int s = 1; s <= nActiveVoices; ++s) {
                        auto& lc = stateObs[static_cast<std::size_t>(s)];
                        if (!lc.valid) continue;
                        if (lc.hz < 500.0 && !(lc.clarity >= 0.88 && lc.score >= 3.10)) {
                            lc = SwipeCandidate{};
                        } else if (lc.hz >= 880.0 && lc.hz <= 1150.0 &&
                                   !(hmm_.isVoiced() && std::abs(cents(lc.hz, hmm_.activeHz_)) <= 65.0)) {
                            const Fit lcFit2 = fitAt(lc.hz, *activeMonoPeaks, 2);
                            const bool hasVerified2f =
                                (lcFit2.peaks[1] && lcFit2.peaks[1]->snr >= 3.50 &&
                                 lcFit2.peaks[1]->amplitude >= (lcFit2.peaks[0] ? lcFit2.peaks[0]->amplitude * 0.12 : 0.0));
                            if (!hasVerified2f) {
                                lc = SwipeCandidate{};
                            }
                        }
                    }
                }
                if (chromaticMode && ((!hmm_.isVoiced() && !onsetActive && recentTrebleHoldHops_ > 0) || (hmm_.isVoiced() && hmm_.activeHz_ >= 880.0))) {
                    for (int s = 1; s <= nActiveVoices; ++s) {
                        auto& lc = stateObs[static_cast<std::size_t>(s)];
                        if (lc.valid && lc.hz < 220.0 && lc.clarity < 0.54) {
                            lc = SwipeCandidate{};
                        }
                    }
                }
                if (!hmm_.isVoiced() && activeMonoPeaks->bgNoiseRatio >= (strongMode ? 0.18 : 0.22) &&
                    activeMonoPeaks->rawHiFlatness >= (strongMode ? 0.57 : 0.60) &&
                    activeMonoPeaks->musicalRms > 1e-7 &&
                    (activeMonoPeaks->bandCleanRms(1150.0, upperHz) >= activeMonoPeaks->musicalRms * 0.19 ||
                     (strongMode && activeMonoPeaks->rawHiFlatness >= 0.58))) {
                    for (int s = 1; s <= nActiveVoices; ++s) {
                        auto& fc = stateObs[static_cast<std::size_t>(s)];
                        if (fc.valid && fc.hz >= 65.0 && fc.hz < 450.0 && (strongMode || fc.clarity < 0.79)) {
                            const Fit cf8 = fitAt(fc.hz, *activeMonoPeaks, 8);
                            bool hasBuzzSb = false;
                            const double pmBaseSnr = strongMode ? 2.65 : 3.10;
                            if (cf8.peaks[0] && cf8.peaks[0]->snr >= pmBaseSnr &&
                                cf8.peaks[1] && cf8.peaks[1]->snr >= pmBaseSnr &&
                                cf8.peaks[0]->amplitude >= cf8.peaks[1]->amplitude * 0.20) {
                                const Peak* hiCar = nullptr;
                                for (const auto& pk : activeMonoPeaks->peaks) {
                                    if (pk.hz < std::max(950.0, fc.hz * 5.0)) continue;
                                    if (pk.hz > upperHz) break;
                                    if (pk.snr >= (strongMode ? 3.40 : 4.20) && pk.amplitude >= cf8.peaks[0]->amplitude * 0.32 &&
                                        (!hiCar || pk.amplitude > hiCar->amplitude)) {
                                        hiCar = &pk;
                                    }
                                }
                                if (hiCar) {
                                    const double sbTol = std::max(activeMonoPeaks->bin * 1.35, fc.hz * 0.032);
                                    int sbHits = 0;
                                    bool hM1 = false;
                                    bool hP1 = false;
                                    for (int m : {-2, -1, 1, 2}) {
                                        const auto* sb = nearestPeak(*activeMonoPeaks, hiCar->hz + m * fc.hz, sbTol);
                                        if (sb && sb->snr >= (strongMode ? 2.75 : 3.40) && sb->sharpness >= 0.41 &&
                                            sb->amplitude >= hiCar->amplitude * 0.28) {
                                            ++sbHits;
                                            if (m == -1) hM1 = true;
                                            if (m == 1) hP1 = true;
                                        }
                                    }
                                    if (hM1 && hP1 && sbHits >= 3) hasBuzzSb = true;
                                }
                            }
                            int fiveRunCnt = 0;
                            int upperRunCnt = 0;
                            int coprimeCnt = 0;
                            for (int hi = 0; hi < 8; ++hi) {
                                if (cf8.peaks[hi] && cf8.peaks[hi]->snr >= 2.80) {
                                    if (hi < 5) ++fiveRunCnt;
                                    if (hi >= 1) ++upperRunCnt;
                                    if (hi == 4 || hi == 6) ++coprimeCnt;
                                }
                            }
                            const bool hasDenseBuzzComb =
                                (fiveRunCnt >= 5) ||
                                (upperRunCnt >= 5 && coprimeCnt >= 2 &&
                                 cf8.peaks[1] && cf8.peaks[1]->snr >= 2.85 &&
                                 cf8.peaks[2] && cf8.peaks[2]->snr >= 2.85);
                            const bool strongMultiHarmExempt =
                                (strongMode && fc.clarity >= 0.79 && cf8.peaks[1] && cf8.peaks[1]->snr >= 2.85);
                            const bool hasGuitar2f3fLadder =
                                hasBuzzSb || strongMultiHarmExempt || hasDenseBuzzComb ||
                                (cf8.peaks[1] && cf8.peaks[1]->snr >= 3.10 &&
                                 cf8.peaks[2] && cf8.peaks[2]->snr >= 3.10 &&
                                 ((cf8.peaks[0] && cf8.peaks[0]->snr >= 2.60) ||
                                  (cf8.peaks[3] && cf8.peaks[3]->snr >= 3.00)));
                            if (!hasGuitar2f3fLadder) {
                                fc = SwipeCandidate{};
                            }
                        }
                    }
                }
                if (!hmm_.isVoiced() && !onsetActive && ambientEnvRms_ > 0.0 &&
                    activeMonoPeaks->bgNoiseRatio >= 0.17 &&
                    activeMonoPeaks->musicalRms <= ambientEnvRms_ * 1.52) {
                    // Ambient-floor-relative zero-attack entry gate: stationary HVAC/motor spurs sitting inside
                    // the idle room envelope without an attack jump cannot transition Unvoiced -> Voiced!
                    const double reqIdleScore = strongMode ? 2.48 : 2.32;
                    for (int s = 1; s <= nActiveVoices; ++s) {
                        auto& ic = stateObs[static_cast<std::size_t>(s)];
                        if (ic.valid && !(ic.score >= reqIdleScore && ic.clarity >= 0.80)) {
                            ic.score = std::min(ic.score, strongMode ? 1.74 : 1.54);
                        }
                    }
                }
                prevTrebleCandHz_ = nextTrHz;
                prevTrebleCandScore_ = nextTrScore;
                prevTrebleAge_ = nextTrAge;
            }
        }
        // Do not acquire a low-clarity near-gate note or a random
        // treble coincidence in a spectrally flat, unvoiced short frame.
        if (chromaticMode && !strongMode && !hmm_.isVoiced() &&
            config_.inputProfile == InputProfile::mic && shortTreblePeaks &&
            shortTreblePeaks->rawHiFlatness >= 0.72) {
            const auto& pf = *shortTreblePeaks;
            for (auto& c : stateObs) {
                if (!c.valid) continue;
                if ((c.clarity < 0.65 && pf.musicalRms < baseGate * 1.35) ||
                    (c.hz >= 1150.0 && pf.bgNoiseRatio >= 0.20 &&
                     pf.cleanAmpNearHz(c.hz) < pf.bandCleanRms(1150.0, upperHz) * 0.42))
                    c = SwipeCandidate{};
            }
        }
        bool hasDecisiveTreblePing = false;
        for (int s = 1; s <= nActiveVoices; ++s) {
            const auto& c = stateObs[static_cast<std::size_t>(s)];
            if (c.valid && c.hz > (strongMode ? 1150.0 : 1950.0) && c.clarity >= 0.72 && c.score >= 2.15) {
                hasDecisiveTreblePing = true;
                break;
            }
        }
        const bool effAttackBlank = inAttackBlank && !hasDecisiveTreblePing;
        const bool wasVoicedBeforeHmm = hmm_.isVoiced();
        if (chromaticMode && config_.inputProfile == InputProfile::mic &&
            !hmm_.isVoiced() && sequence_ < 58) {
            for (int s = 1; s <= nActiveVoices; ++s) {
                auto& lc = stateObs[static_cast<std::size_t>(s)];
                if (!lc.valid || lc.hz >= 64.0) continue;
                const PeakFrame& lowPf = (fromSubBass[static_cast<std::size_t>(s)] && subBassPeaks.has_value())
                    ? *subBassPeaks
                    : *activeMonoPeaks;
                const Fit lfCold = fitAt(lc.hz, lowPf, 8);
                const Fit lfMain10 = fitAt(lc.hz, *activeMonoPeaks, 10);
                int coldOwn = 0;
                for (std::size_t hi = 1; hi < 8; ++hi) {
                    if ((lfCold.peaks[hi] && lfCold.peaks[hi]->snr >= 2.85 && lfCold.peaks[hi]->sharpness >= 0.42) ||
                        (lfMain10.peaks[hi] && lfMain10.peaks[hi]->snr >= 2.85 && lfMain10.peaks[hi]->sharpness >= 0.42)) {
                        ++coldOwn;
                    }
                }
                bool hasHighChimeraSpur = false;
                if ((!lfCold.peaks[1] || lfCold.peaks[1]->snr < 2.50) &&
                    (!lfMain10.peaks[1] || lfMain10.peaks[1]->snr < 2.50)) {
                    for (std::size_t hi = 3; hi < 10; ++hi) {
                        if (lfMain10.peaks[hi] && lfMain10.peaks[hi]->snr >= 2.60) {
                            hasHighChimeraSpur = true;
                            break;
                        }
                    }
                }
                const bool hasCold23 = ((lfCold.peaks[1] && lfCold.peaks[1]->snr >= 2.85) ||
                                        (lfMain10.peaks[1] && lfMain10.peaks[1]->snr >= 2.85)) &&
                                       ((lfCold.peaks[2] && lfCold.peaks[2]->snr >= 2.85) ||
                                        (lfMain10.peaks[2] && lfMain10.peaks[2]->snr >= 2.85));
                const bool hasCold12 = !hasHighChimeraSpur &&
                                       !repeatingLineWave(50.0) && !repeatingLineWave(60.0) &&
                                       ((lfCold.peaks[0] && lfCold.peaks[0]->snr >= 3.10 &&
                                         lfCold.peaks[1] && lfCold.peaks[1]->snr >= 3.20 &&
                                         lfCold.peaks[1]->amplitude >= lfCold.peaks[0]->amplitude * 1.45 &&
                                         std::abs(cents(lfCold.peaks[1]->hz * 0.5, lfCold.peaks[0]->hz)) <= 16.0) ||
                                        (lfMain10.peaks[0] && lfMain10.peaks[0]->snr >= 3.10 &&
                                         lfMain10.peaks[1] && lfMain10.peaks[1]->snr >= 3.20 &&
                                         lfMain10.peaks[1]->amplitude >= lfMain10.peaks[0]->amplitude * 1.45 &&
                                         std::abs(cents(lfMain10.peaks[1]->hz * 0.5, lfMain10.peaks[0]->hz)) <= 45.0));
                const bool pureColdSine = (coldOwn == 0 && !hasHighChimeraSpur && lc.clarity >= 0.86 && lc.score >= 2.65);
                if (!hasCold23 && !hasCold12 && coldOwn < 3 && !pureColdSine) {
                    lc = SwipeCandidate{};
                }
            }
        }
        // Suppress monotonically decaying abandoned legato notes (and their missing-1f
        // subharmonic chimeras such as C3+D3 -> C2) so shorter-tau follow-up notes never
        // bounce back or drop an octave onto the abandoned tail:
        if (chromaticMode && config_.inputProfile == InputProfile::mic) {
            for (int s = 1; s <= nActiveVoices; ++s) {
                if (hmm_.isVoiced() && s == hmm_.activeState_) continue;
                auto& sc = stateObs[static_cast<std::size_t>(s)];
                if (!sc.valid) continue;
                for (const auto& sl : suppressedLegato_) {
                    if (sl.hops == 0 || sl.hz <= 0.0) continue;
                    if (hmm_.isVoiced() && std::abs(cents(hmm_.activeHz_, sl.hz)) <= 55.0) continue;
                    if (std::abs(cents(sc.hz, sl.hz)) <= 48.0) {
                        sc = SwipeCandidate{};
                        break;
                    }
                    if (liveOctaveUpHz <= 0.0 && std::abs(cents(sc.hz, sl.hz * 2.0)) <= 45.0 &&
                        peaks.cleanAmpNearHz(sl.hz) >= baseGate * 0.22 &&
                        (!shortTreblePeaks ||
                         shortTreblePeaks->cleanAmpNearHz(sc.hz) < peaks.cleanAmpNearHz(sc.hz) * 1.18)) {
                        sc = SwipeCandidate{};
                        break;
                    }
                    if (sc.hz < sl.hz * 0.60 && CausalPitchHmm::isUpperIntegerOvertone(sl.hz, sc.hz) &&
                        peaks.cleanAmpNearHz(sl.hz) >= baseGate * 0.18) {
                        const auto* p1Sub = nearestPeak(peaks, sc.hz, std::max(peaks.bin * 1.15, sc.hz * 0.022));
                        const bool hasOwnReal1f = (p1Sub && p1Sub->snr >= 3.40 && p1Sub->sharpness >= 0.44 &&
                                                   p1Sub->amplitude >= peaks.cleanAmpNearHz(sl.hz) * 0.28);
                        if (!hasOwnReal1f) {
                            sc = SwipeCandidate{};
                            break;
                        }
                    }
                }
            }
        }

        // During the overlap the main-window score of the current bass
        // can briefly disappear even though the fundamental and odd partials
        // still ring. A latched onset alone must not promote a *decaying*
        // overtone. Leave the HMM's existing finite gap bridge in charge;
        // do not create a new observation or hold the displayed frequency.
        if (trackBassOverlap && hmm_.isVoiced() && hmm_.voicedHops_ >= 5 &&
            bassPrior_[1].hz > 0.0 && sequence_ - bassPrior_[1].seen <= 68u &&
            hmm_.activeHz_ < 205.0 && liveOctaveUpHz <= 0.0 &&
            !stateObs[static_cast<std::size_t>(hmm_.activeState_)].valid && shortTreblePeaks) {
            const double f = hmm_.activeHz_;
            const double minLine = std::max(baseGate * 0.35, peaks.strongest * 0.045);
            if (bassLine(peaks, f) >= minLine && bassLine(peaks, 3.0 * f) >= minLine &&
                std::max(bassLine(peaks, 5.0 * f), bassLine(peaks, 7.0 * f)) >= minLine) {
                for (auto& c : stateObs) {
                    if (c.valid && c.hz <= 8.1 * f && CausalPitchHmm::isUpperIntegerOvertone(c.hz, f) &&
                        shortTreblePeaks->cleanAmpNearHz(c.hz) <= peaks.cleanAmpNearHz(c.hz) * 1.08) {
                        c = SwipeCandidate{};
                    }
                }
            }
        }

        // If the two exclusive partials unambiguously identify a new
        // partner, offer the actual new candidate to the usual score,
        // clarity and HMM handoff checks rather than blanking both notes.
        if (trackBassOverlap && hmm_.isVoiced() && hmm_.voicedHops_ >= 5 &&
            hmm_.activeHz_ >= 24.0 && hmm_.activeHz_ < 205.0) {
            const double oldHz = hmm_.activeHz_;
            for (const auto& c : stateObs) {
                if (!c.valid || c.score < 2.35 || c.hz < 35.0 || c.hz >= 205.0) continue;
                const int idx = c.hz < oldHz ? 1 : (c.hz < oldHz * 1.42 ? 2 : 0);
                const double ratio = idx == 0 ? 1.5 : (idx == 1 ? 2.0 / 3.0 : 4.0 / 3.0);
                if (std::abs(cents(c.hz, oldHz * ratio)) < 35.0 &&
                    splitBassPair(peaks, c.hz / (idx == 0 ? 3.0 : 2.0), idx)) {
                    legatoSwitchHops_ = 2u;
                    legatoTargetHz_ = c.hz;
                    break;
                }
            }
        }

        // Execute verified all-register causal legato handoff once target candidate passes post-Hop2 gates:
        int verifiedLegatoState = 0;
        if (chromaticMode && config_.inputProfile == InputProfile::mic &&
            hmm_.isVoiced() && hmm_.voicedHops_ >= 2 &&
            legatoSwitchHops_ > 0 && legatoTargetHz_ > 0.0) {
            const double reqEnter = strongMode ? 1.78 : 1.58;
            int bestLegState = 0;
            double bestLegScore = 0.0;
            for (int s = 1; s <= nActiveVoices; ++s) {
                if (s == hmm_.activeState_) continue;
                const auto& sc = stateObs[static_cast<std::size_t>(s)];
                if (!sc.valid || sc.score < reqEnter) continue;
                if (CausalPitchHmm::isUpperIntegerOvertone(sc.hz, hmm_.activeHz_)) continue;
                const double minLegClar = (sc.hz > 1150.0) ? 0.68 : 0.52;
                if (sc.clarity < minLegClar) continue;
                if (std::abs(cents(sc.hz, legatoTargetHz_)) <= 48.0 && sc.score > bestLegScore) {
                    bestLegScore = sc.score;
                    bestLegState = s;
                }
            }
            if (bestLegState > 0) {
                verifiedLegatoState = bestLegState;
                auto& newCand = stateObs[static_cast<std::size_t>(bestLegState)];
                newCand.score = std::max(newCand.score, strongMode ? 2.45 : 2.28);
                if (hmm_.activeState_ >= 1 && hmm_.activeState_ <= nActiveVoices) {
                    auto& actCand = stateObs[static_cast<std::size_t>(hmm_.activeState_)];
                    if (actCand.valid) {
                        newCand.score = std::max(newCand.score, actCand.score + 0.55);
                        actCand.score = std::min(actCand.score, strongMode ? 0.58 : 0.45);
                    }
                }
                semitoneSwitchOnset = true;
                const bool closeBassHandoff = (hmm_.activeHz_ < 160.0 &&
                    std::abs(newCand.hz - hmm_.activeHz_) < 24.0);
                const double curOldAmp = (hmm_.activeHz_ >= 880.0 && shortTreblePeaks)
                    ? shortTreblePeaks->cleanAmpNearHz(hmm_.activeHz_)
                    : (closeBassHandoff
                        ? 0.5 * (peaks.cleanAmpNearHz(hmm_.activeHz_ * 2.0) + peaks.cleanAmpNearHz(hmm_.activeHz_ * 3.0))
                        : peaks.cleanAmpNearHz(hmm_.activeHz_));
                if (curOldAmp >= baseGate * 0.25) {
                    const unsigned holdH = (hmm_.activeHz_ >= 880.0) ? 104u : 64u;
                    recordSuppressedLegatoNote(hmm_.activeHz_, curOldAmp, holdH);
                }
            }
        }

        const bool effOnsetForHmm = onsetActive || (liveOctaveUpHz > 0.0) || (verifiedLegatoState > 0);
        const SwipeCandidate win = hmm_.step(stateObs, nActiveVoices, effOnsetForHmm, hardPluckOnset, effAttackBlank,
                                             strongMode, chromaticMode, hmmEnvRms, baseGate,
                                             semitoneSwitchOnset, confirmedTrebleRestrike,
                                             liveOctaveUpHz, verifiedLegatoState);

        if (!win.valid) {
            // Reset note-loop timers (sustainHops_, acqBuf_) cleanly while preserving
            // multi-frame <74.8 Hz harmonic-period persistence across pending HMM entry hops!
            const double savedLowHz = lowPersistHz_;
            const unsigned savedLowHops = lowPersistHops_;
            resetNoteLoopOnly();
            if (!wasVoicedBeforeHmm) {
                lowPersistHz_ = savedLowHz;
                lowPersistHops_ = savedLowHops;
            }
            return result;
        }
        if (!wasVoicedBeforeHmm) {
            weakWakeHops_ = 0;
            if (strongMode && win.hz >= 65.0) {
                onsetActiveHops_ = std::min(onsetActiveHops_, 2u);
                hardOnsetHops_ = 0;
            }
        }
        if (win.stateIdx >= 1 && win.stateIdx <= CausalPitchHmm::kMaxVoices) {
            if (fromSubBass[static_cast<std::size_t>(win.stateIdx)] && subBassPeaks.has_value()) {
                activeMonoPeaks = &*subBassPeaks;
            } else if (fromShortTreble[static_cast<std::size_t>(win.stateIdx)] && shortTreblePeaks.has_value()) {
                activeMonoPeaks = &*shortTreblePeaks;
            }
        }

        // If holding across brief 3-4 hop attack blanking, publish calm locked reading
        if (inAttackBlank && lastMonoHz_ > 0.0 && lastTargetHz_ > 0.0) {
            result.clarity = lastClarity_;
            result.matchedString = lastMatchedString_;
            result.mono = tracked(lastMonoHz_, lastTargetHz_);
            result.harmonics = lastHarmonics_;
            return result;
        }

        double prelimTarget = win.targetHz;
        int prelimStr = win.matchedString;
        if (prelimTarget <= 0.0 && !resolveMonoTarget(win.hz, prelimTarget, prelimStr)) {
            return result;
        }

        // Check whether HMM remained on the same continuous note track (including adjacent-semitone peg bend!)
        const bool sameNoteTrack = (trackedStateIdx_ > 0) &&
            ((win.stateIdx == trackedStateIdx_) ||
             (chromaticMode && !onsetActive && !semitoneSwitchOnset &&
              std::abs(win.stateIdx - trackedStateIdx_) <= 1 &&
              lastMonoHz_ > 0.0 && std::abs(cents(win.hz, lastMonoHz_)) <= 58.0));

        if (!sameNoteTrack) {
            fletcher_.reset();
            pllCoastHops_ = 0;
            trackedStateIdx_ = win.stateIdx;
            lockIn_.stepHop(win.hz, prelimTarget, ring_, end_, hop_, rate_, config_.inputProfile, baseGate, activeMonoPeaks, 0.0, true);
        } else {
            trackedStateIdx_ = win.stateIdx;
            if (!pllSteppedPreHmm || !lockIn_.isNearFundamental(win.hz, 92.0)) {
                lockIn_.stepHop(win.hz, prelimTarget, ring_, end_, hop_, rate_, config_.inputProfile, baseGate,
                                activeMonoPeaks, fletcher_.alphaB, !lockIn_.isNearFundamental(win.hz, 92.0));
            }
        }

        // Layer 3: Update 1f..14f Fletcher Stiff-String Inharmonicity Slope alpha_B >= 0 immediately from hop 1
        fletcher_.update(prelimTarget, lockIn_, *activeMonoPeaks, baseGate);

        // Layer 4b: Step Carrier-Envelope & PLL-Coherence Gated Pitch Loop
        const double noiseFloorRms = activeMonoPeaks->rawSpectralRms * activeMonoPeaks->bgNoiseRatio;
        const double filteredHz = stepQuadraturePitchLoop(win, prelimTarget, *activeMonoPeaks,
                                                          noiseFloorRms, baseGate, sameNoteTrack, onsetActive);

        double resolvedTarget = prelimTarget;
        int resolvedStr = prelimStr;
        if (chromaticMode) {
            double previousOnGrid = 0.0;
            if (lastTargetHz_ > 0.0) resolveMonoTarget(lastTargetHz_, previousOnGrid, resolvedStr);
            if (previousOnGrid > 0.0 && std::abs(cents(filteredHz, previousOnGrid)) <= 56.0) {
                resolvedTarget = previousOnGrid;
            } else {
                resolveMonoTarget(filteredHz, resolvedTarget, resolvedStr);
            }
        } else if (!resolveMonoTarget(filteredHz, resolvedTarget, resolvedStr)) {
            resolvedTarget = prelimTarget;
            resolvedStr = prelimStr;
        }
        // Shift harmonic strobe trackers identically when display target steps across a semitone or A4 changes!
        if (sameNoteTrack && lastTargetHz_ > 0.0 && resolvedTarget != lastTargetHz_) {
            const double shift = cents(lastTargetHz_, resolvedTarget);
            for (auto& hk : harmKalman_) hk.shiftReference(shift);
        }
        lockIn_.setDisplayTarget(resolvedTarget);

        // The acquisition seed / PLL may sit just outside the raw-candidate
        // boundary. Do not clamp frequency or publish an out-of-range result.
        if (chromaticMode && filteredHz > config_.referenceHz * std::exp2(39.56 / 12.0)) {
            clearMonoTrackState();
            return result;
        }
        const double finalCents = cents(filteredHz, resolvedTarget);
        result.clarity = std::clamp(std::max(win.clarity, lockIn_.maxConfidence()), 0.0, 1.0);
        result.matchedString = resolvedStr;
        result.mono = {Detection::tracked, resolvedTarget, filteredHz, finalCents};

        // Populate 1f..4f independent harmonic strobe rings (including >4.8 kHz 2f..4f via 48 kHz treble sidecar!)
        const auto rawHarms = extractHarmonics(filteredHz, resolvedTarget, *activeMonoPeaks, upperHz);
        result.harmonics = rawHarms;
        const std::uint64_t syncOutRawEnd = (rawEnd_ > filter_.size() / 2) ? (rawEnd_ - filter_.size() / 2) : 0;
        std::array<TrebleHarmonicSidecar::SidecarPeak, harmonicCount> scHarms{};
        if (filteredHz > 1150.0 && config_.sampleRate >= 24000 &&
            syncOutRawEnd >= TrebleHarmonicSidecar::kFftSize) {
            if (!trebleSidecar_.isReadyFor(syncOutRawEnd)) {
                trebleSidecar_.analyse(rawRing_, syncOutRawEnd, static_cast<double>(config_.sampleRate),
                                       static_cast<std::size_t>(factor_) * hop_, filteredHz);
            }
            if (trebleSidecar_.isReadyFor(syncOutRawEnd)) {
                const double minScAmp = std::max(1e-8, activeMonoPeaks->strongest * 0.0010);
                for (std::size_t k = 1; k < harmonicCount; ++k) {
                    const int ord = static_cast<int>(k + 1);
                    if (filteredHz * static_cast<double>(ord) > upperHz * 0.96) {
                        scHarms[k] = trebleSidecar_.findOvertone(filteredHz, ord, 3.80, 0.48, minScAmp);
                    }
                }
            }
        }
        const double hopDt = std::max(0.005, static_cast<double>(hop_) / rate_);
        const double harmFcMin = (config_.inputProfile == InputProfile::pickup) ? 0.18 : 0.060;
        for (std::size_t k = 0; k < harmonicCount; ++k) {
            auto& h = result.harmonics[k];
            h.order = static_cast<unsigned>(k + 1);
            h.targetHz = resolvedTarget * static_cast<double>(k + 1);
            const double stretchK = fletcher_.stretchAtOrder(k);
            const double liConf = lockIn_.isActive() ? lockIn_.trackConfidence(k) : 0.0;
            h.phaseRad = lockIn_.trackPhaseRad(k);
            const double maxPhaseSpanC = chromaticMode
                ? 58.0
                : std::max(58.0, (config_.monoSnapRangeCents > 0.0 ? config_.monoSnapRangeCents + 15.0 : 260.0));
            const bool phaseAvailable = (liConf >= 0.34 && std::abs(finalCents) <= maxPhaseSpanC);
            if (!phaseAvailable && h.detection != Detection::tracked && k >= 1 && scHarms[k].valid) {
                const auto& sp = scHarms[k];
                const double scConf = std::clamp(
                    (0.44 + 0.055 * (sp.snr - 3.8)) * std::clamp(sp.coherence + 0.25, 0.55, 1.0),
                    0.38, 0.94);
                const double scMeasC = cents(sp.hz, h.targetHz);
                h.detection = Detection::tracked;
                h.amplitude = sp.amplitude;
                h.confidence = scConf;
                h.phaseRad = sp.phaseRad;
                h.cents = harmKalman_[k].step(scMeasC, std::max(1e-6, sp.amplitude), scConf, hopDt,
                                              config_.inputProfile, harmFcMin, 0.165, lastPegSlew01_);
                h.hz = h.targetHz * std::exp2(h.cents / 1200.0);
                continue;
            }
            if (!phaseAvailable && h.detection != Detection::tracked) {
                harmKalman_[k].reset();
                h.confidence = liConf;
                continue;
            }
            const double fallbackC = finalCents + stretchK;
            const double rawC = lockIn_.trackCentsRelativeTo(k, resolvedTarget);
            const bool measured = (phaseAvailable && liConf >= 0.48 && std::abs(rawC - fallbackC) <= 36.0);
            h.detection = Detection::tracked;
            if (phaseAvailable) h.amplitude = std::max(h.amplitude, lockIn_.trackMagnitude(k));
            h.confidence = phaseAvailable ? liConf : std::max(0.32, liConf);
            const double amp = std::max(1e-6, h.amplitude);
            if (k == 0 && !measured) {
                // Avoid double-filtering finalCents when 1f has no independent PLL phase measurement
                h.cents = finalCents;
                harmKalman_[k].seed(finalCents, amp);
            } else {
                h.cents = harmKalman_[k].step(measured ? rawC : fallbackC, amp,
                                              phaseAvailable ? liConf : 0.35, hopDt,
                                              config_.inputProfile, harmFcMin, 0.165, lastPegSlew01_);
            }
            h.hz = h.targetHz * std::exp2(h.cents / 1200.0);
        }

        if (filteredHz > 950.0) {
            recentTrebleHoldHops_ = 38u;
        } else if (filteredHz < 350.0 && result.clarity >= 0.70) {
            recentTrebleHoldHops_ = 0u;
        }
        acqCount_ = 0;
        lastMonoHz_ = filteredHz;
        lastTargetHz_ = resolvedTarget;
        lastClarity_ = result.clarity;
        lastMatchedString_ = resolvedStr;
        lastHarmonics_ = result.harmonics;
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
    std::size_t subDelayIndex_ = 0;
    std::uint64_t sequence_ = 0, inputSamples_ = 0, end_ = 0, rawEnd_ = 0, subEnd_ = 0;
    double hopSum_ = 0.0, energy_ = 0.0, hopPeak_ = 0.0;
    double prevRms_ = 0.0, envRms_ = 0.0, envMusicalRms_ = 0.0, ambientEnvRms_ = 0.0, prevHighBandRms_ = 0.0, prevShortHiRms_ = 0.0, prevCleanSpecRms_ = 0.0, prevMusicalSpecRms_ = 0.0, lastBgNoiseRatio_ = 0.0;

    CausalPitchHmm hmm_{};
    FletcherStiffStringModel fletcher_{};
    int trackedStateIdx_ = 0;
    double lastMonoHz_ = 0.0, lastTargetHz_ = 0.0, lastClarity_ = 0.0;
    int lastMatchedString_ = -1;
    unsigned polyFreezeTailHops_ = 0;
    unsigned idleSilenceHops_ = 0;
    unsigned liveSignalHops_ = 0;
    unsigned weakWakeHops_ = 0;
    std::size_t acqCount_ = 0;
    std::array<double, 4> acqBuf_{};
    unsigned attackBlankHops_ = 0;
    unsigned attackHoldHops_ = 0;
    unsigned onsetActiveHops_ = 0;
    unsigned hardOnsetHops_ = 0;
    unsigned repluckClampHops_ = 0;
    unsigned sustainHops_ = 0;
    std::array<double, 7> pitchHist_{};
    std::size_t pitchHistCount_ = 0, pitchHistHead_ = 0;
    unsigned noteTrackHops_ = 0;
    unsigned pllCoastHops_ = 0;
    double lowPersistHz_ = 0.0;
    mutable double pendingLowPersistHz_ = 0.0;
    mutable double pendingLowPersistScore_ = 0.0;
    unsigned lowPersistHops_ = 0;
    unsigned recentTrebleHoldHops_ = 0;
    unsigned semitoneOverlapHops_ = 0;
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevTrebleCandHz_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevTrebleCandScore_{};
    std::uint64_t prevLineSeq_ = 0;
    double prevLineHz_ = 0.0, prevLineSnr_ = 0.0, prevLineCoh_ = 0.0, prevLineSharp_ = 0.0;
    double lastSlowPreLockCents_ = 0.0;
    double prevOctBaseHz_ = 0.0;
    std::array<double, 3> prevOctSh1f_{};
    std::array<double, 3> prevOctSh2f_{};
    unsigned upwardOctaveHops_ = 0;
    double upwardOctaveTargetHz_ = 0.0;
    std::array<SuppressedLegatoNote, 3> suppressedLegato_{};
    std::array<BassAntecedent, 3> bassPrior_{};
    double legatoPrevMidBaseHz_ = 0.0;
    double legatoPrevShBaseHz_ = 0.0;
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevMidStateAmp0_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevMidStateAmp1_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> maxMidStateAmp_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevShStateAmp0_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevShStateAmp1_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> maxShStateAmp_{};
    unsigned legatoSwitchHops_ = 0;
    double legatoTargetHz_ = 0.0;
    std::array<unsigned, CausalPitchHmm::kMaxVoices + 1> prevTrebleAge_{};
    unsigned pegCatchupHops_ = 0;
    unsigned slowPegVotes_ = 0;
    double lastSlowPegDelta_ = 0.0;
    double lastPegSlew01_ = 0.0;
    double filtTargetHz_ = 0.0;
    KalmanOneEuroTracker monoKalman_{};
    std::array<KalmanOneEuroTracker, harmonicCount> harmKalman_{};
    std::array<Harmonic, harmonicCount> lastHarmonics_{};

    bool hopClipped_ = false;
    bool streamLive_ = false;
    std::array<double, 33> subFilter_{};
    std::array<float, 33> subDelay_{};
    std::array<float, ringSize> ring_{};
    std::array<float, rawRingSize> rawRing_{};
    std::array<float, ringSize> subRing_{};
    TrebleHarmonicSidecar trebleSidecar_{};
    Spectrum short_{shortSize}, middle_{middleSize}, overlapMiddle_{middleSize}, long_{longSize}, overlapLong_{longSize}, ultra_{ultraSize};
    NsdfDetector overlapMidNsdf_{middleSize};
    Spectrum subSpec1024_{1024}, subSpec2048_{2048};
    NsdfDetector nsdf_{longSize};
    NsdfDetector subNsdf_{2048};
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
                lastReadFrameSeq_.store(copy.sequence, std::memory_order_relaxed);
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
        const bool incomingTracked = (frame.activeMode == Mode::mono)
            ? (frame.mono.detection == Detection::tracked)
            : std::any_of(frame.strings.begin(),
                          frame.strings.begin() + std::min(frame.stringCount, frame.strings.size()),
                          [](const Pitch& p) { return p.detection == Detection::tracked; });
        // Protect 1-2 hop ultra-high (D7..C8) tracked pings from being overwritten by a subsequent missing hop
        // inside a multi-hop worker batch before the 60 Hz WebView UI has polled it once (max 4 hops = ~95 ms)!
        if (!incomingTracked && !frame.muted &&
            frame.activeMode == Mode::mono &&
            publishedFrame_.activeMode == Mode::mono &&
            publishedFrame_.mono.detection == Detection::tracked &&
            publishedFrame_.sequence != 0 &&
            lastReadFrameSeq_.load(std::memory_order_relaxed) != publishedFrame_.sequence &&
            unreadTrackedHoldHops_ < 4u) {
            ++unreadTrackedHoldHops_;
            return;
        }
        unreadTrackedHoldHops_ = incomingTracked ? 0u : 4u;
        const std::uint64_t s = frameSeq_.load(std::memory_order_relaxed);
        frameSeq_.store(s + 1, std::memory_order_release);  // Odd = writing
        publishedFrame_ = frame;
        frameSeq_.store(s + 2, std::memory_order_release);  // Even = committed (>= 2)
    }

    void publishResetState() noexcept {
        unreadTrackedHoldHops_ = 0u;
        lastReadFrameSeq_.store(0, std::memory_order_relaxed);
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
    unsigned unreadTrackedHoldHops_ = 0;
    mutable std::atomic<std::uint64_t> lastReadFrameSeq_{0};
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