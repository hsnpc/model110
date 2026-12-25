#include "mono/mono_engine.hpp"

namespace model110::detail {

// What the note should be: the only place that knows of note names and strings.
bool MonoEngine::name(double hz) noexcept {
    const Config& c = ctx_.config_;
    if (c.lockedTargetHz > 0.0) {
        target_ = c.lockedTargetHz;
        return true;
    }
    if (c.stringCount == 0 && !insideChromaticRange(hz, c.referenceHz)) return false;
    const auto apart = [](double a, double b) { return std::abs(cents(a, b)); };
    // The string nearest to a pitch, however far, or without strings the semitone.
    const auto nearest = [&](double at) {
        if (c.stringCount > 0)
            return *std::min_element(c.targetsHz.begin(), c.targetsHz.begin() + c.stringCount, [&](double a, double b) { return apart(at, a) < apart(at, b); });
        const double n = std::clamp(std::round(12.0 * std::log2(at / c.referenceHz)), firstChromaticMidi - 69.0, lastChromaticMidi - 69.0);
        return c.referenceHz * std::exp2(n / 12.0);
    };
    // Between two names the note keeps the one it has until 56 % of the way.
    const double best = nearest(hz), kept = target_ > 0.0 ? nearest(target_) : best;
    target_ = apart(hz, kept) <= 0.56 * apart(best, kept) ? kept : best;
    return true;
}

void MonoEngine::analyse(Frame& result) noexcept {
    // The gate says how loud a sound must be to begin a note. After a note that
    // still sounds the next one may be far softer.
    loud_ = std::max(result.rms, 0.9 * loud_);
    const bool loud = loud_ >= ctx_.gate_ * (listener_.note().hz > 0.0 ? 0.1 : 0.9);
    listener_.hear(input_.ring_, input_.end_, input_.rate_, loud, ctx_.config_.noiseSuppression == NoiseSuppression::strong);

    const double hz = listener_.note().hz;
    if (result.muted || hz <= 0.0 || !name(hz)) {
        target_ = 0.0;
        return;
    }
    result.mono = tracked(hz, target_);
    for (std::size_t i = ctx_.config_.stringCount; i-- > 0;)
        if (std::abs(cents(ctx_.config_.targetsHz[i], target_)) < 0.05) result.matchedString = static_cast<int>(i);
    const PitchMeter& meter = listener_.meter();
    result.windowSamples = meter.window() * input_.factor_;
    result.centerSample = input_.inputSamples_ - result.windowSamples / 2 - input_.groupDelay();
    // How far every harmonic stands above noise and room, 24 dB being plenty.
    const auto clear = [&](std::size_t k) { return std::clamp(20.0 * std::log10(std::max(1.0, meter.harmonic(k).clear)) / 24.0, 0.0, 1.0); };
    for (std::size_t k = 1; k <= PitchMeter::most; ++k) result.clarity = std::max(result.clarity, clear(k));
    for (std::size_t k = 1; k <= harmonicCount; ++k) {
        Harmonic& h = result.harmonics[k - 1];
        h.targetHz = static_cast<double>(k) * target_;
        if (clear(k) <= 0.0) continue;
        h.detection = Detection::tracked;
        h.hz = meter.place(k);
        h.cents = cents(h.hz, h.targetHz);
        h.amplitude = meter.harmonic(k).size;
        h.confidence = clear(k);
    }
}

}  // namespace model110::detail
