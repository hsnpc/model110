#pragma once

#include "mono/lock_in.hpp"

namespace model110::detail {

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

    void reset() noexcept;

    static double maxPhysicalAlphaB(double targetF0) noexcept;

    void update(double targetF0,
                const LockInStrobeBank& lockIn,
                const PeakFrame& peaks,
                double baseGate) noexcept;

    double stretchAtOrder(std::size_t harmonicIdx) const noexcept;
};

}  // namespace model110::detail
