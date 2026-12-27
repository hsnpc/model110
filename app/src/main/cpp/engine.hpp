#pragma once

#include "analysis_context.hpp"
#include "mono/mono_engine.hpp"
#include "poly/poly_engine.hpp"

namespace model110 {

// Coordinates capture and exactly one mode per hop: MONO is one listener, POLY
// hears all strings at once, or without strings every tone there is.
class Tuner::Impl {
public:
    explicit Impl(Config config);
    void updateConfig(Config next);
    const Config& config() const noexcept { return ctx_.config_; }
    void setMuted(bool muted) noexcept { muted_ = muted; }
    bool isMuted() const noexcept { return muted_; }
    void reset();
    void push(const float* pcm, std::size_t count, const Receiver& receive);
    void push(const float* pcm, std::size_t count, FrameCallback callback, void* userData);

private:
    Frame analyse(const detail::Hop& hop) noexcept;

    detail::AnalysisContext ctx_;
    detail::FrontEnd input_;
    detail::MonoEngine mono_;
    detail::PolyEngine poly_;
    std::uint64_t sequence_ = 0;
    bool muted_ = false;
};

}  // namespace model110
