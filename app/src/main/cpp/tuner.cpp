#include "engine.hpp"

namespace model110 {

using detail::validate;

Tuner::Impl::Impl(Config config)
    : ctx_(validate(config)), input_(ctx_.config_.sampleRate), mono_(ctx_, input_), poly_(ctx_, input_) {}

void Tuner::Impl::updateConfig(Config next) {
    next = validate(next);
    const bool rateChanged = next.sampleRate != ctx_.config_.sampleRate, modeChanged = next.mode != ctx_.config_.mode;
    if (rateChanged) input_.setSampleRate(next.sampleRate);
    ctx_.set(next);
    poly_.configure();
    if (rateChanged) reset();
    else if (modeChanged) {  // neither mode hears what sounds in the other
        mono_.reset();
        poly_.reset();
    }
}

Frame Tuner::Impl::analyse(const detail::Hop& hop) noexcept {
    Frame result;
    result.sequence = ++sequence_;
    result.inputSamples = result.centerSample = input_.inputSamples_;
    result.rms = hop.rms;
    result.rmsDbfs = detail::linearToDbfs(hop.rms);
    result.peakDbfs = detail::linearToDbfs(hop.peak);
    result.clipped = hop.clipped;
    result.muted = muted_;
    result.mode = result.activeMode = ctx_.config_.mode;
    detail::populateEmptyHarmonics(result.harmonics);
    if (ctx_.config_.mode == Mode::mono) mono_.analyse(result);
    else poly_.analyse(result);
    return result;
}

void Tuner::Impl::push(const float* pcm, std::size_t count, const Receiver& receive) {
    if ((!pcm && count) || !receive) throw std::invalid_argument("PCM buffer and receiver required");
    detail::Hop hop{};
    while (input_.consume(pcm, count, hop)) receive(analyse(hop));
}

void Tuner::Impl::push(const float* pcm, std::size_t count, FrameCallback callback, void* userData) {
    if ((!pcm && count) || !callback) throw std::invalid_argument("PCM buffer and callback required");
    detail::Hop hop{};
    while (input_.consume(pcm, count, hop)) callback(analyse(hop), userData);
}

void Tuner::Impl::reset() {
    input_.reset();
    sequence_ = 0;
    mono_.reset();
    poly_.reset();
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
