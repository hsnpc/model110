#include "engine.hpp"

namespace model110 {

using namespace detail;

Frame Tuner::Impl::analyse(double rms, double peak, bool clipped) {
    Frame result;
    result.sequence = ++ctx_.sequence_;
    result.inputSamples = result.centerSample = input_.inputSamples_;
    result.rms = rms;
    result.rmsDbfs = linearToDbfs(rms);
    result.peakDbfs = linearToDbfs(peak);
    result.clipped = clipped;
    result.muted = muted_;
    result.mode = ctx_.config_.mode;
    result.activeMode = ctx_.config_.mode;
    populateEmptyHarmonics(result.harmonics);
    if (ctx_.config_.mode == Mode::mono) mono_.observe();

    if (ctx_.config_.mode == Mode::poly) {
        result.stringCount = std::min(ctx_.config_.stringCount, maxPolyStrings);
        for (std::size_t i = 0; i < result.stringCount; ++i) {
            result.strings[i].targetHz = ctx_.config_.targetsHz[i];
        }
    }

    const double liveStreamMin = std::max(4e-5, ctx_.gate_ * 0.22);
    if (rms < 1e-6) {
        ctx_.liveSignalHops_ = 0;
    } else if (ctx_.liveSignalHops_ < 10000u) {
        ++ctx_.liveSignalHops_;
    }
    if (rms < liveStreamMin) {
        ctx_.streamLive_ = false;
    }
    // Protect quiet plucks arriving immediately after hardware digital-zero mic gating from being learned as room noise
    const bool weakWake = (ctx_.config_.mode == Mode::mono && ctx_.config_.inputProfile == InputProfile::mic &&
                           !muted_ && !ctx_.streamLive_ && idleSilenceHops_ >= 10 && ctx_.prevRms_ < 1e-6 &&
                           rms >= ctx_.gate_ * 1.35 && rms < std::max(0.0038, ctx_.gate_ * 7.5));
    if (weakWake) {
        ctx_.weakWakeHops_ = 15;
        ctx_.envRms_ = rms;
        ctx_.prevRms_ = rms;
    } else if (ctx_.weakWakeHops_ > 0) {
        --ctx_.weakWakeHops_;
    }
    const bool ambientStreamWake = !weakWake && (!ctx_.streamLive_ && rms >= liveStreamMin && rms < std::max(0.0038, ctx_.gate_ * 7.5));
    if (rms >= liveStreamMin) {
        ctx_.streamLive_ = true;
    }
    if (ctx_.sequence_ <= 2 || ambientStreamWake) {
        ctx_.envRms_ = rms;
        ctx_.prevRms_ = rms;
    }
    if (!muted_ && ctx_.sequence_ > 2 && !ambientStreamWake) {
        const double gateOnsetMin = std::max(0.00032, ctx_.gate_ * 1.15);
        const bool fromSilence = (ctx_.envRms_ <= std::max(0.00015, ctx_.gate_ * 0.55) && rms > gateOnsetMin * 1.35);
        const bool sharpJump = (ctx_.envRms_ > 1e-6 && rms > ctx_.envRms_ * 2.05 && rms > gateOnsetMin);
        const bool risingHardCross = (ctx_.prevRms_ <= 0.015 && rms > 0.020 && !mono_.isVoiced());
        if (fromSilence || sharpJump || risingHardCross) {
            const bool isHard = (rms > 0.015);
            const unsigned monoBlank = mono_.isVoiced() ? (isHard ? 3u : 2u) : 1u;
            ctx_.attackBlankHops_ = (ctx_.config_.mode == Mode::poly) ? 4u : std::max(ctx_.attackBlankHops_, monoBlank);
            ctx_.onsetActiveHops_ = (ctx_.config_.mode == Mode::poly) ? 9u : 14u;
            ctx_.hardOnsetHops_ = 16u;
            if (ctx_.config_.mode == Mode::mono && rms > ctx_.gate_ * 1.75) {
                ctx_.attackHoldHops_ = std::max(ctx_.attackHoldHops_, 16u);
            }
            ctx_.sustainHops_ = 0;
        } else if (ctx_.envRms_ > 1e-6 && rms > ctx_.envRms_ * 1.42 && rms > 0.00035) {
            ctx_.onsetActiveHops_ = std::max(ctx_.onsetActiveHops_, 13u);
            if (rms > ctx_.envRms_ * 1.72) {
                ctx_.hardOnsetHops_ = std::max(ctx_.hardOnsetHops_, 15u);
            }
            if (ctx_.config_.mode == Mode::mono && rms > ctx_.gate_ * 1.75) {
                ctx_.attackHoldHops_ = std::max(ctx_.attackHoldHops_, 16u);
            }
            ctx_.sustainHops_ = 0;
        }
    }
    ctx_.prevRms_ = rms;
    ctx_.envRms_ = (rms > ctx_.envRms_) ? rms : (ctx_.envRms_ * 0.92 + rms * 0.08);

    const bool strongMode = (ctx_.config_.noiseSuppression == NoiseSuppression::strong);
    const bool isPickup = (ctx_.config_.inputProfile == InputProfile::pickup);
    const double baseGate = strongMode ? std::min(0.05623413, ctx_.gate_ * 1.50) : ctx_.gate_;
    const double timeGateBase = (ctx_.config_.mode == Mode::mono && strongMode)
        ? std::min(0.05623413, ctx_.gate_ * 1.08)
        : baseGate;
    const bool pllHighConfSustain = (ctx_.config_.mode == Mode::mono && mono_.isVoiced() && !isPickup &&
                                     mono_.hasSustainLock(strongMode));
    const double sustainGateMul = pllHighConfSustain
        ? (strongMode ? 0.088 : 0.086)
        : (strongMode ? (isPickup ? 0.36 : 0.140) : (isPickup ? 0.34 : 0.145));
    const bool attackBridging = (ctx_.config_.mode == Mode::mono && strongMode && !mono_.isVoiced() && ctx_.attackHoldHops_ > 0);
    if (ctx_.attackHoldHops_ > 0) --ctx_.attackHoldHops_;
    const double idleMonoGateMul = attackBridging
        ? (isPickup ? 0.58 : 0.58)
        : (strongMode ? 0.88 : (isPickup ? 0.78 : 0.90));
    const double effectiveGate = (ctx_.config_.mode == Mode::mono && mono_.isVoiced())
        ? std::max(1e-6, timeGateBase * sustainGateMul)
        : (ctx_.config_.mode == Mode::mono ? timeGateBase * idleMonoGateMul : baseGate);

    const std::size_t minReadySamples = (ctx_.config_.mode == Mode::mono && ctx_.config_.inputProfile == InputProfile::mic)
        ? middleSize
        : shortSize;
    if (muted_ || rms < effectiveGate || input_.end_ < minReadySamples) {
        strings_.lostSignal();
        if (!muted_) {
            if (idleSilenceHops_ < 10000u) ++idleSilenceHops_;
            const bool fastCalibrating = (idleSilenceHops_ <= 30u || ctx_.middle_.isSettling() || ctx_.long_.isSettling());
            mono_.clearMonoTrackState();
            mono_.tickIdleSilence(rms);
            ctx_.prevCleanSpecRms_ *= 0.82;
            ctx_.prevMusicalSpecRms_ *= 0.82;
            ctx_.prevHighBandRms_ *= 0.82;
            ctx_.prevShortHiRms_ *= 0.82;
            ctx_.envMusicalRms_ *= 0.85;
            if (rms > 1e-6 && input_.end_ >= shortSize) {
                ctx_.ambientEnvRms_ = (ctx_.ambientEnvRms_ <= 0.0)
                    ? (rms * 0.82)
                    : ((rms < ctx_.ambientEnvRms_)
                        ? (0.85 * ctx_.ambientEnvRms_ + 0.15 * rms)
                        : std::min(0.015, 0.985 * ctx_.ambientEnvRms_ + 0.015 * rms));
            }
            if (input_.end_ >= shortSize && (fastCalibrating || (ctx_.sequence_ & 3u) == 1u)) {
                ctx_.short_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
            }
            if (input_.end_ >= middleSize && (fastCalibrating || (ctx_.sequence_ & 3u) == 0u)) {
                ctx_.middle_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
            }
            if (input_.end_ >= longSize && (fastCalibrating ? ((ctx_.sequence_ & 1u) == 0u) : ((ctx_.sequence_ & 7u) == 2u))) {
                ctx_.long_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
            }
            mono_.learnIdle(fastCalibrating, baseGate);
        }
        return result;
    }
    idleSilenceHops_ = 0;

    const Spectrum& refSpec = useLowPolyWindow_ ? ctx_.long_ : ctx_.middle_;
    FreezeMask freeze{};
    if (ctx_.config_.mode == Mode::poly) {
        const bool floorReady = !refSpec.isSettling();
        if (floorReady && (strings_.hasActiveStrings() || ctx_.onsetActiveHops_ > 0)) {
            polyFreezeTailHops_ = 68;
        } else if (polyFreezeTailHops_ > 0) {
            --polyFreezeTailHops_;
        }
        const bool protectTargets = floorReady &&
                                    ((ctx_.onsetActiveHops_ > 0) ||
                                     strings_.hasActiveStrings() ||
                                     (polyFreezeTailHops_ > 0) ||
                                     (isPickup && rms > baseGate * 1.8) ||
                                     (ctx_.lastBgNoiseRatio_ < 0.30 && rms > baseGate * 2.2));
        if (floorReady) {
            strings_.fillFreezeMask(freeze, protectTargets);
        }
    } else if (mono_.isVoiced()) {
        freeze.hz[0] = (mono_.lastHz() > 0.0) ? mono_.lastHz() : mono_.activeHz();
        freeze.count = 1;
    }

    const double lowerHz = computeEffectiveLowerHz(ctx_.config_);
    const double upperHz = analysisUpperHz(ctx_.config_.mode, input_.rate_);
    const bool subLow = (ctx_.config_.mode != Mode::poly && lowerHz < subLowWindowHz &&
                         ((mono_.lastHz() > 0.0 && mono_.lastHz() < subLowWindowHz) ||
                          (ctx_.config_.lockedTargetHz > 0.0 && ctx_.config_.lockedTargetHz < subLowWindowHz)));
    ++ctx_.sustainHops_;
    const bool freshAttack = (ctx_.sustainHops_ <= 6 && (!mono_.isVoiced() || ctx_.onsetActiveHops_ > 0));
    const bool ultraDeepLocked = (ctx_.config_.lockedTargetHz > 0.0 && ctx_.config_.lockedTargetHz < 27.0) ||
                                 (ctx_.config_.stringCount > 0 && lowerHz < 19.5);
    const bool fastPitchGlide = (mono_.isVoiced() && mono_.fastGlide() && mono_.lastHz() >= 102.0);
    const bool deepBass = (!freshAttack || ultraDeepLocked) && !fastPitchGlide &&
                          ((lowerHz < 45.0 && mono_.isVoiced()) || (mono_.lastHz() > 0.0 && mono_.lastHz() < 115.0) || ultraDeepLocked);
    const bool sustainLow = (ctx_.config_.mode == Mode::mono && ctx_.sustainHops_ >= 8 && !fastPitchGlide &&
                             (useLowPolyWindow_ || (mono_.lastHz() > 0.0 && mono_.lastHz() < lowWindowHz)));
    const bool low = (ctx_.config_.mode == Mode::poly ? useLowPolyWindow_ : (deepBass || sustainLow));
    std::size_t size = (input_.end_ >= middleSize + input_.hop_) ? middleSize : shortSize;
    if (low && input_.end_ >= longSize + input_.hop_) size = longSize;
    if (subLow && input_.end_ >= ultraSize + input_.hop_) size = ultraSize;

    Spectrum* specPtr = (size == ultraSize) ? &ctx_.ultra_
                      : (size == longSize)  ? &ctx_.long_
                      : (size == middleSize) ? &ctx_.middle_ : &ctx_.short_;
    if (specPtr == &ctx_.ultra_ && !ctx_.ultra_.isFloorSeeded() && ctx_.long_.isFloorSeeded()) {
        ctx_.ultra_.seedFloorFrom(ctx_.long_);
    } else if (specPtr == &ctx_.long_ && !ctx_.long_.isFloorSeeded() && ctx_.middle_.isFloorSeeded()) {
        ctx_.long_.seedFloorFrom(ctx_.middle_);
    } else if (specPtr == &ctx_.middle_ && !ctx_.middle_.isFloorSeeded() && ctx_.long_.isFloorSeeded()) {
        ctx_.middle_.seedFloorFrom(ctx_.long_);
    }

    PeakFrame peaks = specPtr->analyse(input_.ring_, input_.end_, input_.rate_, input_.hop_, lowerHz, freeze,
                                       ctx_.onsetActiveHops_ > 0, ctx_.config_.noiseSuppression,
                                       ctx_.config_.inputProfile, baseGate);
    ctx_.lastBgNoiseRatio_ = peaks.bgNoiseRatio;
    result.windowSamples = size * input_.factor_;
    result.centerSample = input_.inputSamples_ - (size / 2 - 1) * input_.factor_ - input_.groupDelay();

    const double minOnsetFloor = std::max(0.00032, baseGate * 0.68);
    const double refMusPrev = (!isPickup && ctx_.prevMusicalSpecRms_ > 1e-6) ? ctx_.prevMusicalSpecRms_ : ctx_.prevCleanSpecRms_;
    const bool cleanTrebleJump = (ctx_.prevHighBandRms_ > 1e-6 &&
                                  peaks.highBandRms > ctx_.prevHighBandRms_ * 1.68 &&
                                  peaks.highBandRms > minOnsetFloor * 0.80);
    const bool musicalEnvJump = (!isPickup &&
                                 ((ctx_.prevMusicalSpecRms_ <= minOnsetFloor * 0.50 && peaks.musicalRms > minOnsetFloor * 0.92) ||
                                  (ctx_.prevMusicalSpecRms_ > 1e-6 && peaks.musicalRms > ctx_.prevMusicalSpecRms_ * 1.52 && peaks.musicalRms > minOnsetFloor) ||
                                  (ctx_.envMusicalRms_ > 1e-6 && peaks.musicalRms > ctx_.envMusicalRms_ * 1.62 && peaks.musicalRms > minOnsetFloor)));
    ctx_.envMusicalRms_ = (peaks.musicalRms > ctx_.envMusicalRms_)
        ? peaks.musicalRms
        : (ctx_.envMusicalRms_ * 0.90 + peaks.musicalRms * 0.10);
    const double fluxRatioReq = (peaks.bgNoiseRatio >= 0.34) ? 0.92 : ((peaks.bgNoiseRatio < 0.24) ? 0.50 : 0.68);
    const bool narrowbandFluxJump = (refMusPrev > 1e-6 &&
                                     peaks.onsetFluxRms > refMusPrev * fluxRatioReq &&
                                     peaks.onsetFluxRms > minOnsetFloor * 0.85);
    const bool strongMusicalJump = (!isPickup && peaks.musicalRms > minOnsetFloor * 1.55 &&
                                    (ctx_.prevMusicalSpecRms_ <= minOnsetFloor * 0.55 || peaks.musicalRms > ctx_.prevMusicalSpecRms_ * 1.68));
    const bool genuineHarmonicImpact = strongMusicalJump ||
                                       (refMusPrev > 1e-6 && peaks.onsetFluxRms > refMusPrev * 1.15 && peaks.onsetFluxRms > minOnsetFloor * 1.35) ||
                                       (peaks.highBandRms > ctx_.prevHighBandRms_ * 1.92 && peaks.highBandRms > minOnsetFloor * 1.65 &&
                                        peaks.onsetFluxRms > minOnsetFloor * 1.10);
    const bool strongPolyRestrum = (ctx_.config_.mode == Mode::poly && refMusPrev > 1e-6 &&
                                    peaks.onsetFluxRms > refMusPrev * 1.05 &&
                                    peaks.onsetFluxRms > minOnsetFloor * 1.25);
    const bool dmaBroadbandWake = (ctx_.config_.inputProfile == InputProfile::mic &&
                                   !mono_.isVoiced() &&
                                   ctx_.weakWakeHops_ == 0 &&
                                   peaks.liveWinFrac < 0.96 &&
                                   ctx_.liveSignalHops_ <= 18u &&
                                   peaks.bgNoiseRatio >= 0.20 &&
                                   peaks.rawHiFlatness >= 0.45);
    if (dmaBroadbandWake) {
        ctx_.onsetActiveHops_ = 0;
        ctx_.hardOnsetHops_ = 0;
        ctx_.attackBlankHops_ = 0;
    }
    const bool ambientWindowFilling = dmaBroadbandWake ||
                                      (ctx_.config_.inputProfile == InputProfile::mic &&
                                       !mono_.isVoiced() &&
                                       peaks.liveWinFrac < 0.96 &&
                                       peaks.rawSpectralRms < std::max(0.0035, baseGate * 6.8));
    if (!muted_ && !ambientWindowFilling && rms >= timeGateBase * 0.85 &&
        (cleanTrebleJump || narrowbandFluxJump || musicalEnvJump)) {
        if (ctx_.config_.mode == Mode::poly && (!strings_.hasActiveStrings() || strongPolyRestrum)) {
            ctx_.attackBlankHops_ = std::max(ctx_.attackBlankHops_, 4u);
            ctx_.onsetActiveHops_ = std::max(ctx_.onsetActiveHops_, 9u);
        } else {
            ctx_.onsetActiveHops_ = std::max(ctx_.onsetActiveHops_, 10u);
            if (genuineHarmonicImpact) {
                ctx_.hardOnsetHops_ = std::max(ctx_.hardOnsetHops_, 16u);
            }
        }
        ctx_.sustainHops_ = 0;
    }
    ctx_.prevHighBandRms_ = (peaks.highBandRms > ctx_.prevHighBandRms_)
        ? peaks.highBandRms
        : (ctx_.prevHighBandRms_ * 0.86 + peaks.highBandRms * 0.14);
    ctx_.prevCleanSpecRms_ = (peaks.spectralRms > ctx_.prevCleanSpecRms_)
        ? peaks.spectralRms
        : (ctx_.prevCleanSpecRms_ * 0.88 + peaks.spectralRms * 0.12);
    ctx_.prevMusicalSpecRms_ = (peaks.musicalRms > ctx_.prevMusicalSpecRms_)
        ? peaks.musicalRms
        : (ctx_.prevMusicalSpecRms_ * 0.86 + peaks.musicalRms * 0.14);
    if (ctx_.config_.mode == Mode::mono && ctx_.config_.inputProfile == InputProfile::mic &&
        !mono_.isVoiced() && ctx_.onsetActiveHops_ == 0 && ctx_.weakWakeHops_ == 0 &&
        peaks.liveWinFrac >= 0.96 && peaks.musicalRms > 1e-7) {
        if (ctx_.ambientEnvRms_ <= 0.0) {
            if (peaks.bgNoiseRatio >= 0.24 && peaks.musicalRms < std::max(0.010, baseGate * 20.0)) {
                ctx_.ambientEnvRms_ = peaks.musicalRms;
            }
        } else if (peaks.musicalRms < ctx_.ambientEnvRms_) {
            ctx_.ambientEnvRms_ = 0.85 * ctx_.ambientEnvRms_ + 0.15 * peaks.musicalRms;
        } else if (peaks.bgNoiseRatio >= 0.24 && peaks.rawHiFlatness >= 0.42) {
            ctx_.ambientEnvRms_ = std::min(0.015, 0.992 * ctx_.ambientEnvRms_ + 0.008 * peaks.musicalRms);
        }

    }

    if (ctx_.config_.mode == Mode::poly) {
        if (peaks.spectralRms < effectiveGate * 0.65 && peaks.maxSnr < 3.3) {
            strings_.lostSignal();
            return result;
        }
        if (ctx_.onsetActiveHops_ > 0) --ctx_.onsetActiveHops_;
        if (specPtr->isSettling() && peaks.bgNoiseRatio >= 0.30) {
            strings_.lostSignal();
            return result;
        }
        if (ctx_.attackBlankHops_ > 0) {
            --ctx_.attackBlankHops_;
            strings_.restorePublished(result);
            return result;
        }
        strings_.analyse(peaks, ctx_.config_.inputProfile, ctx_.config_.noiseSuppression, ctx_.config_.responseMode, baseGate, result);
        return result;
    }

    return mono_.analyse(result, peaks, *specPtr, size, lowerHz, upperHz, freeze,
                         baseGate, effectiveGate, ultraDeepLocked);
}

}  // namespace model110
