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
        if (config.stringCount == 1 || config.stringCount > maxPolyStrings) {
            throw std::invalid_argument("POLY takes two to eight strings, or none for every tone");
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

}  // namespace model110::detail
