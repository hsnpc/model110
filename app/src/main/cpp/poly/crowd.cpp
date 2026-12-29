#include "poly/crowd.hpp"

namespace model110::detail {

namespace {
#include "poly/crowd_weights.inc"

constexpr double lowest = 25.0, highest = 4400.0;       // hertz
constexpr double sameTone = 16.0;       // cents: the same tone as a moment ago
constexpr double oneTone = 40.0;        // cents: tones closer than this are one
constexpr double samePlace = 30.0, forgotten = 10.0;    // cents; seconds after which a place is worth half: by then it is struck again half as often
constexpr double stroke = 0.120;        // seconds in which the strings of one stroke follow one another
constexpr unsigned lineless = 3;        // looks without any line of its own after which a tone is over, whatever is remembered of it

// One look. All in log odds.
constexpr double written = 0.1;         // the part of the odds that are written down, beside those that were learned
constexpr double before = 0.35, atMost = 2.0;       // how much of what was known counts beside what is heard, and its limit
constexpr double unheard = -3.0;        // belief in what nobody has thought of
constexpr double familiar = 4.0;        // so much more where a tone was surely heard before
constexpr double worthNoting = -2.0;    // from here on a new pitch is followed
constexpr double worthAsking = -3.5;    // below it an offer is not asked again when the company has changed
constexpr double hopeless = -3.5;       // below it a tone is dropped
constexpr double likelier = 2.25;       // so much likelier a tone is where a string is expected, and less likely elsewhere

// All looks together.
constexpr double sureToShow = 1.5, sureToHide = -0.5;      // log odds that it sounds now
constexpr double better = 1.0;          // so much surer another tone must be to take the place of a shown one
constexpr double sureOfPitch = 1.5;     // log odds that the pitch is right within ten cents

double decibels(double size) noexcept { return 20.0 * std::log10(size + 1e-9); }
double chance(double logOdds) noexcept { return 1.0 / (1.0 + std::exp(-logOdds)); }
Evidence::String asString(const Note& n) noexcept { return {n.hz, n.stiff, std::max(5e-5 * std::pow(std::max(1.0, n.hz / 260.0), 1.7), 0.5 * n.stiff)}; }
}

// Everything gets the room it will ever need: nothing is allocated while listening.
Crowd::Crowd() : taper_(2 * fftSize), now_(bins), noise_(bins), before_(bins), room_(bins), lately_(bins), slow_(2 * bins) {
    for (auto& p : past_) p.level.assign(bins, 0.0f);
    for (auto* w : {&window_, &longWindow_, &briefWindow_, &slowWindow_}) w->reserve(2 * fftSize);
    static_assert(std::size(laterWeight1) == facts && std::size(trustedWeight1) == facts);
    tries_.reserve(Score::most * 2 * deepest);
    score_.find(now_, noise_, room_, before_, 1.0, 0.34, 4000.0);       // a first look, at silence
    evidence_.listen(now_, noise_, room_, 1.0, 0.34);
}

void Crowd::reset() noexcept {
    tones_ = {};
    places_ = {};
    learned_ = 0;
    shownCount_ = 0;
    strikes_.reset();
    lastStrike_ = answered_ = first_ = began_ = 0;
    lastRise_ = 0.0;
    for (auto& p : past_) p.end = 0;
    for (auto* m : {&room_, &before_}) std::fill(m->begin(), m->end(), 0.0f);
    hops_ = 0;
}

void Crowd::setRate(double rate) noexcept {
    rate_ = rate;
    least_ = static_cast<std::size_t>(std::lround(rate * 0.080));
    longWin_ = static_cast<std::size_t>(std::lround(rate * 0.340));
    brief_ = static_cast<std::size_t>(std::lround(rate * 0.150));
    slowWin_ = 2 * longWin_;
    strikes_.setRate(rate);
    reset();
}

void Crowd::expect(const std::array<Reach, maxPolyStrings>& strings, std::size_t count) noexcept {
    reach_ = strings;
    strings_ = count;
    for (Tone& d : tones_) d.string = expected(d.note.hz);
}

int Crowd::expected(double hz) const noexcept {
    for (std::size_t i = 0; i < strings_; ++i) if (hz >= reach_[i].from && hz <= reach_[i].to) return static_cast<int>(i);
    return -1;
}

// Whether more than every eighth clear line has become softer by 3 dB, or louder too.
// The lines of a hum stay as they are, those of strings and voices do not.
bool Crowd::changes(const Magnitudes& was, const Magnitudes& is, bool louder) const noexcept {
    const float top = *std::max_element(was.begin(), was.end());
    int lines = 0, changed = 0;
    for (std::size_t k = 8; k + 1 < bins; ++k) {
        if (!(was[k] > was[k - 1] && was[k] >= was[k + 1]) || was[k] < 10.0f * noise_[k] || was[k] < 0.004f * top) continue;
        const float now = std::max({is[k - 1], is[k], is[k + 1]});
        ++lines;
        changed += now < 0.7f * was[k] || (louder && 0.7f * now > was[k]);
    }
    return 8 * changed > lines;
}

// The room: the quietest of the last three seconds, learned while nothing is shown (in
// the first second even then) and only from what stays as loud as it is. Once something
// was played the last second alone will do as well: a player makes no longer pause. The
// rest is a tone nobody has heard yet: what was learned of it is dropped. The lines of a
// hum waver, more so beside a string: a line stays known, as loud as it once was, until
// it has become softer by 3 dB.
// until: what came later belongs to a stroke.
void Crowd::learnRoom(std::uint64_t until) noexcept {
    const Past* is = nullptr;           // the newest look
    for (const Past& p : past_) if (p.end && p.end < until && p.end + static_cast<std::uint64_t>(3.0 * rate_) > end_ && (!is || p.end > is->end)) is = &p;
    if (!is) return;
    noiseOf(is->level, bin(), noise_);
    for (const double seconds : {3.0, lastStrike_ ? 1.0 : 3.0}) {
        const auto lately = [&](const Past& p) { return p.end && p.end + static_cast<std::uint64_t>(0.28 * rate_) < until && p.end + static_cast<std::uint64_t>(seconds * rate_) > end_; };
        const Past* was = nullptr;      // the oldest one
        for (const Past& p : past_) if (lately(p) && (!was || p.end < was->end)) was = &p;
        if (!was) return;
        if (changes(was->level, is->level, true)) continue;
        const auto still = [&](std::size_t k) { return std::max({is->level[k - 1], is->level[k], is->level[k + 1]}) > 0.7f * room_[k]; };
        Magnitudes& quiet = lately_;            // free until the looks of this hop
        quiet = was->level;
        for (const Past& p : past_) if (lately(p)) for (std::size_t k = 0; k < bins; ++k) quiet[k] = std::min(quiet[k], p.level[k]);
        for (std::size_t k = 1; k + 1 < bins; ++k) if (quiet[k] > room_[k] || !still(k)) room_[k] = quiet[k];
        return;
    }
    if (changes(room_, is->level, false)) std::fill(room_.begin(), room_.end(), 0.0f);
}

// The spectrum of a stretch of sound, a steady tone reading the same whatever the length.
void Crowd::look(const Ring& ring, std::uint64_t start, std::size_t length, std::vector<float>& window, Magnitudes& out) noexcept {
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
    (out.size() == bins ? fft_ : slowFft_).magnitudes(taper_.data(), out.data());
}

// A stretch of sound that ends now, against the room and against an equal
// stretch before the last strike.
void Crowd::view(const Ring& ring, std::size_t length) noexcept {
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
    reader_.look(now_, before_, bin(), upper());
}

Crowd::Offer& Crowd::offer(const Note& n, int tone, double known) noexcept {
    Offer& o = offers_[offered_++];
    o = {};
    o.note = n;
    o.tone = tone;
    o.prior = std::clamp(before * known, -atMost, atMost);
    return o;
}

// The tones there are, where their lines lie now. One look begins with the
// company in which the last one of its kind has ended.
void Crowd::recall(Look which) noexcept {
    for (std::size_t i = 0; i < living; ++i) {
        const Tone& d = tones_[i];
        if (!d.alive) continue;
        Note n = d.note;
        Ear::claim(score_, n);
        if (std::abs(cents(n.hz, d.note.hz)) > sameTone || n.own <= 0.0) { n = d.note; n.line.fill(-1); n.own = 0.0; }
        offer(n, static_cast<int>(i), d.belief).accepted = n.own > 0.0 && d.in[static_cast<std::size_t>(which)];
    }
}

// New places: every line may be one of the first twelve harmonics of something. A
// string that was not heard in the last look comes before all others, and is looked for
// even when nothing else is.
void Crowd::search(bool everywhere) noexcept {
    std::array<bool, maxPolyStrings> dark{};
    std::fill_n(dark.begin(), strings_, true);
    for (const Tone& d : tones_) if (d.alive && d.string >= 0 && d.in[static_cast<std::size_t>(Look::usual)]) dark[static_cast<std::size_t>(d.string)] = false;
    if (!everywhere && std::none_of(dark.begin(), dark.end(), [](bool d) { return d; })) return;
    const auto first = [&](double hz) { const int s = expected(hz); return s >= 0 && dark[static_cast<std::size_t>(s)] ? 1e3 : 0.0; };
    const auto outside = [&](double hz) { return (hz < lowest || hz > highest) && expected(hz) < 0; };
    tries_.clear();
    for (std::size_t i = 0; i < score_.count; ++i)
        for (const double stiff : {0.0, 1.5e-4})
            for (int k = stiff > 0.0 ? 5 : 1; k <= deepest; ++k) {
                const double hz = score_.hz[i] / (k * std::sqrt(1.0 + stiff * k * k));
                if (outside(hz) || (stiff > 0.0 && hz > 700.0) || (!everywhere && first(hz) == 0.0)) continue;
                if (const double w = score_.glance(hz, stiff); w > 0.0) tries_.push_back({hz, stiff, w + first(hz)});
            }
    std::sort(tries_.begin(), tries_.end(), [](const Try& p, const Try& q) { return p.worth > q.worth; });
    std::array<Try, 90> chosen;
    std::size_t c = 0;
    for (const Try& t : tries_) {
        if (c == chosen.size()) break;
        if (std::none_of(chosen.begin(), chosen.begin() + static_cast<std::ptrdiff_t>(c), [&](const Try& p) { return std::abs(p.hz - t.hz) < 0.004 * t.hz; })) chosen[c++] = t;
    }
    // Settled on their lines, many of them are the same, or a tone that is known.
    const std::size_t known = offered_;
    std::array<std::pair<double, Note>, 90> settled;
    std::size_t s = 0;
    for (std::size_t i = 0; i < c; ++i) {
        Note n;
        n.hz = chosen[i].hz;
        n.stiff = chosen[i].stiff;
        Ear::claim(score_, n);
        if (n.own <= 0.0 || outside(n.hz) || std::abs(cents(n.hz, chosen[i].hz)) > 30.0) continue;
        const double w = Ear::rough(score_, n) + first(n.hz);
        if (std::any_of(offers_.begin(), offers_.begin() + static_cast<std::ptrdiff_t>(known), [&](const Offer& o) { return std::abs(cents(o.note.hz, n.hz)) < sameTone; })) continue;
        const auto end = settled.begin() + static_cast<std::ptrdiff_t>(s), same = std::find_if(settled.begin(), end, [&](const auto& p) { return std::abs(cents(p.second.hz, n.hz)) < 14.0; });
        if (same == end) settled[s++] = {w, n};
        else if (w > same->first) *same = {w, n};
    }
    std::sort(settled.begin(), settled.begin() + static_cast<std::ptrdiff_t>(s), [](const auto& p, const auto& q) { return p.first > q.first; });
    for (std::size_t i = 0; i < std::min(s, newcomers); ++i) {
        const Note n = Ear::stiffened(score_, settled[i].second);
        offer(n, -1, unheard + familiar * remembered(n.hz));
    }
}

// All accepted ones but one, and how well they alone explain the sound.
Crowd::Company Crowd::company(const Offer* except) const noexcept {
    Company c;
    for (std::size_t i = 0; i < offered_ && c.count < c.with.size(); ++i)
        if (const Offer& o = offers_[i]; o.accepted && &o != except) { c.with[c.count] = &o.note; c.set[c.count++] = asString(o.note); }
    c.alone = evidence_.of(c.set.data(), c.count);
    return c;
}

// How believable an offer is beside the accepted ones.
void Crowd::ask(Offer& o, const Company& c) noexcept {
    o.asOf = version_;
    if (o.note.own <= 0.0) { o.look = o.ear = -7.0; o.stay = -1.0; return; }
    std::array<Evidence::String, Evidence::strings> set = c.set;
    std::array<Evidence::Reading, Evidence::strings> read{};
    const auto weigh = [&](const Note& n) { set[c.count] = asString(n); return evidence_.of(set.data(), c.count + 1, read.data()) - c.alone; };
    Ear::describe(score_, o.note, c.with, c.count, o.in);
    double more = weigh(o.note);
    o.read = read[c.count];
    // A pitch that is known need not have moved to the line that is nearest now.
    if (o.tone >= 0) if (const Note& old = tones_[static_cast<std::size_t>(o.tone)].note; std::abs(cents(o.note.hz, old.hz)) > 2.0)
        if (const double same = weigh(old); same >= more) { more = same; o.read = read[c.count]; o.read.cents += cents(old.hz, o.note.hz); }
    float* const told = o.in.data() + Ear::evidence;
    told[0] = static_cast<float>(std::clamp((more + 15.0) / 50.0, 0.0, 1.25));
    told[1] = static_cast<float>(chance(more / 3.0));
    told[2] = static_cast<float>(std::min(1.25, o.read.lines / 16.0));
    told[3] = static_cast<float>(std::min(1.0, std::abs(o.read.cents) / 20.0));
    o.proof = std::clamp(more / 20.0, -1.5, 1.5);
    const int string = o.tone >= 0 ? tones_[static_cast<std::size_t>(o.tone)].string : expected(o.note.hz);
    o.ear = std::clamp(reader_.belief(score_, o.note, c.with, c.count, o.in) + (!strings_ ? 0.0 : string >= 0 ? likelier : -likelier), -7.0, 7.0);
    // What was learned and what is written down are deceived at different places.
    o.look = (1.0 - written) * o.ear + written * std::clamp((more - 3.0) / 2.0, -7.0, 7.0);
    if (o.tone >= 0) o.stay = Ear::remains(score_, o.note, o.in, now_, noise_);
}

bool Crowd::taken(const Offer& o) const noexcept {
    return std::any_of(offers_.begin(), offers_.begin() + static_cast<std::ptrdiff_t>(offered_), [&](const Offer& p) { return p.accepted && &p != &o && std::abs(cents(p.note.hz, o.note.hz)) < oneTone; });
}

// The most believable one is accepted, then the next one beside it, and so on.
// An answer that was given beside another company still tells whom to ask next.
void Crowd::grow() noexcept {
    std::size_t in = 0;
    for (std::size_t i = 0; i < offered_; ++i) in += offers_[i].accepted;
    Company c = company(nullptr);
    const auto open = [&](const Offer& o) { return !o.accepted && !taken(o); };
    for (bool swept = false; in < atOnce;) {
        if (!swept) {           // everybody who might still come in
            for (std::size_t i = 0; i < offered_; ++i) if (Offer& o = offers_[i]; o.asOf != version_ && !o.accepted && (o.asOf == 0 || o.total() > worthAsking)) ask(o, c);
            swept = true;
        }
        Offer* best = nullptr;
        for (std::size_t i = 0; i < offered_; ++i) if (Offer& o = offers_[i]; open(o) && (!best || o.total() > best->total())) best = &o;
        if (!best || best->total() <= 0.0) {        // nobody is left, unless one who was asked long ago
            if (std::none_of(offers_.begin(), offers_.begin() + static_cast<std::ptrdiff_t>(offered_), [&](const Offer& o) { return open(o) && o.asOf != version_ && o.total() > worthAsking; })) break;
            swept = false;
            continue;
        }
        if (best->asOf != version_) { ask(*best, c); continue; }
        best->accepted = true;
        ++in;
        ++version_;
        c = company(nullptr);
    }
}

// Every accepted one is asked again beside the others.
void Crowd::again() noexcept {
    for (int pass = 0; pass < 2; ++pass) for (std::size_t i = 0; i < offered_; ++i) if (Offer& o = offers_[i]; o.accepted && o.asOf != version_) {
        ask(o, company(&o));
        if (o.total() <= 0.0) { o.accepted = false; ++version_; }
    }
}

// One look: what is the most believable company?
void Crowd::judge(Look which) noexcept {
    if (lastStrike_ != answered_) for (Tone& d : tones_) d.in[static_cast<std::size_t>(Look::young)] = false;
    offered_ = 0;
    recall(which);
    search(which == Look::young || hops_ % 4 == 0);     // what is struck is found by the young look; for the rest a tenth of a second is soon enough
    version_ = 1;
    again();
    grow();
    again();
    // The tones there are want to know what is thought of them now, accepted or not.
    const Company c = company(nullptr);
    for (std::size_t i = 0; i < offered_; ++i) if (Offer& o = offers_[i]; !o.accepted && o.tone >= 0 && o.asOf != version_ && (o.asOf == 0 || o.total() > worthAsking)) ask(o, c);
    remember(which);
}

// How high a tone is: the readings of all looks, followed the quicker, the surer
// they are and the longer they pull one way. A single leap is hardly believed.
double Crowd::follow(Tone& d, double from, double to, double unsure) noexcept {
    const double off = from > 0.0 ? cents(to, from) : 1e9, me = unsure * unsure;
    if (std::abs(off) >= 2.0 * sameTone) {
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

// A new tone takes a free place or that of a worse one, if there is any.
Crowd::Tone* Crowd::begin(const Offer& a) noexcept {
    if (a.look < worthNoting) return nullptr;
    Tone* at = nullptr;
    for (Tone& d : tones_) {
        if (d.shown) continue;
        if (!d.alive) { at = &d; break; }
        if (!at || d.belief < at->belief) at = &d;
    }
    if (!at || (at->alive && at->belief > a.look - 1.0)) return nullptr;
    *at = {};
    at->alive = true;
    at->string = expected(a.note.hz);
    at->belief = unheard;
    at->weight = 0.6;
    return at;
}

// What this look says is added to what was known of each tone.
void Crowd::remember(Look which) noexcept {
    // A new stroke may have changed everything: what was heard before counts less.
    if (lastStrike_ != answered_) for (Tone& d : tones_) d.weight *= 0.5;
    answered_ = lastStrike_;
    const double part = std::min(1.0, score_.seconds / 0.34);
    for (std::size_t i = 0; i < offered_; ++i) {
        const Offer& a = offers_[i];
        Tone* const at = a.tone < 0 ? begin(a) : &tones_[static_cast<std::size_t>(a.tone)];
        if (!at) continue;
        Tone& d = *at;
        // A look in which a knock hides a tone that was seen until then tells nothing of it.
        if (end_ < lastStrike_ + 3 * longWin_ / 2 && a.tone >= 0 && d.lately > 0.0 && a.note.own <= 0.0 && Ear::hidden(score_, d.note, d.loud)) continue;
        d.in[static_cast<std::size_t>(which)] = a.accepted;
        Note n = a.note;
        if (n.own > 0.0) {
            if (std::abs(a.read.cents) < 25.0) n.hz *= std::exp2(a.read.cents / 1200.0);
            d.unsure = std::max(0.5, a.read.unsure);
            d.jump += 0.15 * (std::min(30.0, d.note.hz > 0.0 ? std::abs(cents(n.hz, d.note.hz)) : 30.0) - d.jump);
            n.hz = follow(d, d.note.hz, n.hz, d.unsure);
            d.note = n;
            d.level = std::max(0.995 * d.level, n.own);
        }
        // The louder, the more a look says; and one in which no line of the tone is left says that it is gone.
        const double w = part * part * (n.own > 0.0 ? std::max(1e-3, n.own / std::max(d.level, 1e-12)) : 1.0);
        d.weight = 0.97 * d.weight + w;
        d.belief += w / d.weight * (a.look - d.belief);
        d.fresh = std::max(0.98 * d.fresh, n.own > 0.0 ? n.news : 0.0);
        (which == Look::young ? d.earYoung : d.ear) = a.ear;
        if (which != Look::usual) continue;
        constexpr std::size_t plain = Ear::general + 2;
        // Without any line of its own it is taken to be 95 dB below its best.
        const double loud = std::max(decibels(d.level) - 95.0, decibels(n.own)), free = a.in[plain] > 0.0f ? std::min(1.0, static_cast<double>(a.in[plain + 2]) / a.in[plain]) : 0.0;
        d.share = 20.0 * std::log10((n.own + 1e-9) / (score_.top + 1e-9));
        d.stay = a.stay;
        d.silent = n.own > 0.0 ? 0u : d.silent + 1u;
        double was = 0.0, is = 0.0;
        for (const int l : n.line) if (l >= 0) {
            const double size = score_.size[static_cast<std::size_t>(l)];
            const auto b = static_cast<std::size_t>(score_.hz[static_cast<std::size_t>(l)] / score_.bin + 0.5);
            was += size;
            is += std::min(2.0 * size, static_cast<double>(std::max({lately_[b - 1], lately_[b], lately_[b + 1]})));
        }
        d.lately = was > 0.0 ? is / was : 0.0;
        // The strongest line may be another tone's as well: that this one was stopped is heard in all of them together.
        double sum = 0.0;
        int k = 1;
        for (; k <= 8 && n.placeOf(k) < score_.upper; ++k) {
            const auto b = static_cast<std::size_t>(n.placeOf(k) / score_.bin + 0.5);
            sum += decibels(std::max({now_[b - 1], now_[b], now_[b + 1], 3.0f * noise_[b]}));
        }
        d.whole += (d.age ? 0.25 : 1.0) * (sum / std::max(1, k - 1) - d.whole);
        d.most = std::max(d.most - 0.0435, d.whole);
        d.free += (d.age ? 0.2 : 1.0) * (free - d.free);
        d.loud += (d.age ? 0.25 : 1.0) * (loud - d.loud);
        d.proof += (d.age ? 0.25 : 1.0) * (a.proof - d.proof);
    }
    // Two tones that have come to the same place are one.
    for (std::size_t i = 0; i < living; ++i)
        for (std::size_t j = 0; j < i; ++j) {
            Tone &a = tones_[i], &b = tones_[j];
            if (!a.alive || !b.alive || std::abs(cents(a.note.hz, b.note.hz)) >= 0.6 * sameTone) continue;
            const bool keep = a.shown || (!b.shown && a.belief > b.belief);
            (keep ? b : a) = {};
        }
    for (Tone& d : tones_) if (d.alive && !d.shown && d.belief < hopeless) d = {};
}

// How well a place here is known, 0 to 1.
double Crowd::remembered(double hz) const noexcept {
    double best = 0.0;
    for (const Place& p : places_)
        if (p.trust > 0.0 && std::abs(cents(p.hz, hz)) < samePlace) best = std::max(best, worth(p));
    return best;
}

// What a place is worth, 0 to 1: how surely a tone was heard there, and how long ago.
double Crowd::worth(const Place& p) const noexcept { return p.trust * std::exp2(-static_cast<double>(end_ - p.last) / (rate_ * forgotten)); }

// A tone that has ended, or is struck again, leaves its place behind.
void Crowd::learn(Tone& d) noexcept {
    const double heard = d.secure;
    d.secure = 0.0;
    if (heard < 0.15) return;
    auto at = std::find_if(places_.begin(), places_.end(), [&](const Place& p) { return p.trust > 0.0 && std::abs(cents(p.hz, d.note.hz)) < samePlace; });
    if (at == places_.end()) {
        at = std::min_element(places_.begin(), places_.end(), [&](const Place& p, const Place& q) { return worth(p) < worth(q); });
        *at = {d.note.hz, 0.0, end_};
    }
    at->hz *= std::exp2(0.5 * cents(d.note.hz, at->hz) / 1200.0);       // it is being tuned: the place goes along
    at->trust = 1.0 - (1.0 - worth(*at)) * std::exp(-heard / 0.5);
    at->last = end_;
}

// What the others mean for a tone: the most believable one that has it as a
// harmonic (how believable, which harmonic, how much louder the tone is), the
// most believable of its own harmonics, and of the tones close beside it.
void Crowd::relate(const Tone& t, double& under, double& order, double& louder, double& over, double& rival) const noexcept {
    under = over = rival = -9.0;
    order = louder = 0.0;
    for (const Tone& o : tones_) {
        if (!o.alive || &o == &t) continue;
        if (const double off = std::abs(cents(o.note.hz, t.note.hz)); off < 130.0) { rival = std::max(rival, o.quick); continue; }
        const Tone &low = o.note.hz < t.note.hz ? o : t, &high = o.note.hz < t.note.hz ? t : o;
        const double k = std::round(high.note.hz / low.note.hz);
        if (k < 2.0 || k > 12.0 || std::abs(cents(low.note.placeOf(k), high.note.hz)) > 35.0) continue;
        if (&low == &t) over = std::max(over, o.quick);
        else if (o.quick > under) { under = o.quick; order = 1.0 / k; louder = t.loud - o.loud; }
    }
}

// What all looks so far say together: does it sound now?
void Crowd::settle(bool loud) noexcept {
    const std::uint64_t from = lastStrike_ + 2 * strikes_.step();
    const bool young = lastStrike_ && end_ >= from + least_ && end_ < from + longWin_;
    const double since = lastStrike_ ? static_cast<double>(end_ - std::min(end_, lastStrike_)) / rate_ : 9.0;
    const double part = young ? (since - 0.01) / 0.34 : 1.0;
    for (Tone& d : tones_) {
        if (!d.alive) continue;
        if (!young) d.earYoung = d.ear;
        const double now = part * d.earYoung + (1.0 - part) * d.ear;
        if (d.age++ == 0) d.quick = d.slow = now;
        d.quick += 0.2 * (now - d.quick);
        d.slow += 0.045 * (now - d.slow);
        d.best = std::max(d.best + 0.01 * (d.slow - d.best), d.quick);      // what was heard some seconds ago is slowly forgotten
    }
    if (lastStrike_ != learned_) for (Tone& d : tones_) if (d.alive) learn(d);
    learned_ = lastStrike_;
    // A known place speaks for a tone there, all of them together speak against any one: both in the same measure.
    const double among = static_cast<double>(shownCount_) / 8.0, many = std::accumulate(places_.begin(), places_.end(), 0.0, [&](double sum, const Place& p) { return sum + worth(p); }) / 8.0;
    for (Tone& d : tones_) {
        if (!d.alive) continue;
        double under, order, louder, over, rival;
        relate(d, under, order, louder, over, rival);
        const std::array<double, facts> all{
            d.earYoung / 7.0, d.slow / 7.0, d.best / 7.0, d.belief / 7.0, std::clamp((d.loud - decibels(d.level)) / 40.0, -1.5, 0.5),
            std::min(1.0, since), std::min(1.5875, std::log2(1.0 + d.age) / 6.0), d.fresh, std::clamp(d.share / 40.0, -1.5, 0.0),
            d.stay / (3.0 + std::abs(d.stay)), rival / 7.0, d.unsure / 4.0, d.jump / 10.0, 0.5 * d.lately,
            d.free, under / 7.0, order, std::clamp(louder / 40.0, -1.5, 1.5), over / 7.0,
            std::clamp((d.age * hop - since) / 0.5, -1.0, 1.0),             // it was there before the last strike; it came after it
            among, remembered(d.note.hz), std::min(1.5, many), std::max(-1.5, (d.whole - d.most) / 20.0), d.proof, d.string >= 0 ? 1.0 : 0.0};
        for (std::size_t i = 0; i < all.size(); ++i) d.past[i] = static_cast<float>(all[i]);
        d.sure = later(d.past);
        if (d.silent >= lineless) d.sure = -9.0;        // memory speaks for a weak tone, not for one of which nothing is there
    }
    show(loud);
    for (Tone& d : tones_) if (d.alive) { if (d.shown && d.sure > 3.0) d.secure += hop; else if (!d.shown && d.secure > 0.0) learn(d); }
}

// Who is shown: the surest first; one that is shown gives way only to one that is much surer.
// Of an instrument only the strings are, and one that is shown stays that string while it
// is turned, as far as it is followed.
void Crowd::show(bool loud) noexcept {
    for (Tone& d : tones_) if (!d.shown || d.string < 0 || d.note.hz < reach_[static_cast<std::size_t>(d.string)].low || d.note.hz > reach_[static_cast<std::size_t>(d.string)].high) d.string = expected(d.note.hz);
    std::array<Tone*, living> order;
    std::size_t c = 0;
    const auto meant = [&](const Tone& d) { return !strings_ || d.string >= 0; };
    for (Tone& d : tones_) if (d.alive && meant(d) && (d.shown ? d.sure >= sureToHide : d.sure > sureToShow && loud)) order[c++] = &d;
    for (Tone& d : tones_) if (d.shown && (!d.alive || !meant(d) || d.sure < sureToHide)) d.shown = false;
    const auto rank = [&](const Tone* d) { return d->sure + (d->shown ? better : 0.0); };
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(c), [&](const Tone* p, const Tone* q) { return rank(p) > rank(q); });
    shownCount_ = 0;
    for (std::size_t i = 0; i < c; ++i) {
        Tone& d = *order[i];
        d.shown = shownCount_ < atOnce && std::none_of(shown_.begin(), shown_.begin() + static_cast<std::ptrdiff_t>(shownCount_), [&](const Shown& p) { return std::abs(cents(p.hz, d.note.hz)) < oneTone || (strings_ && p.string == d.string); });
        if (d.shown) shown_[shownCount_++] = {d.note.hz, chance(d.sure), trusted(d.past) > sureOfPitch, d.string};
    }
}

void Crowd::hear(const Ring& ring, std::uint64_t end, double rate, bool loud) noexcept {
    if (rate != rate_) setRate(rate);
    // Not fed for a while, as in another mode: start afresh.
    if (first_ && (end < end_ || end - end_ > static_cast<std::uint64_t>(rate * 0.15))) reset();
    end_ = end;
    if (!first_) {      // of what was before, the last moments are enough to know a strike by
        began_ = end - std::min<std::uint64_t>(end, ringSize);
        while (began_ < end && ring[began_ & (ringSize - 1)] == 0.0f) ++began_;     // a microphone may begin with nothing at all
        if (began_ == end) return;
        first_ = end;
        strikes_.reset(std::max(began_, end - std::min<std::uint64_t>(end, 2 * longWin_)));
        // The room is learned from it too: the first strike is often the finger that changes the mode.
        const std::size_t third = 3 * static_cast<std::size_t>(std::lround(rate * hop));
        for (std::size_t back = (ringSize - longWin_) / third * third; back > 0; back -= third)
            if (end >= began_ + back + longWin_) { Past& p = past_[hops_ / 3 % past_.size()]; p.end = end - back; look(ring, p.end - longWin_, longWin_, longWindow_, p.level); hops_ += 3; }
        learnRoom(end);
    }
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
    if (end < began_ + longWin_) { ++hops_; return; }
    const std::uint64_t from = lastStrike_ + 2 * strikes_.step();
    const bool young = lastStrike_ && end < from + longWin_;
    const bool begun = !lastStrike_ && end < first_ + static_cast<std::uint64_t>(rate);      // in the first second what is shown may turn out to be the room
    if ((!any() || begun) && hops_ % 3 == 0) learnRoom(young ? lastStrike_ : end);
    const std::size_t slow = static_cast<std::size_t>(std::min<std::uint64_t>(slowWin_, end - began_));
    look(ring, end - slow, slow, slowWindow_, slow_);
    look(ring, end - brief_, brief_, briefWindow_, lately_);
    reader_.lookAround(slow_, lately_, bin(), upper());
    // Two looks: while a stroke is young what came after it alone, and always the
    // last third of a second, in which what rang on is seen best.
    if (young && end >= from + least_) { view(ring, static_cast<std::size_t>(end - from)); judge(Look::young); }
    view(ring, longWin_);
    judge(Look::usual);
    settle(loud);
    if (++hops_ % 3 == 0) keep().level = now_;
}

}  // namespace model110::detail
