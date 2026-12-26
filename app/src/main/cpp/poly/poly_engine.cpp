#include "poly/poly_engine.hpp"

namespace model110::detail {

void PolyEngine::configure() noexcept {
    const Config& c = ctx_.config_;
    const std::size_t count = c.mode == Mode::poly ? std::min(c.stringCount, maxPolyStrings) : 0;
    if (count == count_ && std::equal(targets_.begin(), targets_.begin() + static_cast<std::ptrdiff_t>(count), c.targetsHz.begin())) return;
    count_ = count;
    std::copy_n(c.targetsHz.begin(), count, targets_.begin());
    chorus_.strings(targets_.data(), count);
}

void PolyEngine::analyse(Frame& result) noexcept {
    // The gate says how loud a sound must be for a string to begin. Beside one that
    // sounds, another may be far softer.
    loud_ = std::max(result.rms, 0.9 * loud_);
    chorus_.hear(input_.ring_, input_.end_, input_.rate_, loud_ >= ctx_.gate_ * (chorus_.any() ? 0.1 : 0.9));

    result.stringCount = count_;
    for (std::size_t i = 0; i < count_; ++i) result.strings[i].targetHz = targets_[i];
    if (result.muted || !chorus_.any()) return;
    result.windowSamples = chorus_.window() * input_.factor_;
    result.centerSample = input_.inputSamples_ - result.windowSamples / 2 - input_.groupDelay();
    for (std::size_t i = 0; i < count_; ++i) {
        const Heard& h = chorus_.string(i);
        if (h.hz == 0.0) continue;
        if (h.hz > 0.0) result.strings[i] = tracked(h.hz, targets_[i]);
        if (h.ambiguous || h.hz < 0.0) result.strings[i].detection = h.ambiguous ? Detection::ambiguous : Detection::unmeasured;
        result.clarity = std::max(result.clarity, h.sure);
    }
}

}  // namespace model110::detail
