#include "poly/ear.hpp"

namespace model110::detail {

namespace {
double whole(double x) noexcept { return static_cast<double>(static_cast<int>(x + 0.5)); }  // x >= 0
// How far, as a share of its frequency, a line may lie from harmonic k.
double slackAt(int k) noexcept {
    static const auto table = [] { std::array<double, Note::orders + 1> t{}; for (std::size_t i = 1; i < t.size(); ++i) t[i] = 0.012 / std::sqrt(static_cast<double>(i)) + 0.003; return t; }();
    return table[static_cast<std::size_t>(k)];
}
// Loudness on a scale the ear was taught with: 1 as loud as `of`, 0.5 a tenth of it.
float level(double size, double of) noexcept { return size > 0.01 * of ? static_cast<float>(std::min(1.25, 1.0 + 0.5 * std::log10(size / of))) : 0.0f; }
constexpr double sameNote = 14.0;       // cents
}

void Score::find(const std::vector<float>& now, const std::vector<float>& noise, const std::vector<float>& room,
                 const std::vector<float>& before, double binHz, double windowSeconds, double upperHz) {
    bin = binHz;
    seconds = windowSeconds;
    upper = upperHz;
    count = 0;
    top = total = plain = 0.0;
    const std::size_t n = now.size(), lo = static_cast<std::size_t>(13.0 / bin) + 1, hi = std::min(n - 2, static_cast<std::size_t>(upperHz / bin));
    std::vector<float>& grown = grown_;
    hidden.assign(n, 0.0f);
    grown.assign(n, 0.0f);
    for (std::size_t k = 1; k + 1 < n; ++k) {
        const float b = std::max(std::max(room[k - 1], room[k]), room[k + 1]);
        grown[k] = std::sqrt(std::max(0.0f, now[k] * now[k] - 1.6f * b * b));
        hidden[k] = std::max(b, 3.5f * noise[k]);
        if (k >= lo && k < hi) top = std::max(top, static_cast<double>(grown[k]));
    }
    if (top <= 0.0) return;
    constexpr std::size_t pool = 200;
    std::array<double, pool> f{}, a{};
    std::size_t c = 0;
    for (std::size_t k = lo; k < hi; ++k) {
        if (!(now[k] > now[k - 1] && now[k] >= now[k + 1]) || grown[k] <= 0.004 * top || grown[k] < hidden[k]) continue;
        std::size_t at = c < pool ? c++ : pool;
        if (at == pool) {
            at = static_cast<std::size_t>(std::min_element(a.begin(), a.end()) - a.begin());
            if (a[at] >= grown[k]) continue;
        }
        const double y0 = std::log(now[k - 1] + 1e-15), y1 = std::log(now[k] + 1e-15), y2 = std::log(now[k + 1] + 1e-15);
        f[at] = (static_cast<double>(k) + 0.5 * (y0 - y2) / (y0 - 2.0 * y1 + y2)) * bin;
        a[at] = grown[k];
    }
    // Strongest first. The foot of a strong line is not a line of its own.
    std::array<std::size_t, pool> order{};
    std::iota(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(c), std::size_t{0});
    std::sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(c), [&](std::size_t p, std::size_t q) { return a[p] > a[q]; });
    for (std::size_t i = 0; i < c && count < most; ++i) {
        const double x = f[order[i]], y = a[order[i]];
        bool foot = false;
        for (std::size_t j = 0; j < count && !foot; ++j) {
            const double d = std::abs(hz[j] - x) * seconds;
            foot = d < 1.3 || (d < 8.0 && y < 1.6 * size[j] / (0.5 * tau * d * (d * d - 1.0)));
        }
        if (foot) continue;
        const auto k = static_cast<std::size_t>(x / bin + 0.5);
        const double was = std::max({before[k - 1], before[k], before[k + 1]}), is = std::max(1e-15, static_cast<double>(now[k]));
        hz[count] = x;
        size[count] = y;
        novel[count++] = std::sqrt(std::max(0.0, 1.0 - 1.6 * was * was / (is * is)));
        total += y * y;
        plain += y;
    }
    std::iota(rising.begin(), rising.begin() + static_cast<std::ptrdiff_t>(count), std::uint8_t{0});
    std::sort(rising.begin(), rising.begin() + static_cast<std::ptrdiff_t>(count), [&](std::uint8_t p, std::uint8_t q) { return hz[p] < hz[q]; });
    for (std::size_t i = 0; i < count; ++i) { upHz[i] = hz[rising[i]]; upSize[i] = size[rising[i]]; }
}

double Score::glance(double at0, double stiff) const noexcept {
    static const auto less = [] { std::array<double, 17> t{}; for (std::size_t k = 1; k < t.size(); ++k) t[k] = std::pow(static_cast<double>(k), -0.35); return t; }();
    std::array<double, 17> found{}, place{};
    double own = 0.0;
    int last = 0;
    const auto begin = upHz.begin(), stop = begin + static_cast<std::ptrdiff_t>(count);
    auto from = begin;
    for (int k = 1; k <= 16; ++k) {
        const double at = at0 * k * std::sqrt(1.0 + stiff * k * k), slack = at * slackAt(k);
        place[static_cast<std::size_t>(k)] = at;
        if (at >= upper) break;
        while (from != stop && *from < at - slack) ++from;
        double best = 0.0;
        for (auto r = from; r != stop && *r < at + slack; ++r) {
            const double a = upSize[static_cast<std::size_t>(r - begin)], v = std::sqrt(a / top) * std::max(0.0, 1.0 - 0.3 * std::abs(*r - at) * seconds);
            if (v > best) { best = v; own = std::max(own, a); }
        }
        if (best > 0.0) { found[static_cast<std::size_t>(k)] = best * less[static_cast<std::size_t>(k)]; last = k; }
    }
    double sum = 0.0;
    for (int k = 1; k <= last; ++k) {
        const auto i = static_cast<std::size_t>(k);
        if (found[i] > 0.0) sum += found[i];
        else if (k <= 8 && hidden[static_cast<std::size_t>(place[i] / bin + 0.5)] < 0.05 * own) sum -= 0.12;
    }
    return sum;
}

namespace {
namespace chorus {
#include "poly/ear_weights.inc"
}
namespace crowd {
#include "poly/crowd_ear_weights.inc"
}

// What the other notes are likely to sound at the place `at` of a harmonic of n:
// as much as their harmonics beside it that n has no share in. gap: how far the
// nearest of theirs lies from it, 1 being out of reach.
double expected(const Score& x, const Note& n, double at, const Ear::Others& others, std::size_t count, double& gap) noexcept {
    double power = 0.0;
    gap = 1.0;
    for (std::size_t o = 0; o < count; ++o) {
        const Note& r = *others[o];
        const double j = whole(Yardstick::placeOf(r.hz, at, r.stiff));
        if (j < 1.0) continue;
        const double d = std::abs(r.placeOf(j) - at) * x.seconds;       // in line widths
        if (d > 2.0) continue;
        std::array<double, 2> size{}, away{};                           // of the nearest one below and above
        for (int s = 1; s <= 3 && (away[0] == 0.0 || away[1] == 0.0); ++s)
            for (const int side : {0, 1}) {
                const int z = static_cast<int>(j) + (side ? s : -s);
                if (away[side] > 0.0 || z < 1 || z > static_cast<int>(Note::orders)) continue;
                const double there = r.placeOf(z), m = whole(Yardstick::placeOf(n.hz, there, n.stiff));
                if ((m >= 1.0 && std::abs(n.placeOf(m) - there) * x.seconds < 1.5) || there >= x.upper) continue;
                const int q = r.line[static_cast<std::size_t>(z - 1)];
                size[side] = q >= 0 ? x.size[static_cast<std::size_t>(q)] : 0.5 * x.hidden[static_cast<std::size_t>(there / x.bin + 0.5)] + 0.002 * x.top;
                away[side] = s;
            }
        double e;
        if (away[0] > 0.0 && away[1] > 0.0) e = std::exp((std::log(size[0] + 1e-15) * away[1] + std::log(size[1] + 1e-15) * away[0]) / (away[0] + away[1]));
        else if (away[0] > 0.0 || away[1] > 0.0) e = away[0] > 0.0 ? size[0] : size[1];
        else { const int q = r.line[static_cast<std::size_t>(std::min<double>(j, Note::orders)) - 1]; e = q >= 0 ? x.size[static_cast<std::size_t>(q)] : 0.0; }
        power += e * e;
        gap = std::min(gap, 0.5 * d);
    }
    return std::sqrt(power);
}
}

// The same lines tell how high it is and how stiff the string, those that fit
// badly counting less.
void Ear::claim(const Score& x, Note& n) noexcept {
    const double usual = n.stiff;
    // Every line close enough to harmonic k, with how far it lies beside it as a share of the frequency.
    const auto each = [&](int last, const auto& use) {
        std::size_t r = 0;
        for (int k = 1; k <= last && r < x.count; ++k) {
            const double at = n.placeOf(k), slack = slackAt(k);
            while (r < x.count && x.hz[x.rising[r]] <= at * (1.0 - slack)) ++r;
            for (; r < x.count && x.hz[x.rising[r]] < at * (1.0 + slack); ++r) use(x.rising[r], k, x.hz[x.rising[r]] / at - 1.0, slack);
        }
    };
    for (int pass = 0; pass < 4; ++pass) {
        double w = 0.0, m = 0.0, q = 0.0, qq = 0.0, qm = 0.0;
        each(24, [&](std::size_t i, double k, double miss, double slack) {
            const double far = miss / slack, lean = 0.5 * k * k / (1.0 + n.stiff * k * k);
            const double v = std::sqrt(x.size[i] * x.top * k) * (pass ? (1.0 - far * far) * (1.0 - far * far) : 1.0);
            w += v;
            m += v * miss;
            q += v * lean;
            qq += v * lean * lean;
            qm += v * lean * miss;
        });
        if (w <= 0.0) break;
        const double keep = 100.0 * w, det = w * (qq + keep) - q * q, more = (w * (qm + keep * (usual - n.stiff)) - q * m) / det, next = std::clamp(n.stiff + more, 0.0, 4e-3);
        n.hz *= 1.0 + (m - q * (next - n.stiff)) / w;
        n.stiff = next;
    }
    n.line.fill(-1);
    n.own = 0.0;
    std::array<double, Note::orders> best{};
    double all = 0.0, fresh = 0.0;
    each(static_cast<int>(Note::orders), [&](std::size_t i, int k, double miss, double) {
        const double fit = x.size[i] / (1.0 + std::abs(miss) * n.placeOf(k) * x.seconds);
        if (auto& b = best[static_cast<std::size_t>(k) - 1]; fit > b) { b = fit; n.line[static_cast<std::size_t>(k) - 1] = static_cast<std::int8_t>(i); }
        n.own = std::max(n.own, x.size[i]);
    });
    for (const int i : n.line) if (i >= 0) { all += x.size[static_cast<std::size_t>(i)]; fresh += x.size[static_cast<std::size_t>(i)] * x.novel[static_cast<std::size_t>(i)]; }
    n.news = all > 0.0 ? fresh / all : 0.0;
}

double Ear::rough(const Score& x, const Note& n) noexcept {
    double sum = 0.0;
    int last = 0;
    for (int k = 1; k <= 16; ++k) if (n.line[static_cast<std::size_t>(k - 1)] >= 0) last = k;
    for (int k = 1; k <= last; ++k) {
        const int i = n.line[static_cast<std::size_t>(k - 1)];
        const double at = n.placeOf(k);
        if (i >= 0) sum += std::sqrt(x.size[static_cast<std::size_t>(i)] / x.top) * std::pow(k, -0.35) * std::max(0.0, 1.0 - 0.3 * std::abs(x.hz[static_cast<std::size_t>(i)] - at) * x.seconds);
        else if (k <= 8 && at < x.upper && x.hidden[static_cast<std::size_t>(at / x.bin + 0.5)] < 0.05 * n.own) sum -= 0.12;
    }
    return sum;
}

void Ear::describe(const Score& x, const Note& n, const Others& others, std::size_t count, Input& in) noexcept {
    in.fill(0.0f);
    if (n.own <= 0.0) return;
    // Harmonic by harmonic: how loud it is, how loud it could be there unseen, how
    // loud the others are likely to be there, how far their nearest line lies; how
    // far it lies from its place, how new it is. Then the lines half way and a third
    // of the way between, which would speak for a note an octave or a twelfth lower.
    float* const have = in.data(), *const hide = have + orders, *const rival = hide + orders, *const apart = rival + orders, *const miss = apart + orders, *const news = miss + exact, *const half = news + fresh, *const third = half + halves, *const g = in.data() + general;
    double mine = 0.0, minePlain = 0.0, free = 0.0, freePlain = 0.0, freeNew = 0.0, freeCount = 0.0, excess = 0.0, fits = 0.0, far = 0.0, missing = 0.0;
    std::array<bool, Score::most> taken{}, theirs{};
    // How many of the others were struck last, and how many rang on: one string struck alone brings all its harmonics along.
    double struck = 0.0;
    for (std::size_t o = 0; o < count; ++o) {
        struck += others[o]->news > 0.6;
        for (const int i : others[o]->line) if (i >= 0) theirs[static_cast<std::size_t>(i)] = true;
    }
    for (std::size_t k = 1; k <= Note::orders; ++k) {
        const double at = n.placeOf(static_cast<double>(k));
        const int i = n.line[k - 1];
        if (k > orders && i < 0) continue;
        double gap = 1.0;
        const double expect = expected(x, n, at, others, count, gap);
        if (i >= 0) {
            const auto u = static_cast<std::size_t>(i);
            const double a = x.size[u], off = x.hz[u] - at;
            taken[u] = true;
            mine += a * a;
            minePlain += a;
            if (expect <= 0.0) {    // nobody else sounds here
                free += a * a;
                freePlain += a;
                freeNew += a * x.novel[u];
                freeCount += 1.0;
                // How much closer to its place it lies than chance would have it.
                const double doubt = std::max(0.01, std::hypot(0.12 / x.seconds, 0.0007 * x.hz[u]) / n.hz), miles = off / n.hz / doubt, fit = std::log(0.1 + 0.36 * std::exp(-0.5 * miles * miles) / doubt);
                (fit > 0.0 ? fits : far) += std::abs(fit) * std::min(1.0, 2.0 * level(a, x.top));
            } else excess += std::sqrt(std::max(0.0, a * a - expect * expect)) / n.own;
            if (k <= orders) have[k - 1] = level(a, n.own);
            if (k <= exact) miss[k - 1] = static_cast<float>(std::min(1.0, std::abs(off) * x.seconds));
            if (k <= fresh) news[k - 1] = static_cast<float>(x.novel[u]);
        }
        if (k > orders) continue;
        const auto j = static_cast<std::ptrdiff_t>(at / x.bin + 0.5);
        double h = n.own;
        if (at < x.upper && j >= 4 && j + 4 < static_cast<std::ptrdiff_t>(x.hidden.size())) h = *std::max_element(x.hidden.begin() + j - 2, x.hidden.begin() + j + 3);
        hide[k - 1] = level(h, n.own);
        rival[k - 1] = level(expect, n.own);
        apart[k - 1] = static_cast<float>(gap);
        if (i < 0 && h < 0.1 * n.own) missing += 1.0 / static_cast<double>(k);
    }
    // What neither it nor the others explain.
    double beside = 0.0, below = 0.0, left = 0.0, leftPlain = 0.0;
    for (std::size_t i = 0; i < x.count; ++i) {
        if (taken[i] || theirs[i]) continue;
        left += x.size[i] * x.size[i];
        leftPlain += x.size[i];
        const double h = Yardstick::orderOf(0.5 * n.hz, x.hz[i], 4.0 * n.stiff), t = Yardstick::orderOf(n.hz / 3.0, x.hz[i], 9.0 * n.stiff);
        if (h > 0.0 && h < 2 * halves) { auto& v = half[static_cast<std::size_t>(h) / 2]; v = std::max(v, level(x.size[i], n.own)); }
        else if (t > 0.0 && t < 1.5 * halves) { auto& v = third[static_cast<std::size_t>(t) * 2 / 3]; v = std::max(v, level(x.size[i], n.own)); }
        else (x.hz[i] < n.hz ? below : beside) = std::max(x.hz[i] < n.hz ? below : beside, x.size[i]);
    }
    const std::array<double, extras - 4> all{
        level(n.own, x.top), mine / x.total, minePlain / x.plain, free / x.total, freePlain / x.plain, freeCount / 8.0,
        freePlain > 0.0 ? freeNew / freePlain : 0.0, n.news, excess / 4.0, fits / 16.0, far / 8.0, missing / 2.0,
        left / x.total, leftPlain / x.plain, level(below, n.own), level(beside, n.own), 0.125 * std::log2(std::max(1.0, n.hz * x.seconds)),
        n.stiff * 2000.0, struck / 8.0, (static_cast<double>(count) - struck) / 8.0, x.seconds / 0.34, x.fill};
    for (std::size_t e = 0; e < all.size(); ++e) g[e] = static_cast<float>(std::clamp(all[e], 0.0, 1.25));
}

double Ear::remains(const Score& x, const Note& n, const Input& in, const std::vector<float>& now, const std::vector<float>& noise) noexcept {
    double sum = 0.0, count = 0.0;
    for (int k = 1; k <= 12; ++k) {
        const double at = n.placeOf(k);
        const auto j = static_cast<std::size_t>(at / x.bin + 0.5);
        if (at >= x.upper || j + 1 >= now.size()) break;
        const float r = in[2 * orders + static_cast<std::size_t>(k) - 1];       // what the others are likely to sound here
        const double rival = r > 0.0f ? n.own * std::pow(10.0, 2.0 * (r - 1.0)) : 0.0;
        // The mean power of noise is 1.44 times that of its middle value.
        const double hum = 1.44 * noise[j] * noise[j], other = 2.0 * rival * rival, a = std::max({now[j - 1], now[j], now[j + 1]});
        const double told = std::log1p(a * a / (hum + other + 1e-18)) - 0.90;
        if (told < 0.0 && other > hum) continue;                    // drowned by another string: silence tells nothing
        sum += told;
        count += 1.0;
    }
    return count > 0.0 ? sum - 0.5 * std::sqrt(count) : 0.0;
}

Ear::Orders Ear::shared(const Score& x, const Note& r, const Note& n) noexcept {
    Orders o = 0;
    for (int k = 1; k <= 24; ++k) {
        const auto lies = [&](double at) { const double m = whole(Yardstick::placeOf(n.hz, at, n.stiff)); return m >= 1.0 && std::abs(n.placeOf(m) - at) < 1.5 / x.seconds + 0.002 * at; };
        if (r.line[static_cast<std::size_t>(k - 1)] < 0 || lies(r.placeOf(k))) o |= 1u << (k - 1);
    }
    return o;
}

Ear::Aside Ear::aside(const Score& x, const Note& n, const Others& others, const std::array<Orders, 8>& shared, std::size_t count) noexcept {
    Aside a = nobody;
    std::array<double, asides> low{}, high{};
    for (std::size_t o = 0; o < count; ++o) {
        const Note& r = *others[o];
        std::array<int, asides> order{};
        bool any = false;
        for (std::size_t k = 0; k < asides; ++k) {
            const double at = n.placeOf(static_cast<double>(k + 1)), j = whole(Yardstick::placeOf(r.hz, at, r.stiff));
            if (n.line[k] >= 0 && at < x.upper && j >= 1.0 && j <= 40.0 && std::abs(r.placeOf(j) - at) < std::max(2.0 / x.seconds, 0.012 * at)) { order[k] = static_cast<int>(j); any = true; }
        }
        if (!any) continue;
        // How far its own lines lie beside their places: a straight line over the square of the order, for its pitch and its stiffness.
        double w = 0.0, u = 0.0, uu = 0.0, c = 0.0, uc = 0.0;
        int lines = 0;
        for (int k = 1; k <= 24; ++k) if (!(shared[o] >> (k - 1) & 1u)) {
            const auto i = static_cast<std::size_t>(r.line[static_cast<std::size_t>(k - 1)]);
            const double at = r.placeOf(k), off = cents(x.hz[i], at), v = std::clamp(1.0 + 0.33 * std::log10(x.size[i] / r.own), 0.05, 1.0) / ((1e4 / (at * at) + 0.64) * (1.0 + 0.04 * off * off)), q = k * k;
            w += v;
            u += v * q;
            uu += v * q * q;
            c += v * off;
            uc += v * q * off;
            ++lines;
        }
        if (lines < 2) continue;
        const double slope = (w * uc - u * c) / (w * (uu + 400.0 * w) - u * u), start = (c - slope * u) / w;
        for (std::size_t k = 0; k < asides; ++k) if (order[k]) {
            const double at = r.placeOf(order[k]) * std::exp2((start + slope * order[k] * order[k]) / 1200.0);
            low[k] = low[k] > 0.0 ? std::min(low[k], at) : at;
            high[k] = std::max(high[k], at);
        }
    }
    for (std::size_t k = 0; k < asides; ++k) if (high[k] > 0.0) a[k] = static_cast<float>(cents(x.hz[static_cast<std::size_t>(n.line[k])], std::clamp(x.hz[static_cast<std::size_t>(n.line[k])], low[k], high[k])));
    return a;
}

void Ear::compare(const Score& x, const Note& n, const Aside& now, const Aside& lately, Input& in) noexcept {
    const double self = std::max(0.05, x.glance(n.hz, n.stiff));
    std::size_t a = general - rivals;
    for (const double r : {0.5, 1.0 / 3.0, 2.0, 3.0}) in[a++] = static_cast<float>(std::clamp(0.5 * x.glance(n.hz * r, n.stiff / (r * r)) / self, 0.0, 1.25));
    for (const float c : now) in[a++] = std::min(1.25f, std::abs(c) / 10.0f);
    double sum = 0.0, weight = 0.0;
    for (std::size_t k = 0; k < 3; ++k) if (lately[k] != none) { const double w = 1.0 - 0.1 * static_cast<double>(k); sum += w * std::log(0.5 + std::abs(lately[k])); weight += w; }
    in[a] = weight > 0.0 ? static_cast<float>(std::min(1.25, (sum / weight + 0.6931) / 3.5)) : 1.25f;
}

namespace {
// Two layers and a sum. A net with fewer inputs is one that is not told of rivals.
template <std::size_t inputs, std::size_t first, std::size_t second>
double net(const Ear::Input& in, const std::array<float, first>& bias1, const float (&weight1)[inputs][first], const std::array<float, second>& bias2,
           const float (&weight2)[first][second], const std::array<float, second>& weight3, float bias3) noexcept {
    constexpr std::size_t untold = Ear::inputs - inputs;
    std::array<float, first> a = bias1;
    for (std::size_t i = 0; i < inputs; ++i)
        if (const float x = in[i < Ear::general - Ear::rivals ? i : i + untold]; x != 0.0f) for (std::size_t j = 0; j < first; ++j) a[j] += x * weight1[i][j];
    std::array<float, second> b = bias2;
    for (std::size_t i = 0; i < first; ++i) if (a[i] > 0.0f) for (std::size_t j = 0; j < second; ++j) b[j] += a[i] * weight2[i][j];
    float out = bias3;
    for (std::size_t j = 0; j < second; ++j) out += std::max(0.0f, b[j]) * weight3[j];
    return out;
}
}

double Ear::belief(const Input& in) noexcept { return net(in, chorus::bias1, chorus::weight1, chorus::bias2, chorus::weight2, chorus::weight3, chorus::bias3); }
double Ear::beliefInCrowd(const Input& in) noexcept { return net(in, crowd::bias1, crowd::weight1, crowd::bias2, crowd::weight2, crowd::weight3, crowd::bias3); }

// The high harmonics are found only from about the right stiffness.
Note Ear::stiffened(const Score& x, const Note& n) noexcept {
    const auto fit = [&](const Note& m) {
        double sum = 0.0;
        for (std::size_t k = 1; k <= Note::orders; ++k) {
            if (m.line[k - 1] < 0) continue;
            const auto i = static_cast<std::size_t>(m.line[k - 1]);
            const double off = (x.hz[i] - m.placeOf(static_cast<double>(k))) * x.seconds / 0.35;
            sum += std::sqrt(x.size[i] / x.top) * (1.0 / (1.0 + off * off) - 0.25);
        }
        return sum;
    };
    Note best = n;
    double most = fit(n);
    if (n.hz < 500.0) for (const double guess : {0.0, 7e-5, 1.5e-4, 2.8e-4, 4.5e-4}) {
        Note m = n;
        m.stiff = guess;
        claim(x, m);
        if (const double f = fit(m); std::abs(cents(m.hz, n.hz)) <= sameNote && f > most) { most = f; best = m; }
    }
    return best;
}

std::size_t Ear::propose(const Score& x, double target, double low, double high, std::array<Note, choices>& out) noexcept {
    struct Try { Note n; double worth; };
    const auto worse = [](const Try& p, const Try& q) { return p.worth < q.worth; };
    std::array<Try, 12> pool{};
    std::array<double, 128> tried{};
    std::size_t c = 0, tries = 0;
    // Every line may be any harmonic of it.
    for (std::size_t i = 0; i < x.count; ++i)
        for (const double stiff : {0.0, 1.5e-4}) {
            const double r = Yardstick::placeOf(target, x.hz[i], stiff), reach = std::max(1.0, r * std::max(high / target - 1.0, 1.0 - low / target));
            for (double k = std::max(1.0, std::ceil(r - reach)); k <= std::min(20.0, r + reach); ++k) {
                if (stiff > 0.0 && (k < 5.0 || target > 700.0)) continue;
                const double hz = x.hz[i] / (k * std::sqrt(1.0 + stiff * k * k)), mark = stiff > 0.0 ? -hz : hz;
                if (hz < low || hz > high) continue;
                if (std::any_of(tried.begin(), tried.begin() + static_cast<std::ptrdiff_t>(tries), [&](double t) { return std::abs(t - mark) < 0.002 * hz; })) continue;
                if (tries < tried.size()) tried[tries++] = mark;
                Note n;
                n.hz = hz;
                n.stiff = stiff;
                claim(x, n);
                if (n.hz < low || n.hz > high || n.own <= 0.0) continue;
                const Try t{n, rough(x, n)};
                const auto end = pool.begin() + static_cast<std::ptrdiff_t>(c);
                auto same = std::find_if(pool.begin(), end, [&](const Try& p) { return std::abs(cents(p.n.hz, n.hz)) < sameNote; });
                if (same == end && c < pool.size()) { pool[c++] = t; continue; }
                if (same == end) same = std::min_element(pool.begin(), pool.end(), worse);
                if (t.worth > same->worth) *same = t;
            }
        }
    std::sort(pool.begin(), pool.begin() + static_cast<std::ptrdiff_t>(c), [&](const Try& p, const Try& q) { return worse(q, p); });
    c = std::min(c, out.size());
    for (std::size_t i = 0; i < c; ++i) out[i] = stiffened(x, pool[i].n);
    return c;
}

}  // namespace model110::detail
