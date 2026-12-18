#include "mono/mono_engine.hpp"

namespace model110::detail {

bool MonoEngine::isPrimeOrUnitHarmonic(int k) noexcept {
    return k == 1 || k == 2 || k == 3 || k == 5 || k == 7 || k == 11 || k == 13 || k == 17 || k == 19;
}

bool MonoEngine::isTwoNoteDyadSuperposition(const Fit& fit,
                                       std::size_t count,
                                       double candHz,
                                       double prevHz,
                                       double lingerOldHz,
                                       unsigned prevVoicedHops) noexcept {
    double totalPow = 0.0;
    const std::size_t lim = std::min<std::size_t>(maxHarmonics, count);
    for (std::size_t i = 0; i < lim; ++i) {
        if (fit.peaks[i] && fit.peaks[i]->snr >= 2.25) {
            const double a = fit.peaks[i]->amplitude;
            totalPow += a * a;
        }
    }
    if (totalPow <= 1e-16) return false;

    struct DyadPair { int p; int q; };
    constexpr DyadPair kDyads[] = {{2, 3}, {3, 4}, {3, 5}, {4, 5}, {2, 5}};
    for (const auto& d : kDyads) {
        double powPOnly = 0.0;
        double powQOnly = 0.0;
        double powUnion = 0.0;
        int cleanOutsidePeaks = 0;
        for (std::size_t i = 0; i < lim; ++i) {
            const auto* pk = fit.peaks[i];
            if (!pk || pk->snr < 2.25) continue;
            const int h = static_cast<int>(i + 1);
            const double p2 = pk->amplitude * pk->amplitude;
            const bool divP = ((h % d.p) == 0);
            const bool divQ = ((h % d.q) == 0);
            if (divP || divQ) {
                powUnion += p2;
                if (divP && !divQ) powPOnly += p2;
                if (divQ && !divP) powQOnly += p2;
            } else if (pk->snr >= 3.10 && pk->sharpness >= 0.45 && pk->coherence >= 0.46) {
                // Genuine narrowband partial outside {p*k} U {q*k} (e.g. 7f=579 Hz or 5f=413 Hz on bright 6E2!)
                // cannot be synthesized by two linear strings p*f0 and q*f0!
                ++cleanOutsidePeaks;
            }
        }
        if (cleanOutsidePeaks >= 1) continue;

        const double outsideRatio = (totalPow - powUnion) / totalPow;
        const double maxOutside = (d.p == 2) ? 0.038 : 0.090;
        if (outsideRatio <= maxOutside && powPOnly >= totalPow * 0.022 && powQOnly >= totalPow * 0.022) {
            if (d.p == 2 && d.q == 3) {
                // Only treat 2*f0 or 3*f0 as an already-ringing separate string if it rang stably (>=12 hops),
                // preventing a brief 1-3 hop 3f (B3) overtone flash from reverse-locking out true 6E2!
                const auto matchesStableNote = [&](double fNote) noexcept {
                    return (prevHz > 0.0 && prevVoicedHops >= 12 && std::abs(cents(fNote, prevHz)) <= 65.0) ||
                           (lingerOldHz > 0.0 && std::abs(cents(fNote, lingerOldHz)) <= 65.0);
                };
                const bool componentAlreadyRinging = matchesStableNote(candHz * 2.0) || matchesStableNote(candHz * 3.0);
                const auto* pk2 = fit.peaks[1];
                const auto* pk3 = fit.peaks[2];
                const auto* pk4 = fit.peaks[3];
                const auto* pk6 = (lim >= 6) ? fit.peaks[5] : nullptr;
                const auto* pk8 = (lim >= 8) ? fit.peaks[7] : nullptr;
                const auto* pk9 = (lim >= 9) ? fit.peaks[8] : nullptr;
                const double pow24 = (pk2 ? pk2->amplitude * pk2->amplitude : 0.0) +
                                     (pk4 ? pk4->amplitude * pk4->amplitude : 0.0);
                const bool bridgePicked89Pair = (!componentAlreadyRinging &&
                                                 pk3 && pk3->snr >= 2.80 &&
                                                 pk8 && pk8->snr >= 3.00 &&
                                                 pk9 && pk9->snr >= 3.00 &&
                                                 pow24 < powPOnly * 0.40);
                if (bridgePicked89Pair) {
                    continue;
                }
                // Speaker-attenuated <66 Hz bass (e.g. soft EP G1 49 Hz): 2f (<115 Hz) is rolled off >=2.4x below 4f
                // while 3f & 4f are phase-locked harmonics -- physically impossible for a {2*f0, 3*f0} two-key dyad!
                const bool speakerCut2fUnder34 = (candHz < 66.0 && pk2 && pk3 && pk4 &&
                                                  pk2->snr >= 2.35 && pk3->snr >= 3.20 && pk4->snr >= 2.75 &&
                                                  pk4->amplitude >= pk2->amplitude * 2.4 &&
                                                  pk4->amplitude >= pk3->amplitude * 0.075 &&
                                                  std::abs(cents(pk4->hz * 0.25, pk3->hz / 3.0)) <= 16.0);
                if (speakerCut2fUnder34) {
                    continue;
                }
                if (!componentAlreadyRinging &&
                    pk2 && pk2->snr >= 2.55 &&
                    pk3 && pk3->snr >= 2.55) {
                    const double f2Base = pk2->hz * 0.5;
                    const double c32 = cents(pk3->hz / 3.0, f2Base);
                    if (((pk4 && pk4->snr >= 2.40) || (pk6 && pk6->snr >= 2.65)) &&
                        c32 >= -1.75 && c32 <= 22.0) {
                        continue;
                    }
                    // Hollow Electric Piano (Rhodes / tine) sub-bass (<68 Hz): strong 2f+3f locked to single tine
                    // (c32 >= -1.15c excludes two-key 12-TET fifths at -1.955c) with 4f & 6f absent.
                    if (candHz < 68.0 && pk2->snr >= 2.90 && pk3->snr >= 2.90 &&
                        pk2->sharpness >= 0.44 && pk3->sharpness >= 0.44 &&
                        c32 >= -1.15 && c32 <= 18.0) {
                        continue;
                    }
                }
            }
            return true;
        }
    }
    return false;
}

// Preserve insertion order: direct peaks and short lags precede subharmonics.
std::size_t MonoEngine::collectSeeds(const NsdfResult& nsdf, const PeakFrame& peaks,
                                     double lowerHz, double upperHz, SeedPool& rawPool) const {
    std::size_t rawCnt = 0;
    const double mergeRatio = std::exp2(22.0 / 1200.0);
    auto pushCand = [&](double f, bool measured = false) {
        if (f < lowerHz || f > upperHz || !std::isfinite(f) || rawCnt >= rawPool.size()) return;
        const double lo = f / mergeRatio, hi = f * mergeRatio;
        for (std::size_t i = 0; i < rawCnt; ++i) {
            if (rawPool[i] >= lo && rawPool[i] <= hi) {
                // A carrier, NSDF estimate or locked target can be inside
                // the merge radius but miss 1f as the analysis window grows.
                // Let the current peak compete on its own spectral evidence.
                // Retain low and mid guides too: a weak or missing 1f can
                // still have a well-supported upper harmonic series.
                if (measured && !nearestStiffPeak(peaks, rawPool[i], 1.0)) {
                    if (f >= 880.0) rawPool[i] = f;
                    else rawPool[rawCnt++] = f;
                }
                return;
            }
        }
        rawPool[rawCnt++] = f;
    };

    if (hmm_.isVoiced()) {
        if (lockIn_.isActive() && lockIn_.maxConfidence() >= 0.45) pushCand(lockIn_.carrierF0());
        pushCand(hmm_.activeHz_);
    }
    if (ctx_.config_.lockedTargetHz > 0.0) pushCand(ctx_.config_.lockedTargetHz);

    std::array<Peak, 12> topPeaks{};
    const auto topEnd = std::partial_sort_copy(
        peaks.peaks.begin(), peaks.peaks.end(),
        topPeaks.begin(), topPeaks.end(),
        [](const Peak& a, const Peak& b) { return a.snr > b.snr; });

    // 1a. Direct high-SNR spectral peaks (d == 1) + McLeod primary NSDF period
    if (nsdf.valid && nsdf.clarity >= 0.28) {
        pushCand(nsdf.hz);
    }
    for (auto it = topPeaks.begin(); it != topEnd; ++it) {
        if (it->snr < 2.45) break;
        pushCand(it->hz, true);
    }
    if (upperHz > 1150.0) {
        double midHi1Hz = 0.0, midHi1Snr = 0.0;
        double midHi2Hz = 0.0, midHi2Snr = 0.0;
        double ultHi1Hz = 0.0, ultHi1Snr = 0.0;
        double ultHi2Hz = 0.0, ultHi2Snr = 0.0;
        for (const auto& pk : peaks.peaks) {
            if (pk.hz <= 1150.0 || pk.hz > upperHz) continue;
            if (pk.snr < 2.55 || pk.sharpness < 0.46) continue;
            if (pk.hz < 2850.0) {
                if (pk.snr > midHi1Snr) {
                    midHi2Snr = midHi1Snr; midHi2Hz = midHi1Hz;
                    midHi1Snr = pk.snr;    midHi1Hz = pk.hz;
                } else if (pk.snr > midHi2Snr) {
                    midHi2Snr = pk.snr;    midHi2Hz = pk.hz;
                }
            } else {
                if (pk.snr > ultHi1Snr) {
                    ultHi2Snr = ultHi1Snr; ultHi2Hz = ultHi1Hz;
                    ultHi1Snr = pk.snr;    ultHi1Hz = pk.hz;
                } else if (pk.snr > ultHi2Snr) {
                    ultHi2Snr = pk.snr;    ultHi2Hz = pk.hz;
                }
            }
        }
        if (midHi1Hz > 0.0) pushCand(midHi1Hz, true);
        if (midHi2Hz > 0.0) pushCand(midHi2Hz, true);
        if (ultHi1Hz > 0.0) pushCand(ultHi1Hz, true);
        if (ultHi2Hz > 0.0) pushCand(ultHi2Hz, true);
    }

    // 1b. First 12 shortest-lag (highest-Hz) NSDF maxima + Top-12 highest-clarity long-lag NSDF maxima
    //     (ensures C0/B0 T0 lags beyond 16th overtone ripple are NEVER truncated!)
    std::size_t nsdfPushed = 0;
    for (const auto& km : nsdf.maxima) {
        if (km.clarity < 0.28) continue;
        pushCand(km.hz);
        if (++nsdfPushed >= 12) break;
    }
    if (nsdf.maxima.size() > 12) {
        std::array<NsdfKeyMax, 14> bestLobes{};
        const auto lobeEnd = std::partial_sort_copy(
            nsdf.maxima.begin(), nsdf.maxima.end(),
            bestLobes.begin(), bestLobes.end(),
            [](const NsdfKeyMax& a, const NsdfKeyMax& b) { return a.clarity > b.clarity; });
        for (auto it = bestLobes.begin(); it != lobeEnd; ++it) {
            if (it->clarity < 0.28) break;
            pushCand(it->hz);
        }
    }

    // 1c. Pairwise Harmonic Difference-Frequency Comb (Delta f = f_{j} - f_{i}):
    //     Directly recovers missing-1f..5f sub-bass fundamentals (C0 16.35 Hz, B0 30.87 Hz, 6E2 82.41 Hz)
    //     from upper overtone spacing (e.g. C0 6f..15f = 98.1, 114.5, 130.8, 147.2 Hz -> Delta f = 16.35 Hz!)
    //     without blind 1/5..1/12 single-peak divisions that would spawn room/chimera ghosts.
    if (lowerHz < 165.0 && peaks.peaks.size() >= 3) {
        std::array<Peak, 28> lowTonal{};
        std::size_t ltCnt = 0;
        for (const auto& pk : peaks.peaks) {
            if (pk.hz > 1750.0) break;
            if (pk.hz >= std::max(30.0, lowerHz * 0.95) && pk.snr >= 2.38 && pk.sharpness >= 0.38) {
                lowTonal[ltCnt++] = pk;
                if (ltCnt >= lowTonal.size()) break;
            }
        }
        if (ltCnt >= 3) {
            for (std::size_t i = 0; i + 1 < ltCnt; ++i) {
                for (std::size_t j = i + 1; j <= std::min<std::size_t>(ltCnt - 1, i + 3); ++j) {
                    const double rawDiff = lowTonal[j].hz - lowTonal[i].hz;
                    for (int divStep : {1, 2}) {
                        const double df = rawDiff / static_cast<double>(divStep);
                        if (df < lowerHz * 0.96 || df > std::min(upperHz, 165.0)) continue;
                        std::array<double, 16> implied{};
                        std::size_t impCnt = 0;
                        int g = 0;
                        for (std::size_t m = 0; m < ltCnt && impCnt < implied.size(); ++m) {
                            const int ord = static_cast<int>(std::lround(lowTonal[m].hz / df));
                            if (ord < 1 || ord > static_cast<int>(maxHarmonics)) continue;
                            const double expected = df * static_cast<double>(ord);
                            if (std::abs(lowTonal[m].hz - expected) <= std::max(peaks.bin * 0.65, expected * 0.028)) {
                                implied[impCnt++] = lowTonal[m].hz / static_cast<double>(ord);
                                g = (g == 0) ? ord : std::gcd(g, ord);
                            }
                        }
                        if (impCnt >= 3 && g == 1) {
                            std::nth_element(implied.begin(),
                                             implied.begin() + static_cast<std::ptrdiff_t>(impCnt / 2),
                                             implied.begin() + static_cast<std::ptrdiff_t>(impCnt));
                            pushCand(implied[impCnt / 2]);
                        }
                    }
                }
            }
        }
    }

    // 1d. Sub-harmonic divisions d in {2, 3, 4} for direct low-order partials
    nsdfPushed = 0;
    for (const auto& km : nsdf.maxima) {
        if (km.clarity < 0.28) continue;
        for (int d : {2, 3, 4}) {
            pushCand(km.hz / static_cast<double>(d));
        }
        if (++nsdfPushed >= 14) break;
    }
    for (auto it = topPeaks.begin(); it != topEnd; ++it) {
        if (it->snr < 2.45) break;
        for (int d : {2, 3, 4}) {
            pushCand(it->hz / static_cast<double>(d));
        }
    }

    return rawCnt;
}

}  // namespace model110::detail
