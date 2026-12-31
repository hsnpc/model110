#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

// How high the shown note is, in hertz. The harmonics tell it together:
//   Tuning moves all of them alike. Every harmonic may also stand a little off
//   by itself and wander there, because strings are stiff, beat and share their
//   places with others; that is no tuning.
//   Between two beats a harmonic grows faint and its frequency runs away. What
//   it says then counts little.
//   The note rests, is being tuned, or is somewhere else all at once: struck
//   again after a turn of the peg, or in a slide. The three opinions are
//   followed side by side, and each counts as much as it is likely.
class PitchMeter {
public:
    static constexpr std::size_t most = 24;
    struct Harmonic { double hz = 0.0, size = 0.0, clear = 0.0; };  // clear: how far above noise and room

    // Harmonic k of the note lies at k * hz * sqrt(1 + stiff * k * k).
    void begin(double hz, double stiff, std::uint64_t from) noexcept;
    // Struck anew: only what comes after counts. Plucked, it may be tuned otherwise than before.
    void again(std::uint64_t from, bool plucked) noexcept { from_ = from; plucked_ = plucked_ || plucked; }
    void end() noexcept { reference_ = 0.0; }
    // A note begins, or begins once more, as loud as it likes: what was before tells nothing of its end.
    void anew() noexcept { trail_ = {}; known_ = 0; }
    // noise: magnitudes a line has to exceed, at bin width binHz, for a window of noiseWindow samples.
    void measure(const std::array<float, ringSize>& ring, std::uint64_t end, double rate, double upper,
                 const std::vector<float>& noise, double binHz, double noiseWindow) noexcept;

    bool running() const noexcept { return reference_ > 0.0; }
    double hz() const noexcept { return reference_ * std::exp2((at_[0] + at_[1]) / 1200.0); }
    const Harmonic& harmonic(std::size_t k) const noexcept { return harmonic_[k - 1]; }
    double place(std::size_t k) const noexcept;                     // where harmonic k lies, smoothed like the pitch
    std::size_t window() const noexcept { return length_; }         // samples listened to at once
    // What is left of late of the harmonics that this other note does not share: 1 all, 0 nothing.
    double left(double other) const noexcept;
    // Whether it was stopped: its harmonics fell together, further than beats take them, and did not come back.
    // under: what was there before it, like a hum, at bin width binHz.
    bool stopped(const std::vector<float>& under, double binHz) const noexcept;
    // Whether of late it rather sounds at this other pitch, out of reach from here.
    bool rather(const std::array<float, ringSize>& ring, std::uint64_t end, double rate, double upper, double other) const noexcept;
    // How probable it is that the note went on ringing through a strike untouched.
    // Listens to three stretches of this length: two that end at before, one that begins at after.
    // again: how many times as often as otherwise such a strike hits the same string.
    double wentOn(const std::array<float, ringSize>& ring, std::uint64_t before, std::uint64_t after, std::size_t length,
                  double rate, double upper, const std::vector<float>& noise, double binHz, double again) const noexcept;

private:
    static constexpr std::size_t states = most + 2;                 // pitch, stiffness, every harmonic's own offset
    using States = std::array<double, states>;
    struct Opinion {
        States at{};
        std::array<States, states> with{};                          // how unsure, and what hangs together
        double likely = 0.0, fit = 0.0;
        void see(std::size_t k, std::size_t n, double cents, double doubt) noexcept;
    };
    double reference_ = 0.0;                                        // hertz; everything else is cents beside it
    void blend() noexcept;                                          // what they say together
    std::array<Opinion, 3> opinion_{};                              // resting, being tuned, somewhere else
    bool plucked_ = false;                                          // since it was last measured
    States at_{};
    std::uint64_t from_ = 0, last_ = 0;
    std::size_t length_ = 0;
    double seconds_ = 0.0;                                          // the same in seconds
    std::array<double, most> strongest_{};
    std::array<Harmonic, most> harmonic_{};
    static constexpr std::size_t heard = 12;                        // harmonics that tell whether it was stopped
    static constexpr std::size_t before = 10, falling = 12, after = 9;  // hops in which it rings on, falls, stays away
    std::array<std::array<Harmonic, heard>, before + falling + after> trail_{};     // its harmonics in all these
    std::size_t known_ = 0;                                         // so many of them, the last ones, are of this note
};

}  // namespace model110::detail
