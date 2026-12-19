#include "tuner.hpp"
#include "tone_synth.hpp"

#include <jni.h>
#include <oboe/Oboe.h>

#include <algorithm>
#include <array>
#include <atomic>
#ifdef MODEL110_DEVICE_TRACE
#include "device_trace.hpp"
#endif
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace model110;

bool extractJsonString(const std::string& json, const char* key, std::string& out) {
    const std::string pattern = std::string("\"") + key + "\"";
    auto pos = json.find(pattern);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pattern.size());
    if (pos == std::string::npos) return false;
    const auto q1 = json.find('"', pos + 1);
    if (q1 == std::string::npos) return false;
    const auto q2 = json.find('"', q1 + 1);
    if (q2 == std::string::npos) return false;
    out = json.substr(q1 + 1, q2 - q1 - 1);
    return true;
}

bool extractJsonNumber(const std::string& json, const char* key, double& out) {
    const std::string pattern = std::string("\"") + key + "\"";
    auto pos = json.find(pattern);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pattern.size());
    if (pos == std::string::npos) return false;
    const char* start = json.c_str() + pos + 1;
    char* endPtr = nullptr;
    const double val = std::strtod(start, &endPtr);
    if (endPtr == start || !std::isfinite(val)) return false;
    out = val;
    return true;
}

bool extractJsonNumberArray(const std::string& json, const char* key, std::vector<double>& out) {
    const std::string pattern = std::string("\"") + key + "\"";
    auto pos = json.find(pattern);
    if (pos == std::string::npos) return false;
    pos = json.find('[', pos + pattern.size());
    if (pos == std::string::npos) return false;
    const auto close = json.find(']', pos + 1);
    if (close == std::string::npos) return false;

    out.clear();
    const char* cur = json.c_str() + pos + 1;
    const char* limit = json.c_str() + close;
    while (cur < limit) {
        while (cur < limit && (*cur == ' ' || *cur == '\t' || *cur == '\n' || *cur == '\r' || *cur == ',')) {
            ++cur;
        }
        if (cur >= limit) break;
        char* endPtr = nullptr;
        const double v = std::strtod(cur, &endPtr);
        if (endPtr == cur || !std::isfinite(v)) break;
        out.push_back(v);
        cur = endPtr;
    }
    return true;
}

Config parseConfigJson(const std::string& json, const Config& base) {
    Config next = base;
    std::string strVal;
    if (extractJsonString(json, "mode", strVal)) {
        next.mode = (strVal == "poly") ? Mode::poly : Mode::mono;
    }
    if (extractJsonString(json, "inputProfile", strVal)) {
        next.inputProfile = (strVal == "pickup") ? InputProfile::pickup : InputProfile::mic;
    }
    if (extractJsonString(json, "noiseSuppression", strVal)) {
        next.noiseSuppression = (strVal == "strong") ? NoiseSuppression::strong : NoiseSuppression::standard;
    }
    if (extractJsonString(json, "responseMode", strVal)) {
        next.responseMode = (strVal == "fast")   ? ResponseMode::fast
                          : (strVal == "stable") ? ResponseMode::stable
                                                 : ResponseMode::standard;
    }
    double numVal = 0.0;
    if (extractJsonNumber(json, "referenceHz", numVal)) next.referenceHz = numVal;
    if (extractJsonNumber(json, "gateDbfs", numVal)) next.gateDbfs = numVal;
    if (extractJsonNumber(json, "lockedTargetHz", numVal)) next.lockedTargetHz = std::max(0.0, numVal);
    if (extractJsonNumber(json, "monoSnapRangeCents", numVal)) next.monoSnapRangeCents = std::max(0.0, numVal);

    std::vector<double> targets;
    if (extractJsonNumberArray(json, "targetsHz", targets)) {
        const std::size_t maxAllowed = (next.mode == Mode::mono) ? maxMonoStrings : maxPolyStrings;
        next.targetsHz.fill(0.0);
        next.stringCount = std::min(targets.size(), maxAllowed);
        for (std::size_t i = 0; i < next.stringCount; ++i) {
            next.targetsHz[i] = targets[i];
        }
        if (next.mode == Mode::poly && next.stringCount < 2) {
            next.mode = Mode::mono;
        }
    }
    return next;
}

const char* modeToJson(Mode m) noexcept {
    return (m == Mode::poly) ? "POLY" : "MONO";
}

// Fast stack-buffered JSON builder (eliminates per-poll std::ostringstream & std::locale allocations)
struct StackJsonWriter {
    char buf[8192];
    std::size_t len = 0;

    void appendRaw(const char* s) noexcept {
        if (!s || len >= sizeof(buf) - 1) return;
        const std::size_t n = std::strlen(s);
        const std::size_t copyN = std::min(n, sizeof(buf) - 1 - len);
        std::memcpy(buf + len, s, copyN);
        len += copyN;
        buf[len] = '\0';
    }

    void appendChar(char c) noexcept {
        if (len < sizeof(buf) - 1) {
            buf[len++] = c;
            buf[len] = '\0';
        }
    }

    void appendFmt(const char* fmt, ...) noexcept {
        if (len >= sizeof(buf) - 1) return;
        va_list args;
        va_start(args, fmt);
        const int w = std::vsnprintf(buf + len, sizeof(buf) - len, fmt, args);
        va_end(args);
        if (w > 0) {
            const std::size_t added = std::min<std::size_t>(static_cast<std::size_t>(w), sizeof(buf) - 1 - len);
            len += added;
        }
    }

    void appendNum(double v) noexcept {
        if (!std::isfinite(v)) {
            appendRaw("0");
            return;
        }
        const std::size_t start = len;
        appendFmt("%.7g", v);
        // Ensure decimal point is always '.' regardless of device C locale
        for (std::size_t i = start; i < len; ++i) {
            if (buf[i] == ',') buf[i] = '.';
        }
    }
};

void appendPitchJson(StackJsonWriter& w, const Pitch& p) noexcept {
    const bool valid = (p.detection == Detection::tracked);
    const char* st = valid ? "tracked" : (p.detection == Detection::ambiguous ? "ambiguous" : "missing");
    w.appendRaw("{\"status\":\"");
    w.appendRaw(st);
    w.appendRaw("\",\"targetHz\":");
    if (p.targetHz > 0.0) w.appendNum(p.targetHz);
    else w.appendRaw("null");
    if (valid) {
        w.appendRaw(",\"hz\":");
        w.appendNum(p.hz);
        w.appendRaw(",\"cents\":");
        w.appendNum(p.cents);
    } else {
        w.appendRaw(",\"hz\":null,\"cents\":null");
    }
    w.appendChar('}');
}

void serializeFrameJson(const Frame& f, StackJsonWriter& w) noexcept {
    w.len = 0;
    w.buf[0] = '\0';
    const bool monoActive = (f.activeMode == Mode::mono);

    w.appendFmt("{\"sequence\":%llu,\"mode\":\"%s\",\"activeMode\":\"%s\",\"rmsDbfs\":",
                static_cast<unsigned long long>(f.sequence),
                modeToJson(f.mode),
                modeToJson(f.activeMode));
    w.appendNum(f.rmsDbfs);
#ifdef MODEL110_DEVICE_TRACE
    if (const int token = device_trace::poll(f)) w.appendFmt(",\"traceSession\":%d", token);
#endif
    w.appendRaw(",\"peakDbfs\":");
    w.appendNum(f.peakDbfs);
    w.appendRaw(",\"clarity\":");
    w.appendNum(f.clarity);
    w.appendFmt(",\"clipped\":%s,\"muted\":%s,\"matchedString\":%d,\"mono\":",
                f.clipped ? "true" : "false",
                f.muted ? "true" : "false",
                f.matchedString);
    if (monoActive) appendPitchJson(w, f.mono);
    else w.appendRaw("null");

    w.appendRaw(",\"harmonics\":[");
    if (monoActive) {
        for (std::size_t i = 0; i < harmonicCount; ++i) {
            if (i) w.appendChar(',');
            const auto& h = f.harmonics[i];
            const bool valid = (h.detection == Detection::tracked);
            w.appendFmt("{\"order\":%u,\"status\":\"%s\",\"targetHz\":",
                        static_cast<unsigned>(h.order),
                        valid ? "tracked" : "missing");
            if (h.targetHz > 0.0) w.appendNum(h.targetHz);
            else w.appendRaw("null");
            if (valid) {
                w.appendRaw(",\"hz\":");
                w.appendNum(h.hz);
                w.appendRaw(",\"cents\":");
                w.appendNum(h.cents);
                w.appendRaw(",\"amplitude\":");
                w.appendNum(h.amplitude);
                w.appendRaw(",\"confidence\":");
                w.appendNum(h.confidence);
                w.appendRaw(",\"phaseRad\":");
                w.appendNum(h.phaseRad);
            } else {
                w.appendRaw(",\"hz\":null,\"cents\":null,\"amplitude\":null,\"confidence\":0,\"phaseRad\":0");
            }
            w.appendChar('}');
        }
    }
    w.appendRaw("],\"strings\":[");
    if (!monoActive) {
        for (std::size_t i = 0; i < f.stringCount; ++i) {
            if (i) w.appendChar(',');
            appendPitchJson(w, f.strings[i]);
        }
    }
    w.appendRaw("]}");
}

inline float applySmoothPreGainBlock(float* monoBuf,
                                     std::size_t chunk,
                                     float currentGain,
                                     float targetGain,
                                     float blockPeak,
                                     int& holdSamples) noexcept {
    if (chunk == 0) return currentGain;
    double sqSum = 0.0;
    for (std::size_t i = 0; i < chunk; ++i) {
        const double v = static_cast<double>(monoBuf[i]);
        sqSum += v * v;
    }
    const float blockRms = static_cast<float>(std::sqrt(sqSum / static_cast<double>(chunk)));
    // Distinguish quiet acoustic strings with high-crest impulsive ticks (fret/lever buzz slaps, nail clicks)
    // from loud handling slams so narrow spikes are soft-limited per sample instead of ducking gain for 0.5s.
    const bool impulsiveCrest = (blockPeak < 0.72f && blockRms > 1e-6f &&
                                 blockRms < 0.048f && blockPeak > blockRms * 4.5f);
    const float effBodyPeak = impulsiveCrest ? std::max(blockRms * 2.75f, blockPeak * 0.24f) : blockPeak;
    float nextGain = currentGain;
    if (blockPeak >= 0.985f) {
        nextGain = 1.0f;
        holdSamples = 10560;
    } else {
        const float maxSafe = (effBodyPeak > 1e-6f) ? (0.84f / effBodyPeak) : targetGain;
        if (currentGain > maxSafe) {
            nextGain = std::max(1.0f, maxSafe);
            holdSamples = impulsiveCrest ? 384 : 1280;
        } else if (holdSamples > 0) {
            holdSamples = std::max(0, holdSamples - static_cast<int>(chunk));
            nextGain = std::min(currentGain, maxSafe);
        } else {
            nextGain = std::min({targetGain, maxSafe, currentGain * 1.085f});
        }
    }
    const float invN = 1.0f / static_cast<float>(chunk);
    const float dG = (nextGain - currentGain) * invN;
    float g = currentGain;
    for (std::size_t i = 0; i < chunk; ++i) {
        g += dG;
        const float s = monoBuf[i];
        float y = s * g;
        const float ay = std::abs(y);
        if (impulsiveCrest && ay > 0.78f) {
            // Smooth rational soft-knee asymptoting to 0.88 FS on narrow buzz spikes without distorting sustained waves
            const float ex = ay - 0.78f;
            const float sat = 0.78f + (0.10f * ex) / (0.10f + ex);
            y = (y >= 0.0f) ? sat : -sat;
        } else if (blockPeak < 0.995f && ay > 0.88f && std::abs(s) > 1e-6f) {
            g = std::max(1.0f, 0.88f / std::abs(s));
            y = s * g;
        }
        monoBuf[i] = y;
    }
    return nextGain;
}

// ============================================================================
// AndroidOboeOutputHost: Low-Latency C++17 Oboe Guide Tone & UI Click Output
// Automatically sleeps after ~2.5s of idle silence so Android Audio HAL &
// external USB DACs enter deep power-save when Guide Tone is off!
// ============================================================================
class AndroidOboeOutputHost : public oboe::AudioStreamDataCallback,
                              public oboe::AudioStreamErrorCallback {
public:
    AndroidOboeOutputHost() = default;

    ~AndroidOboeOutputHost() override {
        stop();
    }

    void ensureActiveForSound() {
        std::lock_guard<std::mutex> lock(mutex_);
        idleSilentFrames_.store(0, std::memory_order_relaxed);
        wantSoundStream_ = true;
        if (outStream_) {
            const oboe::StreamState st = outStream_->getState();
            if (st == oboe::StreamState::Started || st == oboe::StreamState::Starting) {
                return;
            }
            if (st == oboe::StreamState::Paused || st == oboe::StreamState::Stopped) {
                if (outStream_->requestStart() == oboe::Result::OK) {
                    return;
                }
            }
            closeOutputStreamLocked();
        }
        openOutputStreamLocked();
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++generation_;
        wantSoundStream_ = false;
        guideToneWanted_.store(false, std::memory_order_relaxed);
        synth_.setGuideTone(false, 440.0f);
        closeOutputStreamLocked();
        synth_.resetState();
        idleSilentFrames_.store(0, std::memory_order_relaxed);
    }

    void setMasterVolume(float volume01, bool muted) noexcept {
        synth_.setMasterVolume(volume01, muted);
    }

    void setGuideTone(bool active, double freqHz) {
        guideToneWanted_.store(active, std::memory_order_relaxed);
        synth_.setGuideTone(active, static_cast<float>(freqHz));
        if (active) {
            ensureActiveForSound();
        }
    }

    void triggerUiSound(int kind) {
        synth_.triggerUiSound(kind);
        ensureActiveForSound();
    }

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream* audioStream,
                                          void* audioData,
                                          int32_t numFrames) override {
        if (!audioData || numFrames <= 0) return oboe::DataCallbackResult::Continue;
        const bool hadSound = synth_.isActiveOrPending();
        const int32_t channels = std::max<int32_t>(1, audioStream->getChannelCount());
        if (audioStream->getFormat() == oboe::AudioFormat::Float) {
            synth_.renderFloat(static_cast<float*>(audioData), numFrames, channels);
        } else if (audioStream->getFormat() == oboe::AudioFormat::I16) {
            synth_.renderInt16(static_cast<std::int16_t*>(audioData), numFrames, channels);
        } else {
            const std::size_t bytes = static_cast<std::size_t>(numFrames) *
                                      static_cast<std::size_t>(audioStream->getBytesPerFrame());
            std::memset(audioData, 0, bytes);
        }

        if (hadSound || synth_.isActiveOrPending() || guideToneWanted_.load(std::memory_order_relaxed)) {
            idleSilentFrames_.store(0, std::memory_order_relaxed);
            return oboe::DataCallbackResult::Continue;
        }

        const std::int64_t sr = std::max<std::int64_t>(8000, audioStream->getSampleRate());
        const std::int64_t prevIdle = idleSilentFrames_.fetch_add(numFrames, std::memory_order_relaxed);
        // Auto-sleep output stream after ~2.5 seconds of complete silence
        if (prevIdle + numFrames >= (sr * 5) / 2) {
            idleSilentFrames_.store(0, std::memory_order_relaxed);
            return oboe::DataCallbackResult::Stop;
        }
        return oboe::DataCallbackResult::Continue;
    }

    void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
        if (error == oboe::Result::ErrorDisconnected) {
            const std::uint64_t snapGen = generation_.load(std::memory_order_acquire);
            std::thread([this, snapGen]() {
                std::lock_guard<std::mutex> lock(mutex_);
                if (generation_.load(std::memory_order_relaxed) != snapGen) return;
                closeOutputStreamLocked();
                if (wantSoundStream_ && (guideToneWanted_.load(std::memory_order_relaxed) || synth_.isActiveOrPending())) {
                    openOutputStreamLocked();
                }
            }).detach();
        }
    }

private:
    bool openOutputStreamLocked() {
        oboe::Result res = tryOpenLocked(oboe::ChannelCount::Stereo);
        if (res != oboe::Result::OK || !outStream_) {
            res = tryOpenLocked(oboe::ChannelCount::Unspecified);
        }
        if (res != oboe::Result::OK || !outStream_) {
            outStream_.reset();
            return false;
        }
        const int sr = outStream_->getSampleRate();
        if (sr >= 8000 && sr <= 192000) {
            synth_.setSampleRate(static_cast<float>(sr));
        }
        idleSilentFrames_.store(0, std::memory_order_relaxed);
        if (outStream_->requestStart() != oboe::Result::OK) {
            outStream_->close();
            outStream_.reset();
            return false;
        }
        return true;
    }

    oboe::Result tryOpenLocked(int channelCount) {
        oboe::AudioStreamBuilder builder;
        builder.setDirection(oboe::Direction::Output)
               ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
               ->setSharingMode(oboe::SharingMode::Shared)
               ->setUsage(oboe::Usage::Media)
               ->setContentType(oboe::ContentType::Music)
               ->setFormat(oboe::AudioFormat::Float)
               ->setFormatConversionAllowed(true)
               ->setDataCallback(this)
               ->setErrorCallback(this);
        if (channelCount > 0) {
            builder.setChannelCount(channelCount);
        }
        return builder.openStream(outStream_);
    }

    void closeOutputStreamLocked() {
        if (outStream_) {
            outStream_->requestStop();
            outStream_->close();
            outStream_.reset();
        }
    }

    std::mutex mutex_;
    std::shared_ptr<oboe::AudioStream> outStream_;
    ToneSynthCore synth_{};
    std::atomic<std::int64_t> idleSilentFrames_{0};
    std::atomic<bool> guideToneWanted_{false};
    std::atomic<std::uint64_t> generation_{0};
    bool wantSoundStream_ = false;
};

AndroidOboeOutputHost& outputHostInstance() {
    static AndroidOboeOutputHost instance;
    return instance;
}

// ============================================================================
// AndroidOboeTunerHost: Manages Oboe Input Stream + DSP Worker + RealtimeTuner
// ============================================================================
class AndroidOboeTunerHost : public oboe::AudioStreamDataCallback,
                             public oboe::AudioStreamErrorCallback {
public:
    AndroidOboeTunerHost() : realtime_(currentConfig_) {}

    ~AndroidOboeTunerHost() override {
        stop();
    }

    bool start(int preferredDeviceId, int selectedChannel) {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
        ++streamGen_;
        preferredDeviceId_ = preferredDeviceId;
        selectedChannel_.store(std::max(0, selectedChannel), std::memory_order_relaxed);

        if (running_.load(std::memory_order_acquire) && stream_) {
            if (activeStreamDeviceId_ == preferredDeviceId_) {
                return true;
            }
            stopStreamOnlyLocked();
            return startStreamOnlyLocked(preferredDeviceId_);
        }
        return startLocked();
    }

    void stop() {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
        ++streamGen_;
        stopLocked();
    }

    void updateConfigFromJson(const std::string& json) {
        std::lock_guard<std::mutex> lock(configMutex_);
        try {
            currentConfig_ = parseConfigJson(json, currentConfig_);
            realtime_.updateConfig(currentConfig_);
        } catch (...) {
        }
    }

    void setMuted(bool muted) noexcept {
        realtime_.setMuted(muted);
    }

    bool pollLatestFrameJson(StackJsonWriter& outWriter) {
        Frame snap{};
        if (!realtime_.readLatestFrame(snap)) return false;
        const std::uint64_t prev = lastPolledSeq_.load(std::memory_order_relaxed);
        if (snap.sequence == prev) return false;
        lastPolledSeq_.store(snap.sequence, std::memory_order_relaxed);
        serializeFrameJson(snap, outWriter);
        return outWriter.len > 2;
    }

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream* audioStream,
                                          void* audioData,
                                          int32_t numFrames) override {
        if (!audioData || numFrames <= 0) return oboe::DataCallbackResult::Continue;
        const int channels = std::max(1, audioStream->getChannelCount());
        const int reqCh = selectedChannel_.load(std::memory_order_relaxed);
        const bool autoStereo = (reqCh == 0 && channels >= 2);
        const int fixedCh = std::clamp(std::max(1, reqCh), 1, channels) - 1;
        const float targetGain = preGainLinear_.load(std::memory_order_relaxed);
        float liveGain = activeLinearGain_.load(std::memory_order_relaxed);
        int gainHold = gainHoldSamples_.load(std::memory_order_relaxed);
        float env0 = ch0Env_.load(std::memory_order_relaxed);
        float env1 = ch1Env_.load(std::memory_order_relaxed);

        constexpr std::size_t kScratchCap = 512;
        std::array<float, kScratchCap> monoScratch{};
        std::size_t offset = 0;
        const std::size_t total = static_cast<std::size_t>(numFrames);

        if (audioStream->getFormat() == oboe::AudioFormat::Float) {
            const auto* src = static_cast<const float*>(audioData);
            while (offset < total) {
                const std::size_t chunk = std::min(kScratchCap, total - offset);
                float blockPeak = 0.0f;
                if (autoStereo) {
                    float pk0 = 0.0f, pk1 = 0.0f;
                    for (std::size_t i = 0; i < chunk; ++i) {
                        const float s0 = src[(offset + i) * static_cast<std::size_t>(channels)];
                        const float s1 = src[(offset + i) * static_cast<std::size_t>(channels) + 1];
                        pk0 = std::max(pk0, std::isfinite(s0) ? std::abs(s0) : 0.0f);
                        pk1 = std::max(pk1, std::isfinite(s1) ? std::abs(s1) : 0.0f);
                    }
                    env0 = (pk0 > env0) ? pk0 : (env0 * 0.94f + pk0 * 0.06f);
                    env1 = (pk1 > env1) ? pk1 : (env1 * 0.94f + pk1 * 0.06f);
                    const int mode = (env0 > env1 * 2.2f) ? 0 : ((env1 > env0 * 2.2f) ? 1 : 2);
                    for (std::size_t i = 0; i < chunk; ++i) {
                        const float raw0 = src[(offset + i) * static_cast<std::size_t>(channels)];
                        const float raw1 = src[(offset + i) * static_cast<std::size_t>(channels) + 1];
                        const float c0 = std::isfinite(raw0) ? raw0 : 0.0f;
                        const float c1 = std::isfinite(raw1) ? raw1 : 0.0f;
                        const float clean = (mode == 0) ? c0 : ((mode == 1) ? c1 : 0.5f * (c0 + c1));
                        monoScratch[i] = clean;
                        blockPeak = std::max(blockPeak, std::abs(clean));
                    }
                } else {
                    for (std::size_t i = 0; i < chunk; ++i) {
                        const float raw = src[(offset + i) * static_cast<std::size_t>(channels) + fixedCh];
                        const float clean = std::isfinite(raw) ? raw : 0.0f;
                        monoScratch[i] = clean;
                        blockPeak = std::max(blockPeak, std::abs(clean));
                    }
                }
                liveGain = applySmoothPreGainBlock(monoScratch.data(), chunk, liveGain, targetGain, blockPeak, gainHold);
                realtime_.writeAudioFloat(monoScratch.data(), chunk, 1, 1);
                offset += chunk;
            }
        } else if (audioStream->getFormat() == oboe::AudioFormat::I16) {
            const auto* src = static_cast<const std::int16_t*>(audioData);
            constexpr float inv32768 = 1.0f / 32768.0f;
            while (offset < total) {
                const std::size_t chunk = std::min(kScratchCap, total - offset);
                float blockPeak = 0.0f;
                if (autoStereo) {
                    float pk0 = 0.0f, pk1 = 0.0f;
                    for (std::size_t i = 0; i < chunk; ++i) {
                        const float s0 = static_cast<float>(src[(offset + i) * static_cast<std::size_t>(channels)]) * inv32768;
                        const float s1 = static_cast<float>(src[(offset + i) * static_cast<std::size_t>(channels) + 1]) * inv32768;
                        pk0 = std::max(pk0, std::abs(s0));
                        pk1 = std::max(pk1, std::abs(s1));
                    }
                    env0 = (pk0 > env0) ? pk0 : (env0 * 0.94f + pk0 * 0.06f);
                    env1 = (pk1 > env1) ? pk1 : (env1 * 0.94f + pk1 * 0.06f);
                    const int mode = (env0 > env1 * 2.2f) ? 0 : ((env1 > env0 * 2.2f) ? 1 : 2);
                    for (std::size_t i = 0; i < chunk; ++i) {
                        const float c0 = static_cast<float>(src[(offset + i) * static_cast<std::size_t>(channels)]) * inv32768;
                        const float c1 = static_cast<float>(src[(offset + i) * static_cast<std::size_t>(channels) + 1]) * inv32768;
                        const float clean = (mode == 0) ? c0 : ((mode == 1) ? c1 : 0.5f * (c0 + c1));
                        monoScratch[i] = clean;
                        blockPeak = std::max(blockPeak, std::abs(clean));
                    }
                } else {
                    for (std::size_t i = 0; i < chunk; ++i) {
                        const float raw = static_cast<float>(
                            src[(offset + i) * static_cast<std::size_t>(channels) + fixedCh]) * inv32768;
                        monoScratch[i] = raw;
                        blockPeak = std::max(blockPeak, std::abs(raw));
                    }
                }
                liveGain = applySmoothPreGainBlock(monoScratch.data(), chunk, liveGain, targetGain, blockPeak, gainHold);
                realtime_.writeAudioFloat(monoScratch.data(), chunk, 1, 1);
                offset += chunk;
            }
        }
        ch0Env_.store(env0, std::memory_order_relaxed);
        ch1Env_.store(env1, std::memory_order_relaxed);
        activeLinearGain_.store(liveGain, std::memory_order_relaxed);
        gainHoldSamples_.store(gainHold, std::memory_order_relaxed);
        wakeFlag_.store(true, std::memory_order_release);
        return oboe::DataCallbackResult::Continue;
    }

    void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
        if (error == oboe::Result::ErrorDisconnected) {
            const std::uint64_t snapGen = streamGen_.load(std::memory_order_acquire);
            std::thread([this, snapGen]() {
                std::lock_guard<std::mutex> lock(lifecycleMutex_);
                if (!wantActive_ || streamGen_.load(std::memory_order_relaxed) != snapGen) return;
                stopStreamOnlyLocked();
                preferredDeviceId_ = oboe::kUnspecified;
                startStreamOnlyLocked(oboe::kUnspecified);
            }).detach();
        }
    }

private:
    bool startLocked() {
        wantActive_ = true;
        if (!startStreamOnlyLocked(preferredDeviceId_)) {
            wantActive_ = false;
            return false;
        }
        running_.store(true, std::memory_order_release);
        workerThread_ = std::thread([this]() { workerLoop(); });
        return true;
    }

    bool startStreamOnlyLocked(int deviceId) {
        const bool isExternalUsb = (deviceId != oboe::kUnspecified && deviceId > 0);

        oboe::Result res = oboe::Result::ErrorInternal;
        if (isExternalUsb) {
            res = openCaptureStream(deviceId, oboe::InputPreset::Unprocessed, oboe::SharingMode::Exclusive);
            if (res != oboe::Result::OK) {
                res = openCaptureStream(deviceId, oboe::InputPreset::Unprocessed, oboe::SharingMode::Shared);
            }
        }
        if (res != oboe::Result::OK) {
            res = openCaptureStream(deviceId, oboe::InputPreset::VoiceRecognition, oboe::SharingMode::Shared);
        }
        if (res != oboe::Result::OK) {
            res = openCaptureStream(deviceId, oboe::InputPreset::Unprocessed, oboe::SharingMode::Shared);
        }
        if (res != oboe::Result::OK || !stream_) {
            stream_.reset();
            return false;
        }

        const float targetPreGain = isExternalUsb ? 22.0f : 15.5f;
        preGainLinear_.store(targetPreGain, std::memory_order_relaxed);
        activeLinearGain_.store(targetPreGain, std::memory_order_relaxed);
        gainHoldSamples_.store(0, std::memory_order_relaxed);
        ch0Env_.store(0.0f, std::memory_order_relaxed);
        ch1Env_.store(0.0f, std::memory_order_relaxed);

        {
            std::lock_guard<std::mutex> cfgLock(configMutex_);
            const int actualRate = stream_->getSampleRate();
#ifdef MODEL110_DEVICE_TRACE
            device_trace::route(stream_->getDeviceId(), actualRate);
#endif
            if (actualRate >= 8000 && actualRate <= 192000 && actualRate != currentConfig_.sampleRate) {
                currentConfig_.sampleRate = actualRate;
            }
            realtime_.requestReset();
            realtime_.updateConfig(currentConfig_);
            lastPolledSeq_.store(0, std::memory_order_relaxed);
        }

        if (stream_->requestStart() != oboe::Result::OK) {
            stream_->close();
            stream_.reset();
            return false;
        }
        activeStreamDeviceId_ = deviceId;
        return true;
    }

    oboe::Result openCaptureStream(int deviceId, oboe::InputPreset preset, oboe::SharingMode sharing) {
        oboe::AudioStreamBuilder builder;
        builder.setDirection(oboe::Direction::Input)
               ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
               ->setSharingMode(sharing)
               ->setInputPreset(preset)
               ->setFormat(oboe::AudioFormat::Float)
               ->setFormatConversionAllowed(true)
               ->setDataCallback(this)
               ->setErrorCallback(this);
        if (deviceId != oboe::kUnspecified && deviceId > 0) {
            builder.setDeviceId(deviceId);
        } else {
            builder.setChannelCount(oboe::ChannelCount::Mono);
        }
        return builder.openStream(stream_);
    }

    void stopStreamOnlyLocked() {
        if (stream_) {
            stream_->requestStop();
            stream_->close();
            stream_.reset();
        }
    }

    void stopLocked() {
        wantActive_ = false;
        running_.store(false, std::memory_order_release);
        wakeFlag_.store(true, std::memory_order_release);
        if (workerThread_.joinable()) {
            workerThread_.join();
        }
        stopStreamOnlyLocked();
    }

    void workerLoop() {
        while (running_.load(std::memory_order_acquire)) {
#ifdef MODEL110_DEVICE_TRACE
            device_trace::batchGain(activeLinearGain_.load(std::memory_order_relaxed));
#endif
            const std::size_t consumed = realtime_.processAvailable(4096);
            if (consumed == 0) {
                if (!wakeFlag_.exchange(false, std::memory_order_acq_rel)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                }
            }
        }
    }

    std::mutex lifecycleMutex_;
    std::mutex configMutex_;
    Config currentConfig_{};
    RealtimeTuner realtime_;
    std::shared_ptr<oboe::AudioStream> stream_;
    std::thread workerThread_;

    int preferredDeviceId_ = oboe::kUnspecified;
    int activeStreamDeviceId_ = oboe::kUnspecified;
    std::atomic<int> selectedChannel_{0};
    std::atomic<float> preGainLinear_{15.5f};
    std::atomic<float> activeLinearGain_{15.5f};
    std::atomic<int> gainHoldSamples_{0};
    std::atomic<float> ch0Env_{0.0f};
    std::atomic<float> ch1Env_{0.0f};
    std::atomic<bool> running_{false};
    std::atomic<bool> wakeFlag_{false};
    std::atomic<std::uint64_t> lastPolledSeq_{0};
    std::atomic<std::uint64_t> streamGen_{0};
    bool wantActive_ = false;
};

AndroidOboeTunerHost& hostInstance() {
    static AndroidOboeTunerHost instance;
    return instance;
}

}  // namespace

extern "C" {

#ifdef MODEL110_DEVICE_TRACE
JNIEXPORT jstring JNICALL
Java_com_model110_tuner_MainActivity_nativeTraceCommand(JNIEnv* env, jclass, jint command) {
    using model110::device_trace::Command;
    const auto action = command == 1 ? Command::start : command == 2 ? Command::dump : Command::clear;
    return env->NewStringUTF(model110::device_trace::control(action).c_str());
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeTraceWeb(JNIEnv*, jclass, jint session, jlong sequence,
        jint stage, jdouble jsMs, jboolean visible, jdouble hz, jdouble targetHz, jdouble cents,
        jdouble displayCents, jdouble readoutCents, jlong acceptedSequence,
        jint bandSource, jdouble bandSpeed) {
    model110::device_trace::web(session, sequence, stage, jsMs, visible == JNI_TRUE, hz,
                                targetHz, cents, displayCents, readoutCents,
                                acceptedSequence, bandSource, bandSpeed);
}
#endif

JNIEXPORT jboolean JNICALL
Java_com_model110_tuner_MainActivity_nativeStart(JNIEnv*, jclass, jint preferredDeviceId, jint selectedChannel) {
    return hostInstance().start(static_cast<int>(preferredDeviceId), static_cast<int>(selectedChannel))
               ? JNI_TRUE
               : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeStop(JNIEnv*, jclass) {
    outputHostInstance().stop();
    hostInstance().stop();
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeUpdateConfig(JNIEnv* env, jclass, jstring configJson) {
    if (!configJson) return;
    const char* utf = env->GetStringUTFChars(configJson, nullptr);
    if (!utf) return;
    const std::string payload(utf);
    env->ReleaseStringUTFChars(configJson, utf);
    hostInstance().updateConfigFromJson(payload);
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeSetMuted(JNIEnv*, jclass, jboolean muted) {
    hostInstance().setMuted(muted == JNI_TRUE);
}

JNIEXPORT jstring JNICALL
Java_com_model110_tuner_MainActivity_nativePollFrame(JNIEnv* env, jclass) {
    StackJsonWriter writer;
    if (!hostInstance().pollLatestFrameJson(writer)) {
        return nullptr;
    }
    return env->NewStringUTF(writer.buf);
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeSetOutputVolume(JNIEnv*, jclass, jfloat volume01, jboolean muted) {
    outputHostInstance().setMasterVolume(static_cast<float>(volume01), muted == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeSetGuideTone(JNIEnv*, jclass, jboolean active, jdouble freqHz) {
    outputHostInstance().setGuideTone(active == JNI_TRUE, static_cast<double>(freqHz));
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeTriggerUiSound(JNIEnv*, jclass, jint kind) {
    outputHostInstance().triggerUiSound(static_cast<int>(kind));
}

}  // extern "C"
