#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

// Magnitudes of a real signal.
class RealFft {
public:
    explicit RealFft(std::size_t n);
    void magnitudes(const float* x, float* out) noexcept;  // n samples in, n / 2 magnitudes out

private:
    std::size_t n_ = 0;
    std::vector<float> re_, im_, cos_, sin_;
    std::vector<std::uint32_t> swap_;
};

// The clear lines of a sound, set against what was there before.
struct Lines {
    static constexpr std::size_t most = 24;
    std::array<double, most> hz{}, size{}, spread{}, novel{};  // spread: 0.5 for a steady tone, towards 1 for a knock
                                                           // novel: 1 where nothing was before
    std::size_t count = 0;
    double top = 0.0, share = 0.0;      // the strongest line, new energy as a share of all energy
    double tonal = 0.0;                 // part of the new energy that lies in clear lines
    double seconds = 0.0, bin = 1.0, upper = 5300.0;
    std::vector<float> hidden;          // how large a line could be there without being seen

    // now, before: magnitudes at the same scale. noise: that of now. seconds: length of the window.
    void find(const std::vector<float>& now, const std::vector<float>& noise, const std::vector<float>& before,
              double binHz, double seconds, double upperHz);

private:
    std::vector<float> grown_;
};

// The noise at each place of a spectrum: the middle one of the values within 90 Hz.
void noiseOf(const std::vector<float>& now, double binHz, std::vector<float>& noise);

// How believable one note is as the explanation of a set of lines. The scale
// was learned from recorded notes of many instruments. It looks at the lines
// relative to the note only, so that every pitch is measured alike.
class Yardstick {
public:
    static constexpr std::size_t orders = 24, gaps = 8, exact = 12, inputs = 2 * orders + 2 * gaps + 28 + exact;
    struct Note { double hz = 0.0, stiff = 0.0, belief = -9.0; };
    using Input = std::array<float, inputs>;

    // Which harmonic of a note a line is, or 0 if it is none. Harmonic k of a
    // stiff string lies at k * hz * sqrt(1 + stiff * k * k).
    static double orderOf(double hz, double line, double stiff) noexcept;
    // The same without rounding: how many times as high it would lie on a string that is not stiff.
    static double placeOf(double hz, double line, double stiff) noexcept;
    static void settle(const Lines& x, double& hz, double& stiff) noexcept;
    static double belief(const Lines& x, double hz, double stiff) noexcept;  // log odds against "no such note"
    static Input describe(const Lines& x, double hz, double stiff) noexcept;
    // The notes worth asking about, found by a rough count of harmonics, the best first.
    static std::size_t propose(const Lines& x, std::array<Note, 16>& out) noexcept;
    static double rough(const Lines& x, double hz, double stiff) noexcept;
};

}  // namespace model110::detail
