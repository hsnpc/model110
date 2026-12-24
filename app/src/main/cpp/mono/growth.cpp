#include "mono/growth.hpp"

namespace model110::detail {

namespace {
constexpr std::array<double, 9> bandEdgesHz{0.0, 100.0, 200.0, 350.0, 600.0, 1000.0, 1700.0, 3000.0, 6000.0};
// Real plucks rise 0.5 or more (mean log energy over the bands); beating and
// room changes inside a sustained note stay below 0.3.
constexpr double riseMin = 0.20, pluckRise = 0.40;
constexpr double newShare = 0.25;    // part of the sound that is new after a clear pluck
constexpr double softShare = 0.60;   // after a rise too small to be sure of
constexpr double explainedMin = 0.60; // share of the new sound one note must account for
constexpr double tonalMinHz = 75.0;   // below this a line may be hum or rumble
constexpr double earlyMinHz = 75.0;  // the early, shorter look cannot resolve bass
constexpr double leadCost = 0.05, holeCost = 0.20, orderPower = 0.35;
}

GrowthJudge::GrowthJudge()
    : re_(fftSize), im_(fftSize), sre_(1024), sim_(1024), after_(fftSize / 2), before_(fftSize / 2), grown_(fftSize / 2) {}

void GrowthJudge::reset() noexcept {
    next_ = frames_ = 0;
    pendingCount_ = 0;
    heard_ = {};
    heardCount_ = 0;
    lineCount_ = 0;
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
    if (end < next_ || end - next_ > ringSize - shortWin_) { reset(); next_ = end; }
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
        if (p.at + 2 * step_ + longWin_ > end) {
            if (!p.early && p.at + 2 * step_ + earlyWin_ <= end) {
                judge(ring, p.at, earlyWin_);
                p.early = true;
            }
            pending_[kept++] = p;
            continue;
        }
        judge(ring, p.at, longWin_);
    }
    pendingCount_ = kept;
}

void GrowthJudge::judge(const std::array<float, ringSize>& ring, std::uint64_t pluck, std::size_t window) noexcept {
    const double loudest = look(ring, pluck + 2 * step_, window, after_);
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
    if (pluck != ownPluck_ && pluck < ownPluck_ + 40 * step_ && lastRise_ < 0.5 * ownRise_) return;
    const bool sure = lastRise_ >= pluckRise;
    if (all <= 0.0 || fresh < (sure ? newShare : softShare) * all) return;
    if (!sure) {
        // Something may have been plucked softly: let go and leave it to the normal choice.
        if (window == longWin_) {
            verdict_ = {};
            verdict_.serial = ++serial_;
        }
        return;
    }
    if (window != longWin_ && fresh < 0.5 * all) return;

    // Strongest lines of what grew.
    std::size_t count = 0;
    for (std::size_t k = lo; k < hi; ++k) {
        if (!(after_[k] > after_[k - 1] && after_[k] >= after_[k + 1]) || grown_[k] <= 0.02 * topGrown) continue;
        std::size_t at = count < lines ? count++ : lines;
        if (at == lines) {
            at = static_cast<std::size_t>(std::min_element(a_.begin(), a_.end()) - a_.begin());
            if (a_[at] >= grown_[k]) continue;
        }
        const double y0 = std::log(after_[k - 1] + 1e-15), y1 = std::log(after_[k] + 1e-15), y2 = std::log(after_[k + 1] + 1e-15);
        f_[at] = (static_cast<double>(k) + 0.5 * (y0 - y2) / (y0 - 2.0 * y1 + y2)) * bin;
        a_[at] = grown_[k];
    }
    if (count == 0) return;
    lineCount_ = count;
    early_ = window == longWin_ && pluck == earlyPluck_ ? early_ : 0.0;
    double hz = fit(count), explained = 0.0;
    if (window != longWin_) { early_ = hz; earlyPluck_ = pluck; }
    (void)score(hz, &explained);
    if (explained < explainedMin) return;
    const double before = noteBefore(pluck);
    if (before > 0.0 && hz < 30.0) return;  // too dense a series to trust beside another note
    if (before > 0.0 && std::abs(cents(hz, before)) > 72.0) {
        double now = before;
        if (samePluckedAgain(before, hz, now)) hz = now;
    }
    if (window != longWin_ && hz < earlyMinHz) return;
    verdict_ = {};
    verdict_.hz = hz;
    ownPluck_ = pluck;
    ownRise_ = lastRise_;
    verdict_.serial = ++serial_;
    verdict_.before = before;
    // Something tonal, not just room noise, was already sounding.
    std::vector<double>& s = im_;
    const std::size_t m = static_cast<std::size_t>(2500.0 / bin) - lo;
    std::copy_n(before_.begin() + static_cast<std::ptrdiff_t>(lo), m, s.begin());
    std::nth_element(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(m / 2), s.begin() + static_cast<std::ptrdiff_t>(m));
    const std::size_t from = static_cast<std::size_t>(tonalMinHz / bin) + 1;
    const double tonal = *std::max_element(before_.begin() + static_cast<std::ptrdiff_t>(from), before_.end());
    verdict_.ringing = tonal * scale > 0.006 * topAfter && tonal > 8.0 * s[m / 2];
}

// Harmonics of one note among the grown lines. Leading harmonics may be missing
// on a small instrument; holes higher up are far less likely.
double GrowthJudge::score(double c, double* explained) const noexcept {
    double top = 0.0, total = 0.0, mine = 0.0;
    for (std::size_t i = 0; i < lineCount_; ++i) { top = std::max(top, a_[i]); total += a_[i] * a_[i]; }
    if (top <= 0.0 || c <= 0.0) return -9.0;
    std::array<double, 17> have{};
    for (std::size_t i = 0; i < lineCount_; ++i) {
        const double r = f_[i] / c, k = std::round(r);
        if (k < 1.0 || std::abs(r / k - 1.0) >= 0.012 / std::sqrt(k) + 0.003) continue;
        mine += a_[i] * a_[i];
        if (k > 16.0) continue;
        auto& h = have[static_cast<std::size_t>(k)];
        h = std::max(h, std::sqrt(a_[i] / top));
    }
    if (explained) *explained = mine / total;
    int first = 0, last = 0;
    double sum = 0.0;
    for (int k = 1; k <= 16; ++k)
        if (have[static_cast<std::size_t>(k)] > 0.0) {
            if (!first) first = k;
            last = k;
            sum += have[static_cast<std::size_t>(k)] / std::pow(k, orderPower);
        }
    for (int k = 1; k <= std::min(8, last); ++k)
        if (have[static_cast<std::size_t>(k)] <= 0.0) sum -= k < first ? leadCost : holeCost;
    return sum;
}

double GrowthJudge::fit(std::size_t count) noexcept {
    std::array<std::size_t, lines> order{};
    std::iota(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), std::size_t{0});
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(count), [&](std::size_t x, std::size_t y) { return a_[x] > a_[y]; });
    double hz = 0.0;
    bestScore_ = -9.0;
    for (std::size_t s = 0; s < std::min<std::size_t>(count, 12); ++s)
        for (int d = 1; d <= 8; ++d) {
            const double c = f_[order[s]] / d;
            if (c <= 15.5 || c >= 4300.0) continue;
            const double v = score(c);
            if (v > bestScore_) { bestScore_ = v; hz = c; }
        }
    // An octave too low is only believable if its odd harmonics really sound.
    double odd = 0.0, even = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double r = f_[i] / hz, k = std::round(r);
        if (k < 1.0 || std::abs(r / k - 1.0) >= 0.012 / std::sqrt(k) + 0.003) continue;
        (static_cast<int>(k) % 2 ? odd : even) += a_[i] * a_[i];
    }
    if (odd < 0.08 * even || (odd < 0.25 * even && early_ > 0.0 && std::abs(cents(early_, 2.0 * hz)) < 60.0)) hz *= 2.0;
    return hz;
}

double GrowthJudge::support(double hz) const noexcept {
    if (bestScore_ <= 0.0 || hz <= 0.0) return 0.0;
    double best = 0.0;
    for (int c = -30; c <= 30; c += 10) best = std::max(best, score(hz * std::exp2(c / 1200.0)));
    return std::min(1.0, best / bestScore_);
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
bool GrowthJudge::samePluckedAgain(double note, double candidate, double& now) const noexcept {
    now = settle(after_, note);
    const double was = settle(before_, note);
    const auto on = [](double f, double base) noexcept {
        const double r = f / base, k = std::round(r);
        return k >= 1.0 && std::abs(r / k - 1.0) < 0.012 / std::sqrt(k) + 0.003;
    };
    double total = 0.0, off = 0.0;
    for (std::size_t i = 0; i < lineCount_; ++i) {
        total += a_[i] * a_[i];
        if (!on(f_[i], now)) off += a_[i] * a_[i];
    }
    const double times = candidate / now;
    const bool multiple = times > 1.5 && std::abs(cents(candidate, now * std::round(times))) < 40.0;
    // Another string puts most of its new sound beside the old harmonics
    // (measured: 64% or more, against 30% or less for the same string).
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
    return contrast < (multiple ? 20.0 : 8.0);
}

}  // namespace model110::detail
