#include "mono/growth.hpp"

namespace model110::detail {

namespace {
constexpr std::array<double, 9> bandEdgesHz{0.0, 100.0, 200.0, 350.0, 600.0, 1000.0, 1700.0, 3000.0, 6000.0};
// Real plucks rise 0.5 or more (mean log energy over the bands); beating and
// room changes inside a sustained note stay below 0.3.
constexpr double riseMin = 0.20, pluckRise = 0.40;
constexpr double newShare = 0.25;      // part of the sound that is new after a clear pluck
constexpr double softShare = 0.60;     // after a rise too small to be sure of
constexpr double explainedMin = 0.55;  // share of the new sound one note must account for
constexpr double tonalMinHz = 75.0;    // below this a line may be hum or rumble
constexpr double earlyMinHz = 75.0;    // the early, shorter look cannot resolve bass
constexpr double leadCost = 0.05, holeCost = 0.20, orderPower = 0.35;
// How far the clearest new lines stand above what was at their place, in dB.
// Measured on an unplugged guitar in a room with a fan: real plucks 20 to 60,
// hands and room noise 3 to 17, a few knocks up to 25.
constexpr double clearRise = 18.0, doubtlessRise = 25.0, strongRise = 30.0;
constexpr double silenceRise = 100.0;  // nothing at all was there: the input has just opened

// The k-th harmonic counts for 1/orderWeight(k).
double orderWeight(int k) noexcept {
    static const auto table = [] {
        std::array<double, 17> t{};
        for (int i = 1; i <= 16; ++i) t[static_cast<std::size_t>(i)] = std::pow(i, orderPower);
        return t;
    }();
    return table[static_cast<std::size_t>(k)];
}
}

GrowthJudge::GrowthJudge()
    : re_(fftSize), im_(fftSize), sre_(1024), sim_(1024), after_(fftSize / 2), before_(fftSize / 2), grown_(fftSize / 2), lateAfter_(fftSize / 2), lateBefore_(fftSize / 2) {
    now_.under.resize(fftSize / 2);
    named_.under.resize(fftSize / 2);
}

void GrowthJudge::reset() noexcept {
    next_ = frames_ = 0;
    pendingCount_ = 0;
    heard_ = {};
    heardCount_ = 0;
    now_.count = named_.count = 0;
    best_ = earlyGuess_ = {};
    ownPluck_ = earlyPluck_ = 0;
    ownRise_ = early_ = 0.0;
    verdict_ = {};
    verdict_.serial = serial_;
}

void GrowthJudge::transform(std::vector<double>& re, std::vector<double>& im) noexcept {
    const std::size_t n = re.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = -tau / static_cast<double>(len), wr = std::cos(ang), wi = std::sin(ang);
        for (std::size_t i = 0; i < n; i += len) {
            double cr = 1.0, ci = 0.0;
            for (std::size_t k = 0; k < len / 2; ++k) {
                const std::size_t a = i + k, b = a + len / 2;
                const double xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
                re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi;
                const double t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
            }
        }
    }
}

// Energy of one short frame in eight bands.
void GrowthJudge::frame(const std::array<float, ringSize>& ring, std::uint64_t start) noexcept {
    std::fill(sre_.begin(), sre_.end(), 0.0);
    std::fill(sim_.begin(), sim_.end(), 0.0);
    for (std::size_t i = 0; i < shortWin_; ++i)
        sre_[i] = ring[(start + i) & (ringSize - 1)] * (0.5 - 0.5 * std::cos(tau * i / (shortWin_ - 1.0)));
    transform(sre_, sim_);
    const double bin = rate_ / static_cast<double>(sre_.size());
    Levels e{};
    std::size_t b = 0;
    for (std::size_t k = 1; k < sre_.size() / 2; ++k) {
        while (b + 1 < bands && k * bin > bandEdgesHz[b + 1]) ++b;
        e[b] += sre_[k] * sre_[k] + sim_[k] * sim_[k];
    }
    level_[frames_ % history] = e;
}

// How much all bands rose together against 30 to 70 ms earlier.
double GrowthJudge::rise(std::uint64_t i) const noexcept {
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

// Returns the largest sample in the window.
double GrowthJudge::look(const std::array<float, ringSize>& ring, std::uint64_t start, std::size_t window, std::vector<double>& out) noexcept {
    std::fill(re_.begin(), re_.end(), 0.0);
    std::fill(im_.begin(), im_.end(), 0.0);
    double mean = 0.0, peak = 0.0;
    for (std::size_t i = 0; i < window; ++i) {
        const double v = ring[(start + i) & (ringSize - 1)];
        mean += v;
        peak = std::max(peak, std::abs(v));
    }
    mean /= static_cast<double>(window);
    for (std::size_t i = 0; i < window; ++i)
        re_[i] = (ring[(start + i) & (ringSize - 1)] - mean) * (0.5 - 0.5 * std::cos(tau * i / (window - 1.0)));
    transform(re_, im_);
    for (std::size_t k = 0; k < out.size(); ++k) out[k] = std::hypot(re_[k], im_[k]);
    return peak;
}

void GrowthJudge::observe(const std::array<float, ringSize>& ring, std::uint64_t end, double rate) noexcept {
    if (rate != rate_) {
        rate_ = rate;
        step_ = static_cast<std::size_t>(std::lround(rate * 0.005));
        shortWin_ = static_cast<std::size_t>(std::lround(rate * 0.030));
        earlyWin_ = static_cast<std::size_t>(std::lround(rate * 0.100));
        longWin_ = static_cast<std::size_t>(std::lround(rate * 0.170));
        reset();
    }
    // Not fed for a while (another mode, or the input stopped): start afresh.
    if (end < next_ || end - next_ > static_cast<std::uint64_t>(rate * 0.15)) { reset(); next_ = end; }
    while (next_ + shortWin_ <= end) {
        frame(ring, next_);
        rise_[frames_ % history] = rise(frames_);
        ++frames_;
        next_ += step_;
        // A peak needs 16 later frames to be known as the largest around it.
        if (frames_ < 31) continue;
        const std::uint64_t i = frames_ - 17;
        const double d = rise_[i % history];
        if (d <= riseMin) continue;
        bool top = true;
        for (std::uint64_t k = i - 14; k < frames_ && top; ++k) top = rise_[k % history] <= d;
        const std::uint64_t at = next_ - step_ - 16 * step_ + shortWin_ / 2 - 2 * step_;
        if (top && pendingCount_ < pending_.size()) pending_[pendingCount_++] = {at, d, false};
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < pendingCount_; ++i) {
        Pending p = pending_[i];
        lastRise_ = p.rise;
        if (p.at < longWin_ + step_) continue;
        const std::size_t wait = p.again ? static_cast<std::size_t>(rate_ * 0.120) : 0;
        if (p.at + 2 * step_ + wait + longWin_ > end) {
            if (!p.early && p.at + 2 * step_ + earlyWin_ <= end) {
                (void)judge(ring, p.at, earlyWin_, 0);
                p.early = true;
            }
            pending_[kept++] = p;
            continue;
        }
        // A finger often touches the string just before the pluck. If the first
        // look finds no note, look once more a little later, unless another
        // pluck has come in the meantime.
        if (p.again) {
            bool newer = ownPluck_ > p.at;
            for (std::size_t j = i + 1; j < pendingCount_; ++j) newer = newer || pending_[j].rise >= pluckRise;
            if (newer) continue;
        }
        if (!judge(ring, p.at, longWin_, wait) && !p.again) {
            p.again = p.early = true;
            pending_[kept++] = p;
        }
    }
    pendingCount_ = kept;
}

// What is left of the new sound in the later half of the window: its share of
// everything, and how far its three clearest lines stand above what was at
// their place before. A string goes on ringing; a hand on the strings or a
// knock is over by then.
GrowthJudge::Late GrowthJudge::later(const std::array<float, ringSize>& ring, std::uint64_t pluck, std::size_t window, std::size_t wait, double scale) noexcept {
    const std::size_t half = window / 2;
    look(ring, pluck + 2 * step_ + wait + half, half, lateAfter_);
    look(ring, pluck - half - step_, half, lateBefore_);
    const double bin = rate_ / static_cast<double>(fftSize);
    const std::size_t lo = static_cast<std::size_t>(60.0 / bin) + 1, reach = static_cast<std::size_t>(12.0 / bin), hi = lateAfter_.size() - reach - 1;
    double all = 0.0, fresh = 0.0, top = 0.0;
    for (std::size_t k = lo; k < hi; ++k) {
        const double b = scale * std::max({lateBefore_[k - 1], lateBefore_[k], lateBefore_[k + 1]});
        const double a = lateAfter_[k] * lateAfter_[k];
        all += a;
        fresh += std::max(0.0, a - 1.6 * b * b);
        top = std::max(top, lateAfter_[k]);
    }
    std::array<double, 3> best{1e-3, 1e-3, 1e-3};
    for (std::size_t k = std::max(lo, reach + 1); k < hi; ++k) {
        if (lateAfter_[k] < 0.05 * top || lateAfter_[k] <= lateAfter_[k - 1] || lateAfter_[k] < lateAfter_[k + 1]) continue;
        double b = 1e-12;
        for (std::size_t j = k - reach; j <= k + reach; ++j) b = std::max(b, lateBefore_[j]);
        const double up = lateAfter_[k] / b;
        if (up > best[0]) { best[0] = up; std::sort(best.begin(), best.end()); }
    }
    return {all > 0.0 ? fresh / all : 0.0, 20.0 * std::log10(best[0] * best[1] * best[2]) / 3.0};
}

// Something was plucked that has no name, or the longer look does not confirm
// the shorter one: whatever was held is no longer the last note.
void GrowthJudge::withdraw() noexcept {
    verdict_ = {};
    verdict_.serial = ++serial_;
}

bool GrowthJudge::judge(const std::array<float, ringSize>& ring, std::uint64_t pluck, std::size_t window, std::size_t wait) noexcept {
    const double loudest = look(ring, pluck + 2 * step_ + wait, window, after_);
    look(ring, pluck - window - step_, window, before_);
    const std::size_t n = after_.size();
    const double bin = rate_ / static_cast<double>(fftSize);
    const std::size_t lo = static_cast<std::size_t>(25.0 / bin) + 1, hi = n - 2;

    // Automatic gain can turn everything down at a loud pluck. Lines that were
    // ringing before show by how much; a line shared with the new note reads high.
    const double topBefore = *std::max_element(before_.begin() + static_cast<std::ptrdiff_t>(lo), before_.end());
    const double topAfter = *std::max_element(after_.begin() + static_cast<std::ptrdiff_t>(lo), after_.end());
    std::array<double, 24> ratio{};
    std::size_t rc = 0;
    for (std::size_t k = lo; k < hi && rc < ratio.size(); ++k)
        if (before_[k] > topBefore * 0.1 && before_[k] > before_[k - 1] && before_[k] >= before_[k + 1])
            ratio[rc++] = std::max({after_[k - 1], after_[k], after_[k + 1]}) / before_[k];
    double scale = 1.0;
    if (rc >= 3) {
        std::nth_element(ratio.begin(), ratio.begin() + static_cast<std::ptrdiff_t>(rc / 4), ratio.begin() + static_cast<std::ptrdiff_t>(rc));
        // Everything louder by the same factor is the gain coming back up, or
        // the same string plucked again: no new note either way.
        const double q = ratio[rc / 4] * 1.12;
        if (q > 1.12 || loudest > 0.45) scale = std::clamp(q, 0.03, 6.0);
    }

    double all = 0.0, fresh = 0.0, topGrown = 0.0;
    for (std::size_t k = lo; k < hi; ++k) {
        const double b = scale * std::max({before_[k - 1], before_[k], before_[k + 1]});
        const double g = std::max(0.0, after_[k] * after_[k] - 1.6 * b * b);
        grown_[k] = std::sqrt(g);
        all += after_[k] * after_[k];
        fresh += g;
        topGrown = std::max(topGrown, grown_[k]);
    }
    // A weaker rise right after a pluck is that pluck settling, or the gain recovering.
    if (pluck != ownPluck_ && pluck < ownPluck_ + 40 * step_ && lastRise_ < 0.5 * ownRise_) return true;
    const double share = all > 0.0 ? fresh / all : 0.0;
    const Late kept = later(ring, pluck, window, wait, scale);
    const bool clear = kept.rise >= clearRise;
    if (!clear && !(kept.rise >= 13.0 && kept.share >= 0.45) && kept.share < 0.65) {
        if (window == longWin_ && ownPluck_ == pluck && verdict_.hz > 0.0) withdraw();
        return true;
    }
    const bool sure = lastRise_ >= pluckRise || (clear && share >= 0.5);
    // A soft pluck under a louder string: named only on better evidence.
    const bool faint = !sure && clear && window == longWin_ && share >= 0.10 && share < softShare;
    if (!faint && share < (sure ? (clear ? 0.10 : newShare) : softShare)) return true;
    if (!sure && !faint) {
        // Something may have been plucked softly: let go and leave it to the normal choice.
        if (window == longWin_) withdraw();
        return true;
    }
    if (window != longWin_ && share < 0.5 && !(kept.rise >= strongRise && share >= 0.25)) return true;

    // Strongest lines of what grew.
    std::size_t count = 0;
    for (std::size_t k = lo; k < hi; ++k) {
        if (!(after_[k] > after_[k - 1] && after_[k] >= after_[k + 1]) || grown_[k] <= 0.02 * topGrown) continue;
        std::size_t at = count < lines ? count++ : lines;
        if (at == lines) {
            at = static_cast<std::size_t>(std::min_element(now_.a.begin(), now_.a.end()) - now_.a.begin());
            if (now_.a[at] >= grown_[k]) continue;
        }
        const double y0 = std::log(after_[k - 1] + 1e-15), y1 = std::log(after_[k] + 1e-15), y2 = std::log(after_[k + 1] + 1e-15);
        now_.f[at] = (static_cast<double>(k) + 0.5 * (y0 - y2) / (y0 - 2.0 * y1 + y2)) * bin;
        now_.a[at] = grown_[k];
    }
    if (count == 0) return true;
    now_.count = count;
    now_.bin = bin;
    for (std::size_t k = 0; k < n; ++k) now_.under[k] = static_cast<float>(scale * before_[k]);
    early_ = window == longWin_ && pluck == earlyPluck_ ? early_ : 0.0;
    const Guess guess = fit(now_);
    double hz = guess.hz;
    if (window != longWin_) { early_ = hz; earlyPluck_ = pluck; earlyGuess_ = guess; }
    if (faint && (guess.explained < 0.65 || guess.rest < 0.15 || hz < earlyMinHz)) return true;
    // Two looks that name the same note confirm each other.
    const bool twice = window == longWin_ && earlyPluck_ == pluck && std::abs(cents(earlyGuess_.hz, hz)) < 40.0 &&
        earlyGuess_.explained >= 0.45 && guess.explained >= 0.30 && clear;
    if (guess.explained < explainedMin && !twice) {
        // Held notes stay unless the new sound is beyond doubt.
        if (window == longWin_ && kept.rise >= doubtlessRise && (wait || ownPluck_ == pluck)) withdraw();
        return window != longWin_ || !clear;
    }
    // One line alone is a note only if it clearly stands out and stays.
    const bool stays = window == longWin_ ? kept.rise >= 26.0 || kept.share >= 0.65 || (clear && kept.share >= 0.45)
                                          : kept.rise >= strongRise && kept.share >= 0.45;
    if (guess.rest < 0.10 && !stays) {
        if (window == longWin_ && ownPluck_ == pluck && verdict_.hz > 0.0) withdraw();
        return true;
    }
    const double before = noteBefore(pluck);
    if (before > 0.0 && hz < 30.0) return true;  // too dense a series to trust beside another note
    if (before > 0.0 && std::abs(cents(hz, before)) > 72.0) {
        double now = before;
        // The same string swelling or being touched, with room noise around it,
        // also fits a fraction of its note. Another string brings clear lines.
        const double r = before / hz, n = std::round(r);
        const bool fraction = n >= 2.0 && n <= 8.0 && std::abs(cents(r, n)) < 40.0;
        if (fraction && !clear && (kept.rise < 10.0 || guess.explained < 0.90)) hz = settle(after_, before);
        else if (samePluckedAgain(before, hz, kept.rise, now)) hz = now;
    }
    if (window != longWin_ && hz < earlyMinHz) return true;
    verdict_ = {};
    verdict_.hz = hz;
    verdict_.at = pluck;
    best_ = guess;
    named_ = now_;
    ownPluck_ = pluck;
    ownRise_ = lastRise_;
    verdict_.serial = ++serial_;
    verdict_.before = before;
    verdict_.sudden = kept.rise >= silenceRise;
    verdict_.soft = lastRise_ < pluckRise;
    // Something tonal, not just room noise, was already sounding.
    std::vector<double>& s = im_;
    const std::size_t m = static_cast<std::size_t>(2500.0 / bin) - lo;
    std::copy_n(before_.begin() + static_cast<std::ptrdiff_t>(lo), m, s.begin());
    std::nth_element(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(m / 2), s.begin() + static_cast<std::ptrdiff_t>(m));
    const std::size_t from = static_cast<std::size_t>(tonalMinHz / bin) + 1;
    const double tonal = *std::max_element(before_.begin() + static_cast<std::ptrdiff_t>(from), before_.end());
    verdict_.ringing = tonal * scale > 0.006 * topAfter && tonal > 8.0 * s[m / 2];
    return true;
}

// Which harmonic of a note a line is, or 0 if it is none.
double GrowthJudge::orderOf(double hz, double line, double stiff) noexcept {
    const double r = line / hz;
    double k = std::round(r);
    if (stiff > 0.0 && k >= 1.0) {
        k = std::round(r / std::sqrt(1.0 + stiff * k * k));
        k = std::round(r / std::sqrt(1.0 + stiff * k * k));
    }
    if (k < 1.0) return 0.0;
    return std::abs(r / (k * std::sqrt(1.0 + stiff * k * k)) - 1.0) < 0.012 / std::sqrt(k) + 0.003 ? k : 0.0;
}

// Hidden by the room or by a string that was already ringing.
bool GrowthJudge::Lines::masked(double hz, double size) const noexcept {
    const std::size_t at = static_cast<std::size_t>(hz / bin + 0.5);
    if (at < 4 || at + 4 >= under.size()) return true;
    return *std::max_element(under.begin() + static_cast<std::ptrdiff_t>(at - 3), under.begin() + static_cast<std::ptrdiff_t>(at + 4)) >= size;
}

// Harmonics of one note among the grown lines. Leading harmonics may be missing
// on a small instrument or in a noisy room; holes higher up are far less likely.
GrowthJudge::Guess GrowthJudge::weigh(const Lines& x, double hz, double stiff) noexcept {
    Guess g{hz, stiff};
    double top = 0.0, total = 0.0, mine = 0.0, chance = 0.0, strongest = 0.0, plain = 0.0, plainMine = 0.0, plainChance = 0.0;
    for (std::size_t i = 0; i < x.count; ++i) { top = std::max(top, x.a[i]); total += x.a[i] * x.a[i]; plain += x.a[i]; }
    if (top <= 0.0 || hz <= 0.0) return g;
    std::array<double, 17> have{};
    for (std::size_t i = 0; i < x.count; ++i) {
        const double p = x.a[i] * x.a[i], n = std::max(1.0, std::round(x.f[i] / hz));
        const double luck = std::min(1.0, 2.0 * n * (0.012 / std::sqrt(n) + 0.003));
        chance += p * luck;
        plainChance += x.a[i] * luck;
        const double k = orderOf(hz, x.f[i], stiff);
        if (k <= 0.0) continue;
        mine += p;
        plainMine += x.a[i];
        strongest = std::max(strongest, p);
        if (k > 16.0) continue;
        auto& h = have[static_cast<std::size_t>(k)];
        h = std::max(h, std::sqrt(x.a[i] / top));
    }
    g.rest = (mine - strongest) / total;
    // Half of what a dense series would cover by chance is taken off. Energy and
    // amplitude count equally, so that one loud line outside every harmonic
    // series, as thick steel strings have, does not decide alone.
    chance *= 0.5 / total;
    plainChance *= 0.5 / plain;
    g.explained = 0.5 * std::max(0.0, (mine / total - chance) / (1.0 - chance)) +
                  0.5 * std::max(0.0, (plainMine / plain - plainChance) / (1.0 - plainChance));
    int first = 0, last = 0;
    double sum = 0.0;
    for (int k = 1; k <= 16; ++k)
        if (have[static_cast<std::size_t>(k)] > 0.0) {
            if (!first) first = k;
            last = k;
            sum += have[static_cast<std::size_t>(k)] / orderWeight(k);
        }
    for (int k = 1; k <= std::min(8, last); ++k)
        if (have[static_cast<std::size_t>(k)] <= 0.0) sum -= (k < first ? leadCost : holeCost) * (x.masked(k * hz, 0.05 * top) ? 0.25 : 1.0);
    g.score = sum;
    g.total = sum + 1.2 * g.explained - (stiff > 0.0 ? 0.04 : 0.0);
    return g;
}

GrowthJudge::Guess GrowthJudge::fit(const Lines& x) const noexcept {
    const std::size_t count = x.count;
    std::array<std::size_t, lines> order{};
    std::iota(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), std::size_t{0});
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), [&](std::size_t p, std::size_t q) { return x.a[p] > x.a[q]; });
    Guess best{};
    for (std::size_t s = 0; s < std::min<std::size_t>(count, 12); ++s)
        for (int d = 1; d <= 20; ++d)
            for (const double stiff : {0.0, 5e-5, 1e-4, 1.6e-4, 2.4e-4}) {
                double c = x.f[order[s]] / (d * std::sqrt(1.0 + stiff * d * d));
                if (c <= 15.5 || c >= 4300.0 || (d > 8 && c < 60.0)) break;
                if (stiff > 0.0 && c > 700.0) break;
                // Settle on the lines it already claims, high ones being the more exact.
                double w = 0.0, off = 0.0;
                for (std::size_t i = 0; i < x.count; ++i) {
                    const double k = orderOf(c, x.f[i], stiff);
                    if (k <= 0.0) continue;
                    const double q = x.a[i] * k;
                    w += q;
                    off += q * (x.f[i] / (c * k * std::sqrt(1.0 + stiff * k * k)) - 1.0);
                }
                if (w > 0.0) c *= 1.0 + off / w;
                const Guess g = weigh(x, c, stiff);
                if (g.total > best.total) best = g;
            }
    // A note 2, 3, 5 or 7 times too low is only believable if the harmonics
    // that only the low one has really sound.
    for (const int m : {2, 3, 5, 7}) {
        double shared = 0.0, only = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            const double k = orderOf(best.hz, x.f[i], best.stiff);
            if (k > 0.0) (static_cast<int>(k) % m ? only : shared) += x.a[i] * x.a[i];
        }
        if (only < 0.08 * shared || (only < 0.25 * shared && early_ > 0.0 && std::abs(cents(early_, m * best.hz)) < 60.0)) {
            const Guess up = weigh(x, m * best.hz, best.stiff * m * m);
            best.hz = up.hz;
            best.stiff = up.stiff;
            best.explained = std::max(best.explained, up.explained);
            break;
        }
    }
    return best;
}

double GrowthJudge::explains(double hz) const noexcept {
    if (best_.explained <= 0.0 || best_.total <= 0.0 || hz <= 0.0) return 0.0;
    double most = 0.0, fits = 0.0;
    for (int c = -30; c <= 30; c += 10) {
        const double r = hz * std::exp2(c / 1200.0) / best_.hz;
        const Guess g = weigh(named_, r * best_.hz, best_.stiff * r * r);
        most = std::max(most, g.explained);
        fits = std::max(fits, g.total);
    }
    // A fraction of the note explains as much, but leaves holes.
    return std::min({1.0, most / best_.explained, fits / best_.total + 0.05});
}

double GrowthJudge::noteBefore(std::uint64_t pluck) const noexcept {
    const std::uint64_t reach = static_cast<std::uint64_t>(rate_ * 0.35);
    std::uint64_t at = 0;
    double hz = 0.0;
    for (const auto& h : heard_)
        if (h.hz > 0.0 && h.end <= pluck + step_ && h.end + reach >= pluck && h.end >= at) { at = h.end; hz = h.hz; }
    return hz;
}

double GrowthJudge::level(const std::vector<double>& spectrum, double hz) const noexcept {
    const double bin = rate_ / static_cast<double>(fftSize), reach = std::max(1.5, hz * 0.004 / bin);
    const double at = hz / bin;
    if (at + reach >= static_cast<double>(spectrum.size() - 1)) return 0.0;
    double top = 0.0;
    for (std::size_t k = static_cast<std::size_t>(std::max(1.0, at - reach + 0.5)); k <= static_cast<std::size_t>(at + reach + 0.5); ++k) top = std::max(top, spectrum[k]);
    return top;
}

// Exact pitch of a note known to within about half a semitone.
double GrowthJudge::settle(const std::vector<double>& spectrum, double hz) const noexcept {
    double best = -1.0, at = hz;
    for (int c = -48; c <= 48; c += 6) {
        const double f = hz * std::exp2(c / 1200.0);
        double sum = 0.0;
        for (int k = 1; k <= 8; ++k) sum += std::sqrt(level(spectrum, k * f)) / std::pow(k, orderPower);
        sum *= 1.0 - 0.0008 * std::abs(c);
        if (sum > best) { best = sum; at = f; }
    }
    return at;
}

// Plucking the ringing string again makes its own harmonics stronger. Another
// string leaves the harmonics that only the old note has where they were.
bool GrowthJudge::samePluckedAgain(double note, double candidate, double rise, double& now) const noexcept {
    now = settle(after_, note);
    const double was = settle(before_, note);
    const auto on = [](double f, double base) noexcept {
        const double r = f / base, k = std::round(r);
        return k >= 1.0 && std::abs(r / k - 1.0) < 0.012 / std::sqrt(k) + 0.003;
    };
    double total = 0.0, off = 0.0;
    for (std::size_t i = 0; i < now_.count; ++i) {
        total += now_.a[i] * now_.a[i];
        if (!on(now_.f[i], now)) off += now_.a[i] * now_.a[i];
    }
    const double times = candidate / now;
    const bool multiple = times > 1.5 && std::abs(cents(candidate, now * std::round(times))) < 40.0;
    // Another string puts most of its new sound beside the old harmonics
    // (measured: 64% or more, against 30% or less for the same string).
    double only = 0.0;
    for (std::size_t i = 0; i < now_.count; ++i) if (on(now_.f[i], now) && !on(now_.f[i], candidate)) only += now_.a[i] * now_.a[i];
    if (off >= 0.45 * total) return false;
    if (!multiple && off < 0.12 * total) return true;

    std::array<double, 12> own{}, fresh{};
    std::size_t n = 0, m = 0;
    double top = 0.0;
    for (int k = 1; k <= 12; ++k) top = std::max(top, level(before_, k * was));
    for (int k = 1; k <= 12; ++k) {
        const double b = level(before_, k * was);
        if (b < 0.03 * top || on(k * now, candidate)) continue;
        own[n++] = level(after_, k * now) / b;
    }
    if (n == 0) return false;
    const auto middle = [](std::array<double, 12>& v, std::size_t count) {
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(count / 2), v.begin() + static_cast<std::ptrdiff_t>(count));
        return v[count / 2];
    };
    const double grew = middle(own, n);
    for (int k = 1; k <= 8; ++k) {
        const double a = level(after_, k * candidate);
        if (a > 0.0) fresh[m++] = a / std::max(1e-12, level(before_, k * candidate));
    }
    // Many lines are shared, as with an octave or a twelfth. Compare how much the
    // candidate's lines grew with how much the old note's own lines did: a new
    // string starts from nothing, a re-plucked one from what was left of it.
    const double contrast = m > 0 ? middle(fresh, m) / std::max(1e-9, grew) : 0.0;
    // Less contrast will do when the new lines stand far above whatever was at
    // their place, or when the old note's own lines did not grow at all.
    if (!multiple) return contrast < 8.0;
    return contrast < (rise >= strongRise || (grew < 0.95 && only < 0.15 * total) ? 5.0 : 20.0);
}

}  // namespace model110::detail
