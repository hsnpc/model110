#include "dsp/common.hpp"
#include <atomic>
#ifdef MODEL110_DEVICE_TRACE
#include "device_trace.hpp"
#endif

namespace model110 {

using detail::validate;
constexpr std::size_t spscCapacity = 65536;  // Power of two (~1.36 s @ 48 kHz mono).

// ============================================================================
// RealtimeTuner: Lock-Free SPSC Audio Ring + SeqLock Config & Frame Bridge
// ============================================================================
class RealtimeTuner::BridgeImpl {
public:
    explicit BridgeImpl(Config config)
        : tuner_(validate(config)), stagingConfig_(tuner_.config()) {}

    std::size_t writeAudioFloat(const float* interleavedPcm, std::size_t frames,
                                int channels, int selectedChannel) noexcept {
        if (!interleavedPcm || frames == 0 || channels < 1) return 0;
        const int chIdx = std::clamp(selectedChannel, 1, channels) - 1;
        std::size_t writePos = pcmWrite_.load(std::memory_order_relaxed);
        const std::size_t readPos = pcmRead_.load(std::memory_order_acquire);
        const std::size_t avail = spscCapacity - (writePos - readPos);
        const std::size_t toWrite = std::min(frames, avail);
        for (std::size_t i = 0; i < toWrite; ++i) {
            pcmRing_[(writePos + i) & (spscCapacity - 1)] =
                interleavedPcm[i * static_cast<std::size_t>(channels) + chIdx];
        }
        pcmWrite_.store(writePos + toWrite, std::memory_order_release);
        if (toWrite < frames) {
            droppedSamples_.fetch_add(frames - toWrite, std::memory_order_relaxed);
        }
        return toWrite;
    }

    std::size_t writeAudioInt16(const std::int16_t* interleavedPcm, std::size_t frames,
                                int channels, int selectedChannel) noexcept {
        if (!interleavedPcm || frames == 0 || channels < 1) return 0;
        const int chIdx = std::clamp(selectedChannel, 1, channels) - 1;
        std::size_t writePos = pcmWrite_.load(std::memory_order_relaxed);
        const std::size_t readPos = pcmRead_.load(std::memory_order_acquire);
        const std::size_t avail = spscCapacity - (writePos - readPos);
        const std::size_t toWrite = std::min(frames, avail);
        constexpr float inv32768 = 1.0f / 32768.0f;
        for (std::size_t i = 0; i < toWrite; ++i) {
            const std::int16_t s = interleavedPcm[i * static_cast<std::size_t>(channels) + chIdx];
            pcmRing_[(writePos + i) & (spscCapacity - 1)] = static_cast<float>(s) * inv32768;
        }
        pcmWrite_.store(writePos + toWrite, std::memory_order_release);
        if (toWrite < frames) {
            droppedSamples_.fetch_add(frames - toWrite, std::memory_order_relaxed);
        }
        return toWrite;
    }

    void updateConfig(Config config) {
        config = validate(config);
        const std::uint64_t seq = cfgSeq_.load(std::memory_order_relaxed);
        cfgSeq_.store(seq + 1, std::memory_order_release);  // Odd = writing
        stagingConfig_ = config;
        cfgSeq_.store(seq + 2, std::memory_order_release);  // Even = committed
    }

    void setMuted(bool muted) noexcept {
        desiredMuted_.store(muted, std::memory_order_release);
    }

    bool isMuted() const noexcept {
        return desiredMuted_.load(std::memory_order_acquire);
    }

    void requestReset() noexcept {
        resetRequested_.store(true, std::memory_order_release);
    }

    std::size_t processAvailable(std::size_t maxSamples) {
        if (resetRequested_.exchange(false, std::memory_order_acq_rel)) {
            pcmRead_.store(pcmWrite_.load(std::memory_order_acquire), std::memory_order_release);
            tuner_.reset();
            publishResetState();
        }

        const std::uint64_t latestCfgSeq = cfgSeq_.load(std::memory_order_acquire);
        if (latestCfgSeq != appliedCfgSeq_ && (latestCfgSeq & 1u) == 0u) {
            Config pulled;
            std::uint64_t s1 = 0, s2 = 0;
            do {
                s1 = cfgSeq_.load(std::memory_order_acquire);
                if (s1 & 1u) continue;
                pulled = stagingConfig_;
                s2 = cfgSeq_.load(std::memory_order_acquire);
            } while (s1 != s2 || (s1 & 1u));
            tuner_.updateConfig(pulled);
            appliedCfgSeq_ = s1;
        }

        tuner_.setMuted(desiredMuted_.load(std::memory_order_acquire));

        const std::size_t writePos = pcmWrite_.load(std::memory_order_acquire);
        std::size_t readPos = pcmRead_.load(std::memory_order_relaxed);
        const std::size_t avail = writePos - readPos;
        const std::size_t target = std::min(avail, maxSamples);
        if (target == 0) return 0;

        std::size_t remaining = target;
        while (remaining > 0) {
            const std::size_t offset = readPos & (spscCapacity - 1);
            const std::size_t chunk = std::min(remaining, spscCapacity - offset);
            tuner_.push(&pcmRing_[offset], chunk, &BridgeImpl::onFrameStatic, this);
            readPos += chunk;
            remaining -= chunk;
        }
        pcmRead_.store(readPos, std::memory_order_release);
        return target;
    }

    bool readLatestFrame(Frame& out) const noexcept {
        for (int attempt = 0; attempt < 8; ++attempt) {
            const std::uint64_t s1 = frameSeq_.load(std::memory_order_acquire);
            if (s1 == 0) return false;
            if (s1 & 1u) continue;
            const Frame copy = publishedFrame_;
            const std::uint64_t s2 = frameSeq_.load(std::memory_order_acquire);
            if (s1 == s2) {
                out = copy;
                lastReadFrameSeq_.store(copy.sequence, std::memory_order_relaxed);
                return true;
            }
        }
        return false;
    }

    std::size_t queuedSamples() const noexcept {
        const std::size_t w = pcmWrite_.load(std::memory_order_acquire);
        const std::size_t r = pcmRead_.load(std::memory_order_acquire);
        return w - r;
    }

    std::uint64_t droppedSamples() const noexcept {
        return droppedSamples_.load(std::memory_order_relaxed);
    }

private:
    static void onFrameStatic(const Frame& frame, void* userData) {
        static_cast<BridgeImpl*>(userData)->publishFrame(frame);
    }

    void publishFrame(const Frame& frame) noexcept {
        const bool incomingTracked = (frame.activeMode == Mode::mono)
            ? (frame.mono.detection == Detection::tracked)
            : std::any_of(frame.strings.begin(),
                          frame.strings.begin() + std::min(frame.stringCount, frame.strings.size()),
                          [](const Pitch& p) { return p.detection == Detection::tracked; });
        // Protect 1-2 hop ultra-high (D7..C8) tracked pings from being overwritten by a subsequent missing hop
        // inside a multi-hop worker batch before the 60 Hz WebView UI has polled it once (max 4 hops = ~95 ms)!
        if (!incomingTracked && !frame.muted &&
            frame.activeMode == Mode::mono &&
            publishedFrame_.activeMode == Mode::mono &&
            publishedFrame_.mono.detection == Detection::tracked &&
            publishedFrame_.sequence != 0 &&
            lastReadFrameSeq_.load(std::memory_order_relaxed) != publishedFrame_.sequence &&
            unreadTrackedHoldHops_ < 4u) {
            ++unreadTrackedHoldHops_;
#ifdef MODEL110_DEVICE_TRACE
            device_trace::frame(frame, false, queuedSamples(), droppedSamples());
#endif
            return;
        }
        unreadTrackedHoldHops_ = incomingTracked ? 0u : 4u;
        const std::uint64_t s = frameSeq_.load(std::memory_order_relaxed);
#ifdef MODEL110_DEVICE_TRACE
        device_trace::frame(frame, true, queuedSamples(), droppedSamples());
#endif
        frameSeq_.store(s + 1, std::memory_order_release);  // Odd = writing
        publishedFrame_ = frame;
        frameSeq_.store(s + 2, std::memory_order_release);  // Even = committed (>= 2)
    }

    void publishResetState() noexcept {
        unreadTrackedHoldHops_ = 0u;
        lastReadFrameSeq_.store(0, std::memory_order_relaxed);
        frameSeq_.store(0, std::memory_order_release);
    }

    Tuner tuner_;
    std::array<float, spscCapacity> pcmRing_{};
    alignas(64) std::atomic<std::size_t> pcmWrite_{0};
    alignas(64) std::atomic<std::size_t> pcmRead_{0};
    std::atomic<std::uint64_t> droppedSamples_{0};

    Config stagingConfig_{};
    std::atomic<std::uint64_t> cfgSeq_{0};
    std::uint64_t appliedCfgSeq_ = 0;

    std::atomic<bool> desiredMuted_{false};
    std::atomic<bool> resetRequested_{false};

    Frame publishedFrame_{};
    unsigned unreadTrackedHoldHops_ = 0;
    mutable std::atomic<std::uint64_t> lastReadFrameSeq_{0};
    alignas(64) std::atomic<std::uint64_t> frameSeq_{0};
};

RealtimeTuner::RealtimeTuner(Config config)
    : bridge_(std::make_unique<BridgeImpl>(config)) {}

RealtimeTuner::~RealtimeTuner() = default;

std::size_t RealtimeTuner::writeAudioFloat(const float* interleavedPcm, std::size_t frames,
                                           int channels, int selectedChannel) noexcept {
    return bridge_->writeAudioFloat(interleavedPcm, frames, channels, selectedChannel);
}

std::size_t RealtimeTuner::writeAudioInt16(const std::int16_t* interleavedPcm, std::size_t frames,
                                            int channels, int selectedChannel) noexcept {
    return bridge_->writeAudioInt16(interleavedPcm, frames, channels, selectedChannel);
}

std::size_t RealtimeTuner::processAvailable(std::size_t maxSamples) {
    return bridge_->processAvailable(maxSamples);
}

void RealtimeTuner::updateConfig(Config config) {
    bridge_->updateConfig(config);
}

void RealtimeTuner::setMuted(bool muted) noexcept {
    bridge_->setMuted(muted);
}

bool RealtimeTuner::isMuted() const noexcept {
    return bridge_->isMuted();
}

void RealtimeTuner::requestReset() noexcept {
    bridge_->requestReset();
}

bool RealtimeTuner::readLatestFrame(Frame& out) const noexcept {
    return bridge_->readLatestFrame(out);
}

std::size_t RealtimeTuner::queuedSamples() const noexcept {
    return bridge_->queuedSamples();
}

std::uint64_t RealtimeTuner::droppedSamples() const noexcept {
    return bridge_->droppedSamples();
}

}  // namespace model110
