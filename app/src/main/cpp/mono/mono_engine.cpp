#include "mono/mono_engine.hpp"

namespace model110::detail {

// What the note should be: the only place that knows of note names and strings.
bool MonoEngine::name(double hz) noexcept {
    const Config& c = ctx_.config_;
    const std::size_t strings = c.stringCount;
    const auto within = [&](double target, double more) { return c.monoSnapRangeCents <= 0.0 || std::abs(cents(hz, target)) <= c.monoSnapRangeCents + more; };
    if (c.lockedTargetHz > 0.0) {
        string_ = -1;
        for (std::size_t i = 0; i < strings && string_ < 0; ++i)
            if (std::abs(cents(c.targetsHz[i], c.lockedTargetHz)) < 0.05) string_ = static_cast<int>(i);
        target_ = c.lockedTargetHz;
        return within(target_, 0.0);
    }
    if (strings > 0) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < strings; ++i)
            if (std::abs(cents(hz, c.targetsHz[i])) < std::abs(cents(hz, c.targetsHz[best])) - 1e-6) best = i;
        const bool same = target_ > 0.0 && string_ == static_cast<int>(best);
        string_ = static_cast<int>(best);
        target_ = c.targetsHz[best];
        return within(target_, same ? 12.0 : 0.0);
    }
    string_ = -1;
    if (!insideChromaticRange(hz, c.referenceHz)) return false;
    const auto semitone = [&](double at) {
        const double n = std::clamp(std::round(12.0 * std::log2(at / c.referenceHz)), firstChromaticMidi - 69.0, lastChromaticMidi - 69.0);
        return c.referenceHz * std::exp2(n / 12.0);
    };
    // Between two names the note keeps the one it has.
    const double kept = target_ > 0.0 ? semitone(target_) : 0.0;
    target_ = kept > 0.0 && std::abs(cents(hz, kept)) <= chromaticMarginCents ? kept : semitone(hz);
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
    result.matchedString = string_;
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
