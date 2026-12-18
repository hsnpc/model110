#include "dsp/front_end.hpp"

namespace model110::detail {

FrontEnd::FrontEnd(int sampleRate) {
    setSampleRate(sampleRate);
}

void FrontEnd::setSampleRate(int sampleRate) {
    factor_ = std::max(1, sampleRate / 12000);
    rate_ = sampleRate / static_cast<double>(factor_);
    hop_ = static_cast<std::size_t>(std::lround(rate_ / 42.0));
    filter_.assign(factor_ == 1 ? 1 : 16 * factor_ + 1, 0.0);
    delay_.assign(filter_.size(), 0.0f);
    buildDecimationFilter();
    buildSubDecimationFilter();
    reset();
}

void FrontEnd::reset() noexcept {
    ring_.fill(0.0f);
    rawRing_.fill(0.0f);
    subRing_.fill(0.0f);
    std::fill(delay_.begin(), delay_.end(), 0.0f);
    subDelay_.fill(0.0f);
    inputSamples_ = end_ = rawEnd_ = subEnd_ = 0;
    delayIndex_ = subDelayIndex_ = 0;
    hopClipped_ = false;
    hopSum_ = energy_ = hopPeak_ = 0.0;
}

// Stop exactly at the next analysis boundary, even in a large input block.
bool FrontEnd::consume(const float*& pcm, std::size_t& remaining, Hop& hop) noexcept {
    while (remaining > 0) {
        --remaining;
        const float sample = *pcm++;
        const float clean = std::isfinite(sample) ? std::clamp(sample, -1.0f, 1.0f) : 0.0f;
        const double absSample = std::abs(static_cast<double>(clean));
        hopPeak_ = std::max(hopPeak_, absSample);
        if (absSample >= 0.999) hopClipped_ = true;

        rawRing_[static_cast<std::size_t>(rawEnd_++) & (rawRingSize - 1)] = clean;
        delay_[delayIndex_] = clean;
        if (++delayIndex_ == delay_.size()) delayIndex_ = 0;
        if (++inputSamples_ % factor_ != 0) continue;

        std::size_t index = delayIndex_;
        double filtered = 0.0;
        for (double tap : filter_) {
            if (index == 0) index = delay_.size();
            filtered += tap * delay_[--index];
        }
        ring_[end_++ & (ringSize - 1)] = static_cast<float>(filtered);
        subDelay_[subDelayIndex_] = static_cast<float>(filtered);
        if (++subDelayIndex_ == subDelay_.size()) subDelayIndex_ = 0;
        if ((end_ & 3u) == 0u) {
            std::size_t sIdx = subDelayIndex_;
            double subFiltered = 0.0;
            for (double tap : subFilter_) {
                if (sIdx == 0) sIdx = subDelay_.size();
                subFiltered += tap * subDelay_[--sIdx];
            }
            subRing_[subEnd_++ & (ringSize - 1)] = static_cast<float>(subFiltered);
        }
        hopSum_ += filtered;
        energy_ += filtered * filtered;
        if (end_ % hop_ == 0) {
            const double hopMean = hopSum_ / static_cast<double>(hop_);
            const double acVariance = std::max(0.0, energy_ / static_cast<double>(hop_) - hopMean * hopMean);
            const double rms = std::sqrt(acVariance);
            const double peak = hopPeak_;
            const bool clipped = hopClipped_;
            hopSum_ = 0.0;
            energy_ = 0.0;
            hopPeak_ = 0.0;
            hopClipped_ = false;
            hop = {rms, peak, clipped};
            return true;
        }
    }
    return false;
}

void FrontEnd::buildDecimationFilter() {
    if (factor_ == 1) {
        filter_[0] = 1.0;
        return;
    }
    const double cutoff = 0.445 / factor_;
    const auto middle = filter_.size() / 2;
    double sum = 0.0;
    for (std::size_t i = 0; i < filter_.size(); ++i) {
        const double x = static_cast<double>(i) - middle;
        const double sinc = x == 0 ? 2.0 * cutoff : std::sin(tau * cutoff * x) / (tau * x / 2.0);
        filter_[i] = sinc * (0.54 - 0.46 * std::cos(tau * i / (filter_.size() - 1)));
        sum += filter_[i];
    }
    for (auto& tap : filter_) tap /= sum;
}

void FrontEnd::buildSubDecimationFilter() noexcept {
    constexpr double cutoff = 0.106;  // 4:1 anti-alias low-pass (~1270 Hz @ 12 kHz -> 3 kHz sub-band)
    const double middle = static_cast<double>(subFilter_.size() / 2);
    double sum = 0.0;
    for (std::size_t i = 0; i < subFilter_.size(); ++i) {
        const double x = static_cast<double>(i) - middle;
        const double sinc = (x == 0.0) ? (2.0 * cutoff) : (std::sin(tau * cutoff * x) / (tau * x / 2.0));
        subFilter_[i] = sinc * (0.54 - 0.46 * std::cos(tau * static_cast<double>(i) / static_cast<double>(subFilter_.size() - 1)));
        sum += subFilter_[i];
    }
    for (double& tap : subFilter_) tap /= sum;
}

}  // namespace model110::detail
