#pragma once

#include "dsp/front_end.hpp"
#include "dsp/spectrum.hpp"

namespace model110::detail {

// Session settings, and what POLY keeps of loudness, onsets and spectra.
// No per-string state.
struct AnalysisContext {
    explicit AnalysisContext(const Config& config)
        : config_(config), gate_(std::pow(10.0, config.gateDbfs / 20.0)) {}

    // Everything heard so far is forgotten, the settings stay.
    void forget() noexcept {
        for (Spectrum* s : {&short_, &middle_, &long_}) s->reset();
        prevRms_ = envRms_ = envMusicalRms_ = prevHighBandRms_ = prevCleanSpecRms_ = prevMusicalSpecRms_ = lastBgNoiseRatio_ = 0.0;
        attackBlankHops_ = onsetActiveHops_ = 0;
        streamLive_ = false;
        liveSignalHops_ = 0;
    }

    Config config_;
    double gate_ = 0.0005;
    std::uint64_t sequence_ = 0;
    double prevRms_ = 0.0;
    double envRms_ = 0.0;
    double envMusicalRms_ = 0.0;
    double prevHighBandRms_ = 0.0;
    double prevCleanSpecRms_ = 0.0;
    double prevMusicalSpecRms_ = 0.0;
    double lastBgNoiseRatio_ = 0.0;
    unsigned liveSignalHops_ = 0;
    unsigned attackBlankHops_ = 0;
    unsigned onsetActiveHops_ = 0;
    bool streamLive_ = false;
    Spectrum short_{shortSize}, middle_{middleSize}, long_{longSize};
};

}  // namespace model110::detail
