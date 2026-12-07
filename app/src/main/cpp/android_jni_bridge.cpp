#include "tuner.hpp"

#include <jni.h>
#include <oboe/Oboe.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <locale>
#include <memory>
#include <mutex>
#include <sstream>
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

const char* modeToJson(Mode m) {
    return (m == Mode::poly) ? "POLY" : "MONO";
}

void appendPitchJson(std::ostringstream& os, const Pitch& p) {
    const bool valid = (p.detection == Detection::tracked);
    const char* st = valid ? "tracked" : (p.detection == Detection::ambiguous ? "ambiguous" : "missing");
    os << "{\"status\":\"" << st << "\",\"targetHz\":";
    if (p.targetHz > 0.0) os << p.targetHz;
    else os << "null";
    if (valid) os << ",\"hz\":" << p.hz << ",\"cents\":" << p.cents;
    else os << ",\"hz\":null,\"cents\":null";
    os << '}';
}

std::string serializeFrameJson(const Frame& f) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(7);

    const bool monoActive = (f.activeMode == Mode::mono);
    os << "{\"sequence\":" << f.sequence
       << ",\"mode\":\"" << modeToJson(f.mode)
       << "\",\"activeMode\":\"" << modeToJson(f.activeMode)
       << "\",\"rmsDbfs\":" << f.rmsDbfs
       << ",\"peakDbfs\":" << f.peakDbfs
       << ",\"clarity\":" << f.clarity
       << ",\"clipped\":" << (f.clipped ? "true" : "false")
       << ",\"muted\":" << (f.muted ? "true" : "false")
       << ",\"matchedString\":" << f.matchedString
       << ",\"mono\":";
    if (monoActive) appendPitchJson(os, f.mono);
    else os << "null";

    os << ",\"harmonics\":[";
    if (monoActive) {
        for (std::size_t i = 0; i < harmonicCount; ++i) {
            if (i) os << ',';
            const auto& h = f.harmonics[i];
            const bool valid = (h.detection == Detection::tracked);
            os << "{\"order\":" << h.order
               << ",\"status\":\"" << (valid ? "tracked" : "missing") << "\",\"targetHz\":";
            if (h.targetHz > 0.0) os << h.targetHz;
            else os << "null";
            if (valid) {
                os << ",\"hz\":" << h.hz << ",\"cents\":" << h.cents
                   << ",\"amplitude\":" << h.amplitude
                   << ",\"confidence\":" << h.confidence
                   << ",\"phaseRad\":" << h.phaseRad;
            } else {
                os << ",\"hz\":null,\"cents\":null,\"amplitude\":null,\"confidence\":0,\"phaseRad\":0";
            }
            os << '}';
        }
    }
    os << "],\"strings\":[";
    for (std::size_t i = 0; i < f.stringCount; ++i) {
        if (i) os << ',';
        appendPitchJson(os, f.strings[i]);
    }
    os << "]}";
    return os.str();
}

// Zero-distortion linear ceiling pre-gain:
// Keeps waveform 100% linear (0.000% THD — never synthesizes odd harmonics that could fool POLY/MONO)
// by stepping down scalar block gain instantaneously whenever a loud signal approaches 0.62 FS.
inline float updateLinearBlockGain(float currentGain, float targetGain, float blockPeak) noexcept {
    if (blockPeak >= 0.995f) return 1.0f;  // Preserve raw hardware ADC clip (>= 0.999 FS)
    const float maxSafe = (blockPeak > 1e-6f) ? (0.62f / blockPeak) : targetGain;
    if (currentGain > maxSafe) return std::max(1.0f, maxSafe);  // Instant zero-clip ceiling
    return std::min({targetGain, maxSafe, currentGain * 1.04f});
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

    // selectedChannel == 0 enables automatic active-channel / dual-mono capture on 2+ ch USB interfaces.
    bool start(int preferredDeviceId, int selectedChannel) {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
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

    std::string pollLatestFrameJson() {
        Frame snap{};
        if (!realtime_.readLatestFrame(snap)) return std::string();
        const std::uint64_t prev = lastPolledSeq_.load(std::memory_order_relaxed);
        if (snap.sequence == prev) return std::string();
        lastPolledSeq_.store(snap.sequence, std::memory_order_relaxed);
        return serializeFrameJson(snap);
    }

    // Oboe Real-Time Audio Callback (SCHED_FIFO): 100% wait-free, zero mutexes, zero heap allocs!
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
                liveGain = updateLinearBlockGain(liveGain, targetGain, blockPeak);
                for (std::size_t i = 0; i < chunk; ++i) {
                    monoScratch[i] *= liveGain;
                }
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
                liveGain = updateLinearBlockGain(liveGain, targetGain, blockPeak);
                for (std::size_t i = 0; i < chunk; ++i) {
                    monoScratch[i] *= liveGain;
                }
                realtime_.writeAudioFloat(monoScratch.data(), chunk, 1, 1);
                offset += chunk;
            }
        }
        ch0Env_.store(env0, std::memory_order_relaxed);
        ch1Env_.store(env1, std::memory_order_relaxed);
        activeLinearGain_.store(liveGain, std::memory_order_relaxed);
        wakeFlag_.store(true, std::memory_order_release);
        return oboe::DataCallbackResult::Continue;
    }

    void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
        if (error == oboe::Result::ErrorDisconnected) {
            std::thread([this]() {
                std::lock_guard<std::mutex> lock(lifecycleMutex_);
                if (!wantActive_) return;
                stopStreamOnlyLocked();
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

        // Built-in mic ALWAYS uses SharingMode::Shared + InputPreset::VoiceRecognition (both Standard & Strong!)
        // so Samsung Galaxy HAL never engages AI speech-only noise suppression that chokes musical instruments.
        // External USB interface / ADC (e.g. Momix-Cab + Piezo) opens raw Unprocessed first.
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

        // Clean zero-THD linear ceiling gain:
        // - External USB / passive piezo clip: up to 26.0x (+28.3 dB)
        // - Built-in mic (Standard & Strong): 14.0x (+22.9 dB on top of +20 dB VoiceRecognition hardware PGA)
        const float targetPreGain = isExternalUsb ? 26.0f : 14.0f;
        preGainLinear_.store(targetPreGain, std::memory_order_relaxed);
        activeLinearGain_.store(targetPreGain, std::memory_order_relaxed);
        ch0Env_.store(0.0f, std::memory_order_relaxed);
        ch1Env_.store(0.0f, std::memory_order_relaxed);

        {
            std::lock_guard<std::mutex> cfgLock(configMutex_);
            const int actualRate = stream_->getSampleRate();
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
    std::atomic<float> preGainLinear_{14.0f};
    std::atomic<float> activeLinearGain_{14.0f};
    std::atomic<float> ch0Env_{0.0f};
    std::atomic<float> ch1Env_{0.0f};
    std::atomic<bool> running_{false};
    std::atomic<bool> wakeFlag_{false};
    std::atomic<std::uint64_t> lastPolledSeq_{0};
    bool wantActive_ = false;
};

AndroidOboeTunerHost& hostInstance() {
    static AndroidOboeTunerHost instance;
    return instance;
}

}  // namespace

extern "C" {

JNIEXPORT jboolean JNICALL
Java_com_model110_tuner_MainActivity_nativeStart(JNIEnv*, jclass, jint preferredDeviceId, jint selectedChannel) {
    return hostInstance().start(static_cast<int>(preferredDeviceId), static_cast<int>(selectedChannel))
               ? JNI_TRUE
               : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_model110_tuner_MainActivity_nativeStop(JNIEnv*, jclass) {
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
    const std::string json = hostInstance().pollLatestFrameJson();
    return env->NewStringUTF(json.c_str());
}

}  // extern "C"
