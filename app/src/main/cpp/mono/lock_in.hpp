#pragma once

#include "dsp/partials.hpp"

namespace model110::detail {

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

    void reset() noexcept;

    bool isActive() const noexcept;

    double carrierF0() const noexcept { return ncoF0_; }

    bool isNearFundamental(double f0, double tolCents = 88.0) const noexcept;

    double maxConfidence() const noexcept;

    double compositeCarrierRms() const noexcept;

    bool hasPartialSurge() const noexcept { return surgeDetected_; }
    double pegSlewStrength() const noexcept { return pegSlewStrength_; }

    double trackConfidence(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? confidence_[idx] : 0.0; }
    double trackHz(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? trackHz_[idx] : 0.0; }
    double trackCnr(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? cnr_[idx] : 0.0; }
    double trackCents(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? cents_[idx] : 0.0; }
    double trackCentsRelativeTo(std::size_t idx, double refTargetF0) const noexcept;
    double trackPhaseRad(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? strobePhase_[idx] : 0.0; }
    double trackMagnitude(std::size_t idx) const noexcept { return (idx < kTrackHarmonics) ? mag_[idx] : 0.0; }
    bool trackAtCrest(std::size_t idx) const noexcept;

    bool trackOnSlewCrest(std::size_t idx) const noexcept;

    void setDisplayTarget(double refTargetF0) noexcept;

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
                 bool forceReseed) noexcept;

    // De-stretches active 1f..8f quadrature tracks via Fletcher dispersion f_k = k * f_1 * 2^(alphaB*(k^2-1)/1200):
    // Preserves crestRatio^4 anti-node polarization-beat immunity and cleanMag^2 weighting across >=55 Hz strings,
    // while adding 50/60 Hz mains-hum guard + weighted-median consensus for <55 Hz deep bass!
    bool estimateFundamentalHz(double alphaB,
                               double& outF0,
                               double& outConfidence,
                               int& outActiveTracks) const noexcept;

    bool blendedFundamentalCents(double refTargetF0,
                                 double alphaB,
                                 double& outCents,
                                 double& outWeight) const noexcept;

private:
    bool fitWeightedPhaseSlope(const std::array<double, kRegCap>& pRing,
                               const std::array<double, kRegCap>& wRing,
                               std::size_t m,
                               std::size_t len,
                               double dtSub,
                               double decayGamma,
                               double omegaAnchor,
                               double& outDeltaOmega,
                               double& outRmsResidual) const noexcept;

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

}  // namespace model110::detail
