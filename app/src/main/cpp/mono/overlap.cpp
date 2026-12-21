#include "mono/mono_engine.hpp"

namespace model110::detail {

void MonoEngine::mergeLongWindow(HopEvidence& hop, Frame& result, const NsdfResult& nsdf) {
    double bestMainScore = 0.0;
    for (int s = 1; s <= hop.nActiveVoices; ++s) {
        const auto& cMain = hop.stateObs[static_cast<std::size_t>(s)];
        if (cMain.valid && cMain.hz >= 880.0 && cMain.score >= 1.70) {
            recentTrebleHoldHops_ = std::max(recentTrebleHoldHops_, 20u);
        }
        // Never let >1150 Hz treble candidates prevent 4096-pt (2.93 Hz/bin) bass promotion,
        // while any valid <=1150 Hz note prevents false 1/7..1/8 sub-bass promotion!
        if (cMain.valid && cMain.hz <= 1150.0 &&
            (!hop.fromShortTreble[static_cast<std::size_t>(s)] || cMain.score >= 1.60)) {
            bestMainScore = std::max(bestMainScore, cMain.score);
        }
    }
    // Dual-Window (2048 + 4096) Cold & Weak-Observation Promotion:
    // Never allow a weak 2048 candidate or a stray >1.5 kHz transient spike to block 4096 (2.93 Hz/bin) bass resolution!
    const double decisiveScore = !hmm_.isVoiced()
        ? ((ctx_.sustainHops_ <= 6) ? (hop.strongMode ? 1.92 : 1.72) : (hop.strongMode ? 2.65 : 2.45))
        : (hop.onsetActive ? 1.90 : 1.55);
    bool hasMidAdjSemitoneEvidence = false;
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        (hop.onsetActive || legatoSwitchHops_ > 0) &&
        hmm_.isVoiced() && hmm_.activeHz_ >= 115.0 && hmm_.activeHz_ <= 820.0 &&
        hmm_.activeState_ >= 1 && hmm_.activeState_ <= hop.nActiveVoices) {
        const auto idxCur = static_cast<std::size_t>(hmm_.activeState_);
        const bool main1fPulled =
            (hmm_.activeHz_ >= 195.0 && hop.stateObs[idxCur].valid &&
             std::abs(cents(hop.stateObs[idxCur].hz, hmm_.activeHz_)) >= 12.0);
        for (int dir : {-2, -1, 1, 2}) {
            const int sCandAdj = hmm_.activeState_ + dir;
            if (sCandAdj < 1 || sCandAdj > hop.nActiveVoices) continue;
            const double fAdj = hmm_.activeHz_ * std::exp2(static_cast<double>(dir) / 12.0);
            const auto* p1Adj = nearestPeak(hop.peaks, fAdj, std::max(hop.peaks.bin * 0.95, fAdj * 0.022));
            const bool pulledTowardAdj =
                (hop.stateObs[idxCur].valid &&
                 static_cast<double>(dir) * cents(hop.stateObs[idxCur].hz, hmm_.activeHz_) >= 5.5);
            if (!(p1Adj && p1Adj->snr >= 2.80) && !pulledTowardAdj) continue;
            int adjHits = 0;
            for (int hk = 2; hk <= 5; ++hk) {
                const double fk = fAdj * static_cast<double>(hk);
                if (fk >= hop.upperHz) break;
                const auto* pM = nearestPeak(hop.peaks, fk, std::max(hop.peaks.bin * 0.80, fk * 0.014));
                if (pM && pM->snr >= 3.10 && pM->sharpness >= 0.44) ++adjHits;
            }
            if (adjHits >= 2 ||
                (adjHits >= 1 && (main1fPulled || hop.stateObs[static_cast<std::size_t>(sCandAdj)].valid))) {
                hasMidAdjSemitoneEvidence = true;
                break;
            }
        }
    }
    const bool activeMidLowOverlapCheck =
        (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
         ((semitoneOverlapHops_ > 0) || hasMidAdjSemitoneEvidence));
    if ((bestMainScore < decisiveScore || activeMidLowOverlapCheck) && hop.size != longSize && input_.end_ >= longSize + input_.hop_) {
        Spectrum& promoSpec = (bestMainScore < decisiveScore) ? ctx_.long_ : overlapLong_;
        if (&promoSpec == &ctx_.long_) {
            if (!ctx_.long_.isFloorSeeded() && ctx_.middle_.isFloorSeeded()) {
                ctx_.long_.seedFloorFrom(ctx_.middle_);
            }
        } else if (!overlapLong_.isFloorSeeded()) {
            if (ctx_.long_.isFloorSeeded()) overlapLong_.seedFloorFrom(ctx_.long_);
            else if (ctx_.middle_.isFloorSeeded()) overlapLong_.seedFloorFrom(ctx_.middle_);
        }
        hop.promotedPeaks.emplace(promoSpec.analyse(input_.ring_, input_.end_, input_.rate_, input_.hop_, hop.lowerHz, hop.freeze, hop.onsetActive,
                                                ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, hop.baseGate));
        std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> longObs{};
        evaluateSwipeCandidates(nsdf, *hop.promotedPeaks, hop.lowerHz, hop.upperHz, hop.baseGate, hop.onsetActive, longObs,
                                0.0, hop.liveOctaveUpHz, legatoTargetHz_);
        bool promotedWonTop = false;
        bool handledSemitoneOverlap = false;

        if (activeMidLowOverlapCheck && hmm_.isVoiced() &&
            hmm_.activeState_ >= 1 && hmm_.activeState_ <= hop.nActiveVoices) {
            auto hasDistinctLongComb = [&](const SwipeCandidate& lc) -> bool {
                if (!lc.valid || lc.hz < 100.0 || lc.hz > 880.0) return false;
                const auto* p1L = nearestPeak(*hop.promotedPeaks, lc.hz, std::max(hop.promotedPeaks->bin * 1.15, lc.hz * 0.016));
                int upperHitsL = 0;
                for (int hk = 2; hk <= 5; ++hk) {
                    const double fk = lc.hz * static_cast<double>(hk);
                    if (fk >= hop.upperHz) break;
                    const auto* pkL = nearestPeak(*hop.promotedPeaks, fk, std::max(hop.promotedPeaks->bin * 1.25, fk * 0.016));
                    if (pkL && pkL->snr >= 2.70 && pkL->sharpness >= 0.40) ++upperHitsL;
                }
                if (p1L && p1L->snr >= 2.90 && p1L->sharpness >= 0.42) {
                    return (upperHitsL >= 1) || (p1L->snr >= 5.20 && p1L->sharpness >= 0.56);
                }
                return (lc.hz < 115.0 && upperHitsL >= 3);
            };
            auto recentToLongHarmRatio = [&](double f0) -> double {
                double numSq = 0.0;
                double denSq = 0.0;
                for (int hk = 1; hk <= 6; ++hk) {
                    if (hk == 1 && f0 < 220.0) continue;
                    const double fk = f0 * static_cast<double>(hk);
                    if (fk >= hop.upperHz) break;
                    const double w = (hk == 1) ? 0.35 : 1.0;
                    const double tolMid = (hk == 1)
                        ? std::max(hop.peaks.bin * 0.62, fk * 0.014)
                        : std::max(hop.peaks.bin * 0.85, fk * 0.016);
                    const double tolLng = std::max(hop.promotedPeaks->bin * 1.10, fk * 0.015);
                    const auto* pMid = nearestPeak(hop.peaks, fk, tolMid);
                    const auto* pLng = nearestPeak(*hop.promotedPeaks, fk, tolLng);
                    const double aMid = (pMid && pMid->snr >= 2.40) ? pMid->amplitude : 0.0;
                    const double aLng = (pLng && pLng->snr >= 2.40) ? pLng->amplitude : 0.0;
                    if (aMid > 0.0 || aLng > 0.0) {
                        numSq += w * aMid * aMid;
                        denSq += w * aLng * aLng;
                    }
                }
                return (denSq > 1e-16) ? std::sqrt(numSq / denSq) : 1.0;
            };

            const int sAct = hmm_.activeState_;
            const auto idxAct = static_cast<std::size_t>(sAct);
            if (hasDistinctLongComb(longObs[idxAct])) {
                int bestAdjState = -1;
                for (int dir : {-2, -1, 1, 2}) {
                    const int sAdj = sAct + dir;
                    if (sAdj < 1 || sAdj > hop.nActiveVoices) continue;
                    if (isSuppressedLegatoFundamental(hmm_.activeHz_ * std::exp2(static_cast<double>(dir) / 12.0), 42.0)) {
                        continue;
                    }
                    const auto idxAdj = static_cast<std::size_t>(sAdj);
                    if (!hasDistinctLongComb(longObs[idxAdj])) continue;
                    const double sepC = std::abs(cents(longObs[idxAdj].hz, longObs[idxAct].hz));
                    if (sepC >= 68.0 && sepC <= 245.0) {
                        if (bestAdjState < 0 || longObs[idxAdj].score > longObs[static_cast<std::size_t>(bestAdjState)].score) {
                            bestAdjState = sAdj;
                        }
                    }
                }
                if (bestAdjState > 0) {
                    const auto idxAdj = static_cast<std::size_t>(bestAdjState);
                    handledSemitoneOverlap = true;
                    promotedWonTop = true;
                    semitoneOverlapHops_ = 48u;
                    hop.stateObs[idxAct] = longObs[idxAct];
                    hop.stateObs[idxAdj] = longObs[idxAdj];
                    const double rAct = recentToLongHarmRatio(longObs[idxAct].hz);
                    const double rAdj = recentToLongHarmRatio(longObs[idxAdj].hz);
                    if (rAdj >= 1.06 && rAdj > rAct * 1.16) {
                        hop.stateObs[idxAdj].score = std::max({hop.stateObs[idxAdj].score,
                                                           hop.stateObs[idxAct].score + 0.55,
                                                           hop.strongMode ? 2.35 : 2.18});
                        hop.stateObs[idxAct].score = std::min(hop.stateObs[idxAct].score, hop.strongMode ? 0.65 : 0.52);
                        hop.semitoneSwitchOnset = true;
                        const double oldMidAmp = hop.peaks.cleanAmpNearHz(longObs[idxAct].hz);
                        if (oldMidAmp >= hop.baseGate * 0.25) {
                            recordSuppressedLegatoNote(longObs[idxAct].hz, oldMidAmp, 64u);
                        }
                    } else {
                        hop.stateObs[idxAdj].score = std::min(hop.stateObs[idxAdj].score,
                                                          std::min(hop.stateObs[idxAct].score - 0.25,
                                                                   hop.strongMode ? 0.78 : 0.65));
                    }
                } else if (std::abs(cents(longObs[idxAct].hz, hmm_.activeHz_)) <= 6.0 &&
                           (!hop.stateObs[idxAct].valid ||
                            std::abs(cents(hop.stateObs[idxAct].hz, hmm_.activeHz_)) >= 7.5)) {
                    for (int dir : {-1, 1}) {
                        const double fAdjExpect = hmm_.activeHz_ * std::exp2(static_cast<double>(dir) / 12.0);
                        int adjOverHits = 0;
                        for (int hk = 2; hk <= 5; ++hk) {
                            const double fk = fAdjExpect * static_cast<double>(hk);
                            if (fk >= hop.upperHz) break;
                            const auto* pMid = nearestPeak(hop.peaks, fk, std::max(hop.peaks.bin * 0.85, fk * 0.015));
                            if (pMid && pMid->snr >= 2.85 && pMid->sharpness >= 0.40) ++adjOverHits;
                        }
                        if (adjOverHits >= 2) {
                            handledSemitoneOverlap = true;
                            promotedWonTop = true;
                            semitoneOverlapHops_ = std::max(semitoneOverlapHops_, 8u);
                            hop.stateObs[idxAct] = longObs[idxAct];
                            break;
                        }
                    }
                }
            }
        }

        if (!handledSemitoneOverlap && bestMainScore < decisiveScore) {
            double topMerged = bestMainScore;
            for (int s = 1; s <= hop.nActiveVoices; ++s) {
                const auto idx = static_cast<std::size_t>(s);
                if (!longObs[idx].valid) continue;
                // On a sharp pluck switch away from an already-voiced note, don't let 4096's 341ms old-note tail override 2048!
                if (hmm_.isVoiced() && hop.hardPluckOnset && s == hmm_.activeState_ && bestMainScore >= 1.65) {
                    continue;
                }
                if (!hop.stateObs[idx].valid || longObs[idx].score > hop.stateObs[idx].score) {
                    hop.stateObs[idx] = longObs[idx];
                    if (longObs[idx].score > topMerged) {
                        topMerged = longObs[idx].score;
                        promotedWonTop = true;
                    }
                }
            }
        }
        if (promotedWonTop) {
            hop.activeMonoPeaks = &*hop.promotedPeaks;
            result.windowSamples = longSize * input_.factor_;
            result.centerSample = input_.inputSamples_ - (longSize / 2 - 1) * input_.factor_ - input_.groupDelay();
        }
    }

    // Reject only the unsupported common divisor, not its actual upper
    // notes. The main and decimated windows can each nominate it.
    if (hop.chromaticMode && hop.lowerHz < 68.0) {
        for (auto& c : hop.stateObs) {
            if (c.valid && splitBassPair(hop.peaks, c.hz)) c = SwipeCandidate{};
        }
    }
}

}  // namespace model110::detail
