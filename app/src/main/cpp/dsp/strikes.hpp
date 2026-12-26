#pragma once

#include "mono/yardstick.hpp"

namespace model110::detail {

// Strikes: moments when all bands of a sound rise together.
class Strikes {
public:
    using Ring = std::array<float, ringSize>;
    void setRate(double rate) noexcept;
    void reset(std::uint64_t from = 0) noexcept { next_ = from; frames_ = 0; }
    // The next one before `end`, if there is one: where it began and how much
    // rose (the mean of the logarithms). Call again until there is none.
    bool next(const Ring& ring, std::uint64_t end, std::uint64_t& at, double& rise) noexcept;
    std::uint64_t from() const noexcept { return next_; }               // here it goes on
    std::uint64_t heard() const noexcept { return next_ + window_; }    // up to here it looks next
    std::size_t step() const noexcept { return step_; }

private:
    static constexpr std::size_t bands = 8, history = 512;
    void frame(const Ring& ring, std::uint64_t start) noexcept;
    double rise(std::uint64_t i) const noexcept;

    double rate_ = 12000.0;
    std::size_t step_ = 60, window_ = 360, settling_ = 86;
    RealFft fft_{1024};
    std::vector<float> taper_ = std::vector<float>(1024), out_ = std::vector<float>(512);
    std::uint64_t next_ = 0, frames_ = 0;
    std::array<std::array<double, bands>, history> level_{};
    std::array<double, history> rise_{};
};

}  // namespace model110::detail
