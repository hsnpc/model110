#include "engine.hpp"

namespace model110 {

using detail::computeLowPolyWindow;
using detail::validate;

Tuner::Impl::Impl(Config config)
    : ctx_(validate(config)),
      input_(ctx_.config_.sampleRate),
      mono_(ctx_, input_),
      strings_(ctx_.config_),
      useLowPolyWindow_(computeLowPolyWindow(ctx_.config_)) {}

void Tuner::Impl::updateConfig(Config next) {
    next = validate(next);
    const bool rateChanged = next.sampleRate != ctx_.config_.sampleRate;
    const Config& was = ctx_.config_;
    const bool modeChanged = next.mode != was.mode;
    const bool aimChanged = modeChanged || next.inputProfile != was.inputProfile ||
        next.stringCount != was.stringCount || next.lockedTargetHz != was.lockedTargetHz;
    if (rateChanged) input_.setSampleRate(next.sampleRate);
    ctx_.config_ = next;
    ctx_.gate_ = std::pow(10.0, next.gateDbfs / 20.0);
    useLowPolyWindow_ = computeLowPolyWindow(next);
    strings_.updateConfig(next);
    if (rateChanged) reset();
    else {
        if (modeChanged) mono_.clearMonoTrackState();
        if (aimChanged) mono_.forgetFaded();
    }
}

void Tuner::Impl::setMuted(bool muted) noexcept {
    if (muted && !muted_) {
        ctx_.attackHoldHops_ = 0;
        strings_.lostSignal();
        mono_.clearMonoTrackState();
        mono_.forgetFaded();
    }
    muted_ = muted;
}

void Tuner::Impl::push(const float* pcm, std::size_t count, const Receiver& receive) {
    if ((!pcm && count) || !receive) throw std::invalid_argument("PCM buffer and receiver required");
    detail::Hop hop{};
    while (input_.consume(pcm, count, hop)) receive(analyse(hop.rms, hop.peak, hop.clipped));
}

void Tuner::Impl::push(const float* pcm, std::size_t count, FrameCallback callback, void* userData) {
    if ((!pcm && count) || !callback) throw std::invalid_argument("PCM buffer and callback required");
    detail::Hop hop{};
    while (input_.consume(pcm, count, hop)) callback(analyse(hop.rms, hop.peak, hop.clipped), userData);
}

void Tuner::Impl::reset() {
    input_.reset();
    strings_.reset();
    ctx_.sequence_ = 0;
    ctx_.short_.reset();
    ctx_.middle_.reset();
    ctx_.long_.reset();
    ctx_.ultra_.reset();
    ctx_.streamLive_ = false;
    ctx_.prevRms_ = ctx_.envRms_ = ctx_.envMusicalRms_ = ctx_.ambientEnvRms_ = ctx_.prevHighBandRms_ = ctx_.prevShortHiRms_ = ctx_.prevMusicalSpecRms_ = ctx_.prevCleanSpecRms_ = ctx_.lastBgNoiseRatio_ = 0.0;
    ctx_.onsetActiveHops_ = 0;
    polyFreezeTailHops_ = 0;
    ctx_.attackHoldHops_ = 0;
    idleSilenceHops_ = 0;
    ctx_.liveSignalHops_ = 0;
    mono_.reset();
}

Tuner::Tuner(Config config) : impl_(std::make_unique<Impl>(config)) {}
Tuner::~Tuner() = default;

void Tuner::push(const float* pcm, std::size_t count, const Receiver& receive) {
    impl_->push(pcm, count, receive);
}

void Tuner::push(const float* pcm, std::size_t count, FrameCallback callback, void* userData) {
    impl_->push(pcm, count, callback, userData);
}

void Tuner::updateConfig(Config config) {
    impl_->updateConfig(config);
}

const Config& Tuner::config() const noexcept {
    return impl_->config();
}

void Tuner::setMuted(bool muted) noexcept {
    impl_->setMuted(muted);
}

bool Tuner::isMuted() const noexcept {
    return impl_->isMuted();
}

void Tuner::reset() {
    impl_->reset();
}

}  // namespace model110
