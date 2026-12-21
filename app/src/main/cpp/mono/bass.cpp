#include "mono/mono_engine.hpp"

namespace model110::detail {

double MonoEngine::bassLine(const PeakFrame& pf, double hz) noexcept {
    const auto* p = nearestPeak(pf, hz, std::max(0.85 * pf.bin, 0.016 * hz));
    return p && p->snr >= 2.6 && p->sharpness >= 0.38 ? p->amplitude : 0.0;
}

void MonoEngine::rememberBassSource(const PeakFrame& pf) noexcept {
    if (!hmm_.isVoiced() || hmm_.voicedHops_ < 3) return;
    const double f = hmm_.activeHz_;
    if (f < 24.0 || f > 210.0) return;
    auto& src = bassPrior_[0];
    // 104 analysis hops ~= 2.5 s at the app's usual rates.
    if (src.hz <= 0.0 || std::abs(cents(f, src.hz)) > 45.0 || ctx_.sequence_ - src.seen > 104u) {
        bassPrior_[2] = bassPrior_[1];
        bassPrior_[1] = src;
        src = BassAntecedent{};
    }
    src.hz = f;
    src.seen = ctx_.sequence_;
    // Independently observed before the fifth above / below, or
    // fourth above (the incumbent's second harmonic supplies 3f).
    const double old = bassLine(pf, f);
    const double old2 = bassLine(pf, 2.0 * f);
    const auto save = [&](std::size_t idx, double level, double other) noexcept {
        if (level > 0.0 && bassLine(pf, other) <= std::max(0.12 * level, 0.035 * pf.strongest)) {
            // Do not absorb a coincident re-attack into the old note's
            // baseline while the other peak is still resolving.
            const double prev = src.level[idx];
            src.level[idx] = prev > 0.0 ? std::clamp(level, prev * 0.94, prev * 1.035) : level;
            src.alone[idx] = ctx_.sequence_;
        }
    };
    save(0, old, f * 1.5);
    save(1, old, f * (2.0 / 3.0));
    save(2, old2, f * (4.0 / 3.0));
}

bool MonoEngine::splitBassPair(const PeakFrame& pf, double f, int freshIndex) noexcept {
    if (f <= 0.0 || f >= 68.0) return false;
    for (auto& src : bassPrior_) {
        if (src.hz <= 0.0 || ctx_.sequence_ - src.seen > 104u) continue;
        const std::size_t idx = (src.hz > 2.5 * f) ? 1 : (src.hz < 1.75 * f ? 2 : 0);
        if (freshIndex >= 0 && (idx != static_cast<std::size_t>(freshIndex) ||
                                &src != &bassPrior_[0] || ctx_.sequence_ - src.alone[idx] > 12u)) continue;
        const double expect = f * ((idx == 0) ? 2.0 : ((idx == 1) ? 3.0 : 1.5));
        if (src.level[idx] <= 0.0 || std::abs(cents(src.hz, expect)) > 38.0) continue;
        const double a2 = bassLine(pf, 2.0 * f);
        const double a3 = bassLine(pf, 3.0 * f);
        const double a4 = bassLine(pf, 4.0 * f);
        const double a9 = bassLine(pf, 9.0 * f);
        const double a8 = bassLine(pf, 8.0 * f);
        const double a10 = bassLine(pf, 10.0 * f);
        // A pickup exposes sparse true bass roots which can share
        // these partials. Require a new dominant upper fifth while
        // the incumbent fades, with its own resolved third harmonic.
        if (ctx_.config_.inputProfile == InputProfile::pickup &&
            (idx != 0 || a3 < 1.25 * a2 || a3 < 0.75 * src.level[idx] ||
             a9 < 0.08 * a3)) continue;
        const double upper = std::max({a2, a3, a4, a8, a9, a10});
        if (upper <= 0.0 || std::max(a2, a4) < upper * 0.025 ||
            std::max(a3, a9) < upper * 0.025) continue;
        // Require an additional partial of the entering note not
        // shared with the incumbent. A bare 2f+3f attack can be EP.
        const double secondSeries = std::max({a2, a8, a10});
        if ((idx == 0 ? std::min(a3, a9) : std::min(a4, secondSeries)) < upper * 0.035) continue;
        // Let a simultaneous re-attack, real root or separate series win.
        if ((idx == 0 ? a2 : a3) > src.level[idx] * 1.55) {
            src.level[idx] = 0.0;
            continue;
        }
        if (bassLine(pf, f) > upper * 0.055 || bassLine(pf, 5.0 * f) > upper * 0.065 ||
            bassLine(pf, 7.0 * f) > upper * 0.065 || bassLine(pf, 11.0 * f) > upper * 0.065) continue;
        return true;
    }
    return false;
}

bool MonoEngine::repeatingLineWave(double lineHz) const noexcept {
    const double lag = input_.rate_ * 2.0 / lineHz;
    const auto whole = static_cast<std::size_t>(lag);
    const double frac = lag - static_cast<double>(whole);
    const auto span = static_cast<std::size_t>(input_.rate_ * 0.045);
    if (input_.end_ < span + whole + 1) return false;
    double pa = 0.0, pb = 0.0, diff = 0.0;
    for (std::size_t j = 0; j < span; ++j) {
        const auto i = input_.end_ - 1 - j;
        const double a = input_.ring_[i & (ringSize - 1)];
        const double b = (1.0 - frac) * input_.ring_[(i - whole) & (ringSize - 1)] +
                         frac * input_.ring_[(i - whole - 1) & (ringSize - 1)];
        pa += a * a;
        pb += b * b;
        diff += (a - b) * (a - b);
    }
    const double total = pa + pb;
    return total > 1e-12 && diff < 0.0035 * total && std::abs(pa - pb) < 0.013 * total;
}

void MonoEngine::mergeSubBass(HopEvidence& hop) {
    // Parallel 4:1 Decimated Sub-Bass Analyzer (~3 kHz rate, 1.465 Hz/bin @ 2048 or 2.93 Hz/bin @ 1024):
    // Runs continuously without waiting for lastMonoHz_ < 26 Hz, breaking the ultraSize deadlock so
    // cold-start C0 (16.35 Hz) and B0 (30.87 Hz) resolve every harmonic & T0 period immediately!
    const double subRate = input_.rate_ * 0.25;
    const std::size_t subHop = std::max<std::size_t>(1, input_.hop_ / 4);
    if (hop.lowerHz < 68.0 && input_.subEnd_ >= 1024 + subHop && subRate >= 1500.0) {
        const bool useSub2048 = (input_.subEnd_ >= 2048 + subHop);
        Spectrum& activeSubSpec = useSub2048 ? subSpec2048_ : subSpec1024_;
        if (useSub2048 && !subSpec2048_.isFloorSeeded() && subSpec1024_.isFloorSeeded()) {
            subSpec2048_.seedFloorFrom(subSpec1024_);
        }
        hop.subBassPeaks.emplace(activeSubSpec.analyse(input_.subRing_, input_.subEnd_, subRate, subHop, hop.lowerHz, hop.freeze,
                                                   hop.onsetActive, ctx_.config_.noiseSuppression,
                                                   ctx_.config_.inputProfile, hop.baseGate));
        const bool subSettlingNoise = ((activeSubSpec.isSettling() &&
                                        (hop.subBassPeaks->bgNoiseRatio >= 0.10 || hop.subBassPeaks->rawSpectralRms < hop.baseGate * 11.0)) ||
                                       (hop.chromaticMode && !hmm_.isVoiced() && ctx_.sequence_ < 58 &&
                                        hop.subBassPeaks->rawSpectralRms < hop.baseGate * 3.2)) &&
                                      !hop.onsetActive &&
                                      ctx_.config_.inputProfile == InputProfile::mic;
        const std::size_t subWin = useSub2048 ? 2048 : 1024;
        const double subUpperHz = std::min(hop.upperHz, subRate * 0.44);
        const bool allowSubInfra = (ctx_.config_.inputProfile == InputProfile::pickup) || (hop.lowerHz < 36.0);
        NsdfResult subNsdf = subNsdf_.analyse(input_.subRing_, input_.subEnd_, subWin, subRate, hop.lowerHz, subUpperHz,
                                              hop.freeze, hop.onsetActive, ctx_.config_.noiseSuppression,
                                              ctx_.config_.inputProfile, hop.baseGate, allowSubInfra, false, 0.0);
        // If <65 Hz room rumble dominates MIC, also run a >74 Hz overtone-band sub-NSDF pass that strips
        // <65 Hz fan/HVAC hum while recovering exact T0 periodicity from C0 (5f..18f) & B0 (3f..16f)!
        const bool subRumbleHeavy = (ctx_.config_.inputProfile == InputProfile::mic) &&
            (hop.subBassPeaks->musicalRms < hop.subBassPeaks->rawSpectralRms * 0.78 || hop.subBassPeaks->bgNoiseRatio >= 0.24);
        if (subRumbleHeavy) {
            const NsdfResult cleanOverNsdf = subNsdf_.analyse(input_.subRing_, input_.subEnd_, subWin, subRate, hop.lowerHz, subUpperHz,
                                                              hop.freeze, hop.onsetActive, ctx_.config_.noiseSuppression,
                                                              ctx_.config_.inputProfile, hop.baseGate, false, true, 74.0);
            for (const auto& km : cleanOverNsdf.maxima) {
                if (km.hz < 95.0) {
                    subNsdf.maxima.push_back(km);
                    subNsdf.maxClarity = std::max(subNsdf.maxClarity, km.clarity);
                }
            }
            if ((!subNsdf.valid || cleanOverNsdf.clarity > subNsdf.clarity) && cleanOverNsdf.valid) {
                subNsdf.valid = true;
                subNsdf.hz = cleanOverNsdf.hz;
                subNsdf.clarity = cleanOverNsdf.clarity;
            }
        }

        std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> subObs{};
        evaluateSwipeCandidates(subNsdf, *hop.subBassPeaks, hop.lowerHz, subUpperHz, hop.baseGate, hop.onsetActive, subObs);

        // Identify strongest >= 68 Hz main-rate fundamental so sub-octaves of active guitar notes never intrude
        double bestUpperMainScore = 0.0;
        double bestUpperMainHz = 0.0;
        const int nVoices = activeHmmVoiceCount();
        for (int s = 1; s <= nVoices; ++s) {
            const auto& mc = hop.stateObs[static_cast<std::size_t>(s)];
            if (mc.valid && mc.hz >= 68.0 && mc.score > bestUpperMainScore) {
                bestUpperMainScore = mc.score;
                bestUpperMainHz = mc.hz;
            }
        }

        for (int s = 1; s <= nVoices; ++s) {
            if (subSettlingNoise) break;
            const auto& sc = subObs[static_cast<std::size_t>(s)];
            if (!sc.valid) continue;
            if (sc.hz >= 68.0) {
                // Strong suppression can learn a soft pluck as background. During
                // acquisition, let the longer window confirm its root when the
                // main bank is empty or only sees a weaker integer overtone.
                const bool sameTrack = hmm_.isVoiced() && hmm_.voicedHops_ <= 5 &&
                    std::abs(cents(hmm_.activeHz_, sc.hz)) <= 30.0;
                if (!hop.strongMode || !hop.trackBassOverlap || !useSub2048 ||
                    sc.hz < 80.0 || sc.hz > 520.0 || sc.score < 2.60 ||
                    ((hmm_.isVoiced() || hmm_.releaseAnchorHops_ > 0) && !sameTrack) ||
                    !subNsdf.valid || subNsdf.clarity < 0.93 ||
                    std::abs(cents(subNsdf.hz, sc.hz)) > 22.0) continue;
                if (bestUpperMainScore >= 1.7 &&
                    (bestUpperMainScore + 0.35 > sc.score ||
                     !CausalPitchHmm::isUpperIntegerOvertone(bestUpperMainHz, sc.hz))) continue;
                const auto& bank = *hop.subBassPeaks;
                const auto* root = nearestPeak(bank, sc.hz, std::max(bank.bin, 0.012 * sc.hz));
                if (root && root->snr >= 7.0 && root->coherence >= 0.50 &&
                    root->amplitude >= std::max(hop.baseGate * 3.0, bank.strongest * 0.24)) {
                    hop.stateObs[static_cast<std::size_t>(s)] = sc;
                    hop.fromSubBass[static_cast<std::size_t>(s)] = true;
                }
                continue;
            }
            // Do this before the EP recovery path can erase a real upper.
            if (hop.chromaticMode && hop.lowerHz < 68.0 && splitBassPair(hop.peaks, sc.hz)) continue;
            // Suppress <55 Hz E0/F0/F#0 keybed/stand thud remnants in the 682ms sub-bass window right after high treble pings,
            // while passing intentional high-clarity bass strikes (e.g. F6 -> A0 / B0 with full ladder)!
            if (hop.chromaticMode && recentTrebleHoldHops_ > 0 && sc.hz < 55.0 &&
                !(sc.clarity >= 0.70 && sc.score >= 2.35)) {
                continue;
            }
            // Block sub-harmonic ghosts of an already strong >= 68 Hz main-band note (e.g. 6E2 -> E1/E0, B3 -> B0, E6/60 -> F0),
            // EXCEPT when hop.subBassPeaks proves sc.hz is a true EP/bass fundamental whose sibling harmonics (e.g. 2f under 3f,
            // or 1f/3f under hollow 2f) cannot be explained by bestUpperMainHz!
            bool provenEpSubFundamental = false;
            if (ctx_.config_.inputProfile == InputProfile::mic &&
                bestUpperMainHz >= 64.0 && bestUpperMainHz <= 215.0 && sc.hz >= 26.0 && sc.hz < 66.0) {
                const double ratioCheck = bestUpperMainHz / std::max(1.0, sc.hz);
                const double kNear = std::round(ratioCheck);
                const int kInt = static_cast<int>(kNear);
                const bool extSubHalf = (kInt == 2 && sc.hz >= 42.8 && sc.hz < 70.0);
                if ((kInt == 2 ? (sc.hz < 38.0 || extSubHalf) : (sc.hz < 53.0)) && bestUpperMainHz <= 160.0 &&
                    (!extSubHalf || (!repeatingLineWave(50.0) && !repeatingLineWave(60.0))) &&
                    kInt >= 2 && kInt <= 5 && std::abs(ratioCheck - kNear) <= (extSubHalf ? 0.018 : 0.035)) {
                    const Fit mainF12 = fitAt(sc.hz, *hop.activeMonoPeaks, 12);
                    const Fit subF12  = fitAt(sc.hz, *hop.subBassPeaks, 12);
                    const auto* rootUpperPk = (static_cast<std::size_t>(kInt - 1) < 12)
                        ? mainF12.peaks[static_cast<std::size_t>(kInt - 1)]
                        : nullptr;
                    double maxUpperMultAmp = rootUpperPk ? rootUpperPk->amplitude : 0.0;
                    for (int mUp = 2; mUp * kInt <= 12; ++mUp) {
                        if (const auto* upPk = mainF12.peaks[static_cast<std::size_t>(mUp * kInt - 1)]) {
                            maxUpperMultAmp = std::max(maxUpperMultAmp, upPk->amplitude);
                        }
                    }
                    const bool upperHasRealRoot = (rootUpperPk && rootUpperPk->snr >= 2.85 &&
                                                   rootUpperPk->amplitude >= std::max(hop.baseGate, maxUpperMultAmp * 0.22));
                    const double refM = std::max({hop.baseGate, maxUpperMultAmp, hop.activeMonoPeaks->spectralRms * 0.35});
                    int nmCnt = 0, cpCnt = 0;
                    double h2AmpMax = 0.0, h3AmpMax = 0.0, h4AmpMax = 0.0;
                    bool h2Hit = false, h3Locked = false, h4Hit = false;
                    for (int hOrd = (extSubHalf ? 1 : 2); hOrd <= 12; ++hOrd) {
                        if ((hOrd % kInt) == 0) continue;
                        const auto* mp = mainF12.peaks[static_cast<std::size_t>(hOrd - 1)];
                        const auto* sp = subF12.peaks[static_cast<std::size_t>(hOrd - 1)];
                        const double minRelM = (kInt == 3) ? 0.0032 : (extSubHalf ? 0.014 : 0.011);
                        const bool tightM = !extSubHalf || (mp && std::abs(cents(mp->hz, sc.hz * hOrd)) <= 14.0);
                        const bool tightS = !extSubHalf || (sp && std::abs(cents(sp->hz, sc.hz * hOrd)) <= 14.0);
                        const bool hitM = (mp && tightM && mp->snr >= 2.85 && mp->sharpness >= 0.40 &&
                                           mp->amplitude >= std::max(hop.baseGate * 0.26, refM * minRelM));
                        const bool hitS = (sp && tightS && sp->snr >= 2.85 && sp->sharpness >= 0.40 &&
                                           sp->amplitude >= std::max(hop.baseGate * 0.26, refM * minRelM));
                        if (hitM || hitS) {
                            ++nmCnt;
                            const double bestH = std::max(hitM ? mp->amplitude : 0.0, hitS ? sp->amplitude : 0.0);
                            if (hOrd == 2) { h2Hit = true; h2AmpMax = bestH; }
                            else if (hOrd == 3) { h3Locked = true; h3AmpMax = bestH; }
                            else if (hOrd == 4) { h4Hit = true; h4AmpMax = bestH; }
                            if ((hOrd == 5 && kInt != 5) || hOrd == 7 || hOrd == 11) ++cpCnt;
                        }
                    }
                    if (upperHasRealRoot && extSubHalf) {
                        if (h3Locked && ((h3AmpMax >= refM * 1.35 && nmCnt >= 2) ||
                                         (h3AmpMax >= refM * 0.22 && nmCnt >= 3 && cpCnt >= 1))) {
                            provenEpSubFundamental = true;
                        }
                    } else if (upperHasRealRoot &&
                               ((nmCnt >= 3 && cpCnt >= 1) ||
                                (kInt == 3 && nmCnt >= 2 && cpCnt >= 1) ||
                                (kInt == 3 && h2Hit && h4Hit && h4AmpMax >= refM * 0.08 && h4AmpMax >= h2AmpMax * 2.4))) {
                        provenEpSubFundamental = true;
                    }
                }
                if (!provenEpSubFundamental &&
                    (kNear == 2.0 || kNear == 3.0 || kNear == 4.0) && std::abs(ratioCheck - kNear) <= 0.045) {
                    const Fit subF = fitAt(sc.hz, *hop.subBassPeaks, 6);
                    const auto* sp1 = subF.peaks[0];
                    const auto* sp2 = subF.peaks[1];
                    const auto* sp3 = subF.peaks[2];
                    const auto* sp4 = subF.peaks[3];
                    const auto* sp6 = subF.peaks[5];
                    if (kNear == 3.0 && sp2 && sp3 && sp2->snr >= 2.90 && sp2->sharpness >= 0.44 &&
                        sp2->amplitude >= sp3->amplitude * 0.09 &&
                        cents(sp3->hz / 3.0, sp2->hz * 0.5) >= -1.25 &&
                        cents(sp3->hz / 3.0, sp2->hz * 0.5) <= 20.0) {
                        provenEpSubFundamental = true;
                    } else if (kNear == 4.0 && sp2 && sp3 && sp4 &&
                               sp2->snr >= 2.80 && sp3->snr >= 2.80 &&
                               sp2->amplitude >= sp4->amplitude * 0.08 &&
                               sp3->amplitude >= sp4->amplitude * 0.08) {
                        provenEpSubFundamental = true;
                    } else if (kNear == 2.0 && sp2 &&
                               !(hmm_.activeHz_ >= 75.0 && !hop.onsetActive) &&
                               (!sp4 || sp4->amplitude < sp2->amplitude * 0.18) &&
                               (!sp6 || sp6->amplitude < sp2->amplitude * 0.12)) {
                        const bool subHas3 = (sp3 && sp3->snr >= 2.85 && sp3->sharpness >= 0.44 &&
                                              sp3->amplitude >= sp2->amplitude * 0.08);
                        const bool subHas1 = (sp1 && sp1->snr >= 3.05 && sp1->sharpness >= 0.45 &&
                                              sp1->amplitude >= sp2->amplitude * 0.075 &&
                                              sp2->amplitude >= sp1->amplitude * 1.45 &&
                                              !repeatingLineWave(50.0) && !repeatingLineWave(60.0));
                        if (subHas3 || subHas1) {
                            provenEpSubFundamental = true;
                        }
                    }
                }
                if (provenEpSubFundamental) {
                    for (int ms = 1; ms <= nVoices; ++ms) {
                        auto& mc = hop.stateObs[static_cast<std::size_t>(ms)];
                        if (mc.valid && std::abs(cents(mc.hz, sc.hz * kNear)) <= 45.0) {
                            mc = SwipeCandidate{};
                        }
                    }
                }
            }
            if (!provenEpSubFundamental && bestUpperMainHz >= 68.0 &&
                bestUpperMainScore >= ((bestUpperMainHz >= 880.0) ? 1.25 : 1.45)) {
                const double ratio = bestUpperMainHz / std::max(1.0, sc.hz);
                const double nearInt = std::round(ratio);
                if (nearInt >= 2.0 && nearInt <= 72.0 &&
                    std::abs(ratio - nearInt) <= std::min(0.18, std::max(0.045, nearInt * 0.0045))) {
                    continue;
                }
                if (bestUpperMainHz >= 880.0 && (sc.hz < 55.0 || sc.score < bestUpperMainScore + 0.95)) {
                    continue;
                }
                // On fresh string switch during rapid walk (>= 68 Hz onset) or two-note legato overlap in 682 ms sub-window
                // (where overlapping mid-bass harmonics across 68..520 Hz can momentarily form a spurious <64 Hz difference-frequency comb),
                // never let a non-harmonic <64 Hz sub-window chimera override a decisive brand-new >=68 Hz main note!
                const bool twoMidBassNotesOverlapping =
                    (sc.hz < 64.0 && bestUpperMainHz >= 68.0 && bestUpperMainHz <= 520.0 &&
                     bestUpperMainScore >= 1.55 &&
                     hmm_.isVoiced() && hmm_.activeHz_ >= 68.0 && hmm_.activeHz_ <= 520.0 &&
                     std::abs(cents(bestUpperMainHz, hmm_.activeHz_)) > 65.0);
                if (twoMidBassNotesOverlapping && sc.score < bestUpperMainScore + 0.85) {
                    continue;
                }
                if (hop.onsetActive && sc.score < bestUpperMainScore + 0.45) {
                    continue;
                }
            }
            auto& dst = hop.stateObs[static_cast<std::size_t>(s)];
            if (!dst.valid || sc.score > dst.score) {
                dst = sc;
                hop.fromSubBass[static_cast<std::size_t>(s)] = true;
            }
        }
    }
}

}  // namespace model110::detail
