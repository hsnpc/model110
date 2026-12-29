#pragma once

#include "dsp/strikes.hpp"
#include "poly/evidence.hpp"
#include "poly/reader.hpp"

namespace model110::detail {

// Every tone that sounds, however high and whatever makes it, followed over time.
// Nothing is known beforehand, unless it is told where the strings of an instrument
// are expected: there a tone is likelier than anywhere, elsewhere it is less likely,
// and only the strings are shown.
//   One look: every clear line may be one of the first twelve harmonics of a tone.
//   Beginning with those that were accepted a moment ago, the most believable are
//   accepted, one after another, beside the ones already accepted.
//   All looks: whatever was half believed once is followed from look to look as a
//   tone with a beginning. It is shown when all looks so far say that it sounds.
//   All the while: where tones were surely heard before, one is more likely to
//   sound again; the more such places there are, the less each of them says, and
//   after ten seconds one is worth half. That is learned from what is played, as
//   hertz, and from tones that have ended or during which something was struck, not
//   from one that merely rings.
// The room is what stayed as loud as it was while nothing was shown, or in the first
// second of all, for as long as it is still there. It is taken off.
class Crowd {
public:
    struct Shown { double hz = 0.0, sure = 0.0; bool known = true; int string = -1; };      // sure: how probably it sounds; known: the pitch is right within ten cents
    static constexpr std::size_t atOnce = 9;                                // so many tones together at most
    using Ring = std::array<float, ringSize>;

    // Where a string is expected, and how far it is followed once it is shown. In hertz.
    struct Reach { double from = 0.0, to = 0.0, low = 0.0, high = 0.0; };

    Crowd();
    void reset() noexcept;
    void expect(const std::array<Reach, maxPolyStrings>& strings, std::size_t count) noexcept;      // none: whatever sounds
    int expected(double hz) const noexcept;                                 // the string that is expected here, -1: none
    // Once per hop. loud: whether it was loud enough of late for a tone to begin.
    void hear(const Ring& ring, std::uint64_t end, double rate, bool loud) noexcept;
    std::size_t count() const noexcept { return shownCount_; }
    const Shown& tone(std::size_t i) const noexcept { return shown_[i]; }   // the surest first; no two within 40 cents or of the same string
    bool any() const noexcept { return shownCount_ > 0; }
    std::size_t window() const noexcept { return longWin_; }

private:
    using Magnitudes = std::vector<float>;
    enum class Look { usual, young };
    static constexpr std::size_t fftSize = 8192, bins = fftSize / 2;
    static constexpr std::size_t living = 40, newcomers = 24;               // so many tones are followed; so many new ones are asked about in one look
    static constexpr std::size_t facts = 26;                                // what the second stage is told
    static constexpr int deepest = 12;                                      // a line may be any harmonic up to this one
    static constexpr double hop = 1.0 / 42.0;                               // seconds
    double bin() const noexcept { return rate_ / static_cast<double>(fftSize); }
    double upper() const noexcept { return std::min(5300.0, rate_ * 0.44); }
    void setRate(double rate) noexcept;

    struct Tone {
        bool alive = false, shown = false;
        int string = -1;                                // which one it is: that which is expected here, or was when it was first shown; -1: none
        Note note{};
        double belief = 0.0, weight = 0.0;              // log odds of all looks together, the louder the more
        double level = 0.0;                             // how loud it was at its best, slowly forgotten
        double drift = 0.0, lean = 0.0;                 // cents: how far the pitch may be off (squared), where the readings pull
        double unsure = 4.0, jump = 0.0;                // cents: how sure the last reading was, how much they jump
        double ear = -7.0, earYoung = -7.0;             // what was heard: in the last third of a second, in what came after the strike
        double quick = -3.0, slow = -3.0, best = -7.0;  // the mean of a tenth and of half a second, the highest of the quick one
        double free = 0.0;                              // the part of its lines that no other tone has
        std::array<bool, 2> in{};                       // was it accepted in the last look of each kind?
        double fresh = 0.0;                             // the part of its lines that was new
        double loud = -60.0, share = 0.0, stay = 0.0;   // decibels: its strongest line, and beside the strongest of all; whether its lines are still there
        double whole = -110.0, most = -110.0;           // decibels: the mean of its first eight harmonics, now and at its best, slowly forgotten
        double lately = 0.0;                            // how loud they are at the very end of the look
        double proof = 0.0;                             // what the evidence says of it, in twenties of log odds
        unsigned age = 0;                               // hops
        unsigned silent = 0;                            // looks in a row without any line of its own
        double secure = 0.0;                            // seconds in which it was as good as certain
        double sure = -9.0;                             // log odds that it sounds now
        std::array<float, facts> past{};                // all this as the second stage sees it
    };
    // What may sound in one look: the tones there are and new places.
    struct Offer {
        Note note{};
        int tone = -1;
        double prior = 0.0, look = -7.0, ear = -7.0, stay = -1.0;
        Evidence::Reading read{};
        double proof = 0.0;                             // what the evidence says, in twenties of log odds
        Ear::Input in{};
        bool accepted = false;
        unsigned asOf = 0;                              // beside which company it was asked
        double total() const noexcept { return look + prior; }
    };
    struct Company { Ear::Others with{}; std::array<Evidence::String, Evidence::strings> set{}; std::size_t count = 0; double alone = 0.0; };
    struct Try { double hz = 0.0, stiff = 0.0, worth = 0.0; };

    bool changes(const Magnitudes& was, const Magnitudes& is, bool louder) const noexcept;
    void learnRoom(std::uint64_t until) noexcept;
    void view(const Ring& ring, std::size_t length) noexcept;
    void look(const Ring& ring, std::uint64_t start, std::size_t length, std::vector<float>& window, Magnitudes& out) noexcept;      // as finely as `out` has room for
    Offer& offer(const Note& n, int tone, double known) noexcept;
    void recall(Look which) noexcept;
    void search(bool everywhere) noexcept;
    Company company(const Offer* except) const noexcept;
    void ask(Offer& o, const Company& c) noexcept;
    bool taken(const Offer& o) const noexcept;
    void grow() noexcept;
    void again() noexcept;
    void judge(Look which) noexcept;
    Tone* begin(const Offer& a) noexcept;
    void remember(Look which) noexcept;
    double remembered(double hz) const noexcept;
    void learn(Tone& d) noexcept;
    static double follow(Tone& d, double from, double to, double unsure) noexcept;
    void relate(const Tone& t, double& under, double& order, double& louder, double& over, double& rival) const noexcept;
    void settle(bool loud) noexcept;
    void show(bool loud) noexcept;

    std::array<Reach, maxPolyStrings> reach_{};
    std::size_t strings_ = 0;
    std::array<Tone, living> tones_{};
    std::vector<Offer> offers_ = std::vector<Offer>(living + newcomers);
    std::size_t offered_ = 0;
    std::vector<Try> tries_;                            // places to look at, before all but the best are dropped
    unsigned version_ = 0;                              // of the accepted company
    struct Place { double hz = 0.0, trust = 0.0; std::uint64_t last = 0; };     // where tones were surely heard: how surely, 0 to 1, when for the last time
    double worth(const Place&) const noexcept;
    std::array<Place, 24> places_{};
    std::uint64_t learned_ = 0;                         // up to which strike
    std::array<Shown, atOnce> shown_{};
    std::size_t shownCount_ = 0;

    double rate_ = 0.0;
    std::size_t least_ = 960, longWin_ = 4080, brief_ = 1800, slowWin_ = 8160;
    Strikes strikes_{};
    std::uint64_t lastStrike_ = 0, answered_ = 0, first_ = 0, began_ = 0, end_ = 0;      // began_: the first sample that was not zero
    double lastRise_ = 0.0;

    RealFft fft_{fftSize}, slowFft_{2 * fftSize};
    std::vector<float> taper_, window_, longWindow_, briefWindow_, slowWindow_;      // smooth windows: of any length, of the usual ones
    Magnitudes now_, noise_, before_, room_, lately_, slow_;     // before the last strike; what is known of the room; the very end (learnRoom() borrows its place); the last 0.68 seconds, twice as fine
    Score score_{};
    Evidence evidence_{};
    Reader reader_{bins};
    struct Past { std::uint64_t end = 0; Magnitudes level; };
    std::array<Past, 44> past_{};                       // every third hop of the last three seconds
    std::size_t hops_ = 0;
};

}  // namespace model110::detail
