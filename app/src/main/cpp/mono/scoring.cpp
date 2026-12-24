#include "mono/mono_engine.hpp"

namespace model110::detail {

// A strong, isolated high partial alone says nothing about a lower
// fundamental. Require other resolved modes that are not explained by
// any single upper note. Do not count two bins of one partial twice.
static bool hasSeparateModes(const Fit& fit, double root, double strongest,
                             double bin, bool continuing) noexcept {
    if (bin > root * 0.12 || strongest <= 0.0) return false;
    unsigned orders = 0;
    int count = 0;
    int top = 0;
    double best = 0.0;
    int resolved = 0;
    for (std::size_t i = 0; i < fit.peaks.size(); ++i) {
        const auto* p = fit.peaks[i];
        if (!p || p->snr < 2.55 || p->sharpness < 0.34 ||
            p->amplitude < strongest * 0.065) continue;
        const int k = static_cast<int>(i) + 1;
        const double ratio = p->hz / (root * k);
        if (ratio < 0.989 || ratio > 1.017) continue;
        if (p->amplitude > best) { best = p->amplitude; top = k; }
        if (p->snr >= 6.0 && p->sharpness >= 0.55) ++resolved;
        orders |= 1u << i;
        ++count;
    }
    if (resolved < (continuing ? 2 : 3)) return false;
    if (top < 5 || best < strongest * 0.55 || count < (continuing ? 3 : 4)) return false;
    for (int d = 2; d <= top; ++d) {
        if (top % d) continue;
        int independent = count;
        for (int k = d; k <= static_cast<int>(fit.peaks.size()); k += d)
            if (orders & (1u << (k - 1))) --independent;
        if (independent < 2) return false;
    }
    return true;
}

void MonoEngine::evaluateSwipeCandidates(const NsdfResult& nsdf,
                             const PeakFrame& peaks,
                             double lowerHz,
                             double upperHz,
                             double baseGate,
                             bool onsetActive,
                             std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1>& outStates,
                             double confirmedLineHz,
                             double liveOctaveUpHz,
                             double legatoTargetHz) const {
    for (auto& s : outStates) s = SwipeCandidate{};
    if (peaks.spectralRms <= 1e-9) return;

    SeedPool rawPool{};
    const std::size_t rawCnt = collectSeeds(nsdf, peaks, lowerHz, upperHz, rawPool);

    const bool strongMode = (ctx_.config_.noiseSuppression == NoiseSuppression::strong);
    const bool isMic = (ctx_.config_.inputProfile == InputProfile::mic);
    const double prevHz = (hmm_.isVoiced() && lockIn_.isActive() && lockIn_.maxConfidence() >= 0.46)
        ? lockIn_.carrierF0()
        : (hmm_.isVoiced() ? hmm_.activeHz_ : 0.0);
    const double lingerOldHz = (hmm_.prevNoteHops_ > 0) ? hmm_.prevNoteHz_ : 0.0;
    auto matchesLingeringNoteHarmonic = [&](double fTest, double candHz, bool candIsActiveCont,
                                            double subPkAmp = 0.0, double cand1fAmp = 0.0, int candUpperHarms = 1) noexcept -> bool {
        // Never exempt the old string we just switched away from (prevents onset ping-pong bounce-back!)
        if (lingerOldHz > 0.0 && std::abs(cents(candHz, lingerOldHz)) <= 65.0) {
            return false;
        }
        if (onsetActive && !candIsActiveCont && prevHz > 0.0 && std::abs(cents(candHz, prevHz)) > 65.0) {
            if (candHz > 1150.0 && candUpperHarms == 0 &&
                CausalPitchHmm::isUpperIntegerOvertone(candHz, prevHz) &&
                cand1fAmp > 0.0 && subPkAmp >= cand1fAmp * 0.10) {
                return false;
            }
            const double r = std::round(fTest / prevHz);
            if (r >= 1.0 && r <= 12.0 && std::abs(cents(fTest, prevHz * r)) <= 42.0) return true;
        }
        if (candIsActiveCont && lingerOldHz > 0.0 && std::abs(cents(candHz, lingerOldHz)) > 65.0) {
            const double r = std::round(fTest / lingerOldHz);
            if (r >= 1.0 && r <= 12.0 && std::abs(cents(fTest, lingerOldHz * r)) <= 42.0) return true;
        }
        return false;
    };
    const double fullNormDenom = std::max(1e-9, peaks.spectralRms * 1.41421356);
    const double musNormDenom = (peaks.musicalRms > 1e-8)
        ? std::max(1e-9, peaks.musicalRms * 1.41421356)
        : fullNormDenom;

    // Pre-identify dominant isolated >1150 Hz treble sinusoid (if any) to veto 1/5..1/68 NSDF subharmonic chimeras
    // (f_treble / M landing in the bass/midrange for M = 5..68, e.g. E6 / 13 -> G#2) even over loud <360 Hz keybed thuds!
    double isoTrebleHz = 0.0;
    double isoTrebleAmp = 0.0;
    int isoMidOvertones = 0;
    if (isMic && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0) {
        double bestTrScore = 0.0;
        for (const auto& pk : peaks.peaks) {
            if (pk.hz <= 1150.0 || pk.hz > upperHz) continue;
            if (pk.snr >= 3.85 && pk.sharpness >= 0.58 && (pk.coherence >= 0.52 || (onsetActive && pk.snr >= 5.2))) {
                const double sc = pk.snr * (0.4 + 0.6 * pk.sharpness);
                if (sc > bestTrScore) {
                    bestTrScore = sc;
                    isoTrebleHz = pk.hz;
                    isoTrebleAmp = pk.amplitude;
                }
            }
        }
        if (isoTrebleHz > 1150.0) {
            const double midCeil = std::min(1100.0, isoTrebleHz * 0.86);
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < 360.0) continue;
                if (pk.hz > midCeil) break;
                if (pk.snr >= 3.00 && pk.sharpness >= 0.45 && pk.amplitude >= isoTrebleAmp * 0.055) {
                    ++isoMidOvertones;
                }
            }
        }
    }

    double pureUpperNoteHz = 0.0;
    double pureUpperNoteAmp = 0.0;
    if (isMic && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0) {
        double bestPureSc = 0.0;
        for (const auto& pk : peaks.peaks) {
            if (pk.hz < 740.0 || pk.hz > upperHz) continue;
            const bool qualPureHi = (pk.snr >= 5.20 && pk.sharpness >= 0.54 &&
                                     (pk.coherence >= 0.48 || (onsetActive && pk.snr >= 6.80))) ||
                                    (pk.hz >= 1150.0 && pk.snr >= 3.85 && pk.sharpness >= 0.58 && pk.coherence >= 0.55);
            if (!qualPureHi ||
                pk.amplitude < std::max(baseGate * 0.40, peaks.musicalStrongest * 0.08)) {
                continue;
            }
            bool hasLowerSubRoot = false;
            for (int divK : {2, 3, 4, 5}) {
                const double subF = pk.hz / static_cast<double>(divK);
                if (subF < 185.0) continue;
                const auto* subPk = nearestPeak(peaks, subF, std::max(peaks.bin * 1.25, subF * 0.024));
                if (subPk && subPk->snr >= 3.20 && subPk->sharpness >= 0.42 &&
                    subPk->amplitude >= pk.amplitude * 0.12 &&
                    !(pk.hz >= 1850.0 && subPk->hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, subPk->hz, pk.hz))) {
                    hasLowerSubRoot = true;
                    break;
                }
            }
            if (hasLowerSubRoot) continue;
            const double pSc = pk.amplitude * std::min(24.0, pk.snr);
            if (pSc > bestPureSc) {
                bestPureSc = pSc;
                pureUpperNoteHz = pk.hz;
                pureUpperNoteAmp = pk.amplitude;
            }
        }
    }

    double highBandStrongest950 = 0.0;
    if (isMic && upperHz > 1150.0) {
        for (const auto& pk : peaks.peaks) {
            if (pk.hz < 950.0) continue;
            if (pk.hz > upperHz) break;
            if (pk.snr >= 2.60) highBandStrongest950 = std::max(highBandStrongest950, pk.amplitude);
        }
    }

    double bestMultiHarmLowScore = 0.0;
    // 2. Score every hypothesis uniformly with SWIPE' prime-comb minus inter-harmonic valley kernel
    for (std::size_t idx = 0; idx < rawCnt; ++idx) {
        const double seedF = rawPool[idx];
        const std::size_t fitCount = (seedF < 165.0) ? maxHarmonics : 12;
        const Fit initialFit = fitAt(seedF, peaks, fitCount);

        const bool has1fSeed = (initialFit.peaks[0] && initialFit.peaks[0]->snr >= 2.35);
        const bool pllBackedCont = (hmm_.isVoiced() && hmm_.voicedHops_ >= 4 && !onsetActive &&
                                    prevHz > 0.0 && std::abs(cents(seedF, prevHz)) <= 62.0 &&
                                    lockIn_.isActive() && lockIn_.maxConfidence() >= 0.46 &&
                                    !lockIn_.hasPartialSurge() &&
                                    ((initialFit.peaks[1] && initialFit.peaks[1]->snr >= 2.35) ||
                                     (initialFit.peaks[2] && initialFit.peaks[2]->snr >= 2.35) ||
                                     (initialFit.peaks[3] && initialFit.peaks[3]->snr >= 2.35)));
        if (!has1fSeed && !hasUnitHarmonicGcd(initialFit.evidence) && !pllBackedCont) {
            continue;
        }

        const double lagClarSeed = nsdf_.clarityNearHz(nsdf, seedF, 48.0);
        double refinedHz = seedF;
        if (initialFit.snrCount >= 1 || has1fSeed) {
            const bool sameAsTracked = (prevHz > 0.0 && std::abs(cents(seedF, prevHz)) <= 62.0);
            const double useAlphaB = (sameAsTracked && fletcher_.seeded) ? fletcher_.alphaB : -1.0;
            const double oldAdjRef = (prevHz > 0.0 && (!sameAsTracked || onsetActive))
                ? prevHz
                : ((lingerOldHz > 0.0) ? lingerOldHz : ((hmm_.releaseAnchorHops_ > 44u) ? hmm_.releaseAnchorHz_ : 0.0));
            Fit estFit = initialFit;
            bool strippedOverlap1f = false;
            const bool isVerifiedBassWholetone = (legatoTargetHz >= 91.0 && seedF >= 91.0 &&
                std::abs(cents(seedF, legatoTargetHz)) <= 48.0);
            if ((!sameAsTracked || onsetActive || isVerifiedBassWholetone) &&
                (seedF >= 95.0 || isVerifiedBassWholetone) && oldAdjRef > 0.0) {
                const double adjSepC = std::abs(cents(seedF, oldAdjRef));
                const double adjSepHz = std::abs(seedF - oldAdjRef);
                const double minCleanSepHz = std::max(22.5, peaks.bin * 3.8);
                if (((adjSepC > 36.0 && adjSepC <= 145.0 && seedF >= 95.0) ||
                     (adjSepC >= 165.0 && adjSepC <= 235.0 && (seedF >= 120.0 || isVerifiedBassWholetone))) &&
                    adjSepHz < minCleanSepHz) {
                    Fit wideUpperFit = estFit;
                    int cleanUpperCnt = 0;
                    for (std::size_t hk = 1; hk < std::min<std::size_t>(8, fitCount); ++hk) {
                        const double ord = static_cast<double>(hk + 1);
                        if (ord * adjSepHz < minCleanSepHz) continue;
                        const Peak* pkU = wideUpperFit.peaks[hk];
                        if (!pkU) {
                            const double expHk = seedF * ord;
                            if (expHk < upperHz) {
                                // 1f mainlobe pull can bias seedF by up to 28c toward oldAdjRef; search 44c (0.026)
                                // strictly on the non-oldAdjRef side so separated 2f..8f of the new semitone are recovered!
                                const auto* candPk = nearestPeak(peaks, expHk, std::max(peaks.bin * 1.1, expHk * 0.026));
                                if (candPk && std::abs(cents(candPk->hz / ord, oldAdjRef)) >= 72.0) {
                                    pkU = candPk;
                                    wideUpperFit.peaks[hk] = candPk;
                                }
                            }
                        }
                        if (pkU && pkU->snr >= 2.75 && pkU->sharpness >= 0.36) {
                            ++cleanUpperCnt;
                            if (pkU->snr >= 3.80 && pkU->sharpness >= 0.46) ++cleanUpperCnt;
                        }
                    }
                    if (cleanUpperCnt >= 2) {
                        estFit = wideUpperFit;
                        strippedOverlap1f = true;
                        for (std::size_t hk = 0; hk < fitCount; ++hk) {
                            if (static_cast<double>(hk + 1) * adjSepHz < minCleanSepHz) {
                                estFit.peaks[hk] = nullptr;
                            }
                        }
                    }
                }
            }
            const double effEstAlphaB = strippedOverlap1f ? 0.0 : useAlphaB;
            const double phaseEst = estimateHz(estFit, nullptr, effEstAlphaB);
            if (std::abs(cents(phaseEst, seedF)) <= 42.0) {
                const double binsPerHarm = seedF / std::max(1e-6, peaks.bin);
                const bool dom1f = (initialFit.peaks[0] && initialFit.peaks[0]->amplitude >= peaks.strongest * 0.48);
                if (dom1f && seedF < 98.0 && ctx_.sustainHops_ < 16 && lagClarSeed >= 0.76 && binsPerHarm < 15.0) {
                    double nsdfHz = seedF;
                    for (const auto& km : nsdf.maxima) {
                        if (std::abs(cents(km.hz, seedF)) <= 40.0) { nsdfHz = km.hz; break; }
                    }
                    const double fillW = std::clamp((static_cast<double>(ctx_.sustainHops_) - 8.0) / 8.0, 0.0, 1.0);
                    refinedHz = nsdfHz * std::exp2((cents(phaseEst, nsdfHz) * fillW) / 1200.0);
                } else {
                    refinedHz = phaseEst;
                }
            }
        }
        if (refinedHz < lowerHz || refinedHz > upperHz) continue;

        double targetHz = 0.0;
        int matchedStr = -1;
        if (!resolveMonoTarget(refinedHz, targetHz, matchedStr)) continue;

        const Fit fit = fitAt(refinedHz, peaks, fitCount);
        const bool matchesLiveLegatoTarget = (legatoTargetHz > 0.0 &&
            std::abs(cents(refinedHz, legatoTargetHz)) <= 48.0);
        const bool candHasReal1fForOverlap = (fit.peaks[0] != nullptr &&
            fit.peaks[0]->snr >= 3.05 && fit.peaks[0]->amplitude >= baseGate * 0.26);
        const bool contForOverlap = (prevHz > 0.0 && std::abs(cents(refinedHz, prevHz)) <= 62.0);
        auto isExemptPassiveOverlapPeak = [&](double pkHz) noexcept -> bool {
            if (!candHasReal1fForOverlap) return false;
            if (matchesLiveLegatoTarget && prevHz > 0.0 &&
                matchesPassiveNoteHarmonic(pkHz, refinedHz, prevHz, 8)) {
                return true;
            }
            if (contForOverlap || matchesLiveLegatoTarget) {
                if (lingerOldHz > 0.0 && matchesPassiveNoteHarmonic(pkHz, refinedHz, lingerOldHz, 8)) {
                    return true;
                }
                for (const auto& sl : suppressedLegato_) {
                    if (sl.hops > 0 && sl.hz > 0.0 &&
                        matchesPassiveNoteHarmonic(pkHz, refinedHz, sl.hz, 8)) {
                        return true;
                    }
                }
            }
            return false;
        };
        double exemptHiTrebleBandSq = 0.0;
        double exemptHi815BandSq = 0.0;
        double exemptAbove1150Sq = 0.0;
        if (isMic && refinedHz >= 1850.0 && candHasReal1fForOverlap) {
            const double lo750k = std::max(750.0, refinedHz * 0.65);
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < lo750k) continue;
                if (pk.hz > 1145.0) break;
                if (isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz)) {
                    exemptHiTrebleBandSq += 0.56 * pk.amplitude * pk.amplitude;
                }
            }
        }
        if (isMic && refinedHz >= 880.0 && candHasReal1fForOverlap &&
            (matchesLiveLegatoTarget || contForOverlap)) {
            const double lo750 = std::max(750.0, refinedHz * 0.65);
            const double lo580 = std::max(580.0, refinedHz * 0.65);
            const double loAbv = std::max(1150.0, refinedHz * 1.18);
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < lo580) continue;
                if (pk.hz > upperHz) break;
                if (isExemptPassiveOverlapPeak(pk.hz)) {
                    const double pSq = 0.56 * pk.amplitude * pk.amplitude;
                    exemptHi815BandSq += pSq;
                    if (pk.hz >= lo750) exemptHiTrebleBandSq += pSq;
                    if (pk.hz >= loAbv) exemptAbove1150Sq += pSq;
                }
            }
        }
        const bool useMusicalBandRef = (isMic && refinedHz >= 65.0 && peaks.musicalStrongest > 1e-8);
        const double effStrongest = useMusicalBandRef ? peaks.musicalStrongest : peaks.strongest;
        const double effSpecRms = useMusicalBandRef ? std::max(1e-9, peaks.musicalRms) : peaks.spectralRms;
        const std::size_t maxK = (refinedHz < 165.0) ? std::min<std::size_t>(18, fitCount) : 10;
        const bool isHighTrebleMic = (useMusicalBandRef && refinedHz > 1150.0);
        const double bandLowHz = isHighTrebleMic ? std::max(1080.0, refinedHz * 0.82) : (useMusicalBandRef ? 65.0 : 14.0);
        const double bandHighHz = std::min(upperHz, refinedHz * (static_cast<double>(maxK) + 0.8));
        const double localCompHighHz = std::min(upperHz, refinedHz * 1.22);
        double maxOtherHiPeakAmp = 0.0;
        double hiDiscretePeakSq = 0.0;
        if (isHighTrebleMic) {
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < bandLowHz) continue;
                if (pk.hz > bandHighHz) break;
                if (isExemptPassiveOverlapPeak(pk.hz)) continue;
                if (pk.snr >= 2.35 && pk.sharpness >= 0.38) {
                    if (pk.hz <= localCompHighHz || std::abs(cents(pk.hz, refinedHz * 2.0)) <= 55.0) {
                        hiDiscretePeakSq += 0.5 * pk.amplitude * pk.amplitude;
                    }
                    if (pk.hz <= localCompHighHz &&
                        std::abs(cents(pk.hz, refinedHz)) > 48.0 &&
                        std::abs(cents(pk.hz, refinedHz * 2.0)) > 55.0 &&
                        pk.snr >= 2.75 && pk.sharpness >= 0.46) {
                        maxOtherHiPeakAmp = std::max(maxOtherHiPeakAmp, pk.amplitude);
                    }
                }
            }
        }
        const double gapFloor950 = (refinedHz < 1650.0) ? (highBandStrongest950 * 0.28) : 0.0;
        const double bandDenom = isHighTrebleMic
            ? std::max({1e-9, std::sqrt(hiDiscretePeakSq) * 1.41421356, gapFloor950,
                        baseGate * (strongMode ? ((refinedHz >= 2020.0) ? 0.38 : 0.54) : 0.36)})
            : std::max(1e-9, peaks.bandCleanRms(bandLowHz, bandHighHz) * 1.41421356);
        const double globalDenom = useMusicalBandRef ? musNormDenom : fullNormDenom;
        // Band-matched SWIPE' kernel normalization: prevents 1.7-2.2 kHz (21f+) bridge-pick spikes from starving 6E2,
        // and prevents 70-320 Hz mechanical piano keybed thuds (+30 dB) & broadband hammer clicks from starving D6..C8!
        const double normDenom = std::max(bandDenom, globalDenom * (isHighTrebleMic ? (strongMode ? ((refinedHz >= 2020.0) ? 0.0014 : 0.0026) : 0.0012) : 0.25));
        auto swipeRatio = [&](double a) noexcept -> double {
            if (a <= 0.0) return 0.0;
            return std::pow(a / normDenom, 0.74);
        };

        // Candidate's own 1f..10f band reference (floored gently at 4.2% of effStrongest):
        double candBandStrongest = std::max(baseGate * 1.20, effStrongest * 0.042);
        double fitMax1 = 0.0;
        double fitMax2 = 0.0;
        for (std::size_t i = 0; i < std::min<std::size_t>(10, fitCount); ++i) {
            if (fit.peaks[i] && fit.peaks[i]->snr >= 2.35) {
                const double a = fit.peaks[i]->amplitude;
                candBandStrongest = std::max(candBandStrongest, a);
                if (fit.peaks[i]->snr >= 2.45) {
                    if (a > fitMax1) {
                        fitMax2 = fitMax1;
                        fitMax1 = a;
                    } else if (a > fitMax2) {
                        fitMax2 = a;
                    }
                }
            }
        }
        // Prevent a single cabinet-resonant overtone (e.g. G1 3f = 147 Hz on <115 Hz small speakers)
        // from starving 2f & 5f..8f presence/upperHarmCnt when 4f and sibling harmonics have high SNR:
        double harmCountRef = candBandStrongest;
        if (isMic && refinedHz >= 26.0 && refinedHz < 53.0 && peaks.bgNoiseRatio < 0.24 &&
            fit.peaks[2] && fit.peaks[2]->snr >= 4.50 &&
            fitMax2 > 0.0 && fitMax1 > fitMax2 * 2.4) {
            harmCountRef = std::max({baseGate * 1.20, fitMax1 * 0.14, std::min(fitMax1, fitMax2 * 1.85)});
        }

        const double lagClarity = std::max(lagClarSeed, nsdf_.clarityNearHz(nsdf, refinedHz, 48.0));
        const double periodRet = (refinedHz <= 1150.0) ? nsdf_.retentionNearHz(nsdf, refinedHz, 52.0) : 0.96;

        const double harmRms = harmonicPowerRms(fit, std::min<std::size_t>(16, fitCount));
        const double rawPurity = harmRms / std::max(1e-9, peaks.rawSpectralRms);
        const double cleanPurity = harmRms / std::max(1e-9, effSpecRms);

        int tonalHarmCnt = 0;
        int glideHarmCnt = 0;
        int upperHarmCnt = 0;
        int lowUpperHarmCnt = 0;
        int low1to4HarmCnt = 0;
        int oddLowUpperCnt = 0;
        int primeHits = 0;
        int coprime6Hits = 0;  // Harmonics k >= 5 coprime to both 2 and 3 ({5, 7, 11, 13, 17, 19})
        int consecutiveSteps = 0;
        int curRun = 0;
        int maxConsecutiveRun = 0;
        bool prevPresent = false;
        double sharpWSum = 0.0, sharpWTot = 0.0;
        double fisherSum = 0.0;
        std::array<bool, maxHarmonics> harmPresent{};

        for (std::size_t i = 0; i < fitCount; ++i) {
            const int k = static_cast<int>(i + 1);
            const auto* pk = fit.peaks[i];
            const bool present = (pk && pk->snr >= 2.40 && pk->amplitude >= harmCountRef * 0.022 && pk->sharpness >= 0.36);
            harmPresent[i] = present;
            if (present) {
                curRun = prevPresent ? (curRun + 1) : 1;
                maxConsecutiveRun = std::max(maxConsecutiveRun, curRun);
                if (prevPresent) ++consecutiveSteps;
            } else {
                curRun = 0;
            }
            prevPresent = present;
            if (!present) continue;

            const double exW = std::clamp(pk->snr - 1.8, 0.0, 28.0);
            const double w = exW / std::sqrt(static_cast<double>(k));
            sharpWSum += pk->sharpness * w;
            sharpWTot += w;
            const double minUhSnr = (!strongMode && refinedHz < 74.8) ? 2.45 : 2.60;
            const double minUhAmp = (!strongMode && refinedHz < 74.8) ? 0.032 : 0.038;
            if (k <= 4 && pk->snr >= 2.45 && pk->sharpness >= 0.38 && pk->amplitude >= harmCountRef * 0.028) {
                ++low1to4HarmCnt;
            }
            if (k >= 2 && pk->snr >= minUhSnr && pk->amplitude >= harmCountRef * minUhAmp) {
                ++upperHarmCnt;
                if (k <= 5) {
                    ++lowUpperHarmCnt;
                    if ((k % 2) == 1) ++oddLowUpperCnt;
                }
            }
            if (k >= 5 && (k % 2) != 0 && (k % 3) != 0 && pk->snr >= 2.52 && pk->sharpness >= 0.39) {
                ++coprime6Hits;
            }
            if (pk->snr >= 2.58 && pk->sharpness >= 0.43 && pk->coherence >= 0.45) {
                ++tonalHarmCnt;
                if (k <= 13 && isPrimeOrUnitHarmonic(k)) ++primeHits;
            } else if (onsetActive && pk->snr >= 2.62 && pk->sharpness >= 0.36 && pk->coherence >= 0.20) {
                ++glideHarmCnt;
                if (k <= 13 && isPrimeOrUnitHarmonic(k)) ++primeHits;
            }
            if (pk->snr > 2.0) {
                const double ex = std::clamp(pk->snr - 2.0, 0.0, 30.0);
                const double effCoh = onsetActive ? std::max(0.55, pk->coherence) : pk->coherence;
                const double cq = effCoh * (0.35 + 0.65 * pk->sharpness);
                fisherSum += (ex * ex * cq * cq) / std::sqrt(static_cast<double>(k));
            }
        }

        if (onsetActive && upperHarmCnt >= 2 && hasUnitHarmonicGcd(fit.evidence)) {
            tonalHarmCnt += glideHarmCnt;
        }

        // Unified Broadband Consecutive Harmonic Ladder (applies seamlessly from C0 16.35 Hz through E2/A2/D3!):
        // - Strict sub-68 Hz ladder requires >=2 coprime (6n+-1) hits for >=4 run (or >=1 for >=5 run) to block room hum/dyads.
        // - Broadband >=68 Hz ladder accepts >=4 consecutive harmonics (with coprime hit or 2f..5f support) OR
        //   >=3 consecutive steps + >=2 prime hits + NSDF/multi-harmonic agreement (e.g. bright 6E2 2f,3f + 6f,7f,8f,9f!).
        const bool hasSubBassLadder =
            ((maxConsecutiveRun >= 4 && coprime6Hits >= 2) ||
             (maxConsecutiveRun >= 5 && coprime6Hits >= 1)) &&
            hasUnitHarmonicGcd(fit.evidence);
        const bool hasBroadbandLadder = hasSubBassLadder ||
            (refinedHz >= 68.0 && hasUnitHarmonicGcd(fit.evidence) &&
             ((maxConsecutiveRun >= 4 && (coprime6Hits >= 1 || lowUpperHarmCnt >= 2)) ||
              (maxConsecutiveRun >= 3 && coprime6Hits >= 1 && upperHarmCnt >= 3) ||
              (consecutiveSteps >= 3 && primeHits >= 2 && upperHarmCnt >= 4) ||
              (coprime6Hits >= 1 && upperHarmCnt >= 4 && lagClarity >= 0.58) ||
              (consecutiveSteps >= 1 && upperHarmCnt >= 3 && lagClarity >= 0.64)));

        // Parseval Subharmonic Power-Concentration Invariant:
        // Rejects passive sympathetic open-string ghosts (e.g. -28 dB 6E2 under 1E4 pluck where upper non-multiples == 0)
        // while NEVER killing a real bright string (e.g. 6E2 where 3f+9f resonate strongly alongside high-SNR 2f, 7f, 8f)!
        bool dominatedByUpperFundamental = false;
        double pow1to4 = 0.0;
        double pow2to5 = 0.0;
        double pow2to8 = 0.0;
        double maxSingle9to16Pow = 0.0;
        double powAll = 0.0;
        int mid2to6TonalCnt = 0;
        for (std::size_t i = 0; i < fitCount; ++i) {
            if (const auto* pk = fit.peaks[i]; pk && pk->snr >= 2.20) {
                const double p2 = pk->amplitude * pk->amplitude;
                powAll += p2;
                if (i < 4) pow1to4 += p2;
                if (i >= 1 && i < 5) pow2to5 += p2;
                if (i >= 1 && i < 8) pow2to8 += p2;
                if (i >= 8) maxSingle9to16Pow = std::max(maxSingle9to16Pow, p2);
                if (i >= 1 && i < 7 && pk->snr >= 2.60 && pk->sharpness >= 0.38 &&
                    pk->amplitude >= candBandStrongest * 0.038) {
                    ++mid2to6TonalCnt;
                }
            }
        }
        const double meanSharpness = (sharpWTot > 0.0) ? (sharpWSum / sharpWTot) : 0.0;
        const double p0Sharp = fit.peaks[0] ? fit.peaks[0]->sharpness : 0.0;
        const bool matchesLiveOctaveUp = (liveOctaveUpHz > 0.0 &&
            std::abs(cents(refinedHz, liveOctaveUpHz)) <= 45.0);
        const bool dyingHalfOfOctaveUp = (liveOctaveUpHz > 0.0 &&
            std::abs(cents(refinedHz, liveOctaveUpHz * 0.5)) <= 45.0);
        if (dyingHalfOfOctaveUp) continue;
        const bool confirmedLine = (confirmedLineHz > 0.0 && fit.peaks[0] &&
            fit.peaks[0]->hz == confirmedLineHz && std::abs(cents(refinedHz, confirmedLineHz)) <= 12.0) ||
            (matchesLiveOctaveUp && fit.peaks[0] && fit.peaks[0]->snr >= 5.0);
        const bool isActiveContinuation = (!dyingHalfOfOctaveUp && prevHz > 0.0 &&
            std::abs(cents(refinedHz, prevHz)) <= 62.0);

        if (!isActiveContinuation || onsetActive) {
            // Single high-order harmonic (9f..16f) monopoly check: rejects 1/9..1/16 subharmonic locks onto an upper-register tone
            // (>=65% of comb power concentrated in one 9f..16f partial with <18% across 2f..8f, unlike real A0..E3 bass strings!):
            // A bright isolated high partial is not a monopoly if a real
            // 1f and a resolved, consecutive low ladder are also present.
            const bool independentLowLadder =
                fit.peaks[0] && p0Sharp >= 0.36 && low1to4HarmCnt >= 3 && maxConsecutiveRun >= 5 &&
                mid2to6TonalCnt >= 4 && fit.peaks[0]->snr >= 3.25 &&
                fit.peaks[0]->amplitude >= candBandStrongest * 0.08;
            const bool canRescue = isMic && ctx_.config_.stringCount == 0 &&
                ctx_.config_.lockedTargetHz <= 0.0 && refinedHz < 260.0;
            const bool supported = canRescue && maxSingle9to16Pow > 0.45 * powAll &&
                hasSeparateModes(fit, refinedHz, peaks.strongest, peaks.bin, isActiveContinuation);
            if (!supported && isMic && refinedHz < 260.0 && powAll > 1e-16 && !independentLowLadder &&
                maxSingle9to16Pow >= powAll * 0.65 && pow2to8 < powAll * 0.18) {
                dominatedByUpperFundamental = true;
            }
            const bool emptyLow1to4 = (refinedHz >= 68.0 && (low1to4HarmCnt == 0 || pow1to4 < powAll * 0.020));
            for (int subM : {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}) {
                if (dominatedByUpperFundamental) break;
                if (refinedHz * static_cast<double>(subM) > upperHz) continue;
                double multPow = 0.0;
                double nonMultPow = 0.0;
                int highSnrNonMultAbove = 0;
                int highSnrNonMultTotal = 0;
                for (std::size_t i = 0; i < fitCount; ++i) {
                    const auto* pk = fit.peaks[i];
                    if (!pk || pk->snr < 2.20) continue;
                    const double p2 = pk->amplitude * pk->amplitude;
                    if (((i + 1) % static_cast<std::size_t>(subM)) == 0) {
                        multPow += p2;
                    } else {
                        nonMultPow += p2;
                        if (pk->snr >= 3.25 && pk->sharpness >= 0.44) {
                            ++highSnrNonMultTotal;
                            if (static_cast<int>(i + 1) > subM) ++highSnrNonMultAbove;
                        }
                    }
                }
                // Sympathetic open-string coupling cannot excite >=2 distinct non-multiple modes above subM*f0!
                const bool genuineOwnModes = (!emptyLow1to4 && highSnrNonMultTotal >= 3 && highSnrNonMultAbove >= 2);
                // Unmuted upward string switch onto an integer harmonic string (e.g. ringing 5A2 -> freshly plucked 1E4 = 3*5A2):
                const auto* subRootPk = (static_cast<std::size_t>(subM - 1) < fitCount)
                    ? fit.peaks[static_cast<std::size_t>(subM - 1)]
                    : nullptr;
                const bool unmutedUpperStringPluck = (isActiveContinuation && ctx_.hardOnsetHops_ > 0 &&
                                                      hmm_.voicedHops_ >= 18 && subM <= 4 &&
                                                      subRootPk && subRootPk->amplitude >= effStrongest * 0.38 &&
                                                      multPow > 1e-16 && nonMultPow < multPow * 0.11);
                const bool emptyMid2to5UnderHighSub = (isMic && subM >= 6 && refinedHz >= 64.0 && refinedHz < 210.0 &&
                                                       upperHarmCnt <= 2 && pow2to5 < powAll * 0.06 && mid2to6TonalCnt == 0);
                const double nonMultCeil = emptyMid2to5UnderHighSub ? 0.32 : (emptyLow1to4 ? 0.16 : 0.0095);
                if (unmutedUpperStringPluck || (!supported && !genuineOwnModes && multPow > 1e-16 && nonMultPow < multPow * nonMultCeil)) {
                    dominatedByUpperFundamental = true;
                    break;
                }
            }
        }
        // Universal Coprime Fractional-Comb Veto for <66 Hz fundamentals (A0..C2) played through band-limited (<115 Hz) speakers
        // (preventing 2f/3f/4f overtone locks such as E1 -> B2 or F1 -> C3 when 1f..2f are rolled off):
        // Even when 1f & 2f are attenuated <-36 dB by speaker roll-off and 6f/9f/12f give 3f its own upperHarmCnt>=2,
        // the presence of >=3 non-multiple harmonics k*(f_cand/M) (k % M != 0) including at least one prime k in {5,7,11}
        // coprime to M proves mathematical period f0 = f_cand / M (impossible for a single note or {2,3}/{3,4} dyad!).
        const bool isSmoothPegGlide = (!onsetActive && prevHz > 0.0 && std::abs(cents(refinedHz, prevHz)) <= 96.0);
        if (!dominatedByUpperFundamental && isMic && (!isActiveContinuation || onsetActive) &&
            !isSmoothPegGlide && refinedHz >= 54.0 && refinedHz <= 160.0) {
            const double p0AmpFrac = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
            if (p0AmpFrac > 1e-9) {
                const bool coarseFrac = (peaks.bin > 4.0);
                for (int divM : {2, 3, 4, 5}) {
                    const double f0Sub = refinedHz / static_cast<double>(divM);
                    const bool extHalfOct = (divM == 2 && f0Sub >= 42.8 && f0Sub <= 70.0);
                    if (f0Sub < 26.0 || (divM == 2 ? (f0Sub > 38.0 && !extHalfOct) : (f0Sub > 53.0))) continue;
                    if (extHalfOct && (!fit.peaks[0] || fit.peaks[0]->snr < 2.60 ||
                                       p0AmpFrac < candBandStrongest * 0.22 ||
                                       repeatingLineWave(50.0) || repeatingLineWave(60.0))) continue;
                    int nonMultHits = 0;
                    int coprimePrimeHits = 0;
                    int strongCoprimeHits = 0;
                    bool hasUnitStep = false;
                    double k2Amp = 0.0;
                    double k3Amp = 0.0;
                    double k4Amp = 0.0;
                    bool k3TightLocked = false;
                    bool k24TightLocked = true;
                    bool hitK[13] = {};
                    for (int m = 1; m * divM <= 12; ++m) {
                        const auto* mPk = (static_cast<std::size_t>(m - 1) < fitCount)
                            ? fit.peaks[static_cast<std::size_t>(m - 1)]
                            : nullptr;
                        if (m == 1 || (mPk && mPk->snr >= 2.55)) {
                            hitK[m * divM] = true;
                        }
                    }
                    const int kStart = extHalfOct ? 1 : 2;
                    for (int k = kStart; k <= 12; ++k) {
                        if ((k % divM) == 0) continue;
                        const double fk = f0Sub * static_cast<double>(k);
                        if (fk >= upperHz) break;
                        const double tol = extHalfOct
                            ? std::max(peaks.bin * (coarseFrac ? 0.34 : 0.28), fk * (coarseFrac ? 0.0125 : 0.0078))
                            : std::max(peaks.bin * (coarseFrac ? 0.46 : 0.38), fk * (coarseFrac ? 0.018 : 0.012));
                        const auto* pk = nearestPeak(peaks, fk, tol);
                        if (!pk) continue;
                        const double minRelFrac = (divM == 3) ? 0.0032 : (extHalfOct ? 0.012 : 0.009);
                        const double refFracAmp = std::max(p0AmpFrac, candBandStrongest * 0.45);
                        if (pk->snr < (coarseFrac ? 2.55 : 2.75) ||
                            pk->sharpness < (coarseFrac ? 0.34 : 0.38) ||
                            pk->amplitude < std::max(baseGate * 0.24, refFracAmp * minRelFrac)) {
                            continue;
                        }
                        if (extHalfOct && std::abs(cents(pk->hz, fk)) > (coarseFrac ? 21.0 : 13.5)) {
                            continue;
                        }
                        if (prevHz >= 75.0 && fit.peaks[0] && fit.peaks[0]->snr >= 2.40 &&
                            matchesLingeringNoteHarmonic(pk->hz, refinedHz, isActiveContinuation,
                                                         pk->amplitude, p0AmpFrac, upperHarmCnt)) {
                            continue;
                        }
                        ++nonMultHits;
                        hitK[k] = true;
                        if (k == 2) {
                            k2Amp = pk->amplitude;
                            if (std::abs(cents(pk->hz, fk)) > (coarseFrac ? 26.0 : 14.0)) k24TightLocked = false;
                        } else if (k == 3) {
                            k3Amp = pk->amplitude;
                            k3TightLocked = true;
                        } else if (k == 4) {
                            k4Amp = pk->amplitude;
                            if (std::abs(cents(pk->hz, fk)) > (coarseFrac ? 24.0 : 14.0)) k24TightLocked = false;
                        }
                        const bool isCoprimePrime = ((k == 5 && divM != 5) || k == 7 || k == 11);
                        if (isCoprimePrime) {
                            ++coprimePrimeHits;
                            const double minStrongRel = (divM == 3) ? 0.0038 : 0.014;
                            if (pk->snr >= 2.50 && pk->amplitude >= std::max(p0AmpFrac, candBandStrongest * 0.45) * minStrongRel) {
                                ++strongCoprimeHits;
                            }
                        }
                    }
                    for (int k = 2; k < 12; ++k) {
                        if (hitK[k] && hitK[k + 1]) {
                            hasUnitStep = true;
                            break;
                        }
                    }
                    if (extHalfOct) {
                        const bool towering3fOver2f = (k3TightLocked && k3Amp >= p0AmpFrac * 1.35 && nonMultHits >= 2);
                        const bool fullOddHalfComb = (k3TightLocked && k3Amp >= p0AmpFrac * 0.22 &&
                                                      nonMultHits >= 3 && coprimePrimeHits >= 1);
                        if (towering3fOver2f || fullOddHalfComb) {
                            dominatedByUpperFundamental = true;
                            break;
                        }
                        continue;
                    }
                    // Speaker-rolled-off soft EP triad {2f, 3f, 4f} (e.g. soft G1 -> D3): 2f (<115 Hz) is present
                    // (ruling out {D3+G3}) yet rolled off >=2.4x below 4f (ruling out {G2+D3})!
                    const bool speakerCut234Triad = (divM == 3 && hitK[2] && hitK[4] && k24TightLocked &&
                                                     fit.peaks[0] && fit.peaks[0]->snr >= 3.00 &&
                                                     p0AmpFrac >= candBandStrongest * 0.35 &&
                                                     k4Amp >= p0AmpFrac * 0.08 && k2Amp > 0.0 &&
                                                     k4Amp >= k2Amp * 2.4);
                    // Two weak lines beside the fourth partial can simulate a
                    // lower comb during a window change. Preserve an established
                    // carrier only if the time-domain period independently agrees.
                    // A re-strike must keep the lower-root veto. Compare power
                    // with a disjoint, earlier block in the same input ring.
                    const auto fading = [&]() noexcept {
                        const std::size_t n = input_.hop_;
                        if (input_.end_ < 10 * n || 10 * n > ringSize) return false;
                        double recentPower = 0.0, priorPower = 0.0;
                        for (std::size_t j = 0; j < 3 * n; ++j) {
                            const auto i = input_.end_ - 1 - j;
                            const double a = input_.ring_[i & (ringSize - 1)];
                            const double b = input_.ring_[(i - 7 * n) & (ringSize - 1)];
                            recentPower += a * a;
                            priorPower += b * b;
                        }
                        return recentPower < priorPower * 0.80;
                    };
                    const bool steadyFourth = divM == 4 && nonMultHits == 2 && isActiveContinuation &&
                        upperHarmCnt >= 3 &&
                        hmm_.voicedHops_ >= 6 && lockIn_.isActive() && lockIn_.maxConfidence() >= 0.80 &&
                        !lockIn_.hasPartialSurge() && nsdf.valid && nsdf.clarity >= 0.90 &&
                        std::abs(cents(nsdf.hz, refinedHz)) <= 15.0 &&
                        std::abs(cents(prevHz, refinedHz)) <= 15.0 && fading();
                    const bool strongAdjCoprimePair = hasUnitStep && strongCoprimeHits >= 1;
                    if ((nonMultHits >= 3 && coprimePrimeHits >= 1) ||
                        (nonMultHits >= 2 && strongAdjCoprimePair && !steadyFourth) ||
                        speakerCut234Triad) {
                        dominatedByUpperFundamental = true;
                        break;
                    }
                }
            }
        }
        // Guard 54..215 Hz on MIC against hollow electric-piano/bass 2f (octave), 3f (twelfth, +1.96c), and 4f overtone hijacks
        // when 1f is missing or attenuated below transducer roll-off (26.5..66 Hz fundamentals, A0..C2):
        // Real E2..G#3 notes have their own 2f/3f strobe rings lit and NEVER produce a 2/3*f or 3/4*f sub-partial!
        if (!dominatedByUpperFundamental && isMic && (!isActiveContinuation || onsetActive) &&
            !isSmoothPegGlide && refinedHz >= 54.0 && refinedHz <= 215.0) {
            const double p0AmpEp = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
            const bool hollowUpper =
                (upperHarmCnt == 0) ||
                (upperHarmCnt == 1 &&
                 (!fit.peaks[1] || fit.peaks[1]->amplitude < p0AmpEp * 0.20) &&
                 (!fit.peaks[2] || fit.peaks[2]->snr < 2.50));
            if (hollowUpper && p0AmpEp > 1e-9) {
                const bool coarse2048 = (peaks.bin > 4.0);
                const double minLock32 = coarse2048 ? -32.0 : -1.25;
                const double maxLock32 = coarse2048 ? 38.0 : 20.0;
                const double maxLock21 = coarse2048 ? 52.0 : 16.0;
                const auto findSubTone = [&](double targetSubHz) -> const Peak* {
                    if (targetSubHz < 26.0 || targetSubHz >= refinedHz * 0.92) return nullptr;
                    const double tol = std::max(peaks.bin * 0.48, targetSubHz * 0.028);
                    return nearestPeak(peaks, targetSubHz, tol);
                };
                // (a) Candidate is 3f (twelfth) of f0 = refinedHz / 3 in [26.5..66.0 Hz]: check 2f = (2/3)*refinedHz
                const double f0From3 = refinedHz / 3.0;
                if (f0From3 >= 26.5 && f0From3 <= 66.0) {
                    const auto* pk2OfBass = findSubTone(f0From3 * 2.0);
                    if (pk2OfBass && pk2OfBass->snr >= (coarse2048 ? 2.65 : 2.85) &&
                        pk2OfBass->sharpness >= (coarse2048 ? 0.36 : 0.44) &&
                        pk2OfBass->amplitude >= p0AmpEp * 0.09) {
                        const double cLock = cents(refinedHz / 3.0, pk2OfBass->hz * 0.5);
                        if (cLock >= minLock32 && cLock <= maxLock32) {
                            dominatedByUpperFundamental = true;
                        }
                    }
                }
                // (b) Candidate is 4f (double octave) of f0 = refinedHz / 4 in [26.5..53.0 Hz]: check 2f & 3f
                const double f0From4 = refinedHz / 4.0;
                if (!dominatedByUpperFundamental && f0From4 >= 26.5 && f0From4 <= 53.0) {
                    const auto* pk2OfBass = findSubTone(f0From4 * 2.0);
                    const auto* pk3OfBass = findSubTone(f0From4 * 3.0);
                    if (pk2OfBass && pk2OfBass->snr >= 2.75 && pk2OfBass->sharpness >= (coarse2048 ? 0.36 : 0.42) &&
                        pk2OfBass->amplitude >= p0AmpEp * 0.08 &&
                        pk3OfBass && pk3OfBass->snr >= 2.75 && pk3OfBass->sharpness >= (coarse2048 ? 0.36 : 0.42) &&
                        pk3OfBass->amplitude >= p0AmpEp * 0.08) {
                        dominatedByUpperFundamental = true;
                    }
                }
                // (c) Candidate is hollow 2f (octave, upperHarmCnt == 0) of f0 = refinedHz / 2 in [26.5..65.5 Hz]
                const double f0From2 = refinedHz * 0.5;
                if (!dominatedByUpperFundamental && upperHarmCnt == 0 &&
                    f0From2 >= 26.5 && f0From2 <= 65.5 &&
                    !repeatingLineWave(50.0) && !repeatingLineWave(60.0)) {
                    const auto* pk1OfBass = findSubTone(f0From2);
                    const auto* pk3OfBass = nearestPeak(peaks, f0From2 * 3.0,
                                                        std::max(peaks.bin * 0.48, f0From2 * 3.0 * 0.028));
                    const bool has3fHalf = (pk3OfBass && pk3OfBass->snr >= (coarse2048 ? 2.65 : 2.85) &&
                                            pk3OfBass->sharpness >= (coarse2048 ? 0.36 : 0.44) &&
                                            pk3OfBass->amplitude >= p0AmpEp * 0.08 &&
                                            cents(pk3OfBass->hz / 3.0, f0From2) >= minLock32 &&
                                            cents(pk3OfBass->hz / 3.0, f0From2) <= maxLock32);
                    bool coarse1fProminent = false;
                    if (coarse2048 && (!isActiveContinuation || onsetActive) &&
                        !(hmm_.activeHz_ >= 75.0 && !onsetActive)) {
                        if (peaks.cleanBins && peaks.cleanBinCount > 24 && peaks.bin > 0.0) {
                            const double amp1 = peaks.cleanAmpNearHz(f0From2, 0.045);
                            const std::size_t kLo = std::clamp<std::size_t>(
                                static_cast<std::size_t>(std::lround((f0From2 * 0.62) / peaks.bin)),
                                1, peaks.cleanBinCount - 1);
                            const std::size_t kMid = std::clamp<std::size_t>(
                                static_cast<std::size_t>(std::lround((f0From2 * 1.36) / peaks.bin)),
                                1, peaks.cleanBinCount - 1);
                            const double valLo = (*peaks.cleanBins)[kLo];
                            const double valMid = (*peaks.cleanBins)[kMid];
                            if (amp1 >= std::max(baseGate * 0.38, p0AmpEp * 0.052) &&
                                p0AmpEp >= amp1 * 1.45 &&
                                amp1 >= valLo * 2.60 && amp1 >= valMid * 2.00) {
                                coarse1fProminent = true;
                            }
                        }
                    }
                    const bool has1fOct = ((!isActiveContinuation || onsetActive) &&
                                           !(hmm_.activeHz_ >= 75.0 && !onsetActive) &&
                                           (coarse1fProminent ||
                                            (pk1OfBass && pk1OfBass->snr >= (coarse2048 ? 2.40 : 3.05) &&
                                             pk1OfBass->sharpness >= (coarse2048 ? 0.28 : 0.45) &&
                                             pk1OfBass->amplitude >= p0AmpEp * (coarse2048 ? 0.052 : 0.075) &&
                                             p0AmpEp >= pk1OfBass->amplitude * 1.45 &&
                                             std::abs(cents(f0From2, pk1OfBass->hz)) <= maxLock21)));
                    if (has3fHalf || has1fOct) {
                        dominatedByUpperFundamental = true;
                    }
                }
            }
        }
        if (!dominatedByUpperFundamental && isMic && !isActiveContinuation &&
            refinedHz >= 75.0 && refinedHz < 480.0) {
            // Evaluate 1f..15f subspace (strictly below 17f, where 2^(1/12) ~= 17/16 creates cross-semitone
            // coincidences 17*(f/3) ~= 6*f_adj and 17*(f/2) ~= 8*f_adj, while preserving bright 8f+9f bass strings!):
            double pow1to15 = 0.0;
            double mult3Pow1to15 = 0.0;
            double evenPow1to15 = 0.0;
            bool anyNon3In1to15 = false;
            bool anyOddIn1to15 = false;
            const std::size_t lim15 = std::min<std::size_t>(15, fitCount);
            for (std::size_t hi = 0; hi < lim15; ++hi) {
                const int kOrd = static_cast<int>(hi + 1);
                const auto* pkH = fit.peaks[hi];
                if (pkH && pkH->snr >= 2.20) {
                    const double pSq = pkH->amplitude * pkH->amplitude;
                    pow1to15 += pSq;
                    if ((kOrd % 3) == 0) mult3Pow1to15 += pSq;
                    if ((kOrd % 2) == 0) evenPow1to15 += pSq;
                }
                if (pkH && pkH->snr >= 2.45) {
                    if ((kOrd % 3) != 0 && kOrd != 1) anyNon3In1to15 = true;
                    if ((kOrd % 2) == 1) anyOddIn1to15 = true;
                }
            }
            if (fit.peaks[2] && fit.peaks[2]->snr >= ((refinedHz >= 260.0) ? 4.8 : 4.2)) {
                const double p1Sq = (fit.peaks[0] && fit.peaks[0]->snr >= 2.20)
                    ? (fit.peaks[0]->amplitude * fit.peaks[0]->amplitude)
                    : 0.0;
                const bool weakOrNo1f = (!fit.peaks[0] || fit.peaks[0]->snr < 2.45 ||
                                         (refinedHz >= 260.0 && p1Sq < mult3Pow1to15 * 0.08));
                if (weakOrNo1f && !anyNon3In1to15 && pow1to15 > 1e-16 && mult3Pow1to15 >= pow1to15 * 0.88) {
                    dominatedByUpperFundamental = true;
                }
            }
            if (!dominatedByUpperFundamental && fit.peaks[1] && fit.peaks[1]->snr >= 4.0) {
                if (!anyOddIn1to15 && pow1to15 > 1e-16 && evenPow1to15 >= pow1to15 * 0.90) {
                    dominatedByUpperFundamental = true;
                }
            }
        }
        // Guard >=880 Hz against 1/2 sub-octave false locks where broadband attack impact creates a weak or
        // low-coherence ripple at f/2 while 3*(f/2) is absent, preserving genuine off-axis fundamentals:
        if (!dominatedByUpperFundamental && (!isActiveContinuation || onsetActive) &&
            (refinedHz >= 1160.0 || (refinedHz >= 880.0 && peaks.bin > 8.0))) {
            const auto* p1 = fit.peaks[0];
            const auto* p2 = fit.peaks[1];
            const auto* p3 = fit.peaks[2];
            const bool missing3f = (!p3 || p3->snr < 2.55 || p3->amplitude < (p2 ? p2->amplitude * 0.09 : 0.0));
            const bool threeFInBand = (refinedHz * 3.0 <= upperHz * 0.98);
            const double min1fTo2fRatio = threeFInBand ? 0.30 : 0.16;
            const bool genuineSharp1f =
                (p1 && p1->snr >= 4.20 && p1->sharpness >= 0.55 &&
                 p1->amplitude >= (p2 ? p2->amplitude * min1fTo2fRatio : 0.0) &&
                 (!p2 || !missing3f || p2->amplitude <= p1->amplitude * 2.15 || p1->coherence >= 0.54));
            if (!genuineSharp1f && p2 && p2->snr >= 3.40 && p2->sharpness >= 0.54 && missing3f &&
                (!p1 || p2->amplitude > p1->amplitude * (threeFInBand ? 3.33 : 4.10) ||
                 (p1->coherence < 0.54 && p2->amplitude > p1->amplitude * 2.15))) {
                dominatedByUpperFundamental = true;
            }
        }
        if (dominatedByUpperFundamental) continue;
        // Periodic buzzing-string harmonic comb (lever/fret buzz on 55..480 Hz strings):
        // Once-per-period string contact against a fret or lever either populates a dense consecutive low-order
        // harmonic comb, or modulates a high metallic resonance into symmetric f_carrier +- m*f0 sidebands.
        bool hasPeriodicBuzzSidebands = false;
        const double bzBaseSnr = strongMode ? 2.65 : 3.10;
        const double bzCarSnr  = strongMode ? 3.40 : 4.20;
        const double bzSbSnr   = strongMode ? 2.75 : 3.40;
        if (isMic && refinedHz >= 55.0 && refinedHz < 480.0 &&
            fit.peaks[0] && fit.peaks[0]->snr >= bzBaseSnr && fit.peaks[0]->sharpness >= 0.40 &&
            (fit.peaks[0]->coherence >= 0.42 || onsetActive) &&
            fit.peaks[0]->amplitude >= effStrongest * 0.12 &&
            fit.peaks[1] && fit.peaks[1]->snr >= bzBaseSnr && fit.peaks[1]->sharpness >= 0.40 &&
            (fit.peaks[1]->coherence >= 0.42 || onsetActive) &&
            fit.peaks[1]->amplitude >= fit.peaks[0]->amplitude * 0.25 &&
            fit.peaks[0]->amplitude >= fit.peaks[1]->amplitude * 0.20) {
            const Peak* hiBuzzCarrier = nullptr;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < std::max(950.0, refinedHz * 5.0)) continue;
                if (pk.hz > upperHz) break;
                if (pk.snr >= bzCarSnr && pk.sharpness >= 0.42 &&
                    pk.amplitude >= fit.peaks[0]->amplitude * 0.32 &&
                    (!hiBuzzCarrier || pk.amplitude > hiBuzzCarrier->amplitude)) {
                    hiBuzzCarrier = &pk;
                }
            }
            if (hiBuzzCarrier) {
                const double sbTol = std::max(peaks.bin * 1.35, refinedHz * 0.032);
                int sbHits = 0;
                bool hitM1 = false;
                bool hitP1 = false;
                for (int m : {-2, -1, 1, 2}) {
                    const double fSb = hiBuzzCarrier->hz + static_cast<double>(m) * refinedHz;
                    if (fSb < 400.0 || fSb > upperHz) continue;
                    const auto* sb = nearestPeak(peaks, fSb, sbTol);
                    if (sb && sb->snr >= bzSbSnr && sb->sharpness >= 0.41 &&
                        (sb->coherence >= 0.42 || onsetActive) &&
                        sb->amplitude >= hiBuzzCarrier->amplitude * 0.28) {
                        ++sbHits;
                        if (m == -1) hitM1 = true;
                        if (m == 1) hitP1 = true;
                    }
                }
                if (hitM1 && hitP1 && sbHits >= 3) {
                    hasPeriodicBuzzSidebands = true;
                }
            }
        }
        // Reject <55 Hz MIC 1/3 or 1/4 subharmonic chimeras of buzzing 130..215 Hz strings
        // where 1f and 2f are both absent and only 3f (with 6f) or 4f (with 8f) carries the low spectrum
        // (preserving hollow A0..G1 bass notes which always carry 2f+3f+4f or consecutive 3f+4f+5f!):
        if (isMic && !isActiveContinuation && refinedHz >= 34.0 && refinedHz < 55.0 &&
            !hasSubBassLadder && maxConsecutiveRun < 5 &&
            (!fit.peaks[0] || fit.peaks[0]->snr < 2.30) &&
            (!fit.peaks[1] || fit.peaks[1]->snr < 2.30) &&
            (!fit.peaks[3] || fit.peaks[3]->snr < 2.40 || !fit.peaks[4] || fit.peaks[4]->snr < 2.40)) {
            continue;
        }
        const bool denseHighOrderBuzzRun =
            (strongMode && upperHarmCnt >= 7 && maxConsecutiveRun >= 6 && low1to4HarmCnt >= 2);
        const double bzLadSnr0 = strongMode ? 2.65 : 2.80;
        const double bzLadSnr12 = strongMode ? 2.75 : 2.85;
        const bool hasMultiHarmBuzzLadder =
            (((fit.peaks[0] && fit.peaks[0]->snr >= bzLadSnr0 && upperHarmCnt >= 4 && low1to4HarmCnt >= 3) ||
              (coprime6Hits >= 2 && upperHarmCnt >= 5 && low1to4HarmCnt >= 2) ||
              denseHighOrderBuzzRun) &&
             fit.peaks[1] && fit.peaks[1]->snr >= bzLadSnr12 &&
             fit.peaks[2] && fit.peaks[2]->snr >= bzLadSnr12 &&
             (denseHighOrderBuzzRun || (tonalHarmCnt >= 3 && mid2to6TonalCnt >= 3)) &&
             maxConsecutiveRun >= 4 &&
             hasUnitHarmonicGcd(fit.evidence) &&
             powAll > 1e-16 &&
             (denseHighOrderBuzzRun || (pow2to8 >= powAll * 0.14 && maxSingle9to16Pow < powAll * 0.58)));
        const auto* subOctaveCheck = (refinedHz >= 110.0)
            ? nearestPeak(peaks, refinedHz * 0.5, std::max(peaks.bin * 1.35, refinedHz * 0.018))
            : nullptr;
        const double p0BzAmp = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
        const bool is2fOfLowerString =
            (subOctaveCheck && subOctaveCheck->snr >= 3.20 && subOctaveCheck->sharpness >= 0.46 &&
             subOctaveCheck->coherence >= 0.48 &&
             subOctaveCheck->amplitude >= p0BzAmp * 0.35);
        const bool hasMetallicBuzzBand =
            (peaks.musicalRms >= baseGate * 4.2 &&
             peaks.bandCleanRms(1150.0, upperHz) >= peaks.musicalRms * 0.16 &&
             (peaks.bgNoiseRatio >= 0.18 || peaks.rawHiFlatness >= 0.44 || hasPeriodicBuzzSidebands));
        const bool hasBuzzingHarmonicComb =
            (isMic && refinedHz >= 55.0 && refinedHz < 480.0 &&
             !is2fOfLowerString && hasMetallicBuzzBand &&
             (hasPeriodicBuzzSidebands || hasMultiHarmBuzzLadder));
        if (isMic && !isActiveContinuation && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
            refinedHz < 900.0 && peaks.musicalRms > 1e-8) {
            const double trebleDomStart = std::max(1150.0, refinedHz * 4.5);
            if (!hasBuzzingHarmonicComb && trebleDomStart < upperHz) {
                const double trebleDomRms = peaks.bandCleanRms(trebleDomStart, upperHz);
                const double musPow = peaks.musicalRms * peaks.musicalRms;
                const double treblePow = trebleDomRms * trebleDomRms;
                // Real bright bass strings (like bridgeward 6E2 with 21f) have >=5 coherent harmonics below 1080 Hz;
                // pure piano F6..C8 strikes have >=72% power in one treble peak and <8% in candidate 1f..4f!
                if (treblePow >= musPow * 0.72 && pow1to4 < musPow * 0.08 &&
                    (tonalHarmCnt < 5 || upperHarmCnt < 5 || primeHits < 2)) {
                    continue;
                }
            }
            // Even when a heavy <360 Hz keybed thud dominates musPow (so treblePow/musPow < 0.72),
            // block 1/9..1/68 NSDF subharmonic chimeras (f_treble / M landing below 260 Hz)
            // whenever an isolated >1150 Hz sinusoid exists and the <260 Hz candidate lacks its own 2f+3f harmonic series!
            if (!hasBuzzingHarmonicComb && isoTrebleHz > 1150.0 && isoMidOvertones == 0 && refinedHz < 260.0 &&
                upperHarmCnt <= 1 && tonalHarmCnt <= 2) {
                const double divRatio = isoTrebleHz / std::max(1.0, refinedHz);
                const double nearDiv = std::round(divRatio);
                if (nearDiv >= 9.0 && nearDiv <= 68.0 && std::abs(divRatio - nearDiv) <= 0.035) {
                    continue;
                }
            }
            // Block isolated mechanical keybed/damper bottoming & release thuds in [64..210 Hz] (C2..G#3)
            // whenever a pure upper-register note (>=740 Hz, F#5..C8) is simultaneously ringing
            // and the low candidate lacks both a genuine 2f+3f harmonic pair and a >=3-overtone 2f..6f series!
            if (!hasBuzzingHarmonicComb && pureUpperNoteHz >= 740.0 && refinedHz >= 64.0 && refinedHz < 210.0 &&
                pureUpperNoteHz > refinedHz * 4.5) {
                int siblingSidebandCnt = 0;
                for (int step : {-2, -1, 1, 2}) {
                    const double sbHz = pureUpperNoteHz + static_cast<double>(step) * refinedHz;
                    if (sbHz < 160.0 || sbHz > upperHz) continue;
                    const auto* sbPk = nearestPeak(peaks, sbHz, std::max(peaks.bin * 1.35, refinedHz * 0.055));
                    if (sbPk && sbPk->snr >= 2.75 && sbPk->sharpness >= 0.40 &&
                        sbPk->amplitude >= pureUpperNoteAmp * 0.12) {
                        ++siblingSidebandCnt;
                    }
                }
                const bool hasSiblingSideband = (siblingSidebandCnt >= 1);
                if (!hasSiblingSideband) {
                    const double p0RefA = (fit.peaks[0] && fit.peaks[0]->snr >= 2.40) ? fit.peaks[0]->amplitude : (baseGate * 0.5);
                    const bool hasOdd135 = (fit.peaks[0] && fit.peaks[0]->snr >= 2.65) ||
                                           (fit.peaks[2] && fit.peaks[2]->snr >= 2.70) ||
                                           (fit.peaks[4] && fit.peaks[4]->snr >= 2.70);
                    const bool hasGenuine2fAnd3f =
                        (fit.peaks[1] && fit.peaks[1]->snr >= 3.00 && fit.peaks[1]->sharpness >= 0.42 &&
                         fit.peaks[1]->amplitude >= p0RefA * 0.08 &&
                         fit.peaks[2] && fit.peaks[2]->snr >= 2.85 && fit.peaks[2]->sharpness >= 0.40 &&
                         fit.peaks[2]->amplitude >= p0RefA * 0.06);
                    const double pureHiPow = pureUpperNoteAmp * pureUpperNoteAmp;
                    const bool hasRich2to8Series = (mid2to6TonalCnt >= 2 && hasOdd135 && powAll > 1e-16 &&
                                                    pow2to8 >= powAll * 0.18 && pow1to4 >= pureHiPow * 0.10);
                    if (!hasGenuine2fAnd3f && !hasRich2to8Series &&
                        pureUpperNoteAmp >= p0RefA * 0.20) {
                        continue;
                    }
                }
            }
        }

        // Bells and plucked bars can ring at inharmonic frequencies. Their strongest
        // line can remain phase-coherent even when the broadband autocorrelation
        // has no peak at its period. Require concentration in the uncleaned signal
        // as well, so subtracting the noise floor cannot create a qualifying tone.
        const auto* line = fit.peaks[0];
        const bool resonantLine = isMic && refinedHz >= 150.0 && refinedHz <= 1150.0 &&
            (prevHz <= 0.0 || isActiveContinuation || prevHz > refinedHz * 1.8) &&
            peaks.rawSpectralRms > baseGate * 2.0 &&
            line && line->snr >= 7.0 && line->amplitude >= effStrongest * 0.86 &&
            line->amplitude >= peaks.rawSpectralRms * 0.65 &&
            p0Sharp >= 0.48 &&
            line->coherence >= 0.64 && peaks.bgNoiseRatio < 0.22 &&
            std::abs(cents(refinedHz, line->hz)) <= 14.0 &&
            // Even a weak lower series can identify a resonant 2f or 3f.
            // Leave it to the normal harmonic comparison in that case.
            peaks.bandCleanRms(65.0, refinedHz * 0.82) < line->amplitude * 0.085 &&
            !(nsdf.valid && nsdf.clarity >= 0.60 && nsdf.hz < refinedHz * 0.75 &&
              CausalPitchHmm::isUpperIntegerOvertone(refinedHz, nsdf.hz));

        // Early in a pluck, a partially filled low-rate window broadens the
        // lobes of all its harmonics. Strong autocorrelation and several
        // phase-consistent partials can establish periodicity before they sharpen.
        const bool periodicAttack = isMic && strongMode && onsetActive && prevHz <= 0.0 &&
            refinedHz >= 80.0 && refinedHz <= 520.0 && line && line->snr >= 5.0 &&
            nsdf.valid && std::abs(cents(nsdf.hz, refinedHz)) <= 22.0 &&
            line->coherence >= 0.48 && line->amplitude >= effStrongest * 0.22 &&
            lagClarity >= 0.92 && periodRet >= 0.86 && rawPurity >= 0.48 &&
            fit.coherentCount >= 3 && fit.snrCount >= 3 && hasUnitHarmonicGcd(fit.evidence);

        // Physical Resonator & Open-Air Radiation Checks on MIC:
        if (isMic) {
            if (ctx_.weakWakeHops_ > 0 && !hmm_.isVoiced() && !resonantLine && !periodicAttack) {
                // Quiet attacks after digital silence may fill only part of
                // the FFT. Check an observed harmonic series or a concentrated
                // upper line before discarding a broad first observation.
                const bool resolved = ctx_.weakWakeHops_ <= 10u && line && line->snr >= 4.5 &&
                    line->coherence >= 0.50 && line->amplitude >= baseGate * 0.55 &&
                    peaks.bgNoiseRatio < 0.28;
                if (refinedHz <= weakStartLineHz) {
                    // A single overtone can dominate a bowed attack. Wait
                    // for the full series when the root is much weaker.
                    const bool periodicRoot = resolved && refinedHz >= 135.0 && p0Sharp >= 0.46 &&
                        (upperHarmCnt >= 2 || line->amplitude >= 0.60 * effStrongest) &&
                        nsdf.valid && std::abs(cents(nsdf.hz, refinedHz)) <= 36.0 &&
                        lagClarity >= 0.70 && cleanPurity >= 0.46 && meanSharpness >= 0.36 &&
                        upperHarmCnt >= 1 && tonalHarmCnt >= 2 && hasUnitHarmonicGcd(fit.evidence);
                    if (!periodicRoot && (tonalHarmCnt < 3 || upperHarmCnt < 2 || lagClarity < 0.54 ||
                        meanSharpness < 0.52 || cleanPurity < 0.68 || peaks.bgNoiseRatio > 0.30)) continue;
                } else if (p0Sharp < 0.66 || peaks.bgNoiseRatio > 0.30) {
                    if (!resolved || (refinedHz < 1800.0 && nsdf.valid && nsdf.clarity > 0.55 &&
                        nsdf.hz < 0.75 * refinedHz) || p0Sharp < 0.48 || line->amplitude < effStrongest * 0.50 ||
                        rawPurity < 0.38) continue;
                }
            }
            if (tonalHarmCnt == 0 && !isActiveContinuation && !resonantLine && !periodicAttack) continue;
            // Reject broadband handling/cloth/chair friction thumps & rubs across 65..450 Hz (C2..A4)
            // where intense HF friction coexists with weak NSDF and no periodic buzzing-string comb is present:
            const double fricBgReq  = strongMode ? 0.28 : 0.30;
            const double fricHflReq = strongMode ? 0.60 : 0.62;
            if (!isActiveContinuation && refinedHz >= 65.0 && refinedHz < 450.0 &&
                !hasSubBassLadder && !hasBuzzingHarmonicComb &&
                peaks.bgNoiseRatio >= fricBgReq && peaks.rawHiFlatness >= fricHflReq && lagClarity < 0.62 &&
                (cleanPurity < 0.52 || (strongMode && rawPurity < 0.28) ||
                 peaks.bandCleanRms(1150.0, upperHz) >= peaks.musicalRms * (strongMode ? 0.19 : 0.22))) {
                continue;
            }
            // Reject zero-attack broadband/motor noise coincidences lacking harmonic ladder support
            if (!isActiveContinuation && !onsetActive && refinedHz >= 150.0 && refinedHz <= 1150.0 &&
                !hasSubBassLadder && !hasBroadbandLadder && !hasBuzzingHarmonicComb) {
                if (peaks.bgNoiseRatio >= 0.28 && peaks.rawHiFlatness >= 0.48 && upperHarmCnt <= 2 &&
                    (lagClarity < 0.56 || cleanPurity < 0.42 || (strongMode && rawPurity < 0.24))) {
                    continue;
                }
                if (!resonantLine && refinedHz < 880.0 && upperHarmCnt <= 1 && tonalHarmCnt <= 2 && lagClarity < 0.46) {
                    continue;
                }
            }
            if (tonalHarmCnt <= 1 && fit.coherentCount <= 1 && !isActiveContinuation) {
                const auto* p0Single = fit.peaks[0];
                // Guard Strong mode against 1.80x floor-clipping turning a single low-Q broadband friction bump into fake cleanPurity>=0.50:
                if (strongMode && refinedHz < 880.0 && rawPurity < 0.25 && lagClarity < 0.84) {
                    continue;
                }
                const double rawHiBand815Rms = (refinedHz >= 880.0)
                    ? peaks.bandCleanRms(std::max(580.0, refinedHz * 0.65), upperHz)
                    : effSpecRms;
                const double hiBand815Rms = (refinedHz >= 880.0)
                    ? std::max(1e-9, std::sqrt(std::max(0.0, rawHiBand815Rms * rawHiBand815Rms - exemptHi815BandSq)))
                    : effSpecRms;
                const double localNb815Rms = (refinedHz >= 880.0)
                    ? std::max(1e-9, peaks.bandCleanRms(refinedHz * 0.86, std::min(upperHz, refinedHz * 1.16)))
                    : effSpecRms;
                const double rawAboveToneHissRms = (refinedHz >= 880.0)
                    ? peaks.bandCleanRms(std::max(1150.0, refinedHz * 1.18), upperHz)
                    : 0.0;
                const double aboveToneHissRms = (refinedHz >= 880.0)
                    ? std::sqrt(std::max(0.0, rawAboveToneHissRms * rawAboveToneHissRms - exemptAbove1150Sq))
                    : 0.0;
                const bool crispSingle815to1150 =
                    (refinedHz >= 880.0 && refinedHz <= 1150.0 && p0Single &&
                     p0Single->snr >= (strongMode ? 4.35 : 3.80) &&
                     p0Sharp >= 0.58 &&
                     p0Single->amplitude >= baseGate * 0.30 &&
                     (p0Single->amplitude / localNb815Rms) >= ((peaks.bin > 8.0) ? 0.43 : 0.54) &&
                     aboveToneHissRms < p0Single->amplitude * (strongMode ? 0.95 : 1.25) &&
                     (harmRms / hiBand815Rms) >= (strongMode ? 0.24 : 0.21) &&
                     (p0Single->coherence >= 0.46 || (onsetActive && p0Single->snr >= 4.85) || p0Single->snr >= 7.50));
                const bool cleanMidHigh1f = (refinedHz >= 480.0 && refinedHz <= 1150.0 &&
                                             p0Single && p0Single->snr >= 4.20 && p0Sharp >= 0.60 &&
                                             cleanPurity >= 0.56);
                const bool sharpMainlobe = (std::max(meanSharpness, p0Sharp) >= ((cleanMidHigh1f || crispSingle815to1150) ? 0.58 : 0.62));
                const double reqSingleLag = strongMode ? (cleanMidHigh1f ? 0.73 : 0.80) : 0.75;
                const bool periodicPersist = (refinedHz > 1150.0) || crispSingle815to1150 ||
                                             (lagClarity >= reqSingleLag && periodRet >= 0.82);
                const double rawHiTrebleRms1 = (refinedHz > 1150.0)
                    ? peaks.bandCleanRms(std::max(750.0, refinedHz * 0.65), upperHz)
                    : effSpecRms;
                const double hiTrebleRms = (refinedHz > 1150.0)
                    ? std::max(1e-9, std::sqrt(std::max(0.0, rawHiTrebleRms1 * rawHiTrebleRms1 - exemptHiTrebleBandSq)))
                    : effSpecRms;
                const bool cleanStrongLegato = (matchesLiveLegatoTarget && peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.52);
                const double minDiscSnr = strongMode
                    ? (((refinedHz >= 2020.0 && peaks.bgNoiseRatio < 0.29) || cleanStrongLegato)
                        ? 3.65
                        : ((peaks.bgNoiseRatio >= 0.32 || (peaks.bgNoiseRatio >= 0.29 && peaks.rawHiFlatness >= 0.58)) ? 6.40 : 4.72))
                    : ((refinedHz >= 3200.0) ? 3.45 : 3.85);
                const double minDiscSharp = (refinedHz >= 3200.0) ? 0.56 : 0.60;
                const bool prominentDiscreteTreble = (isHighTrebleMic && p0Single &&
                                                      (harmRms / hiTrebleRms) >= 0.24 &&
                                                      p0Single->snr >= minDiscSnr &&
                                                      (p0Single->coherence >= 0.52 ||
                                                       (onsetActive && p0Single->snr >= minDiscSnr + 1.15 && p0Sharp >= 0.62)) &&
                                                      p0Single->amplitude >= maxOtherHiPeakAmp * 0.76);
                const bool confirmedTopOctave = (confirmedLine && refinedHz >= 2300.0 && p0Single &&
                                                 p0Single->coherence >= 0.72 && p0Single->sharpness >= 0.62);
                const bool cleanTrebleBand = ((refinedHz > 1150.0) &&
                                              (p0Sharp >= minDiscSharp || confirmedLine) &&
                                              (((harmRms / hiTrebleRms) >= 0.56) || prominentDiscreteTreble || confirmedTopOctave)) ||
                                             crispSingle815to1150;
                const bool cleanConcentration = ((cleanPurity >= 0.50) &&
                                                 ((!strongMode && peaks.bgNoiseRatio >= 0.28) || rawPurity >= 0.42 || cleanMidHigh1f)) ||
                                                cleanTrebleBand;
                if (!resonantLine && ((!sharpMainlobe && !confirmedLine) || !periodicPersist || !cleanConcentration)) continue;
                if (peaks.bgNoiseRatio >= 0.30 && ctx_.config_.stringCount > 0 &&
                    std::abs(cents(refinedHz, targetHz)) > 30.0 && lagClarity < 0.86) {
                    continue;
                }
            } else if (!isActiveContinuation && !hasBuzzingHarmonicComb) {
                if (strongMode && !hasBroadbandLadder && peaks.bgNoiseRatio >= 0.28 &&
                    peaks.rawHiFlatness >= 0.62 && rawPurity < 0.28 && upperHarmCnt <= 2 && lagClarity < 0.64) {
                    continue;
                }
                const bool sharpComb = (tonalHarmCnt >= 2 && meanSharpness >= 0.60 && hasUnitHarmonicGcd(fit.evidence)) ||
                                       hasBroadbandLadder ||
                                       (onsetActive && upperHarmCnt >= 2 && fit.snrCount >= 2 &&
                                        meanSharpness >= 0.38 && hasUnitHarmonicGcd(fit.evidence));
                const bool isAdjacentGlide = (prevHz > 0.0 && std::abs(cents(refinedHz, prevHz)) <= 92.0);
                const double minSharpReq = isAdjacentGlide ? 0.31 : (onsetActive ? 0.38 : (hasBroadbandLadder ? 0.41 : 0.45));
                if (!resonantLine && !periodicAttack && (meanSharpness < minSharpReq ||
                    (!sharpComb && refinedHz <= 1150.0 && periodRet < 0.74 && fit.coherentCount < 3))) {
                    continue;
                }
            }

            // Sub-75 Hz open-air smartphone MIC acoustic radiation check (entry & sustain):
            // Smartphone MEMS mics roll off steeply below 75-100 Hz; real bass instruments & slack guitar strings
            // radiate upper harmonics above 112 Hz (3f..12f) pointing consistently to the same period across frames,
            // whereas breath gusts, desk thumps, and 50/60 Hz mains/motor subharmonics lack persistent upper-harmonic radiation!
            int radiatedAbove112Cnt = 0;
            int highestHarmOrder = 0;
            for (std::size_t hi = 1; hi < fitCount; ++hi) {
                const auto* hpk = fit.peaks[hi];
                if (hpk && hpk->snr >= 2.40 && hpk->sharpness >= 0.38 && hpk->amplitude >= candBandStrongest * 0.030) {
                    highestHarmOrder = static_cast<int>(hi + 1);
                    if (hpk->hz >= 112.0) ++radiatedAbove112Cnt;
                }
            }
            const bool coherentLowPeriod =
                hasUnitHarmonicGcd(fit.evidence) &&
                upperHarmCnt >= ((refinedHz < 52.0 && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0) ? 3 : 2) &&
                tonalHarmCnt >= 2 &&
                (refinedHz >= 52.0 || lowUpperHarmCnt >= 1 || maxConsecutiveRun >= 3) &&
                highestHarmOrder >= ((refinedHz < 38.0) ? 4 : 3) &&
                radiatedAbove112Cnt >= ((refinedHz < 52.0 && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0) ? 2 : 1) &&
                (lagClarity >= ((refinedHz < 52.0 && ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0) ? 0.56 : 0.46) ||
                 maxConsecutiveRun >= 3 || (upperHarmCnt >= 4 && consecutiveSteps >= 2));
            const double lowSupport = fit.snrScore * (0.25 + 0.75 * lagClarity);
            if (refinedHz < 74.8 && coherentLowPeriod && meanSharpness >= 0.48 && cleanPurity >= 0.52 &&
                lowSupport > pendingLowPersistScore_) {
                pendingLowPersistHz_ = refinedHz;
                pendingLowPersistScore_ = lowSupport;
            }
            const double upperRefAnchorHz = hmm_.isVoiced() ? hmm_.activeHz_ : hmm_.releaseAnchorHz_;
            const bool dominant3fOver2f = (fit.peaks[2] && fit.peaks[2]->snr >= 3.20 &&
                                           (!fit.peaks[1] || fit.peaks[2]->amplitude >= fit.peaks[1]->amplitude * 1.35));
            const bool speakerRolled234 =
                (refinedHz >= 26.0 && refinedHz < 53.0 &&
                 fit.peaks[1] && fit.peaks[2] && fit.peaks[3] &&
                 fit.peaks[1]->snr >= 2.40 && fit.peaks[2]->snr >= 3.40 && fit.peaks[3]->snr >= 2.85 &&
                 fit.peaks[3]->amplitude >= fit.peaks[1]->amplitude * 2.4 &&
                 fit.peaks[3]->amplitude >= fit.peaks[2]->amplitude * 0.08 &&
                 std::abs(cents(fit.peaks[3]->hz * 0.25, fit.peaks[2]->hz / 3.0)) <= 16.0);
            const bool selfOvertoneAnchor =
                (isMic && refinedHz >= 26.0 && refinedHz < 70.0 && (upperHarmCnt >= 3 || speakerRolled234) &&
                 (coprime6Hits >= 1 || speakerRolled234 || (fit.peaks[2] && fit.peaks[3] && fit.peaks[3]->snr >= 2.85)) &&
                 upperRefAnchorHz >= 75.0 && upperRefAnchorHz <= 215.0 &&
                 (upperRefAnchorHz >= refinedHz * 2.7 || refinedHz < 38.0 || dominant3fOver2f ||
                  (refinedHz >= 53.0 && coprime6Hits >= 1)) &&
                 CausalPitchHmm::isUpperIntegerOvertone(upperRefAnchorHz, refinedHz));
            const bool freshVerifiedBassStrike =
                (isMic && onsetActive && refinedHz >= 26.0 && refinedHz < 53.0 &&
                 peaks.bgNoiseRatio < 0.25 &&
                 recentTrebleHoldHops_ == 0 && (upperHarmCnt >= 3 || speakerRolled234) &&
                 (coprime6Hits >= 1 || speakerRolled234) &&
                 hasUnitHarmonicGcd(fit.evidence));
            const bool decayingFromUpperNote =
                (hmm_.activeHz_ >= 75.0 || hmm_.releaseAnchorHz_ >= 75.0) &&
                !selfOvertoneAnchor && !freshVerifiedBassStrike;
            const bool mainsLocked5060 = (refinedHz >= 48.5 && refinedHz <= 62.5) &&
                                         (repeatingLineWave(50.0) || repeatingLineWave(60.0));
            const bool epPair23 =
                (isMic && refinedHz >= 26.5 && refinedHz < 66.0 &&
                 (!decayingFromUpperNote || onsetActive) &&
                 recentTrebleHoldHops_ == 0 && !mainsLocked5060 &&
                 peaks.bgNoiseRatio < 0.28 && cleanPurity >= 0.52 &&
                 powAll > 1e-16 && pow1to4 >= powAll * 0.70 &&
                 lagClarity >= (strongMode ? 0.58 : 0.50) &&
                 fit.peaks[1] && fit.peaks[1]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                 fit.peaks[1]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                 fit.peaks[1]->amplitude >= candBandStrongest * 0.08 &&
                 fit.peaks[2] && fit.peaks[2]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                 fit.peaks[2]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                 fit.peaks[2]->amplitude >= candBandStrongest * 0.08 &&
                 cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) >= (peaks.bin > 4.0 ? -30.0 : -1.15) &&
                 cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) <= (peaks.bin > 4.0 ? 36.0 : 18.0));
            const bool coarseEpBin = (peaks.bin > 4.0);
            const bool epPair12 =
                (isMic && refinedHz >= 26.5 && refinedHz < 66.0 &&
                 (!decayingFromUpperNote || onsetActive) &&
                 recentTrebleHoldHops_ == 0 && !mainsLocked5060 &&
                 peaks.spectralRms >= baseGate * 2.8 &&
                 peaks.bgNoiseRatio < 0.27 && cleanPurity >= 0.56 &&
                 powAll > 1e-16 && pow1to4 >= powAll * 0.82 &&
                 lagClarity >= (strongMode ? 0.66 : 0.60) &&
                 fit.peaks[0] && fit.peaks[0]->snr >= (coarseEpBin ? 2.55 : 3.05) &&
                 fit.peaks[0]->sharpness >= (coarseEpBin ? 0.30 : 0.45) &&
                 fit.peaks[0]->amplitude >= candBandStrongest * (coarseEpBin ? 0.055 : 0.075) &&
                 fit.peaks[1] && fit.peaks[1]->snr >= 3.20 &&
                 fit.peaks[1]->sharpness >= (coarseEpBin ? 0.40 : 0.47) &&
                 fit.peaks[1]->amplitude >= std::max(candBandStrongest * 0.35, fit.peaks[0]->amplitude * 1.45) &&
                 std::abs(cents(fit.peaks[1]->hz * 0.5, fit.peaks[0]->hz)) <= (coarseEpBin ? 48.0 : 16.0) &&
                 (!fit.peaks[3] || fit.peaks[3]->amplitude < fit.peaks[1]->amplitude * 0.18) &&
                 (!fit.peaks[5] || fit.peaks[5]->amplitude < fit.peaks[1]->amplitude * 0.12));
            const bool isEpHollowBassComb = epPair23 || epPair12;
            if (refinedHz < 74.8 && isEpHollowBassComb && meanSharpness >= 0.46 &&
                lowSupport > pendingLowPersistScore_) {
                pendingLowPersistHz_ = refinedHz;
                pendingLowPersistScore_ = lowSupport;
            }
            const bool persistedLowComb = (coherentLowPeriod || isEpHollowBassComb) &&
                meanSharpness >= 0.46 && cleanPurity >= 0.50 &&
                !decayingFromUpperNote &&
                (lowPersistHops_ >= 2 && lowPersistHz_ > 0.0 && std::abs(cents(refinedHz, lowPersistHz_)) <= 20.0);

            const bool freeChromaticMic = (ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0);
            const double subCheckCeilHz = freeChromaticMic ? 74.8 : 68.0;
            if (refinedHz < subCheckCeilHz) {
                if (!isActiveContinuation) {
                    if (refinedHz < 52.0 && freeChromaticMic) {
                        const bool deepComb = hasSubBassLadder ||
                                              isEpHollowBassComb ||
                                              (persistedLowComb && (recentTrebleHoldHops_ == 0 || lagClarity >= 0.68)) ||
                                              (!decayingFromUpperNote &&
                                               recentTrebleHoldHops_ == 0 &&
                                               lagClarity >= 0.52 &&
                                               ((upperHarmCnt >= 3 &&
                                                 (maxConsecutiveRun >= 3 || (coprime6Hits >= 1 && consecutiveSteps >= 1))) ||
                                                (speakerRolled234 && !mainsLocked5060)) &&
                                               radiatedAbove112Cnt >= 1 &&
                                               (oddLowUpperCnt >= 1 || coprime6Hits >= 1) &&
                                               hasUnitHarmonicGcd(fit.evidence));
                        if (!deepComb) continue;
                    } else {
                        if (freeChromaticMic && refinedHz >= 52.0 && refinedHz < 64.0 &&
                            upperHarmCnt >= 1 && !hasSubBassLadder && maxConsecutiveRun < 3 &&
                            (!fit.peaks[1] || fit.peaks[1]->snr < 2.55) &&
                            (!fit.peaks[2] || fit.peaks[2]->snr < 2.55)) {
                            continue;
                        }
                        const int reqLowUpper = (refinedHz < 52.0) ? 2 : (freeChromaticMic ? 2 : 1);
                        const bool missingOddLow = (refinedHz < 52.0 && oddLowUpperCnt == 0);
                        const double minLagSub75 = strongMode ? 0.58 : 0.54;
                        const double minLagTonal = strongMode ? 0.72 : 0.66;
                        const double minPow14    = strongMode ? 0.20 : 0.12;
                        const bool periodicSub75 = (!freeChromaticMic || lagClarity >= minLagSub75);
                        const bool hasUpperRadiation = (!strongMode && !decayingFromUpperNote &&
                                                        radiatedAbove112Cnt >= 2 && upperHarmCnt >= 3 &&
                                                        hasUnitHarmonicGcd(fit.evidence));
                        const bool hasLowAnchor = (periodicSub75 && (lowUpperHarmCnt >= reqLowUpper || hasUpperRadiation) && !missingOddLow &&
                                                   (!freeChromaticMic || (tonalHarmCnt >= 2 && (maxConsecutiveRun >= 3 || lagClarity >= minLagTonal || hasUpperRadiation))) &&
                                                   powAll > 1e-16 && (pow1to4 >= powAll * minPow14 || hasUpperRadiation));
                        const double hiMidDomRms = (peaks.musicalRms > 1e-8)
                            ? peaks.bandCleanRms(440.0, upperHz)
                            : 0.0;
                        const bool upperMidDominatedNo1to4 = (freeChromaticMic && low1to4HarmCnt == 0 &&
                                                              peaks.musicalRms > 1e-8 &&
                                                              (hiMidDomRms * hiMidDomRms) >= (peaks.musicalRms * peaks.musicalRms) * 0.80);
                        if (upperMidDominatedNo1to4) continue;
                        const bool allowSub75Broadband = (low1to4HarmCnt >= 1 && powAll > 1e-16 && pow1to4 >= powAll * 0.024);
                        const bool allowLadder = persistedLowComb ||
                                                 (periodicSub75 && ((refinedHz < 52.0 || !allowSub75Broadband)
                                                     ? hasSubBassLadder
                                                     : (hasSubBassLadder || hasBroadbandLadder || hasUpperRadiation)));
                        if (!hasLowAnchor && !allowLadder && !isEpHollowBassComb) {
                            const bool sineCalibrator = (refinedHz >= 52.0 && upperHarmCnt == 0 &&
                                                         lagClarity >= 0.91 && rawPurity >= 0.74 &&
                                                         cleanPurity >= 0.80 && fit.snrScore >= 11.5 &&
                                                         peaks.spectralRms >= baseGate * 4.2);
                            // Some plucked bass notes have only one resolved
                            // overtone. Check the actual octave spacing, both
                            // phases and the time-domain period independently.
                            const auto* second = fit.peaks[1];
                            const bool sparseOctave = refinedHz >= 52.0 && !decayingFromUpperNote &&
                                !mainsLocked5060 && ctx_.liveSignalHops_ <= 18u && prevHz <= 0.0 &&
                                line && second && line->amplitude >= 4.0 * baseGate && lagClarity >= 0.84 &&
                                rawPurity >= 0.62 && line->amplitude >= effStrongest * 0.60 &&
                                line->snr >= 6.0 && line->sharpness >= 0.54 && line->coherence >= 0.72 &&
                                second->snr >= 4.0 && second->coherence >= 0.65 &&
                                second->amplitude >= line->amplitude * 0.045 &&
                                std::abs(cents(second->hz, line->hz * 2.0)) <= 24.0;
                            if (!sineCalibrator && !sparseOctave) continue;
                        }
                    }
                } else if (lowUpperHarmCnt == 0 && maxConsecutiveRun < 2 && radiatedAbove112Cnt == 0 &&
                           (refinedHz < 52.0 || peaks.spectralRms < baseGate * 2.4)) {
                    continue;
                }
            }
        }

        // Missing-1f verification across the entire spectrum (C0 16.35 Hz -> 6E2 82.41 Hz -> 5A2 110 Hz):
        // Accepts a low-anchored 2f/3f series, a verified Consecutive Harmonic Ladder, OR a multi-frame persisted low comb!
        const bool epHollowMissing1f = (isMic && refinedHz >= 26.5 && refinedHz < 66.0 &&
                                        hasUnitHarmonicGcd(fit.evidence) &&
                                        !(hmm_.activeHz_ >= 75.0 && !onsetActive) &&
                                        recentTrebleHoldHops_ == 0 &&
                                        !(refinedHz >= 48.5 && refinedHz <= 62.5 &&
                                          (repeatingLineWave(50.0) || repeatingLineWave(60.0))) &&
                                        peaks.bgNoiseRatio < 0.28 && cleanPurity >= 0.52 &&
                                        powAll > 1e-16 && pow1to4 >= powAll * 0.70 &&
                                        lagClarity >= (strongMode ? 0.58 : 0.50) &&
                                        fit.peaks[1] && fit.peaks[1]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                                        fit.peaks[1]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                                        fit.peaks[1]->amplitude >= candBandStrongest * 0.08 &&
                                        fit.peaks[2] && fit.peaks[2]->snr >= (peaks.bin > 4.0 ? 2.70 : 2.95) &&
                                        fit.peaks[2]->sharpness >= (peaks.bin > 4.0 ? 0.36 : 0.44) &&
                                        fit.peaks[2]->amplitude >= candBandStrongest * 0.08 &&
                                        cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) >= (peaks.bin > 4.0 ? -30.0 : -1.15) &&
                                        cents(fit.peaks[2]->hz / 3.0, fit.peaks[1]->hz * 0.5) <= (peaks.bin > 4.0 ? 36.0 : 18.0));
        const bool persistedMissing1fLow = epHollowMissing1f ||
                                           (refinedHz < 74.8 && hasUnitHarmonicGcd(fit.evidence) &&
                                            upperHarmCnt >= 2 && tonalHarmCnt >= 2 &&
                                            ((!isMic && (maxConsecutiveRun >= 2 || upperHarmCnt >= 3)) ||
                                             (lowPersistHops_ >= 1 && lowPersistHz_ > 0.0 &&
                                              std::abs(cents(refinedHz, lowPersistHz_)) <= 20.0)));
        const bool pllSinglePartialHold = (isActiveContinuation && !onsetActive &&
                                           hmm_.voicedHops_ >= 4 && lockIn_.isActive() &&
                                           lockIn_.maxConfidence() >= 0.46 && !lockIn_.hasPartialSurge() &&
                                           upperHarmCnt >= 1);
        const bool hasReal1f = (fit.peaks[0] && fit.peaks[0]->snr >= 2.40 &&
                                fit.peaks[0]->amplitude >= candBandStrongest * 0.035);
        const double anchorHiMid = (prevHz >= 280.0)
            ? prevHz
            : ((hmm_.releaseAnchorHops_ > 44 && hmm_.releaseAnchorHz_ >= 280.0) ? hmm_.releaseAnchorHz_ : 0.0);
        if (!isActiveContinuation && !onsetActive && anchorHiMid >= 280.0 &&
            refinedHz >= 55.0 && refinedHz < 185.0) {
            const bool hasGenuineLow12 = (hasReal1f && fit.peaks[1] &&
                                          fit.peaks[1]->snr >= 2.65 && fit.peaks[1]->sharpness >= 0.44);
            if (!hasGenuineLow12) continue;
        }
        if (!hasReal1f) {
            if (!hasUnitHarmonicGcd(fit.evidence) && !pllSinglePartialHold) continue;
            const double anchorMid = (prevHz >= 125.0)
                ? prevHz
                : ((hmm_.releaseAnchorHops_ > 48 && hmm_.releaseAnchorHz_ >= 125.0) ? hmm_.releaseAnchorHz_ : 0.0);
            if (!isActiveContinuation && !onsetActive && anchorMid >= 125.0 && refinedHz >= 65.0 &&
                ((refinedHz > anchorMid && CausalPitchHmm::isHarmonicOrSubRatio(refinedHz, anchorMid)) ||
                 (refinedHz >= anchorMid * 0.155 && refinedHz < anchorMid * 0.78 &&
                  CausalPitchHmm::isHarmonicOrSubRatio(refinedHz, anchorMid)))) {
                continue;
            }
            const bool activeSustainHold = (isActiveContinuation && !onsetActive &&
                                            upperHarmCnt >= 2 && (tonalHarmCnt >= 2 || consecutiveSteps >= 1)) ||
                                           pllSinglePartialHold;
            const bool speakerCutLow234 = (isMic && refinedHz >= 26.0 && refinedHz < 53.0 &&
                                           fit.peaks[1] && fit.peaks[2] && fit.peaks[3] &&
                                           fit.peaks[1]->snr >= 2.40 && fit.peaks[2]->snr >= 3.40 && fit.peaks[3]->snr >= 2.85 &&
                                           fit.peaks[3]->amplitude >= fit.peaks[1]->amplitude * 2.4 &&
                                           fit.peaks[3]->amplitude >= fit.peaks[2]->amplitude * 0.08 &&
                                           lagClarity >= 0.52 &&
                                           std::abs(cents(fit.peaks[3]->hz * 0.25, fit.peaks[2]->hz / 3.0)) <= 16.0);
            const bool lowMultiOvertones = (refinedHz < 74.8 && hasUnitHarmonicGcd(fit.evidence) &&
                                            ((upperHarmCnt >= 3 && (maxConsecutiveRun >= 3 || (consecutiveSteps >= 2 && primeHits >= 1))) ||
                                             speakerCutLow234));
            // Physical >=74.8 Hz MIC Invariant: 2f..4f (150..740 Hz) sit at peak smartphone MEMS sensitivity;
            // a candidate >=74.8 Hz with 0% energy across ALL of 1f..4f (all 4 strobe rings dark) is a 1/5..1/14 subharmonic chimera!
            if (isMic && !isActiveContinuation && refinedHz >= 74.8 &&
                (low1to4HarmCnt == 0 || powAll <= 1e-16 ||
                 pow1to4 < powAll * (hasBuzzingHarmonicComb ? 0.008 : 0.024))) {
                continue;
            }
            const bool verifiedLadder = persistedMissing1fLow || lowMultiOvertones ||
                                        (hasBuzzingHarmonicComb && upperHarmCnt >= 5 && coprime6Hits >= 2) ||
                                        ((refinedHz < 52.0) ? hasSubBassLadder : (hasSubBassLadder || hasBroadbandLadder));
            if (!verifiedLadder && !activeSustainHold) {
                if (primeHits < 2 && consecutiveSteps < 2) continue;
                if (primeHits == 1 && consecutiveSteps < 3) continue;
                const double min23Snr = hasBuzzingHarmonicComb ? 2.55 : 2.65;
                const double min4Snr  = hasBuzzingHarmonicComb ? 2.35 : 2.40;
                const double min4Amp  = hasBuzzingHarmonicComb ? 0.045 : 0.055;
                const bool hasStrong2fOr3f =
                    (fit.peaks[1] && fit.peaks[1]->snr >= min23Snr && fit.peaks[1]->amplitude >= candBandStrongest * (hasBuzzingHarmonicComb ? 0.045 : 0.085)) ||
                    (fit.peaks[2] && fit.peaks[2]->snr >= min23Snr && fit.peaks[2]->amplitude >= candBandStrongest * (hasBuzzingHarmonicComb ? 0.050 : 0.095) &&
                     ((fit.peaks[3] && fit.peaks[3]->snr >= min4Snr && fit.peaks[3]->amplitude >= candBandStrongest * min4Amp) ||
                      upperHarmCnt >= 3));
                if (!hasStrong2fOr3f) continue;
                if (powAll <= 1e-16 || pow1to4 < powAll * (hasBuzzingHarmonicComb ? 0.025 : 0.14)) continue;
            }
            if (!activeSustainHold &&
                isTwoNoteDyadSuperposition(fit, fitCount, refinedHz, prevHz, lingerOldHz, hmm_.voicedHops_)) {
                continue;
            }
        }

        // Compute Camacho & Harris (2008) SWIPE' Square-Root Compressed Prime-Comb Score:
        double posSum = 0.0;
        double negSum = 0.0;
        double highBuzzChatterPen = 0.0;
        for (std::size_t i = 0; i < maxK; ++i) {
            const int k = static_cast<int>(i + 1);
            const bool adjLadder = ((i > 0 && harmPresent[i - 1]) || (i + 1 < fitCount && harmPresent[i + 1]));
            const double baseWk = isPrimeOrUnitHarmonic(k)
                ? 1.00
                : ((adjLadder && hasBroadbandLadder) ? 0.72 : 0.46);
            const double wK = baseWk / std::sqrt(static_cast<double>(k));

            if (const auto* pk = fit.peaks[i]; pk && pk->snr >= 2.25) {
                const double effCoh = (onsetActive && upperHarmCnt >= 2) ? std::max(0.62, pk->coherence) : pk->coherence;
                const double qC = (0.28 + 0.72 * pk->sharpness) * (0.42 + 0.58 * effCoh);
                const double snrG = std::clamp((pk->snr - 1.90) / 2.80, 0.0, 1.0);
                posSum += wK * swipeRatio(pk->amplitude) * qC * snrG;
            }

            // Half-integer valley lobe at (k - 0.5) * f:
            const double fVal = (static_cast<double>(k) - 0.5) * refinedHz;
            const bool canExemptLingering = hasReal1f ||
                (isMic && prevHz > 0.0 && prevHz < 68.0 &&
                 refinedHz >= 26.0 && refinedHz < 53.0 &&
                 !CausalPitchHmm::isHarmonicOrSubRatio(refinedHz * 2.0, prevHz) &&
                 upperHarmCnt >= 3 && hasUnitHarmonicGcd(fit.evidence));
            if (fVal >= lowerHz * 0.88 && fVal < upperHz) {
                const bool isOldStringHarmonic = (canExemptLingering &&
                    matchesLingeringNoteHarmonic(fVal, refinedHz, isActiveContinuation)) ||
                    isExemptPassiveOverlapPeak(fVal);
                if (!isOldStringHarmonic) {
                    const double valAmp = peaks.cleanAmpNearHz(fVal, 0.018);
                    const double valCont = peaks.continuumAroundHz(fVal, refinedHz * 0.28);
                    const double excessVal = std::max(0.0, valAmp - valCont * 1.30);
                    if (excessVal > effStrongest * 0.042) {
                        const double vPen = 0.86 * wK * swipeRatio(excessVal);
                        const double p0ValRef = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
                        if (hasBuzzingHarmonicComb && k >= 5) {
                            highBuzzChatterPen += vPen;
                        } else if (k == 1 && refinedHz >= 880.0 && fit.peaks[0] &&
                                   fit.peaks[0]->snr >= 4.0 && p0Sharp >= 0.58 &&
                                   valAmp < p0ValRef * 0.22) {
                            // Weak 0.5*f0 sympathetic octave hum (<22% of sharp high-SNR >=880 Hz 1f) goes to capped sympathetic pool
                            highBuzzChatterPen += vPen;
                        } else {
                            negSum += vPen;
                        }
                    }
                }
            }
        }

        // Universal Sub-Fundamental & Tight Inter-Harmonic Unexplained-Peak Penalty (over full peaks.peaks!):
        // 1. Any genuine tonal peak strictly below candidate fundamental (u < 0.945, >=64 Hz on MIC to ignore 30 Hz fans)
        //    proves refinedHz is an upper overtone (eliminating 8f=E5, 9f=F#5, 4f=A4, 3f=B3, 2f=E5 hijacks!).
        // 2. Above refinedHz (u >= 0.945), tight stiff-compensated deadzone delta > 0.055 (+-95c) catches adjacent
        //    high-order overtone neighbors like 7f (7/8 = 0.875, delta=0.125) and 9f (9/8 = 1.125, delta=0.125) around 8f!
        const double minSubCheckHz = isMic ? std::max(64.0, lowerHz * 0.95) : (lowerHz * 0.95);
        const double maxCheckHz = std::min(upperHz, refinedHz * 12.5);
        const double minSubAmp = std::max(baseGate * 0.20, effStrongest * 0.006);
        int subTonalCount = 0;
        double subTonalSqSum = 0.0;
        // Guard 46..64 Hz bass fundamentals (F#1..C2) on MIC against +1 octave (2f = 92..128 Hz) locks
        // when both coherent 0.5x fundamental (not stationary 50/60 Hz hum) and 1.5x (3f of true bass) exist:
        if (isMic && !isActiveContinuation && refinedHz >= 92.0 && refinedHz <= 136.0 &&
            !repeatingLineWave(50.0) && !repeatingLineWave(60.0)) {
            const auto* pkHalf = nearestPeak(peaks, refinedHz * 0.5, refinedHz * 0.016);
            const auto* pkThreeHalf = nearestPeak(peaks, refinedHz * 1.5, refinedHz * 0.032);
            if (pkHalf && pkHalf->hz >= 45.5 && pkHalf->snr >= 3.20 &&
                pkHalf->sharpness >= 0.50 && pkHalf->coherence >= 0.50 &&
                pkHalf->amplitude >= effStrongest * 0.045 &&
                pkThreeHalf && pkThreeHalf->snr >= 2.50 && pkThreeHalf->sharpness >= 0.42) {
                ++subTonalCount;
                subTonalSqSum += pkHalf->amplitude * pkHalf->amplitude;
                negSum += 1.08 * swipeRatio(pkHalf->amplitude);
            }
        }
        int midRangeCoherentSubCnt = 0;
        int lowThudBandCoherentCnt = 0;
        const double keyThudCeilHz = (refinedHz >= 2850.0) ? 880.0 : 360.0;
        if (isHighTrebleMic) {
            const double p0RefAmpPre = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
            const double relFloor = (refinedHz >= 2850.0) ? 0.55 : (strongMode ? 0.018 : 0.045);
            const double minMidSnr = (refinedHz >= 2850.0) ? 4.10 : 3.15;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < minSubCheckHz) continue;
                if (pk.hz >= refinedHz * 0.945) break;
                if (isExemptPassiveOverlapPeak(pk.hz)) continue;
                if (pk.hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz)) continue;
                if (pk.hz >= keyThudCeilHz) {
                    if (pk.snr >= minMidSnr && pk.sharpness >= 0.52 &&
                        (pk.coherence >= 0.55 || (pk.snr >= 4.80 && pk.amplitude >= p0RefAmpPre * relFloor)) &&
                        pk.amplitude >= std::max(baseGate * 0.18, p0RefAmpPre * relFloor)) {
                        ++midRangeCoherentSubCnt;
                    }
                } else if (pk.snr >= 3.00 && pk.sharpness >= 0.50 && pk.coherence >= 0.50 &&
                           pk.amplitude >= std::max(minSubAmp, p0RefAmpPre * (strongMode ? 0.018 : 0.032))) {
                    ++lowThudBandCoherentCnt;
                }
            }
        }
        double nonDivisorSympSubPen = 0.0;
        for (const auto& pk : peaks.peaks) {
            if (pk.hz < minSubCheckHz) continue;
            if (pk.hz > maxCheckHz) break;
            if (pk.snr < 2.45 || pk.sharpness < 0.40 || pk.amplitude < minSubAmp) continue;
            const double candP0Amp = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
            const bool canExemptLingeringPk = hasReal1f ||
                (isMic && prevHz > 0.0 && prevHz < 68.0 &&
                 refinedHz >= 26.0 && refinedHz < 53.0 &&
                 !CausalPitchHmm::isHarmonicOrSubRatio(refinedHz * 2.0, prevHz) &&
                 upperHarmCnt >= 3 && hasUnitHarmonicGcd(fit.evidence));
            if ((canExemptLingeringPk && matchesLingeringNoteHarmonic(pk.hz, refinedHz, isActiveContinuation,
                                                                      pk.amplitude, candP0Amp, upperHarmCnt)) ||
                isExemptPassiveOverlapPeak(pk.hz) ||
                (refinedHz >= 1850.0 && pk.hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz))) {
                continue;
            }
            const double u = pk.hz / refinedHz;
            if (u < 0.945) {
                if (pk.coherence < 0.40 && pk.snr < 3.5) continue;
                const double invU = refinedHz / std::max(1.0, pk.hz);
                const double nearSubK = std::round(invU);
                if (refinedHz > 1150.0) {
                    const double p0RefAmp = candP0Amp;
                    const double minRelSub = (refinedHz >= 2850.0 && midRangeCoherentSubCnt == 0)
                        ? 0.55
                        : (strongMode ? 0.015 : 0.032);
                    const double minSubSnr = (refinedHz >= 2850.0 && midRangeCoherentSubCnt == 0) ? 4.10 : 3.00;
                    const bool strongOnsetSubFund = (pk.hz >= 260.0 && nearSubK >= 2.0 && nearSubK <= 12.0 &&
                                                     std::abs(invU - nearSubK) <= 0.045 &&
                                                     pk.snr >= 3.40 && pk.sharpness >= 0.48 &&
                                                     pk.amplitude >= p0RefAmp * ((nearSubK <= 3.0) ? 0.16 : 0.45));
                    // Unrelated weak resonances do not get a full
                    // subharmonic penalty against a confirmed high line.
                    if (confirmedLine && !strongOnsetSubFund && pk.snr < fit.peaks[0]->snr * 0.25) {
                        nonDivisorSympSubPen += 0.06 * swipeRatio(pk.amplitude);
                        continue;
                    }
                    if (!strongOnsetSubFund &&
                        (pk.amplitude < p0RefAmp * minRelSub ||
                         pk.snr < minSubSnr || pk.coherence < 0.50 || pk.sharpness < 0.50)) {
                        continue;
                    }
                    if (isHighTrebleMic && pk.hz < keyThudCeilHz && midRangeCoherentSubCnt == 0 &&
                        (refinedHz >= 2850.0 || lowThudBandCoherentCnt <= 2)) {
                        continue;
                    }
                } else if (refinedHz >= 880.0) {
                    const double p0RefAmp = candP0Amp;
                    // A genuine lower fundamental whose k-th harmonic lands in [880..1150 Hz] is either:
                    //  - direct 1/2 sub-octave (nearSubK == 2) at >= 20% of 1f, or
                    //  - 1/3..1/12 sub-fundamental backed by its own 2*f_sub harmonic (distinguishing real lower notes like E4
                    //    from unplucked single-partial sympathetic harp strings ringing only at their own fundamental!).
                    bool hasOwn2fComb = false;
                    if (nearSubK >= 3.0 && nearSubK <= 12.0 && std::abs(invU - nearSubK) <= 0.045) {
                        const auto* pk2Sub = nearestPeak(peaks, pk.hz * 2.0, std::max(peaks.bin * 1.35, pk.hz * 0.032));
                        if (pk2Sub && pk2Sub->snr >= 2.85 && pk2Sub->sharpness >= 0.44 &&
                            pk2Sub->amplitude >= std::min(pk.amplitude * 0.18, p0RefAmp * 0.14)) {
                            hasOwn2fComb = true;
                        }
                    }
                    const bool verifiedSubFund =
                        (nearSubK >= 2.0 && nearSubK <= 12.0 && std::abs(invU - nearSubK) <= 0.045 &&
                         pk.snr >= 3.30 && pk.sharpness >= 0.46 &&
                         ((nearSubK == 2.0 && pk.amplitude >= p0RefAmp * 0.20) ||
                          (nearSubK >= 3.0 && hasOwn2fComb && pk.amplitude >= p0RefAmp * ((nearSubK <= 3.0) ? 0.16 : 0.35))));
                    if (!verifiedSubFund &&
                        (pk.amplitude < p0RefAmp * (strongMode ? 0.015 : 0.032) ||
                         pk.snr < 3.00 || pk.coherence < 0.50 || pk.sharpness < 0.50)) {
                        continue;
                    }
                    if (!verifiedSubFund && fit.peaks[0] && fit.peaks[0]->snr >= 3.9 && p0Sharp >= 0.58 &&
                        pk.amplitude < p0RefAmp * 0.96) {
                        nonDivisorSympSubPen += 0.06 * swipeRatio(pk.amplitude);
                        continue;
                    }
                }
                ++subTonalCount;
                subTonalSqSum += pk.amplitude * pk.amplitude;
                bool rationalSub = false;
                for (int dSub = 2; dSub <= 24 && !rationalSub; ++dSub) {
                    const double mNear = std::round(u * static_cast<double>(dSub));
                    if (mNear >= 1.0 && mNear < static_cast<double>(dSub) &&
                        std::abs(u - mNear / static_cast<double>(dSub)) <= 0.022) {
                        rationalSub = true;
                    }
                }
                const double subW = rationalSub ? 0.94 : 0.64;
                negSum += subW * swipeRatio(pk.amplitude);
            } else {
                if (pk.snr < 3.05 || pk.amplitude < effStrongest * 0.055) continue;
                const double nearK = std::max(1.0, std::round(u));
                const double bEst = (isActiveContinuation && fletcher_.seeded)
                    ? (2.0 * fletcher_.alphaB * 0.00057762265)
                    : ((refinedHz < 68.0) ? 0.00012 : ((refinedHz < 155.0) ? 0.00022 : 0.00018));
                const double stiffU = u / std::sqrt(1.0 + bEst * std::max(0.0, nearK * nearK - 1.0));
                const double delta = std::clamp(std::abs(stiffU - std::round(stiffU)), 0.0, 0.5);
                const double deadzone = 0.055 + ((refinedHz >= 68.0 && nearK > 7.0) ? std::min(0.065, (nearK - 7.0) * 0.011) : 0.0);
                if (delta > deadzone) {
                    const double sinPen = std::sin(3.14159265358979323846 * delta);
                    // Strongly penalize 2/3 (or 8f/3 = 60 Hz) fractional subharmonics when a dominant peak sits right at 1.5x!
                    const double penW = (!isActiveContinuation && stiffU >= 1.43 && stiffU <= 1.57 &&
                                         pk.coherence >= 0.48 && pk.amplitude >= candBandStrongest * 0.42)
                        ? 1.18
                        : 0.50;
                    const double termPen = penW * swipeRatio(pk.amplitude) * sinPen / std::pow(nearK, 0.22);
                    if (hasBuzzingHarmonicComb && u >= 3.6) {
                        highBuzzChatterPen += termPen;
                    } else {
                        negSum += termPen;
                    }
                }
            }
        }
        if (nonDivisorSympSubPen > 0.0) {
            negSum += std::min(nonDivisorSympSubPen, posSum * 0.24);
        }
        if (highBuzzChatterPen > 0.0) {
            negSum += std::min(highBuzzChatterPen, posSum * 0.24);
        }
        if (subTonalCount >= 3) {
            negSum += 0.68 * swipeRatio(std::sqrt(subTonalSqSum));
        }
        // Block >1150 Hz 2f/3f overtones (including 1f+2f+4f strings above 960 Hz like C6 -> C7!)
        // whenever the true fundamental is simultaneously ringing strongly in the same spectrum!
        if (isMic && refinedHz > 1150.0 && upperHarmCnt <= 1 && !isActiveContinuation && !matchesLiveOctaveUp) {
            const double p0AmpCheck = fit.peaks[0] ? fit.peaks[0]->amplitude : effStrongest;
            bool activeUpperMidHarmonicPair = false;
            for (int divK : {2, 3}) {
                if (upperHarmCnt == 1 && divK != 2) continue;
                const double subExpect = refinedHz / static_cast<double>(divK);
                if (subExpect < ((upperHarmCnt == 0) ? 480.0 : 960.0)) continue;
                const auto* subPk = nearestPeak(peaks, subExpect, std::max(peaks.bin * 1.15, subExpect * 0.022));
                const double minAbsSub = (refinedHz >= 3200.0) ? (baseGate * 0.72) : (baseGate * 0.35);
                if (upperHarmCnt == 0) {
                    if (subPk && subPk->snr >= ((refinedHz >= 3200.0) ? 4.10 : 3.20) && subPk->sharpness >= 0.45 &&
                        subPk->amplitude >= std::max(minAbsSub, p0AmpCheck * 0.15)) {
                        activeUpperMidHarmonicPair = true;
                        break;
                    }
                } else {
                    if (subPk && subPk->snr >= 4.20 && subPk->sharpness >= 0.54 && subPk->coherence >= 0.50 &&
                        subPk->amplitude >= std::max(minAbsSub, p0AmpCheck * 0.65)) {
                        activeUpperMidHarmonicPair = true;
                        break;
                    }
                }
            }
            if (activeUpperMidHarmonicPair) continue;
        }
        // Block >1150 Hz low-amplitude random 1f+2f hiss/friction peak coincidences near the noise floor
        if (isMic && refinedHz > 1150.0 && !isActiveContinuation) {
            const auto* p0Pre = fit.peaks[0];
            const auto* p1Pre = fit.peaks[1];
            const bool cleanStrongLegatoP0 = (matchesLiveLegatoTarget && peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.52);
            const double minP0SnrReq = strongMode ? (((refinedHz >= 2020.0 && peaks.bgNoiseRatio < 0.29) || cleanStrongLegatoP0) ? 3.65 : 4.50)
                                                  : ((refinedHz >= 3200.0) ? 3.45 : 3.85);
            const bool strongTrue2f = (peaks.rawHiFlatness < 0.58 && p0Pre && p0Pre->amplitude >= baseGate * 0.24 &&
                                       p1Pre && p1Pre->snr >= 4.60 && p1Pre->sharpness >= 0.56 && p1Pre->coherence >= 0.62);
            if ((!p0Pre || p0Pre->amplitude < baseGate * 0.30 || p0Pre->snr < minP0SnrReq) && !strongTrue2f) {
                continue;
            }
        }
        // Block >1150 Hz isolated single-partial high overtone spikes (e.g. ~20f+ bridge-pick harmonics of open bass strings!),
        // broadband cloth/paper rustling, and pharyngeal breath/sigh ripples (hfl >= 0.56 & 280..950 Hz continuum),
        // while passing genuine D6..C8 piano/wind treble notes over <250 Hz wooden keybed/stand thuds!
        const bool hasStrongTreble2f = (peaks.rawHiFlatness < 0.58 && upperHarmCnt >= 1 &&
                                        fit.peaks[0] && fit.peaks[0]->amplitude >= baseGate * 0.30 &&
                                        fit.peaks[1] && fit.peaks[1]->snr >= 4.60 &&
                                        fit.peaks[1]->sharpness >= 0.56 && fit.peaks[1]->coherence >= 0.62);
        if (isMic && refinedHz >= 880.0 && refinedHz <= 1150.0 && upperHarmCnt == 0 && !hasStrongTreble2f && !isActiveContinuation) {
            const auto* p0Mid = fit.peaks[0];
            if (p0Mid) {
                const double localNb815 = std::max(1e-9, peaks.bandCleanRms(
                    refinedHz * 0.86, std::min(upperHz, refinedHz * 1.16)));
                const double aboveBandSq = std::pow(peaks.bandCleanRms(std::max(1150.0, refinedHz * 1.18), upperHz), 2.0);
                double ownOverPow = 0.0;
                for (std::size_t hi = 1; hi < fitCount; ++hi) {
                    if (fit.peaks[hi] && fit.peaks[hi]->hz >= std::max(1150.0, refinedHz * 1.18)) {
                        ownOverPow += fit.peaks[hi]->amplitude * fit.peaks[hi]->amplitude;
                    }
                }
                const double nonHarmAboveHiss = std::sqrt(std::max(0.0, aboveBandSq - ownOverPow * 1.35 - exemptAbove1150Sq * 2.0));
                const double minNbConc = (peaks.bin > 8.0) ? 0.43 : 0.53;
                if ((p0Mid->amplitude / localNb815) < minNbConc ||
                    ((p0Mid->amplitude / localNb815) < 0.66 && (peaks.bgNoiseRatio >= 0.14 || peaks.rawHiFlatness >= 0.42) &&
                     nonHarmAboveHiss >= p0Mid->amplitude * 0.45) ||
                    ((peaks.bgNoiseRatio >= 0.15 || peaks.rawHiFlatness >= 0.44) &&
                     nonHarmAboveHiss >= p0Mid->amplitude * (strongMode ? 0.58 : 0.65))) {
                    continue;
                }
            }
        }
        if (isMic && refinedHz > 1150.0 && !hasStrongTreble2f && !isActiveContinuation) {
            const double lowBodyRms = peaks.bandCleanRms(68.0, 620.0);
            const double highSpikeCeil = std::max(2600.0, std::min(upperHz, refinedHz * 1.30));
            const double highSpikeRms = std::max(1e-9, peaks.bandCleanRms(1150.0, highSpikeCeil));
            const auto* p0 = fit.peaks[0];
            if (!p0 || p0->amplitude < baseGate * 0.30) continue;
            const double localNbRms = std::max(1e-9, peaks.bandCleanRms(
                std::max(900.0, refinedHz * 0.88), std::min(upperHz, refinedHz * 1.14)));
            if ((peaks.bgNoiseRatio >= 0.24 && peaks.rawHiFlatness >= 0.60 &&
                 (p0->amplitude / localNbRms) < 0.50 && p0->snr < 6.00) ||
                (peaks.bgNoiseRatio >= 0.40 && peaks.rawHiFlatness >= 0.70 && p0->snr < 6.40)) {
                continue;
            }
            const double keyThudLowRms = peaks.bandCleanRms(68.0, 250.0);
            const double breathFormantRms = peaks.bandCleanRms(280.0, 950.0);
            if (strongMode && peaks.bgNoiseRatio >= 0.19 && peaks.rawHiFlatness >= 0.56 &&
                keyThudLowRms < breathFormantRms * 2.20 && p0->snr < 8.20) {
                continue;
            }
            const bool extremeMidRumbleOverTinyTreble = (peaks.rawHiFlatness >= 0.58 &&
                                                         peaks.bgNoiseRatio >= 0.12 &&
                                                         keyThudLowRms < breathFormantRms * 1.35 &&
                                                         breathFormantRms > highSpikeRms * 10.0 &&
                                                         p0->amplitude < breathFormantRms * 0.035 &&
                                                         p0->snr < 5.50);
            const bool nearGateMicroFlicker = (peaks.musicalRms < baseGate * 4.8);
            const bool midContinuumDominated = extremeMidRumbleOverTinyTreble ||
                                               ((!onsetActive || peaks.rawHiFlatness >= 0.56 || nearGateMicroFlicker) &&
                                                peaks.bgNoiseRatio >= 0.19 &&
                                                keyThudLowRms < breathFormantRms * (peaks.rawHiFlatness >= 0.56 ? 2.45 : 1.65) &&
                                                breathFormantRms > highSpikeRms * (peaks.rawHiFlatness >= 0.56 ? 1.55 : 2.10) &&
                                                p0->amplitude < breathFormantRms * (peaks.rawHiFlatness >= 0.56 ? 0.34 : 0.30) &&
                                                p0->snr < (peaks.rawHiFlatness >= 0.56 ? 10.50 : 8.50));
            if (midContinuumDominated) {
                continue;
            }
            const double p0RefAmp = p0 ? p0->amplitude : effStrongest;
            int subRawLowCount = 0;
            int midAbove360TonalCnt = 0;
            const double coherentLowCeil = refinedHz * 0.89;
            for (const auto& pk : peaks.peaks) {
                if (pk.hz < minSubCheckHz) continue;
                if (pk.hz >= refinedHz * 0.89) break;
                if (isExemptPassiveOverlapPeak(pk.hz)) continue;
                if (refinedHz >= 1850.0 && pk.hz <= 1145.0 && isIsolatedWoodenActionKnock(peaks, nullptr, pk.hz, refinedHz)) continue;
                if (pk.snr >= 2.05 && pk.sharpness >= 0.34 &&
                    pk.amplitude >= std::max(ctx_.gate_ * 0.045, effStrongest * 0.0035)) {
                    ++subRawLowCount;
                    // Any sharp high-SNR musical overtone in [keyThudCeilHz, 0.89*f0) (even during onset before phase coherence settles,
                    // e.g. adjacent high-order string partials below a dominant upper harmonic!) cannot be a wooden keybed/hammer-rail thud!
                    if (pk.hz >= keyThudCeilHz && pk.hz <= coherentLowCeil &&
                        pk.amplitude >= std::max(ctx_.gate_ * 0.16, p0RefAmp * ((refinedHz >= 2850.0) ? 0.55 : 0.065)) &&
                        pk.snr >= ((refinedHz >= 2850.0) ? 4.10 : 3.25) && pk.sharpness >= 0.50) {
                        ++midAbove360TonalCnt;
                    }
                }
            }
            const double rawHiTrebleRms2 = peaks.bandCleanRms(std::max(750.0, refinedHz * 0.65), upperHz);
            const double hiTrebleRms = std::max(1e-9, std::sqrt(std::max(0.0, rawHiTrebleRms2 * rawHiTrebleRms2 - exemptHiTrebleBandSq)));
            const double minHiToLoRatio = (refinedHz >= 2850.0) ? 0.0045 : ((refinedHz >= 2000.0) ? 0.0090 : 0.022);
            const bool cleanStrongLegatoGen = (matchesLiveLegatoTarget && peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.52);
            const double minGenSnr = strongMode ? (((refinedHz >= 2020.0 && peaks.bgNoiseRatio < 0.29) || cleanStrongLegatoGen) ? 3.65 : ((peaks.bgNoiseRatio >= 0.32) ? 6.40 : 4.72)) : ((refinedHz >= 3200.0) ? 3.45 : 3.85);
            const double minGenSharp = (refinedHz >= 3200.0) ? 0.56 : 0.60;
            const bool strongSubGuardOk = !strongMode || subRawLowCount <= 2 || (refinedHz >= 2850.0 && midAbove360TonalCnt == 0) || (p0 && p0->snr >= 7.2);
            const bool cleanDiscreteHiPeak = ((harmRms / hiTrebleRms) >= 0.56) ||
                                             (isHighTrebleMic && (harmRms / hiTrebleRms) >= 0.24 &&
                                              p0 && p0->snr >= minGenSnr &&
                                              p0->amplitude >= maxOtherHiPeakAmp * 0.76);
            const bool noMidOvertoneComb = (midRangeCoherentSubCnt == 0 && midAbove360TonalCnt == 0 &&
                                            (refinedHz >= 2850.0 || lowThudBandCoherentCnt <= (strongMode ? 1 : 2)));
            const double minOnsetSnr = strongMode ? ((refinedHz >= 2600.0) ? 4.9 : 5.7) : ((refinedHz >= 2850.0) ? 4.8 : 5.6);
            const double minOnsetSharp = (refinedHz >= 2850.0) ? 0.60 : 0.64;
            const bool pureHighOverKeyThud = (refinedHz >= 2300.0 && subTonalCount == 0 && p0 &&
                                              (!strongMode || p0->snr >= 4.7) && p0->snr >= 4.5 &&
                                              p0->coherence >= 0.65 && p0->sharpness >= 0.65 &&
                                              p0->amplitude >= baseGate * 0.42);
            const bool genuineTrebleNote = (p0 && p0->snr >= minGenSnr && p0->sharpness >= minGenSharp &&
                                            strongSubGuardOk &&
                                            (p0->coherence >= 0.50 || (onsetActive && p0->snr >= minOnsetSnr && p0->sharpness >= minOnsetSharp)) &&
                                            cleanDiscreteHiPeak &&
                                            noMidOvertoneComb && subTonalCount <= 1 &&
                                            (pureHighOverKeyThud ||
                                             highSpikeRms >= lowBodyRms * minHiToLoRatio ||
                                             (p0->snr >= minGenSnr + 0.8 && p0->coherence >= 0.68 && p0->amplitude >= lowBodyRms * 0.0035)));
            // Distinguish a persistent isolated treble line above the
            // keybed transient from an actual coherent lower comb.
            const bool independentTreble = confirmedLine && cleanDiscreteHiPeak && subTonalCount <= 1;
            if (!genuineTrebleNote && !independentTreble &&
                (subTonalCount >= 2 || subRawLowCount >= 1 || lowBodyRms >= highSpikeRms * 0.14)) {
                continue;
            }
        }

        double combScore = std::max(0.0, posSum - negSum);
        if (confirmedLine && fit.peaks[0] && subTonalCount <= 1 &&
            ((refinedHz >= 3200.0 && fit.peaks[0]->snr >= 8.5 &&
              fit.peaks[0]->coherence >= 0.88 && fit.peaks[0]->sharpness >= 0.80) ||
             (refinedHz >= 2300.0 && fit.peaks[0]->snr >= 5.20 &&
              fit.peaks[0]->coherence >= 0.72 && fit.peaks[0]->sharpness >= 0.62 &&
              peaks.bgNoiseRatio < 0.24 && peaks.rawHiFlatness < 0.66))) {
            const double hiBandRef = std::max(1e-6, peaks.bandCleanRms(
                refinedHz * 0.88, std::min(upperHz, refinedHz * 1.12)));
            const double localRatio = std::clamp(fit.peaks[0]->amplitude / (hiBandRef * 1.08), 0.0, 1.0);
            combScore = std::max(combScore, 0.62 * localRatio);
        }
        if (resonantLine) {
            combScore = std::max(combScore, std::min(0.86, line->amplitude / peaks.rawSpectralRms * 0.80));
        }
        if (combScore <= 0.05) continue;

        // Gate lag clarity by spectral comb support; derive comb-backed periodicity for >=815 Hz treble
        // (where sympathetic lower strings swamp wideband 12 kHz NSDF) and verified multi-harmonic buzzing strings!
        const double combGate = std::clamp(combScore / 0.34, 0.10, 1.0);
        const double synLag = std::clamp(combScore * 0.96, 0.0, 0.98);
        const bool cleanHighSinusoid815 = (refinedHz >= 880.0 && refinedHz <= 1150.0 && fit.peaks[0] &&
                                           fit.peaks[0]->snr >= 3.85 && p0Sharp >= 0.58);
        const double buzzCombLagFloor = hasBuzzingHarmonicComb
            ? std::min(0.74, combScore * 0.88 + 0.04 * std::min(6, std::max(2, upperHarmCnt)))
            : 0.0;
        const double effLagTerm = (refinedHz > 1150.0)
            ? synLag
            : ((cleanHighSinusoid815 || resonantLine)
                ? std::max(lagClarity * combGate, synLag)
                : ((refinedHz > 880.0)
                    ? std::max(lagClarity * combGate, synLag * ((refinedHz - 880.0) / 270.0))
                    : std::max(lagClarity * combGate, buzzCombLagFloor)));
        const double effClarity = (refinedHz > 1150.0)
            ? std::clamp(0.48 + fit.snrScore * 0.05, 0.55, 0.98)
            : ((cleanHighSinusoid815 || resonantLine)
                ? std::clamp(0.48 + fit.snrScore * 0.05, 0.58, 0.98)
                : (hasBuzzingHarmonicComb
                    ? std::max(effLagTerm, std::clamp(0.46 + combScore * 0.44, 0.0, 0.92))
                    : std::max(effLagTerm, std::clamp(0.32 + combScore * 0.42, 0.0, 0.90))));

        double totalScore = 1.70 * combScore +
                            1.25 * effLagTerm +
                            0.12 * std::min(15.0, fit.snrScore) * combGate;

        // Fresh pluck onset bonus for newly excited string (never for the old string we just left!)
        const bool isJustLeftOldNote = (lingerOldHz > 0.0 && std::abs(cents(refinedHz, lingerOldHz)) <= 65.0);
        const bool reStrikeOfActiveSub55Bass = (isMic && prevHz >= 26.0 && prevHz < 54.0 &&
                                                refinedHz <= 165.0 &&
                                                CausalPitchHmm::isUpperIntegerOvertone(refinedHz, prevHz) &&
                                                nearestPeak(peaks, prevHz * 4.0, std::max(peaks.bin * 0.5, prevHz * 0.08)) != nullptr);
        const bool dominantNewFundamentalOnImpact = (onsetActive && !reStrikeOfActiveSub55Bass &&
                                                     ((refinedHz > prevHz * 1.80 &&
                                                       fit.peaks[0] && fit.peaks[0]->amplitude >= effStrongest * 0.28 &&
                                                       upperHarmCnt >= 1) ||
                                                      (prevHz > 900.0 && refinedHz < prevHz * 0.56 &&
                                                       hasReal1f &&
                                                       (upperHarmCnt >= 2 || (refinedHz >= 700.0 && upperHarmCnt >= 1)))));
        const bool bandLimitedSingleTreble = (refinedHz > 2300.0 && hasReal1f && fit.peaks[0] &&
                                              fit.peaks[0]->snr >= ((strongMode && refinedHz < 2600.0) ? 4.4 : 4.0) &&
                                              fit.peaks[0]->sharpness >= 0.58 && subTonalCount == 0);
        if (onsetActive && prevHz > 0.0 && !isActiveContinuation && !isJustLeftOldNote &&
            (!CausalPitchHmm::isIntegerHarmonicOrSub(refinedHz, prevHz) || dominantNewFundamentalOnImpact) &&
            (hasReal1f || upperHarmCnt >= 3 || hasBroadbandLadder) &&
            (tonalHarmCnt >= 2 || bandLimitedSingleTreble)) {
            totalScore += 0.52;
        }

        const int stateIdx = resolveHmmStateIndex(refinedHz, matchedStr);
        auto& slot = outStates[static_cast<std::size_t>(stateIdx)];
        if (!slot.valid || totalScore > slot.score) {
            slot.valid = true;
            slot.stateIdx = stateIdx;
            slot.matchedString = matchedStr;
            slot.hz = refinedHz;
            slot.targetHz = targetHz;
            slot.score = totalScore;
            slot.clarity = std::clamp(effClarity, 0.0, 1.0);
            slot.snrProm = std::clamp(fisherSum / (fisherSum + 14.0), 0.02, 1.0);
        }
        if (refinedHz < 1145.0 && (upperHarmCnt >= 2 || hasBuzzingHarmonicComb || (refinedHz >= 700.0 && upperHarmCnt >= 1 && hasReal1f)) && (hasUnitHarmonicGcd(fit.evidence) || hasReal1f) &&
            (lagClarity >= 0.46 || hasBroadbandLadder || hasBuzzingHarmonicComb) && totalScore > bestMultiHarmLowScore) {
            bestMultiHarmLowScore = totalScore;
        }
    }
    // If a genuine multi-harmonic periodic note (<950 Hz, e.g. guitar 6E2..1E4) is decisively resolved in this frame,
    // suppress isolated <2850 Hz single-partial overtone spikes (e.g. 4f=E6 on 1E4, 21f=A6 on 6E2)!
    if (isMic && bestMultiHarmLowScore >= (strongMode ? 1.55 : 1.85)) {
        for (auto& st : outStates) {
            if (!st.valid || st.hz <= 1150.0 || st.hz >= 2850.0) continue;
            if (prevHz > 0.0 && std::abs(cents(st.hz, prevHz)) <= 62.0) continue;
            if (legatoTargetHz > 0.0 && std::abs(cents(st.hz, legatoTargetHz)) <= 48.0) continue;
            const Fit hiFit = fitAt(st.hz, peaks, 4);
            const bool hasReal2f = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.80 &&
                                    hiFit.peaks[0] && hiFit.peaks[1]->amplitude >= hiFit.peaks[0]->amplitude * 0.05);
            if (!hasReal2f) {
                st = SwipeCandidate{};
            }
        }
    }
}

}  // namespace model110::detail
