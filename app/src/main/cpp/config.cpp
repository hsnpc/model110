#include "dsp/common.hpp"

namespace model110::detail {

Config validate(Config config) {
    if (config.sampleRate < 8000 || config.sampleRate > 192000 ||
        !std::isfinite(config.referenceHz) ||
        config.referenceHz < minReferenceHz || config.referenceHz > maxReferenceHz ||
        !std::isfinite(config.gateDbfs) || config.gateDbfs > 0.0 || config.gateDbfs < -120.0 ||
        !std::isfinite(config.lockedTargetHz) || config.lockedTargetHz < 0.0) {
        throw std::invalid_argument("invalid sample rate, A4 reference, gate, or lock parameter");
    }
    if (config.mode == Mode::poly) {
        if (config.stringCount < 2 || config.stringCount > maxPolyStrings) {
            throw std::invalid_argument("POLY requires two to eight strings");
        }
    } else if (config.stringCount > maxMonoStrings) {
        throw std::invalid_argument("MONO supports at most 49 preset string targets");
    }

    const auto audible = [](double hz) { return hz >= minAnalysisHz && hz <= maxAnalysisHz; };
    if (config.lockedTargetHz > 0.0 && !audible(config.lockedTargetHz)) {
        throw std::invalid_argument("locked target Hz is outside the supported input range");
    }
    for (std::size_t i = 0; i < config.stringCount; ++i) {
        if (!audible(config.targetsHz[i])) {
            throw std::invalid_argument("string target is outside the supported input range");
        }
    }
    return config;
}

// The lowest strings need the long window.
bool computeLowPolyWindow(const Config& config) noexcept {
    for (std::size_t i = 0; i < std::min(config.stringCount, maxMonoStrings); ++i)
        if (config.targetsHz[i] > 0.0 && config.targetsHz[i] < 61.0) return true;
    return false;
}

double computeEffectiveLowerHz(const Config& config) noexcept {
    if (config.stringCount == 0) return minAnalysisHz;
    double lowest = config.targetsHz[0];
    for (std::size_t i = 1; i < config.stringCount; ++i)
        if (config.targetsHz[i] > 0.0) lowest = std::min(lowest, config.targetsHz[i]);
    return std::max(minAnalysisHz, lowest * 0.74);
}

}  // namespace model110::detail
