#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

struct Hop {
    double rms;
    double peak;
    bool clipped;
};

// Sole writer of the raw, analysis-rate and quarter-rate PCM rings.
// The analysis engines receive a const reference and never own PCM.
class FrontEnd {
public:
    explicit FrontEnd(int sampleRate);
    void setSampleRate(int sampleRate);
    void reset() noexcept;
    bool consume(const float*& pcm, std::size_t& remaining, Hop& hop) noexcept;
    std::size_t groupDelay() const noexcept { return filter_.size() / 2; }

    int factor_ = 1;
    double rate_ = 48000.0;
    std::size_t hop_ = 286;
    std::uint64_t inputSamples_ = 0, end_ = 0, rawEnd_ = 0, subEnd_ = 0;
    std::array<float, ringSize> ring_{};
    std::array<float, rawRingSize> rawRing_{};
    std::array<float, ringSize> subRing_{};

private:
    void buildDecimationFilter();
    void buildSubDecimationFilter() noexcept;

    std::vector<double> filter_;
    std::vector<float> delay_;
    std::size_t delayIndex_ = 0;
    std::size_t subDelayIndex_ = 0;
    double hopSum_ = 0.0, energy_ = 0.0, hopPeak_ = 0.0;
    bool hopClipped_ = false;
    std::array<double, 33> subFilter_{};
    std::array<float, 33> subDelay_{};
};

}  // namespace model110::detail
