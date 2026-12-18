#include "mono/mono_engine.hpp"

namespace model110::detail {

void MonoEngine::clearMonoTrackState() noexcept {
    prevLineHz_ = 0.0;
    prevLineSnr_ = 0.0;
    lastSlowPreLockCents_ = 0.0;
    prevOctBaseHz_ = 0.0;
    prevOctSh1f_.fill(0.0);
    prevOctSh2f_.fill(0.0);
    upwardOctaveHops_ = 0;
    upwardOctaveTargetHz_ = 0.0;
    suppressedLegato_.fill(SuppressedLegatoNote{});
    bassPrior_.fill(BassAntecedent{});
    legatoPrevMidBaseHz_ = 0.0;
    legatoPrevShBaseHz_ = 0.0;
    prevMidStateAmp0_.fill(0.0);
    prevMidStateAmp1_.fill(0.0);
    maxMidStateAmp_.fill(0.0);
    prevShStateAmp0_.fill(0.0);
    prevShStateAmp1_.fill(0.0);
    maxShStateAmp_.fill(0.0);
    legatoSwitchHops_ = 0;
    legatoTargetHz_ = 0.0;
    ctx_.weakWakeHops_ = 0;
    semitoneOverlapHops_ = 0;
    for (std::size_t i = 0; i <= CausalPitchHmm::kMaxVoices; ++i) {
        prevTrebleAge_[i] = 0;
        prevTrebleCandHz_[i] = 0.0;
        prevTrebleCandScore_[i] = 0.0;
    }
    if (recentTrebleHoldHops_ > 0) --recentTrebleHoldHops_;
    hmm_.forceUnvoiced(ctx_.prevCleanSpecRms_);
    resetNoteLoopOnly();
}

void MonoEngine::resetNoteLoopOnly() noexcept {
    lastMonoHz_ = 0.0;
    lastTargetHz_ = 0.0;
    lastClarity_ = 0.0;
    lastMatchedString_ = -1;
    ctx_.attackBlankHops_ = 0;
    ctx_.hardOnsetHops_ = 0;
    repluckClampHops_ = 0;
    ctx_.sustainHops_ = 0;
    acqCount_ = 0;
    acqBuf_.fill(0.0);
    pitchHistCount_ = 0;
    pitchHistHead_ = 0;
    noteTrackHops_ = 0;
    pllCoastHops_ = 0;
    pegCatchupHops_ = 0;
    slowPegVotes_ = 0;
    lastSlowPegDelta_ = 0.0;
    lastPegSlew01_ = 0.0;
    lowPersistHz_ = 0.0;
    pendingLowPersistHz_ = 0.0;
    pendingLowPersistScore_ = 0.0;
    lowPersistHops_ = 0;
    filtTargetHz_ = 0.0;
    trackedStateIdx_ = 0;
    monoKalman_.reset();
    for (auto& hk : harmKalman_) hk.reset();
    fletcher_.reset();
    pitchHist_.fill(0.0);
    lockIn_.reset();
    lastHarmonics_ = {};
    populateEmptyHarmonics(lastHarmonics_);
}

bool MonoEngine::resolveMonoTarget(double hz, double& outTargetHz, int& outMatchedString) const {
    if (ctx_.config_.mode == Mode::mono && ctx_.config_.lockedTargetHz > 0.0) {
        const double diff = std::abs(cents(hz, ctx_.config_.lockedTargetHz));
        if (ctx_.config_.monoSnapRangeCents > 0.0 && diff > ctx_.config_.monoSnapRangeCents) return false;
        outTargetHz = ctx_.config_.lockedTargetHz;
        outMatchedString = -1;
        for (std::size_t i = 0; i < ctx_.config_.stringCount; ++i) {
            if (std::abs(cents(ctx_.config_.targetsHz[i], ctx_.config_.lockedTargetHz)) < 0.05) {
                outMatchedString = static_cast<int>(i);
                break;
            }
        }
        return true;
    }

    if (ctx_.config_.stringCount > 0) {
        std::size_t bestIdx = 0;
        double bestAbs = std::abs(cents(hz, ctx_.config_.targetsHz[0]));
        for (std::size_t i = 1; i < ctx_.config_.stringCount; ++i) {
            const double c = std::abs(cents(hz, ctx_.config_.targetsHz[i]));
            if (c < bestAbs - 1e-6) {
                bestAbs = c;
                bestIdx = i;
            }
        }
        const double snapLim = (hmm_.isVoiced() && hmm_.activeMatchedStr_ == static_cast<int>(bestIdx))
            ? (ctx_.config_.monoSnapRangeCents + 12.0)
            : ctx_.config_.monoSnapRangeCents;
        if (ctx_.config_.monoSnapRangeCents > 0.0 && bestAbs > snapLim) return false;
        outTargetHz = ctx_.config_.targetsHz[bestIdx];
        outMatchedString = static_cast<int>(bestIdx);
        return true;
    }

    // Only the target is rounded. Preserve the measured frequency and true
    // deviation in the outer 6c beyond each endpoint's nearest-note boundary.
    if (!insideChromaticRange(hz, ctx_.config_.referenceHz)) return false;
    const double semitones = std::clamp(std::round(12.0 * std::log2(hz / ctx_.config_.referenceHz)),
                                        firstChromaticMidi - 69.0, lastChromaticMidi - 69.0);
    outTargetHz = ctx_.config_.referenceHz * std::exp2(semitones / 12.0);
    outMatchedString = -1;
    return true;
}

int MonoEngine::resolveHmmStateIndex(double hz, int matchedString) const noexcept {
    if (ctx_.config_.mode == Mode::mono && ctx_.config_.lockedTargetHz > 0.0) {
        return 1;
    }
    if (ctx_.config_.stringCount > 0 && matchedString >= 0) {
        return std::clamp(matchedString + 1, 1, CausalPitchHmm::kMaxVoices);
    }
    // Match the rounded target even within the C0 and C8 edge margins.
    const int midi = static_cast<int>(std::lround(69.0 + 12.0 * std::log2(std::max(1.0, hz) / ctx_.config_.referenceHz)));
    return std::clamp(midi, firstChromaticMidi, lastChromaticMidi) - 7;
}

int MonoEngine::activeHmmVoiceCount() const noexcept {
    if (ctx_.config_.mode == Mode::mono && ctx_.config_.lockedTargetHz > 0.0) return 1;
    if (ctx_.config_.stringCount > 0) {
        return std::clamp(static_cast<int>(ctx_.config_.stringCount), 1, CausalPitchHmm::kMaxVoices);
    }
    return CausalPitchHmm::kMaxVoices;
}

void MonoEngine::reset() noexcept {
    overlapMiddle_.reset();
    overlapMidNsdf_.reset();
    overlapLong_.reset();
    subSpec1024_.reset();
    subSpec2048_.reset();
    trebleSidecar_.reset();
    nsdf_.reset();
    subNsdf_.reset();
    semitoneOverlapHops_ = 0;
    hmm_.reset();
    fletcher_.reset();
    clearMonoTrackState();
}

void MonoEngine::learnIdle(bool fastCalibrating, double baseGate) {
    if (fastCalibrating ? ((ctx_.sequence_ & 3u) == 0u) : ((ctx_.sequence_ & 15u) == 4u)) {
        if (input_.subEnd_ >= 2048) {
            subSpec2048_.learnIdleFloor(input_.subRing_, input_.subEnd_, ctx_.config_.noiseSuppression);
        } else if (input_.subEnd_ >= 1024) {
            subSpec1024_.learnIdleFloor(input_.subRing_, input_.subEnd_, ctx_.config_.noiseSuppression);
        }
    }
    if (ctx_.config_.mode == Mode::mono && ctx_.config_.sampleRate >= 24000 &&
        (fastCalibrating ? ((ctx_.sequence_ & 3u) == 3u) : ((ctx_.sequence_ & 15u) == 9u))) {
        const std::uint64_t syncIdleRaw = (input_.rawEnd_ > input_.groupDelay())
            ? (input_.rawEnd_ - input_.groupDelay())
            : 0;
        if (syncIdleRaw >= TrebleHarmonicSidecar::kFftSize) {
            trebleSidecar_.learnIdle(input_.rawRing_, syncIdleRaw, static_cast<double>(ctx_.config_.sampleRate));
        }
    }
    if (ctx_.config_.mode == Mode::mono && ctx_.config_.inputProfile == InputProfile::mic) {
        const double idleLowerHz = std::min(16.0, computeEffectiveLowerHz(ctx_.config_));
        const std::uint64_t nsdfMask = fastCalibrating ? 3u : 15u;
        if (input_.end_ >= middleSize && (ctx_.sequence_ & nsdfMask) == 1u) {
            (void)nsdf_.analyse(input_.ring_, input_.end_, middleSize, input_.rate_, idleLowerHz, 1200.0,
                                {}, false, ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, baseGate, false, false);
        }
        if (input_.end_ >= longSize && (ctx_.sequence_ & nsdfMask) == (fastCalibrating ? 2u : 6u)) {
            (void)nsdf_.analyse(input_.ring_, input_.end_, longSize, input_.rate_, idleLowerHz, 1200.0,
                                {}, false, ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, baseGate, false, false);
        }
        if (input_.subEnd_ >= 1024 && (ctx_.sequence_ & nsdfMask) == (fastCalibrating ? 3u : 11u)) {
            const std::size_t sWin = (input_.subEnd_ >= 2048) ? 2048 : 1024;
            (void)subNsdf_.analyse(input_.subRing_, input_.subEnd_, sWin, input_.rate_ * 0.25, idleLowerHz, 1200.0,
                                   {}, false, ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, baseGate, true, false, 0.0);
        }
    }
}

Frame MonoEngine::analyse(Frame& result, const PeakFrame& peaks, const Spectrum& spectrum,
                          std::size_t size, double lowerHz, double upperHz, const FreezeMask& freeze,
                          double baseGate, double effectiveGate, bool ultraDeepLocked) {
    const bool strongMode = ctx_.config_.noiseSuppression == NoiseSuppression::strong;
    const bool isPickup = ctx_.config_.inputProfile == InputProfile::pickup;
    const bool allowInfrasonic = isPickup ||
                                 (ctx_.config_.lockedTargetHz > 0.0 && ctx_.config_.lockedTargetHz < 36.0) ||
                                 (ctx_.config_.stringCount > 0 && lowerHz < 27.0);

    // During a digital-zero -> piano attack the partly filled main
    // window can classify the first strike as ambient. Probe the existing
    // short bank once; only a prominent upper line can enter scoring early.
    std::optional<PeakFrame> bootShort;
    const bool anyMainSettling = spectrum.isSettling() || (input_.end_ >= longSize && ctx_.long_.isSettling());
    const bool settlingMic = ctx_.config_.inputProfile == InputProfile::mic && !hmm_.isVoiced() &&
        ctx_.onsetActiveHops_ == 0 && anyMainSettling &&
        (peaks.bgNoiseRatio >= 0.10 || peaks.rawSpectralRms < baseGate * 11.0);
    // A loud first strike can leave the main bank settling in Strong too.
    // Outside the weak-wake interval require a prominent upper-register line.
    const bool upperOnly = strongMode && ctx_.weakWakeHops_ == 0;
    const double probeMinHz = upperOnly ? 1900.0 : weakStartLineHz;
    if (settlingMic && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        size != shortSize && upperHz > probeMinHz && ctx_.liveSignalHops_ <= 18u) {
        bootShort.emplace(ctx_.short_.analyse(input_.ring_, input_.end_, input_.rate_, input_.hop_, lowerHz, freeze, true,
                                         ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, baseGate, true));
        const double minLine = std::max(baseGate * 0.50, bootShort->bandCleanRms(weakStartLineHz, upperHz) * 0.56);
        for (const auto& p : bootShort->peaks) {
            if (p.hz > probeMinHz && p.hz <= upperHz && p.snr >= (upperOnly ? 8.0 : 7.0) && p.amplitude >= minLine) {
                ctx_.onsetActiveHops_ = 2;
                break;
            }
        }
    }
    if (settlingMic && ctx_.onsetActiveHops_ == 0) {
        if (&spectrum != &ctx_.long_ && input_.end_ >= longSize) {
            ctx_.long_.learnIdleFloor(input_.ring_, input_.end_, ctx_.config_.noiseSuppression);
        }
        if (input_.end_ >= middleSize) {
            (void)nsdf_.analyse(input_.ring_, input_.end_, (input_.end_ >= longSize) ? longSize : middleSize, input_.rate_, lowerHz, upperHz,
                                freeze, false, ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, baseGate, allowInfrasonic, false);
        }
        if (input_.subEnd_ >= 1024) {
            const bool useS2048 = (input_.subEnd_ >= 2048);
            if (useS2048) subSpec2048_.learnIdleFloor(input_.subRing_, input_.subEnd_, ctx_.config_.noiseSuppression);
            else subSpec1024_.learnIdleFloor(input_.subRing_, input_.subEnd_, ctx_.config_.noiseSuppression);
            const double subR = input_.rate_ * 0.25;
            (void)subNsdf_.analyse(input_.subRing_, input_.subEnd_, useS2048 ? 2048 : 1024, subR, lowerHz, std::min(upperHz, subR * 0.44),
                                   freeze, false, ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, baseGate, lowerHz < 36.0, false, 0.0);
        }
        return result;
    }

    // Stage 1 Periodicity Analysis (2048 nimble attack -> 4096 high-resolution sustain)
    const bool nimbleAttackWin = (ctx_.sustainHops_ < 12 && (!hmm_.isVoiced() || ctx_.onsetActiveHops_ > 0) && !ultraDeepLocked && input_.end_ >= middleSize);
    const std::size_t nsdfWin = nimbleAttackWin ? middleSize : ((input_.end_ >= longSize) ? longSize : size);
    NsdfResult nsdf = nsdf_.analyse(input_.ring_, input_.end_, nsdfWin, input_.rate_, lowerHz, upperHz,
                                    freeze, ctx_.onsetActiveHops_ > 0, ctx_.config_.noiseSuppression,
                                    ctx_.config_.inputProfile, baseGate, allowInfrasonic, false);
    if (!nsdf.valid && nsdfWin == middleSize && lowerHz < 52.0 && input_.end_ >= longSize) {
        nsdf = nsdf_.analyse(input_.ring_, input_.end_, longSize, input_.rate_, lowerHz, upperHz,
                             freeze, ctx_.onsetActiveHops_ > 0, ctx_.config_.noiseSuppression,
                             ctx_.config_.inputProfile, baseGate, allowInfrasonic, false);
    }
    const bool subBassDominated = (!isPickup && peaks.musicalRms > baseGate * 0.35 &&
                                   peaks.musicalRms < peaks.rawSpectralRms * 0.76);
    const bool needLowRumbleAssist = (lowerHz < 125.0 && (peaks.bgNoiseRatio >= 0.22 || subBassDominated)) &&
        ((!nsdf.valid || nsdf.clarity < 0.58 || subBassDominated) ||
         (lastMonoHz_ > 0.0 && lastMonoHz_ < 360.0 && nsdf_.clarityNearHz(nsdf, lastMonoHz_, 55.0) < 0.56));
    if (needLowRumbleAssist) {
        const std::size_t assistWin = (input_.end_ >= longSize) ? longSize : nsdfWin;
        const NsdfResult upperNsdf = nsdf_.analyse(input_.ring_, input_.end_, assistWin, input_.rate_, lowerHz, upperHz,
                                                   freeze, ctx_.onsetActiveHops_ > 0, ctx_.config_.noiseSuppression,
                                                   ctx_.config_.inputProfile, baseGate, false, true);
        if (upperNsdf.valid && (!nsdf.valid || subBassDominated || upperNsdf.clarity > nsdf.clarity + 0.06)) {
            NsdfResult merged = nsdf;
            for (const auto& km : upperNsdf.maxima) {
                if (lastMonoHz_ > 0.0 && km.hz < lastMonoHz_ * 0.88 && !subBassDominated) continue;
                if (km.hz < 1150.0) {
                    merged.maxima.push_back(km);
                    merged.maxClarity = std::max(merged.maxClarity, km.clarity);
                }
            }
            if (!merged.valid && upperNsdf.valid) {
                merged.valid = true;
                merged.hz = upperNsdf.hz;
                merged.clarity = upperNsdf.clarity;
            }
            nsdf = std::move(merged);
        }
    }

    return finishMonoFrame(result, nsdf, peaks, size, lowerHz, upperHz, freeze, baseGate, effectiveGate,
                           bootShort ? &*bootShort : nullptr);
}

Frame MonoEngine::finishMonoFrame(Frame& result,
                      const NsdfResult& nsdf,
                      const PeakFrame& peaks,
                      std::size_t size,
                      double lowerHz,
                      double upperHz,
                      const FreezeMask& freeze,
                      double baseGate,
                      double effectiveGate,
                      const PeakFrame* bootShort) {
    const bool chromaticMode = (ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0);
    const bool strongMode = (ctx_.config_.noiseSuppression == NoiseSuppression::strong);
    const bool onsetActive = (ctx_.onsetActiveHops_ > 0);
    const bool hardPluckOnset = (ctx_.hardOnsetHops_ > 0);
    const bool inAttackBlank = (ctx_.attackBlankHops_ > 0);
    if (ctx_.attackBlankHops_ > 0) --ctx_.attackBlankHops_;
    if (ctx_.onsetActiveHops_ > 0) --ctx_.onsetActiveHops_;
    if (ctx_.hardOnsetHops_ > 0) --ctx_.hardOnsetHops_;
    if (semitoneOverlapHops_ > 0) --semitoneOverlapHops_;

    HopEvidence hop{peaks, freeze, size, lowerHz, upperHz, baseGate,
                    chromaticMode, strongMode, onsetActive, hardPluckOnset, inAttackBlank,
                    activeHmmVoiceCount(),
                    chromaticMode && ctx_.config_.inputProfile == InputProfile::mic && lowerHz < 68.0};
    // Pre-HMM Carrier-Tracking PLL Step:
    // Demodulates 1f..6f continuously BEFORE candidate scoring so late single-partial tails (e.g. 2f or 3f alone
    // on 6E2/D2/C#2 after 0.7s) and live cross-semitone peg turns remain phase-locked down to the true CNR floor!
    if (hmm_.isVoiced() && lockIn_.isActive() && !hop.inAttackBlank) {
        const double refTarget = (lastTargetHz_ > 0.0) ? lastTargetHz_ : hmm_.activeTargetHz_;
        lockIn_.stepHop(0.0, refTarget, input_.ring_, input_.end_, input_.hop_, input_.rate_, ctx_.config_.inputProfile, hop.baseGate, &hop.peaks, fletcher_.alphaB, false);
        hop.pllSteppedPreHmm = true;
        lockIn_.estimateFundamentalHz(fletcher_.alphaB, hop.prePllF0, hop.prePllConf, hop.prePllTracks);
    }

    const bool pllHoldingMusical = (hop.pllSteppedPreHmm && hop.prePllConf >= (hop.strongMode ? 0.45 : 0.48) &&
                                    hop.prePllF0 >= 40.0 && !lockIn_.hasPartialSurge());
    if (ctx_.config_.inputProfile == InputProfile::mic && hmm_.isVoiced() &&
        hmm_.activeHz_ >= 68.0 && !pllHoldingMusical &&
        hop.peaks.musicalRms < effectiveGate * (hop.strongMode ? 0.28 : 0.42) && !hop.onsetActive) {
        clearMonoTrackState();
        return result;
    }

    pendingLowPersistHz_ = 0.0;
    pendingLowPersistScore_ = 0.0;

    analyseMidrange(hop, nsdf);
    mergeShortWindow(hop, bootShort);
    mergeLongWindow(hop, result, nsdf);
    mergeSubBass(hop);
    updatePersistence(hop);

    const double hmmEnvRms = (ctx_.config_.inputProfile == InputProfile::mic && hop.lowerHz >= 25.0)
        ? std::max(hop.activeMonoPeaks->musicalRms, lockIn_.compositeCarrierRms())
        : hop.activeMonoPeaks->spectralRms;
    if (ctx_.config_.inputProfile == InputProfile::mic) {
        suppressOvertones(hop);
        verifyTreble(hop);
    }
    return selectAndPublish(hop, result, hmmEnvRms);
}

}  // namespace model110::detail
