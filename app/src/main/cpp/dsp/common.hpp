#pragma once

#include "tuner.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace model110::detail {

inline constexpr double tau = 6.2831853071795864769;
inline constexpr double minDbfs = -120.0;
inline constexpr std::size_t ringSize = 16384;

inline double cents(double hz, double target) {
    return 1200.0 * std::log2(hz / target);
}

inline double linearToDbfs(double linear) {
    if (linear <= 1e-6) return minDbfs;
    return std::max(minDbfs, 20.0 * std::log10(linear));
}

inline Pitch tracked(double hz, double target) {
    return {Detection::tracked, target, hz, cents(hz, target)};
}

inline void populateEmptyHarmonics(std::array<Harmonic, harmonicCount>& h) noexcept {
    for (std::size_t i = 0; i < harmonicCount; ++i) {
        h[i] = {Detection::missing, static_cast<unsigned>(i + 1), 0.0, 0.0, 0.0, 0.0, 0.0};
    }
}

inline constexpr int firstChromaticMidi = 12;  // C0
inline constexpr int lastChromaticMidi = 108;  // C8
inline constexpr double chromaticMarginCents = 56.0;

inline bool insideChromaticRange(double hz, double referenceHz) noexcept {
    constexpr double margin = chromaticMarginCents / 100.0;
    return hz >= referenceHz * std::exp2((firstChromaticMidi - 69 - margin) / 12.0) &&
           hz <= referenceHz * std::exp2((lastChromaticMidi - 69 + margin) / 12.0);
}

Config validate(Config config);

}  // namespace model110::detail
