#include "poly/poly_engine.hpp"

namespace model110::detail {

namespace {
constexpr double usual = 120.0;         // cents beside its target within which a string is expected, but never beyond half way to the next one
constexpr double farthest = 250.0;      // cents it is followed while it is turned
constexpr double twins = 40.0;          // cents: strings with targets closer than this cannot be told apart
}

void PolyEngine::reset() noexcept {
    crowd_.reset();
    places_ = {};
    loud_ = 0.0;
}

void PolyEngine::configure() noexcept {
    const Config& c = ctx_.config_;
    const std::size_t count = c.mode == Mode::poly ? std::min(c.stringCount, maxPolyStrings) : 0;
    if (count == count_ && std::equal(targets_.begin(), targets_.begin() + static_cast<std::ptrdiff_t>(count), c.targetsHz.begin())) return;
    if (!count != !count_) reset();         // what was remembered without strings speaks against them
    count_ = count;
    std::copy_n(c.targetsHz.begin(), count, targets_.begin());
    // From low to high. Strings that cannot be told apart share one reach.
    std::array<double, maxPolyStrings> t = targets_;
    std::sort(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(count));
    std::size_t n = 0;
    for (std::size_t i = 0; i < count; ++i) if (!n || cents(t[i], t[n - 1]) >= twins) t[n++] = t[i];
    std::array<Crowd::Reach, maxPolyStrings> reach{};
    const double near = std::exp2(usual / 1200.0), far = std::exp2(farthest / 1200.0);
    for (std::size_t i = 0; i < n; ++i) reach[i] = {i ? std::max(t[i] / near, std::sqrt(t[i] * t[i - 1])) : t[i] / near, i + 1 < n ? std::min(t[i] * near, std::sqrt(t[i] * t[i + 1])) : t[i] * near, t[i] / far, t[i] * far};
    crowd_.expect(reach, n);
}

void PolyEngine::analyse(Frame& result) noexcept {
    // The gate says how loud a sound must be for a string to begin. Beside one that
    // sounds, another may be far softer.
    loud_ = std::max(result.rms, 0.9 * loud_);
    crowd_.hear(input_.ring_, input_.end_, input_.rate_, loud_ >= ctx_.gate_ * (crowd_.any() ? 0.1 : 0.9));
    if (count_) strings(result);
    else tones(result);
}

// The stretch of sound that was looked at.
void PolyEngine::span(Frame& result) const noexcept {
    result.windowSamples = crowd_.window() * input_.factor_;
    result.centerSample = input_.inputSamples_ - result.windowSamples / 2 - input_.groupDelay();
}

// Every string, whether it sounds or not. Of twins nobody can say which one it is.
void PolyEngine::strings(Frame& result) const noexcept {
    result.stringCount = count_;
    for (std::size_t i = 0; i < count_; ++i) result.strings[i].targetHz = targets_[i];
    if (result.muted || !crowd_.any()) return;
    span(result);
    for (std::size_t i = 0; i < count_; ++i) {
        const int own = crowd_.expected(targets_[i]);
        const bool twin = std::count_if(targets_.begin(), targets_.begin() + static_cast<std::ptrdiff_t>(count_), [&](double hz) { return crowd_.expected(hz) == own; }) > 1;
        for (std::size_t k = 0; k < crowd_.count(); ++k) if (const Crowd::Shown& t = crowd_.tone(k); t.string == own) {
            if (t.known) result.strings[i] = tracked(t.hz, targets_[i]);
            if (twin || !t.known) result.strings[i].detection = twin ? Detection::ambiguous : Detection::unmeasured;
            result.clarity = std::max(result.clarity, t.sure);
        }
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
    span(result);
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
