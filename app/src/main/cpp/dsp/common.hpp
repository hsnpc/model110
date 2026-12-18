#pragma once

#include "tuner.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <vector>

namespace model110::detail {

inline constexpr double tau = 6.2831853071795864769;
inline constexpr double lowWindowHz = 265.0;   // Use 4096-sample high-res FFT across 6E2..2B3 for +3 dB SNR & zero harmonic bleed.
inline constexpr double subLowWindowHz = 26.0;
inline constexpr double minDbfs = -120.0;
inline constexpr std::size_t ringSize = 16384;
inline constexpr std::size_t rawRingSize = 4096;
inline constexpr std::size_t shortSize = 1024;
inline constexpr std::size_t middleSize = 2048;
inline constexpr std::size_t longSize = 4096;
inline constexpr std::size_t ultraSize = 8192;
inline constexpr std::size_t maxHarmonics = 20;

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

struct FreezeMask {
    std::array<double, maxPolyStrings> hz{};
    std::size_t count = 0;
};

inline void populateEmptyHarmonics(std::array<Harmonic, harmonicCount>& h) noexcept {
    for (std::size_t i = 0; i < harmonicCount; ++i) {
        h[i] = {Detection::missing, static_cast<unsigned>(i + 1), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    }
}

Config validate(Config config);
bool computeLowPolyWindow(const Config& config) noexcept;
double computeEffectiveLowerHz(const Config& config) noexcept;

}  // namespace model110::detail
