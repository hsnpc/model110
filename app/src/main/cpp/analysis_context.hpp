#pragma once

#include "dsp/front_end.hpp"
#include "dsp/spectrum.hpp"

namespace model110::detail {

// Session settings, shared spectra and onset history. No per-note or per-string state.
struct AnalysisContext {
    explicit AnalysisContext(const Config& config)
        : config_(config), gate_(std::pow(10.0, config.gateDbfs / 20.0)) {}

    Config config_;
    double gate_ = 0.0005;
    std::uint64_t sequence_ = 0;
    double prevRms_ = 0.0;
    double envRms_ = 0.0;
    double envMusicalRms_ = 0.0;
    double ambientEnvRms_ = 0.0;
    double prevHighBandRms_ = 0.0;
    double prevShortHiRms_ = 0.0;
    double prevCleanSpecRms_ = 0.0;
    double prevMusicalSpecRms_ = 0.0;
    double lastBgNoiseRatio_ = 0.0;
    unsigned liveSignalHops_ = 0;
    unsigned weakWakeHops_ = 0;
    unsigned attackBlankHops_ = 0;
    unsigned attackHoldHops_ = 0;
    unsigned onsetActiveHops_ = 0;
    unsigned hardOnsetHops_ = 0;
    unsigned sustainHops_ = 0;
    bool streamLive_ = false;
    Spectrum short_{shortSize}, middle_{middleSize}, long_{longSize}, ultra_{ultraSize};
};

}  // namespace model110::detail
