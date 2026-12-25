#include "mono/listener.hpp"

namespace model110::detail {

namespace {
constexpr std::array<double, 9> bandEdgesHz{0.0, 100.0, 200.0, 350.0, 600.0, 1000.0, 1700.0, 3000.0, 6000.0};

// How much the energy of all bands rises together (mean of the logarithms).
constexpr double strikeRise = 0.20;     // from here on it may be a strike; beats and room noise mostly stay below
constexpr double pluckRise = 1.00;      // what a pluck exceeds and a swelling note does not

// How sure to be of a note, as a probability.
constexpr double sureToShow = 0.70;     // after a strike
constexpr double sureToCorrect = 0.60;  // to think better of the shown note
constexpr double sureWithout = 0.80;    // without any strike

// How many times as often a strike is the shown note once more as another one.
constexpr double usual = 4.0;           // in tuning a string is struck several times before the next
constexpr double unusual = 0.1;         // what came by itself, like the hum of a machine, is seldom struck

constexpr double unheard = -4.0;        // belief in a note while nobody had thought of it
constexpr double fallenSilent = 0.3;    // so little is left of the shown note's own harmonics
constexpr double onHarmonic = 0.15;     // so close to one, in steps from harmonic to harmonic
constexpr double onlyTone = 0.85;       // the part of a sound that is clear tone when an instrument is close
constexpr double sameNote = 60.0, sameIdea = 35.0;  // cents
constexpr unsigned patience = 8;        // hops of silence that end a note; a fading string sinks into the noise for moments
}

Listener::Listener() : taper_(fftSize), quickOut_(512), base_(bins), room_(bins), before_(bins), was_(bins), long_(bins) {
    now_.level.assign(bins, 0.0f);
    since_.level.assign(bins, 0.0f);
    for (auto& p : past_) p.level.assign(bins, 0.0f);
}

void Listener::setRate(double rate) noexcept {
    const auto samples = [&](double seconds) { return static_cast<std::size_t>(std::lround(rate * seconds)); };
    rate_ = rate;
    step_ = samples(0.005);
    shortWin_ = samples(0.030);
    least_ = samples(0.080);
    longWin_ = samples(0.340);
    reset();
}

void Listener::reset() noexcept {
    next_ = frames_ = 0;
    lastStrike_ = 0;
    lastRise_ = 0.0;
    trying_ = false;
    trial_ = {};
    note_ = {};
    living_ = false;
    life_ = {};
    silent_ = 0;
    meter_.end();
    struck_ = 0;
    for (auto& p : past_) p.end = 0;
    hops_ = 0;
}

// Energy of one short frame in eight bands.
void Listener::frame(const Ring& ring, std::uint64_t start) noexcept {
    std::fill(taper_.begin(), taper_.begin() + 1024, 0.0f);
    for (std::size_t i = 0; i < shortWin_; ++i)
        taper_[i] = static_cast<float>(ring[(start + i) & (ringSize - 1)] * (0.5 - 0.5 * std::cos(tau * i / (shortWin_ - 1.0))));
    quick_.magnitudes(taper_.data(), quickOut_.data());
    const double wide = rate_ / 1024.0;
    Levels e{};
    std::size_t b = 0;
    for (std::size_t k = 1; k < quickOut_.size(); ++k) {
        while (b + 1 < bands && k * wide > bandEdgesHz[b + 1]) ++b;
        e[b] += static_cast<double>(quickOut_[k]) * quickOut_[k];
    }
    level_[frames_ % history] = e;
}

// How much all bands rose together against 30 to 70 ms earlier.
double Listener::rise(std::uint64_t i) const noexcept {
    if (i < 14) return 0.0;
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(i + 1, history - 40));
    double sum = 0.0;
    for (std::size_t b = 0; b < bands; ++b) {
        double top = 0.0;
        std::array<double, history> v;
        for (std::size_t k = 0; k < n; ++k) { v[k] = level_[(i - k) % history][b]; top = std::max(top, v[k]); }
        const std::size_t q = n / 20;
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(q), v.begin() + static_cast<std::ptrdiff_t>(n));
        const double floor = top * 1e-4 + v[q] * 2.0 + 1e-14;
        double past = 0.0;
        for (std::uint64_t d : {6u, 8u, 10u, 12u, 14u}) past = std::max(past, level_[(i - d) % history][b]);
        sum += std::max(0.0, std::log((level_[i % history][b] + floor) / (past + floor)));
    }
    return sum / bands;
}

void Listener::watch(const Ring& ring, std::uint64_t end) noexcept {
    while (next_ + shortWin_ <= end) {
        frame(ring, next_);
        rise_[frames_ % history] = rise(frames_);
        ++frames_;
        next_ += step_;
        // The top of a rise, known as soon as three later frames are lower. A
        // higher one soon after takes its place. Of the very first moments
        // nobody knows what was there before.
        if (frames_ < 18 + longWin_ / step_) continue;
        const std::uint64_t i = frames_ - 4;
        const double d = rise_[i % history];
        if (d <= strikeRise) continue;
        bool top = true;
        for (std::uint64_t k = i - 14; k < frames_ && top; ++k) top = rise_[k % history] <= d;
        if (!top) continue;
        const std::uint64_t at = next_ - 6 * step_ + shortWin_ / 2;
        // A weaker rise right after a strike is that strike settling.
        if (at < lastStrike_ + 40 * step_ && d < 0.5 * lastRise_) continue;
        waiting_ = at + 2 * step_ + 2 * longWin_;
        // With nothing shown yet, a weak rise is the same sound still coming.
        if (trying_ && !living_ && d <= pluckRise) {
            lastRise_ = std::max(lastRise_, d);
            continue;
        }
        lastStrike_ = at;
        lastRise_ = d;
        trying_ = true;
    }
}

void Listener::look(const Ring& ring, std::uint64_t start, std::size_t length, Magnitudes& out) noexcept {
    std::vector<float>& window = length > longWin_ ? longWindow_ : window_;
    if (window.size() != length) {
        window.resize(length);
        for (std::size_t i = 0; i < length; ++i)
            window[i] = static_cast<float>((2.0 - 2.0 * std::cos(tau * i / (length - 1.0))) / static_cast<double>(length));
    }
    double mean = 0.0;
    for (std::size_t i = 0; i < length; ++i) mean += ring[(start + i) & (ringSize - 1)];
    mean /= static_cast<double>(length);
    std::fill(taper_.begin(), taper_.end(), 0.0f);
    for (std::size_t i = 0; i < length; ++i) taper_[i] = (ring[(start + i) & (ringSize - 1)] - static_cast<float>(mean)) * window[i];
    fft_.magnitudes(taper_.data(), out.data());
}

// Two views of the present: the last third of a second, and only what came
// after the last strike.
void Listener::present(const Ring& ring, std::uint64_t end) noexcept {
    const auto view = [&](View& v, std::size_t length) {
        v.length = length;
        look(ring, end - length, length, v.level);
        noiseOf(v.level, bin(), v.noise);
    };
    view(now_, static_cast<std::size_t>(std::min<std::uint64_t>(longWin_, end)));
    const std::uint64_t from = lastStrike_ + 2 * step_;
    const bool young = lastStrike_ && end >= from + least_ && end < from + longWin_;
    if (young) view(since_, static_cast<std::size_t>(end - from));
    newest_ = young ? &since_ : &now_;
}

void Listener::compare(Lines& x, const View& now, const Magnitudes& before) noexcept {
    x.find(now.level, now.noise, before, bin(), seconds(now.length), upper());
}

std::size_t Listener::Case::best() const noexcept {
    std::size_t b = 0;
    for (std::size_t i = 1; i < most; ++i) if (belief(i) > belief(b)) b = i;
    return b;
}

double Listener::Case::sure(std::size_t i, double often, double nothing) const noexcept {
    double all = nothing;
    for (std::size_t j = 0; j < most; ++j) all += std::exp(often * belief(j));
    return std::exp(often * belief(i)) / all;
}

// Ask how well every note in question explains these lines.
void Listener::consider(Case& c, const Lines& x, double weight) noexcept {
    if (x.count == 0 || weight <= 0.0) return;
    const double before = c.weight;
    c.weight += weight;
    c.heaviest = std::max(c.heaviest, weight);
    for (auto& d : c.idea) {
        if (d.hz <= 0.0) continue;
        double hz = d.hz, stiff = d.stiff;
        Yardstick::settle(x, hz, stiff);
        if (std::abs(cents(hz, d.hz)) < sameIdea) { d.hz = hz; d.stiff = stiff; }
        d.sum += weight * std::max(-9.0, Yardstick::belief(x, d.hz, d.stiff));
    }
    // Two ideas that have settled on one note are one idea.
    for (std::size_t i = 0; i < Case::most; ++i)
        for (std::size_t j = 0; j < i; ++j)
            if (c.idea[i].hz > 0.0 && c.idea[j].hz > 0.0 && std::abs(cents(c.idea[i].hz, c.idea[j].hz)) < sameIdea) {
                if (c.idea[i].sum > c.idea[j].sum) c.idea[j] = c.idea[i];
                c.idea[i] = {};
            }
    // A new idea takes a free place or that of a worse one.
    std::array<Yardstick::Note, 16> found;
    const std::size_t n = Yardstick::propose(x, found);
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t at = 0;
        bool known = false;
        for (std::size_t j = 0; j < Case::most; ++j) {
            known = known || (c.idea[j].hz > 0.0 && std::abs(cents(c.idea[j].hz, found[i].hz)) < sameIdea);
            if (c.belief(j) < c.belief(at)) at = j;
        }
        const double sum = unheard * before + weight * found[i].belief;
        if (!known && sum > c.weight * c.belief(at)) c.idea[at] = {found[i].hz, found[i].stiff, sum};
    }
}

// Which harmonic of the shown note lies here: 1 for the note itself, 0 for none.
double Listener::harmonic(double hz) const noexcept {
    if (!living_) return 0.0;
    const double place = Yardstick::placeOf(note_.hz, hz, note_.stiff), n = std::round(place);
    return n >= 1.0 && std::abs(place - n) < onHarmonic && std::abs(cents(place, n)) < sameNote ? n : 0.0;
}

// Is the shown note still there? All its harmonics are heard together, over a
// long time once it is old enough, against the noise and the room at their places.
bool Listener::remains(const Ring& ring, std::uint64_t end) noexcept {
    const std::size_t length = static_cast<std::size_t>(std::clamp<std::uint64_t>(end - note_.since, longWin_, std::min(2 * longWin_, fftSize - 2)));
    look(ring, end - length, length, long_);
    const double shrink = static_cast<double>(longWin_) / static_cast<double>(length);
    double sum = 0.0, n = 0.0;
    for (int k = 1; k <= 12; ++k) {
        const double hz = k * note_.hz * std::sqrt(1.0 + note_.stiff * k * k);
        const auto j = static_cast<std::size_t>(hz / bin() + 0.5);
        if (hz >= upper() || j + 1 >= bins) break;
        // The mean power of noise is 1.44 times that of its middle value. Of
        // noise alone the logarithm is 0.60 on average, give or take 0.42.
        const double noise = 1.44 * shrink * now_.noise[j] * now_.noise[j], room = 1.6 * room_[j] * room_[j];
        const double told = std::log1p(static_cast<double>(long_[j]) * long_[j] / (std::max(noise, room) + 1e-18)) - 0.60;
        // Where the room is louder than the noise, silence tells nothing.
        if (told < 0.0 && room > noise) continue;
        sum += told;
        n += 1.0;
    }
    return sum > 0.5 * std::sqrt(n);
}

// The room is what was quietest at each place in the three seconds before a
// note. The same note struck again keeps the room it began in.
void Listener::adopt(const Case& c, std::size_t i, const Magnitudes& before, bool plucked) noexcept {
    const Idea& d = c.idea[i];
    if (living_ && std::abs(cents(d.hz, note_.hz)) <= sameNote) {
        plucked = plucked || note_.plucked;
    } else {
        room_ = before;
        for (const auto& p : past_)
            if (p.end && p.end <= c.at && p.end + static_cast<std::uint64_t>(3.0 * rate_) > c.at)
                for (std::size_t k = 0; k < bins; ++k) room_[k] = std::min(room_[k], p.level[k]);
    }
    life_ = c;
    living_ = true;
    silent_ = 0;
    base_ = before;
    mine_ = i;
    note_ = {d.hz, d.stiff, c.at, plucked};
}

// The present counts by how loud it is and how much of it there is.
double Listener::weigh(const Lines& x, const View& now) const noexcept {
    double power = 0.0;
    for (std::size_t i = 0; i < x.count; ++i) power += x.size[i] * x.size[i];
    const double part = static_cast<double>(now.length) / static_cast<double>(longWin_);
    return std::sqrt(power) * part * part;
}

// What was there before the last strike, seen just as long. A string that was
// struck again is no old sound, though it may be no louder than before.
void Listener::earlier(const Ring& ring, std::size_t length, Magnitudes& out) noexcept {
    const std::uint64_t until = lastStrike_ - step_;
    if (next_ + shortWin_ > until - length + ringSize) return;  // too long ago: it stays as last seen
    look(ring, until - length, length, out);
    if (trial_.at != lastStrike_) {
        trial_ = {};
        trial_.at = lastStrike_;
        struckOn_ = note_;
        noiseOf(out, bin(), noise_);
        wentOn_ = meter_.wentOn(ring, until, until + 3 * step_, least_, rate_, upper(), noise_, bin(), note_.plucked ? usual : unusual);
    }
    const auto wide = std::lround(2.0 * rate_ / (static_cast<double>(length) * bin()));
    for (int k = 1; k <= static_cast<int>(PitchMeter::most); ++k) {
        const auto at = std::lround(k * struckOn_.hz * std::sqrt(1.0 + struckOn_.stiff * k * k) / bin());
        for (auto j = std::max(0L, at - wide); j <= at + wide && j < static_cast<long>(bins); ++j) out[static_cast<std::size_t>(j)] *= static_cast<float>(wentOn_);
    }
}

// A strike: which note does everything new since then speak for?
void Listener::answer(const Ring& ring, std::uint64_t end, bool loud) noexcept {
    const std::uint64_t from = lastStrike_ + 2 * step_;
    if (!trying_ || end < from + least_) return;
    if (end > waiting_) { trying_ = false; return; }
    earlier(ring, newest_->length, before_);
    compare(lines_, *newest_, before_);
    Case& c = trial_;
    consider(c, lines_, weigh(lines_, *newest_));

    // The longer the new sound keeps speaking for a note, the surer. As the
    // looks overlap, they count like the square root of their number. What lasts
    // after a pluck out of silence is less and less likely nothing.
    const std::size_t b = c.best();
    const double hz = c.idea[b].hz;
    if (!loud || c.weight <= 0.0) return;
    const double often = std::sqrt(c.weight / c.heaviest);
    const bool pluck = lastRise_ > pluckRise;
    if (c.sure(b, often, pluck && !living_ ? std::exp(1.0 - often) : 1.0) <= sureToShow) return;
    // Without a pluck, a harmonic of the shown note is that note swelling,
    // unless nothing else of it is left.
    if (!pluck && harmonic(hz) >= 2.0 && meter_.left(hz) >= fallenSilent) return;
    adopt(c, b, before_, pluck);
    trying_ = false;
}

// The shown note: everything heard since it began keeps counting.
void Listener::live(const Ring& ring, std::uint64_t end) noexcept {
    if (!living_) return;
    // While it is young, only what came after its beginning.
    const bool young = newest_ == &since_ && life_.at == lastStrike_;
    const View& now = young ? since_ : now_;
    if (young) earlier(ring, now.length, base_);
    compare(lines_, now, base_);
    consider(life_, lines_, weigh(lines_, now));

    std::size_t mine = Case::most;
    for (std::size_t i = 0; i < Case::most; ++i)
        if (life_.idea[i].hz > 0.0 && std::abs(cents(life_.idea[i].hz, note_.hz)) < sameIdea) mine = i;
    const std::size_t b = life_.best();
    if (mine == Case::most) {  // crowded out by others: it is still the one shown
        mine = 0;
        for (std::size_t i = 1; i < Case::most; ++i) if (life_.belief(i) < life_.belief(mine)) mine = i;
        life_.idea[mine] = {note_.hz, note_.stiff, life_.belief(mine) * life_.weight};
    }
    if (b != mine && life_.belief(b) > life_.belief(mine) + 1.0 && life_.sure(b) > sureToCorrect) mine = b;
    mine_ = mine;
    note_.hz = life_.idea[mine].hz;
    note_.stiff = life_.idea[mine].stiff;

    compare(heard_, now_, room_);
    silent_ = remains(ring, end) ? 0 : silent_ + 1;
    if (silent_ >= patience) {
        living_ = false;
        note_ = {};
    }
}

// What comes without a strike: sound that was not there in the last second.
void Listener::creep(std::uint64_t end, bool loud, bool strict) noexcept {
    if (trying_ || (living_ ? end <= life_.at + 2 * longWin_ : strict)) return;
    std::fill(was_.begin(), was_.end(), 0.0f);
    bool known = false;
    for (const auto& p : past_) {
        if (!p.end || p.end + now_.length > end || p.end + static_cast<std::uint64_t>(1.3 * rate_) <= end) continue;
        known = true;
        for (std::size_t k = 0; k < bins; ++k) was_[k] = std::max(was_[k], p.level[k]);
        // A string being tuned takes its harmonics along: they are no news.
        const double moved = living_ && p.hz > 0.0 ? p.hz / note_.hz : 1.0;
        if (std::abs(moved - 1.0) > 0.0005 && std::abs(moved - 1.0) < 0.1)
            for (std::size_t k = 0; k < bins; ++k) was_[k] = std::max(was_[k], p.level[std::min(bins - 1, static_cast<std::size_t>(k * moved + 0.5))]);
    }
    // With nothing known of the past, a hum of the room is as new as a note.
    // Only an instrument close by is tone and nearly nothing else.
    compare(fresh_, now_, was_);
    if (fresh_.share <= 0.3 || (!known && fresh_.tonal <= onlyTone)) return;
    Case c;
    c.at = end - now_.length;
    consider(c, fresh_, 1.0);
    const std::size_t b = c.best();
    const double hz = c.idea[b].hz;
    if (!loud || c.weight <= 0.0 || c.sure(b) <= sureWithout) return;
    // Without a strike it is another note only if the shown one has fallen silent.
    if (living_ && (harmonic(hz) == 1.0 || meter_.left(hz) >= fallenSilent)) return;
    adopt(c, b, was_, false);
}

// The pitch of the shown note, measured closely. What is known of the note
// moves with it.
void Listener::follow(const Ring& ring, std::uint64_t end) noexcept {
    if (!living_) { meter_.end(); return; }
    const auto begin = [&] { meter_.begin(note_.hz, note_.stiff, std::max(note_.since, lastStrike_)); };
    const auto measure = [&] { meter_.measure(ring, end, rate_, upper(), heard_.hidden, bin(), static_cast<double>(longWin_)); };
    if (!meter_.running() || std::abs(cents(note_.hz, meter_.hz())) > sameNote) begin();
    else if (struck_ != lastStrike_) meter_.again(lastStrike_, lastRise_ > pluckRise);
    struck_ = lastStrike_;
    measure();
    // The meter hears only what lies close to where it looks.
    if (meter_.rather(ring, end, rate_, upper(), note_.hz)) { begin(); measure(); }
    note_.hz = life_.idea[mine_].hz = meter_.hz();
}

void Listener::hear(const Ring& ring, std::uint64_t end, double rate, bool loud, bool strict) noexcept {
    if (rate != rate_) setRate(rate);
    // Not fed for a while, as in another mode: start afresh.
    if (end < next_ || end - next_ > static_cast<std::uint64_t>(rate * 0.15)) {
        reset();
        next_ = end;
    }
    // From now on nothing begins by itself, and what did has to go.
    if (strict && !strict_ && !note_.plucked) {
        living_ = false;
        note_ = {};
    }
    strict_ = strict;
    watch(ring, end);
    if (end < longWin_ / 2) return;
    present(ring, end);
    answer(ring, end, loud);
    live(ring, end);
    creep(end, loud, strict);
    follow(ring, end);
    if (++hops_ % 3) return;
    Past& p = past_[hops_ / 3 % past_.size()];
    p.end = end;
    p.hz = note_.hz;
    p.level = now_.level;
}

}  // namespace model110::detail
