#include "dsp/common.hpp"

namespace model110::detail {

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

}  // namespace model110::detail
