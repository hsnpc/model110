#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

struct Peak {
    double hz = 0.0;
    double amplitude = 0.0;
    double snr = 1.0;        // Narrowband local prominence (amplitude / harmonic-safe noise floor).
    double coherence = 0.65; // Frame-to-frame phase-advance predictability in [0, 1] (tones ~0.9, noise/bumps <0.4).
    double sharpness = 0.85; // Hann mainlobe Q-curvature in [0, 1] (high-Q tone ~0.95, low-Q body/Helmholtz formant <0.35).
};

// Non-owning view. Valid until the producing Spectrum is analysed or reset again.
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

class Spectrum {
public:
    explicit Spectrum(std::size_t size);

    void reset() noexcept;

    bool isFloorSeeded() const noexcept { return floorSeeded_; }
    bool isSettling() const noexcept { return !floorSeeded_ || bootSettleHops_ > 0; }
    std::size_t windowSize() const noexcept { return size_; }
    const std::vector<double>& floorAmp() const noexcept { return floorAmp_; }

    void seedFloorFrom(const Spectrum& other) noexcept;

    PeakFrame analyse(const std::array<float, ringSize>& ring, std::uint64_t end,
                      double rate, std::size_t nominalHop = 0, double lowerHz = 16.0,
                      const FreezeMask& freeze = {}, bool onsetActive = false,
                      NoiseSuppression nsMode = NoiseSuppression::standard,
                      InputProfile inputProfile = InputProfile::mic,
                      double baseGate = 0.0005, bool probeFirstStrike = false);

    // Calibrates ambient background & stationary appliance spurs during pre-gate silence (rms < effectiveGate)
    void learnIdleFloor(const std::array<float, ringSize>& ring,
                        std::uint64_t end,
                        NoiseSuppression nsMode) noexcept;

private:
    // Evaluates minimum floor across coprime bin offsets {3, 4, 7, 9} so 30/60 Hz harmonic combs
    // (spaced ~5.2 bins apart at 2048/12kHz) never land on adjacent spurs at k+-6 simultaneously!
    static double multiOffsetContinuumFloor(const std::vector<double>& fl,
                                            std::size_t k,
                                            std::size_t half,
                                            double fallback) noexcept;

    double loadZeroMeanWindow(const std::array<float, ringSize>& ring, std::uint64_t end) noexcept;

    void transform();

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

}  // namespace model110::detail
