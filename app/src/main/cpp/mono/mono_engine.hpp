#pragma once

#include "analysis_context.hpp"
#include "mono/listener.hpp"

namespace model110::detail {

// One note at a time. The listener decides in hertz which note sounds. Only
// here it gets its name: the nearest semitone, the nearest string of a preset,
// or the string the user has locked.
class MonoEngine {
public:
    MonoEngine(const AnalysisContext& context, const FrontEnd& input) : ctx_(context), input_(input) {}
    MonoEngine(const MonoEngine&) = delete;
    MonoEngine& operator=(const MonoEngine&) = delete;

    void reset() noexcept { listener_.reset(); target_ = loud_ = 0.0; }
    // Every hop, also while muted: a note already ringing then shows at once.
    void analyse(Frame& result) noexcept;

private:
    bool name(double hz) noexcept;

    const AnalysisContext& ctx_;
    const FrontEnd& input_;
    Listener listener_{};
    double loud_ = 0.0;     // how loud it was of late
    double target_ = 0.0;   // hertz the shown note should have; 0: nothing shown
    int string_ = -1;       // the preset string it belongs to
};

}  // namespace model110::detail
