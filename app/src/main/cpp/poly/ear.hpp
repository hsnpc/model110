#pragma once

#include "mono/yardstick.hpp"

namespace model110::detail {

// All clear lines of a sound that may hold several notes, against its noise and
// against what the room does by itself.
struct Score {
    static constexpr std::size_t most = 72;
    std::array<double, most> hz{}, size{}, novel{};     // novel: 1 where nothing was before the last strike
    std::array<double, most> upHz{}, upSize{};          // in the order of their frequencies
    std::array<std::uint8_t, most> rising{};            // the same in the order of their frequencies
    std::size_t count = 0;
    double top = 0.0, total = 0.0, plain = 0.0;         // the strongest line; sums of power and of size
    double seconds = 0.0, bin = 1.0, upper = 5300.0;
    double fill = 1.0;                                  // the part of the look that lies after the last strike
    std::vector<float> hidden;                          // how large a line could be there without being seen

    void find(const std::vector<float>& now, const std::vector<float>& noise, const std::vector<float>& room,
              const std::vector<float>& before, double binHz, double seconds, double upperHz);
    double glance(double at, double stiff) const noexcept;              // how much of a tone is there, without settling where exactly it lies

private:
    std::vector<float> grown_;
};

// One of the notes that sound, or might.
struct Note {
    static constexpr std::size_t orders = 32;
    double hz = 0.0, stiff = 0.0;
    std::array<std::int8_t, orders> line{};             // which line is its harmonic k + 1, -1: none
    double own = 0.0, news = 0.0;                       // its strongest line; the part of its lines that is new since the last strike
    double placeOf(double k) const noexcept { return hz * k * std::sqrt(1.0 + stiff * k * k); }
    // Which harmonic of it lies within two line widths of a place, 0: none.
    double at(double place, double seconds) const noexcept { const double k = std::floor(Yardstick::placeOf(hz, place, stiff) + 0.5); return k >= 1.0 && std::abs(placeOf(k) - place) * seconds < 2.0 ? k : 0.0; }
};

// What the lines of a sound say of a note beside others that are already accepted: how
// loud those are likely to be at each of its harmonics, and what is told of the note as
// a whole. The Reader goes by it. All of it is relative to the note, so every pitch is
// measured alike.
class Ear {
public:
    static constexpr std::size_t orders = 16, extras = 26, inputs = orders + extras;
    static constexpr std::size_t general = orders;                          // from here on what is said of the note as a whole
    static constexpr std::size_t evidence = inputs - 4;                     // what the evidence says (four)
    using Input = std::array<float, inputs>;
    using Others = std::array<const Note*, 8>;

    static void claim(const Score& x, Note& n) noexcept;                    // finds its lines and settles on them
    static double rough(const Score& x, const Note& n) noexcept;            // how much of it is there, at a glance
    static Note stiffened(const Score& x, const Note& n) noexcept;          // the same with the stiffness that suits its lines best
    static void describe(const Score& x, const Note& n, const Others& others, std::size_t count, Input& in) noexcept;
    // Are its lines still there, beyond noise and what the others sound at their places? Above 0: yes.
    static double remains(const Score& x, const Note& n, const Input& in, const std::vector<float>& now, const std::vector<float>& noise) noexcept;
    // Whether something hides the note wherever it would be seen, were it still as loud as this (decibels, its strongest line).
    static bool hidden(const Score& x, const Note& n, double loud) noexcept;
};

}  // namespace model110::detail
