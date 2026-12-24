#include "mono/mono_engine.hpp"
#include "mono/settling.hpp"

namespace model110::detail {

void MonoEngine::clearMonoTrackState() noexcept {
    if (fadedHz_ > 0.0) {
        restingHz_ = fadedHz_;
        restHops_ = 0;
    }
    grownHz_ = fadedHz_ = wasShownHz_ = grownTop_ = 0.0;
    grownWatch_ = 0;
    attack_ = {};
    decay_ = {};
    recoveredBank_.reset();
    recoveredSequence_ = 0;
    recoveredHz_ = recoveredTarget_ = 0.0;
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
    partialEstimate_ = {};
    partialTrack_ = {};
    partialMotion_ = {};
    upperLockHz_ = 0.0;
    corroboratedHz_ = 0.0;
    partialMotionBlocked_ = false;
    cycle_ = {};
    turn_ = {};
    carrierRun_ = {};
    stackRun_ = {};
    clampRun_ = {};
    rootRun_ = {};
    sparseRun_ = {};
    reversalRun_ = {};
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
    resetPartialMotion();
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
    growth_.reset();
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
    restingHz_ = 0.0;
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
        decay_ = {};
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

// A short bank can resolve a struck fundamental before the main lobe has
// narrowed, or while a learned floor hides it in the longer window. Compare
// against the whole input, including inharmonic lines outside its own band.
void MonoEngine::reconcileResonance(HopEvidence& hop, const NsdfResult& nsdf) {
    if (!hop.chromaticMode || !hop.shortTreblePeaks || hop.liveOctaveUpHz > 0.0 ||
        legatoSwitchHops_ > 0 || (hmm_.isVoiced() && hmm_.voicedHops_ > 12)) return;
    const auto& pf = *hop.shortTreblePeaks;
    if (pf.rawSpectralRms < hop.baseGate * 2.0 || pf.bgNoiseRatio > 0.24) return;
    const auto it = std::max_element(pf.peaks.begin(), pf.peaks.end(),
        [](const Peak& a, const Peak& b) { return a.amplitude < b.amplitude; });
    if (it == pf.peaks.end()) return;
    const double f = it->hz;
    const double amp = it->amplitude;
    if (f < 115.0 || f > 1150.0 || it->snr < 9.0 || it->coherence < 0.76 ||
        it->sharpness < 0.56 || amp < 0.7 * pf.rawSpectralRms) return;

    // Preserve genuine lower fundamentals even when only their harmonics
    // survive. A visibly strong partial alone is insufficient to move up.
    if (hmm_.isVoiced() && hmm_.activeHz_ < f * 0.94) return;
    if (nsdf.valid && nsdf.clarity >= 0.55 && nsdf.hz < f * 0.76 &&
        CausalPitchHmm::isUpperIntegerOvertone(f, nsdf.hz)) return;
    if (pf.bandCleanRms(38.0, f * 0.79) > amp * 0.065) return;
    bool rival = false;
    for (const auto& c : hop.stateObs) {
        if (c.valid && c.hz > 1150.0 && c.hz > f * 1.78) rival = true;
        if (c.valid && c.hz < f * 0.88 && c.score >= 1.45) return;
    }
    const auto* mainLine = nearestPeak(hop.peaks, f, std::max(hop.peaks.bin, f * 0.012));
    // A keybed impulse can lead the string by a hop and then fall
    // much faster. A fading knock cannot displace a ringing note.
    if (mainLine && amp < 0.52 * mainLine->amplitude) return;
    if (rival && f < 240.0 && !std::any_of(hop.stateObs.begin(), hop.stateObs.end(),
        [f](const SwipeCandidate& c) {
            return c.valid && c.hz > 1150.0 && c.hz <= 12.0 * f;
        })) return;
    const bool supported = mainLine && mainLine->amplitude >= amp * 0.12 &&
        mainLine->snr >= 3.0 && mainLine->coherence >= 0.43;
    const bool periodic = nsdf.valid && nsdf.clarity >= 0.82 && std::abs(cents(nsdf.hz, f)) < 42.0;
    if (!supported && !periodic) return;
    if (!rival && (!periodic || f < 340.0)) return;
    if (hmm_.isVoiced() && hmm_.activeHz_ < f * 1.75 && !rival) return;
    // Even when its first partial is buried, lower spacing can be seen
    // in the odd members of a lower series.
    for (const auto& p : pf.peaks) {
        if (p.hz > f * 0.85 && p.hz < f * 1.15) continue;
        if (p.snr < 4.0 || p.amplitude < amp * 0.043) continue;
        const double order = p.hz / f;
        if (order < 0.8 || (order < 2.65 &&
                            std::abs(order - std::round(order)) > 0.09)) return;
    }
    if (!rival && pf.bandCleanRms(1.2 * f, hop.upperHz) > amp * 0.2) return;

    double target = 0.0;
    int match = -1;
    if (!resolveMonoTarget(f, target, match)) return;
    const int state = resolveHmmStateIndex(f, match);
    const auto idx = static_cast<std::size_t>(state);
    auto& root = hop.stateObs[idx];
    if (!root.valid || root.score < 1.65) {
        root = {true, state, match, f, target, 3.15, it->coherence, it->snr / (it->snr + 14.0)};
        hop.fromShortTreble[idx] = true;
        hop.fromSubBass[idx] = false;
    }
    for (auto& c : hop.stateObs) {
        if (!c.valid || c.hz < f * 1.78 || c.hz <= 1150.0) continue;
        if (pf.cleanAmpNearHz(c.hz) > amp * 0.85) continue;
        c.score = std::min(c.score, 0.5);
        root.score = std::max(root.score, 3.55);
    }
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
        reconcileResonance(hop, nsdf);
    }
    const double establishedHz = hmm_.isVoiced() && hmm_.voicedHops_ >= 24 ? hmm_.activeHz_ : 0.0;
    upperLockHz_ = 0.0;
    corroboratedHz_ = 0.0;
    followGrowth(hop);
    Frame published = selectAndPublish(hop, result, hmmEnvRms);
    if (grownHz_ <= 0.0 && fadedHz_ <= 0.0) recoverPartialSeries(published, hop, nsdf, establishedHz);
    measureDecay(published, hop);
    growth_.heard(input_.end_, published.mono.detection == Detection::tracked ? published.mono.hz : 0.0);
    if (plainOutput(hop)) return published;
    // History, recovery and all four phase tracks keep their own observations.
    const bool originalCarrier = published.mono.hz == lastMonoHz_;
    if (published.mono.detection == Detection::tracked && hop.turnCandidateHz > 0.0 &&
        published.mono.targetHz == lastTargetHz_ &&
        (published.mono.hz == lastMonoHz_ || published.mono.hz == motionOutputHz_) &&
        hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic)
        refineTurn(published.mono, hop);
    if (partialEstimate_.hz > 0.0 || partialTrack_.hz > 0.0)
        publishPartial(published.mono, hop, originalCarrier);
    // A separately verified upper stack may bridge a larger discrepancy.
    // Keep all other fallback estimates inside their original limit.
    const bool upper = upperLockHz_ > 0.0;
    const double fallback = upper ? upperLockHz_ : corroboratedHz_;
    if (fallback > 0 && published.mono.hz == lastMonoHz_ &&
        published.mono.detection == Detection::tracked && hop.chromaticMode && hop.turnSupported &&
        published.mono.targetHz == lastTargetHz_ && !hop.semitoneSwitchOnset &&
        !hop.confirmedTrebleRestrike && !hop.inAttackBlank && !hop.hardPluckOnset &&
        motionOutputHz_ <= 0 && postDipHz_ <= 0 &&
        std::abs(cents(fallback, lastMonoHz_)) < (upper ? 12.0 : 1.5) &&
        std::abs(cents(fallback, lastTargetHz_)) <= chromaticMarginCents &&
        insideChromaticRange(fallback, ctx_.config_.referenceHz))
        published.mono = tracked(fallback, lastTargetHz_);
    else
        partialMotion_.residual = {};
    if (published.mono.detection == Detection::tracked && published.mono.hz == lastMonoHz_ &&
        published.mono.targetHz == lastTargetHz_ && hop.turnSupported && hop.turnCandidateHz > 0.0 &&
        hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        !hop.semitoneSwitchOnset && !hop.inAttackBlank && !hop.confirmedTrebleRestrike &&
        !hop.hardPluckOnset && !semitoneOverlapHops_ && postDipHz_ <= 0.0 && motionOutputHz_ <= 0.0)
        reconcileRoot(published.mono, hop);
    return published;
}

void MonoEngine::publishPartial(Pitch& pitch, const HopEvidence& hop, bool originalCarrier) noexcept {
    const auto prior = partialTrack_;
    partialTrack_ = {};
    const bool same = prior.end + input_.hop_ == input_.end_ && prior.target == pitch.targetHz &&
                      prior.hz > 0.0 && pitch.targetHz == lastTargetHz_;
    const bool continuous = pitch.detection == Detection::tracked && hop.chromaticMode &&
        ctx_.config_.inputProfile == InputProfile::mic && !hop.semitoneSwitchOnset &&
        !hop.confirmedTrebleRestrike && !hop.inAttackBlank && postDipHz_ <= 0.0 &&
        originalCarrier && motionOutputHz_ <= 0.0;
    const bool accept = continuous && partialEstimate_.end == input_.end_ &&
        partialEstimate_.hz > 0.0 && hop.turnSupported && pitch.targetHz == partialEstimate_.target &&
        (pitch.hz == lastMonoHz_ || (partialEstimate_.split &&
         std::abs(cents(pitch.hz, lastMonoHz_)) <= 1.0 &&
         std::abs(cents(pitch.hz, partialEstimate_.hz)) <
             std::abs(cents(lastMonoHz_, partialEstimate_.hz)))) &&
        std::abs(cents(partialEstimate_.hz, lastMonoHz_)) <= 8.0;
    if (!accept) partialEstimate_ = {};

    double hz = partialEstimate_.hz;
    double separation = 0.0;
    bool split = partialEstimate_.split;
    bool measuredSplit = false;
    std::uint8_t leadHops = 0;
    unsigned gaps = 0;
    // A phase estimate can cross a search-grid boundary while the note
    // selected for display is unchanged. Recheck the actual carrier.
    if (same && continuous && prior.split && ctx_.hardOnsetHops_ < 14u &&
        std::abs(cents(lastMonoHz_, prior.carrier)) < 6.0 &&
        std::abs(cents(pitch.hz, lastMonoHz_)) <= 1.0) {
        separation = prior.separation;
        if (prior.leadHops) leadHops = prior.leadHops - 1;
        const double next = (hop.turnSupported && !partialMotionBlocked_) ?
            followSplit(prior, hop.baseGate, separation, leadHops) : 0.0;
        if (next > 0.0 && (!accept || std::abs(cents(next, prior.hz)) > 0.4 ||
                          std::abs(cents(hz, prior.hz)) > 0.6)) {
            hz = next;
            measuredSplit = true;
            split = true;
        } else if (!accept && prior.gaps < 19) {
            // On a fading track preserve the last offset only on the
            // original carrier. Do not keep a note alive or bypass onset.
            const double offset = cents(prior.hz, prior.carrier);
            // The carrier can catch up while phase measurement is blocked.
            // Deduct its progress before reusing the previous split correction.
            const double progress = cents(lastMonoHz_, prior.carrier) * std::copysign(1.0, offset);
            const double release = partialMotion_.retire(input_.end_, input_.hop_, offset);
            const double decay = prior.leadHops ? std::max(release, progress) : release;
            const double remaining = std::max(0.0, std::abs(offset) - decay);
            hz = lastMonoHz_ * std::exp2(std::copysign(remaining, offset) / 1200.0);
            split = remaining > 0.0;
            gaps = prior.gaps + 1;
        }
    }
    // Interpolate a weak-root handoff only as long as the outgoing
    // upper partials still support the previous measurement.
    if (!accept && same && continuous && !prior.split && !partialMotionBlocked_ && prior.gaps < 2 &&
        hop.turnSupported && pitch.hz == lastMonoHz_ && !hop.hardPluckOnset &&
        std::abs(cents(lastMonoHz_, prior.carrier)) < 10.0) {
        const double step = cents(prior.hz, prior.carrier);
        if (std::abs(step) > 1.0 && step * cents(prior.carrier, lastMonoHz_) > 0.0) {
            unsigned supported = 0;
            for (unsigned k = 4; k <= 8; ++k) {
                const auto q = localSlope(input_, input_.end_, k * prior.hz, 3 * input_.hop_);
                const double d = q.offset - fletcher_.stretchAtOrder(k - 1);
                if (q.level > hop.baseGate * 0.1 && q.spread < 4.0 && std::abs(d) < 5.0)
                    ++supported;
            }
            if (supported >= 2) {
                // Leave at most two cents to unwind on the next observation.
                const double residual = std::clamp(step / 3.0, -2.0, 2.0);
                hz = lastMonoHz_ * std::exp2(residual / 1200.0);
                gaps = prior.gaps + 1;
            }
        }
    }
    // Limit only the correction's handoff on a nearly stationary carrier.
    // followSplit already bounded measured steps. Limit only unverified handoffs here.
    if (!measuredSplit && same && split && prior.split && ctx_.hardOnsetHops_ < 14u && std::abs(cents(lastMonoHz_, prior.carrier)) <= 1.0) {
        const double delta = cents(hz, prior.hz);
        if (std::abs(delta) > 0.95)
            hz = prior.hz * std::exp2(std::copysign(0.95, delta) / 1200.0);
    }
    if (hz > 0.0 && std::abs(cents(hz, lastMonoHz_)) <= 14.0 &&
        std::abs(cents(hz, lastTargetHz_)) <= chromaticMarginCents &&
        insideChromaticRange(hz, ctx_.config_.referenceHz)) {
        pitch = tracked(hz, lastTargetHz_);
        partialTrack_ = {input_.end_, lastTargetHz_, hz, lastMonoHz_, separation, gaps, split, leadHops};
    } else {
        partialEstimate_ = {};
    }
}

}  // namespace model110::detail
