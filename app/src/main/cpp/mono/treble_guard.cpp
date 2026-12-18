#include "mono/mono_engine.hpp"

namespace model110::detail {

void MonoEngine::verifyTreble(HopEvidence& hop) {
    // Measure 2nd-order high-pass (4*sin^2(pi*f/fs): -48 dB @ 116 Hz thud, +6..10 dB @ 3..4.2 kHz)
    // across 4 non-overlapping input_.hop_ (23.8 ms) blocks to reject 5..12 ms UI/keybed clicks that sit inside
    // overlapping 85.3 ms ctx_.short_ windows without adding 1 ms of latency to real 55..110 ms B7/C8 strings!
    bool isTransientClickImpulse = false;
    if (input_.hop_ >= 64 && input_.end_ >= input_.hop_ * 4 + 3) {
        std::array<double, 4> blkPow{};
        double sumPow = 0.0;
        double maxPrevPow = 0.0;
        for (std::size_t b = 0; b < 4; ++b) {
            const std::uint64_t bStart = input_.end_ - (4 - b) * input_.hop_;
            double acc = 0.0;
            for (std::size_t j = 0; j < input_.hop_; ++j) {
                const std::uint64_t idxS = bStart + j;
                const double x0 = input_.ring_[idxS & (ringSize - 1)];
                const double x1 = input_.ring_[(idxS - 1) & (ringSize - 1)];
                const double x2 = input_.ring_[(idxS - 2) & (ringSize - 1)];
                const double d2 = x0 - 2.0 * x1 + x2;
                acc += d2 * d2;
            }
            blkPow[b] = acc / static_cast<double>(input_.hop_);
            sumPow += blkPow[b];
            if (b < 3) maxPrevPow = std::max(maxPrevPow, blkPow[b]);
        }
        const double maxAllPow = std::max(maxPrevPow, blkPow[3]);
        // On Hop 2 of a <=12 ms click, the impulse sits in blkPow[1] or blkPow[2] (>=82% of 95 ms HF power)
        // while the brand-new non-overlapping 23.8 ms hop blkPow[3] has collapsed (<6.0% of peak power)!
        if (sumPow > 1e-12 && maxPrevPow > 1e-12 &&
            (maxAllPow / sumPow) >= 0.82 && blkPow[3] < maxPrevPow * 0.060) {
            isTransientClickImpulse = true;
        }
    }

    // Conditional 48 kHz Split-Band Treble-Overtone Sidecar Wake:
    // Evaluates 4.5..19.2 kHz 2f..4f stiff-string harmonics ONLY when >=1150 Hz treble candidates
    // or a voiced >=1145 Hz track exist, keeping <1150 Hz bass/midrange CPU impact near 0.00%.
    const std::uint64_t syncRawEnd = (input_.rawEnd_ > input_.groupDelay())
        ? (input_.rawEnd_ - input_.groupDelay())
        : 0;
    bool wantTrebleSidecar = (ctx_.config_.sampleRate >= 24000 &&
                              syncRawEnd >= TrebleHarmonicSidecar::kFftSize &&
                              hmm_.isVoiced() && hmm_.activeHz_ >= 1145.0);
    if (!wantTrebleSidecar && ctx_.config_.sampleRate >= 24000 &&
        syncRawEnd >= TrebleHarmonicSidecar::kFftSize) {
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            const auto& cs = hop.stateObs[static_cast<std::size_t>(s)];
            if (cs.valid && cs.hz > 1150.0) {
                wantTrebleSidecar = true;
                break;
            }
        }
    }
    if (wantTrebleSidecar) {
        const double freezeF0 = hmm_.isVoiced()
            ? ((lastMonoHz_ > 0.0) ? lastMonoHz_ : hmm_.activeHz_)
            : 0.0;
        trebleSidecar_.analyse(input_.rawRing_, syncRawEnd, static_cast<double>(ctx_.config_.sampleRate),
                               static_cast<std::size_t>(input_.factor_) * input_.hop_, freezeF0);
    }
    const bool sidecarReady = trebleSidecar_.isReadyFor(syncRawEnd);

    // Disambiguate >=2300 Hz treble notes (D7..C8) from incoherent 1150..2200 Hz 1/2 sub-octave hammer-click ripples:
    // Only suppresses f_lo ~= f_hi/2 when f_hi has verified >4.6 kHz 2f/3f overtones while f_lo lacks odd harmonics
    // (3*f_lo, 5*f_lo) AND exhibits click-like low coherence (<0.56) and <38% amplitude relative to f_hi.
    if (sidecarReady) {
        for (int sHi = 1; sHi <= hop.nActiveVoices; ++sHi) {
            const auto& cHi = hop.stateObs[static_cast<std::size_t>(sHi)];
            if (!cHi.valid || cHi.hz < 2300.0) continue;
            const PeakFrame& hiPf = (hop.fromShortTreble[static_cast<std::size_t>(sHi)] && hop.shortTreblePeaks.has_value())
                ? *hop.shortTreblePeaks
                : *hop.activeMonoPeaks;
            const auto* pkHi = nearestPeak(hiPf, cHi.hz, std::max(hiPf.bin * 1.5, cHi.hz * 0.022));
            if (!pkHi || pkHi->snr < 5.0) continue;
            const auto scHi = trebleSidecar_.verify(cHi.hz, pkHi->snr, pkHi->amplitude, false);
            if (!scHi.verified) continue;
            for (int sLo = 1; sLo <= hop.nActiveVoices; ++sLo) {
                if (sLo == sHi) continue;
                auto& cLo = hop.stateObs[static_cast<std::size_t>(sLo)];
                if (!cLo.valid || cLo.hz <= 1150.0 || cLo.hz > 2250.0) continue;
                if (std::abs(cents(cHi.hz, cLo.hz * 2.0)) > 48.0) continue;
                if (hmm_.isVoiced() && std::abs(cents(cLo.hz, hmm_.activeHz_)) <= 60.0) continue;
                const PeakFrame& loPf = (hop.fromShortTreble[static_cast<std::size_t>(sLo)] && hop.shortTreblePeaks.has_value())
                    ? *hop.shortTreblePeaks
                    : *hop.activeMonoPeaks;
                const Fit loFit3 = fitAt(cLo.hz, loPf, 3);
                const double lo1fAmp = loFit3.peaks[0] ? loFit3.peaks[0]->amplitude : 0.0;
                const double lo1fCoh = loFit3.peaks[0] ? loFit3.peaks[0]->coherence : 0.0;
                const bool hasMain3f = (loFit3.peaks[2] && loFit3.peaks[2]->snr >= 2.75);
                const bool hasSidecarOdd = trebleSidecar_.hasOddHarmonicEvidence(
                    cLo.hz, std::max(1e-8, lo1fAmp * 0.0020));
                if (!hasMain3f && !hasSidecarOdd && lo1fCoh < 0.56 && lo1fAmp < pkHi->amplitude * 0.44) {
                    cLo = SwipeCandidate{};
                }
            }
        }
    }

    const bool noisyHissEnv = (hop.activeMonoPeaks->bgNoiseRatio >= 0.30);
    const bool postLowReleaseTail = (!hop.onsetActive && !hmm_.isVoiced() &&
                                     hmm_.releaseAnchorHops_ > 40 &&
                                     hmm_.releaseAnchorHz_ > 0.0 &&
                                     hmm_.releaseAnchorHz_ < 1145.0);
    std::array<double, CausalPitchHmm::kMaxVoices + 1> nextTrHz{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> nextTrScore{};
    std::array<unsigned, CausalPitchHmm::kMaxVoices + 1> nextTrAge{};
    bool pendingCrispTrebleHop1 = false;
    for (int s = 1; s <= hop.nActiveVoices; ++s) {
        const auto idx = static_cast<std::size_t>(s);
        auto& c = hop.stateObs[idx];
        if (c.valid && c.hz >= 880.0 && c.hz <= 1150.0) {
            const bool isSameActiveMidHi = (hmm_.isVoiced() && hmm_.activeHz_ >= 875.0 &&
                                            std::abs(cents(c.hz, hmm_.activeHz_)) <= 65.0);
            if (hop.fromShortTreble[idx] &&
                ((isTransientClickImpulse && !isSameActiveMidHi) ||
                 (hop.strongMode && hop.activeMonoPeaks->bgNoiseRatio >= 0.28 && hop.activeMonoPeaks->rawHiFlatness >= 0.56))) {
                c = SwipeCandidate{};
                continue;
            }
            if ((!hmm_.isVoiced() || hmm_.activeHz_ >= 1145.0) && !isSameActiveMidHi) {
                const PeakFrame& midHiFrame = (hop.fromShortTreble[idx] && hop.shortTreblePeaks.has_value())
                    ? *hop.shortTreblePeaks
                    : *hop.activeMonoPeaks;
                const Fit midHi4 = fitAt(c.hz, midHiFrame, 5);
                const double cP0Amp = midHi4.peaks[0] ? midHi4.peaks[0]->amplitude : (hop.baseGate * 0.5);
                const bool hasAnyOwnHarm =
                    (midHi4.peaks[1] && midHi4.peaks[1]->snr >= 2.95 && midHi4.peaks[1]->sharpness >= 0.42 &&
                     midHi4.peaks[1]->amplitude >= cP0Amp * 0.045) ||
                    (midHi4.peaks[2] && midHi4.peaks[2]->snr >= 2.95 && midHi4.peaks[2]->sharpness >= 0.42 &&
                     midHi4.peaks[2]->amplitude >= cP0Amp * 0.035);
                if (!hasAnyOwnHarm) {
                    const bool inOrAfterTrebleContext =
                        (hmm_.activeHz_ >= 1800.0 ||
                         (hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ >= 1800.0));
                    const double lowThud215 = hop.activeMonoPeaks->bandCleanRms(68.0, 215.0);
                    auto hasSharpNonHarmUpperPeak = [&](const PeakFrame& pf) -> bool {
                        for (const auto& pk : pf.peaks) {
                            if (pk.hz <= std::max(1800.0, c.hz * 1.65)) continue;
                            if (pk.hz > hop.upperHz) break;
                            const double minUpperAmp =
                                (!inOrAfterTrebleContext && lowThud215 < cP0Amp * 0.85)
                                    ? std::max(hop.baseGate * 0.18, cP0Amp * 0.16)
                                    : (hop.baseGate * 0.14);
                            if (pk.snr < 2.85 || pk.sharpness < 0.38 ||
                                pk.amplitude < minUpperAmp) {
                                continue;
                            }
                            const double ratioH = pk.hz / c.hz;
                            const double nearH = std::round(ratioH);
                            if (nearH >= 2.0 && nearH <= 5.0 &&
                                std::abs(cents(pk.hz, c.hz * nearH)) <= (nearH <= 3.0 ? 45.0 : 38.0) &&
                                (nearH <= 3.0 || (!inOrAfterTrebleContext && lowThud215 < cP0Amp * 1.25 && pk.amplitude < cP0Amp * 0.55))) {
                                continue;
                            }
                            const double recentMidRef = hmm_.isVoiced()
                                ? hmm_.activeHz_
                                : ((hmm_.releaseAnchorHops_ > 0) ? hmm_.releaseAnchorHz_ : 0.0);
                            if (recentMidRef >= 520.0 && recentMidRef < 1800.0 &&
                                CausalPitchHmm::isUpperIntegerOvertone(pk.hz, recentMidRef)) {
                                continue;
                            }
                            return true;
                        }
                        return false;
                    };
                    const bool hasConcurrentUpperTone =
                        hasSharpNonHarmUpperPeak(*hop.activeMonoPeaks) ||
                        (hop.shortTreblePeaks.has_value() && hasSharpNonHarmUpperPeak(*hop.shortTreblePeaks));
                    const double cP0Coh = midHi4.peaks[0] ? midHi4.peaks[0]->coherence : 0.65;
                    const double mainMidHiAmp = hop.activeMonoPeaks->cleanAmpNearHz(c.hz);
                    const double liveShortMidHiAmp = hop.shortTreblePeaks.has_value()
                        ? hop.shortTreblePeaks->cleanAmpNearHz(c.hz)
                        : mainMidHiAmp;
                    const bool postTrebleReleaseTail =
                        (!hmm_.isVoiced() && !hop.onsetActive &&
                         hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ >= 1800.0);
                    const bool wasRecentMidHiVoice =
                        ((hmm_.isVoiced() && hmm_.activeHz_ >= 700.0 && hmm_.activeHz_ < 1800.0) ||
                         (hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ >= 700.0 && hmm_.releaseAnchorHz_ < 1800.0));
                    const bool staleLongWindowKnockGhost =
                        (!wasRecentMidHiVoice &&
                         hop.shortTreblePeaks.has_value() && mainMidHiAmp > hop.baseGate * 0.15 &&
                         liveShortMidHiAmp < mainMidHiAmp * 0.48);
                    const bool thudDominatedActionKnock =
                        (lowThud215 >= cP0Amp * 1.65 &&
                         (cP0Coh < 0.52 || inOrAfterTrebleContext));
                    double maxLow215Pk = 0.0;
                    for (const auto& lpk : hop.activeMonoPeaks->peaks) {
                        if (lpk.hz < 65.0) continue;
                        if (lpk.hz > 215.0) break;
                        if (lpk.snr >= 2.60) maxLow215Pk = std::max(maxLow215Pk, lpk.amplitude);
                    }
                    if (hasConcurrentUpperTone || thudDominatedActionKnock ||
                        postTrebleReleaseTail || staleLongWindowKnockGhost) {
                        c = SwipeCandidate{};
                        continue;
                    }
                    if (maxLow215Pk >= cP0Amp * 1.35) {
                        double prevMidHiScore = 0.0;
                        for (int ds = -1; ds <= 1; ++ds) {
                            const int ps = s + ds;
                            if (ps >= 1 && ps <= hop.nActiveVoices) {
                                const auto pidx = static_cast<std::size_t>(ps);
                                if (prevTrebleAge_[pidx] > 0 && prevTrebleCandHz_[pidx] >= 880.0 &&
                                    std::abs(cents(c.hz, prevTrebleCandHz_[pidx])) <= 24.0) {
                                    prevMidHiScore = std::max(prevMidHiScore, prevTrebleCandScore_[pidx]);
                                }
                            }
                        }
                        nextTrHz[idx] = c.hz;
                        nextTrScore[idx] = std::min(c.score, 2.25);
                        nextTrAge[idx] = 1u;
                        if (prevMidHiScore <= 0.0) {
                            c.score = std::min(c.score, hop.strongMode ? 1.74 : 1.54);
                            continue;
                        }
                    }
                }
            }
        }
        if (!c.valid || c.hz <= 1150.0) continue;
        const PeakFrame& hiFrame = (hop.fromShortTreble[idx] && hop.shortTreblePeaks.has_value())
            ? *hop.shortTreblePeaks
            : *hop.activeMonoPeaks;
        const Fit hi2 = fitAt(c.hz, hiFrame, 3);
        const double p0AmpEarly = hi2.peaks[0] ? hi2.peaks[0]->amplitude : 0.0;
        const double p0SnrEarly = hi2.peaks[0] ? hi2.peaks[0]->snr : 0.0;
        const bool hasMain2fAnchor = (hi2.peaks[1] && hi2.peaks[1]->snr >= 3.30 &&
                                      hi2.peaks[1]->sharpness >= 0.48 &&
                                      p0AmpEarly > 0.0 && hi2.peaks[1]->amplitude >= p0AmpEarly * 0.05);
        const auto scVerify = (sidecarReady && hi2.peaks[0] && p0SnrEarly >= 3.60 && hi2.peaks[0]->sharpness >= 0.46)
            ? trebleSidecar_.verify(c.hz, p0SnrEarly, p0AmpEarly, hasMain2fAnchor)
            : TrebleHarmonicSidecar::VerifyResult{};
        bool hasMidSubHarm480to1160 = false;
        if (scVerify.verified) {
            for (int ls = 1; ls <= hop.nActiveVoices; ++ls) {
                const auto& lc = hop.stateObs[static_cast<std::size_t>(ls)];
                if (lc.valid && lc.hz >= 480.0 && lc.hz < c.hz * 0.60 && lc.score >= 1.22 &&
                    CausalPitchHmm::isUpperIntegerOvertone(c.hz, lc.hz)) {
                    hasMidSubHarm480to1160 = true;
                    break;
                }
            }
            if (c.hz >= 2300.0) {
                const double fHalf = c.hz * 0.5;
                const auto* pkHalf = nearestPeak(hiFrame, fHalf, std::max(hiFrame.bin * 1.35, fHalf * 0.022));
                if (pkHalf && pkHalf->snr >= 3.50 && pkHalf->sharpness >= 0.48 &&
                    pkHalf->amplitude >= p0AmpEarly * 0.18) {
                    const double f3Half = fHalf * 3.0;
                    const auto* pk3Half = (f3Half <= hop.upperHz)
                        ? nearestPeak(hiFrame, f3Half, std::max(hiFrame.bin * 1.45, f3Half * 0.026))
                        : nullptr;
                    const bool has3HalfMain = (pk3Half && pk3Half->snr >= 3.00 && pk3Half->sharpness >= 0.44);
                    const bool hasOddSide = trebleSidecar_.hasOddHarmonicEvidence(
                        fHalf, std::max(1e-8, pkHalf->amplitude * 0.0020));
                    const bool isLiveOctaveCand = (hop.liveOctaveUpHz > 0.0 &&
                        std::abs(cents(c.hz, hop.liveOctaveUpHz)) <= 45.0);
                    const bool isLiveLegatoCand = (legatoSwitchHops_ > 0 && legatoTargetHz_ > 0.0 &&
                        std::abs(cents(c.hz, legatoTargetHz_)) <= 48.0);
                    if (!isLiveOctaveCand && !isLiveLegatoCand && (has3HalfMain || hasOddSide)) {
                        hasMidSubHarm480to1160 = true;
                        if (pkHalf->coherence >= 0.52 && pkHalf->amplitude >= p0AmpEarly * 0.24 &&
                            !(hmm_.isVoiced() && std::abs(cents(c.hz, hmm_.activeHz_)) <= 60.0)) {
                            c = SwipeCandidate{};
                            continue;
                        }
                    }
                }
            }
        }
        const bool hasSidecarOvertone = (scVerify.verified &&
                                         !hasMidSubHarm480to1160 &&
                                         !isTransientClickImpulse &&
                                         hiFrame.rawHiFlatness < 0.56 &&
                                         hop.activeMonoPeaks->bgNoiseRatio < (hop.strongMode ? 0.34 : 0.33));
        if (hop.strongMode && hop.fromShortTreble[idx] &&
            ((c.hz < 2300.0 && hop.activeMonoPeaks->bgNoiseRatio >= 0.29 &&
              !(c.hz >= 1950.0 && hasSidecarOvertone && hop.activeMonoPeaks->bgNoiseRatio < 0.34)) ||
             (hop.activeMonoPeaks->bgNoiseRatio >= 0.18 && hop.activeMonoPeaks->rawHiFlatness >= 0.55 &&
              hop.activeMonoPeaks->bandCleanRms(68.0, 250.0) < hop.activeMonoPeaks->bandCleanRms(280.0, 950.0) * 2.15 &&
              hop.activeMonoPeaks->bandCleanRms(280.0, 950.0) > hop.activeMonoPeaks->bandCleanRms(2000.0, hop.upperHz) * 1.15))) {
            c = SwipeCandidate{};
            continue;
        }
        const bool suspectHalfClick2f =
            (hi2.peaks[0] && hi2.peaks[1] &&
             (!hi2.peaks[2] || hi2.peaks[2]->snr < 2.65) &&
             ((hi2.peaks[1]->amplitude > hi2.peaks[0]->amplitude * 2.85) ||
              (hi2.peaks[1]->amplitude > hi2.peaks[0]->amplitude * 1.85 && hi2.peaks[0]->coherence < 0.55)));
        const bool hasOwn2f = (hiFrame.rawHiFlatness < 0.58 &&
                               !suspectHalfClick2f &&
                               hi2.peaks[1] && hi2.peaks[1]->snr >= 4.50 && hi2.peaks[1]->sharpness >= 0.55 &&
                               hi2.peaks[1]->coherence >= 0.60 &&
                               hi2.peaks[0] && hi2.peaks[0]->snr >= 4.40 &&
                               hi2.peaks[1]->amplitude >= hi2.peaks[0]->amplitude * 0.08);
        if (postLowReleaseTail && !hasOwn2f && !hasSidecarOvertone) {
            c = SwipeCandidate{};
            continue;
        }
        const bool isSameActiveTreble = (hmm_.isVoiced() && hmm_.activeHz_ >= 1145.0 &&
                                         std::abs(cents(c.hz, hmm_.activeHz_)) <= 65.0);
        if (isTransientClickImpulse && !hasOwn2f && !hasSidecarOvertone && !isSameActiveTreble) {
            c.score = std::min(c.score, hop.strongMode ? 1.74 : 1.54);
            continue;
        }
        if (!hmm_.isVoiced() && c.hz < 2300.0 &&
            (!hi2.peaks[0] ||
             (hi2.peaks[0]->amplitude < hop.baseGate * 0.48 && hiFrame.rawHiFlatness >= 0.44))) {
            c = SwipeCandidate{};
            continue;
        }
        if (hasSidecarOvertone && !suspectHalfClick2f) {
            const double scBonus = (scVerify.hitCount >= 2) ? 0.24 : 0.16;
            c.score += scBonus;
            c.clarity = std::max(c.clarity, (scVerify.hitCount >= 2) ? 0.78 : 0.74);
        }
        // Bypass Hop-2 wait on >=2300 Hz (D7..C8) ONLY when verified >4.8 kHz overtones give a decisive
        // crispHighRegisterPing score on Hop 1, while still engaging pendingCrispTrebleHop1 thud clearing!
        const bool verifiedHighCombHop1 =
            (!noisyHissEnv &&
             (!hop.strongMode || (hop.activeMonoPeaks->bgNoiseRatio < 0.27 && p0SnrEarly >= 6.20)) &&
             hasSidecarOvertone && !suspectHalfClick2f && c.hz >= 2300.0 &&
             (hop.onsetActive || hop.shortTrebleRestrike) &&
             c.score >= (hop.strongMode ? 2.16 : 2.02) && c.clarity >= 0.74 &&
             p0SnrEarly >= 5.50 &&
             ((scVerify.h2.valid && scVerify.h2.snr >= (hop.strongMode ? 5.30 : 5.00)) || scVerify.hitCount >= 2));
        const bool needTwoHopConfirm = (hop.strongMode && !verifiedHighCombHop1) ||
                                       ((c.hz >= 2300.0) && !verifiedHighCombHop1) ||
                                       (!hasOwn2f && !verifiedHighCombHop1) ||
                                       noisyHissEnv;
        if (!needTwoHopConfirm) {
            nextTrHz[idx] = c.hz;
            nextTrScore[idx] = c.score;
            nextTrAge[idx] = 1u;
            if (verifiedHighCombHop1) {
                if (!hmm_.isVoiced()) pendingCrispTrebleHop1 = true;
                if (hop.shortTrebleRestrike) {
                    c.score = std::max(c.score, 2.18);
                    hop.confirmedTrebleRestrike = true;
                }
            }
            continue;
        }
        const double rawCandScore = c.score;
        const double p0Coh = hi2.peaks[0] ? hi2.peaks[0]->coherence : 0.0;
        const double p0Snr = hi2.peaks[0] ? hi2.peaks[0]->snr : 0.0;
        double matchedPrevScore = 0.0;
        for (int ds = -1; ds <= 1; ++ds) {
            const int ps = s + ds;
            if (ps >= 1 && ps <= hop.nActiveVoices) {
                const auto pidx = static_cast<std::size_t>(ps);
                if (prevTrebleAge_[pidx] > 0 && prevTrebleCandHz_[pidx] > 1150.0 &&
                    std::abs(cents(c.hz, prevTrebleCandHz_[pidx])) <= 20.0) {
                    matchedPrevScore = std::max(matchedPrevScore, prevTrebleCandScore_[pidx]);
                }
            }
        }
        nextTrHz[idx] = c.hz;
        nextTrScore[idx] = rawCandScore;
        nextTrAge[idx] = 1u;  // Strictly consecutive hop-to-hop match (no dead-hop bridging!)
        const bool isContinuingActiveTreble =
            (hmm_.isVoiced() && hmm_.activeHz_ >= 1145.0 &&
             std::abs(cents(c.hz, hmm_.activeHz_)) <= 65.0);
        if (!isContinuingActiveTreble) {
            const bool shortPair = hop.confirmedLineHz > 0.0 && hop.fromShortTreble[idx] &&
                !suspectHalfClick2f && !hasMidSubHarm480to1160 &&
                std::abs(cents(c.hz, hop.confirmedLineHz)) <= 12.0;
            const bool coherentHop2 = ((matchedPrevScore > 0.0 || shortPair) && !isTransientClickImpulse &&
                                       (p0Coh >= 0.46 ||
                                        hasSidecarOvertone ||
                                        (p0Snr >= 7.2 && p0Coh >= 0.34 && hiFrame.rawHiFlatness < 0.56)));
            if (coherentHop2) {
                if (!hop.strongMode || (c.hz >= 2020.0 && hop.activeMonoPeaks->bgNoiseRatio < 0.29) ||
                    (hop.strongMode && c.hz < 2020.0 && !noisyHissEnv) ||
                    (hop.strongMode && hasSidecarOvertone && hop.activeMonoPeaks->bgNoiseRatio < 0.34)) {
                    c.score = std::max(c.score, 0.62 * matchedPrevScore + 0.52 * c.score);
                    if (shortPair && c.hz >= 2300.0 && p0Snr >= 5.20 && p0Coh >= 0.70 &&
                        hop.activeMonoPeaks->bgNoiseRatio < 0.24 && hiFrame.rawHiFlatness < 0.66) {
                        c.score = std::max(c.score, hop.strongMode ? 1.92 : 1.74);
                        c.clarity = std::max(c.clarity, 0.72);
                    }
                    if (matchedPrevScore >= 2.05 || hasSidecarOvertone) {
                        c.clarity = std::max(c.clarity, 0.76);
                    }
                    if ((hop.shortTrebleRestrike && p0Snr >= 4.8 && p0Coh >= 0.52) ||
                        (hop.shortTrebleRestrike && hasSidecarOvertone)) {
                        c.score = std::max(c.score, hop.strongMode ? 2.28 : 2.18);
                        hop.confirmedTrebleRestrike = true;
                    }
                }
            } else {
                if (!hmm_.isVoiced() && matchedPrevScore == 0.0 && rawCandScore >= 1.55 &&
                    !isTransientClickImpulse) {
                    pendingCrispTrebleHop1 = true;
                }
                c.score = std::min(c.score, hop.strongMode ? 1.74 : 1.54);
            }
        }
    }

    if (pendingCrispTrebleHop1 && (!hmm_.isVoiced() || hmm_.activeHz_ >= 880.0)) {
        // Prevent a simultaneous <500 Hz keybed thud or single-partial 880..1150 Hz mechanical impact knock
        // from hijacking Hop 1 while a crisp >1150 Hz treble strike awaits its Hop-2 confirmation (+23.8 ms)!
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& lc = hop.stateObs[static_cast<std::size_t>(s)];
            if (!lc.valid) continue;
            if (lc.hz < 500.0 && !(lc.clarity >= 0.88 && lc.score >= 3.10)) {
                lc = SwipeCandidate{};
            } else if (lc.hz >= 880.0 && lc.hz <= 1150.0 &&
                       !(hmm_.isVoiced() && std::abs(cents(lc.hz, hmm_.activeHz_)) <= 65.0)) {
                const Fit lcFit2 = fitAt(lc.hz, *hop.activeMonoPeaks, 2);
                const bool hasVerified2f =
                    (lcFit2.peaks[1] && lcFit2.peaks[1]->snr >= 3.50 &&
                     lcFit2.peaks[1]->amplitude >= (lcFit2.peaks[0] ? lcFit2.peaks[0]->amplitude * 0.12 : 0.0));
                if (!hasVerified2f) {
                    lc = SwipeCandidate{};
                }
            }
        }
    }
    if (hop.chromaticMode && ((!hmm_.isVoiced() && !hop.onsetActive && recentTrebleHoldHops_ > 0) || (hmm_.isVoiced() && hmm_.activeHz_ >= 880.0))) {
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& lc = hop.stateObs[static_cast<std::size_t>(s)];
            if (lc.valid && lc.hz < 220.0 && lc.clarity < 0.54) {
                lc = SwipeCandidate{};
            }
        }
    }
    if (!hmm_.isVoiced() && hop.activeMonoPeaks->bgNoiseRatio >= (hop.strongMode ? 0.18 : 0.22) &&
        hop.activeMonoPeaks->rawHiFlatness >= (hop.strongMode ? 0.57 : 0.60) &&
        hop.activeMonoPeaks->musicalRms > 1e-7 &&
        (hop.activeMonoPeaks->bandCleanRms(1150.0, hop.upperHz) >= hop.activeMonoPeaks->musicalRms * 0.19 ||
         (hop.strongMode && hop.activeMonoPeaks->rawHiFlatness >= 0.58))) {
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& fc = hop.stateObs[static_cast<std::size_t>(s)];
            if (fc.valid && fc.hz >= 65.0 && fc.hz < 450.0 && (hop.strongMode || fc.clarity < 0.79)) {
                const Fit cf8 = fitAt(fc.hz, *hop.activeMonoPeaks, 8);
                bool hasBuzzSb = false;
                const double pmBaseSnr = hop.strongMode ? 2.65 : 3.10;
                if (cf8.peaks[0] && cf8.peaks[0]->snr >= pmBaseSnr &&
                    cf8.peaks[1] && cf8.peaks[1]->snr >= pmBaseSnr &&
                    cf8.peaks[0]->amplitude >= cf8.peaks[1]->amplitude * 0.20) {
                    const Peak* hiCar = nullptr;
                    for (const auto& pk : hop.activeMonoPeaks->peaks) {
                        if (pk.hz < std::max(950.0, fc.hz * 5.0)) continue;
                        if (pk.hz > hop.upperHz) break;
                        if (pk.snr >= (hop.strongMode ? 3.40 : 4.20) && pk.amplitude >= cf8.peaks[0]->amplitude * 0.32 &&
                            (!hiCar || pk.amplitude > hiCar->amplitude)) {
                            hiCar = &pk;
                        }
                    }
                    if (hiCar) {
                        const double sbTol = std::max(hop.activeMonoPeaks->bin * 1.35, fc.hz * 0.032);
                        int sbHits = 0;
                        bool hM1 = false;
                        bool hP1 = false;
                        for (int m : {-2, -1, 1, 2}) {
                            const auto* sb = nearestPeak(*hop.activeMonoPeaks, hiCar->hz + m * fc.hz, sbTol);
                            if (sb && sb->snr >= (hop.strongMode ? 2.75 : 3.40) && sb->sharpness >= 0.41 &&
                                sb->amplitude >= hiCar->amplitude * 0.28) {
                                ++sbHits;
                                if (m == -1) hM1 = true;
                                if (m == 1) hP1 = true;
                            }
                        }
                        if (hM1 && hP1 && sbHits >= 3) hasBuzzSb = true;
                    }
                }
                int fiveRunCnt = 0;
                int upperRunCnt = 0;
                int coprimeCnt = 0;
                for (int hi = 0; hi < 8; ++hi) {
                    if (cf8.peaks[hi] && cf8.peaks[hi]->snr >= 2.80) {
                        if (hi < 5) ++fiveRunCnt;
                        if (hi >= 1) ++upperRunCnt;
                        if (hi == 4 || hi == 6) ++coprimeCnt;
                    }
                }
                const bool hasDenseBuzzComb =
                    (fiveRunCnt >= 5) ||
                    (upperRunCnt >= 5 && coprimeCnt >= 2 &&
                     cf8.peaks[1] && cf8.peaks[1]->snr >= 2.85 &&
                     cf8.peaks[2] && cf8.peaks[2]->snr >= 2.85);
                const bool strongMultiHarmExempt =
                    (hop.strongMode && fc.clarity >= 0.79 && cf8.peaks[1] && cf8.peaks[1]->snr >= 2.85);
                const bool hasGuitar2f3fLadder =
                    hasBuzzSb || strongMultiHarmExempt || hasDenseBuzzComb ||
                    (cf8.peaks[1] && cf8.peaks[1]->snr >= 3.10 &&
                     cf8.peaks[2] && cf8.peaks[2]->snr >= 3.10 &&
                     ((cf8.peaks[0] && cf8.peaks[0]->snr >= 2.60) ||
                      (cf8.peaks[3] && cf8.peaks[3]->snr >= 3.00)));
                if (!hasGuitar2f3fLadder) {
                    fc = SwipeCandidate{};
                }
            }
        }
    }
    if (!hmm_.isVoiced() && !hop.onsetActive && ctx_.ambientEnvRms_ > 0.0 &&
        hop.activeMonoPeaks->bgNoiseRatio >= 0.17 &&
        hop.activeMonoPeaks->musicalRms <= ctx_.ambientEnvRms_ * 1.52) {
        // Ambient-floor-relative zero-attack entry gate: stationary HVAC/motor spurs sitting inside
        // the idle room envelope without an attack jump cannot transition Unvoiced -> Voiced!
        const double reqIdleScore = hop.strongMode ? 2.48 : 2.32;
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& ic = hop.stateObs[static_cast<std::size_t>(s)];
            if (ic.valid && !(ic.score >= reqIdleScore && ic.clarity >= 0.80)) {
                ic.score = std::min(ic.score, hop.strongMode ? 1.74 : 1.54);
            }
        }
    }
    prevTrebleCandHz_ = nextTrHz;
    prevTrebleCandScore_ = nextTrScore;
    prevTrebleAge_ = nextTrAge;
}

}  // namespace model110::detail
