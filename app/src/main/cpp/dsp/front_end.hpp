#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

struct Hop {
    double rms;
    double peak;
    bool clipped;
};

// Sole writer of the analysis-rate PCM ring. The analysis engines receive a
// const reference and never own PCM.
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
    std::uint64_t inputSamples_ = 0, end_ = 0;
    std::array<float, ringSize> ring_{};

private:
    void buildDecimationFilter();

    std::vector<double> filter_;
    std::vector<float> delay_;
    std::size_t delayIndex_ = 0;
    double hopSum_ = 0.0, energy_ = 0.0, hopPeak_ = 0.0;
    bool hopClipped_ = false;
};

}  // namespace model110::detail
