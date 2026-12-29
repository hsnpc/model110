#include "poly/chorus.hpp"

namespace model110::detail {

namespace {
#include "poly/chorus_weights.inc"

constexpr double widest = 120.0;        // cents a string may lie beside its target, and never beyond half way to the next one
constexpr double twins = 15.0;          // cents: targets closer than this cannot be told apart
constexpr double beyond = 8.0;          // cents a pitch may wander out of that range before it is given up
constexpr double sameIdea = 16.0;       // cents
constexpr double stroke = 0.120;        // seconds in which the strings of one stroke follow one another

// One look. All in log odds.
constexpr double trusted_ = 0.35, atMost = 2.0;     // how much of what was known counts beside what is heard, and its limit
constexpr double unheard = -3.0;                    // belief in what nobody has thought of
constexpr double worthNoting = -2.0;                // from here on a new pitch is followed
constexpr double hopeless = -4.5;                   // below it an idea is dropped

// All looks together.
constexpr double sureToShow = 2.0, sureToHide = -0.25;    // log odds that it sounds now
constexpr double better = 1.0;                      // so much surer another pitch must be to take the place of the shown one
constexpr double sureOfPitch = 1.5;                 // log odds that the pitch is right within ten cents

double decibels(double size) noexcept { return 20.0 * std::log10(size + 1e-9); }
double chance(double logOdds) noexcept { return 1.0 / (1.0 + std::exp(-logOdds)); }
Evidence::String asString(const Note& n) noexcept { return {n.hz, n.stiff, std::max(5e-5 * std::pow(std::max(1.0, n.hz / 260.0), 1.7), 0.5 * n.stiff)}; }
}

Chorus::Chorus() : taper_(fftSize), now_(bins), noise_(bins), before_(bins), room_(bins), lately_(bins) {
    for (auto& p : past_) p.level.assign(bins, 0.0f);
}

// Strings with nearly the same target are one voice. What sounds stays, if it fits.
void Chorus::strings(const double* targets, std::size_t count) noexcept {
    const std::array<Voice, most> old = voices_;
    const std::size_t had = count_;
    voices_ = {};
    heard_ = {};
    count_ = 0;
    strings_ = std::min(count, most);
    std::array<double, most> t{};
    std::copy(targets, targets + strings_, t.begin());
    std::sort(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(strings_));
    for (std::size_t i = 0; i < strings_; ++i)
        if (!count_ || std::abs(cents(voices_[count_ - 1].target, t[i])) >= twins) voices_[count_++].target = t[i];
    for (std::size_t i = 0; i < strings_; ++i) {
        std::size_t v = 0;
        while (v + 1 < count_ && std::abs(cents(voices_[v].target, targets[i])) >= twins) ++v;
        voiceOf_[i] = v;
    }
    for (std::size_t i = 0; i < count_; ++i) {
        Voice& v = voices_[i];
        v.low = v.target * std::exp2(-widest / 1200.0);
        v.high = v.target * std::exp2(widest / 1200.0);
        if (i > 0) v.low = std::max(v.low, std::sqrt(v.target * voices_[i - 1].target));
        if (i + 1 < count_) v.high = std::min(v.high, std::sqrt(v.target * voices_[i + 1].target));
        double near = widest;
        for (std::size_t o = 0; o < had; ++o)
            if (const double d = std::abs(cents(old[o].target, v.target)); d < near) { near = d; v.idea = old[o].idea; v.shown = old[o].shown; }
    }
}

void Chorus::reset() noexcept {
    for (Voice& v : voices_) { v.idea = {}; v.shown = -1; }
    heard_ = {};
    strikes_.reset();
    lastStrike_ = answered_ = first_ = 0;
    lastRise_ = 0.0;
    for (auto& p : past_) p.end = 0;
    std::fill(room_.begin(), room_.end(), 0.0f);
    hops_ = 0;
}

bool Chorus::any() const noexcept {
    return std::any_of(voices_.begin(), voices_.begin() + static_cast<std::ptrdiff_t>(count_), [](const Voice& v) { return v.shown >= 0; });
}

void Chorus::setRate(double rate) noexcept {
    rate_ = rate;
    least_ = static_cast<std::size_t>(std::lround(rate * 0.080));
    longWin_ = static_cast<std::size_t>(std::lround(rate * 0.340));
    brief_ = static_cast<std::size_t>(std::lround(rate * 0.150));
    strikes_.setRate(rate);
    reset();
}

// The spectrum of a stretch of sound, a steady tone reading the same whatever the length.
void Chorus::look(const Ring& ring, std::uint64_t start, std::size_t length, std::vector<float>& window, Magnitudes& out) noexcept {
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

// A stretch of sound that ends now, against the room and against an equal
// stretch before the last strike.
void Chorus::view(const Ring& ring, std::size_t length) noexcept {
    std::vector<float>& window = length == longWin_ ? longWindow_ : window_;
    look(ring, end_ - length, length, window, now_);
    noiseOf(now_, bin(), noise_);
    const std::uint64_t until = lastStrike_ - std::min<std::uint64_t>(lastStrike_, strikes_.step());
    if (!lastStrike_) std::fill(before_.begin(), before_.end(), 0.0f);
    else if (until > length && strikes_.heard() <= until - length + ringSize) look(ring, until - length, length, window, before_);  // else too long ago: it stays as last seen
    const double seconds = static_cast<double>(length) / rate_;
    score_.find(now_, noise_, room_, before_, bin(), seconds, upper());
    score_.fill = std::min(1.0, static_cast<double>(end_ - std::min(end_, lastStrike_)) / static_cast<double>(length));
    evidence_.listen(now_, noise_, room_, bin(), seconds);
}

// The ideas there are, where their lines lie now, and new ones.
void Chorus::offer(const Voice& v, Offer& o) noexcept {
    o.count = o.best = 0;
    o.in = false;
    const auto add = [&](const Note& n, int idea, double known) {
        o.one[o.count] = {};
        o.one[o.count].note = n;
        o.one[o.count].idea = idea;
        o.one[o.count++].prior = std::clamp(trusted_ * known, -atMost, atMost);
    };
    for (std::size_t i = 0; i < ideas; ++i) {
        const Idea& d = v.idea[i];
        if (!d.alive) continue;
        Note n = d.note;
        Ear::claim(score_, n);
        if (std::abs(cents(n.hz, d.note.hz)) > sameIdea || n.own <= 0.0) { n = d.note; n.line.fill(-1); n.own = 0.0; }
        add(n, static_cast<int>(i), d.belief);
    }
    std::array<Note, Ear::choices> found;
    const std::size_t c = Ear::propose(score_, v.target, v.low, v.high, found);
    for (std::size_t i = 0; i < c; ++i) {
        bool known = false;
        for (std::size_t j = 0; j < o.count && !known; ++j) known = std::abs(cents(o.one[j].note.hz, found[i].hz)) < sameIdea;
        if (!known && o.count < Offer::most) add(found[i], -1, unheard);
    }
}

std::size_t Chorus::others(std::size_t v, Ear::Others& with) const noexcept {
    std::size_t c = 0;
    for (std::size_t o = 0; o < count_; ++o) if (o != v && offers_[o].in) with[c++] = &offers_[o].one[offers_[o].best].note;
    return c;
}

// How believable the best offer for a voice is beside what the others are taken for.
double Chorus::ask(std::size_t v, double& without) noexcept {
    Ear::Others with{};
    const std::size_t c = others(v, with);
    std::array<Evidence::String, Evidence::strings> set{};
    std::array<Evidence::Reading, Evidence::strings> read{};
    for (std::size_t o = 0; o < c; ++o) set[o] = asString(*with[o]);
    if (without < -1e8) without = evidence_.of(set.data(), c);
    const auto weigh = [&](const Note& n) { set[c] = asString(n); return evidence_.of(set.data(), c + 1, read.data()) - without; };
    Offer& o = offers_[v];
    double top = -99.0;
    for (std::size_t i = 0; i < o.count; ++i) {
        Offer::One& a = o.one[i];
        if (a.note.own > 0.0) {
            Ear::describe(score_, a.note, with, c, a.in);
            // How much better the sound is explained with it than without. A pitch
            // that is known need not have moved to the line that is nearest now.
            double more = weigh(a.note);
            a.read = read[c];
            if (a.idea >= 0) if (const Note& old = voices_[v].idea[static_cast<std::size_t>(a.idea)].note; std::abs(cents(a.note.hz, old.hz)) > 2.0)
                if (const double same = weigh(old); same >= more) { more = same; a.read = read[c]; a.read.cents += cents(old.hz, a.note.hz); }
            float* const told = a.in.data() + Ear::evidence;
            told[0] = static_cast<float>(std::clamp((more + 15.0) / 50.0, 0.0, 1.25));
            told[1] = static_cast<float>(chance(more / 3.0));
            told[2] = static_cast<float>(std::min(1.25, a.read.lines / 16.0));
            told[3] = static_cast<float>(std::min(1.0, std::abs(a.read.cents) / 20.0));
            a.look = std::clamp(Ear::belief(a.in), -7.0, 7.0);
            a.stay = Ear::remains(score_, a.note, a.in, now_, noise_);
        } else {
            a.look = -7.0;
            a.stay = -1.0;
        }
        if (a.look + a.prior > top) { top = a.look + a.prior; o.best = i; }
    }
    return top;
}

// One look: what is the most believable set of strings?
void Chorus::judge(bool young) noexcept {
    for (std::size_t v = 0; v < count_; ++v) offer(voices_[v], offers_[v]);
    for (std::size_t round = 0; round < count_; ++round) {
        std::size_t best = count_;
        double most_ = 0.0, without = -1e9;     // the evidence of the accepted ones alone: the same for all that are asked now
        for (std::size_t v = 0; v < count_; ++v) {
            if (offers_[v].in) continue;
            if (const double s = ask(v, without); s > most_) { most_ = s; best = v; }
        }
        if (best == count_) break;
        offers_[best].in = true;
    }
    for (int pass = 0; pass < 2; ++pass) for (std::size_t v = 0; v < count_; ++v) { double without = -1e9; offers_[v].in = ask(v, without) > 0.0; }

    // A new stroke may have changed everything: what was heard before counts less.
    if (lastStrike_ != answered_) for (Voice& v : voices_) for (Idea& d : v.idea) d.weight *= 0.5;
    answered_ = lastStrike_;
    for (std::size_t v = 0; v < count_; ++v) remember(voices_[v], offers_[v], young);
}

// How high an idea is: the readings of all looks, followed the quicker, the surer
// they are and the longer they pull one way. A single leap is hardly believed.
double Chorus::follow(Idea& d, double from, double to, double unsure) noexcept {
    const double off = from > 0.0 ? cents(to, from) : 1e9, me = unsure * unsure;
    if (std::abs(off) >= 2.0 * sameIdea) {
        d.drift = me;
        d.lean = 0.0;
        return to;
    }
    d.lean += 0.4 * (off - d.lean);
    d.drift += 0.21 * 0.21 + std::clamp(d.lean * d.lean - 0.8 * me - d.drift, 0.0, 16.0);
    const double gain = d.drift / (d.drift + 2.0 * me + 0.3 * off * off);
    d.drift *= 1.0 - gain;
    d.lean *= 1.0 - gain;
    return from * std::exp2(gain * off / 1200.0);
}

// What this look says is added to what was known of each idea.
void Chorus::remember(Voice& v, const Offer& o, bool young) noexcept {
    const double part = score_.seconds / 0.34;
    for (std::size_t i = 0; i < o.count; ++i) {
        const Offer::One& a = o.one[i];
        int at = a.idea;
        if (at < 0) {           // a new idea takes a free place or that of a worse one
            if (a.look < worthNoting) continue;
            const auto idea = [&](int j) -> const Idea& { return v.idea[static_cast<std::size_t>(j)]; };
            for (int j = 0; j < static_cast<int>(ideas); ++j)
                if (j != v.shown && (at < 0 || !idea(j).alive || (idea(at).alive && idea(j).belief < idea(at).belief))) at = j;
            if (idea(at).alive && idea(at).belief > a.look - 1.0) continue;
            v.idea[static_cast<std::size_t>(at)] = {};
            v.idea[static_cast<std::size_t>(at)].alive = true;
            v.idea[static_cast<std::size_t>(at)].belief = unheard;
            v.idea[static_cast<std::size_t>(at)].weight = 0.6;
        }
        Idea& d = v.idea[static_cast<std::size_t>(at)];
        // A look in which a knock hides a string that was seen until then tells nothing of it.
        if (end_ < lastStrike_ + 3 * longWin_ / 2 && a.idea >= 0 && d.lately > 0.0 && a.note.own <= 0.0 && Ear::hidden(score_, d.note, d.loud)) continue;
        Note n = a.note;
        if (n.own > 0.0) {
            if (std::abs(a.read.cents) < 25.0) n.hz *= std::exp2(a.read.cents / 1200.0);
            d.unsure = std::max(0.5, a.read.unsure);
            d.jump += 0.15 * (std::min(30.0, d.note.hz > 0.0 ? std::abs(cents(n.hz, d.note.hz)) : 30.0) - d.jump);
            n.hz = follow(d, d.note.hz, n.hz, d.unsure);
            d.note = n;
            d.level = std::max(0.995 * d.level, n.own);
        }
        const double w = part * part * std::max(1e-3, n.own / std::max(d.level, 1e-12));
        d.weight = 0.97 * d.weight + w;
        d.belief += w / d.weight * (a.look - d.belief);
        d.fresh = std::max(0.98 * d.fresh, n.own > 0.0 ? n.news : 0.0);
        (young ? d.earYoung : d.ear) = a.look;
        if (young) continue;
        const double loud = std::max(decibels(d.level) - 95.0, decibels(n.own));     // without any line of its own far below its best
        d.share = 20.0 * std::log10((n.own + 1e-9) / (score_.top + 1e-9));
        d.stay = a.stay;
        double was = 0.0, is = 0.0;
        for (const int i : n.line) if (i >= 0) {
            const double size = score_.size[static_cast<std::size_t>(i)];
            const auto at = static_cast<std::size_t>(score_.hz[static_cast<std::size_t>(i)] / score_.bin + 0.5);
            was += size;
            is += std::min(2.0 * size, static_cast<double>(std::max({lately_[at - 1], lately_[at], lately_[at + 1]})));
        }
        d.lately = was > 0.0 ? is / was : 0.0;
        d.loud += 0.25 * (loud - d.loud);
        if (d.age == 0) d.loud = loud;
    }
    // One that has left the range of its target is no idea of this string any more.
    for (Idea& d : v.idea) if (d.alive && (cents(d.note.hz, v.low) < -beyond || cents(d.note.hz, v.high) > beyond)) d.alive = false;
    // Two ideas that have come to the same place are one.
    for (std::size_t i = 0; i < ideas; ++i)
        for (std::size_t j = 0; j < i; ++j) {
            Idea &a = v.idea[i], &b = v.idea[j];
            if (!a.alive || !b.alive || std::abs(cents(a.note.hz, b.note.hz)) >= 0.6 * sameIdea) continue;
            const bool keep = v.shown == static_cast<int>(i) || (v.shown != static_cast<int>(j) && a.belief > b.belief);
            (keep ? b : a).alive = false;
        }
    for (std::size_t i = 0; i < ideas; ++i) if (v.idea[i].belief < hopeless && v.shown != static_cast<int>(i)) v.idea[i].alive = false;
}

// What all looks so far say together: does it sound now, and can its pitch be trusted?
void Chorus::settle(bool loud) noexcept {
    const std::uint64_t from = lastStrike_ + 2 * strikes_.step();
    const bool young = lastStrike_ && end_ >= from + least_ && end_ < from + longWin_;
    const double since = lastStrike_ ? static_cast<double>(end_ - std::min(end_, lastStrike_)) / rate_ : 9.0;
    const double part = young ? (since - 0.01) / 0.34 : 1.0;
    for (std::size_t v = 0; v < count_; ++v) {
        Voice& u = voices_[v];
        for (Idea& d : u.idea) {
            if (!d.alive) continue;
            if (!young) d.earYoung = d.ear;
            const double now = part * d.earYoung + (1.0 - part) * d.ear;
            if (d.age++ == 0) d.quick = d.slow = now;
            d.quick += 0.2 * (now - d.quick);
            d.slow += 0.045 * (now - d.slow);
            d.best = std::max(d.best + 0.01 * (d.slow - d.best), d.quick);      // what was heard some seconds ago is slowly forgotten
            double rival = -9.0;
            for (const Idea& o : u.idea) if (&o != &d && o.alive) rival = std::max(rival, o.quick);
            const std::array<double, 14> all{
                d.earYoung / 7.0, d.slow / 7.0, d.best / 7.0, d.belief / 7.0, std::clamp((d.loud - decibels(d.level)) / 40.0, -1.5, 0.5),
                std::min(1.0, since), std::min(1.5875, std::log2(1.0 + d.age) / 6.0), d.fresh, std::clamp(d.share / 40.0, -1.5, 0.0),
                d.stay / (3.0 + std::abs(d.stay)), rival / 7.0, d.unsure / 4.0, d.jump / 10.0, 0.5 * d.lately};
            for (std::size_t i = 0; i < all.size(); ++i) d.past[i] = static_cast<float>(all[i]);
            d.sure = later(d.past);
        }
        const auto idea = [&](int i) -> const Idea& { return u.idea[static_cast<std::size_t>(i)]; };
        int best = -1;
        for (int i = 0; i < static_cast<int>(ideas); ++i) if (idea(i).alive && (best < 0 || idea(i).sure > idea(best).sure)) best = i;
        if (u.shown >= 0 && !idea(u.shown).alive) u.shown = -1;
        if (u.shown < 0) { if (best >= 0 && idea(best).sure > sureToShow && loud) u.shown = best; }
        else if (best != u.shown && idea(best).sure > std::max(sureToShow, idea(u.shown).sure + better)) u.shown = best;
        else if (idea(u.shown).sure < sureToHide) u.shown = -1;
    }
    for (std::size_t s = 0; s < strings_; ++s) {
        const Voice& u = voices_[voiceOf_[s]];
        heard_[s] = {};
        if (u.shown < 0) continue;
        const Idea& d = u.idea[static_cast<std::size_t>(u.shown)];
        heard_[s].hz = trusted(d.past) > sureOfPitch ? d.note.hz : -1.0;
        heard_[s].sure = chance(d.sure);
        for (std::size_t o = 0; o < strings_; ++o) heard_[s].ambiguous = heard_[s].ambiguous || (o != s && voiceOf_[o] == voiceOf_[s]);
    }
}

void Chorus::hear(const Ring& ring, std::uint64_t end, double rate, bool loud) noexcept {
    if (rate != rate_) setRate(rate);
    // Not fed for a while, as in another mode: start afresh.
    if (first_ && (end < end_ || end - end_ > static_cast<std::uint64_t>(rate * 0.15))) reset();
    if (!first_) {      // of what was before, the last moments are enough to know a strike by
        first_ = end;
        strikes_.reset(end - std::min<std::uint64_t>(end, 2 * longWin_));
    }
    end_ = end;
    std::uint64_t at = 0;
    for (double rise = 0.0; strikes_.next(ring, end, at, rise);) {
        // A weaker rise right after a strike is that strike settling.
        if (at < lastStrike_ + 40 * strikes_.step() && rise < 0.5 * lastRise_) continue;
        // Strings of one stroke come one after another: what was before the first one counts.
        if (at < lastStrike_ + static_cast<std::uint64_t>(std::lround(stroke * rate_))) { lastRise_ = std::max(lastRise_, rise); continue; }
        lastStrike_ = at;
        lastRise_ = rise;
    }
    const auto keep = [&]() -> Past& { Past& p = past_[hops_ / 3 % past_.size()]; p.end = end; return p; };
    if (end < longWin_ || (end < first_ + 2 * longWin_ && !lastStrike_)) {      // nothing is known yet of the room
        if (++hops_ % 3 == 0 && end >= longWin_) look(ring, end - longWin_, longWin_, longWindow_, keep().level);
        return;
    }
    const std::uint64_t from = lastStrike_ + 2 * strikes_.step();
    const bool young = lastStrike_ && end < from + longWin_;
    // The room: the quietest of the last three seconds, learned while nothing sounds.
    if (!any() && hops_ % 3 == 0) {
        bool first = true;
        for (const auto& p : past_) {
            if (!p.end || p.end + static_cast<std::uint64_t>(0.3 * rate_) >= (young ? lastStrike_ : end) || p.end + static_cast<std::uint64_t>(3.0 * rate_) <= end) continue;
            for (std::size_t k = 0; k < bins; ++k) room_[k] = first ? p.level[k] : std::min(room_[k], p.level[k]);
            first = false;
        }
    }
    // Two looks: while a stroke is young what came after it alone, and always the
    // last third of a second, in which what rang on is seen best.
    if (young && end >= from + least_) { view(ring, static_cast<std::size_t>(end - from)); judge(true); }
    view(ring, longWin_);
    look(ring, end - brief_, brief_, briefWindow_, lately_);
    judge(false);
    settle(loud);
    if (++hops_ % 3 == 0) keep().level = now_;
}

}  // namespace model110::detail
