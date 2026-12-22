#ifndef MODEL110_TONE_SYNTH_HPP
#define MODEL110_TONE_SYNTH_HPP

#include "tuner.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace model110 {

// ============================================================================
// ToneSynthCore: Lock-Free Real-Time C++17 Guide Tone & UI Click Synthesizer
// - Zero heap allocations, zero mutexes inside render().
// - Phase-continuous bandlimited additive Guide Tone (1f..5f) with mobile
//   equal-loudness low-frequency harmonic reinforcement and 22 ms click-free
//   attack/release ramps.
// - Crisp percussion UI Click (standard / accent) & mechanical footswitch
//   clunk with smooth rational soft-clipping.
// ============================================================================
class ToneSynthCore {
public:
    enum SoundKind : int {
        kSoundNone = 0,
        kSoundClickLo = 1,
        kSoundClickHi = 2,
        kSoundFootswitchOn = 3,
        kSoundFootswitchOff = 4
    };

    ToneSynthCore() noexcept = default;

    void setSampleRate(float sampleRate) noexcept {
        const float safeSr = std::clamp(sampleRate, 8000.0f, 192000.0f);
        sampleRate_.store(safeSr, std::memory_order_relaxed);
    }

    void setMasterVolume(float volume01, bool muted) noexcept {
        const float cleanVol = std::isfinite(volume01) ? std::clamp(volume01, 0.0f, 1.0f) : 0.0f;
        masterVolume01_.store(cleanVol, std::memory_order_relaxed);
        outputMuted_.store(muted, std::memory_order_relaxed);
    }

    void setGuideTone(bool active, float freqHz) noexcept {
        if (std::isfinite(freqHz) && freqHz >= minAnalysisHz && freqHz <= maxAnalysisHz) {
            guideTargetHz_.store(freqHz, std::memory_order_relaxed);
        }
        guideActive_.store(active, std::memory_order_release);
    }

    void triggerUiSound(int kind) noexcept {
        if (kind < kSoundClickLo || kind > kSoundFootswitchOff) return;
        pendingClickKind_.store(kind, std::memory_order_relaxed);
        pendingClickSeq_.fetch_add(1u, std::memory_order_release);
    }

    bool isActiveOrPending() const noexcept {
        if (guideActive_.load(std::memory_order_acquire)) return true;
        if (pendingClickSeq_.load(std::memory_order_acquire) != handledClickSeq_.load(std::memory_order_relaxed)) {
            return true;
        }
        return liveAudioTail_.load(std::memory_order_relaxed);
    }

    void resetState() noexcept {
        guideEnv_ = 0.0f;
        guideCurHz_ = guideTargetHz_.load(std::memory_order_relaxed);
        for (float& ph : harmPhase_) ph = 0.0f;
        clickRemaining_ = 0;
        clickTotal_ = 0;
        clickPhase1_ = 0.0f;
        clickPhase2_ = 0.0f;
        liveAudioTail_.store(false, std::memory_order_relaxed);
    }

    void renderFloat(float* out, std::int32_t numFrames, std::int32_t channels) noexcept {
        if (!out || numFrames <= 0 || channels <= 0) return;
        const std::size_t chCnt = static_cast<std::size_t>(channels);
        const std::size_t frames = static_cast<std::size_t>(numFrames);

        const float sr = sampleRate_.load(std::memory_order_relaxed);
        const float invSr = 1.0f / sr;
        const bool muted = outputMuted_.load(std::memory_order_relaxed);
        const float rawVol = muted ? 0.0f : masterVolume01_.load(std::memory_order_relaxed);
        const bool wantGuide = guideActive_.load(std::memory_order_acquire) && (rawVol > 1e-4f);
        const float targetHz = guideTargetHz_.load(std::memory_order_relaxed);

        // Check lock-free UI sound trigger
        const std::uint32_t reqSeq = pendingClickSeq_.load(std::memory_order_acquire);
        if (reqSeq != handledClickSeq_.load(std::memory_order_relaxed)) {
            handledClickSeq_.store(reqSeq, std::memory_order_relaxed);
            const int kind = pendingClickKind_.load(std::memory_order_relaxed);
            if (rawVol > 1e-4f) {
                startClickEnvelope(kind, sr);
            }
        }

        if (!wantGuide && guideEnv_ <= 1e-5f && clickRemaining_ <= 0) {
            guideEnv_ = 0.0f;
            liveAudioTail_.store(false, std::memory_order_relaxed);
            std::fill_n(out, frames * chCnt, 0.0f);
            return;
        }

        if (guideCurHz_ <= 0.0f) guideCurHz_ = targetHz;
        const float envStepUp = std::min(0.05f, invSr / 0.022f);
        const float envStepDn = std::min(0.05f, invSr / 0.020f);
        const float hzGlideA = std::min(1.0f, invSr / 0.012f);
        const float nyquistLimit = sr * 0.42f;
        constexpr float kTwoPi = 6.2831853071795864769f;

        for (std::size_t n = 0; n < frames; ++n) {
            float sample = 0.0f;

            // 1. Continuous Bandlimited Harmonic Guide Tone
            if (wantGuide) {
                guideEnv_ = std::min(1.0f, guideEnv_ + envStepUp);
            } else if (guideEnv_ > 0.0f) {
                guideEnv_ = std::max(0.0f, guideEnv_ - envStepDn);
            }

            if (guideEnv_ > 1e-5f) {
                guideCurHz_ += (targetHz - guideCurHz_) * hzGlideA;
                const float f0 = std::clamp(guideCurHz_, static_cast<float>(minAnalysisHz),
                                            static_cast<float>(maxAnalysisHz));

                // Mobile-speaker equal-loudness harmonic weights (warm & clear from C0/B0 up to C8)
                const float lowBoost = (f0 < 180.0f)
                    ? (1.0f + (180.0f - std::max(28.0f, f0)) / 130.0f)
                    : 1.0f;
                const float w1 = (f0 < 95.0f) ? 0.52f : 0.72f;
                const float w2 = (f0 < 160.0f) ? 0.56f : 0.30f;
                const float w3 = (f0 < 160.0f) ? 0.36f : 0.14f;
                const float w4 = (f0 < 160.0f) ? 0.22f : 0.06f;
                const float w5 = (f0 < 110.0f) ? 0.14f : 0.02f;
                const float weights[5] = {w1, w2, w3, w4, w5};

                float toneSum = 0.0f;
                float weightNorm = 0.0f;
                for (int h = 0; h < 5; ++h) {
                    const float fh = f0 * static_cast<float>(h + 1);
                    if (fh >= nyquistLimit) break;
                    // Smooth cosine taper near Nyquist limit
                    float nyqMask = 1.0f;
                    if (fh > nyquistLimit * 0.82f) {
                        nyqMask = std::clamp((nyquistLimit - fh) / (nyquistLimit * 0.18f), 0.0f, 1.0f);
                    }
                    const float wh = weights[h] * nyqMask;
                    harmPhase_[h] += kTwoPi * fh * invSr;
                    if (harmPhase_[h] >= kTwoPi) harmPhase_[h] -= kTwoPi;
                    toneSum += wh * std::sin(harmPhase_[h]);
                    weightNorm += wh;
                }
                if (weightNorm > 1e-5f) {
                    toneSum /= std::max(0.85f, weightNorm);
                }
                // Smooth cubic-shaped envelope avoids derivative clicks at 0 and 1
                const float smoothEnv = guideEnv_ * guideEnv_ * (3.0f - 2.0f * guideEnv_);
                const float guideGain = std::min(0.82f, 0.44f * rawVol * lowBoost);
                sample += toneSum * smoothEnv * guideGain;
            }

            // 2. Percussive UI Click / Mechanical Footswitch Clunk
            if (clickRemaining_ > 0 && clickTotal_ > 0) {
                const float prog = 1.0f - (static_cast<float>(clickRemaining_) / static_cast<float>(clickTotal_));
                const float attack = std::min(1.0f, prog * 18.0f);
                if (activeClickKind_ == kSoundClickLo || activeClickKind_ == kSoundClickHi) {
                    const float fStart = (activeClickKind_ == kSoundClickHi) ? 1480.0f : 1080.0f;
                    const float fEnd = (activeClickKind_ == kSoundClickHi) ? 380.0f : 320.0f;
                    const float fInst = fEnd + (fStart - fEnd) * std::exp(-prog * 5.2f);
                    clickPhase1_ += kTwoPi * fInst * invSr;
                    if (clickPhase1_ >= kTwoPi) clickPhase1_ -= kTwoPi;
                    const float decay = std::exp(-prog * 6.4f);
                    // Soft triangle-sine hybrid tick
                    const float s1 = std::sin(clickPhase1_);
                    const float s3 = 0.18f * std::sin(3.0f * clickPhase1_);
                    const float clickGain = std::min(0.42f, 0.18f * rawVol);
                    sample += (s1 + s3) * attack * decay * clickGain;
                } else {
                    const bool engaged = (activeClickKind_ == kSoundFootswitchOn);
                    const float f1 = 56.0f + ((engaged ? 175.0f : 205.0f) - 56.0f) * std::exp(-prog * 6.0f);
                    const float f2 = 180.0f + ((engaged ? 720.0f : 860.0f) - 180.0f) * std::exp(-prog * 9.0f);
                    clickPhase1_ += kTwoPi * f1 * invSr;
                    clickPhase2_ += kTwoPi * f2 * invSr;
                    if (clickPhase1_ >= kTwoPi) clickPhase1_ -= kTwoPi;
                    if (clickPhase2_ >= kTwoPi) clickPhase2_ -= kTwoPi;
                    const float env1 = attack * std::exp(-prog * 5.6f);
                    const float env2 = attack * std::exp(-prog * 11.0f);
                    const float clunkGain = std::min(0.55f, 0.24f * rawVol);
                    sample += (0.72f * std::sin(clickPhase1_) * env1 + 0.36f * std::sin(clickPhase2_) * env2) * clunkGain;
                }
                --clickRemaining_;
            }

            // 3. Zero-clipping master soft saturator
            const float absX = std::abs(sample);
            const float limited = std::clamp(sample / (1.0f + 0.35f * absX), -0.92f, 0.92f);
            for (std::size_t c = 0; c < chCnt; ++c) {
                out[n * chCnt + c] = limited;
            }
        }

        liveAudioTail_.store(guideEnv_ > 1e-5f || clickRemaining_ > 0, std::memory_order_relaxed);
    }

    void renderInt16(std::int16_t* out, std::int32_t numFrames, std::int32_t channels) noexcept {
        if (!out || numFrames <= 0 || channels <= 0) return;
        constexpr std::int32_t kChunkFrames = 256;
        float scratch[kChunkFrames * 2]{};
        const std::int32_t safeCh = std::min<std::int32_t>(2, channels);
        std::int32_t done = 0;
        while (done < numFrames) {
            const std::int32_t chunk = std::min(kChunkFrames, numFrames - done);
            renderFloat(scratch, chunk, safeCh);
            for (std::int32_t i = 0; i < chunk; ++i) {
                for (std::int32_t c = 0; c < channels; ++c) {
                    const float v = scratch[i * safeCh + std::min(c, safeCh - 1)];
                    const float scaled = std::clamp(v * 32767.0f, -32767.0f, 32767.0f);
                    out[(done + i) * channels + c] = static_cast<std::int16_t>(std::lrintf(scaled));
                }
            }
            done += chunk;
        }
    }

private:
    void startClickEnvelope(int kind, float sr) noexcept {
        activeClickKind_ = kind;
        const float durSec = (kind == kSoundClickLo || kind == kSoundClickHi) ? 0.019f : 0.034f;
        clickTotal_ = std::max(32, static_cast<int>(std::lround(sr * durSec)));
        clickRemaining_ = clickTotal_;
        clickPhase1_ = 0.0f;
        clickPhase2_ = 0.0f;
        liveAudioTail_.store(true, std::memory_order_relaxed);
    }

    std::atomic<float> sampleRate_{48000.0f};
    std::atomic<float> masterVolume01_{0.60f};
    std::atomic<bool> outputMuted_{false};
    std::atomic<bool> guideActive_{false};
    std::atomic<float> guideTargetHz_{440.0f};

    std::atomic<int> pendingClickKind_{kSoundNone};
    std::atomic<std::uint32_t> pendingClickSeq_{0};
    mutable std::atomic<std::uint32_t> handledClickSeq_{0};
    std::atomic<bool> liveAudioTail_{false};

    // Audio callback private synthesis state
    float guideEnv_ = 0.0f;
    float guideCurHz_ = 440.0f;
    float harmPhase_[5]{0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    int activeClickKind_ = kSoundNone;
    int clickRemaining_ = 0;
    int clickTotal_ = 0;
    float clickPhase1_ = 0.0f;
    float clickPhase2_ = 0.0f;
};

}  // namespace model110

#endif  // MODEL110_TONE_SYNTH_HPP
