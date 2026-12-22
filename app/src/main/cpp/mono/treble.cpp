#include "mono/mono_engine.hpp"

namespace model110::detail {

// A high attack and a keybed thump can share an FFT window. Check the
// candidate independently on the two halves of the short window's crest.
// Second differences attenuate low impact noise before demodulation.
static bool coherentStrike(const FrontEnd& input, double hz) noexcept {
    constexpr auto length = shortSize / 4;
    if (input.end_ < shortSize) return false;
    const double phase = tau * hz / input.rate_;
    const double c = std::cos(phase), s = std::sin(phase);
    double re = 1.0, im = 0.0;
    double x[2]{}, y[2]{}, e[2]{};
    auto n = input.end_ - 3 * length;
    for (int block = 0; block < 2; ++block) {
        for (std::size_t i = 0; i < length; ++i, ++n) {
            const auto& ring = input.ring_;
            const double sample = ring[n & (ringSize - 1)] - 2.0 * ring[(n - 1) & (ringSize - 1)] +
                                  ring[(n - 2) & (ringSize - 1)];
            x[block] += sample * re;
            y[block] += sample * im;
            e[block] += sample * sample;
            const double next = re * c - im * s;
            im = im * c + re * s;
            re = next;
        }
    }
    const double a = x[0] * x[0] + y[0] * y[0];
    const double b = x[1] * x[1] + y[1] * y[1];
    const double dot = x[0] * x[1] + y[0] * y[1];
    // For a sinusoid, 2 * |X|^2 / (N * energy) is the fraction of
    // power it explains. Require 14% in each block and a phase mismatch
    // below about 50 degrees between the demodulated phasors.
    return a > 0.07 * length * e[0] && b > 0.07 * length * e[1] && dot > 0.65 * std::sqrt(a * b);
}

// A local change in the top register can be resolved before the longer
// spectrum settles. Reject a weak partial, a decaying line or an octave.
static const Peak* strongestRisingLine(const PeakFrame& sh, const PeakFrame& main,
                                       double prior, double upper, double gate) noexcept {
    if (sh.bgNoiseRatio > 0.40 || sh.rawHiFlatness > 0.68) return nullptr;
    const auto band = sh.bandCleanRms(1800.0, upper);
    const Peak* best = nullptr;
    for (const auto& p : sh.peaks) {
        if (p.hz < 2050.0 || p.hz > upper || p.snr < 7.0 || p.coherence < 0.52 ||
            p.amplitude < std::max(2.0 * gate, 0.70 * band) ||
            (best && best->amplitude >= p.amplitude)) continue;
        const double interval = std::abs(cents(p.hz, prior));
        if (interval < 68.0 || interval > 700.0 ||
            p.amplitude < main.cleanAmpNearHz(p.hz) * 1.55 ||
            p.amplitude < sh.cleanAmpNearHz(prior) * 1.20) continue;
        best = &p;
    }
    if (!best) return nullptr;
    for (const auto& p : sh.peaks) {
        if (p.hz > best->hz * 0.54) break;
        // A tine's strongest radiating upper mode need not be an
        // integer multiple of the lower note that excited it.
        if (p.hz >= 150.0 && p.hz < 880.0 && p.snr >= 5.0 && p.coherence >= 0.60) {
            // Two strong neighbouring tines can broaden the lower peak.
            // Trust its phase and prominence even when the shape is broad.
            const bool stable = p.snr >= 10.0 && p.coherence >= 0.80;
            if ((p.sharpness >= 0.50 || p.snr >= 10.0) &&
                p.amplitude > (stable ? 1.50 : 2.0) * best->amplitude) return nullptr;
        }
        if (p.snr >= 3.5 && p.coherence >= 0.55 && p.sharpness >= 0.46 &&
            p.amplitude >= best->amplitude * 0.22 &&
            CausalPitchHmm::isUpperIntegerOvertone(best->hz, p.hz)) {
            // A recurring impact resonance can sit close to one third of a
            // new note. Require a much cleaner upper line and no independent
            // evidence for an even partial of the apparent lower series.
            if (p.hz < 880.0 || p.hz > 1145.0 ||
                std::abs(cents(best->hz, 3.0 * p.hz)) > 45.0 ||
                best->snr < p.snr * 5.0 || best->amplitude < 0.50 * p.amplitude ||
                p.sharpness > 0.80 || p.coherence >= 0.90) return nullptr;
            for (int k : {2, 4}) {
                const auto* even = nearestPeak(sh, k * p.hz, 0.02 * k * p.hz);
                if (even && even->snr >= 3.0 && even->amplitude > 0.08 * p.amplitude)
                    return nullptr;
            }
        }
    }
    return best;
}

// Keep a briefly dominant line separate from the main tracker. Changing
// that track would also change the adaptive floor long after the strike.
const Peak* MonoEngine::trebleHandoff(const HopEvidence& hop, double publishedHz) const noexcept {
    if (!hop.shortTreblePeaks || hop.shortLadderHz > 0.0 || recentTrebleHoldHops_ == 0 ||
        (publishedHz > 0.0 && publishedHz < 1950.0 &&
         (publishedHz < 880.0 || publishedHz > 1145.0))) return nullptr;
    const auto& sh = *hop.shortTreblePeaks;
    const bool continuing = recoveredSequence_ > 0 && recoveredSequence_ + 1 == ctx_.sequence_ &&
                            recoveredHz_ >= 2000.0;
    const bool apparentThird = publishedHz >= 880.0 && publishedHz <= 1145.0;
    // Use only the first few hops after a register change. A much older
    // note must not turn a later independent lower note into a partial.
    double prior = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
    if (continuing) prior = recoveredHz_;
    else if (apparentThird && hmm_.prevNoteHops_ >= 64u) prior = hmm_.prevNoteHz_;
    else if (prior <= 0.0 && hmm_.releaseAnchorHops_ >= 54u) prior = hmm_.releaseAnchorHz_;
    if (prior < 1800.0) return nullptr;
    if (apparentThird) {
        // Never infer the upper pitch by multiplying a low measurement.
        // Require a measured line in the same register as the prior note
        // and rule out a stable root or even harmonics of a lower series.
        const auto* hi = nearestPeak(sh, 3.0 * publishedHz, 0.075 * publishedHz);
        if (!hi || hi->snr < 9.0 || hi->amplitude < sh.strongest * 0.28 ||
            std::abs(cents(hi->hz, prior)) > 360.0) return nullptr;
        const auto* root = nearestPeak(sh, publishedHz, 0.02 * publishedHz);
        const double limit = 0.12 * (root ? root->amplitude : hi->amplitude);
        if ((root && root->snr > hi->snr * 0.25) ||
            sh.cleanAmpNearHz(2.0 * publishedHz) > limit ||
            sh.cleanAmpNearHz(4.0 * publishedHz) > limit) return nullptr;
    }
    const auto* p = strongestRisingLine(sh, hop.peaks, prior, hop.upperHz, hop.baseGate);
    if (p && (!apparentThird || std::abs(cents(p->hz, 3.0 * publishedHz)) < 42.0) &&
        !isSuppressedLegatoFundamental(p->hz) && coherentStrike(input_, p->hz))
        return p;
    if (!continuing) return nullptr;
    // Renewal requires a new observation. Never extrapolate across a gap.
    p = nearestPeak(sh, prior, prior * 0.011);
    if (!p || p->hz > hop.upperHz ||
        (apparentThird && std::abs(cents(p->hz, 3.0 * publishedHz)) > 42.0) ||
        p->snr < 4.0 || p->coherence < 0.46 ||
        p->amplitude < 1.5 * hop.baseGate ||
        p->amplitude < 0.52 * sh.bandCleanRms(1800.0, hop.upperHz) ||
        p->amplitude < sh.strongest * 0.20) return nullptr;
    // A trough can reduce the short-window coherence or the relative
    // amplitude. Renew only if two disjoint waveform measurements still
    // agree and the line remains close to the previous observation.
    if ((p->coherence < 0.58 || p->amplitude < sh.strongest * 0.30) &&
        (p->snr < 6.0 || std::abs(cents(p->hz, prior)) > 12.0 ||
         !coherentStrike(input_, p->hz))) return nullptr;
    return p;
}

double MonoEngine::confirmTrebleLine(const PeakFrame& pf,
                         const PeakFrame& mainPf,
                         double upperHz,
                         double gate,
                         double passiveActiveHz,
                         double legatoTargetHz) noexcept {
    auto isPassivePriorPeak = [&](double pkHz, double candRefHz) noexcept -> bool {
        if (candRefHz > 0.0) {
            if (passiveActiveHz > 0.0 && legatoTargetHz > 0.0 &&
                std::abs(cents(candRefHz, legatoTargetHz)) <= 48.0 &&
                matchesPassiveNoteHarmonic(pkHz, candRefHz, passiveActiveHz, 4)) {
                return true;
            }
            for (const auto& sl : suppressedLegato_) {
                if (sl.hops > 0 && sl.hz > 0.0 &&
                    matchesPassiveNoteHarmonic(pkHz, candRefHz, sl.hz, 4)) {
                    return true;
                }
            }
        } else {
            for (const auto& sl : suppressedLegato_) {
                if (sl.hops > 0 && sl.hz > 0.0 &&
                    (std::abs(cents(pkHz, sl.hz)) <= 46.0 ||
                     (std::abs(cents(pkHz, sl.hz * 2.0)) <= 45.0 &&
                      pf.cleanAmpNearHz(pkHz) <= mainPf.cleanAmpNearHz(pkHz) * 1.15))) {
                    return true;
                }
            }
        }
        return false;
    };

    const Peak* best = nullptr;
    const Peak* bestLegato = nullptr;
    const bool quietTopRoom = (pf.bgNoiseRatio < 0.24 && pf.rawHiFlatness < 0.66);
    for (const auto& p : pf.peaks) {
        const bool ultraPureTopOct =
            (p.hz >= 3200.0 && p.snr >= 5.2 && p.coherence >= 0.88 && p.sharpness >= 0.80) ||
            (quietTopRoom && p.hz >= 2800.0 && p.snr >= 5.0 && p.coherence >= 0.74 && p.sharpness >= 0.64);
        if (p.hz <= 1150.0 || p.hz > upperHz || (p.snr < 7.0 && !ultraPureTopOct) ||
            p.amplitude < gate * (ultraPureTopOct ? 0.42 : 0.50)) continue;
        if (isPassivePriorPeak(p.hz, 0.0)) continue;
        if (legatoTargetHz > 1150.0 && std::abs(cents(p.hz, legatoTargetHz)) <= 45.0) {
            if (!bestLegato || p.amplitude > bestLegato->amplitude) bestLegato = &p;
        }
        if (!best || p.amplitude > best->amplitude) best = &p;
    }
    if (bestLegato) best = bestLegato;

    double verified = 0.0;
    const bool bestUltraPureTop = (best &&
        ((best->hz >= 3200.0 && best->snr >= 5.2 && best->coherence >= 0.88 && best->sharpness >= 0.80) ||
         (quietTopRoom && best->hz >= 2800.0 && best->snr >= 5.0 && best->coherence >= 0.74 && best->sharpness >= 0.64)));
    double adjHiBandRms = pf.bandCleanRms(1150.0, upperHz);
    if (best) {
        double passivePowSq = 0.0;
        for (const auto& p : pf.peaks) {
            if (p.hz <= 1150.0 || p.hz > upperHz) continue;
            if (isPassivePriorPeak(p.hz, best->hz)) {
                passivePowSq += 0.54 * p.amplitude * p.amplitude;
            }
        }
        if (passivePowSq > 0.0) {
            adjHiBandRms = std::sqrt(std::max(1e-12, adjHiBandRms * adjHiBandRms - passivePowSq));
        }
    }
    // Let a first high peak seed the next hop even when impact energy
    // depresses its share of the band. Never promote the seed by itself.
    const bool strikeSeed = best && best->hz >= 2300.0 && !hmm_.isVoiced() && ctx_.liveSignalHops_ <= 12u &&
        pf.rawHiFlatness < 0.62 && best->snr >= 7.0 && best->coherence >= 0.55 &&
        best->amplitude >= 0.30 * adjHiBandRms;
    if (best && pf.rawHiFlatness < 0.68 && pf.bgNoiseRatio < 0.46 &&
        (strikeSeed || best->amplitude >= 0.56 * adjHiBandRms ||
         ((best->snr >= 16.0 || bestUltraPureTop) && best->amplitude >= (bestUltraPureTop ? 0.68 : 0.78) * pf.bandCleanRms(
             best->hz * 0.88, std::min(upperHz, best->hz * 1.12))))) {
        const double dcPrev = (prevLineHz_ > 0.0) ? std::abs(cents(best->hz, prevLineHz_)) : 999.0;
        const bool standardPair = (best->snr >= 9.0 && best->sharpness >= 0.46 &&
            (best->sharpness >= 0.62 || prevLineSharp_ >= 0.62 ||
             (std::min(best->coherence, prevLineCoh_) >= 0.70 && dcPrev <= 8.0)) &&
            std::max(best->coherence, prevLineCoh_) >= 0.66);
        const bool topOctPurePair =
            (best->hz >= 3200.0 && dcPrev <= 6.0 &&
             std::min(best->snr, prevLineSnr_) >= 5.2 &&
             std::max(best->snr, prevLineSnr_) >= 8.5 &&
             std::min(best->coherence, prevLineCoh_) >= 0.88 &&
             std::min(best->sharpness, prevLineSharp_) >= 0.80) ||
            (quietTopRoom && best->hz >= 2800.0 && dcPrev <= 10.0 &&
             std::min(best->snr, prevLineSnr_) >= 5.0 &&
             std::max(best->snr, prevLineSnr_) >= 6.4 &&
             std::min(best->coherence, prevLineCoh_) >= 0.72 &&
             std::max(best->coherence, prevLineCoh_) >= 0.78 &&
             std::min(best->sharpness, prevLineSharp_) >= 0.64);
        const bool strikePair = strikeSeed && dcPrev <= 8.0 && best->sharpness >= 0.46 && prevLineCoh_ >= 0.55;
        if (prevLineSeq_ + 1 == ctx_.sequence_ && prevLineHz_ > 0.0 &&
            dcPrev <= 18.0 && (standardPair || topOctPurePair || strikePair)) {
            verified = best->hz;
            for (const auto& p : pf.peaks) {
                if (p.snr < 3.6 || p.sharpness < 0.40 ||
                    std::abs(cents(p.hz, best->hz)) <= 26.0) continue;
                if (p.hz <= 1145.0 && isIsolatedWoodenActionKnock(pf, &mainPf, p.hz, best->hz)) continue;
                const bool possibleRoot = p.hz >= best->hz / 6.2 &&
                    CausalPitchHmm::isUpperIntegerOvertone(best->hz, p.hz);
                if (!possibleRoot && isPassivePriorPeak(p.hz, best->hz)) continue;
                if (p.amplitude >= best->amplitude * (possibleRoot ? 0.20 : 0.80) &&
                    (possibleRoot || (p.hz >= 330.0 && p.snr >= best->snr * 0.25))) {
                    verified = 0.0;
                    break;
                }
            }
            // Veto high-order string overtones (7f..26f) when the fine-bin main
            // spectrum resolves >=3 lower harmonics of that common fundamental,
            // even when 1f or a pluck-node partial is absent.
            if (verified > 0.0) {
                for (int divM = 8; divM <= 25 && verified > 0.0; ++divM) {
                    if (best->hz / static_cast<double>(divM) < 55.0) break;
                    if (best->hz / static_cast<double>(divM) > 265.0) continue;
                    for (double bStiff : {0.0, 0.00009}) {
                        const double f0Est = best->hz /
                            (static_cast<double>(divM) * std::sqrt(1.0 + bStiff * static_cast<double>(divM * divM - 1)));
                        int mainHits = 0;
                        int mainLowHits = 0;
                        int shortHiHits = 0;
                        for (int m = 1; m < divM && m <= 19; ++m) {
                            const double fm = f0Est * static_cast<double>(m) *
                                std::sqrt(1.0 + bStiff * static_cast<double>(m * m - 1));
                            const auto* pm = nearestPeak(mainPf, fm, std::max(mainPf.bin * 0.95, fm * 0.013));
                            if (pm && pm->snr >= 3.00 && pm->sharpness >= 0.38) {
                                ++mainHits;
                                if (m <= 7) ++mainLowHits;
                            }
                            if (fm >= 420.0 && std::abs(cents(fm, best->hz)) > 35.0) {
                                const auto* ps = nearestPeak(pf, fm, std::max(pf.bin * 0.65, fm * 0.012));
                                if (ps && ps->snr >= 4.20 && ps->sharpness >= 0.48) {
                                    ++shortHiHits;
                                }
                            }
                        }
                        if ((mainHits >= 4 && mainLowHits >= 2) || shortHiHits >= 5) {
                            verified = 0.0;
                            break;
                        }
                    }
                }
            }
        }
        prevLineSeq_ = ctx_.sequence_;
        prevLineHz_ = best->hz;
        prevLineSnr_ = best->snr;
        prevLineCoh_ = best->coherence;
        prevLineSharp_ = best->sharpness;
    }
    return verified;
}

void MonoEngine::mergeShortWindow(HopEvidence& hop, const PeakFrame* bootShort) {
    const PeakFrame& fastMidPf = hop.nimbleMidLegPeaks.has_value() ? *hop.nimbleMidLegPeaks : hop.peaks;
    // Nimble 85.3 ms (1024-sample @ 12 kHz) High-Register Assist (>1350 Hz, F6..C8):
    // Ultra-high piano keys (especially D7..C8) ring for only 60-110 ms, getting diluted -6 dB
    // inside a 171 ms (2048) or 341 ms (4096) Hann window. Scoring >1350 Hz on 1024 captures them at full crest!
    if (recentTrebleHoldHops_ > 0) --recentTrebleHoldHops_;
    if (upwardOctaveHops_ > 0) {
        if (hmm_.isVoiced() && upwardOctaveTargetHz_ > 0.0 &&
            std::abs(cents(hmm_.activeHz_, upwardOctaveTargetHz_)) <= 45.0) {
            upwardOctaveHops_ = 0;
            upwardOctaveTargetHz_ = 0.0;
        } else {
            --upwardOctaveHops_;
        }
    }
    const double shortMinHz = 1145.0;
    const double shortMidMinHz = 880.0;
    if (hop.size != shortSize && input_.end_ >= shortSize + input_.hop_ && hop.upperHz > shortMidMinHz &&
        (hop.onsetActive || !hmm_.isVoiced() || hmm_.activeHz_ > 865.0 || hop.peaks.highBandRms >= hop.baseGate * 0.25)) {
        // A short bank first reached during an attack must not inherit that
        // same attack as ambient noise from a settling middle bank. Reuse
        // the first-strike estimator and retain any measured idle floor.
        const bool freshProbe = hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
            hop.onsetActive && !hmm_.isVoiced() && ctx_.liveSignalHops_ <= 18u &&
            !ctx_.short_.isFloorSeeded() && ctx_.middle_.isSettling();
        if (!freshProbe && !ctx_.short_.isFloorSeeded() && ctx_.middle_.isFloorSeeded()) {
            ctx_.short_.seedFloorFrom(ctx_.middle_);
        }
        if (bootShort) hop.shortTreblePeaks.emplace(*bootShort);
        else hop.shortTreblePeaks.emplace(ctx_.short_.analyse(input_.ring_, input_.end_, input_.rate_, input_.hop_, hop.lowerHz, hop.freeze, hop.onsetActive,
                                                     ctx_.config_.noiseSuppression, ctx_.config_.inputProfile, hop.baseGate, freshProbe));
        bool shActPassivelyDecaying = false;
        if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic) {
            // Check treble abandoned-note slots on ctx_.short_ for instant trill/re-strike release:
            double restruckTrebleHz = 0.0;
            for (auto& sl : suppressedLegato_) {
                if (sl.hops == 0 || sl.hz < 880.0) continue;
                const double shOld = hop.shortTreblePeaks->cleanAmpNearHz(sl.hz);
                const double mainOld = hop.peaks.cleanAmpNearHz(sl.hz);
                if (shOld < hop.baseGate * 0.08 && mainOld < hop.baseGate * 0.10) {
                    sl = SuppressedLegatoNote{};
                } else if ((shOld >= sl.minAmp * 1.34 + hop.baseGate * 0.12 && shOld >= mainOld * 1.06) ||
                           (shOld >= sl.minAmp * 1.54 + hop.baseGate * 0.14)) {
                    restruckTrebleHz = sl.hz;
                    sl = SuppressedLegatoNote{};
                } else {
                    sl.minAmp = std::min(sl.minAmp, shOld);
                }
            }

            hop.shortLadderHz = resolvedLowLadder(*hop.shortTreblePeaks);

            // Per-pitch causal short-vs-main treble & upper-mid (880 Hz to the analysis ceiling) legato attack detector:
            const int nVShTrack = activeHmmVoiceCount();
            std::array<double, CausalPitchHmm::kMaxVoices + 1> curShAmp{};
            for (const auto& pk : hop.shortTreblePeaks->peaks) {
                if (pk.hz < 860.0) continue;
                if (pk.hz > hop.upperHz) break;
                if (pk.snr < 3.40 || pk.sharpness < 0.46) continue;
                int dStr = -1;
                const int sIdx = resolveHmmStateIndex(pk.hz, dStr);
                if (sIdx >= 1 && sIdx <= nVShTrack) {
                    const auto uIdx = static_cast<std::size_t>(sIdx);
                    curShAmp[uIdx] = std::max(curShAmp[uIdx], pk.amplitude);
                }
            }
            if (!hmm_.isVoiced() || legatoPrevShBaseHz_ <= 0.0 ||
                std::abs(cents(hmm_.activeHz_, legatoPrevShBaseHz_)) > 58.0) {
                legatoPrevShBaseHz_ = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
                prevShStateAmp0_ = curShAmp;
                prevShStateAmp1_ = curShAmp;
                maxShStateAmp_ = curShAmp;
            } else {
                const double fAct = hmm_.activeHz_;
                const auto uAct = static_cast<std::size_t>(std::clamp(hmm_.activeState_, 1, nVShTrack));
                const double shAct = (fAct >= 860.0)
                    ? std::max(curShAmp[uAct], hop.shortTreblePeaks->cleanAmpNearHz(fAct))
                    : fastMidPf.cleanAmpNearHz(fAct);
                const double mainAct = hop.peaks.cleanAmpNearHz(fAct);
                const double refPrevShAct = std::max(prevShStateAmp0_[uAct], prevShStateAmp1_[uAct]);
                shActPassivelyDecaying = (fAct >= 860.0)
                    ? (shAct <= mainAct * 1.06 && (refPrevShAct <= 0.0 || shAct <= refPrevShAct * 1.10))
                    : hop.midActPassivelyDecaying;
                if (restruckTrebleHz > 0.0 && hmm_.voicedHops_ >= 2 && shActPassivelyDecaying &&
                    std::abs(cents(restruckTrebleHz, fAct)) >= 68.0) {
                    legatoSwitchHops_ = 12u;
                    legatoTargetHz_ = restruckTrebleHz;
                }
                if (hmm_.voicedHops_ >= 3 && shActPassivelyDecaying && shAct >= hop.baseGate * 0.30 &&
                    hop.shortTreblePeaks->bgNoiseRatio < 0.34 && hop.shortTreblePeaks->rawHiFlatness < 0.62) {
                    double bestHiAmp = 0.0;
                    double bestHiHz = 0.0;
                    for (const auto& pk : hop.shortTreblePeaks->peaks) {
                        if (pk.hz < std::max(880.0, hop.lowerHz)) continue;
                        if (pk.hz > hop.upperHz) break;
                        const double minSnrReq = hop.strongMode ? ((hop.shortTreblePeaks->bgNoiseRatio < 0.24) ? 3.85 : 4.35) : 3.95;
                        if (pk.snr < minSnrReq || pk.sharpness < 0.52) continue;
                        if (pk.amplitude < std::max(hop.baseGate * 0.38, shAct * 0.16)) continue;
                        if (std::abs(cents(pk.hz, fAct)) < 68.0) continue;
                        if (CausalPitchHmm::isUpperIntegerOvertone(pk.hz, fAct)) continue;
                        if (hop.shortLadderHz > 0.0 && CausalPitchHmm::isUpperIntegerOvertone(pk.hz, hop.shortLadderHz)) continue;
                        if (isSuppressedLegatoFundamental(pk.hz, 46.0)) continue;
                        bool isHighOrderActHarm = false;
                        for (int hk = 2; hk <= 25; ++hk) {
                            if (fAct * static_cast<double>(hk) > hop.upperHz * 1.04) break;
                            for (double bS : {0.0, 0.00010}) {
                                const double fHk = fAct * static_cast<double>(hk) *
                                    std::sqrt(1.0 + bS * static_cast<double>(hk * hk - 1));
                                if (std::abs(cents(pk.hz, fHk)) <= 46.0) {
                                    isHighOrderActHarm = true;
                                    break;
                                }
                            }
                            if (isHighOrderActHarm) break;
                        }
                        if (isHighOrderActHarm) continue;
                        int dStr = -1;
                        const int sCand = resolveHmmStateIndex(pk.hz, dStr);
                        if (sCand < 1 || sCand > nVShTrack || sCand == hmm_.activeState_) continue;
                        const auto uCand = static_cast<std::size_t>(sCand);
                        const double mainNew = hop.peaks.cleanAmpNearHz(pk.hz);
                        const double refPrevShNew = prevShStateAmp0_[uCand];
                        if (pk.amplitude >= std::max(hop.baseGate * 0.40, mainNew * 1.15) &&
                            pk.amplitude >= std::max(hop.baseGate * 0.40, refPrevShNew * 1.55) &&
                            pk.amplitude > bestHiAmp) {
                            const double parent = freshLowerSeries(*hop.shortTreblePeaks, hop.peaks, pk, fAct);
                            // The independent bass handoff covers 3 x 68 Hz.
                            // A short window alone must not redirect below it.
                            if (parent > 0.0 && parent < 205.0) continue;
                            bestHiAmp = pk.amplitude;
                            bestHiHz = parent > 0.0 ? parent : pk.hz;
                        }
                    }
                    if (bestHiHz > 0.0) {
                        legatoSwitchHops_ = 12u;
                        legatoTargetHz_ = bestHiHz;
                    }
                }
                for (int si = 1; si <= nVShTrack; ++si) {
                    const auto ui = static_cast<std::size_t>(si);
                    if (hmm_.voicedHops_ <= 2) {
                        maxShStateAmp_[ui] = std::max(maxShStateAmp_[ui], curShAmp[ui]);
                    } else {
                        maxShStateAmp_[ui] = std::max(maxShStateAmp_[ui] * 0.962, curShAmp[ui]);
                    }
                }
                prevShStateAmp0_ = prevShStateAmp1_;
                prevShStateAmp1_ = curShAmp;
            }

            const bool allowConfirm = !hop.strongMode ||
                (hop.shortTreblePeaks->bgNoiseRatio < 0.28 && hop.shortTreblePeaks->rawHiFlatness < 0.54);
            const double passiveActForLine = (hmm_.isVoiced() && hmm_.voicedHops_ >= 3 && shActPassivelyDecaying)
                ? hmm_.activeHz_ : 0.0;
            // A hammer transient raises the broadband estimate. Still let
            // the two-frame check test a narrow, dominant top-octave tone.
            const bool firstUpper = !allowConfirm && !hmm_.isVoiced() &&
                hop.onsetActive && ctx_.liveSignalHops_ <= 18u &&
                hop.shortTreblePeaks->bgNoiseRatio < 0.43 &&
                (hop.shortTreblePeaks->rawHiFlatness < 0.50 ||
                 (ctx_.liveSignalHops_ <= 6u && hop.shortTreblePeaks->rawHiFlatness < 0.62 &&
                  hop.shortTreblePeaks->bandCleanRms(2300.0, hop.upperHz) >
                  hop.shortTreblePeaks->bandCleanRms(1150.0, 2300.0)));
            if ((allowConfirm || firstUpper) && hop.shortLadderHz <= 0.0) {
                const auto& sh = *hop.shortTreblePeaks;
                const double line = confirmTrebleLine(sh, hop.peaks, hop.upperHz, hop.baseGate,
                                                      passiveActForLine, legatoTargetHz_);
                if (allowConfirm) {
                    hop.confirmedLineHz = line;
                } else if (line >= 2000.0) {
                    const double amp = sh.cleanAmpNearHz(line);
                    const double band = sh.bandCleanRms(1150.0, hop.upperHz);
                    const bool dominant = sh.rawHiFlatness < 0.50 && amp >= 0.75 * band;
                    if (dominant || (line >= 2300.0 && amp >= 0.30 * band &&
                        prevLineSnr_ >= 7.0 && prevLineCoh_ >= 0.55 && prevLineSharp_ >= 0.46 &&
                        coherentStrike(input_, line))) {
                        hop.confirmedLineHz = line;
                    }
                }
            }

            // Causal differential upward-octave strike detector (e.g. C6 -> C7, C7 -> C8):
            // A single bright note decays monotonically across 1f and 2f together, and a
            // same-key restrike surges 1f and 2f together. Only a fresh strike one octave
            // higher produces an impulsive >=1.95x short-window jump at 2*f0 above the longer
            // main window while 1f and 3f simultaneously decay and then collapse.
            if (hmm_.isVoiced() && hmm_.activeHz_ >= 400.0 && hmm_.activeHz_ * 2.0 <= hop.upperHz * 1.005) {
                const double fBase = hmm_.activeHz_;
                const double sh1f = hop.shortTreblePeaks->cleanAmpNearHz(fBase);
                const double sh2f = hop.shortTreblePeaks->cleanAmpNearHz(fBase * 2.0);
                const double sh3f = (fBase * 3.0 <= hop.upperHz)
                    ? hop.shortTreblePeaks->cleanAmpNearHz(fBase * 3.0) : 0.0;
                const double main1f = hop.peaks.cleanAmpNearHz(fBase);
                const double main2f = hop.peaks.cleanAmpNearHz(fBase * 2.0);
                if (prevOctBaseHz_ <= 0.0 || std::abs(cents(fBase, prevOctBaseHz_)) > 45.0) {
                    prevOctBaseHz_ = fBase;
                    prevOctSh1f_ = {sh1f, sh1f, sh1f};
                    prevOctSh2f_ = {sh2f, sh2f, sh2f};
                } else {
                    const double refSh1f = std::max(prevOctSh1f_[0], prevOctSh1f_[1]);
                    const double refSh2f = std::min(prevOctSh2f_[0], prevOctSh2f_[1]);
                    if (hmm_.voicedHops_ >= 3 && refSh2f > 1e-7 && refSh1f >= hop.baseGate * 0.25 &&
                        sh2f >= std::max(hop.baseGate * 1.25, main2f * 1.50) &&
                        sh2f >= refSh2f * 1.95 &&
                        sh1f <= sh2f * 0.85 &&
                        sh1f <= std::max(main1f * 0.78, refSh1f * 0.85) &&
                        sh3f <= std::max(sh2f * 0.22, refSh1f * 0.65)) {
                        upwardOctaveHops_ = 22u;
                        upwardOctaveTargetHz_ = fBase * 2.0;
                        ctx_.onsetActiveHops_ = std::max<unsigned>(ctx_.onsetActiveHops_, 4u);
                    }
                    // A second attack need not silence the first string. Look
                    // for differential growth of a narrow upper line against
                    // both the old fundamental and the longer spectrum. A
                    // same-note restrike normally raises the odd lines too.
                    if (hop.onsetActive && hmm_.voicedHops_ >= 7 && fBase > shortMinHz * 0.5 &&
                        fBase <= 1150.0 && main1f >= hop.baseGate && sh1f <= main1f * 1.7) {
                        const auto& sh = *hop.shortTreblePeaks;
                        for (int order : {2, 4}) {
                            const double expected = fBase * order;
                            if (expected > hop.upperHz) break;
                            const auto* p = nearestPeak(sh, expected, expected * 0.021);
                            if (!p || p->snr < 8.0 || p->sharpness < 0.60 || p->coherence < 0.68 ||
                                p->amplitude < std::max({hop.baseGate * 2.0, sh1f * (order == 2 ? 2.35 : 0.7),
                                    sh.strongest * 0.68, hop.peaks.cleanAmpNearHz(p->hz) * 1.90}) ||
                                sh3f > p->amplitude * 0.12 ||
                                (order == 2 && p->amplitude < refSh2f * 3.0) ||
                                (order == 4 && sh2f > p->amplitude * 0.62)) continue;
                            // An exact harmonic growing by itself is ambiguous.
                            // Require an independently growing octave pair or
                            // a center measurably displaced from the old comb.
                            const double second = 2.0 * p->hz;
                            const bool pair = second <= hop.upperHz &&
                                sh.cleanAmpNearHz(second) >= std::max(p->amplitude * 0.015,
                                    hop.peaks.cleanAmpNearHz(second) * 1.55);
                            if (!pair && std::abs(cents(p->hz, expected)) < 5.0) continue;
                            legatoTargetHz_ = p->hz;
                            legatoSwitchHops_ = 4u;
                            break;
                        }
                    }
                    // An octave can overlap the old fundamental in the short-middle
                    // band. Require a new, independently resolved pair before the
                    // longer spectrum catches up. A swelling 2f alone cannot qualify.
                    if (hmm_.voicedHops_ >= 7 && 2.0 * fBase >= shortMidMinHz &&
                        2.0 * fBase <= shortMinHz && 4.0 * fBase <= hop.upperHz &&
                        sh2f > std::max({hop.baseGate * 2.0, sh1f * 1.90, main2f * 3.0, refSh2f * 3.0}) &&
                        sh1f <= 0.80 * main1f && sh3f < 0.06 * sh2f) {
                        const auto& sh = *hop.shortTreblePeaks;
                        const auto* p = nearestPeak(sh, 2.0 * fBase, fBase * 0.035);
                        if (p && p->snr >= 10.0 && p->coherence >= 0.80 && p->sharpness >= 0.65 &&
                            p->amplitude >= sh.strongest * 0.85) {
                            const auto* q = nearestPeak(sh, p->hz * 2.0, p->hz * 0.018);
                            // A quiet partner can remain coherent through the initial surge.
                            // Require a clean, sustained primary before accepting its weaker pair.
                            const bool sustained = p->snr >= 30.0 && p->coherence >= 0.88 &&
                                prevOctSh2f_[2] > 0.40 * sh2f && q && q->coherence >= 0.70 && q->sharpness >= 0.80;
                            if (q && q->snr >= (sustained ? 2.60 : 3.80) && q->coherence >= 0.60 && q->sharpness >= 0.58 &&
                                q->amplitude >= std::max(0.007 * p->amplitude, hop.peaks.cleanAmpNearHz(q->hz) * 2.0)) {
                                hop.liveOctaveUpHz = p->hz;
                            }
                        }
                    }
                    prevOctSh1f_[0] = prevOctSh1f_[1];
                    prevOctSh1f_[1] = prevOctSh1f_[2];
                    prevOctSh1f_[2] = sh1f;
                    prevOctSh2f_[0] = prevOctSh2f_[1];
                    prevOctSh2f_[1] = prevOctSh2f_[2];
                    prevOctSh2f_[2] = sh2f;
                }
            } else if (!hmm_.isVoiced()) {
                prevOctBaseHz_ = 0.0;
            }
            if (legatoSwitchHops_ > 0 && legatoSwitchHops_ <= 4 && legatoTargetHz_ > shortMinHz &&
                hmm_.isVoiced() && hmm_.voicedHops_ >= 7 &&
                (std::abs(cents(legatoTargetHz_, 2.0 * hmm_.activeHz_)) <= 45.0 ||
                 std::abs(cents(legatoTargetHz_, 4.0 * hmm_.activeHz_)) <= 45.0)) {
                const auto& sh = *hop.shortTreblePeaks;
                const auto* pk = nearestPeak(sh, legatoTargetHz_, legatoTargetHz_ * 0.012);
                if (pk && pk->snr >= 6.0 && pk->coherence >= 0.55 && pk->sharpness >= 0.54 &&
                    pk->amplitude >= std::max(hop.baseGate * 0.80, sh.cleanAmpNearHz(hmm_.activeHz_) * 0.50)) {
                    hop.liveOctaveUpHz = pk->hz;
                }
            }
            // Keep verifying the new octave while the older, slower spectrum
            // still includes the lower note. Yield immediately to a re-pluck.
            if (hmm_.isVoiced() && hmm_.prevNoteHops_ >= 36 && legatoSwitchHops_ == 0 &&
                hmm_.activeHz_ >= shortMidMinHz && hmm_.activeHz_ <= shortMinHz &&
                std::abs(cents(hmm_.activeHz_, 2.0 * hmm_.prevNoteHz_)) <= 25.0) {
                const auto& sh = *hop.shortTreblePeaks;
                const auto* p = nearestPeak(sh, hmm_.activeHz_, hmm_.activeHz_ * 0.008);
                const double old = sh.cleanAmpNearHz(hmm_.prevNoteHz_);
                if (p && p->snr >= 8.0 && p->coherence >= 0.72 && p->sharpness >= 0.60 &&
                    p->amplitude > std::max({hop.baseGate, old * 0.20, sh.strongest * 0.25}) &&
                    old < hop.peaks.cleanAmpNearHz(hmm_.prevNoteHz_) * 1.50 &&
                    sh.cleanAmpNearHz(3.0 * hmm_.prevNoteHz_) < 0.06 * p->amplitude) {
                    hop.liveOctaveUpHz = p->hz;
                }
            }
            if (upwardOctaveHops_ > 0 && upwardOctaveTargetHz_ > 0.0) {
                const double oldRoot = upwardOctaveTargetHz_ * 0.5;
                const double curSh1f = hop.shortTreblePeaks->cleanAmpNearHz(oldRoot);
                const double curSh2f = hop.shortTreblePeaks->cleanAmpNearHz(upwardOctaveTargetHz_);
                const double curSh3f = (oldRoot * 3.0 <= hop.upperHz)
                    ? hop.shortTreblePeaks->cleanAmpNearHz(oldRoot * 3.0) : 0.0;
                if (curSh2f >= hop.baseGate * 0.80 && curSh1f <= curSh2f * 0.16 && curSh3f <= curSh2f * 0.10) {
                    hop.liveOctaveUpHz = upwardOctaveTargetHz_;
                }
            }
        }
        const double shHiBand = hop.shortTreblePeaks->bandCleanRms(1150.0, hop.upperHz);
        const double minShOnset = std::max(0.00028, hop.baseGate * 0.52);
        double topDiscreteHiAmp = 0.0;
        for (const auto& pk : hop.shortTreblePeaks->peaks) {
            if (pk.hz <= 1150.0) continue;
            if (pk.hz > hop.upperHz) break;
            if (pk.snr >= 4.40 && pk.sharpness >= 0.58) {
                topDiscreteHiAmp = std::max(topDiscreteHiAmp, pk.amplitude);
            }
        }
        if (ctx_.config_.inputProfile == InputProfile::mic &&
            hop.shortTreblePeaks->bgNoiseRatio < (hop.strongMode ? 0.25 : 0.28) &&
            hop.shortTreblePeaks->rawHiFlatness < 0.54 &&
            shHiBand > minShOnset &&
            topDiscreteHiAmp >= shHiBand * 0.52 &&
            ((ctx_.prevShortHiRms_ <= minShOnset * 0.45 && shHiBand > minShOnset * 0.95) ||
             (ctx_.prevShortHiRms_ > 1e-7 && shHiBand > ctx_.prevShortHiRms_ * 1.55))) {
            hop.shortTrebleRestrike = true;
        }
        ctx_.prevShortHiRms_ = (shHiBand > ctx_.prevShortHiRms_)
            ? shHiBand
            : (ctx_.prevShortHiRms_ * 0.80 + shHiBand * 0.20);
        const int nVShort = activeHmmVoiceCount();
        bool anyUpperShortPromoted = false;
        if (hop.upperHz > shortMinHz) {
            std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> shortObs{};
            if (legatoSwitchHops_ > 0 && legatoTargetHz_ > shortMinHz) {
                hop.shortTrebleRestrike = true;
            }
            if (hop.liveOctaveUpHz > 0.0) {
                for (int s = 1; s <= nVShort; ++s) {
                    auto& cm = hop.stateObs[static_cast<std::size_t>(s)];
                    if (cm.valid && std::abs(cents(cm.hz, hop.liveOctaveUpHz * 0.5)) <= 45.0) {
                        cm = SwipeCandidate{};
                    }
                }
            }
            evaluateSwipeCandidates(NsdfResult{}, *hop.shortTreblePeaks, std::max(hop.lowerHz, shortMinHz), hop.upperHz,
                                    hop.baseGate, hop.onsetActive, shortObs, hop.confirmedLineHz, hop.liveOctaveUpHz, legatoTargetHz_);
            // A partly filled main window may still have no candidate.
            // A new track requires the spectral pair and a clear phase
            // match. Support a fading track at a score below both entry
            // thresholds, only while a matching peak is still present.
            const bool active = hmm_.isVoiced();
            const double probe = active ? hmm_.activeHz_ : hop.confirmedLineHz;
            if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
                probe >= 2300.0 && (!active || hmm_.voicedHops_ < 5) &&
                ctx_.liveSignalHops_ <= 12u && hop.shortLadderHz <= 0.0) {
                const auto idx = static_cast<std::size_t>(resolveHmmStateIndex(probe, -1));
                const auto& sh = *hop.shortTreblePeaks;
                const auto* p = nearestPeak(sh, probe, sh.bin * 1.25);
                double target = 0.0;
                int str = -1;
                const bool needSupport = active
                    ? (shortObs[idx].score < 1.35 && hop.stateObs[idx].score < 1.35)
                    : (!shortObs[idx].valid && hop.onsetActive && hop.peaks.musicalRms < 0.25 * shHiBand &&
                       std::none_of(hop.stateObs.begin(), hop.stateObs.end(),
                           [](const SwipeCandidate& c) { return c.valid && c.score > 1.0; }));
                if (needSupport && p && p->hz <= hop.upperHz && p->snr >= (active ? 2.60 : 12.0) &&
                    p->coherence >= (active ? 0.52 : 0.65) && (active || p->sharpness >= 0.60) &&
                    p->amplitude >= hop.baseGate * (active ? 0.60 : 1.50) &&
                    p->amplitude >= shHiBand * (active ? 0.32 : 0.45) && sh.rawHiFlatness < 0.62 &&
                    resolveHmmStateIndex(p->hz, -1) == static_cast<int>(idx) &&
                    resolveMonoTarget(p->hz, target, str) && coherentStrike(input_, p->hz)) {
                    const double clarity = std::clamp(p->coherence, 0.55, 0.82);
                    shortObs[idx] = SwipeCandidate{true, static_cast<int>(idx), str, p->hz, target,
                        active ? 1.35 : 2.30, clarity, p->snr / (p->snr + 14.0)};
                }
            }
            // Limit this fallback to B7 and higher on the configured A4 grid.
            // Lower isolated lines can be upper partials of a guitar or piano.
            const double topMinHz = ctx_.config_.referenceHz * std::exp2((lastChromaticMidi - 1 - 69) / 12.0);
            // A split top-register line can be much weaker than the action
            // noise below it. Check the isolated upper band in both windows.
            // The phase test spans two non-overlapping blocks, independently
            // of the overlapping FFTs. Keep normal impulse and HMM checks.
            // Leave dominant lines to the normal acquisition path. Require
            // an impact at least five times louder and reject a plausible
            // lower root before offering a new observation. Early support
            // is limited to a matching peak below the entry threshold.
            if (hop.chromaticMode && hop.shortLadderHz <= 0.0 &&
                ctx_.config_.inputProfile == InputProfile::mic &&
                ((!active && hop.onsetActive) ||
                 (active && hmm_.activeHz_ >= topMinHz && hmm_.voicedHops_ <= 3)) &&
                std::none_of(hop.stateObs.begin(), hop.stateObs.end(),
                    [](const SwipeCandidate& c) { return c.valid && c.score > 1.0; }) &&
                std::none_of(shortObs.begin(), shortObs.end(),
                    [](const SwipeCandidate& c) { return c.valid; })) {
                const auto& sh = *hop.shortTreblePeaks;
                const double topBand = sh.bandCleanRms(2550.0, hop.upperHz);
                for (const auto& p : sh.peaks) {
                    if (p.hz < topMinHz || p.hz > hop.upperHz || p.snr < (active ? 2.6 : 4.0) ||
                        p.amplitude > sh.musicalStrongest * 0.20 || p.amplitude > shHiBand * 0.68 ||
                        p.amplitude < hop.baseGate * 2.0 || p.amplitude < shHiBand * 0.20 ||
                        sh.rawHiFlatness >= 0.56 || sh.bgNoiseRatio >= 0.28 ||
                        p.amplitude < topBand * 0.58) continue;
                    const auto* main = nearestPeak(hop.peaks, p.hz, p.hz * 0.0075);
                    if (!main || main->snr < 2.2 || main->amplitude < p.amplitude * 0.28) continue;
                    const int idx = resolveHmmStateIndex(p.hz, -1);
                    int str = -1;
                    double target = 0.0;
                    if (idx < 1 || idx > nVShort || !resolveMonoTarget(p.hz, target, str)) continue;
                    if (active) {
                        if (idx != hmm_.activeState_ || std::abs(cents(p.hz, hmm_.activeHz_)) > 16.0) continue;
                    } else {
                        // Strong only accepts a buried, concentrated line.
                        // A bright attack is left to normal acquisition.
                        if (hop.strongMode && (hop.peaks.musicalRms < 8.0 * shHiBand ||
                            p.amplitude > shHiBand * 0.60 ||
                            p.amplitude < topBand * (p.sharpness < 0.46 ? 1.0 : 0.90))) continue;
                        if (p.coherence < 0.46 || !coherentStrike(input_, p.hz) ||
                            (hmm_.releaseAnchorHops_ && hmm_.releaseAnchorHz_ < 2300.0 &&
                             CausalPitchHmm::isUpperIntegerOvertone(p.hz, hmm_.releaseAnchorHz_))) continue;
                        bool overtone = false;
                        // A second upper peak far outside the unison spread
                        // suggests a partial series rather than a split top note.
                        for (const auto& other : sh.peaks) {
                            if (other.hz >= 2550.0 && other.snr >= 3.0 &&
                                other.amplitude >= p.amplitude * 0.40 &&
                                std::abs(cents(other.hz, p.hz)) > 48.0) {
                                overtone = true;
                                break;
                            }
                        }
                        for (int d = 2; !overtone && d <= 6; ++d) {
                            const double base = p.hz / d;
                            const auto* low = nearestPeak(hop.peaks, base, base * 0.014);
                            if (low && low->snr >= 3.5 && low->coherence >= 0.60 &&
                                low->sharpness >= 0.48 && low->amplitude > p.amplitude * 0.22) {
                                overtone = true;
                                break;
                            }
                        }
                        if (overtone) continue;
                        hop.confirmedLineHz = p.hz;
                    }
                    const double support = hop.strongMode ? 1.68 : 1.35;
                    shortObs[static_cast<std::size_t>(idx)] = SwipeCandidate{
                        true, idx, str, p.hz, target, active ? support : 2.30, 0.76, p.snr / (p.snr + 14.0)};
                    break;
                }
            }
            for (int s = 1; s <= nVShort; ++s) {
                const auto idx = static_cast<std::size_t>(s);
                bool is3rdHarmOfMid = false;
                if (shortObs[idx].valid && shortObs[idx].hz >= 1145.0 && shortObs[idx].hz < 1420.0) {
                    const double fSub3 = shortObs[idx].hz / 3.0;
                    const auto* p1 = nearestPeak(hop.peaks, fSub3, std::max(hop.peaks.bin * 1.6, fSub3 * 0.025));
                    const auto* p2 = nearestPeak(hop.peaks, fSub3 * 2.0, std::max(hop.peaks.bin * 1.6, fSub3 * 0.050));
                    const auto* p3 = nearestPeak(hop.peaks, shortObs[idx].hz, std::max(hop.peaks.bin * 2.0, shortObs[idx].hz * 0.025));
                    const double ref3 = p3 ? p3->amplitude : hop.baseGate;
                    if (p1 && p1->snr >= 3.0 && p2 && p2->snr >= 3.0 &&
                        p1->amplitude >= ref3 * 0.35 && p2->amplitude >= ref3 * 0.22) {
                        is3rdHarmOfMid = true;
                    }
                }
                bool hasTonalMid340to1145 = false;
                if ((hop.onsetActive || hop.shortTrebleRestrike) && shortObs[idx].valid && shortObs[idx].hz >= 1950.0 && shortObs[idx].hz < 2300.0 &&
                    hop.shortTreblePeaks->bgNoiseRatio < 0.22 && hop.shortTreblePeaks->rawHiFlatness < 0.48) {
                    for (const auto& mpk : hop.peaks.peaks) {
                        if (mpk.hz < 340.0) continue;
                        if (mpk.hz > 1145.0) break;
                        if (mpk.snr >= 3.25 && mpk.sharpness >= 0.46) {
                            hasTonalMid340to1145 = true;
                            break;
                        }
                    }
                } else {
                    hasTonalMid340to1145 = true;
                }
                const bool isLiveOctUpShort = (hop.liveOctaveUpHz > 0.0 && shortObs[idx].valid &&
                    std::abs(cents(shortObs[idx].hz, hop.liveOctaveUpHz)) <= 45.0);
                const bool isLiveLegatoShort = (legatoSwitchHops_ > 0 && legatoTargetHz_ > 0.0 &&
                    shortObs[idx].valid && !is3rdHarmOfMid &&
                    std::abs(cents(shortObs[idx].hz, legatoTargetHz_)) <= 48.0);
                const bool blockShortMidOver = !isLiveOctUpShort && !isLiveLegatoShort && (
                    is3rdHarmOfMid ||
                    (shortObs[idx].hz < 2300.0 && hasTonalMid340to1145 &&
                     hop.peaks.bandCleanRms(340.0, 1145.0) > std::max(1e-9, hop.peaks.bandCleanRms(1150.0, hop.upperHz)) * 2.10) ||
                    (shortObs[idx].hz < 1350.0 &&
                     hop.peaks.bandCleanRms(480.0, 1145.0) > std::max(1e-9, hop.peaks.bandCleanRms(1150.0, hop.upperHz)) * 0.85));
                if (!blockShortMidOver && shortObs[idx].valid && shortObs[idx].hz > shortMinHz) {
                    anyUpperShortPromoted = true;
                    if (!hop.stateObs[idx].valid || shortObs[idx].score > hop.stateObs[idx].score) {
                        hop.stateObs[idx] = shortObs[idx];
                        hop.fromShortTreble[idx] = true;
                    }
                }
            }
        }
        bool anyMiddleAbove815 = false;
        for (int s = 1; s <= nVShort; ++s) {
            const auto& cm = hop.stateObs[static_cast<std::size_t>(s)];
            if (cm.valid && cm.hz >= shortMidMinHz && cm.score >= 1.45) {
                anyMiddleAbove815 = true;
                break;
            }
        }
        // Rescue short 880..1145 Hz plucks (e.g. damped upper-mid harp strings) only when no >1145 Hz treble or ctx_.middle_ >=880 Hz tone exists!
        const bool legatoTargetsShortMid = (legatoSwitchHops_ > 0 &&
            legatoTargetHz_ >= shortMidMinHz && legatoTargetHz_ <= shortMinHz);
        if ((!anyUpperShortPromoted || legatoTargetsShortMid) &&
            (!anyMiddleAbove815 || legatoTargetsShortMid) && hop.lowerHz < shortMinHz) {
            std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> shortMidObs{};
            evaluateSwipeCandidates(NsdfResult{}, *hop.shortTreblePeaks,
                                    std::max(hop.lowerHz, shortMidMinHz), hop.upperHz,
                                    hop.baseGate, hop.onsetActive, shortMidObs,
                                    0.0, hop.liveOctaveUpHz, legatoTargetHz_);
            for (int s = 1; s <= nVShort; ++s) {
                const auto idx = static_cast<std::size_t>(s);
                if (!shortMidObs[idx].valid || shortMidObs[idx].hz < shortMidMinHz || shortMidObs[idx].hz > shortMinHz) continue;
                const double shHz = shortMidObs[idx].hz;
                const auto* shP0 = nearestPeak(*hop.shortTreblePeaks, shHz, std::max(hop.shortTreblePeaks->bin * 1.35, shHz * 0.025));
                if (!shP0 || shP0->snr < 4.50 || shP0->sharpness < 0.58 || shP0->amplitude < hop.baseGate * 0.38) {
                    continue;
                }
                const double shNb = std::max(1e-9, hop.shortTreblePeaks->bandCleanRms(shHz * 0.86, std::min(hop.upperHz, shHz * 1.16)));
                double shHi = hop.shortTreblePeaks->bandCleanRms(std::max(1150.0, shHz * 1.18), hop.upperHz);
                if (legatoTargetsShortMid && hmm_.isVoiced() && hmm_.activeHz_ > 1145.0 &&
                    std::abs(cents(shHz, legatoTargetHz_)) <= 48.0) {
                    const double actAmpSh = hop.shortTreblePeaks->cleanAmpNearHz(hmm_.activeHz_);
                    shHi = std::sqrt(std::max(0.0, shHi * shHi - 0.56 * actAmpSh * actAmpSh));
                }
                if ((shP0->amplitude / shNb) < 0.43 || shHi >= shP0->amplitude * 0.85) {
                    continue;
                }
                bool isHarmOfLowerMid = false;
                for (int divK = 2; divK <= 6; ++divK) {
                    if (divK == 2 && hop.liveOctaveUpHz > 0.0 &&
                        std::abs(cents(shHz, hop.liveOctaveUpHz)) <= 25.0) continue;
                    const double fSub = shHz / static_cast<double>(divK);
                    if (fSub < 125.0) continue;
                    const auto* pSubMd = nearestPeak(hop.peaks, fSub, std::max(hop.peaks.bin * 1.25, fSub * 0.018));
                    const auto* pSubSh = nearestPeak(*hop.shortTreblePeaks, fSub, std::max(hop.shortTreblePeaks->bin * 1.20, fSub * 0.025));
                    const auto* p2SubMd = nearestPeak(hop.peaks, fSub * 2.0, std::max(hop.peaks.bin * 1.4, fSub * 0.032));
                    const auto* p2SubSh = nearestPeak(*hop.shortTreblePeaks, fSub * 2.0, std::max(hop.shortTreblePeaks->bin * 1.25, fSub * 0.032));
                    const bool mdComb = (pSubMd && pSubMd->snr >= 3.40 && pSubMd->sharpness >= 0.46 &&
                                         pSubMd->amplitude >= shP0->amplitude * ((divK <= 3) ? 0.35 : 0.25) &&
                                         (divK == 2 || (p2SubMd && p2SubMd->snr >= 3.00 && p2SubMd->amplitude >= shP0->amplitude * 0.20)));
                    const bool shComb = (pSubSh && pSubSh->snr >= 3.40 && pSubSh->sharpness >= 0.46 &&
                                         pSubSh->amplitude >= shP0->amplitude * ((divK <= 3) ? 0.32 : 0.24) &&
                                         (divK == 2 || (p2SubSh && p2SubSh->snr >= 3.00 && p2SubSh->amplitude >= shP0->amplitude * 0.20)));
                    if (mdComb || shComb) {
                        isHarmOfLowerMid = true;
                        break;
                    }
                }
                if (!isHarmOfLowerMid && (!hop.stateObs[idx].valid || shortMidObs[idx].score > hop.stateObs[idx].score)) {
                    hop.stateObs[idx] = shortMidObs[idx];
                    hop.fromShortTreble[idx] = true;
                }
            }
        }
    } else {
        ctx_.prevShortHiRms_ *= 0.85;
    }
}

}  // namespace model110::detail
