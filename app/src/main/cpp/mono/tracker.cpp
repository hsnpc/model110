#include "mono/tracker.hpp"

namespace model110::detail {

void CausalPitchHmm::reset() noexcept {
    logPost_.fill(-6.0);
    logPost_[0] = 0.0;
    activeState_ = 0;
    activeHz_ = 0.0;
    activeTargetHz_ = 0.0;
    activeClarity_ = 0.0;
    activeMatchedStr_ = -1;
    releaseEnvRms_ = 0.0;
    voicedPeakRms_ = 0.0;
    lastNotePeakRms_ = 0.0;
    releaseAnchorHz_ = 0.0;
    releaseAnchorHops_ = 0;
    releaseGuardHops_ = 0;
    minPostReleaseRms_ = 0.0;
    prevNoteHz_ = 0.0;
    prevNoteHops_ = 0;
    voicedHops_ = 0;
}

bool CausalPitchHmm::isUpperIntegerOvertone(double fNew, double fBase) noexcept {
    if (fBase <= 0.0 || fNew <= fBase * 1.75) return false;
    const double r = std::round(fNew / fBase);
    if (r < 2.0 || r > 24.0) return false;
    const double dc = cents(fNew, fBase * r);
    // Allow modest upward stiff-string stretch on high overtones (e.g. 16f..22f of 6E2!)
    return (dc >= -55.0 && dc <= 58.0 + std::min(22.0, r * 0.8));
}

bool CausalPitchHmm::isIntegerHarmonicOrSub(double fNew, double fOld) noexcept {
    if (fNew <= 0.0 || fOld <= 0.0) return false;
    if (isUpperIntegerOvertone(fNew, fOld) || isUpperIntegerOvertone(fOld, fNew)) return true;
    return false;
}

bool CausalPitchHmm::isHarmonicOrSubRatio(double fNew, double fOld) noexcept {
    if (isIntegerHarmonicOrSub(fNew, fOld)) return true;
    if (fNew <= 0.0 || fOld <= 0.0) return false;
    constexpr double kFracRatios[] = {
        0.40 /* 2/5 */, 0.60 /* 3/5 */, 0.6666667 /* 2/3 */, 1.50 /* 3/2 */, 2.50 /* 5/2 */
    };
    for (double r : kFracRatios) {
        if (std::abs(cents(fNew, fOld * r)) <= 55.0) return true;
    }
    return false;
}

void CausalPitchHmm::tickIdleSilence(double idleRms) noexcept {
    if (releaseAnchorHops_ > 0) {
        if (--releaseAnchorHops_ == 0) releaseAnchorHz_ = 0.0;
    }
    if (releaseGuardHops_ > 0) {
        if (--releaseGuardHops_ == 0) {
            releaseEnvRms_ = 0.0;
            minPostReleaseRms_ = 0.0;
        }
    } else {
        releaseEnvRms_ = 0.0;
        minPostReleaseRms_ = 0.0;
    }
    if (releaseEnvRms_ > 0.0) {
        minPostReleaseRms_ = (minPostReleaseRms_ > 0.0) ? std::min(minPostReleaseRms_, idleRms) : idleRms;
    }
    if (prevNoteHops_ > 0) {
        if (--prevNoteHops_ == 0) prevNoteHz_ = 0.0;
    }
}

void CausalPitchHmm::forceUnvoiced(double currentSpecRms) noexcept {
    if (activeState_ > 0) {
        releaseEnvRms_ = std::max(releaseEnvRms_, currentSpecRms);
        releaseAnchorHz_ = activeHz_;
        releaseAnchorHops_ = 72u;
        releaseGuardHops_ = 24u;
        minPostReleaseRms_ = currentSpecRms;
    }
    logPost_.fill(-6.0);
    logPost_[0] = 0.0;
    activeState_ = 0;
    activeHz_ = 0.0;
    activeTargetHz_ = 0.0;
    activeClarity_ = 0.0;
    activeMatchedStr_ = -1;
    voicedHops_ = 0;
}

SwipeCandidate CausalPitchHmm::step(const std::array<SwipeCandidate, kMaxVoices + 1>& obs,
                    int numVoiceStates,
                    bool onsetActive,
                    bool hardPluckOnset,
                    bool inAttackBlank,
                    bool strongMode,
                    bool chromaticMode,
                    double spectralRms,
                    double baseGate,
                    bool semitoneOverlapSwitch,
                    bool confirmedTrebleRestrike,
                    double verifiedOctaveUpHz,
                    int verifiedLegatoState) noexcept {
    const int maxS = std::clamp(numVoiceStates, 1, kMaxVoices);
    if (!isVoiced()) {
        if (releaseAnchorHops_ > 0) {
            if (--releaseAnchorHops_ == 0) releaseAnchorHz_ = 0.0;
        }
        if (releaseGuardHops_ > 0) {
            if (--releaseGuardHops_ == 0) {
                releaseEnvRms_ = 0.0;
                minPostReleaseRms_ = 0.0;
            }
        } else {
            releaseEnvRms_ = 0.0;
            minPostReleaseRms_ = 0.0;
        }
    }
    if (!isVoiced() && releaseEnvRms_ > 0.0) {
        minPostReleaseRms_ = (minPostReleaseRms_ > 0.0)
            ? std::min(minPostReleaseRms_, spectralRms)
            : spectralRms;
    }
    const bool freshEnergyRise = (minPostReleaseRms_ > 0.0 &&
                                  spectralRms > minPostReleaseRms_ * 1.18 + baseGate * 0.04);
    const double muteCeilRms = std::min(baseGate * 3.40, std::max(baseGate * 1.90, lastNotePeakRms_ * 0.12));
    const bool energeticNewImpact = (spectralRms >= muteCeilRms);
    const bool clearPluckImpact = energeticNewImpact && (hardPluckOnset ||
                                  (minPostReleaseRms_ > 0.0 && spectralRms > minPostReleaseRms_ * 1.90 + baseGate * 0.14) ||
                                  (releaseEnvRms_ > 0.0 && spectralRms > releaseEnvRms_ * 1.60));
    if (onsetActive || freshEnergyRise || (releaseEnvRms_ > 0.0 && spectralRms > releaseEnvRms_ * 1.45)) {
        releaseEnvRms_ = 0.0;
        releaseGuardHops_ = 0;
        minPostReleaseRms_ = 0.0;
    }
    const bool briefBeatTroughSwell =
        (!isVoiced() && releaseAnchorHz_ > 0.0 && releaseAnchorHz_ < 880.0 &&
         releaseAnchorHops_ >= 52u && !onsetActive && !hardPluckOnset &&
         lastNotePeakRms_ > 0.0 && spectralRms < lastNotePeakRms_ * 0.72);
    if (clearPluckImpact && !briefBeatTroughSwell) {
        releaseAnchorHz_ = 0.0;
        releaseAnchorHops_ = 0;
        lastNotePeakRms_ = 0.0;
        if (onsetActive && voicedHops_ >= 10) {
            prevNoteHz_ = 0.0;
            prevNoteHops_ = 0;
        }
    }
    if (isVoiced()) {
        voicedPeakRms_ = std::max(voicedPeakRms_, spectralRms);
        lastNotePeakRms_ = voicedPeakRms_;
        releaseEnvRms_ = std::max(releaseEnvRms_ * 0.96, spectralRms);
        minPostReleaseRms_ = spectralRms;
        releaseAnchorHz_ = activeHz_;
        releaseAnchorHops_ = 72u;
        releaseGuardHops_ = 24u;
    } else {
        voicedPeakRms_ = 0.0;
    }

    // During brief pick-impact blanking (3-4 hops), hold existing voiced state without corrupting posterior
    if (inAttackBlank) {
        SwipeCandidate held{};
        if (isVoiced()) {
            held.valid = true;
            held.stateIdx = activeState_;
            held.matchedString = activeMatchedStr_;
            held.hz = activeHz_;
            held.targetHz = activeTargetHz_;
            held.clarity = activeClarity_;
            held.snrProm = 0.5;
        }
        return held;
    }

    const double thetaHold  = strongMode ? 1.02 : 0.88;
    const double thetaEnter = strongMode ? 1.78 : 1.58;

    // Time-bounded (<= 0.57s) post-release tail guard: blocks dying remnants of a just-released string
    // without ever locking out subsequent soft midnight plucks!
    const bool zombieTailBlocked = (activeState_ == 0 && !onsetActive && releaseEnvRms_ > 0.0 &&
                                    (spectralRms <= releaseEnvRms_ * 1.45));

    std::array<double, kMaxVoices + 1> nextLog{};
    nextLog.fill(-12.0);

    // State 0 (Unvoiced) transition update:
    const double cExit = 2.55; // Bridges 3-6 hops of dual-polarization beating zero-crossings seamlessly
    const double bestVoiced = *std::max_element(logPost_.begin() + 1, logPost_.begin() + maxS + 1);
    nextLog[0] = std::max(logPost_[0], bestVoiced - cExit); // l_obs(Unvoiced) == 0.0

    bool hasEarlySubFundReplacement = false;
    if (activeState_ > 0 && voicedHops_ <= 64 && activeHz_ > 70.0 && activeHz_ <= 215.0 &&
        !obs[static_cast<std::size_t>(activeState_)].valid) {
        for (int s = 1; s <= maxS; ++s) {
            const auto& cSub = obs[static_cast<std::size_t>(s)];
            if (cSub.valid && cSub.hz >= 26.0 && cSub.hz < 68.0 &&
                (activeHz_ >= 85.5 || cSub.hz < 38.0) && cSub.score >= thetaHold &&
                isUpperIntegerOvertone(activeHz_, cSub.hz)) {
                hasEarlySubFundReplacement = true;
                break;
            }
        }
    }
    // States 1..maxS (Voiced) Viterbi recursion:
    for (int s = 1; s <= maxS; ++s) {
        const auto& cand = obs[static_cast<std::size_t>(s)];
        double lObs = (hasEarlySubFundReplacement && s == activeState_) ? -6.50 : -1.15;
        if (cand.valid) {
            const bool isContinuing = (s == activeState_) ||
                (chromaticMode && activeState_ > 0 && std::abs(s - activeState_) == 1 &&
                 activeHz_ > 0.0 && std::abs(cents(cand.hz, activeHz_)) <= 72.0);
            const bool earlySubFundHandoff = (activeState_ > 0 && voicedHops_ <= 64 &&
                                              activeHz_ > 70.0 && activeHz_ <= 215.0 &&
                                              !obs[static_cast<std::size_t>(activeState_)].valid &&
                                              cand.hz >= 26.0 && cand.hz < 68.0 &&
                                              (activeHz_ >= 85.5 || cand.hz < 38.0) && cand.score >= thetaHold &&
                                              isUpperIntegerOvertone(activeHz_, cand.hz));
            const bool genuineDownwardPluck = ((onsetActive && activeState_ > 0 && activeHz_ > 0.0 &&
                                                cand.hz < activeHz_ * 0.78 && cand.score >= thetaEnter) ||
                                               earlySubFundHandoff);
            const double refAnchor = (activeState_ > 0 && activeHz_ > 0.0) ? activeHz_ : releaseAnchorHz_;
            const bool fromLowMidAnchor = (refAnchor > 0.0 && refAnchor < 1100.0 &&
                                           ((activeState_ > 0 && voicedHops_ >= 4) ||
                                            (activeState_ == 0 && releaseAnchorHops_ > 0)));
            const bool verifiedTrebleStrike = (cand.valid && cand.hz >= 880.0 &&
                                               cand.clarity >= ((cand.hz > 1150.0) ? 0.70 : 0.66) &&
                                               cand.score >= thetaEnter + ((cand.hz > 1150.0) ? 0.35 : 0.30) &&
                                               (!fromLowMidAnchor || cand.hz >= refAnchor * 0.94 ||
                                                (onsetActive && (energeticNewImpact || !isUpperIntegerOvertone(cand.hz, refAnchor)))) &&
                                               (releaseAnchorHz_ <= 0.0 ||
                                                std::abs(cents(cand.hz, releaseAnchorHz_)) > 65.0 ||
                                                onsetActive ||
                                                confirmedTrebleRestrike ||
                                                (cand.hz <= 1150.0 && cand.clarity >= 0.66 && cand.score >= thetaEnter + 0.36) ||
                                                (cand.hz > 1150.0 && releaseAnchorHops_ <= 68u &&
                                                 cand.clarity >= 0.70 && cand.score >= thetaEnter + 0.36)));
            const bool isVerifiedOctaveUp = (verifiedOctaveUpHz > 0.0 &&
                std::abs(1200.0 * std::log2(std::max(1e-9, cand.hz) / verifiedOctaveUpHz)) <= 45.0);
            const bool isVerifiedLegato = (verifiedLegatoState > 0 && s == verifiedLegatoState &&
                cand.score >= thetaEnter);
            const bool weakMuteSqueak = (!isContinuing && !verifiedTrebleStrike &&
                                         !isVerifiedOctaveUp && !isVerifiedLegato &&
                                         refAnchor > 0.0 && cand.hz > refAnchor * 1.45 &&
                                         lastNotePeakRms_ > 0.0 && !energeticNewImpact &&
                                         ((activeState_ > 0 && voicedHops_ >= 6) || (activeState_ == 0 && releaseAnchorHops_ > 32)));
            const bool releaseHarmOrSubGhost = (activeState_ == 0 && releaseAnchorHz_ > 0.0 && !isVerifiedOctaveUp &&
                (isUpperIntegerOvertone(cand.hz, releaseAnchorHz_) ||
                 (releaseAnchorHops_ > 48 && !onsetActive &&
                  cand.hz < releaseAnchorHz_ * 0.78 && cand.hz >= releaseAnchorHz_ * 0.155 &&
                  isHarmonicOrSubRatio(cand.hz, releaseAnchorHz_))));
            const bool unpluckedHarmGhost = (!isContinuing && !isVerifiedOctaveUp && !isVerifiedLegato &&
                (!hardPluckOnset || !energeticNewImpact) && !genuineDownwardPluck &&
                ((activeState_ > 0 && activeHz_ > 0.0 && isHarmonicOrSubRatio(cand.hz, activeHz_)) ||
                 releaseHarmOrSubGhost));
            const bool dyingMidToLowGhost = (!isContinuing && !onsetActive && !energeticNewImpact &&
                cand.hz < 185.0 &&
                !(cand.clarity >= 0.84 && cand.score >= thetaEnter + 0.80) &&
                ((activeState_ > 0 && activeHz_ >= 280.0 && voicedHops_ >= 5) ||
                 (activeState_ == 0 && releaseAnchorHz_ >= 280.0 && releaseAnchorHops_ > 44)));
            const bool effZombieTail = zombieTailBlocked && !verifiedTrebleStrike;
            if ((effZombieTail || unpluckedHarmGhost || weakMuteSqueak || dyingMidToLowGhost) && !isContinuing) {
                lObs = -1.60;
            } else {
                const double quietNoOnsetMargin = (!isContinuing && activeState_ == 0 && !onsetActive &&
                                                   spectralRms < baseGate * 2.15 && cand.clarity < 0.72)
                    ? 0.26
                    : 0.0;
                const double theta = isContinuing ? thetaHold : (thetaEnter + quietNoOnsetMargin);
                lObs = std::clamp(cand.score - theta, -1.35, 3.40);
            }
        }

        // Self-transition (s -> s): zero cost
        double bestPrior = logPost_[s];

        // Transition from Unvoiced (0 -> s):
        // Only valid when the HMM is actually in State 0, or on a fresh onset (except when an active >=840 Hz
        // high note is ringing and a <260 Hz keybed-thud/subharmonic candidate tries to tunnel around cJump!)
        const bool blockTrebleToLowTunnel = (activeState_ > 0 && activeHz_ >= 840.0 &&
                                             cand.valid && cand.hz < 260.0 &&
                                             !(energeticNewImpact && cand.clarity >= 0.80 && cand.score >= thetaEnter + 0.75));
        if ((activeState_ == 0 || onsetActive) && !blockTrebleToLowTunnel) {
            const bool ultraCleanLabTone = (activeState_ == 0 && releaseEnvRms_ <= 0.0 &&
                                            cand.valid && cand.clarity >= 0.93 && cand.score >= 3.55);
            const bool crispHighRegisterPing = (cand.valid &&
                                                ((cand.hz > 1150.0 &&
                                                  (onsetActive || confirmedTrebleRestrike ||
                                                   (spectralRms >= baseGate * 2.8 && cand.score >= thetaEnter + 0.75) ||
                                                   (releaseAnchorHz_ > 1150.0 && releaseAnchorHops_ > 0 && releaseAnchorHops_ <= 68u &&
                                                    spectralRms >= baseGate * 2.1 &&
                                                    cand.score >= (strongMode ? 2.20 : ((cand.hz >= 1950.0) ? 1.94 : 2.12)))) &&
                                                  cand.clarity >= 0.72 &&
                                                  cand.score >= (strongMode ? 2.15 : ((cand.hz >= 2300.0 || (releaseAnchorHz_ > 1950.0 && releaseAnchorHops_ > 0 && releaseAnchorHops_ <= 68u && std::abs(cents(cand.hz, releaseAnchorHz_)) <= 65.0)) ? 1.94 : 2.12))) ||
                                                 (cand.hz >= 880.0 && cand.hz <= 1150.0 &&
                                                  (onsetActive || (spectralRms >= baseGate * 2.4 && cand.score >= thetaEnter + 0.50)) &&
                                                  cand.clarity >= 0.68 &&
                                                  cand.score >= (strongMode ? 2.15 : 2.02))));
            const bool crispMidStrike = (cand.valid && !strongMode && activeState_ == 0 &&
                                         onsetActive && cand.hz >= 220.0 && cand.hz < 880.0 &&
                                         cand.clarity >= 0.80 && cand.score >= thetaEnter + 0.65);
            const double cEnter = ultraCleanLabTone
                ? 0.15
                : (crispHighRegisterPing
                    ? (((strongMode && cand.hz >= 2020.0) || (!strongMode && cand.hz >= 2300.0)) ? 0.34 : 0.52)
                    : (crispMidStrike ? 1.12 : 1.85));
            bestPrior = std::max(bestPrior, logPost_[0] - cEnter);
        }

        // Linear O(N) cross-note transition evaluation:
        // Ordinary jump cost depends only on target candidate s, so bestVoiced suffices globally,
        // while adjacent chromatic semitones (s +- 1) additionally receive the low 0.28 glide cost.
        if (chromaticMode && cand.valid && activeHz_ > 0.0 &&
            std::abs(cents(cand.hz, activeHz_)) <= 78.0) {
            if (s > 1 && logPost_[s - 1] > -11.5) {
                bestPrior = std::max(bestPrior, logPost_[s - 1] - 0.28);
            }
            if (s < maxS && logPost_[s + 1] > -11.5) {
                bestPrior = std::max(bestPrior, logPost_[s + 1] - 0.28);
            }
        }
        if (bestVoiced > -11.5 && bestVoiced > bestPrior) {
            double cJump = 4.20;
            const bool matchVerifiedLegatoJump = (verifiedLegatoState > 0 && s == verifiedLegatoState);
            if (((semitoneOverlapSwitch && std::abs(s - activeState_) <= 2) || matchVerifiedLegatoJump) &&
                chromaticMode && activeState_ > 0 && s != activeState_ &&
                cand.valid && cand.score >= thetaEnter) {
                cJump = 0.65;
            } else if (cand.valid && activeHz_ > 0.0 && isHarmonicOrSubRatio(cand.hz, activeHz_)) {
                // Require an actual physical pluck impact (hardPluckOnset) to jump onto an integer harmonic/subharmonic
                // of the currently ringing note; for multi-octave drops from >=840 Hz into <260 Hz (e.g. B6/13=Eb3, G6/11=D3),
                // require energeticNewImpact + >=0.78 clarity so keybed/damper thuds never hijack active high notes!
                const bool deepTrebleSubDrop = (activeHz_ >= 880.0 && cand.hz < 260.0);
                const bool stalePostAttackHarmJump = (cand.hz > activeHz_ * 1.45 && cand.hz <= 1150.0 &&
                                                      voicedHops_ >= 6 && !onsetActive);
                const bool matchOctaveUpJump = (verifiedOctaveUpHz > 0.0 &&
                    std::abs(1200.0 * std::log2(std::max(1e-9, cand.hz) / verifiedOctaveUpHz)) <= 45.0);
                const bool allowHarmJump = deepTrebleSubDrop
                    ? (energeticNewImpact && onsetActive && cand.clarity >= 0.78 && cand.score >= thetaEnter + 0.65)
                    : (matchOctaveUpJump
                        ? true
                        : (stalePostAttackHarmJump
                            ? false
                            : (hardPluckOnset || (onsetActive && activeHz_ > 880.0 && cand.hz < activeHz_ * 0.56 &&
                                                  cand.clarity >= 0.62 && cand.score >= thetaEnter + 0.25))));
                cJump = allowHarmJump ? 1.30 : 10.50;
            } else if (cand.valid &&
                       ((activeHz_ >= 75.0 && cand.hz < 74.0) ||
                        (activeHz_ >= 280.0 && cand.hz < 185.0 && !energeticNewImpact)) &&
                       (!onsetActive || spectralRms < baseGate * 1.35) &&
                       !(cand.clarity >= 0.86 && cand.score >= thetaEnter + 0.95 &&
                         releaseEnvRms_ > 0.0 && spectralRms > releaseEnvRms_ * 1.55)) {
                // Block dying notes (>=75 Hz -> <74 Hz, or >=280 Hz -> <185 Hz) from tunneling into room-noise chimeras on decay!
                cJump = 7.60;
            } else if (cand.valid && activeHz_ > 0.0 && cand.hz > activeHz_ * 1.45 &&
                       voicedHops_ >= 6 && lastNotePeakRms_ > 0.0 && !energeticNewImpact &&
                       !(activeHz_ >= 1100.0 && cand.hz > 1150.0 && cand.clarity >= 0.70 && cand.score >= thetaEnter + 0.35)) {
                // Block near-gate finger-mute damping squeaks (e.g. 6E2 -> C5 / B3) from stealing display on release!
                cJump = 8.80;
            } else if (cand.valid &&
                       ((activeHz_ > 1150.0 && cand.hz < 350.0) || (activeHz_ >= 840.0 && cand.hz < 260.0)) &&
                       !(energeticNewImpact && cand.clarity >= 0.82 && cand.score >= thetaEnter + 0.80)) {
                // Block 1-2 hop mechanical keybed/damper thumps (<260..350 Hz) from hijacking an active >=840 Hz high note
                cJump = 6.80;
            } else if (onsetActive) {
                cJump = 1.25;
            } else if (cand.valid && releaseEnvRms_ > 0.0 &&
                       spectralRms < releaseEnvRms_ * 0.30 && cand.clarity < 0.64) {
                // Late low-clarity decay tail without onset: release cleanly to State 0 instead of cross-note drift
                cJump = 6.50;
            } else {
                cJump = 3.60;
            }
            bestPrior = std::max(bestPrior, bestVoiced - cJump);
        }

        nextLog[s] = bestPrior + lObs;
    }

    // 1. Find true MAP argmax BEFORE capping lead over Unvoiced (capping beforehand created artificial ties
    //    at unvoicedRef + 3.80 that biased lower MIDI indices over higher newly-plucked strings like 2B3 -> 1E4!)
    const double unvoicedRef = nextLog[0];
    double rawMaxVal = unvoicedRef;
    int bestState = 0;
    for (int s = 1; s <= maxS; ++s) {
        if (nextLog[s] > rawMaxVal) {
            rawMaxVal = nextLog[s];
            bestState = s;
        }
    }
    // 2. Cap Voiced lead over Unvoiced while preserving relative ordering among Voiced states
    double maxVal = unvoicedRef;
    if (rawMaxVal > unvoicedRef + 3.80) {
        const double excess = rawMaxVal - (unvoicedRef + 3.80);
        for (int s = 1; s <= maxS; ++s) {
            nextLog[s] -= excess;
        }
        maxVal = unvoicedRef + 3.80;
    } else {
        maxVal = rawMaxVal;
    }
    for (int s = 0; s <= maxS; ++s) {
        logPost_[s] = std::max(-10.0, nextLog[s] - maxVal);
    }

    if (bestState == 0) {
        if (activeState_ > 0) {
            releaseEnvRms_ = std::max(releaseEnvRms_, spectralRms);
            releaseAnchorHz_ = activeHz_;
            releaseAnchorHops_ = 72u;
            releaseGuardHops_ = 24u;
            minPostReleaseRms_ = spectralRms;
        }
        activeState_ = 0;
        activeHz_ = 0.0;
        activeTargetHz_ = 0.0;
        activeClarity_ = 0.0;
        activeMatchedStr_ = -1;
        voicedHops_ = 0;
        return SwipeCandidate{};
    }

    if (prevNoteHops_ > 0) {
        if (--prevNoteHops_ == 0) prevNoteHz_ = 0.0;
    }
    const auto& win = obs[static_cast<std::size_t>(bestState)];
    if (bestState == activeState_) {
        if (voicedHops_ < 10000) ++voicedHops_;
    } else {
        if (activeState_ > 0 && activeHz_ > 0.0 &&
            (!win.valid || std::abs(cents(win.hz, activeHz_)) > 75.0)) {
            prevNoteHz_ = activeHz_;
            prevNoteHops_ = 68u;
        }
        activeState_ = bestState;
        voicedHops_ = 1;
    }

    if (win.valid) {
        activeHz_ = win.hz;
        activeTargetHz_ = win.targetHz;
        activeClarity_ = win.clarity;
        activeMatchedStr_ = win.matchedString;
        return win;
    }

    // Viterbi bridged a brief 1-4 hop beating zero-crossing where obs[bestState] momentarily missed:
    // Keep activeState_ alive without resetting Fletcher stiffness or PLL state!
    SwipeCandidate bridged{};
    bridged.valid = true;
    bridged.stateIdx = activeState_;
    bridged.matchedString = activeMatchedStr_;
    bridged.hz = activeHz_;
    bridged.targetHz = activeTargetHz_;
    bridged.clarity = activeClarity_ * 0.88;
    bridged.snrProm = 0.02; // Near-zero measurement weight -> PLL coasts dead-still!
    activeClarity_ = bridged.clarity;
    return bridged;
}

}  // namespace model110::detail
