#include "mono/mono_engine.hpp"

namespace model110::detail {

// A pair of strong, equally spaced lower modes can expose an upper
// partial before the longer analysis window resolves the missing root.
// Test the spacing in harmonic order, allowing a small increase for
// stretched strings. Never infer or publish pitch from this test.
static bool upperOfOddSeries(const PeakFrame& pf, double hz) noexcept {
    if (hz < 440.0 || pf.strongest <= 0.0) return false;
    const auto* upper = nearestPeak(pf, hz, std::max(pf.bin, 0.006 * hz));
    if (!upper || upper->amplitude > 0.70 * pf.strongest ||
        upper->snr < 6.0 || upper->sharpness < 0.50) return false;
    for (int order = 7; order <= 17; order += 2) {
        const double unit = upper->hz / order;
        if (unit < 9.0 * pf.bin || unit > 260.0) continue;
        const auto* mid = nearestPeak(pf, (order - 2) * unit, 0.07 * unit);
        const auto* low = nearestPeak(pf, (order - 4) * unit, 0.09 * unit);
        if (!mid || !low || mid->snr < 8.0 || low->snr < 6.0 ||
            mid->sharpness < 0.55 || low->sharpness < 0.55 ||
            mid->amplitude < 0.80 * pf.strongest || low->amplitude < 0.18 * pf.strongest)
            continue;
        const double curvature = upper->hz + low->hz - 2.0 * mid->hz;
        if (curvature >= -0.012 * unit && curvature <= 0.060 * unit) return true;
    }
    return false;
}

Frame MonoEngine::selectAndPublish(HopEvidence& hop, Frame& result, double hmmEnvRms) {
    // Do not acquire a low-clarity near-gate note or a random
    // treble coincidence in a spectrally flat, unvoiced short frame.
    if (hop.chromaticMode && !hop.strongMode && !hmm_.isVoiced() &&
        ctx_.config_.inputProfile == InputProfile::mic && hop.shortTreblePeaks &&
        hop.shortTreblePeaks->rawHiFlatness >= 0.72) {
        const auto& pf = *hop.shortTreblePeaks;
        for (auto& c : hop.stateObs) {
            if (!c.valid) continue;
            if ((c.clarity < 0.65 && pf.musicalRms < hop.baseGate * 1.35) ||
                (c.hz >= 1150.0 && pf.bgNoiseRatio >= 0.20 &&
                 pf.cleanAmpNearHz(c.hz) < pf.bandCleanRms(1150.0, hop.upperHz) * 0.42))
                c = SwipeCandidate{};
        }
    }
    // Only after a tracked bass note. Piano action noise can otherwise
    // mask a true top-octave attack in both windows.
    // A weak high-frequency line in a much louder low-register tail
    // must not bypass attack blanking as an independent treble onset.
    // Require the large energy imbalance in BOTH windows so a real
    // new high note can take over as soon as the short window sees it.
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        bassPrior_[0].hz > 0.0 && ctx_.sequence_ - bassPrior_[0].seen <= 32u &&
        hop.shortTreblePeaks && !hmm_.isVoiced()) {
        for (auto& c : hop.stateObs) {
            if (!c.valid || c.hz < 1950.0) continue;
            const auto buried = [&](const PeakFrame& pf) noexcept {
                const double low = pf.bandCleanRms(45.0, 0.25 * c.hz);
                return low > hop.baseGate && low > 7.0 * pf.bandCleanRms(c.hz * 0.94, c.hz * 1.06) &&
                    pf.cleanAmpNearHz(c.hz) < pf.strongest * 0.145;
            };
            if (buried(hop.peaks) && buried(*hop.shortTreblePeaks)) c = SwipeCandidate{};
        }
    }
    const auto decisiveTreble = [&](const SwipeCandidate& candidate) noexcept {
        return candidate.valid && candidate.hz > (hop.strongMode ? 1150.0 : 1950.0) &&
               candidate.clarity >= 0.72 && candidate.score >= 2.15;
    };
    bool hasDecisiveTreblePing = false;
    for (int s = 1; s <= hop.nActiveVoices; ++s) {
        const auto& c = hop.stateObs[static_cast<std::size_t>(s)];
        if (decisiveTreble(c)) {
            hasDecisiveTreblePing = true;
            break;
        }
    }
    const bool effAttackBlank = hop.inAttackBlank && !hasDecisiveTreblePing;
    const bool wasVoicedBeforeHmm = hmm_.isVoiced();
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        !hmm_.isVoiced() && ctx_.sequence_ < 58) {
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& lc = hop.stateObs[static_cast<std::size_t>(s)];
            if (!lc.valid || lc.hz >= 64.0) continue;
            const PeakFrame& lowPf = (hop.fromSubBass[static_cast<std::size_t>(s)] && hop.subBassPeaks.has_value())
                ? *hop.subBassPeaks
                : *hop.activeMonoPeaks;
            const Fit lfCold = fitAt(lc.hz, lowPf, 8);
            const Fit lfMain10 = fitAt(lc.hz, *hop.activeMonoPeaks, 10);
            int coldOwn = 0;
            for (std::size_t hi = 1; hi < 8; ++hi) {
                if ((lfCold.peaks[hi] && lfCold.peaks[hi]->snr >= 2.85 && lfCold.peaks[hi]->sharpness >= 0.42) ||
                    (lfMain10.peaks[hi] && lfMain10.peaks[hi]->snr >= 2.85 && lfMain10.peaks[hi]->sharpness >= 0.42)) {
                    ++coldOwn;
                }
            }
            bool hasHighChimeraSpur = false;
            if ((!lfCold.peaks[1] || lfCold.peaks[1]->snr < 2.50) &&
                (!lfMain10.peaks[1] || lfMain10.peaks[1]->snr < 2.50)) {
                for (std::size_t hi = 3; hi < 10; ++hi) {
                    if (lfMain10.peaks[hi] && lfMain10.peaks[hi]->snr >= 2.60) {
                        hasHighChimeraSpur = true;
                        break;
                    }
                }
            }
            const bool hasCold23 = ((lfCold.peaks[1] && lfCold.peaks[1]->snr >= 2.85) ||
                                    (lfMain10.peaks[1] && lfMain10.peaks[1]->snr >= 2.85)) &&
                                   ((lfCold.peaks[2] && lfCold.peaks[2]->snr >= 2.85) ||
                                    (lfMain10.peaks[2] && lfMain10.peaks[2]->snr >= 2.85));
            const bool hasCold12 = !hasHighChimeraSpur &&
                                   !repeatingLineWave(50.0) && !repeatingLineWave(60.0) &&
                                   ((lfCold.peaks[0] && lfCold.peaks[0]->snr >= 3.10 &&
                                     lfCold.peaks[1] && lfCold.peaks[1]->snr >= 3.20 &&
                                     lfCold.peaks[1]->amplitude >= lfCold.peaks[0]->amplitude * 1.45 &&
                                     std::abs(cents(lfCold.peaks[1]->hz * 0.5, lfCold.peaks[0]->hz)) <= 16.0) ||
                                    (lfMain10.peaks[0] && lfMain10.peaks[0]->snr >= 3.10 &&
                                     lfMain10.peaks[1] && lfMain10.peaks[1]->snr >= 3.20 &&
                                     lfMain10.peaks[1]->amplitude >= lfMain10.peaks[0]->amplitude * 1.45 &&
                                     std::abs(cents(lfMain10.peaks[1]->hz * 0.5, lfMain10.peaks[0]->hz)) <= 45.0));
            const bool pureColdSine = (coldOwn == 0 && !hasHighChimeraSpur && lc.clarity >= 0.86 && lc.score >= 2.65);
            if (!hasCold23 && !hasCold12 && coldOwn < 3 && !pureColdSine) {
                lc = SwipeCandidate{};
            }
        }
    }
    // Suppress monotonically decaying abandoned legato notes (and their missing-1f
    // subharmonic chimeras such as C3+D3 -> C2) so shorter-tau follow-up notes never
    // bounce back or drop an octave onto the abandoned tail:
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic) {
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            if (hmm_.isVoiced() && s == hmm_.activeState_) continue;
            auto& sc = hop.stateObs[static_cast<std::size_t>(s)];
            if (!sc.valid) continue;
            for (const auto& sl : suppressedLegato_) {
                if (sl.hops == 0 || sl.hz <= 0.0) continue;
                if (hmm_.isVoiced() && std::abs(cents(hmm_.activeHz_, sl.hz)) <= 55.0) continue;
                if (std::abs(cents(sc.hz, sl.hz)) <= 48.0) {
                    sc = SwipeCandidate{};
                    break;
                }
                if (hop.liveOctaveUpHz <= 0.0 && std::abs(cents(sc.hz, sl.hz * 2.0)) <= 45.0 &&
                    hop.peaks.cleanAmpNearHz(sl.hz) >= hop.baseGate * 0.22 &&
                    (!hop.shortTreblePeaks ||
                     hop.shortTreblePeaks->cleanAmpNearHz(sc.hz) < hop.peaks.cleanAmpNearHz(sc.hz) * 1.18)) {
                    sc = SwipeCandidate{};
                    break;
                }
                if (sc.hz < sl.hz * 0.60 && CausalPitchHmm::isUpperIntegerOvertone(sl.hz, sc.hz) &&
                    hop.peaks.cleanAmpNearHz(sl.hz) >= hop.baseGate * 0.18) {
                    const auto* p1Sub = nearestPeak(hop.peaks, sc.hz, std::max(hop.peaks.bin * 1.15, sc.hz * 0.022));
                    const bool hasOwnReal1f = (p1Sub && p1Sub->snr >= 3.40 && p1Sub->sharpness >= 0.44 &&
                                               p1Sub->amplitude >= hop.peaks.cleanAmpNearHz(sl.hz) * 0.28);
                    if (!hasOwnReal1f) {
                        sc = SwipeCandidate{};
                        break;
                    }
                }
            }
        }
    }

    // During the overlap the main-window score of the current bass
    // can briefly disappear even though the fundamental and odd partials
    // still ring. A latched onset alone must not promote a *decaying*
    // overtone. Leave the HMM's existing finite gap bridge in charge;
    // do not create a new observation or hold the displayed frequency.
    if (hop.trackBassOverlap && hmm_.isVoiced() && hmm_.voicedHops_ >= 5 &&
        bassPrior_[1].hz > 0.0 && ctx_.sequence_ - bassPrior_[1].seen <= 68u &&
        hmm_.activeHz_ < 205.0 && hop.liveOctaveUpHz <= 0.0 &&
        !hop.stateObs[static_cast<std::size_t>(hmm_.activeState_)].valid && hop.shortTreblePeaks) {
        const double f = hmm_.activeHz_;
        const double minLine = std::max(hop.baseGate * 0.35, hop.peaks.strongest * 0.045);
        if (bassLine(hop.peaks, f) >= minLine && bassLine(hop.peaks, 3.0 * f) >= minLine &&
            std::max(bassLine(hop.peaks, 5.0 * f), bassLine(hop.peaks, 7.0 * f)) >= minLine) {
            for (auto& c : hop.stateObs) {
                if (c.valid && c.hz <= 8.1 * f && CausalPitchHmm::isUpperIntegerOvertone(c.hz, f) &&
                    hop.shortTreblePeaks->cleanAmpNearHz(c.hz) <= hop.peaks.cleanAmpNearHz(c.hz) * 1.08) {
                    c = SwipeCandidate{};
                }
            }
        }
    }

    // If the two exclusive partials unambiguously identify a new
    // partner, offer the actual new candidate to the usual score,
    // clarity and HMM handoff checks rather than blanking both notes.
    if (hop.trackBassOverlap && hmm_.isVoiced() && hmm_.voicedHops_ >= 5 &&
        hmm_.activeHz_ >= 24.0 && hmm_.activeHz_ < 205.0) {
        const double oldHz = hmm_.activeHz_;
        for (const auto& c : hop.stateObs) {
            if (!c.valid || c.score < 2.35 || c.hz < 35.0 || c.hz >= 205.0) continue;
            const int idx = c.hz < oldHz ? 1 : (c.hz < oldHz * 1.42 ? 2 : 0);
            const double ratio = idx == 0 ? 1.5 : (idx == 1 ? 2.0 / 3.0 : 4.0 / 3.0);
            if (std::abs(cents(c.hz, oldHz * ratio)) < 35.0 &&
                splitBassPair(hop.peaks, c.hz / (idx == 0 ? 3.0 : 2.0), idx)) {
                legatoSwitchHops_ = 2u;
                legatoTargetHz_ = c.hz;
                break;
            }
        }
    }

    checkSeriesTransitions(hop, hmmEnvRms, effAttackBlank);
    checkSparseAttack(hop);

    // Execute verified all-register causal legato handoff once target candidate passes post-Hop2 gates:
    int verifiedLegatoState = 0;
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        hmm_.isVoiced() && hmm_.voicedHops_ >= 2 &&
        legatoSwitchHops_ > 0 && legatoTargetHz_ > 0.0) {
        const double reqEnter = hop.strongMode ? 1.78 : 1.58;
        int bestLegState = 0;
        double bestLegScore = 0.0;
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            if (s == hmm_.activeState_) continue;
            const auto& sc = hop.stateObs[static_cast<std::size_t>(s)];
            if (!sc.valid || sc.score < reqEnter) continue;
            if (CausalPitchHmm::isUpperIntegerOvertone(sc.hz, hmm_.activeHz_)) continue;
            const double minLegClar = (sc.hz > 1150.0) ? 0.68 : 0.52;
            if (sc.clarity < minLegClar) continue;
            if (std::abs(cents(sc.hz, legatoTargetHz_)) <= 48.0 && sc.score > bestLegScore) {
                bestLegScore = sc.score;
                bestLegState = s;
            }
        }
        if (bestLegState > 0) {
            verifiedLegatoState = bestLegState;
            auto& newCand = hop.stateObs[static_cast<std::size_t>(bestLegState)];
            newCand.score = std::max(newCand.score, hop.strongMode ? 2.45 : 2.28);
            if (hmm_.activeState_ >= 1 && hmm_.activeState_ <= hop.nActiveVoices) {
                auto& actCand = hop.stateObs[static_cast<std::size_t>(hmm_.activeState_)];
                if (actCand.valid) {
                    newCand.score = std::max(newCand.score, actCand.score + 0.55);
                    actCand.score = std::min(actCand.score, hop.strongMode ? 0.58 : 0.45);
                }
            }
            hop.semitoneSwitchOnset = true;
            const bool closeBassHandoff = (hmm_.activeHz_ < 160.0 &&
                std::abs(newCand.hz - hmm_.activeHz_) < 24.0);
            const double curOldAmp = (hmm_.activeHz_ >= 880.0 && hop.shortTreblePeaks)
                ? hop.shortTreblePeaks->cleanAmpNearHz(hmm_.activeHz_)
                : (closeBassHandoff
                    ? 0.5 * (hop.peaks.cleanAmpNearHz(hmm_.activeHz_ * 2.0) + hop.peaks.cleanAmpNearHz(hmm_.activeHz_ * 3.0))
                    : hop.peaks.cleanAmpNearHz(hmm_.activeHz_));
            if (curOldAmp >= hop.baseGate * 0.25) {
                const unsigned holdH = (hmm_.activeHz_ >= 880.0) ? 104u : 64u;
                recordSuppressedLegatoNote(hmm_.activeHz_, curOldAmp, holdH);
            }
        }
    }

    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic && !hmm_.isVoiced()) {
        for (auto& c : hop.stateObs) {
            if (c.valid && upperOfOddSeries(hop.peaks, c.hz)) c = SwipeCandidate{};
        }
    }
    const bool effOnsetForHmm = hop.onsetActive || (hop.liveOctaveUpHz > 0.0) || (verifiedLegatoState > 0);
    const SwipeCandidate win = hmm_.step(hop.stateObs, hop.nActiveVoices, effOnsetForHmm, hop.hardPluckOnset, effAttackBlank,
                                         hop.strongMode, hop.chromaticMode, hmmEnvRms, hop.baseGate,
                                         hop.semitoneSwitchOnset, hop.confirmedTrebleRestrike,
                                         hop.liveOctaveUpHz, verifiedLegatoState);

    if (!win.valid) {
        // Reset note-loop timers (ctx_.sustainHops_, acqBuf_) cleanly while preserving
        // multi-frame <74.8 Hz harmonic-period persistence across pending HMM entry hops!
        const double savedLowHz = lowPersistHz_;
        const unsigned savedLowHops = lowPersistHops_;
        resetNoteLoopOnly();
        if (!wasVoicedBeforeHmm) {
            lowPersistHz_ = savedLowHz;
            lowPersistHops_ = savedLowHops;
        }
        return result;
    }
    if (!wasVoicedBeforeHmm) {
        ctx_.weakWakeHops_ = 0;
        if (hop.strongMode && win.hz >= 65.0) {
            ctx_.onsetActiveHops_ = std::min(ctx_.onsetActiveHops_, 2u);
            ctx_.hardOnsetHops_ = 0;
        }
    }
    if (win.stateIdx >= 1 && win.stateIdx <= CausalPitchHmm::kMaxVoices) {
        if (hop.fromSubBass[static_cast<std::size_t>(win.stateIdx)] && hop.subBassPeaks.has_value()) {
            hop.activeMonoPeaks = &*hop.subBassPeaks;
        } else if (hop.fromShortTreble[static_cast<std::size_t>(win.stateIdx)] && hop.shortTreblePeaks.has_value()) {
            hop.activeMonoPeaks = &*hop.shortTreblePeaks;
        }
    }

    // Only the winning observation can release the displayed note. A losing
    // treble candidate or an HMM bridge through a dip cannot release the hold.
    // A hard re-pluck can promote the incumbent's own 2f or 3f for a
    // single hop. Only fast-track such a jump if the separate octave
    // detector has observed an independent upward transition.
    const bool verifiedUp = hop.liveOctaveUpHz > 0.0 &&
                            std::abs(cents(win.hz, hop.liveOctaveUpHz)) <= 45.0;
    const bool releaseTreble = !effAttackBlank && decisiveTreble(win) &&
                               win.stateIdx != trackedStateIdx_ &&
                               (verifiedUp || !CausalPitchHmm::isUpperIntegerOvertone(win.hz, lastMonoHz_));
    if (hop.inAttackBlank && !releaseTreble && lastMonoHz_ > 0.0 && lastTargetHz_ > 0.0) {
        // A live A4 change can move the held pitch outside the new grid.
        if (hop.chromaticMode && !insideChromaticRange(lastMonoHz_, ctx_.config_.referenceHz)) return result;
        result.clarity = lastClarity_;
        result.matchedString = lastMatchedString_;
        result.mono = tracked(lastMonoHz_, lastTargetHz_);
        result.harmonics = lastHarmonics_;
        return result;
    }

    double prelimTarget = win.targetHz;
    int prelimStr = win.matchedString;
    if (prelimTarget <= 0.0 && !resolveMonoTarget(win.hz, prelimTarget, prelimStr)) {
        return result;
    }

    // Check whether HMM remained on the same continuous note track (including adjacent-semitone peg bend!)
    const bool sameNoteTrack = (trackedStateIdx_ > 0) &&
        ((win.stateIdx == trackedStateIdx_) ||
         (hop.chromaticMode && !hop.onsetActive && !hop.semitoneSwitchOnset &&
          std::abs(win.stateIdx - trackedStateIdx_) <= 1 &&
          lastMonoHz_ > 0.0 && std::abs(cents(win.hz, lastMonoHz_)) <= 58.0));

    if (!sameNoteTrack) {
        fletcher_.reset();
        pllCoastHops_ = 0;
        trackedStateIdx_ = win.stateIdx;
        lockIn_.stepHop(win.hz, prelimTarget, input_.ring_, input_.end_, input_.hop_, input_.rate_, ctx_.config_.inputProfile, hop.baseGate, hop.activeMonoPeaks, 0.0, true);
    } else {
        trackedStateIdx_ = win.stateIdx;
        if (!hop.pllSteppedPreHmm || !lockIn_.isNearFundamental(win.hz, 92.0)) {
            lockIn_.stepHop(win.hz, prelimTarget, input_.ring_, input_.end_, input_.hop_, input_.rate_, ctx_.config_.inputProfile, hop.baseGate,
                            hop.activeMonoPeaks, fletcher_.alphaB, !lockIn_.isNearFundamental(win.hz, 92.0));
        }
    }

    // Layer 3: Update 1f..14f Fletcher Stiff-String Inharmonicity Slope alpha_B >= 0 immediately from hop 1
    fletcher_.update(prelimTarget, lockIn_, *hop.activeMonoPeaks, hop.baseGate);

    // Layer 4b: Step Carrier-Envelope & PLL-Coherence Gated Pitch Loop
    const double noiseFloorRms = hop.activeMonoPeaks->rawSpectralRms * hop.activeMonoPeaks->bgNoiseRatio;
    const double filteredHz = stepQuadraturePitchLoop(win, prelimTarget, *hop.activeMonoPeaks,
                                                      noiseFloorRms, hop.baseGate, sameNoteTrack, hop.onsetActive);

    double resolvedTarget = prelimTarget;
    int resolvedStr = prelimStr;
    if (hop.chromaticMode) {
        double previousOnGrid = 0.0;
        if (lastTargetHz_ > 0.0) resolveMonoTarget(lastTargetHz_, previousOnGrid, resolvedStr);
        if (previousOnGrid > 0.0 && std::abs(cents(filteredHz, previousOnGrid)) <= chromaticMarginCents) {
            resolvedTarget = previousOnGrid;
        } else {
            resolveMonoTarget(filteredHz, resolvedTarget, resolvedStr);
        }
    } else if (!resolveMonoTarget(filteredHz, resolvedTarget, resolvedStr)) {
        resolvedTarget = prelimTarget;
        resolvedStr = prelimStr;
    }
    // Shift harmonic strobe trackers identically when display target steps across a semitone or A4 changes!
    if (sameNoteTrack && lastTargetHz_ > 0.0 && resolvedTarget != lastTargetHz_) {
        const double shift = cents(lastTargetHz_, resolvedTarget);
        for (auto& hk : harmKalman_) hk.shiftReference(shift);
    }
    lockIn_.setDisplayTarget(resolvedTarget);

    // The acquisition seed / PLL may sit just outside the raw-candidate
    // boundary. Do not clamp frequency or publish an out-of-range result.
    if (hop.chromaticMode && !insideChromaticRange(filteredHz, ctx_.config_.referenceHz)) {
        clearMonoTrackState();
        return result;
    }
    const double finalCents = cents(filteredHz, resolvedTarget);
    result.clarity = std::clamp(std::max(win.clarity, lockIn_.maxConfidence()), 0.0, 1.0);
    result.matchedString = resolvedStr;
    result.mono = {Detection::tracked, resolvedTarget, filteredHz, finalCents};

    // Populate 1f..4f independent harmonic strobe rings (including >4.8 kHz 2f..4f via 48 kHz treble sidecar!)
    const auto rawHarms = extractHarmonics(filteredHz, resolvedTarget, *hop.activeMonoPeaks, hop.upperHz);
    result.harmonics = rawHarms;
    const std::uint64_t syncOutRawEnd = (input_.rawEnd_ > input_.groupDelay()) ? (input_.rawEnd_ - input_.groupDelay()) : 0;
    std::array<TrebleHarmonicSidecar::SidecarPeak, harmonicCount> scHarms{};
    if (filteredHz > 1150.0 && ctx_.config_.sampleRate >= 24000 &&
        syncOutRawEnd >= TrebleHarmonicSidecar::kFftSize) {
        if (!trebleSidecar_.isReadyFor(syncOutRawEnd)) {
            trebleSidecar_.analyse(input_.rawRing_, syncOutRawEnd, static_cast<double>(ctx_.config_.sampleRate),
                                   static_cast<std::size_t>(input_.factor_) * input_.hop_, filteredHz);
        }
        if (trebleSidecar_.isReadyFor(syncOutRawEnd)) {
            const double minScAmp = std::max(1e-8, hop.activeMonoPeaks->strongest * 0.0010);
            for (std::size_t k = 1; k < harmonicCount; ++k) {
                const int ord = static_cast<int>(k + 1);
                if (filteredHz * static_cast<double>(ord) > hop.upperHz * 0.96) {
                    scHarms[k] = trebleSidecar_.findOvertone(filteredHz, ord, 3.80, 0.48, minScAmp);
                }
            }
        }
    }
    const double hopDt = std::max(0.005, static_cast<double>(input_.hop_) / input_.rate_);
    const double harmFcMin = (ctx_.config_.inputProfile == InputProfile::pickup) ? 0.18 : 0.060;
    for (std::size_t k = 0; k < harmonicCount; ++k) {
        auto& h = result.harmonics[k];
        h.order = static_cast<unsigned>(k + 1);
        h.targetHz = resolvedTarget * static_cast<double>(k + 1);
        const double stretchK = fletcher_.stretchAtOrder(k);
        const double liConf = lockIn_.isActive() ? lockIn_.trackConfidence(k) : 0.0;
        h.phaseRad = lockIn_.trackPhaseRad(k);
        const double maxPhaseSpanC = hop.chromaticMode
            ? 58.0
            : std::max(58.0, (ctx_.config_.monoSnapRangeCents > 0.0 ? ctx_.config_.monoSnapRangeCents + 15.0 : 260.0));
        const bool phaseAvailable = (liConf >= 0.34 && std::abs(finalCents) <= maxPhaseSpanC);
        if (!phaseAvailable && h.detection != Detection::tracked && k >= 1 && scHarms[k].valid) {
            const auto& sp = scHarms[k];
            const double scConf = std::clamp(
                (0.44 + 0.055 * (sp.snr - 3.8)) * std::clamp(sp.coherence + 0.25, 0.55, 1.0),
                0.38, 0.94);
            const double scMeasC = cents(sp.hz, h.targetHz);
            h.detection = Detection::tracked;
            h.amplitude = sp.amplitude;
            h.confidence = scConf;
            h.phaseRad = sp.phaseRad;
            h.cents = harmKalman_[k].step(scMeasC, std::max(1e-6, sp.amplitude), scConf, hopDt,
                                          ctx_.config_.inputProfile, harmFcMin, 0.165, lastPegSlew01_);
            h.hz = h.targetHz * std::exp2(h.cents / 1200.0);
            continue;
        }
        if (!phaseAvailable && h.detection != Detection::tracked) {
            harmKalman_[k].reset();
            h.confidence = liConf;
            continue;
        }
        const double fallbackC = finalCents + stretchK;
        const double rawC = lockIn_.trackCentsRelativeTo(k, resolvedTarget);
        const bool measured = (phaseAvailable && liConf >= 0.48 && std::abs(rawC - fallbackC) <= 36.0);
        h.detection = Detection::tracked;
        if (phaseAvailable) h.amplitude = std::max(h.amplitude, lockIn_.trackMagnitude(k));
        h.confidence = phaseAvailable ? liConf : std::max(0.32, liConf);
        const double amp = std::max(1e-6, h.amplitude);
        if (k == 0 && !measured) {
            // Avoid double-filtering finalCents when 1f has no independent PLL phase measurement
            h.cents = finalCents;
            harmKalman_[k].seed(finalCents, amp);
        } else {
            h.cents = harmKalman_[k].step(measured ? rawC : fallbackC, amp,
                                          phaseAvailable ? liConf : 0.35, hopDt,
                                          ctx_.config_.inputProfile, harmFcMin, 0.165, lastPegSlew01_);
        }
        h.hz = h.targetHz * std::exp2(h.cents / 1200.0);
    }

    if (filteredHz > 950.0) {
        recentTrebleHoldHops_ = 38u;
    } else if (filteredHz < 350.0 && result.clarity >= 0.70) {
        recentTrebleHoldHops_ = 0u;
    }
    acqCount_ = 0;
    lastMonoHz_ = filteredHz;
    lastTargetHz_ = resolvedTarget;
    lastClarity_ = result.clarity;
    lastMatchedString_ = resolvedStr;
    lastHarmonics_ = result.harmonics;
    if (plainOutput(hop)) return result;
    if (sameNoteTrack) {
        hop.turnCandidateHz = win.hz;
        hop.turnSupported = win.clarity >= 0.82 && win.snrProm >= 0.55;
    }
    followContinuingOutput(result, win, *hop.activeMonoPeaks, hop.baseGate,
                           sameNoteTrack, hop.onsetActive);
    return result;
}

}  // namespace model110::detail
