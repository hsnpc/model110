#include "mono/yardstick.hpp"


namespace model110::detail {

RealFft::RealFft(std::size_t n) : n_(n), re_(n / 2), im_(n / 2), cos_(n / 2), sin_(n / 2), swap_(n / 2) {
    const std::size_t m = n / 2;
    for (std::size_t i = 0; i < m; ++i) {
        cos_[i] = static_cast<float>(std::cos(tau * static_cast<double>(i) / static_cast<double>(n)));
        sin_[i] = static_cast<float>(-std::sin(tau * static_cast<double>(i) / static_cast<double>(n)));
        std::size_t r = 0;
        for (std::size_t b = 1, t = i; b < m; b <<= 1, t >>= 1) r = (r << 1) | (t & 1u);
        swap_[i] = static_cast<std::uint32_t>(r);
    }
}

void RealFft::magnitudes(const float* x, float* out) noexcept {
    const std::size_t m = n_ / 2;
    for (std::size_t i = 0; i < m; ++i) { re_[swap_[i]] = x[2 * i]; im_[swap_[i]] = x[2 * i + 1]; }
    for (std::size_t half = 1; half < m; half <<= 1) {
        const std::size_t step = m / half;  // twiddle e^(-pi i k / half) = table[k * n / (2 * half)]
        for (std::size_t k = 0; k < half; ++k) {
            const float c = cos_[k * step], s = sin_[k * step];
            for (std::size_t a = k; a < m; a += 2 * half) {
                const std::size_t b = a + half;
                const float xr = re_[b] * c - im_[b] * s, xi = re_[b] * s + im_[b] * c;
                re_[b] = re_[a] - xr; im_[b] = im_[a] - xi; re_[a] += xr; im_[a] += xi;
            }
        }
    }
    out[0] = std::abs(re_[0] + im_[0]);
    for (std::size_t k = 1; k < m; ++k) {
        const float ar = re_[k], ai = im_[k], br = re_[m - k], bi = -im_[m - k];
        const float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi), dr = 0.5f * (ar - br), di = 0.5f * (ai - bi);
        const float c = cos_[k], s = sin_[k];  // odd part is -i * d
        const float or_ = di * c + dr * s, oi = di * s - dr * c;
        out[k] = std::sqrt((er + or_) * (er + or_) + (ei + oi) * (ei + oi));
    }
}

void noiseOf(const std::vector<float>& now, double binHz, std::vector<float>& noise) {
    const auto n = static_cast<std::ptrdiff_t>(now.size()), reach = static_cast<std::ptrdiff_t>(90.0 / binHz), every = std::max<std::ptrdiff_t>(1, reach / 15);
    noise.resize(now.size());
    std::array<float, 64> near{};
    for (std::ptrdiff_t k = 0; k < n; k += 8) {
        std::size_t c = 0;
        for (std::ptrdiff_t j = k + 1 - reach; j <= k + 1 + reach && c < near.size(); j += every)
            if (j > 0 && j < n) near[c++] = now[static_cast<std::size_t>(j)];
        const auto middle = near.begin() + static_cast<std::ptrdiff_t>(c / 2);
        std::nth_element(near.begin(), middle, near.begin() + static_cast<std::ptrdiff_t>(c));
        std::fill(noise.begin() + k, noise.begin() + std::min(k + 8, n), *middle);
    }
}

void Lines::find(const std::vector<float>& now, const std::vector<float>& noise, const std::vector<float>& before,
                 double binHz, double windowSeconds, double upperHz) {
    bin = binHz;
    seconds = windowSeconds;
    upper = upperHz;
    count = 0;
    top = share = tonal = 0.0;
    const std::size_t n = now.size(), lo = static_cast<std::size_t>(13.0 / bin) + 1, hi = std::min(n - 2, static_cast<std::size_t>(upperHz / bin));
    std::vector<float>& grown = grown_;
    hidden.assign(n, 0.0f);
    grown.assign(n, 0.0f);
    for (std::size_t k = 1; k + 1 < n; ++k) {
        const float b = std::max(std::max(before[k - 1], before[k]), before[k + 1]);
        grown[k] = std::sqrt(std::max(0.0f, now[k] * now[k] - 1.6f * b * b));
        hidden[k] = std::max(b, 3.5f * noise[k]);
    }
    double all = 0.0, fresh = 0.0;
    for (std::size_t k = lo; k < hi; ++k) {
        all += static_cast<double>(now[k]) * now[k];
        fresh += static_cast<double>(grown[k]) * grown[k];
        top = std::max(top, static_cast<double>(grown[k]));
    }
    share = all > 0.0 ? fresh / all : 0.0;
    if (top <= 0.0) return;
    std::array<double, 64> f{}, a{};
    std::size_t c = 0;
    for (std::size_t k = lo; k < hi; ++k) {
        if (!(now[k] > now[k - 1] && now[k] >= now[k + 1]) || grown[k] <= 0.01 * top || grown[k] < hidden[k]) continue;
        std::size_t at = c < f.size() ? c++ : f.size();
        if (at == f.size()) {
            at = static_cast<std::size_t>(std::min_element(a.begin(), a.end()) - a.begin());
            if (a[at] >= grown[k]) continue;
        }
        const double y0 = std::log(now[k - 1] + 1e-15), y1 = std::log(now[k] + 1e-15), y2 = std::log(now[k + 1] + 1e-15);
        f[at] = (static_cast<double>(k) + 0.5 * (y0 - y2) / (y0 - 2.0 * y1 + y2)) * bin;
        a[at] = grown[k];
    }
    // Strongest first. The foot of a strong line is not a line of its own.
    std::array<std::size_t, 64> order{};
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
        const auto k = static_cast<std::ptrdiff_t>(x / bin + 0.5), d = std::max<std::ptrdiff_t>(1, std::lround(1.0 / (seconds * bin)));
        hz[count] = x;
        size[count] = y;
        novel[count] = std::min(1.0, y / std::max(1e-15, static_cast<double>(now[static_cast<std::size_t>(x / bin + 0.5)])));
        spread[count++] = k > d && k + d < static_cast<std::ptrdiff_t>(n) ? std::min(1.0, 0.5 * (now[static_cast<std::size_t>(k - d)] + now[static_cast<std::size_t>(k + d)]) / static_cast<double>(now[static_cast<std::size_t>(k)])) : 1.0;
        tonal += y * y;
    }
    tonal *= fresh > 0.0 ? 1.5 / (seconds * bin * fresh) : 0.0;
}

namespace {
constexpr std::size_t known = 512;
double whole(double x) noexcept { return static_cast<double>(static_cast<int>(x + 0.5)); }  // x >= 0
// How far, as a share of its frequency, a line may lie from harmonic k.
const std::array<double, known>& slack() noexcept {
    static const auto table = [] {
        std::array<double, known> t{};
        for (std::size_t k = 1; k < known; ++k) t[k] = 0.012 / std::sqrt(static_cast<double>(k)) + 0.003;
        return t;
    }();
    return table;
}
double slackAt(double k) noexcept { return slack()[std::min(known - 1, static_cast<std::size_t>(k))]; }
// How likely a line anywhere would lie near some harmonic.
double luckAt(double ratio) noexcept { const double n = std::max(1.0, whole(ratio)); return std::min(1.0, 2.0 * n * slackAt(n)); }
}

double Yardstick::orderOf(double hz, double line, double stiff) noexcept {
    const double r = line / hz;
    double k = whole(r), at = k;
    if (stiff > 0.0 && k >= 1.0) {
        k = whole(r / std::sqrt(1.0 + stiff * k * k));
        k = whole(r / std::sqrt(1.0 + stiff * k * k));
        at = k * std::sqrt(1.0 + stiff * k * k);
    }
    return k >= 1.0 && std::abs(r - at) < at * slackAt(k) ? k : 0.0;
}

double Yardstick::placeOf(double hz, double line, double stiff) noexcept {
    const double r = line / hz;
    return r * std::sqrt(2.0 / (1.0 + std::sqrt(1.0 + 4.0 * stiff * r * r)));
}

// Settle on the lines a note claims, high ones being the more exact and those
// that fit badly counting less. The same lines tell how stiff the string is.
void Yardstick::settle(const Lines& x, double& hz, double& stiff) noexcept {
    const double usual = stiff;
    for (int pass = 0; pass < 4; ++pass) {
        double w = 0.0, m = 0.0, q = 0.0, qq = 0.0, qm = 0.0;
        for (std::size_t i = 0; i < x.count; ++i) {
            const double k = orderOf(hz, x.hz[i], stiff);
            if (k <= 0.0) continue;
            const double bent = 1.0 + stiff * k * k;
            const double miss = x.hz[i] / (hz * k * std::sqrt(bent)) - 1.0, far = miss / slackAt(k), lean = 0.5 * k * k / bent;
            const double v = x.size[i] * k * (pass ? (1.0 - far * far) * (1.0 - far * far) : 1.0);
            w += v;
            m += v * miss;
            q += v * lean;
            qq += v * lean * lean;
            qm += v * lean * miss;
        }
        if (w <= 0.0) return;
        // Without high lines the stiffness stays as it was: a doubt of 0.15 % in
        // a line against one of 1.5e-4 in the stiffness.
        const double keep = 100.0 * w, det = w * (qq + keep) - q * q;
        const double more = (w * (qm + keep * (usual - stiff)) - q * m) / det;
        const double next = std::clamp(stiff + more, 0.0, 4e-3);
        hz *= 1.0 + (m - q * (next - stiff)) / w;
        stiff = next;
    }
}

namespace {
// 0 dB below the strongest line is 1, 40 dB and more is 0.
float level(double size, double top) noexcept {
    return size > 0.01 * top ? static_cast<float>(std::min(1.0, 1.0 + 0.5 * std::log10(size / top))) : 0.0f;
}
double orderWeight(int k) noexcept {
    static const auto table = [] {
        std::array<double, 17> t{};
        for (int i = 1; i <= 16; ++i) t[static_cast<std::size_t>(i)] = std::pow(i, 0.35);
        return t;
    }();
    return table[static_cast<std::size_t>(k)];
}
}

Yardstick::Input Yardstick::describe(const Lines& x, double hz, double stiff) noexcept {
    Input in{};
    double total = 0.0, plain = 0.0, mine = 0.0, plainMine = 0.0, strongest = 0.0, chance = 0.0, below = 0.0, beside = 0.0;
    double off = 0.0, wide = 0.0, unheard = 0.0, ownUnheard = 0.0, brandNew = 0.0;
    double lowFit = 0.0, highFit = 0.0, stray = 0.0;
    std::array<double, 4> every{}, plainEvery{};  // what lies in every 2nd ... 5th harmonic
    float* const miss = in.data() + inputs - exact;
    for (std::size_t i = 0; i < x.count; ++i) {
        const double a = x.size[i], p = a * a, k = orderOf(hz, x.hz[i], stiff);
        const double luck = luckAt(x.hz[i] / hz);
        const float l = level(a, x.top);
        total += p;
        plain += a;
        chance += p * luck;
        unheard += a * x.novel[i];
        // How much closer to a harmonic it lies than chance would have it.
        const double place = placeOf(hz, x.hz[i], stiff), near = std::max(1.0, whole(place)), space = hz * (1.0 + 2.0 * stiff * near * near) / std::sqrt(1.0 + stiff * near * near);
        const double doubt = std::max(0.01, std::hypot(0.12 / x.seconds, 0.0007 * x.hz[i]) / space), miles = (place - near) / doubt;
        const double fit = std::log(0.1 + 0.36 * std::exp(-0.5 * miles * miles) / doubt), heard = std::min(1.0, 2.0 * l);
        if (fit > 0.0) (near <= 8.0 ? lowFit : highFit) += heard * fit; else stray += heard;
        if (k > 0.0) {
            mine += p;
            plainMine += a;
            ownUnheard += a * x.novel[i];
            if (x.novel[i] > 0.97) brandNew += a;
            strongest = std::max(strongest, p);
            const double at = hz * k * std::sqrt(1.0 + stiff * k * k), far = (x.hz[i] / at - 1.0) / slackAt(k);
            off += a * far * far;
            wide += p * x.spread[i];
            const auto n = static_cast<std::size_t>(k);
            for (std::size_t q = 0; q < every.size(); ++q) if (n % (q + 2) == 0) { every[q] += p; plainEvery[q] += a; }
            if (n <= orders && l > in[n - 1]) {
                in[n - 1] = l;
                if (n <= exact) miss[n - 1] = static_cast<float>(std::min(1.0, std::abs(x.hz[i] - at) * x.seconds));  // 1: a whole line width
            }
            continue;
        }
        const double h = orderOf(0.5 * hz, x.hz[i], 4.0 * stiff), t = orderOf(hz / 3.0, x.hz[i], 9.0 * stiff);
        if (h > 0.0 && h < 2 * gaps) { auto& v = in[2 * orders + static_cast<std::size_t>(h) / 2]; v = std::max(v, l); }
        else if (t > 0.0 && t < 1.5 * gaps) { auto& v = in[2 * orders + gaps + static_cast<std::size_t>(t) * 2 / 3]; v = std::max(v, l); }
        else (x.hz[i] < hz ? below : beside) = std::max(x.hz[i] < hz ? below : beside, a);
    }
    for (std::size_t k = 1; k <= orders; ++k) {
        const double at = static_cast<double>(k) * hz * std::sqrt(1.0 + stiff * static_cast<double>(k * k));
        const auto j = static_cast<std::ptrdiff_t>(at / x.bin + 0.5);
        double h = x.top;
        if (at < x.upper && j >= 4 && j + 4 < static_cast<std::ptrdiff_t>(x.hidden.size()))
            h = *std::max_element(x.hidden.begin() + j - 2, x.hidden.begin() + j + 3);
        in[orders + k - 1] = level(h, x.top);
    }
    float* g = in.data() + 2 * orders + 2 * gaps;
    if (total <= 0.0) return in;
    chance /= total;
    g[0] = level(below, x.top);
    g[1] = level(beside, x.top);
    g[2] = static_cast<float>(mine / total);
    g[3] = static_cast<float>(plainMine / plain);
    g[4] = static_cast<float>((mine - strongest) / total);
    g[5] = static_cast<float>(chance);
    g[6] = static_cast<float>(0.125 * std::log2(std::max(1.0, hz * x.seconds)));
    g[7] = static_cast<float>(static_cast<double>(x.count) / Lines::most);
    g[8] = static_cast<float>(stiff * 2000.0);
    g[9] = static_cast<float>(x.share);
    g[10] = static_cast<float>(plainMine > 0.0 ? std::sqrt(off / plainMine) : 1.0);
    g[11] = static_cast<float>(mine > 0.0 ? wide / mine : 1.0);
    g[12] = static_cast<float>(x.spread[0]);
    g[13] = static_cast<float>(std::min(1.5, x.tonal));
    for (std::size_t q = 0; q < every.size(); ++q) {
        g[14 + q] = static_cast<float>(mine > 0.0 ? every[q] / mine : 0.0);
        g[18 + q] = static_cast<float>(mine > 0.0 ? plainEvery[q] / plainMine : 0.0);
    }
    // A new string brings lines where there were none, a beat only swells old ones.
    g[22] = static_cast<float>(unheard / plain);
    g[23] = static_cast<float>(mine > 0.0 ? ownUnheard / plainMine : 0.0);
    g[24] = static_cast<float>(mine > 0.0 ? brandNew / plainMine : 0.0);
    g[25] = static_cast<float>(std::min(1.0, lowFit / 24.0));
    g[26] = static_cast<float>(std::min(1.0, highFit / 24.0));
    g[27] = static_cast<float>(std::min(1.0, stray / 8.0));
    return in;
}

// A rough count of harmonics, only to choose which notes to look at closely.
double Yardstick::rough(const Lines& x, double hz, double stiff) noexcept {
    std::array<double, 17> have{};
    double total = 0.0, plain = 0.0, mine = 0.0, plainMine = 0.0, chance = 0.0, plainChance = 0.0, off = 0.0;
    for (std::size_t i = 0; i < x.count; ++i) {
        const double a = x.size[i], p = a * a, luck = luckAt(x.hz[i] / hz);
        total += p;
        plain += a;
        chance += p * luck;
        plainChance += a * luck;
        const double k = orderOf(hz, x.hz[i], stiff);
        if (k <= 0.0) continue;
        mine += p;
        plainMine += a;
        const double miss = (x.hz[i] / (hz * k * std::sqrt(1.0 + stiff * k * k)) - 1.0) / slackAt(k);
        off += a * miss * miss;
        if (k <= 16.0) have[static_cast<std::size_t>(k)] = std::max(have[static_cast<std::size_t>(k)], std::sqrt(a / x.top));
    }
    chance *= 0.5 / total;
    plainChance *= 0.5 / plain;
    double sum = 0.6 * std::max(0.0, (mine / total - chance) / (1.0 - chance)) + 0.6 * std::max(0.0, (plainMine / plain - plainChance) / (1.0 - plainChance));
    int first = 0, last = 0;
    for (int k = 1; k <= 16; ++k)
        if (have[static_cast<std::size_t>(k)] > 0.0) {
            if (!first) first = k;
            last = k;
            sum += have[static_cast<std::size_t>(k)] / orderWeight(k);
        }
    for (int k = 1; k <= std::min(8, last); ++k)
        if (have[static_cast<std::size_t>(k)] <= 0.0) {
            const auto j = static_cast<std::size_t>(k * hz / x.bin + 0.5);
            const bool seen = j < x.hidden.size() && k * hz < x.upper && x.hidden[j] < 0.05 * x.top;
            sum -= (k < first ? 0.05 : 0.20) * (seen ? 1.0 : 0.25);
        }
    return sum - 0.04 * std::min(1.0, stiff * 2e4) - (plainMine > 0.0 ? 0.3 * off / plainMine : 0.0);
}

std::size_t Yardstick::propose(const Lines& x, std::array<Note, 16>& out) noexcept {
    std::array<Note, 24> pool{};
    std::size_t n = 0;
    std::array<double, 512> tried{};
    std::size_t tries = 0;
    const auto offer = [&](double hz, double stiff) noexcept {
        const double mark = stiff > 0.0 ? -hz : hz;  // the lines of one note all lead to the same place
        for (std::size_t i = 0; i < tries; ++i)
            if (std::abs(tried[i] - mark) < 0.002 * hz) return;
        if (tries < tried.size()) tried[tries++] = mark;
        settle(x, hz, stiff);
        const Note note{hz, stiff, rough(x, hz, stiff)};
        std::size_t at = n;
        for (std::size_t i = 0; i < n && at == n; ++i)
            if (std::abs(cents(pool[i].hz, hz)) < 30.0) at = i;
        if (at == n && n < pool.size()) { pool[n++] = note; return; }
        if (at == n) at = static_cast<std::size_t>(std::min_element(pool.begin(), pool.end(), [](const Note& p, const Note& q) { return p.belief < q.belief; }) - pool.begin());
        if (note.belief > pool[at].belief) pool[at] = note;
    };
    for (std::size_t s = 0; s < std::min<std::size_t>(x.count, 12); ++s)
        for (int d = 1; d <= 20; ++d)
            for (const double stiff : {0.0, 1.5e-4}) {
                const double c = x.hz[s] / (d * std::sqrt(1.0 + stiff * d * d));
                if (c < minAnalysisHz || c > maxAnalysisHz || (d > 8 && c < 60.0) || (stiff > 0.0 && (d < 5 || c > 700.0))) break;
                offer(c, stiff);
            }
    const auto better = [](const Note& p, const Note& q) { return p.belief > q.belief; };
    const auto rank = [&] { std::sort(pool.begin(), pool.begin() + static_cast<std::ptrdiff_t>(n), better); };
    rank();
    n = std::min(n, out.size());
    // Upper harmonics are found only from about the right stiffness.
    for (std::size_t i = 0; i < n; ++i) {
        Note best = pool[i];
        best.belief = belief(x, best.hz, best.stiff);
        for (const double guess : {0.0, 8e-5, 1.6e-4, 2.8e-4}) {
            double hz = pool[i].hz, stiff = guess;
            settle(x, hz, stiff);
            if (std::abs(cents(hz, pool[i].hz)) > 30.0 || std::abs(stiff - best.stiff) < 5e-6) continue;
            const double b = belief(x, hz, stiff);
            if (b > best.belief) best = {hz, stiff, b};
        }
        pool[i] = best;
    }
    rank();
    std::copy_n(pool.begin(), n, out.begin());
    return n;
}

namespace {
#include "mono/yardstick_weights.inc"
}

double Yardstick::belief(const Lines& x, double hz, double stiff) noexcept {
    const Input in = describe(x, hz, stiff);
    std::array<float, first> a = bias1;
    for (std::size_t i = 0; i < inputs; ++i)
        if (in[i] != 0.0f) for (std::size_t j = 0; j < first; ++j) a[j] += in[i] * weight1[i][j];
    std::array<float, second> b = bias2;
    for (std::size_t i = 0; i < first; ++i)
        if (a[i] > 0.0f) for (std::size_t j = 0; j < second; ++j) b[j] += a[i] * weight2[i][j];
    float out = bias3;
    for (std::size_t j = 0; j < second; ++j) out += std::max(0.0f, b[j]) * weight3[j];
    return out;
}

}  // namespace model110::detail
