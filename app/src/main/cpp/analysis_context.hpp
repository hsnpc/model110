#pragma once

#include "dsp/front_end.hpp"

namespace model110::detail {

// The settings of a session, for both modes.
struct AnalysisContext {
    explicit AnalysisContext(const Config& config) { set(config); }
    void set(const Config& config) noexcept { config_ = config; gate_ = std::pow(10.0, config.gateDbfs / 20.0); }

    Config config_;
    double gate_ = 0.0005;
};

}  // namespace model110::detail
