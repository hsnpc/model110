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
};

// How believable it is that a note sounds together with others that are already
// accepted. Learned from passages of recorded notes with several of them at once.
// It sees only what is relative to the note, so every pitch is measured alike.
// Two listeners ask it, each with weights of its own: the chorus, which knows the
// strings, and the crowd, which knows nothing beforehand and is told of rivals too.
class Ear {
public:
    static constexpr std::size_t orders = 16, exact = 10, fresh = 8, halves = 8, extras = 26, asides = 5, rivals = 4 + asides + 1;
    static constexpr std::size_t inputs = 4 * orders + exact + fresh + 2 * halves + rivals + extras;
    static constexpr std::size_t general = inputs - extras;
    static constexpr std::size_t evidence = inputs - 4;                     // what the evidence says (four)
    using Input = std::array<float, inputs>;
    using Others = std::array<const Note*, 8>;
    // How many cents the first lines of a note lie beside the harmonics of the others there. Where those are is
    // foretold from their other lines: one that two tones share tells of neither. none: nobody else sounds there, or
    // too few lines are left to foretell from.
    using Aside = std::array<float, asides>;
    using Orders = std::uint32_t;                                           // a bit for each of the first 24 harmonics
    static constexpr float none = 1e3f;
    static constexpr Aside nobody{none, none, none, none, none};

    static void claim(const Score& x, Note& n) noexcept;                    // finds its lines and settles on them
    static double rough(const Score& x, const Note& n) noexcept;            // how much of it is there, at a glance
    static Note stiffened(const Score& x, const Note& n) noexcept;          // the same with the stiffness that suits its lines best
    static void describe(const Score& x, const Note& n, const Others& others, std::size_t count, Input& in) noexcept;
    static Orders shared(const Score& x, const Note& r, const Note& n) noexcept;                // which harmonics of r lie on one of n, or have no line
    static Aside aside(const Score& x, const Note& n, const Others& others, const std::array<Orders, 8>& shared, std::size_t count) noexcept;
    // The rivals: how well the lines would suit another tone instead, an octave or a twelfth below or above. And how
    // exactly they lie on the others' harmonics, now and of late: a string of its own is hardly ever quite in tune.
    static void compare(const Score& x, const Note& n, const Aside& now, const Aside& lately, Input& in) noexcept;
    static double belief(const Input& in) noexcept;                         // log odds, for the chorus: whatever is said of rivals counts nothing
    static double beliefInCrowd(const Input& in) noexcept;                  // log odds, for the crowd
    // Are its lines still there, beyond noise and what the others sound at their places? Above 0: yes.
    static double remains(const Score& x, const Note& n, const Input& in, const std::vector<float>& now, const std::vector<float>& noise) noexcept;

    static constexpr std::size_t choices = 3;
    // The places where a string of this target could sound, the best first.
    static std::size_t propose(const Score& x, double target, double low, double high, std::array<Note, choices>& out) noexcept;
};

}  // namespace model110::detail
