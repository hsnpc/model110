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

// The semitone nearest to a pitch, from C0 to C8.
inline double nearestSemitone(double hz, double referenceHz) noexcept {
    const double n = std::clamp(std::round(12.0 * std::log2(hz / referenceHz)), firstChromaticMidi - 69.0, lastChromaticMidi - 69.0);
    return referenceHz * std::exp2(n / 12.0);
}

// What a pitch goes by: the nearest of the pitches that have a name. Between two
// of them it keeps the one it had (0: none) until 56 % of the way.
template <class Nearest>
double nameFor(double hz, double had, const Nearest& nearest) noexcept {
    const auto apart = [](double a, double b) { return std::abs(cents(a, b)); };
    const double best = nearest(hz), kept = had > 0.0 ? nearest(had) : best;
    return apart(hz, kept) <= 0.56 * apart(best, kept) ? kept : best;
}

Config validate(Config config);

}  // namespace model110::detail
