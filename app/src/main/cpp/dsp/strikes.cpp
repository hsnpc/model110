#include "dsp/strikes.hpp"

namespace model110::detail {

namespace {
constexpr std::array<double, 9> bandEdgesHz{0.0, 100.0, 200.0, 350.0, 600.0, 1000.0, 1700.0, 3000.0, 6000.0};
constexpr double least = 0.20;          // from here on it may be a strike; beats and room noise mostly stay below
}

void Strikes::setRate(double rate) noexcept {
    const auto samples = [&](double seconds) { return static_cast<std::size_t>(std::lround(rate * seconds)); };
    rate_ = rate;
    step_ = samples(0.005);
    window_ = samples(0.030);
    settling_ = 18 + samples(0.340) / step_;
}

// Energy of one short frame in eight bands.
void Strikes::frame(const Ring& ring, std::uint64_t start) noexcept {
    std::fill(taper_.begin(), taper_.end(), 0.0f);
    for (std::size_t i = 0; i < window_; ++i)
        taper_[i] = static_cast<float>(ring[(start + i) & (ringSize - 1)] * (0.5 - 0.5 * std::cos(tau * i / (window_ - 1.0))));
    fft_.magnitudes(taper_.data(), out_.data());
    const double wide = rate_ / 1024.0;
    std::array<double, bands> e{};
    std::size_t b = 0;
    for (std::size_t k = 1; k < out_.size(); ++k) {
        while (b + 1 < bands && k * wide > bandEdgesHz[b + 1]) ++b;
        e[b] += static_cast<double>(out_[k]) * out_[k];
    }
    level_[frames_ % history] = e;
}

// How much all bands rose together against 30 to 70 ms earlier.
double Strikes::rise(std::uint64_t i) const noexcept {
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

bool Strikes::next(const Ring& ring, std::uint64_t end, std::uint64_t& at, double& much) noexcept {
    while (next_ + window_ <= end) {
        frame(ring, next_);
        rise_[frames_ % history] = rise(frames_);
        ++frames_;
        next_ += step_;
        // The top of a rise, known as soon as three later frames are lower. Of the
        // very first moments nobody knows what was there before.
        if (frames_ < settling_) continue;
        const std::uint64_t i = frames_ - 4;
        much = rise_[i % history];
        if (much <= least) continue;
        bool top = true;
        for (std::uint64_t k = i - 14; k < frames_ && top; ++k) top = rise_[k % history] <= much;
        if (!top) continue;
        at = next_ - 6 * step_ + window_ / 2;
        return true;
    }
    return false;
}

}  // namespace model110::detail
