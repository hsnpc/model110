#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

// Which note was plucked last, judged only by the vibrations that grew at the
// pluck. Strings that were already ringing are subtracted, so their mixture
// cannot pass for the harmonics of a lower note that nobody played.
// Reads the analysis-rate ring only and knows nothing about the note tracker.
class GrowthJudge {
public:
    GrowthJudge();
    void reset() noexcept;
    // The note on display at the end of each hop, 0 for none.
    void heard(std::uint64_t end, double hz) noexcept { heard_[heardCount_++ % heard_.size()] = {end, hz}; }
    void observe(const std::array<float, ringSize>& ring, std::uint64_t end, double rate) noexcept;

    struct Verdict {
        double hz = 0.0;            // 0: nothing judged
        std::uint64_t serial = 0;
        std::uint64_t at = 0;       // where in the sound the pluck was
        double before = 0.0;        // note on display just before the pluck
        bool ringing = false;       // other notes were sounding before the pluck
        bool sudden = false;        // the sound began out of digital silence
        bool soft = false;          // clearly new, but without a sharp beginning
    };
    const Verdict& verdict() const noexcept { return verdict_; }
    // Share of what grew that a note explains, against the best explanation (0 to 1).
    double explains(double hz) const noexcept;

private:
    static constexpr std::size_t bands = 8, history = 512, fftSize = 8192, lines = 20;
    using Levels = std::array<double, bands>;
    void frame(const std::array<float, ringSize>& ring, std::uint64_t start) noexcept;
    double rise(std::uint64_t i) const noexcept;
    double look(const std::array<float, ringSize>& ring, std::uint64_t start, std::size_t window, std::vector<double>& out) noexcept;
    // False: clearly something new, but no single note explains it yet.
    bool judge(const std::array<float, ringSize>& ring, std::uint64_t pluck, std::size_t window, std::size_t wait) noexcept;
    struct Lines {
        std::array<double, lines> f{}, a{};
        std::size_t count = 0;
        std::vector<float> under;   // what was sounding before, as loud as it would be now
        double bin = 1.0;
        // A harmonic of this size would not be seen above what was there before.
        bool masked(double hz, double size) const noexcept;
    };
    // A note and how stiff its string is: harmonic k lies at k*hz*sqrt(1 + stiff*k*k).
    struct Guess { double hz = 0.0, stiff = 0.0, score = -9.0, explained = 0.0, total = -9.0, rest = 0.0; };
    Guess fit(const Lines& x) const noexcept;
    static Guess weigh(const Lines& x, double hz, double stiff) noexcept;
    static double orderOf(double hz, double line, double stiff) noexcept;
    struct Late { double share = 0.0, rise = 0.0; };
    Late later(const std::array<float, ringSize>& ring, std::uint64_t pluck, std::size_t window, std::size_t wait, double scale) noexcept;
    void withdraw() noexcept;
    double noteBefore(std::uint64_t pluck) const noexcept;
    double level(const std::vector<double>& spectrum, double hz) const noexcept;
    double settle(const std::vector<double>& spectrum, double hz) const noexcept;
    bool samePluckedAgain(double note, double candidate, double rise, double& now) const noexcept;
    static void transform(std::vector<double>& re, std::vector<double>& im) noexcept;

    double rate_ = 0.0;
    std::size_t step_ = 60, shortWin_ = 360, earlyWin_ = 1200, longWin_ = 2040;
    std::uint64_t next_ = 0, frames_ = 0, serial_ = 0;
    std::array<Levels, history> level_{};
    std::array<double, history> rise_{};
    struct Pending { std::uint64_t at = 0; double rise = 0.0; bool early = false, again = false; };
    double lastRise_ = 0.0;
    std::array<Pending, 8> pending_{};
    std::size_t pendingCount_ = 0;
    std::vector<double> re_, im_, sre_, sim_, after_, before_, grown_;
    Lines now_{}, named_{};      // what grew at the last look, and at the last verdict
    Guess best_{}, earlyGuess_{};
    std::vector<double> lateAfter_, lateBefore_;
    std::uint64_t ownPluck_ = 0, earlyPluck_ = 0;
    double ownRise_ = 0.0, early_ = 0.0;
    struct Shown { std::uint64_t end = 0; double hz = 0.0; };
    std::array<Shown, 64> heard_{};
    std::size_t heardCount_ = 0;
    Verdict verdict_{};
};

}  // namespace model110::detail
