#pragma once

#include "dsp/strikes.hpp"
#include "poly/ear.hpp"
#include "poly/evidence.hpp"

namespace model110::detail {

struct Heard {
    double hz = 0.0;        // 0: does not sound; below 0: it sounds, but how high cannot be told
    double sure = 0.0;      // how probably it sounds
    bool ambiguous = false; // or another string with the same target
};

// Which strings of a chord sound, and how high.
//   Every string may sound anywhere near its target. All places that some line
//   speaks for are considered; those are accepted, one after another, that are the
//   most believable given the ones already accepted, and all are asked once more.
//   What is said in one look is followed from look to look: a string is shown
//   when all looks so far say it sounds, and goes when they no longer do.
//   Strings with the same target cannot be told apart. They count as one voice.
class Chorus {
public:
    Chorus();
    void strings(const double* targets, std::size_t count) noexcept;
    void reset() noexcept;
    // Once per hop. loud: whether it was loud enough of late for a string to begin.
    void hear(const std::array<float, ringSize>& ring, std::uint64_t end, double rate, bool loud, bool strict = false) noexcept;
    const Heard& string(std::size_t i) const noexcept { return heard_[i]; }
    bool any() const noexcept;                                  // is any string shown?
    std::size_t window() const noexcept { return longWin_; }

private:
    using Ring = std::array<float, ringSize>;
    using Magnitudes = std::vector<float>;
    static constexpr std::size_t fftSize = 8192, bins = fftSize / 2, most = maxPolyStrings;
    double bin() const noexcept { return rate_ / static_cast<double>(fftSize); }
    double upper() const noexcept { return std::min(5300.0, rate_ * 0.44); }
    void setRate(double rate) noexcept;

    // A pitch at which a string of this target may sound, followed from look to look.
    struct Idea {
        bool alive = false;
        Note note{};
        double belief = 0.0, weight = 0.0;              // log odds of all looks together, the louder the more
        double level = 0.0;                             // how loud it was at its best, slowly forgotten
        double drift = 0.0, lean = 0.0;                 // cents: how far the pitch may be off (squared), where the readings pull
        double unsure = 4.0, jump = 0.0;                // cents: how sure the last reading was, how much they jump
        double ear = -7.0, earYoung = -7.0;             // what the ear said: of the last third of a second, of what came after the strike
        double quick = -3.0, slow = -3.0, best = -7.0;  // the mean of a tenth and of half a second, the highest of the quick one
        double fresh = 0.0;                             // the part of its lines that was new
        double loud = -60.0, share = 0.0, stay = 0.0;   // decibels: its strongest line, and beside the strongest of all; whether its lines are still there
        double lately = 0.0;                            // how loud they are at the very end of the look: 1 as before, 0 gone
        unsigned age = 0;                               // hops
        double sure = -9.0;                             // log odds that it sounds now
        std::array<float, 14> past{};                   // all this as the second stage sees it
    };
    static constexpr std::size_t ideas = 4;
    struct Voice {
        double target = 0.0, low = 0.0, high = 0.0;
        std::array<Idea, ideas> idea{};
        int shown = -1;                                 // the idea on display
    };
    // What may sound at one voice in one look: the ideas there are and new ones.
    struct Offer {
        static constexpr std::size_t most = Ear::choices + ideas;
        struct One {
            Note note{};
            int idea = -1;
            double prior = 0.0, look = 0.0, stay = 0.0;
            Evidence::Reading read{};
            Ear::Input in{};
        };
        std::array<One, most> one{};
        std::size_t count = 0, best = 0;
        bool in = false;                                // accepted
    };

    void view(const Ring& ring, std::size_t length) noexcept;
    void look(const Ring& ring, std::uint64_t start, std::size_t length, std::vector<float>& window, Magnitudes& out) noexcept;
    void judge(bool young) noexcept;
    void offer(const Voice& v, Offer& o) noexcept;
    double ask(std::size_t v, double& without) noexcept;
    std::size_t others(std::size_t v, Ear::Others& with) const noexcept;
    void remember(Voice& v, const Offer& o, bool young) noexcept;
    static double follow(Idea& d, double from, double to, double unsure) noexcept;
    void settle(bool loud) noexcept;

    std::array<Voice, most> voices_{};
    std::size_t count_ = 0, strings_ = 0;
    std::array<std::size_t, most> voiceOf_{};
    std::array<Heard, most> heard_{};

    double rate_ = 0.0;
    std::size_t least_ = 960, longWin_ = 4080, brief_ = 1800;
    Strikes strikes_{};
    std::uint64_t lastStrike_ = 0, answered_ = 0, first_ = 0, end_ = 0;
    double lastRise_ = 0.0;

    RealFft fft_{fftSize};
    std::vector<float> taper_, window_, longWindow_, briefWindow_;      // smooth windows: of any length, of the two usual ones
    Magnitudes now_, noise_, before_, room_, lately_;     // before the last strike; the quietest of the last three seconds; the very end
    Score score_{};
    Evidence evidence_{};
    std::array<Offer, most> offers_{};
    struct Past { std::uint64_t end = 0; Magnitudes level; };
    std::array<Past, 44> past_{};                       // every third hop of the last three seconds
    std::size_t hops_ = 0;
};

}  // namespace model110::detail
