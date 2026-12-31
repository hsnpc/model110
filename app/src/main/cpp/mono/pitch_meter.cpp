#include "mono/pitch_meter.hpp"

namespace model110::detail {

namespace {
constexpr double octave = 1200.0;
const double perNeper = octave / std::log(2.0);     // cents in a ratio of e
constexpr double hopsPerSecond = 42.0;

constexpr double span = 0.080, periods = 4.0;       // seconds and periods listened to at once
constexpr double first = 15.0;                      // cents a note may lie beside where it is looked for at first
constexpr double drift = 0.15, tuned = 2.0;         // cents per hop a resting string drifts, one being tuned moves
constexpr double leap = 40.0;                       // cents, when it is somewhere else all at once
constexpr double toTuned = 0.01, toRest = 0.05, toLeap = 0.0002; // how often it goes over to that, per hop
constexpr double leapAgain = 0.3, leapPlucked = 0.3; // the same right after a leap, as in a slide; when plucked again
constexpr double own = 0.4, hold = 5.0, bend = 0.06;  // cents every harmonic stands off by itself, seconds that lasts; stiffness
constexpr double exact = 0.5, faintest = 0.6;       // cents a clear harmonic is good for; how far it must exceed the noise
constexpr double fade = 20.0;                       // dB per second in which its greatest strength is forgotten
constexpr double deep = 15.0;                       // how many times softer a stopped harmonic is; beats of two strings reach 3.4 in so many hops
constexpr double telling = 1.5, nearlyAll = 0.85;   // how far above what may hide it a harmonic has to be missed; the part of a note
constexpr double further = 7.0;                     // so many hops more it would have died at its pace; it is 13 and more, but strings slow down

// A stretch of sound through a smooth window, turned back by this angle per
// sample, and the same through that window's slope.
struct Part {
    double re = 0.0, im = 0.0, dre = 0.0, dim = 0.0;
    double size() const noexcept { return std::hypot(re, im); }
    double phase() const noexcept { return std::atan2(im, re); }
};
Part listen(const std::array<float, ringSize>& ring, std::uint64_t start, std::size_t length, double turn) noexcept {
    const double w = tau / (static_cast<double>(length) - 1.0), wc = std::cos(w), ws = std::sin(w), tc = std::cos(turn), ts = std::sin(turn);
    Part p;
    double c = 1.0, s = 0.0, pc = 1.0, ps = 0.0;
    for (std::size_t i = 0; i < length; ++i) {
        const double x = ring[(start + i) & (ringSize - 1)], a = x * (0.5 - 0.5 * c), b = x * 0.5 * s;
        p.re += a * pc; p.im -= a * ps;
        p.dre += b * pc; p.dim -= b * ps;
        const double t = pc * tc - ps * ts; ps = pc * ts + ps * tc; pc = t;
        const double u = c * wc - s * ws; s = c * ws + s * wc; c = u;
    }
    return p;
}
}

void PitchMeter::begin(double hz, double stiff, std::uint64_t from) noexcept {
    reference_ = hz;
    from_ = from;
    last_ = 0;
    at_ = {};
    at_[1] = 0.5 * perNeper * stiff;
    strongest_ = {};
    harmonic_ = {};
    anew();
    plucked_ = false;
    for (auto& o : opinion_) {
        o = {};
        o.at = at_;
        o.likely = 0.5;
        o.with[0][0] = first * first;
        o.with[1][1] = bend * bend;
        for (std::size_t i = 2; i < states; ++i) o.with[i][i] = own * own;
    }
    opinion_[2].likely = 1e-4;
}

double PitchMeter::place(std::size_t k) const noexcept {
    const double n = static_cast<double>(k);
    return n * reference_ * std::exp2((at_[0] + at_[1] * n * n + at_[k + 1]) / octave);
}

// What all opinions together say.
void PitchMeter::blend() noexcept {
    at_ = {};
    for (const auto& o : opinion_)
        for (std::size_t i = 0; i < states; ++i) at_[i] += o.likely * o.at[i];
}

// One harmonic was seen this many cents beside k times the reference.
void PitchMeter::Opinion::see(std::size_t k, std::size_t n, double cents, double doubt) noexcept {
    const double q = static_cast<double>(k * k);
    States hang{};
    for (std::size_t i = 0; i < n; ++i) hang[i] = with[i][0] + q * with[i][1] + with[i][k + 1];
    const double off = cents - at[0] - q * at[1] - at[k + 1];
    double spread = hang[0] + q * hang[1] + hang[k + 1] + doubt;
    // Something else than this note sounds there if it lies far beyond doubt.
    spread = std::max(spread, off * off / 9.0);
    fit -= 0.5 * (off * off / spread + std::log(spread));
    for (std::size_t i = 0; i < n; ++i) {
        const double gain = hang[i] / spread;
        at[i] += gain * off;
        for (std::size_t j = 0; j < n; ++j) with[i][j] -= gain * hang[j];
    }
}

double PitchMeter::left(double other) const noexcept {
    double now = 0.0, was = 0.0;
    for (std::size_t k = 1; k <= 12; ++k) {
        const Harmonic& h = harmonic_[k - 1];
        const double at = place(k), n = std::max(1.0, std::round(at / other)), strong = strongest_[k - 1];
        if (std::abs(at - n * other) * seconds_ < 1.5) continue;
        if (strong * h.clear < 4.0 * h.size) continue;  // never stood clear of the noise: its silence tells nothing
        now += std::min(h.size, strong) * strong;
        was += strong * strong;
    }
    return was > 0.0 ? now / was : 1.0;
}

// A string rings on at its own pace, and how fast that is it has just shown. When
// it is stopped, all its harmonics fall far below that at once and stay there.
// One harmonic alone may also be a beat or the room.
bool PitchMeter::stopped(const std::vector<float>& under, double binHz) const noexcept {
    if (known_ < 2 + falling + after) return false;
    const std::size_t first = trail_.size() - known_;       // of a young note only a few hops are known before it fell
    const double pace = further / static_cast<double>(before - first - 1);
    double all = 0.0, lost = 0.0, together = 1.0, energy = 0.0, left = 0.0;
    int gone = 0;
    for (std::size_t k = 0; k < heard; ++k) {
        double low = 1e9, high = 0.0, back = 0.0, unseen = 0.0;
        const auto bin = static_cast<std::size_t>(place(k + 1) / binHz + 0.5);
        for (std::size_t i = first; i < trail_.size(); ++i) {
            const Harmonic& h = trail_[i][k];
            const double seen = h.clear > 1.0 ? h.size : 0.0;
            if (i < before) {
                low = std::min(low, seen);
                high = std::max(high, seen);
            } else if (i >= before + falling) {
                back = std::max(back, seen);
                unseen = std::max(unseen, h.size / (h.clear + 1e-9));
            }
        }
        // What stands there as loud as before the note, like a hum, is not left of it, but may hide it.
        const double old = bin < under.size() ? under[bin] : 0.0;
        if (back > 0.7 * old && back < telling * old) back = 0.0;
        unseen = std::max(unseen, telling * old);
        // What stands there now speaks for the note, though it may have been in a valley between two beats before.
        const double expected = low * std::pow(low / (high + 1e-9), pace), much = std::max(expected, std::min(back, high)), weight = std::sqrt(much);
        if (much <= telling * unseen) continue;         // it may be there unseen: its silence tells nothing
        all += weight;
        energy += expected * expected / ((k + 1.0) * (k + 1.0));     // a low one says more of the note, as others seldom have one there
        left += back * back / ((k + 1.0) * (k + 1.0));
        if (deep * back > expected) continue;           // it is still there
        lost += weight;
        together *= expected / (std::max(back, unseen) + 1e-9);
        ++gone;
    }
    // A hand beside the bridge stops all but the first harmonic, and that may be most of the sound.
    return gone > 1 && together > deep && lost > nearlyAll * all && 10.0 * left < energy;
}

bool PitchMeter::rather(const std::array<float, ringSize>& ring, std::uint64_t end, double rate, double upper, double other) const noexcept {
    if (std::abs(other - hz()) * seconds_ < 1.0) return false;      // too close to tell apart
    double here = 0.0, there = 0.0;
    for (std::size_t k = 1; k <= most && place(k) < upper; ++k) {
        const double turn = tau * place(k) / rate;
        const double a = listen(ring, end - length_, length_, turn).size(), b = listen(ring, end - length_, length_, turn * other / hz()).size();
        here += a * a;
        there += b * b;
    }
    return there > here;
}

// A string that is struck again starts afresh: its harmonics come back in any
// phase, and mostly stronger. An untouched one goes on as it was, as far as the
// new sound does not hide its harmonics.
double PitchMeter::wentOn(const std::array<float, ringSize>& ring, std::uint64_t before, std::uint64_t after, std::size_t length,
                          double rate, double upper, const std::vector<float>& noise, double binHz, double again) const noexcept {
    constexpr double hidden = 0.6, unsteady = 0.3;  // how many are hidden, how far the others stray
    constexpr double chance = 0.02;                 // that one struck again comes back just there, per unit of area
    if (!running()) return 1.0;
    const double n = static_cast<double>(length), gap = static_cast<double>(after - before) + n;
    double odds = -std::log(again);
    for (std::size_t k = 1; k <= most && place(k) < upper; ++k) {
        const double turn = tau * place(k) / rate;
        const Part a = listen(ring, before - 2 * length, length, turn), b = listen(ring, before - length, length, turn), c = listen(ring, after, length, turn);
        const double clear = 4.0 / n * b.size() / (noise[static_cast<std::size_t>(place(k) / binHz + 0.5)] + 1e-9);
        if (clear < 4.0) continue;
        // From how it ran before the strike follows where it should be after it.
        const double ran = std::remainder(b.phase() - a.phase() - turn * n, tau);
        const double off = c.phase() - b.phase() - (turn + ran / n) * gap, much = c.size() / b.size();
        const double far = 1.0 + much * much - 2.0 * much * std::cos(off), stray = unsteady * unsteady + 1.0 / (clear * clear);
        odds += std::log(hidden + (1.0 - hidden) * std::exp(-0.5 * far / stray) / (tau * stray * chance));
    }
    return 1.0 / (1.0 + std::exp(-odds));
}

void PitchMeter::measure(const std::array<float, ringSize>& ring, std::uint64_t end, double rate, double upper,
                         const std::vector<float>& noise, double binHz, double noiseWindow) noexcept {
    if (!running()) return;
    const double wanted = rate * std::max(span, periods / hz());
    const std::size_t length = static_cast<std::size_t>(std::min(wanted, end > from_ ? static_cast<double>(end - from_) : 0.0));
    if (static_cast<double>(length) < 0.5 * wanted) return;     // just struck: nothing to go by yet
    const double passed = last_ ? static_cast<double>(end - last_) / rate : 0.0;
    last_ = end;
    std::size_t harmonics = 0;
    while (harmonics < most && place(harmonics + 1) < upper) ++harmonics;
    const std::size_t n = harmonics + 2;

    // Time passes: the pitch may have moved, the offsets lose their certainty.
    const double hops = std::min(passed, 0.25) * hopsPerSecond, stay = std::exp(-passed / hold);
    const double turns = toTuned * hops, rests = toRest * hops, leaps = plucked_ ? leapPlucked : toLeap * hops, over = 0.5 * (1.0 - leapAgain);
    const std::array<double, 3> moved{drift * drift * hops, tuned * tuned * hops, leap * leap};
    const std::array<std::array<double, 3>, 3> become{{{1.0 - turns - leaps, turns, leaps}, {rests, 1.0 - rests - leaps, leaps}, {over, over, leapAgain}}};
    const std::array<Opinion, 3> was = opinion_;
    for (std::size_t m = 0; m < 3; ++m) {
        Opinion& o = opinion_[m];
        std::array<double, 3> part{};
        o = {};
        for (std::size_t a = 0; a < 3; ++a) o.likely += part[a] = was[a].likely * become[a][m];
        for (std::size_t a = 0; a < 3; ++a)
            for (std::size_t i = 0; i < n; ++i) o.at[i] += part[a] / o.likely * was[a].at[i];
        for (std::size_t a = 0; a < 3; ++a)
            for (std::size_t i = 0; i < n; ++i)
                for (std::size_t j = 0; j < n; ++j) o.with[i][j] += part[a] / o.likely * (was[a].with[i][j] + (was[a].at[i] - o.at[i]) * (was[a].at[j] - o.at[j]));
        o.with[0][0] += moved[m];
        for (std::size_t i = 2; i < n; ++i) {
            o.at[i] *= stay;
            for (std::size_t j = 0; j < n; ++j) { o.with[i][j] *= stay; o.with[j][i] *= stay; }
            o.with[i][i] += (1.0 - stay * stay) * own * own;
        }
    }
    plucked_ = false;

    length_ = length;
    const double seconds = seconds_ = static_cast<double>(length) / rate, crowd = std::max(1.0, seconds * hopsPerSecond);
    const double louder = std::sqrt(noiseWindow / static_cast<double>(length));
    const std::uint64_t start = end - length;
    const double w = tau / (static_cast<double>(length) - 1.0), scale = 4.0 / static_cast<double>(length);
    const double sink = std::pow(10.0, -fade * passed / 20.0);
    // A note is found some hops after its stroke only. What it did in them is still in the ring.
    const double since = static_cast<double>(end - from_), hop = std::round(rate / hopsPerSecond);
    const std::size_t missed = known_ ? 0 : static_cast<std::size_t>(std::clamp((since - 0.5 * wanted) / hop, 0.0, static_cast<double>(before)));
    for (std::size_t k = harmonics; k < most; ++k) { harmonic_[k] = {}; strongest_[k] = 0.0; }
    for (std::size_t k = 1; k <= harmonics; ++k) {
        blend();
        const double aim = place(k);
        const Part p = listen(ring, start, length, tau * aim / rate);
        const double power = p.re * p.re + p.im * p.im, size = scale * std::sqrt(power);
        Harmonic& h = harmonic_[k - 1];
        h = {};
        strongest_[k - 1] = std::max(size, strongest_[k - 1] * sink);
        const auto bin = static_cast<std::size_t>(aim / binHz + 0.5);
        const double around = louder * (bin < noise.size() ? noise[bin] : 1.0) + 1e-9;
        h.size = size;
        h.clear = size / around;
        for (std::size_t i = 1; i <= missed && k <= heard; ++i) {
            const auto part = static_cast<std::size_t>(std::min(wanted, since - i * hop));
            const double then = 4.0 / part * listen(ring, end - static_cast<std::uint64_t>(i * hop) - part, part, tau * aim / rate).size();
            trail_[trail_.size() - i][k - 1] = {0.0, then, then / around * std::sqrt(static_cast<double>(part) / length)};
        }
        if (h.clear < faintest) continue;
        // The window and its slope together tell how far the frequency lies beside the aim, in hertz.
        const double beside = -(p.dim * p.re - p.dre * p.im) / power * w * rate / tau;
        h.hz = aim + beside;
        if (std::abs(beside) > 1.5 / seconds || h.hz <= 0.0) continue;
        const double seen = octave * std::log2(h.hz / (static_cast<double>(k) * reference_));
        const double unsure = perNeper / (seconds * aim) * 0.14 / h.clear, faint = strongest_[k - 1] / size;
        const double doubt = crowd * (exact * exact + unsure * unsure) * faint * faint;
        for (auto& o : opinion_) o.see(k, n, seen, doubt);
    }
    std::move(trail_.begin() + 1, trail_.end(), trail_.begin());
    std::copy_n(harmonic_.begin(), heard, trail_.back().begin());
    known_ = std::min(known_ + missed + 1, trail_.size());
    const double top = std::max({opinion_[0].fit, opinion_[1].fit, opinion_[2].fit});
    double all = 0.0;
    for (auto& o : opinion_) all += o.likely *= std::exp(std::max(-30.0, o.fit - top));
    for (auto& o : opinion_) o.likely = (o.likely / all + 1e-4) / 1.0003;
    blend();
}

}  // namespace model110::detail
