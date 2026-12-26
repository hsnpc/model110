#pragma once

#include "analysis_context.hpp"
#include "poly/chorus.hpp"

namespace model110::detail {

// All strings of an instrument at once. The chorus decides in hertz which of them
// sound; here that is set against what they should be.
class PolyEngine {
public:
    PolyEngine(const AnalysisContext& context, const FrontEnd& input) : ctx_(context), input_(input) { configure(); }
    PolyEngine(const PolyEngine&) = delete;
    PolyEngine& operator=(const PolyEngine&) = delete;

    void configure() noexcept;      // after a change of the settings
    void reset() noexcept { chorus_.reset(); loud_ = 0.0; }
    // Every hop, also while muted: a string already ringing then shows at once.
    void analyse(Frame& result) noexcept;

private:
    const AnalysisContext& ctx_;
    const FrontEnd& input_;
    Chorus chorus_{};
    double loud_ = 0.0;             // how loud it was of late
    std::size_t count_ = 0;
    std::array<double, maxPolyStrings> targets_{};
};

}  // namespace model110::detail
