#include "mono/mono_engine.hpp"

namespace model110::detail {

bool MonoEngine::isSuppressedLegatoFundamental(double fTest, double tolCents) const noexcept {
    if (fTest <= 0.0) return false;
    for (const auto& sl : suppressedLegato_) {
        if (sl.hops > 0 && sl.hz > 0.0 && std::abs(cents(fTest, sl.hz)) <= tolCents) {
            return true;
        }
    }
    return false;
}

void MonoEngine::recordSuppressedLegatoNote(double oldHz, double curAmp, unsigned holdHops) noexcept {
    if (oldHz <= 0.0 || curAmp <= 0.0) return;
    for (auto& sl : suppressedLegato_) {
        if (sl.hops > 0 && sl.hz > 0.0 && std::abs(cents(oldHz, sl.hz)) <= 48.0) {
            sl.hz = oldHz;
            sl.minAmp = std::min(sl.minAmp, curAmp);
            sl.hops = std::max(sl.hops, holdHops);
            return;
        }
    }
    std::size_t bestIdx = 0;
    unsigned minRem = suppressedLegato_[0].hops;
    for (std::size_t i = 1; i < suppressedLegato_.size(); ++i) {
        if (suppressedLegato_[i].hops < minRem) {
            minRem = suppressedLegato_[i].hops;
            bestIdx = i;
        }
    }
    suppressedLegato_[bestIdx] = {oldHz, curAmp, holdHops};
}

bool MonoEngine::matchesPassiveNoteHarmonic(double fTest, double candHz, double refOldHz, int maxOrder) noexcept {
    if (fTest <= 0.0 || candHz <= 0.0 || refOldHz <= 0.0) return false;
    if (std::abs(cents(candHz, refOldHz)) < 68.0) return false;
    if (CausalPitchHmm::isIntegerHarmonicOrSub(candHz, refOldHz)) return false;
    const double rCand = std::round(fTest / candHz);
    if (rCand >= 1.0 && rCand <= 5.0 && std::abs(cents(fTest, candHz * rCand)) <= 42.0) {
        return false;
    }
    const double rOld = std::round(fTest / refOldHz);
    if (rOld < 1.0 || rOld > static_cast<double>(maxOrder)) return false;
    const double stiffExpect = refOldHz * rOld * std::sqrt(1.0 + 0.00012 * std::max(0.0, rOld * rOld - 1.0));
    return (std::abs(cents(fTest, refOldHz * rOld)) <= 45.0 ||
            std::abs(cents(fTest, stiffExpect)) <= 45.0);
}

void MonoEngine::analyseMidrange(HopEvidence& hop, const NsdfResult& nsdf) {
    bool hasCloseLowMidSuppressed = false;
    if (hmm_.isVoiced() && hmm_.activeHz_ >= 62.0 && hmm_.activeHz_ <= 950.0) {
        for (const auto& sl : suppressedLegato_) {
            if (sl.hops > 0 && sl.hz > 0.0 && sl.hz < 950.0 &&
                std::abs(cents(hmm_.activeHz_, sl.hz)) <= 260.0 &&
                hop.peaks.cleanAmpNearHz(sl.hz) >= hop.baseGate * 0.30) {
                hasCloseLowMidSuppressed = true;
                break;
            }
        }
    }
    // Optional nimble 2048-pt (170.7 ms) frame when main spectrum is on 4096-pt (341.3 ms)
    // during voiced low/mid sustain and fresh narrowband spectral flux or close overlap arrives:
    if (hop.size == longSize && input_.end_ >= middleSize + input_.hop_ &&
        hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        hmm_.isVoiced() &&
        hmm_.activeHz_ >= 80.0 && hmm_.activeHz_ <= 1150.0) {
        if (!overlapMiddle_.isFloorSeeded()) {
            if (ctx_.middle_.isFloorSeeded()) overlapMiddle_.seedFloorFrom(ctx_.middle_);
            else if (ctx_.long_.isFloorSeeded()) overlapMiddle_.seedFloorFrom(ctx_.long_);
        }
        hop.nimbleMidLegPeaks.emplace(overlapMiddle_.analyse(input_.ring_, input_.end_, input_.rate_, input_.hop_, hop.lowerHz, hop.freeze, hop.onsetActive,
                                                         ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, hop.baseGate));
    }
    const PeakFrame& fastMidPf = hop.nimbleMidLegPeaks.has_value() ? *hop.nimbleMidLegPeaks : hop.peaks;
    if (hop.chromaticMode && hop.lowerHz < 68.0) rememberBassSource(hop.peaks);

    if (!hmm_.isVoiced()) {
        legatoSwitchHops_ = 0;
        legatoTargetHz_ = 0.0;
    } else if (legatoSwitchHops_ > 0) {
        if (legatoTargetHz_ > 0.0 && std::abs(cents(hmm_.activeHz_, legatoTargetHz_)) <= 48.0) {
            legatoSwitchHops_ = 0;
            legatoTargetHz_ = 0.0;
        } else if (--legatoSwitchHops_ == 0) {
            legatoTargetHz_ = 0.0;
        }
    }

    // Update abandoned overlapping legato tails on consistent slow-window scale & release immediately if re-struck:
    double restruckLowMidHz = 0.0;
    for (auto& sl : suppressedLegato_) {
        if (sl.hops == 0 || sl.hz <= 0.0) continue;
        if (--sl.hops == 0) {
            sl = SuppressedLegatoNote{};
            continue;
        }
        if (sl.hz < 880.0) {
            if (sl.hops < 54u && (ctx_.onsetActiveHops_ >= 6u || ctx_.hardOnsetHops_ >= 10u)) {
                sl = SuppressedLegatoNote{};
                continue;
            }
            const bool useUpperForCloseBass = (sl.hz < 160.0 && hmm_.isVoiced() &&
                std::abs(hmm_.activeHz_ - sl.hz) < 24.0);
            const double curSlow = useUpperForCloseBass
                ? 0.5 * (hop.peaks.cleanAmpNearHz(sl.hz * 2.0) + hop.peaks.cleanAmpNearHz(sl.hz * 3.0))
                : hop.peaks.cleanAmpNearHz(sl.hz);
            const double curFast = useUpperForCloseBass
                ? 0.5 * (fastMidPf.cleanAmpNearHz(sl.hz * 2.0) + fastMidPf.cleanAmpNearHz(sl.hz * 3.0))
                : fastMidPf.cleanAmpNearHz(sl.hz);
            if (curFast < hop.baseGate * 0.09 && curSlow < hop.baseGate * 0.10) {
                sl = SuppressedLegatoNote{};
            } else if ((hop.nimbleMidLegPeaks.has_value() &&
                        curFast >= curSlow * 1.18 &&
                        curFast >= sl.minAmp * 1.32 + hop.baseGate * 0.14) ||
                       (curSlow >= sl.minAmp * 1.48 + hop.baseGate * 0.16)) {
                restruckLowMidHz = sl.hz;
                sl = SuppressedLegatoNote{};
            } else {
                sl.minAmp = std::min(sl.minAmp, curSlow);
            }
        }
    }

    // Per-pitch causal low/mid (65..1150 Hz) legato attack detector:
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic) {
        const int nVMid = activeHmmVoiceCount();
        std::array<double, CausalPitchHmm::kMaxVoices + 1> curMidAmp{};
        for (const auto& pk : fastMidPf.peaks) {
            if (pk.hz < 60.0) continue;
            if (pk.hz > 1160.0) break;
            if (pk.snr < 2.85 || pk.sharpness < 0.40) continue;
            int dStr = -1;
            const int sIdx = resolveHmmStateIndex(pk.hz, dStr);
            if (sIdx >= 1 && sIdx <= nVMid) {
                const auto uIdx = static_cast<std::size_t>(sIdx);
                curMidAmp[uIdx] = std::max(curMidAmp[uIdx], pk.amplitude);
            }
        }
        auto midToLongCombRatio = [&](double f0, double exclActHz = 0.0) noexcept -> double {
            if (!hop.nimbleMidLegPeaks.has_value()) return 1.15;
            double numSq = 0.0, denSq = 0.0;
            for (int hk = 1; hk <= 6; ++hk) {
                const double fk = f0 * static_cast<double>(hk);
                if (fk >= hop.upperHz) break;
                if (exclActHz > 0.0) {
                    const double rEx = std::max(1.0, std::round(fk / exclActHz));
                    if (std::abs(fk - exclActHz * rEx) < fastMidPf.bin * 3.10) continue;
                }
                const double w = (hk == 1 && f0 < 140.0) ? 0.50 : 1.0;
                const double aF = fastMidPf.cleanAmpNearHz(fk);
                const double aS = hop.peaks.cleanAmpNearHz(fk);
                numSq += w * aF * aF;
                denSq += w * aS * aS;
            }
            return (denSq > 1e-16) ? std::sqrt(numSq / denSq) : 1.15;
        };
        if (!hmm_.isVoiced() || legatoPrevMidBaseHz_ <= 0.0 ||
            std::abs(cents(hmm_.activeHz_, legatoPrevMidBaseHz_)) > 58.0) {
            legatoPrevMidBaseHz_ = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
            legatoSwitchHops_ = 0;
            legatoTargetHz_ = 0.0;
            prevMidStateAmp0_ = curMidAmp;
            prevMidStateAmp1_ = curMidAmp;
            maxMidStateAmp_ = curMidAmp;
        } else {
            const double fAct = hmm_.activeHz_;
            const auto uAct = static_cast<std::size_t>(std::clamp(hmm_.activeState_, 1, nVMid));
            const double curAct = (fAct <= 1150.0)
                ? std::max(curMidAmp[uAct], fastMidPf.cleanAmpNearHz(fAct))
                : fastMidPf.cleanAmpNearHz(fAct);
            const double refPrevAct = std::max(prevMidStateAmp0_[uAct], prevMidStateAmp1_[uAct]);
            const double rActML = (fAct <= 1150.0) ? midToLongCombRatio(fAct) : 0.95;
            const bool strictMidActDecaying = (refPrevAct <= 0.0 || curAct <= refPrevAct * 1.06) &&
                                              (!hop.nimbleMidLegPeaks.has_value() || rActML <= 1.05);
            bool closeMainlobeHarm23Decaying = false;
            if (!strictMidActDecaying && fAct < 160.0 &&
                (refPrevAct <= 0.0 || curAct <= refPrevAct * 1.18)) {
                int dTmp = -1;
                const int s2Act = resolveHmmStateIndex(fAct * 2.0, dTmp);
                const int s3Act = resolveHmmStateIndex(fAct * 3.0, dTmp);
                if (s2Act >= 1 && s2Act <= nVMid && s3Act >= 1 && s3Act <= nVMid) {
                    const double cur23 = fastMidPf.cleanAmpNearHz(fAct * 2.0) + fastMidPf.cleanAmpNearHz(fAct * 3.0);
                    const double prev23 = prevMidStateAmp0_[static_cast<std::size_t>(s2Act)] +
                                          prevMidStateAmp0_[static_cast<std::size_t>(s3Act)];
                    if (prev23 >= hop.baseGate * 0.45 && cur23 <= prev23 * 1.03) {
                        closeMainlobeHarm23Decaying = true;
                    }
                }
                if (!closeMainlobeHarm23Decaying && hop.nimbleMidLegPeaks.has_value()) {
                    const double fast23 = fastMidPf.cleanAmpNearHz(fAct * 2.0) + fastMidPf.cleanAmpNearHz(fAct * 3.0);
                    const double slow23 = hop.peaks.cleanAmpNearHz(fAct * 2.0) + hop.peaks.cleanAmpNearHz(fAct * 3.0);
                    if (slow23 >= hop.baseGate * 0.45 && fast23 <= slow23 * 1.03) {
                        closeMainlobeHarm23Decaying = true;
                    }
                }
            }
            hop.midActPassivelyDecaying = strictMidActDecaying;
            if (restruckLowMidHz > 0.0 && hmm_.voicedHops_ >= 2 && hop.midActPassivelyDecaying &&
                std::abs(cents(restruckLowMidHz, fAct)) >= 68.0) {
                legatoSwitchHops_ = 12u;
                legatoTargetHz_ = restruckLowMidHz;
            }
            if (hmm_.voicedHops_ >= 6 && (strictMidActDecaying || closeMainlobeHarm23Decaying) &&
                curAct >= hop.baseGate * 0.30 && fastMidPf.bgNoiseRatio < 0.34) {
                double bestNewAmp = 0.0;
                double bestNewHz = 0.0;
                for (const auto& pk : fastMidPf.peaks) {
                    if (pk.hz < std::max(65.0, hop.lowerHz)) continue;
                    if (pk.hz > std::min(1150.0, hop.upperHz)) break;
                    const double minPkSnr = (pk.hz < 300.0) ? 2.95 : 3.45;
                    if (pk.snr < minPkSnr || pk.sharpness < 0.42) continue;
                    if (pk.amplitude < std::max(hop.baseGate * 0.32, curAct * 0.09)) continue;
                    if (std::abs(cents(pk.hz, fAct)) < 68.0) continue;
                    if (CausalPitchHmm::isUpperIntegerOvertone(pk.hz, fAct)) continue;
                    if (isSuppressedLegatoFundamental(pk.hz, 46.0)) continue;
                    bool coincidesWithActHarm = false;
                    for (int hk = 2; hk <= 20; ++hk) {
                        const double fHk = fAct * static_cast<double>(hk) *
                            std::sqrt(1.0 + 0.00015 * static_cast<double>(hk * hk - 1));
                        if (fHk > 1240.0) break;
                        if (std::abs(cents(pk.hz, fAct * static_cast<double>(hk))) <= 78.0 ||
                            std::abs(cents(pk.hz, fHk)) <= 78.0) {
                            coincidesWithActHarm = true;
                            break;
                        }
                    }
                    const double nearActOrder = std::max(1.0, std::round(pk.hz / fAct));
                    if (std::abs(pk.hz - fAct * nearActOrder) < fastMidPf.bin * 3.10) {
                        coincidesWithActHarm = true;
                    }
                    if (coincidesWithActHarm) continue;
                    bool hasOwnIndependentUpper = false;
                    for (int uk = 2; uk <= 5; ++uk) {
                        const double fUk = pk.hz * static_cast<double>(uk);
                        if (fUk >= hop.upperHz) break;
                        const auto* pU = nearestPeak(fastMidPf, fUk, std::max(fastMidPf.bin * 1.15, fUk * 0.018));
                        if (pU && pU->snr >= 2.75 && pU->sharpness >= 0.38) {
                            const double rActU = std::round(fUk / fAct);
                            const bool sharedWithAct = (rActU >= 1.0 && rActU <= 16.0 &&
                                std::abs(cents(fUk, fAct * rActU)) <= 40.0);
                            if (!sharedWithAct || (pk.snr >= 5.00 && pk.amplitude >= hop.baseGate * 0.60)) {
                                hasOwnIndependentUpper = true;
                                break;
                            }
                        }
                    }
                    if (!hasOwnIndependentUpper && !(pk.hz >= 780.0 && pk.snr >= 5.00 && pk.sharpness >= 0.56)) {
                        continue;
                    }
                    // General divisor root reduction (subK = 6..2): detects when pk is ANY upper harmonic
                    // (including 3f = 247 Hz of 6E2 or 3f = 262 Hz of F2, 4f, 5f, 6f, or 2f = 247 Hz of B2!)
                    // of a lower attacking fundamental fRoot = pk.hz / subK, even when 1f is rolled off!
                    bool isUpperOfFreshLowerRoot = false;
                    double redirectedSubRootHz = 0.0;
                    for (int subK : {4, 3, 2}) {
                        const double fRoot = pk.hz / static_cast<double>(subK);
                        if (fRoot < std::max(38.0, hop.lowerHz)) continue;
                        if (std::abs(cents(fRoot, fAct)) < 68.0) continue;
                        if (CausalPitchHmm::isUpperIntegerOvertone(fRoot, fAct) ||
                            isSuppressedLegatoFundamental(fRoot, 46.0)) continue;
                        if (fRoot >= 62.0) {
                            const auto* pSub = nearestPeak(fastMidPf, fRoot, std::max(fastMidPf.bin * 1.15, fRoot * 0.020));
                            if (pSub && pSub->snr >= 2.75 && pSub->sharpness >= 0.38 &&
                                pSub->amplitude >= pk.amplitude * 0.28) {
                                int dRoot = -1;
                                const int sRoot = resolveHmmStateIndex(pSub->hz, dRoot);
                                if (sRoot >= 1 && sRoot <= nVMid && sRoot != hmm_.activeState_) {
                                    const double prevRoot = prevMidStateAmp0_[static_cast<std::size_t>(sRoot)];
                                    if (pSub->amplitude >= std::max(hop.baseGate * 0.30, prevRoot * 1.35)) {
                                        const double nearActR = std::max(1.0, std::round(fRoot / fAct));
                                        const bool rootInsideMainlobe =
                                            (std::abs(fRoot - fAct * nearActR) < fastMidPf.bin * 3.10);
                                        if (fRoot < 91.0 || rootInsideMainlobe) {
                                            redirectedSubRootHz = fRoot;
                                        } else {
                                            isUpperOfFreshLowerRoot = true;
                                        }
                                        break;
                                    }
                                }
                            }
                        }
                        if (fRoot <= 360.0) {
                            auto gcdInt = [](int a, int b) noexcept -> int {
                                while (b != 0) { const int t = a % b; a = b; b = t; }
                                return a;
                            };
                            int presentSiblings = 0;
                            int freshSiblings = 0;
                            int runningGcd = subK;
                            for (int m = 2; m <= 7; ++m) {
                                if (m == subK) continue;
                                const double fm = fRoot * static_cast<double>(m);
                                if (fm >= hop.upperHz) break;
                                const double rActM = std::max(1.0, std::round(fm / fAct));
                                if (std::abs(fm - fAct * rActM) < fastMidPf.bin * 3.10 ||
                                    (rActM <= 18.0 && std::abs(cents(fm, fAct * rActM)) <= 52.0)) continue;
                                const auto* pm = nearestPeak(fastMidPf, fm, std::max(fastMidPf.bin * 1.15, fm * 0.019));
                                if (pm && pm->snr >= 2.65 && pm->sharpness >= 0.36 &&
                                    pm->amplitude >= pk.amplitude * 0.15) {
                                    ++presentSiblings;
                                    runningGcd = gcdInt(runningGcd, m);
                                    int dm = -1;
                                    const int sm = resolveHmmStateIndex(pm->hz, dm);
                                    if (sm >= 1 && sm <= nVMid) {
                                        const auto um = static_cast<std::size_t>(sm);
                                        if (pm->amplitude >= std::max({hop.baseGate * 0.24, prevMidStateAmp0_[um] * 1.36, maxMidStateAmp_[um] * 1.22})) {
                                            ++freshSiblings;
                                        }
                                    }
                                }
                            }
                            if (presentSiblings >= 2 && freshSiblings >= 1 && runningGcd == 1) {
                                redirectedSubRootHz = fRoot;
                                break;
                            }
                        }
                    }
                    if (redirectedSubRootHz > 0.0 && redirectedSubRootHz < 91.0) {
                        // A <91 Hz bass note (e.g. 6E2 82.4 Hz, F2 87.3 Hz, C2 65.4 Hz) is attacking;
                        // leave resolution to the 4096-pt / sub-bass pipeline instead of latching 2f/3f/4f!
                        bestNewHz = 0.0;
                        break;
                    }
                    if (isUpperOfFreshLowerRoot) continue;
                    const double candFundHz = (redirectedSubRootHz > 0.0) ? redirectedSubRootHz : pk.hz;
                    if (candFundHz < 91.0) {
                        bestNewHz = 0.0;
                        break;
                    }
                    if (fAct < 102.0 && !(redirectedSubRootHz >= 91.0 && redirectedSubRootHz < 108.0)) {
                        continue;
                    }
                    if (!strictMidActDecaying &&
                        !(closeMainlobeHarm23Decaying && redirectedSubRootHz >= 91.0 &&
                          std::abs(candFundHz - fAct) < fastMidPf.bin * 3.20)) {
                        continue;
                    }
                    // Never let <260 Hz wooden keybed/damper thumps hijack an active >=620 Hz upper-mid/treble note:
                    if (fAct >= 620.0 && candFundHz < 260.0) continue;
                    if (candFundHz < fAct && CausalPitchHmm::isHarmonicOrSubRatio(candFundHz, fAct)) {
                        const auto* p1Down = nearestPeak(fastMidPf, candFundHz,
                                                         std::max(fastMidPf.bin * 1.10, candFundHz * 0.018));
                        const double slow1fDown = hop.peaks.cleanAmpNearHz(candFundHz);
                        if (!p1Down || p1Down->snr < 4.20 || p1Down->sharpness < 0.46 ||
                            p1Down->amplitude < std::max(hop.baseGate * 0.45, curAct * 0.22) ||
                            (hop.nimbleMidLegPeaks.has_value() && p1Down->amplitude < slow1fDown * 1.18)) {
                            continue;
                        }
                    }
                    int dStr = -1;
                    const int sMeas = resolveHmmStateIndex(pk.hz, dStr);
                    const int sCand = resolveHmmStateIndex(candFundHz, dStr);
                    if (sMeas < 1 || sMeas > nVMid || sCand < 1 || sCand > nVMid || sCand == hmm_.activeState_) continue;
                    const auto uMeas = static_cast<std::size_t>(sMeas);
                    const auto uCand = static_cast<std::size_t>(sCand);
                    const double refPrevNew = prevMidStateAmp0_[uMeas];
                    const double maxEnvNew = maxMidStateAmp_[uMeas];
                    const double maxEnvCand = maxMidStateAmp_[uCand];
                    const double rNewML = midToLongCombRatio(candFundHz, fAct);
                    const bool freshVsLong = !hop.nimbleMidLegPeaks.has_value() ||
                        (rNewML >= 1.12 && rNewML >= rActML * 1.18);
                    if (freshVsLong &&
                        pk.amplitude >= std::max({hop.baseGate * 0.38, refPrevNew * 1.52, maxEnvNew * 1.32}) &&
                        (sCand == sMeas || std::abs(candFundHz - fAct) < fastMidPf.bin * 3.10 || curMidAmp[uCand] == 0.0 || curMidAmp[uCand] >= maxEnvCand * 1.25) &&
                        pk.amplitude > bestNewAmp) {
                        bestNewAmp = pk.amplitude;
                        bestNewHz = candFundHz;
                    }
                }
                if (bestNewHz > 0.0) {
                    legatoSwitchHops_ = 12u;
                    legatoTargetHz_ = bestNewHz;
                }
            }
            for (int si = 1; si <= nVMid; ++si) {
                const auto ui = static_cast<std::size_t>(si);
                if (hmm_.voicedHops_ <= 2) {
                    maxMidStateAmp_[ui] = std::max(maxMidStateAmp_[ui], curMidAmp[ui]);
                } else {
                    maxMidStateAmp_[ui] = std::max(maxMidStateAmp_[ui] * 0.988, curMidAmp[ui]);
                }
            }
            prevMidStateAmp0_ = prevMidStateAmp1_;
            prevMidStateAmp1_ = curMidAmp;
        }
    } else {
        legatoPrevMidBaseHz_ = 0.0;
    }

    evaluateSwipeCandidates(nsdf, hop.peaks, hop.lowerHz, hop.upperHz, hop.baseGate, hop.onsetActive, hop.stateObs,
                            0.0, 0.0, legatoTargetHz_);
    if (hop.nimbleMidLegPeaks.has_value() &&
        ((legatoSwitchHops_ > 0 && legatoTargetHz_ >= 90.0 && legatoTargetHz_ <= 1150.0) || hasCloseLowMidSuppressed)) {
        std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> nimbleObs{};
        const NsdfResult midNsdf = overlapMidNsdf_.analyse(input_.ring_, input_.end_, middleSize, input_.rate_, std::max(hop.lowerHz, 85.0), hop.upperHz,
                                                 hop.freeze, hop.onsetActive, ctx_.config_.noiseSuppression,
                                                 ctx_.config_.inputProfile, hop.baseGate, false, false);
        evaluateSwipeCandidates(midNsdf, *hop.nimbleMidLegPeaks, std::max(hop.lowerHz, 85.0), hop.upperHz, hop.baseGate,
                                hop.onsetActive, nimbleObs,
                                0.0, 0.0, legatoTargetHz_);
        const int nVNim = activeHmmVoiceCount();
        for (int s = 1; s <= nVNim; ++s) {
            const auto idx = static_cast<std::size_t>(s);
            const bool matchTarget = (legatoSwitchHops_ > 0 && legatoTargetHz_ >= 90.0 &&
                nimbleObs[idx].valid && nimbleObs[idx].hz >= 90.0 &&
                std::abs(cents(nimbleObs[idx].hz, legatoTargetHz_)) <= 48.0);
            const bool matchActiveClose = (hasCloseLowMidSuppressed && hmm_.isVoiced() &&
                hmm_.activeHz_ >= 90.0 && s == hmm_.activeState_ && nimbleObs[idx].valid);
            if (matchTarget || matchActiveClose) {
                if (!hop.stateObs[idx].valid || nimbleObs[idx].score > hop.stateObs[idx].score) {
                    hop.stateObs[idx] = nimbleObs[idx];
                }
            }
        }
    }
}

}  // namespace model110::detail
