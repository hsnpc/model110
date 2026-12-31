#pragma once

#include "dsp/strikes.hpp"
#include "mono/pitch_meter.hpp"
#include "mono/yardstick.hpp"

namespace model110::detail {

// The one place that decides which note sounds, in frequencies only.
//   A note begins with something new: sound that has just grown, at a strike or
//   gradually. What was there before, the room or strings still ringing, is no
//   news, however loud it is.
//   It is shown as soon as the new sound speaks clearly enough for it, and
//   everything heard since it began keeps counting for or against it.
//   It lasts as long as its own lines are heard.
class Listener {
public:
    Listener();
    void reset() noexcept;
    // Once per hop. loud: whether it was loud enough of late for a new note to begin.
    // strict: out of silence nothing begins by itself, like the hum of a machine.
    void hear(const std::array<float, ringSize>& ring, std::uint64_t end, double rate, bool loud = true, bool strict = false) noexcept;

    struct Note {
        double hz = 0.0;            // 0: no note
        double stiff = 0.0;
        std::uint64_t since = 0;    // where in the sound it began
        bool plucked = false;       // or did it come by itself?
    };
    const Note& note() const noexcept { return note_; }
    const PitchMeter& meter() const noexcept { return meter_; }

private:
    using Ring = std::array<float, ringSize>;
    static constexpr std::size_t fftSize = 8192, bins = fftSize / 2;
    using Magnitudes = std::vector<float>;

    double seconds(std::size_t samples) const noexcept { return static_cast<double>(samples) / rate_; }
    double bin() const noexcept { return rate_ / static_cast<double>(fftSize); }
    double upper() const noexcept { return std::min(5300.0, rate_ * 0.44); }
    void setRate(double rate) noexcept;

    void watch(const Ring& ring, std::uint64_t end) noexcept;

    // The spectrum of a stretch of sound, a steady tone reading the same whatever the length.
    void look(const Ring& ring, std::uint64_t start, std::size_t length, Magnitudes& out) noexcept;
    struct View {
        Magnitudes level, noise;
        std::size_t length = 0;
    };
    void view(View& v, const Ring& ring, std::uint64_t end, std::size_t length) noexcept;
    void present(const Ring& ring, std::uint64_t end) noexcept;
    void compare(Lines& x, const View& now, const Magnitudes& before) noexcept;
    double weigh(const Lines& x, const View& now) const noexcept;

    // The notes that some new sound could be, and how much speaks for each.
    struct Idea { double hz = 0.0, stiff = 0.0, sum = 0.0; };
    struct Case {
        static constexpr std::size_t most = 8;
        std::array<Idea, most> idea{};
        double weight = 0.0, heaviest = 0.0;    // of all looks together, of one
        std::uint64_t at = 0;       // where the new sound began
        double belief(std::size_t i) const noexcept { return weight > 0.0 && idea[i].hz > 0.0 ? idea[i].sum / weight : -9.0; }
        std::size_t best() const noexcept;
        // Probability that it is this note; often: how many times the same was
        // heard; nothing: how likely it is no note at all, one being even.
        double sure(std::size_t i, double often = 1.0, double nothing = 1.0) const noexcept;
    };
    void consider(Case& c, const Lines& x, double weight) noexcept;

    template <class Do> void onHarmonics(const Note& note, std::size_t length, Do&& act) const noexcept;
    void earlier(const Ring& ring, std::size_t length, Magnitudes& out) noexcept;
    void answer(const Ring& ring, std::uint64_t end, bool loud) noexcept;
    void live(const Ring& ring, std::uint64_t end) noexcept;
    void resume(const Ring& ring, std::uint64_t end, bool loud) noexcept;
    void creep(std::uint64_t end, bool loud, bool strict) noexcept;
    void adopt(const Case& c, std::size_t i, const Magnitudes& before, bool plucked) noexcept;
    void follow(const Ring& ring, std::uint64_t end) noexcept;

    double harmonic(double hz) const noexcept;
    bool remains(const Ring& ring, std::uint64_t end) noexcept;

    double rate_ = 0.0;
    std::size_t step_ = 60, least_ = 960, longWin_ = 4080;
    RealFft fft_{fftSize};
    std::vector<float> taper_, window_, longWindow_;     // smooth windows of the two usual lengths
    Strikes strikes_{};

    std::uint64_t lastStrike_ = 0;
    double lastRise_ = 0.0;
    bool strict_ = false;           // nothing begins without a strike
    bool trying_ = false;           // the last strike still waits for its answer
    std::uint64_t waiting_ = 0;     // until then
    Case trial_{};                  // everything heard since that strike
    Note struckOn_{};               // the note shown at that strike
    double wentOn_ = 1.0;           // and how probably it rang on untouched
    View now_{}, since_{};          // the last third of a second; only what came after the last strike
    const View* newest_ = &now_;

    Note note_{};
    bool living_ = false;           // a note is shown
    Case life_{};                   // everything heard since it began
    std::size_t mine_ = 0;          // which idea of life_ it is
    unsigned silent_ = 0;           // hops in which nothing was left of it
    std::uint64_t calm_ = 0;        // it was last heard here with no stroke in the look
    std::uint64_t over_ = 0;        // the last note was stopped here, and none has begun since
    PitchMeter meter_{};
    std::uint64_t struck_ = 0;      // the strike the meter knows of

    Magnitudes base_, room_, before_, was_, long_, noise_;  // before the shown note: just then, the quietest
    Magnitudes under_, stood_;      // before its first stroke: the quietest, and the loudest but for the strings of rang_
    std::array<Note, 4> rang_{};    // the strings struck since the last silence, the newest at the end: they may ring on
    Lines lines_{}, fresh_{}, heard_{};             // since something began, of late, everything but the room
    struct Past { std::uint64_t end = 0; double hz = 0.0; Magnitudes level; };  // hz: the note then shown
    std::array<Past, 44> past_{};   // every third hop of the last three seconds
    std::size_t hops_ = 0;
};

}  // namespace model110::detail
