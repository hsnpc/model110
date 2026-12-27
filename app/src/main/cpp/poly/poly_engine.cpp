#include "poly/poly_engine.hpp"

namespace model110::detail {

void PolyEngine::reset() noexcept {
    chorus_.reset();
    crowd_.reset();
    places_ = {};
    loud_ = 0.0;
}

void PolyEngine::configure() noexcept {
    const Config& c = ctx_.config_;
    const std::size_t count = c.mode == Mode::poly ? std::min(c.stringCount, maxPolyStrings) : 0;
    const bool every = c.mode == Mode::poly && count == 0;
    if (every != every_) reset();       // neither listener has heard what the other did
    every_ = every;
    if (count == count_ && std::equal(targets_.begin(), targets_.begin() + static_cast<std::ptrdiff_t>(count), c.targetsHz.begin())) return;
    count_ = count;
    std::copy_n(c.targetsHz.begin(), count, targets_.begin());
    chorus_.strings(targets_.data(), count);
}

void PolyEngine::analyse(Frame& result) noexcept {
    // The gate says how loud a sound must be for a string to begin. Beside one that
    // sounds, another may be far softer.
    loud_ = std::max(result.rms, 0.9 * loud_);
    const bool loud = loud_ >= ctx_.gate_ * ((every_ ? crowd_.any() : chorus_.any()) ? 0.1 : 0.9);
    if (every_) {
        crowd_.hear(input_.ring_, input_.end_, input_.rate_, loud);
        tones(result);
    } else {
        chorus_.hear(input_.ring_, input_.end_, input_.rate_, loud);
        strings(result);
    }
}

// The stretch of sound that was looked at.
void PolyEngine::span(Frame& result, std::size_t window) const noexcept {
    result.windowSamples = window * input_.factor_;
    result.centerSample = input_.inputSamples_ - result.windowSamples / 2 - input_.groupDelay();
}

void PolyEngine::strings(Frame& result) const noexcept {
    result.stringCount = count_;
    for (std::size_t i = 0; i < count_; ++i) result.strings[i].targetHz = targets_[i];
    if (result.muted || !chorus_.any()) return;
    span(result, chorus_.window());
    for (std::size_t i = 0; i < count_; ++i) {
        const Heard& h = chorus_.string(i);
        if (h.hz == 0.0) continue;
        if (h.hz > 0.0) result.strings[i] = tracked(h.hz, targets_[i]);
        if (h.ambiguous || h.hz < 0.0) result.strings[i].detection = h.ambiguous ? Detection::ambiguous : Detection::unmeasured;
        result.clarity = std::max(result.clarity, h.sure);
    }
}

// A tone is known again by its pitch: no two of them lie closer together than 40
// cents, and none moves so far in one hop. One that comes back soon has its place too.
PolyEngine::Place* PolyEngine::placeOf(double hz) noexcept {
    Place* at = nullptr;
    double nearest = 40.0;
    for (Place& p : places_) {
        if (p.gone == 0 || p.gone == forgotten) continue;
        if (const double off = std::abs(cents(hz, p.hz)); off < nearest) { nearest = off; at = &p; }
    }
    return at;
}

// The first place that waits for nobody, else the one that was left first.
PolyEngine::Place* PolyEngine::freePlace() noexcept {
    Place& p = *std::max_element(places_.begin(), places_.end(), [](const Place& a, const Place& b) { return a.gone < b.gone; });
    if (p.gone == 0) return nullptr;
    p = {};
    return &p;
}

// Every tone that sounds, from low to high: first those that are known, then the
// new ones, the surest first as long as there is room.
void PolyEngine::tones(Frame& result) noexcept {
    for (Place& p : places_) p.gone = std::min(forgotten, p.gone + 1);
    if (result.muted || !crowd_.any()) return;
    span(result, crowd_.window());
    const double a4 = ctx_.config_.referenceHz;
    std::array<bool, Crowd::atOnce> done{};
    for (const bool known : {true, false})
        for (std::size_t i = 0; i < crowd_.count(); ++i) {
            const Crowd::Shown& t = crowd_.tone(i);
            if (done[i] || !insideChromaticRange(t.hz, a4)) continue;
            Place* const p = known ? placeOf(t.hz) : freePlace();
            if (!p) continue;
            *p = {t.hz, nameFor(t.hz, p->name, [&](double hz) { return nearestSemitone(hz, a4); }), 0};
            done[i] = true;
            Pitch& out = result.strings[result.stringCount++] = tracked(t.hz, p->name);
            if (!t.known) out.detection = Detection::unmeasured;
            out.place = static_cast<int>(p - places_.data());
            result.clarity = std::max(result.clarity, t.sure);
        }
    std::sort(result.strings.begin(), result.strings.begin() + static_cast<std::ptrdiff_t>(result.stringCount), [](const Pitch& a, const Pitch& b) { return a.hz < b.hz; });
}

}  // namespace model110::detail
