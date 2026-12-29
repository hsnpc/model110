#include "poly/reader.hpp"

namespace model110::detail {

namespace {
#include "poly/reader_weights.inc"

constexpr int around = 6;           // so many places on either side of a harmonic are seen, in the look of the last moments every third one of nine

void scale(const std::vector<float>& size, std::vector<float>& to, double binHz, double upperHz) noexcept {
    const std::size_t end = std::min(size.size(), static_cast<std::size_t>(upperHz / binHz) + 12);
    for (std::size_t b = 0; b < end; ++b) to[b] = std::log10(size[b] + 1e-12f) / 3.0f;
}
}

Reader::Reader(std::size_t bins) : now_(bins), slow_(2 * bins), brief_(bins), before_(bins) {}

void Reader::lookAround(const std::vector<float>& slow, const std::vector<float>& brief, double binHz, double upperHz) noexcept {
    scale(slow, slow_, 0.5 * binHz, upperHz);
    scale(brief, brief_, binHz, upperHz);
}

void Reader::look(const std::vector<float>& now, const std::vector<float>& before, double binHz, double upperHz) noexcept {
    scale(now, now_, binHz, upperHz);
    scale(before, before_, binHz, upperHz);
}

double Reader::belief(const Score& x, const Note& n, const Ear::Others& others, std::size_t count, const Ear::Input& in) const noexcept {
    const float own = static_cast<float>(std::log10(n.own + 1e-12) / 3.0) - 1.0f;
    const auto level = [own](float size) { return std::min(1.25f, std::max(0.0f, size - own)); };
    std::array<float, first> a = firstBias;
    for (std::size_t k = 0; k < orders; ++k) {
        std::array<float, seen> s{};
        const double place = n.placeOf(static_cast<double>(k + 1)), there = n.line[k] >= 0 ? x.hz[static_cast<std::size_t>(n.line[k])] : place;
        if (there < x.upper) {
            const int b = static_cast<int>(there / x.bin + 0.5), c = static_cast<int>(2.0 * there / x.bin + 0.5);
            for (int d = std::max(-around, 1 - b); d <= around; ++d) s[static_cast<std::size_t>(d + around)] = level(now_[static_cast<std::size_t>(b + d)]);
            for (int d = std::max(-around, 1 - c); d <= around; ++d) s[static_cast<std::size_t>(d + 3 * around + 1)] = level(slow_[static_cast<std::size_t>(c + d)]);
            for (int d = -3; d <= 3; ++d) if (b + 3 * d > 0) s[static_cast<std::size_t>(d + 29)] = level(brief_[static_cast<std::size_t>(b + 3 * d)]);
        }
        if (place < x.upper) { const auto b = static_cast<std::size_t>(place / x.bin + 0.5); s[33] = level(std::max({before_[b - 1], before_[b], before_[b + 1]})); }
        double loudest = 0.0;       // of the others that have this harmonic too
        for (std::size_t o = 0; o < count; ++o)
            if (const double j = others[o]->own > loudest ? others[o]->at(place, x.seconds) : 0.0; j > 0.0) {
                loudest = others[o]->own;
                s[34] = static_cast<float>(1.0 / j);
                s[35] = level(static_cast<float>(std::log10(loudest + 1e-12) / 3.0));
            }
        s[36] = in[2 * orders + k];
        std::size_t at = 37;
        for (const double by : {-1.0 / 2.0, 1.0 / 2.0, -1.0 / 3.0, 1.0 / 3.0}) {
            if (const double between = n.placeOf(static_cast<double>(k + 1) + by); between > 15.0 && between < x.upper) { const auto b = now_.begin() + static_cast<std::ptrdiff_t>(between / x.bin + 0.5); s[at] = level(*std::max_element(b - 2, b + 3)); }
            ++at;
        }
        std::array<float, near> r;
        std::copy(std::begin(nearBias[k]), std::end(nearBias[k]), r.begin());
        for (std::size_t i = 0; i < seen; ++i) if (s[i] != 0.0f) for (std::size_t j = 0; j < near; ++j) r[j] += s[i] * nearWeight[i][j];
        std::array<float, told> t = toldBias;
        for (std::size_t i = 0; i < near; ++i) if (r[i] > 0.0f) for (std::size_t j = 0; j < told; ++j) t[j] += r[i] * toldWeight[i][j];
        for (std::size_t i = 0; i < told; ++i) if (t[i] > 0.0f) for (std::size_t j = 0; j < first; ++j) a[j] += t[i] * firstWeight[k * told + i][j];
    }
    for (std::size_t i = 0; i < whole; ++i) if (const float v = in[Ear::general + i]; v != 0.0f) for (std::size_t j = 0; j < first; ++j) a[j] += v * firstWeight[orders * told + i][j];
    std::array<float, last> z = lastBias;
    for (std::size_t i = 0; i < first; ++i) if (a[i] > 0.0f) for (std::size_t j = 0; j < last; ++j) z[j] += a[i] * lastWeight[i][j];
    float out = outBias;
    for (std::size_t j = 0; j < last; ++j) out += std::max(0.0f, z[j]) * outWeight[j];
    return out;
}

}  // namespace model110::detail
