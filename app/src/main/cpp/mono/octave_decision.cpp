#include "mono/mono_engine.hpp"

namespace model110::detail {

double MonoEngine::freshLowerSeries(const PeakFrame& fast, const PeakFrame& slow,
                               const Peak& high, double activeHz) noexcept {
    if (activeHz >= 860.0) return 0.0;
    for (int n = 10; n >= 2; --n) {
        const double root = high.hz / static_cast<double>(n);
        if (root < 90.0 || root > 1150.0 || std::abs(cents(root, activeHz)) < 68.0 ||
            CausalPitchHmm::isUpperIntegerOvertone(root, activeHz)) continue;
        auto fresh = [&](int h) noexcept {
            const double hz = h * root;
            const double nearOld = std::max(1.0, std::round(hz / activeHz)) * activeHz;
            if (std::abs(cents(hz, nearOld)) < 42.0) return false;
            const auto* p = nearestPeak(fast, hz, std::max(fast.bin * 0.85, hz * 0.016));
            return p && p->snr >= 3.0 && p->sharpness >= 0.40 &&
                p->amplitude >= std::max(high.amplitude * (h == 1 ? 0.065 : 0.16),
                                         slow.cleanAmpNearHz(hz) * 1.24);
        };
        if (!fresh(1)) continue;
        for (int h = 2; h <= 6; ++h) {
            if (h % n != 0 && fresh(h)) return root;
        }
    }
    return 0.0;
}

bool MonoEngine::isIsolatedWoodenActionKnock(const PeakFrame& pf,
                                        const PeakFrame* altPf,
                                        double pkHz,
                                        double candTrebleHz) noexcept {
    if (candTrebleHz < 1850.0 || pkHz < 360.0 || pkHz > 1145.0 || pkHz >= candTrebleHz * 0.48) {
        return false;
    }
    for (int k : {2, 3}) {
        if (std::abs(cents(candTrebleHz, pkHz * static_cast<double>(k))) <= 46.0) {
            return false;
        }
    }
    if (pkHz < 850.0 && std::abs(cents(candTrebleHz, pkHz * 4.0)) <= 42.0) {
        const double lowThud = pf.bandCleanRms(68.0, 260.0);
        const double pkAmp = std::max(1e-9, pf.cleanAmpNearHz(pkHz));
        if (lowThud < pkAmp * 0.45) {
            return false;
        }
    }
    auto hasHarmIn = [&](const PeakFrame& f, double hHz) noexcept -> bool {
        if (hHz >= 4780.0 || std::abs(cents(hHz, candTrebleHz)) <= 55.0) return false;
        const auto* ph = nearestPeak(f, hHz, std::max(f.bin * 1.25, hHz * 0.022));
        return (ph && ph->snr >= 2.65 && ph->sharpness >= 0.38);
    };
    if (hasHarmIn(pf, pkHz * 2.0) || hasHarmIn(pf, pkHz * 3.0)) return false;
    if (altPf && (hasHarmIn(*altPf, pkHz * 2.0) || hasHarmIn(*altPf, pkHz * 3.0))) return false;

    const PeakFrame& checkPf = altPf ? *altPf : pf;
    for (int divM = 2; divM <= 7; ++divM) {
        const double f0 = pkHz / static_cast<double>(divM);
        if (f0 < 60.0) break;
        if (f0 > 480.0) continue;
        int sibHits = 0;
        for (int m = 1; m <= 6; ++m) {
            if (m == divM) continue;
            const double fm = f0 * static_cast<double>(m);
            const auto* pm = nearestPeak(checkPf, fm, std::max(checkPf.bin * 1.15, fm * 0.020));
            if (pm && pm->snr >= 2.75 && pm->sharpness >= 0.38) {
                if (++sibHits >= 2) return false;
            }
        }
    }
    return true;
}

double MonoEngine::resolvedLowLadder(const PeakFrame& pf) noexcept {
    for (const auto& root : pf.peaks) {
        if (root.hz > 1150.0) break;
        if (root.hz < 4.0 * pf.bin || root.snr < 3.25 ||
            (root.sharpness < 0.30 && root.snr < 8.0) ||
            root.amplitude < pf.strongest * 0.075) continue;
        int hits = 1;
        // Refit the spacing as each order arrives. Multiplying the
        // short-window 1f bin error by k loses valid 4f..7f peaks.
        double sumKF = root.hz, sumKK = 1.0;
        for (int k = 2; k <= 7; ++k) {
            const double expected = k * (sumKF / sumKK);
            const auto* pk = nearestPeak(pf, expected, std::max(0.90 * pf.bin, 0.009 * expected));
            if (pk && pk->snr >= 3.0 && (pk->sharpness >= 0.28 || pk->snr >= 8.0 ||
                (pk->coherence >= 0.75 && pk->sharpness >= 0.20)) &&
                pk->amplitude >= std::max(pf.strongest * 0.025, root.amplitude * 0.07)) {
                sumKF += k * pk->hz;
                sumKK += k * k;
                if (++hits >= 5 || (hits == 4 && root.hz >= 880.0)) return sumKF / sumKK;
            } else if (k <= 3) break;
        }
    }
    return 0.0;
}

bool MonoEngine::hasIndependentLowerNote(const PeakFrame& pf, double f0, const Peak& upper) noexcept {
    const auto order = static_cast<int>(std::lround(upper.hz / f0));
    if (order < 2) return true;
    int independent = 0;
    for (int k = 1; k <= 7; ++k) {
        if (k % order == 0) continue;
        const auto* p = nearestStiffPeak(pf, k * f0, k);
        if (!p || p->snr < 3.5 || p->sharpness < 0.38 ||
            p->amplitude < upper.amplitude * 0.08) continue;
        if (k == 1 && p->amplitude >= upper.amplitude * 0.62 && p->snr >= 5.0)
            return true;
        if (++independent >= 2) return true;
    }
    return false;
}

void MonoEngine::suppressOvertones(HopEvidence& hop) {
    if (hop.chromaticMode && (!hmm_.isVoiced() || hmm_.activeHz_ >= 740.0)) {
        double fastPureHiHz = 0.0;
        double fastPureHiAmp = 0.0;
        auto scanPureHi = [&](const PeakFrame& pf) {
            for (const auto& pk : pf.peaks) {
                if (pk.hz < 740.0 || pk.hz > hop.upperHz) continue;
                const bool qualHi = (pk.snr >= 5.20 && pk.sharpness >= 0.54) ||
                                    (pk.hz >= 1150.0 && pk.snr >= 3.85 && pk.sharpness >= 0.58 && pk.coherence >= 0.55);
                if (!qualHi ||
                    pk.amplitude < std::max(hop.baseGate * 0.40, pf.musicalStrongest * 0.07)) {
                    continue;
                }
                bool subRoot = false;
                for (int divK : {2, 3, 4, 5}) {
                    const double sf = pk.hz / static_cast<double>(divK);
                    if (sf < 185.0) continue;
                    const auto* spk1 = nearestPeak(pf, sf, std::max(pf.bin * 1.30, sf * 0.025));
                    const auto* spk2 = nearestPeak(*hop.activeMonoPeaks, sf, std::max(hop.activeMonoPeaks->bin * 1.30, sf * 0.025));
                    if ((spk1 && spk1->snr >= 3.10 && spk1->sharpness >= 0.40 && spk1->amplitude >= pk.amplitude * 0.12) ||
                        (spk2 && spk2->snr >= 3.10 && spk2->sharpness >= 0.40 && spk2->amplitude >= pk.amplitude * 0.12)) {
                        subRoot = true;
                        break;
                    }
                }
                if (!subRoot && pk.amplitude > fastPureHiAmp) {
                    fastPureHiHz = pk.hz;
                    fastPureHiAmp = pk.amplitude;
                }
            }
        };
        scanPureHi(hop.peaks);
        if (hop.activeMonoPeaks != &hop.peaks) {
            scanPureHi(*hop.activeMonoPeaks);
        }
        if (hop.shortTreblePeaks.has_value()) {
            scanPureHi(*hop.shortTreblePeaks);
        }
        if (fastPureHiHz >= 740.0) {
            for (int s = 1; s <= hop.nActiveVoices; ++s) {
                auto& lc = hop.stateObs[static_cast<std::size_t>(s)];
                if (lc.valid && fastPureHiHz >= 780.0 && lc.hz >= 260.0 && lc.hz < 520.0 &&
                    std::abs(cents(fastPureHiHz, lc.hz * 3.0)) <= 48.0) {
                    const Fit lf3 = fitAt(lc.hz, *hop.activeMonoPeaks, 4);
                    const double a1 = (lf3.peaks[0] && lf3.peaks[0]->snr >= 2.50) ? lf3.peaks[0]->amplitude : 0.0;
                    const double a2 = (lf3.peaks[1] && lf3.peaks[1]->snr >= 2.80) ? lf3.peaks[1]->amplitude : 0.0;
                    const double a3 = (lf3.peaks[2] && lf3.peaks[2]->snr >= 2.80) ? lf3.peaks[2]->amplitude : 0.0;
                    const double a4 = (lf3.peaks[3] && lf3.peaks[3]->snr >= 2.80) ? lf3.peaks[3]->amplitude : 0.0;
                    const Fit lf3Mid = fitAt(lc.hz, hop.peaks, 4);
                    const double m1 = (lf3Mid.peaks[0] && lf3Mid.peaks[0]->snr >= 2.50) ? lf3Mid.peaks[0]->amplitude : 0.0;
                    const double m2 = (lf3Mid.peaks[1] && lf3Mid.peaks[1]->snr >= 2.80) ? lf3Mid.peaks[1]->amplitude : 0.0;
                    const double m3 = (lf3Mid.peaks[2] && lf3Mid.peaks[2]->snr >= 2.80) ? lf3Mid.peaks[2]->amplitude : 0.0;
                    const double m4 = (lf3Mid.peaks[3] && lf3Mid.peaks[3]->snr >= 2.80) ? lf3Mid.peaks[3]->amplitude : 0.0;
                    const double refMain3 = std::max(a3, hop.baseGate);
                    const double refMid3  = std::max(m3, hop.baseGate);
                    const bool hollowMain = (a3 > 0.0 && a1 < refMain3 * 0.55 && a2 < refMain3 * 0.10 && a4 < refMain3 * 0.10);
                    const bool hollowMid  = (m3 == 0.0) || (m1 < refMid3 * 0.55 && m2 < refMid3 * 0.10 && m4 < refMid3 * 0.10);
                    if (hollowMain && hollowMid) {
                        lc = SwipeCandidate{};
                        continue;
                    }
                }
                if (!lc.valid || lc.hz < 26.0 || lc.hz >= 210.0 || fastPureHiHz <= lc.hz * 4.5) continue;
                int sbCnt = 0;
                const auto* mainHiPk = nearestPeak(*hop.activeMonoPeaks, fastPureHiHz,
                                                   std::max(hop.activeMonoPeaks->bin * 2.2, fastPureHiHz * 0.024));
                const double mainHiRefAmp = mainHiPk ? mainHiPk->amplitude : (fastPureHiAmp * 0.50);
                const auto* midHiPk = nearestPeak(hop.peaks, fastPureHiHz,
                                                  std::max(hop.peaks.bin * 2.2, fastPureHiHz * 0.024));
                const double midHiRefAmp = midHiPk ? midHiPk->amplitude : (fastPureHiAmp * 0.65);
                for (int step : {-2, -1, 1, 2}) {
                    const double sbHz = fastPureHiHz + static_cast<double>(step) * lc.hz;
                    if (sbHz < 160.0 || sbHz > hop.upperHz || std::abs(sbHz - fastPureHiHz) < 22.0) continue;
                    const double tolMain = std::max(hop.activeMonoPeaks->bin * 1.6, lc.hz * 0.085);
                    const double tolMid  = std::max(hop.peaks.bin * 1.6, lc.hz * 0.085);
                    const auto* sbMain = nearestPeak(*hop.activeMonoPeaks, sbHz, tolMain);
                    const auto* sbMid  = nearestPeak(hop.peaks, sbHz, tolMid);
                    bool hitSb = (sbMain && sbMain->snr >= 2.70 && sbMain->amplitude >= mainHiRefAmp * 0.12) ||
                                 (sbMid  && sbMid->snr  >= 2.85 && sbMid->amplitude  >= midHiRefAmp  * 0.14);
                    if (!hitSb && hop.shortTreblePeaks.has_value() && lc.hz >= 78.0) {
                        const auto* sbSh = nearestPeak(*hop.shortTreblePeaks, sbHz,
                                                       std::max(hop.shortTreblePeaks->bin * 1.35, lc.hz * 0.085));
                        if (sbSh && sbSh->snr >= 4.20 && sbSh->amplitude >= fastPureHiAmp * 0.24) {
                            hitSb = true;
                        }
                    }
                    if (hitSb) ++sbCnt;
                }
                if (sbCnt >= ((lc.hz < 64.0) ? 2 : 1)) continue;
                if (lc.hz < 64.0) {
                    const PeakFrame& lowPf = (hop.fromSubBass[static_cast<std::size_t>(s)] && hop.subBassPeaks.has_value())
                        ? *hop.subBassPeaks
                        : *hop.activeMonoPeaks;
                    const Fit lfSub = fitAt(lc.hz, lowPf, 10);
                    double maxSubA = hop.baseGate * 0.5;
                    double subPow = 0.0;
                    int subOwn2to10 = 0;
                    int curSubRun = 0, maxSubRun = 0;
                    for (std::size_t hi = 0; hi < 10; ++hi) {
                        if (lfSub.peaks[hi] && lfSub.peaks[hi]->snr >= 2.70 && lfSub.peaks[hi]->sharpness >= 0.40) {
                            maxSubA = std::max(maxSubA, lfSub.peaks[hi]->amplitude);
                            subPow += lfSub.peaks[hi]->amplitude * lfSub.peaks[hi]->amplitude;
                            if (hi >= 1) ++subOwn2to10;
                            ++curSubRun;
                            maxSubRun = std::max(maxSubRun, curSubRun);
                        } else {
                            curSubRun = 0;
                        }
                    }
                    const bool genuineSubBassLadder = (subOwn2to10 >= 4 && maxSubRun >= 3 &&
                                                       subPow >= (fastPureHiAmp * fastPureHiAmp) * 0.14);
                    if (!genuineSubBassLadder && fastPureHiAmp >= maxSubA * 0.16) {
                        lc = SwipeCandidate{};
                    }
                    continue;
                }
                const Fit lf4 = fitAt(lc.hz, *hop.activeMonoPeaks, 10);
                const double l0a = (lf4.peaks[0] && lf4.peaks[0]->snr >= 2.40) ? lf4.peaks[0]->amplitude : 0.0;
                double maxLow16 = std::max(l0a, hop.baseGate * 0.5);
                double lowPow16 = l0a * l0a;
                int own26 = 0;
                int own7to10 = 0;
                bool hasOdd135 = (lf4.peaks[0] && lf4.peaks[0]->snr >= 2.65);
                for (std::size_t hi = 1; hi < 6; ++hi) {
                    if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.70) {
                        maxLow16 = std::max(maxLow16, lf4.peaks[hi]->amplitude);
                        lowPow16 += lf4.peaks[hi]->amplitude * lf4.peaks[hi]->amplitude;
                    }
                }
                for (std::size_t hi = 1; hi < 6; ++hi) {
                    if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.70 && lf4.peaks[hi]->amplitude >= maxLow16 * 0.06) {
                        ++own26;
                        if (hi == 2 || hi == 4) hasOdd135 = true;
                    }
                }
                for (std::size_t hi = 6; hi < 10; ++hi) {
                    if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.90 && lf4.peaks[hi]->sharpness >= 0.42 &&
                        lf4.peaks[hi]->amplitude >= maxLow16 * 0.06) {
                        ++own7to10;
                    }
                }
                const bool hasOwn23 =
                    (lf4.peaks[1] && lf4.peaks[1]->snr >= 3.00 && lf4.peaks[1]->amplitude >= maxLow16 * 0.08 &&
                     lf4.peaks[2] && lf4.peaks[2]->snr >= 2.85 && lf4.peaks[2]->amplitude >= maxLow16 * 0.06);
                const bool richOwnSeries = ((own26 + own7to10) >= 4) ||
                                           (own26 >= 2 && hasOdd135 && lowPow16 >= (mainHiRefAmp * mainHiRefAmp) * 0.10);
                if (!hasOwn23 && !richOwnSeries && mainHiRefAmp >= maxLow16 * 0.18) {
                    lc = SwipeCandidate{};
                }
            }
        }
    }
    // Disjoint sets: no candidate may contribute to its own rejection.
    constexpr double lowCeilingHz = 1150.0;
    double bestMergedLowScore = 0.0;
    double domUpperMidPairPow = 0.0;
    int domUpperMidIdx = -1;
    for (int s = 1; s <= hop.nActiveVoices; ++s) {
        const auto& c = hop.stateObs[static_cast<std::size_t>(s)];
        if (c.valid && c.hz >= 65.0 && c.hz <= lowCeilingHz) {
            bool skipIsolatedMidHiKnock = false;
            if (c.hz >= 880.0 &&
                (!hmm_.isVoiced() || hmm_.activeHz_ >= 1145.0)) {
                const PeakFrame& mhPf = (hop.fromShortTreble[static_cast<std::size_t>(s)] && hop.shortTreblePeaks.has_value())
                    ? *hop.shortTreblePeaks
                    : *hop.activeMonoPeaks;
                const Fit mh4 = fitAt(c.hz, mhPf, 4);
                const double p0A = mh4.peaks[0] ? mh4.peaks[0]->amplitude : (hop.baseGate * 0.5);
                const bool own23 =
                    (mh4.peaks[1] && mh4.peaks[1]->snr >= 2.95 && mh4.peaks[1]->sharpness >= 0.42 &&
                     mh4.peaks[1]->amplitude >= p0A * 0.045) ||
                    (mh4.peaks[2] && mh4.peaks[2]->snr >= 2.95 && mh4.peaks[2]->sharpness >= 0.42 &&
                     mh4.peaks[2]->amplitude >= p0A * 0.035);
                if (!own23) {
                    for (int hs = 1; hs <= hop.nActiveVoices; ++hs) {
                        const auto& hc = hop.stateObs[static_cast<std::size_t>(hs)];
                        if (hc.valid && hc.hz > std::max(1480.0, c.hz * 1.55) &&
                            std::abs(cents(hc.hz, c.hz * 2.0)) > 45.0 &&
                            std::abs(cents(hc.hz, c.hz * 3.0)) > 45.0) {
                            skipIsolatedMidHiKnock = true;
                            break;
                        }
                    }
                }
            }
            if (!skipIsolatedMidHiKnock && c.score > bestMergedLowScore) bestMergedLowScore = c.score;
            if (c.hz >= 480.0 && c.score >= 1.26) {
                const Fit mFit = fitAt(c.hz, *hop.activeMonoPeaks, 2);
                if (mFit.peaks[0] && mFit.peaks[0]->snr >= 3.00 &&
                    mFit.peaks[1] && mFit.peaks[1]->snr >= 3.00) {
                    const double pairPow = mFit.peaks[0]->amplitude * mFit.peaks[0]->amplitude +
                                           mFit.peaks[1]->amplitude * mFit.peaks[1]->amplitude;
                    if (pairPow > domUpperMidPairPow) {
                        domUpperMidPairPow = pairPow;
                        domUpperMidIdx = s;
                    }
                }
            }
        }
    }
    const double lowDomThresh = hop.strongMode ? 1.55 : 1.75;
    if (bestMergedLowScore >= 1.26) {
        const double prevRef = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& c = hop.stateObs[static_cast<std::size_t>(s)];
            if (!c.valid || c.hz <= lowCeilingHz) continue;
            const PeakFrame& hiFrame = (hop.fromShortTreble[static_cast<std::size_t>(s)] && hop.shortTreblePeaks.has_value())
                ? *hop.shortTreblePeaks
                : *hop.activeMonoPeaks;
            const Fit hiFit = fitAt(c.hz, hiFrame, 4);
            const double hi1fAmp = hiFit.peaks[0] ? hiFit.peaks[0]->amplitude : 0.0;
            const bool hasReal2f = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.85 &&
                                    hiFit.peaks[0] && hiFit.peaks[1]->amplitude >= hiFit.peaks[0]->amplitude * 0.06);
            bool integerOvertoneOfLow = false;
            double lowBaseMaxAmp = 0.0;
            double lowFund1fAmp = 0.0;
            int bestLowIdx = -1;
            for (int ls = 1; ls <= hop.nActiveVoices; ++ls) {
                const auto& lc = hop.stateObs[static_cast<std::size_t>(ls)];
                if (ls == s || !lc.valid || lc.hz < 30.0 || lc.hz > lowCeilingHz || lc.score < 1.26) continue;
                if (CausalPitchHmm::isUpperIntegerOvertone(c.hz, lc.hz)) {
                    const Fit lFit = fitAt(lc.hz, *hop.activeMonoPeaks, 4);
                    if (((lc.hz < 210.0 && c.hz > lc.hz * 7.5) ||
                         (lc.hz >= 850.0 && c.hz > lc.hz * 3.5)) &&
                        !(lFit.peaks[1] && lFit.peaks[1]->snr >= 2.80) &&
                        !(lFit.peaks[2] && lFit.peaks[2]->snr >= 2.80)) {
                        continue;
                    }
                    if (lc.hz >= 360.0 && lc.hz < 520.0 && c.hz >= 1145.0 &&
                        std::abs(cents(c.hz, lc.hz * 3.0)) <= 48.0) {
                        const double same3Main = (lFit.peaks[2] && lFit.peaks[2]->snr >= 2.40)
                            ? lFit.peaks[2]->amplitude : hi1fAmp;
                        const Fit lFitMid = fitAt(lc.hz, hop.peaks, 4);
                        const double same3Mid = (lFitMid.peaks[2] && lFitMid.peaks[2]->snr >= 2.40)
                            ? lFitMid.peaks[2]->amplitude : hi1fAmp;
                        const bool realLowMain =
                            (lFit.peaks[1] && lFit.peaks[1]->snr >= 2.85 && lFit.peaks[1]->amplitude >= same3Main * 0.10) ||
                            (lFit.peaks[0] && lFit.peaks[0]->snr >= 2.60 && lFit.peaks[0]->amplitude >= same3Main * 0.60);
                        const bool realLowMid =
                            (lFitMid.peaks[1] && lFitMid.peaks[1]->snr >= 2.85 && lFitMid.peaks[1]->amplitude >= same3Mid * 0.10) ||
                            (lFitMid.peaks[0] && lFitMid.peaks[0]->snr >= 2.60 && lFitMid.peaks[0]->amplitude >= same3Mid * 0.60);
                        if (!realLowMain && !realLowMid) {
                            continue;
                        }
                    }
                    if (lFit.peaks[0] && lFit.peaks[0]->snr >= 3.10 && lFit.peaks[0]->sharpness >= 0.48) {
                        lowFund1fAmp = std::max(lowFund1fAmp, lFit.peaks[0]->amplitude);
                        if (bestLowIdx < 0 || lc.score > hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score) {
                            bestLowIdx = ls;
                        }
                    }
                    if (lc.score >= 1.50 || (lFit.peaks[0] && lFit.peaks[0]->snr >= 3.40)) {
                        integerOvertoneOfLow = true;
                        for (int h = 0; h < 3; ++h) {
                            if (lFit.peaks[h]) lowBaseMaxAmp = std::max(lowBaseMaxAmp, lFit.peaks[h]->amplitude);
                        }
                    }
                }
            }
            const auto* sameWinHiPk = nearestPeak(*hop.activeMonoPeaks, c.hz, std::max(hop.activeMonoPeaks->bin * 1.6, c.hz * 0.024));
            const double sameWinHi1fAmp = sameWinHiPk ? sameWinHiPk->amplitude : hi1fAmp;
            const double lowBaseCandHz = (bestLowIdx > 0) ? hop.stateObs[static_cast<std::size_t>(bestLowIdx)].hz : 0.0;
            const bool directOctaveOfStrong1f =
                (bestLowIdx > 0 && lowBaseCandHz >= 960.0 &&
                 std::abs(cents(c.hz, lowBaseCandHz * 2.0)) <= 45.0 &&
                 lowFund1fAmp >= std::max(hop.baseGate * 0.35, sameWinHi1fAmp * 0.65));
            const Fit bestLowFit3 = (bestLowIdx > 0) ? fitAt(lowBaseCandHz, *hop.activeMonoPeaks, 3) : Fit{};
            const bool suspectHalfClickUnderTreble =
                (bestLowIdx > 0 && lowBaseCandHz >= 740.0 &&
                 std::abs(cents(c.hz, lowBaseCandHz * 2.0)) <= 48.0 &&
                 lowFund1fAmp < sameWinHi1fAmp * 0.42 &&
                 (!bestLowFit3.peaks[2] || bestLowFit3.peaks[2]->snr < 2.65) &&
                 (!bestLowFit3.peaks[0] || bestLowFit3.peaks[0]->coherence < 0.56));
            // If a real lower fundamental is simultaneously ringing
            // (even when 4f of a >=960 Hz string like C6 gives 2f C7 a non-zero second partial), suppress the 2f octave!
            if (integerOvertoneOfLow &&
                ((hi1fAmp < lowBaseMaxAmp * 2.20) ||
                 directOctaveOfStrong1f ||
                 (!hasReal2f && !suspectHalfClickUnderTreble && lowFund1fAmp >= hi1fAmp * 0.12))) {
                if (bestLowIdx > 0 && hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score < (hop.strongMode ? 1.88 : 1.72) &&
                    lowFund1fAmp >= hi1fAmp * 0.14) {
                    hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score =
                        std::max(hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score,
                                 std::min(c.score * 0.94, hop.strongMode ? 1.96 : 1.82));
                }
                c = SwipeCandidate{};
                continue;
            }
            const bool isVerifiedNonHarmLegato = (!integerOvertoneOfLow &&
                legatoSwitchHops_ > 0 && legatoTargetHz_ > 1150.0 &&
                std::abs(cents(c.hz, legatoTargetHz_)) <= 48.0);
            const double hi2fAmp = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.60) ? hiFit.peaks[1]->amplitude : 0.0;
            const double hiPairPow = hi1fAmp * hi1fAmp + hi2fAmp * hi2fAmp;
            if (!isVerifiedNonHarmLegato && domUpperMidPairPow > 0.0 && hiPairPow < domUpperMidPairPow * 0.28 &&
                !(prevRef > 1150.0 && std::abs(cents(c.hz, prevRef)) <= 62.0)) {
                if (domUpperMidIdx > 0 && hop.stateObs[static_cast<std::size_t>(domUpperMidIdx)].score < (hop.strongMode ? 1.88 : 1.72)) {
                    hop.stateObs[static_cast<std::size_t>(domUpperMidIdx)].score =
                        std::max(hop.stateObs[static_cast<std::size_t>(domUpperMidIdx)].score,
                                 std::min(c.score * 0.94, hop.strongMode ? 1.96 : 1.82));
                }
                c = SwipeCandidate{};
                continue;
            }
            if (bestMergedLowScore < lowDomThresh) continue;
            if (isVerifiedNonHarmLegato) continue;
            if (prevRef > 1150.0 && std::abs(cents(c.hz, prevRef)) <= 62.0) continue;
            if (!hasReal2f || bestMergedLowScore >= c.score * 0.85) {
                c = SwipeCandidate{};
            }
        }
    }

    // When the fundamental is weak, the HMM can prefer a cleaner 2f or 3f
    // even though that period fails to explain the other coherent peaks.
    // Compare already-scored roots. Never synthesize a missing candidate.
    if (!hop.chromaticMode || hop.liveOctaveUpHz > 0.0 || legatoSwitchHops_ > 0) return;
    const auto& bank = *hop.activeMonoPeaks;
    for (auto& upper : hop.stateObs) {
        if (!upper.valid || upper.hz >= weakStartLineHz || upper.hz < 68.0 || upper.score < 1.45) continue;
        const bool retry = hmm_.isVoiced() && upper.stateIdx == hmm_.activeState_;
        if (retry && hmm_.voicedHops_ > 12u) continue;
        const SwipeCandidate* best = nullptr;
        for (const auto& lower : hop.stateObs) {
            if (!lower.valid || lower.hz < 34.0 || lower.score < 2.85 ||
                lower.clarity < 0.78 || lower.hz > upper.hz * 0.52) continue;
            if (hmm_.isVoiced() && !retry && lower.stateIdx != hmm_.activeState_) continue;
            const int order = static_cast<int>(std::round(upper.hz / lower.hz));
            if (order < 2 || order > 4 || std::abs(cents(upper.hz, lower.hz * order)) > 30.0) continue;
            const auto* main = nearestPeak(bank, upper.hz, std::max(bank.bin, upper.hz * 0.012));
            if (!main || main->amplitude < bank.strongest * 0.80) continue;
            int independent = 0, hits = 0;
            double strongest = 0.0, shared = 0.0;
            for (int k = 1; k <= 12; ++k) {
                const double hz = lower.hz * k;
                if (hz > hop.upperHz) break;
                const auto* p = nearestPeak(bank, hz, std::max(0.85 * bank.bin, hz * 0.012));
                if (!p || p->snr < 3.5 || p->coherence < 0.45 ||
                    p->amplitude < bank.strongest * 0.04) continue;
                ++hits;
                if (k % order == 0) {
                    if (k > order) shared += p->amplitude * p->amplitude;
                    continue;
                }
                // In the main register exclude attack thumps below the
                // dominant peak. At sub-bass spacings the resolved low
                // orders themselves can carry the only usable evidence.
                if (k <= order && lower.hz >= 68.0) continue;
                ++independent;
                strongest = std::max(strongest, p->amplitude);
            }
            if (independent < 2 || hits < 4 || strongest < main->amplitude * 0.16) continue;
            // A well-supported upper series can coexist with faint lines
            // at half its spacing, for example during a wind overblow.
            if (shared > main->amplitude * main->amplitude * 0.42) continue;
            if (!best || best->score < lower.score) best = &lower;
        }
        if (!best) continue;
        if (retry) {
            if (hmm_.voicedHops_ < 2 || best->clarity < 0.80) continue;
            // Request one pass through the existing verified downward
            // handoff. Keep every ordinary HMM release and hold rule.
            legatoSwitchHops_ = 1;
            legatoTargetHz_ = best->hz;
        } else {
            upper.score = std::min(upper.score, best->score - 1.40);
        }
    }
}

}  // namespace model110::detail
