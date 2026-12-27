#pragma once

#include "analysis_context.hpp"
#include "poly/chorus.hpp"
#include "poly/crowd.hpp"

namespace model110::detail {

// All strings of an instrument at once. The chorus decides in hertz which of them
// sound; here that is set against what they should be. Without strings the crowd
// decides in hertz which tones sound, and only here they get their names.
class PolyEngine {
public:
    PolyEngine(const AnalysisContext& context, const FrontEnd& input) : ctx_(context), input_(input) { configure(); }
    PolyEngine(const PolyEngine&) = delete;
    PolyEngine& operator=(const PolyEngine&) = delete;

    void configure() noexcept;      // after a change of the settings
    void reset() noexcept;
    // Every hop, also while muted: a string already ringing then shows at once.
    void analyse(Frame& result) noexcept;

private:
    // Where a tone is on display: how high it was last, the semitone it goes by, and
    // for how many hops it has been gone (0: it sounds).
    static constexpr unsigned forgotten = 21;                   // half a second
    struct Place { double hz = 0.0, name = 0.0; unsigned gone = forgotten; };

    void strings(Frame& result) const noexcept;
    void tones(Frame& result) noexcept;
    void span(Frame& result, std::size_t window) const noexcept;
    Place* placeOf(double hz) noexcept;
    Place* freePlace() noexcept;

    const AnalysisContext& ctx_;
    const FrontEnd& input_;
    Chorus chorus_{};
    Crowd crowd_{};
    double loud_ = 0.0;             // how loud it was of late
    bool every_ = false;            // no strings: every tone is listened for
    std::size_t count_ = 0;
    std::array<double, maxPolyStrings> targets_{};
    std::array<Place, maxPolyStrings> places_{};
};

}  // namespace model110::detail
