#pragma once

#include "analysis_context.hpp"
#include "mono/mono_engine.hpp"
#include "poly/string_tracker.hpp"

namespace model110 {

// Coordinates capture and exactly one mode per hop: MONO is one listener, POLY
// follows the strings of a chord.
class Tuner::Impl {
public:
    explicit Impl(Config config);
    void updateConfig(Config next);
    const Config& config() const noexcept { return ctx_.config_; }
    void setMuted(bool muted) noexcept;
    bool isMuted() const noexcept { return muted_; }
    void reset();
    void push(const float* pcm, std::size_t count, const Receiver& receive);
    void push(const float* pcm, std::size_t count, FrameCallback callback, void* userData);

private:
    Frame analyse(double rms, double peak, bool clipped);
    void analyseStrings(Frame& result);
    void forgetStrings();

    detail::AnalysisContext ctx_;
    detail::FrontEnd input_;
    detail::MonoEngine mono_;
    detail::StringTracker strings_;
    bool useLowPolyWindow_ = false;
    bool muted_ = false;
    unsigned polyFreezeTailHops_ = 0;
    unsigned idleSilenceHops_ = 0;
};

}  // namespace model110
