#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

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

    void reset() noexcept;

    void seed(double initCents, double initAmp, double initVar = 1.8) noexcept;

    // Changing the cents origin across semitone boundaries or A4 updates must preserve absolute pitch, velocity, and covariance.
    void shiftReference(double offset) noexcept;

    double step(double measCents,
                double amp,
                double gammaSnr01,
                double dt,
                InputProfile profile,
                double fcMinHz = 0.030,
                double betaSpeed = 0.165,
                double extPegSlew01 = 0.0) noexcept;
};

}  // namespace model110::detail
