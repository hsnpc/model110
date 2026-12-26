#include "poly/evidence.hpp"

namespace model110::detail {
namespace {

constexpr double perOctave = -10.0, wander = 13.0, scatter = 6.5;    // dB: how the harmonics of a string fall, and how much they stray from that
constexpr double firstLevel = -6.0, firstDoubt = 18.0;
constexpr double off = 1.0, wayOff = 4.0, wayOffShare = 0.25;        // cents a line may lie beside its place
constexpr double startDoubt = 4.0, blur = 0.05, pushed = 0.4;        // cents; line widths; how much two lines at one place push each other
constexpr double depth = 50.0, highest = 5000.0;
constexpr double grown = 0.10, grownBy = 2.3, stray = 2.2e-6;        // how often old sound grows; how often a line belongs to nobody
constexpr double perNat = 1200.0 / 0.6931471805599453;               // cents
constexpr double tolerance = 0.05;                                   // the part of all harmonics that is missing for no reason
const double priorOdds = -0.5 - std::log(100.0 / (startDoubt * 2.5066));
const double rootTwoPi = 0.91893853;

double decibels(double x) noexcept { return 20.0 * std::log10(x + 1e-12); }

// What it costs that a line is not there, and how it lowers the expectation; by
// how far (in standard deviations) what could be seen lies above what was expected.
struct Silence {
    static constexpr int size = 1024;
    std::array<float, size + 2> cost{}, pull{}, sure{};
    Silence() {
        for (int i = 0; i < size + 2; ++i) {
            const double z = i * 18.0 / size - 9.0, f = std::max(1e-13, 0.5 * std::erfc(-z * 0.7071067811865476)), w = (1.0 - tolerance) * f / ((1.0 - tolerance) * f + tolerance), r = 0.3989423 * std::exp(-0.5 * z * z) / f;
            const auto k = static_cast<std::size_t>(i);
            cost[k] = static_cast<float>(std::log((1.0 - tolerance) * f + tolerance)); pull[k] = static_cast<float>(r * w); sure[k] = static_cast<float>(std::clamp(r * (r + z), 0.0, 1.0) * w);
        }
    }
    static double at(const std::array<float, size + 2>& t, double z) noexcept { const double u = std::clamp((z + 9.0) * (size / 18.0), 0.0, static_cast<double>(size)); const auto i = static_cast<std::size_t>(u); return t[i] + (u - static_cast<double>(i)) * (t[i + 1] - t[i]); }
};
const Silence& silence() { static const Silence s; return s; }

const std::array<double, 512>& apart() noexcept {
    static const auto table = [] { std::array<double, 512> t{}; for (std::size_t k = 1; k < t.size(); ++k) t[k] = std::log2(static_cast<double>(k + 1) / static_cast<double>(k)); return t; }();
    return table;
}

// One string on its way up the spectrum.
struct Track {
    double hz = 0.0, stiff = 0.0, shift = 0.0;          // shift: cents
    double p00 = 0.0, p01 = 0.0, p11 = 0.0;             // doubt of shift and stiffness
    double level = 0.0, doubt = 0.0;                    // what the next harmonic is expected to be
    double at = 0.0, spread = 1.0, bend = 1.0;          // where it lies; root of all doubt about its level; the shift as a factor
    double lines = 0.0, power = 0.0;
    int k = 1;
    bool alive = true;
    double plain(double n) const noexcept { return hz * n * std::sqrt(1.0 + stiff * n * n); }
    void place() noexcept { at = plain(k) * bend; spread = std::sqrt(doubt + scatter * scatter); }
    void next() noexcept {
        // octaves from one harmonic to the next
        const double u = stiff * (2 * k + 1) / (1.0 + stiff * k * k), d = apart()[static_cast<std::size_t>(std::min(k, 511))] + 0.7213475204444817 * (u < 0.03 ? u * (1.0 - u * (0.5 - u * (1.0 / 3.0 - 0.25 * u))) : std::log1p(u));
        ++k;
        level += perOctave * d;
        doubt += wander * wander * d;
        place();
        alive = at <= highest;
    }
    void softer(double seen) noexcept {
        const double z = (seen - level) / spread, gain = doubt / (spread * spread);
        level -= gain * spread * Silence::at(silence().pull, z);
        doubt -= gain * doubt * Silence::at(silence().sure, z);
    }
    double unseen(double seen) const noexcept { return Silence::at(silence().cost, (seen - level) / spread); }
};

}  // namespace

void Evidence::listen(const std::vector<float>& now, const std::vector<float>& noise, const std::vector<float>& old, double binHz, double seconds) noexcept {
    bin_ = binHz; seconds_ = seconds; count_ = 0;
    const int n = static_cast<int>(now.size()), low = static_cast<int>(14.6 / bin_), high = std::min(n - 2, static_cast<int>(5200.0 / bin_));
    hidden_.assign(now.size(), static_cast<float>(-depth));
    const auto around = [n](const std::vector<float>& x, int b, int w) { double m = 0.0; for (int j = std::max(1, b - w); j <= std::min(n - 1, b + w); ++j) m = std::max(m, static_cast<double>(x[static_cast<std::size_t>(j)])); return m; };
    double big = 0.0;
    for (int i = low; i < high; ++i) big = std::max(big, static_cast<double>(now[static_cast<std::size_t>(i)]));
    std::array<std::pair<float, int>, 400> found; std::size_t c = 0;
    for (int i = low; i < high; ++i) {
        const auto k = static_cast<std::size_t>(i);
        if (!(now[k] > now[k - 1] && now[k] >= now[k + 1] && now[k] > 4.1f * noise[k] && now[k] > big * 1e-3)) continue;
        if (c < found.size()) found[c++] = {now[k], i};
        else if (auto least = std::min_element(found.begin(), found.end()); least->first < now[k]) *least = {now[k], i};
    }
    std::sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(c), [](const auto& p, const auto& q) { return p.first > q.first; });
    std::array<double, most> f, a; std::size_t m = 0;
    for (std::size_t r = 0; r < c && m < most; ++r) {
        const auto i = static_cast<std::size_t>(found[r].second);
        const double y0 = std::log(now[i - 1] + 1e-15), y1 = std::log(now[i] + 1e-15), y2 = std::log(now[i + 1] + 1e-15), x = (static_cast<double>(i) + 0.5 * (y0 - y2) / (y0 - 2.0 * y1 + y2)) * bin_;
        bool foot = false;
        for (std::size_t j = 0; j < m && !foot; ++j) { const double d = std::abs(f[j] - x) * seconds; foot = d < 1.3 || (d < 8.0 && now[i] < 1.6 * a[j] / (3.14159 * d * (d * d - 1.0))); }
        if (foot) continue;
        f[m] = x; a[m++] = now[i];
    }
    std::array<std::size_t, most> order; std::iota(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(m), std::size_t{0});
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(m), [&](std::size_t p, std::size_t q) { return f[p] < f[q]; });
    const int wide = std::max(1, static_cast<int>(0.7 / seconds / bin_)), narrow = std::max(1, static_cast<int>(0.47 / seconds / bin_ + 0.5));
    std::array<double, most> was{};
    top_ = 1e-7;
    for (std::size_t i = 0; i < m; ++i) { was[i] = std::max(1e-9, 1.25 * around(old, static_cast<int>(f[i] / bin_ + 0.5), wide)); top_ = std::max(top_, std::sqrt(std::max(0.0, a[i] * a[i] - 1.6 * was[i] * was[i]))); }
    for (std::size_t r = 0; r < m; ++r) {
        const std::size_t i = order[r];
        const double y = decibels(a[i] / top_), o = decibels(was[i] / top_);
        if (y < -depth) continue;
        const double d = y - o, before = (d > 0.0 ? std::log(grown / grownBy) - d / grownBy : std::log(0.12) + d / 8.0) - 1.386, by = std::log(stray * 5.78e-4 * (f[i] + 300.0)) - y / 8.6858896;
        hz_[count_] = f[i]; size_[count_] = y; nobody_[count_++] = std::max(before, by);
    }
    for (int b = std::max(1, static_cast<int>(10.0 / bin_)); b < high; ++b) { const double v = std::max(around(now, b, narrow), 4.1 * static_cast<double>(noise[static_cast<std::size_t>(b)])) / top_; if (v > 3.2e-3) hidden_[static_cast<std::size_t>(b)] = static_cast<float>(decibels(v)); }
}

double Evidence::of(const String* s, std::size_t n, Reading* out) const noexcept {
    std::array<Track, strings> t;
    n = std::min(n, t.size());
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        Track& a = t[i];
        a.hz = s[i].hz; a.stiff = s[i].stiff; a.p00 = startDoubt * startDoubt; a.p11 = s[i].doubt * s[i].doubt;
        a.level = firstLevel; a.doubt = firstDoubt * firstDoubt;
        a.place();
        sum += priorOdds;
    }
    for (std::size_t p = 0; p <= count_; ++p) {
        const bool end = p == count_;
        const double nu = end ? 1e9 : hz_[p], y = end ? 0.0 : size_[p];
        std::array<std::size_t, strings> who; std::size_t c = 0;
        std::array<double, strings> beside, doubt, lean, place;
        for (std::size_t i = 0; i < n; ++i) {
            Track& a = t[i];
            while (a.alive) {
                const double at = a.at, far = (nu - at) * seconds_;
                if (far < -2.5) break;
                const double k = a.k;
                const double j = perNat * 0.5 * k * k / (1.0 + a.stiff * k * k), me = perNat * blur / seconds_ / at, v = a.p00 + 2.0 * j * a.p01 + j * j * a.p11 + off * off + me * me, d = end ? 1e4 : perNat * std::log(nu / at), reach = std::max(3.5 * std::sqrt(v), 3.0 * wayOff);
                if (d < -reach) break;
                const bool mine = d < reach && std::abs(far) < 2.5;
                if (mine && p + 1 < count_ && std::abs(hz_[p + 1] - at) < std::abs(nu - at) && std::abs(hz_[p + 1] - at) * seconds_ < 2.5) break;
                if (mine) { who[c] = i; beside[c] = d; doubt[c] = v; lean[c] = j; place[c++] = at; break; }
                const auto b = static_cast<std::size_t>(at / bin_ + 0.5);
                const double seen = b < hidden_.size() ? hidden_[b] : 0.0;
                sum += a.unseen(seen);
                a.softer(seen);
                a.next();
            }
        }
        if (end || !c) continue;
        // Two lines that lie together push each other aside.
        for (std::size_t q = 0; q < c; ++q) for (std::size_t r = 0; r < c; ++r) if (r != q && std::abs(place[q] - place[r]) * seconds_ < 2.0) { const double g = pushed * perNat * (place[q] - place[r]) / place[q]; doubt[q] += g * g; }
        std::array<double, strings + 1> w; std::array<double, strings> quiet, near, away;
        double all = 0.0;
        for (std::size_t q = 0; q < c; ++q) { quiet[q] = t[who[q]].unseen(y); all += quiet[q]; }
        double best = w[c] = nobody_[p] + all;
        for (std::size_t q = 0; q < c; ++q) {
            const Track& a = t[who[q]];
            const double v = a.spread * a.spread, z = (y - a.level) * (y - a.level) / v, u = doubt[q] + wayOff * wayOff;
            near[q] = (1.0 - wayOffShare) * std::exp(-0.5 * beside[q] * beside[q] / doubt[q]) / std::sqrt(doubt[q]); away[q] = wayOffShare * std::exp(-0.5 * beside[q] * beside[q] / u) / std::sqrt(u);
            w[q] = all - quiet[q] - 0.5 * z - 0.5 * std::log(v) - 2.0 * rootTwoPi + std::log(near[q] + away[q] + 1e-300);
            best = std::max(best, w[q]);
        }
        double total = 0.0;
        for (std::size_t q = 0; q <= c; ++q) { w[q] = std::exp(w[q] - best); total += w[q]; }
        sum += best + std::log(total) - nobody_[p];
        for (std::size_t q = 0; q < c; ++q) {
            Track& a = t[who[q]];
            const double b = w[q] / total;
            Track mine = a, other = a;
            { const double k = mine.doubt / (mine.spread * mine.spread); mine.level += k * (y - mine.level); mine.doubt -= k * mine.doubt; }
            other.softer(y);
            const double l = b * mine.level + (1.0 - b) * other.level;
            a.doubt = b * (mine.doubt + (mine.level - l) * (mine.level - l)) + (1.0 - b) * (other.doubt + (other.level - l) * (other.level - l));
            a.level = l;
            const double u = doubt[q] + wayOff * wayOff, g = b * (near[q] / doubt[q] + away[q] / u) / (near[q] + away[q] + 1e-300), j = lean[q], h0 = a.p00 + j * a.p01, h1 = a.p01 + j * a.p11;
            a.shift += h0 * g * beside[q]; a.bend = std::exp(a.shift / perNat); a.stiff = std::clamp(a.stiff + h1 * g * beside[q], 0.0, 2e-2);
            a.p00 -= h0 * h0 * g; a.p01 -= h0 * h1 * g; a.p11 -= h1 * h1 * g;
            a.lines += b; a.power += b * std::exp(0.2302585 * y);
            a.next();
        }
    }
    if (out) for (std::size_t i = 0; i < n; ++i) { out[i].cents = t[i].shift + 0.5 * perNat * std::log((1.0 + t[i].stiff) / (1.0 + s[i].stiff)); out[i].unsure = std::sqrt(std::max(0.0, t[i].p00)); out[i].lines = t[i].lines; out[i].loud = 4.342945 * std::log(t[i].power + 1e-12); }
    return sum;
}

}  // namespace model110::detail
