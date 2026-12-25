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
    if (ctx_.config_.mode == Mode::mono) mono_.analyse(result);
    else analyseStrings(result);
    return result;
}

// POLY: all strings of a chord at once.
void Tuner::Impl::analyseStrings(Frame& result) {
    const double rms = result.rms;
    result.stringCount = std::min(ctx_.config_.stringCount, maxPolyStrings);
    for (std::size_t i = 0; i < result.stringCount; ++i) {
        result.strings[i].targetHz = ctx_.config_.targetsHz[i];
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
    const bool ambientStreamWake = !ctx_.streamLive_ && rms >= liveStreamMin && rms < std::max(0.0038, ctx_.gate_ * 7.5);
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
        const bool risingHardCross = (ctx_.prevRms_ <= 0.015 && rms > 0.020);
        if (fromSilence || sharpJump || risingHardCross) {
            ctx_.attackBlankHops_ = 4u;
            ctx_.onsetActiveHops_ = 9u;
        } else if (ctx_.envRms_ > 1e-6 && rms > ctx_.envRms_ * 1.42 && rms > 0.00035) {
            ctx_.onsetActiveHops_ = std::max(ctx_.onsetActiveHops_, 13u);
        }
    }
    ctx_.prevRms_ = rms;
    ctx_.envRms_ = (rms > ctx_.envRms_) ? rms : (ctx_.envRms_ * 0.92 + rms * 0.08);

    const bool strongMode = (ctx_.config_.noiseSuppression == NoiseSuppression::strong);
    const bool isPickup = (ctx_.config_.inputProfile == InputProfile::pickup);
    const double baseGate = strongMode ? std::min(0.05623413, ctx_.gate_ * 1.50) : ctx_.gate_;
    if (muted_ || rms < baseGate || input_.end_ < shortSize) {
        strings_.lostSignal();
        if (!muted_) {
            if (idleSilenceHops_ < 10000u) ++idleSilenceHops_;
            const bool fastCalibrating = (idleSilenceHops_ <= 30u || ctx_.middle_.isSettling() || ctx_.long_.isSettling());
            ctx_.attackBlankHops_ = 0;
            ctx_.prevCleanSpecRms_ *= 0.82;
            ctx_.prevMusicalSpecRms_ *= 0.82;
            ctx_.prevHighBandRms_ *= 0.82;
            ctx_.envMusicalRms_ *= 0.85;
            if (input_.end_ >= shortSize && (fastCalibrating || (ctx_.sequence_ & 3u) == 1u)) {
                ctx_.short_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
            }
            if (input_.end_ >= middleSize && (fastCalibrating || (ctx_.sequence_ & 3u) == 0u)) {
                ctx_.middle_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
            }
            if (input_.end_ >= longSize && (fastCalibrating ? ((ctx_.sequence_ & 1u) == 0u) : ((ctx_.sequence_ & 7u) == 2u))) {
                ctx_.long_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
            }
        }
        return;
    }
    idleSilenceHops_ = 0;

    const Spectrum& refSpec = useLowPolyWindow_ ? ctx_.long_ : ctx_.middle_;
    FreezeMask freeze{};
    const bool floorReady = !refSpec.isSettling();
    if (floorReady && (strings_.hasActiveStrings() || ctx_.onsetActiveHops_ > 0)) {
        polyFreezeTailHops_ = 68;
    } else if (polyFreezeTailHops_ > 0) {
        --polyFreezeTailHops_;
    }
    if (floorReady) {
        const bool protectTargets = ctx_.onsetActiveHops_ > 0 || strings_.hasActiveStrings() || polyFreezeTailHops_ > 0 ||
                                    (isPickup && rms > baseGate * 1.8) ||
                                    (ctx_.lastBgNoiseRatio_ < 0.30 && rms > baseGate * 2.2);
        strings_.fillFreezeMask(freeze, protectTargets);
    }

    const double lowerHz = computeEffectiveLowerHz(ctx_.config_);
    std::size_t size = (input_.end_ >= middleSize + input_.hop_) ? middleSize : shortSize;
    if (useLowPolyWindow_ && input_.end_ >= longSize + input_.hop_) size = longSize;

    Spectrum* specPtr = (size == longSize) ? &ctx_.long_ : (size == middleSize) ? &ctx_.middle_ : &ctx_.short_;
    if (specPtr == &ctx_.long_ && !ctx_.long_.isFloorSeeded() && ctx_.middle_.isFloorSeeded()) {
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
    const bool strongPolyRestrum = (refMusPrev > 1e-6 &&
                                    peaks.onsetFluxRms > refMusPrev * 1.05 &&
                                    peaks.onsetFluxRms > minOnsetFloor * 1.25);
    const bool dmaBroadbandWake = (ctx_.config_.inputProfile == InputProfile::mic &&
                                   peaks.liveWinFrac < 0.96 &&
                                   ctx_.liveSignalHops_ <= 18u &&
                                   peaks.bgNoiseRatio >= 0.20 &&
                                   peaks.rawHiFlatness >= 0.45);
    if (dmaBroadbandWake) {
        ctx_.onsetActiveHops_ = 0;
        ctx_.attackBlankHops_ = 0;
    }
    const bool ambientWindowFilling = dmaBroadbandWake ||
                                      (ctx_.config_.inputProfile == InputProfile::mic &&
                                       peaks.liveWinFrac < 0.96 &&
                                       peaks.rawSpectralRms < std::max(0.0035, baseGate * 6.8));
    if (!ambientWindowFilling && (cleanTrebleJump || narrowbandFluxJump || musicalEnvJump)) {
        if (!strings_.hasActiveStrings() || strongPolyRestrum) {
            ctx_.attackBlankHops_ = std::max(ctx_.attackBlankHops_, 4u);
            ctx_.onsetActiveHops_ = std::max(ctx_.onsetActiveHops_, 9u);
        } else {
            ctx_.onsetActiveHops_ = std::max(ctx_.onsetActiveHops_, 10u);
        }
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

    if (peaks.spectralRms < baseGate * 0.65 && peaks.maxSnr < 3.3) {
        strings_.lostSignal();
        return;
    }
    if (ctx_.onsetActiveHops_ > 0) --ctx_.onsetActiveHops_;
    if (specPtr->isSettling() && peaks.bgNoiseRatio >= 0.30) {
        strings_.lostSignal();
        return;
    }
    if (ctx_.attackBlankHops_ > 0) {
        --ctx_.attackBlankHops_;
        strings_.restorePublished(result);
        return;
    }
    strings_.analyse(peaks, ctx_.config_.inputProfile, ctx_.config_.noiseSuppression, ctx_.config_.responseMode, baseGate, result);
}

}  // namespace model110
