#include "mono/mono_engine.hpp"

namespace model110::detail {

bool MonoEngine::trebleCarrier(double guide, double gate, double& hz) const noexcept {
    const std::size_t n = input_.hop_ / 2;
    if (n < 32 || input_.end_ < 6 * n) return false;
    const double step = tau * guide / input_.rate_;
    const double c = std::cos(step), s = std::sin(step);
    const double cw = std::cos(tau / n), sw = std::sin(tau / n);
    double cr = 1.0, si = 0.0, prevRe = 0.0, prevIm = 0.0;
    std::array<double, 5> slopes{};
    unsigned count = 0;
    bool prevGood = false;
    for (std::size_t b = 0; b < 6; ++b) {
        double re = 0.0, im = 0.0, power = 0.0, wr = 1.0, wi = 0.0;
        const auto start = input_.end_ - (6 - b) * n;
        for (std::size_t j = 0; j < n; ++j) {
            const double x = input_.ring_[(start + j) & (ringSize - 1)];
            const double v = (1.0 - wr) * x;
            re += v * cr;
            im -= v * si;
            power += v * x;
            const double next = cr * c - si * s;
            si = cr * s + si * c;
            cr = next;
            const double nextW = wr * cw - wi * sw;
            wi = wr * sw + wi * cw;
            wr = nextW;
        }
        const double p = re * re + im * im;
        const bool good = p > 0.20 * n * power && p > 0.04 * n * n * gate * gate;
        if (good && prevGood) {
            const double dot = re * prevRe + im * prevIm;
            const double cross = im * prevRe - re * prevIm;
            const double angle = std::atan2(dot < 0.0 ? -cross : cross, std::abs(dot));
            slopes[count++] = guide + angle * input_.rate_ / (tau * n);
        }
        prevGood = good;
        prevRe = re;
        prevIm = im;
    }
    if (count < 3) return false;
    auto mid = slopes.begin() + count / 2;
    std::nth_element(slopes.begin(), mid, slopes.begin() + count);
    double sum = 0.0;
    unsigned agree = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (std::abs(cents(slopes[i], *mid)) <= 0.35) {
            sum += slopes[i];
            ++agree;
        }
    }
    if (agree < 3 || std::abs(cents(*mid, guide)) > 4.0) return false;
    hz = sum / agree;
    return true;
}

MonoEngine::SustainPhase MonoEngine::sustainPhase(double target) const noexcept {
    SustainPhase result;
    if (noteTrackHops_ < 10 || semitoneOverlapHops_ > 0 || !lockIn_.isActive()) return result;
    constexpr auto N = LockInStrobeBank::kTrackHarmonics;
    std::array<double, N> values{};
    std::array<bool, N> crest{};
    unsigned n = 0;
    for (std::size_t i = 0; i < N; ++i) {
        if (lockIn_.trackConfidence(i) < 0.60 || lockIn_.trackCnr(i) < 4.0 ||
            lockIn_.trackHz(i) <= 0.0) continue;
        const double val = lockIn_.trackCentsRelativeTo(i, target) - fletcher_.stretchAtOrder(i);
        if (std::abs(val - monoKalman_.x) > 32.0) continue;
        values[n] = val;
        crest[n++] = lockIn_.trackOnSlewCrest(i);
    }
    if (n < 3) return result;
    auto sorted = values;
    const auto mid = sorted.begin() + n / 2;
    std::nth_element(sorted.begin(), mid, sorted.begin() + n);
    const double center = *mid;
    const double radius = target < 68.0 ? 0.70 : 0.48;
    for (unsigned i = 0; i < n; ++i) {
        if (std::abs(values[i] - center) > radius) continue;
        result.cents += values[i];
        ++result.inliers;
        if (crest[i]) ++result.crests;
    }
    if (result.inliers < 3 || result.inliers * 2 <= n) return {};
    result.cents /= result.inliers;
    return result;
}

double MonoEngine::stepQuadraturePitchLoop(const SwipeCandidate& cand,
                               double prelimTarget,
                               const PeakFrame& activePeaks,
                               double noiseFloorRms,
                               double baseGate,
                               bool sameNoteTrack,
                               bool onsetActive) noexcept {
    const bool isMic = (ctx_.config_.inputProfile == InputProfile::mic);
    const double dt = std::max(0.005, static_cast<double>(input_.hop_) / input_.rate_);
    const double spectralRms = activePeaks.spectralRms;
    const double carrierBandRms = (prelimTarget > 0.0)
        ? std::max(1e-8, activePeaks.bandCleanRms(prelimTarget * 0.82, std::min(input_.rate_ * 0.45, prelimTarget * 6.4)))
        : spectralRms;

    if (!sameNoteTrack || lastMonoHz_ <= 0.0 || !monoKalman_.initialized) {
        const double recentOldHz = (hmm_.prevNoteHz_ > 0.0) ? hmm_.prevNoteHz_
                                 : ((hmm_.releaseAnchorHops_ > 44u) ? hmm_.releaseAnchorHz_ : 0.0);
        const bool fromAdjacentSemitone =
            (recentOldHz > 0.0 && prelimTarget > 0.0 &&
             std::abs(cents(prelimTarget, recentOldHz)) > 55.0 &&
             std::abs(cents(prelimTarget, recentOldHz)) <= 145.0);
        if (fromAdjacentSemitone) {
            acqCount_ = 0;
        }
        double seedHz = cand.hz;
        double relaxDeBiasCents = 0.0;
        if (acqCount_ >= 2 && std::abs(cents(acqBuf_[acqCount_ - 1], cand.hz)) <= 18.0) {
            const std::size_t n = std::min(acqCount_, acqBuf_.size());
            const double firstHz = acqBuf_[0];
            const double lastAcqHz = acqBuf_[n - 1];
            std::array<double, 4> tmp{};
            for (std::size_t k = 0; k < n; ++k) tmp[k] = acqBuf_[k];
            // Four entries at most; keep the partial range explicit for strict GCC builds.
            for (std::size_t k = 1; k < n; ++k) {
                const double value = tmp[k];
                std::size_t j = k;
                while (j > 0 && tmp[j - 1] > value) {
                    tmp[j] = tmp[j - 1];
                    --j;
                }
                tmp[j] = value;
            }
            if (n == 2) {
                seedHz = (cents(firstHz, lastAcqHz) > 0.8 && cents(lastAcqHz, prelimTarget > 0.0 ? prelimTarget : lastAcqHz) > -6.0)
                    ? std::sqrt(tmp[0] * tmp[1])
                    : tmp[1];
            } else {
                seedHz = (cents(firstHz, lastAcqHz) > 0.8) ? tmp[n / 3] : tmp[n / 2];
            }
            if ((fletcher_.seeded && fletcher_.alphaB > 0.15 && cents(seedHz, cand.hz) > 1.5) ||
                (cand.snrProm >= 0.55 && cents(seedHz, cand.hz) < -2.2)) {
                seedHz = cand.hz;
            }
            const double rawSeedC = (prelimTarget > 0.0) ? cents(seedHz, prelimTarget) : 0.0;
            const double dropCents = cents(firstHz, lastAcqHz);
            if (dropCents > 0.20 && rawSeedC > 2.2) {
                relaxDeBiasCents = std::min(rawSeedC * 0.80, std::clamp(dropCents * 1.65, 0.0, 8.0));
            }
        }
        acqCount_ = 0;
        double initC = ((prelimTarget > 0.0) ? cents(seedHz, prelimTarget) : 0.0) - relaxDeBiasCents;
        double hop1LockC = 0.0, hop1LockW = 0.0;
        if (prelimTarget > 0.0 && lockIn_.isActive() &&
            lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, hop1LockC, hop1LockW)) {
            if (isMic && prelimTarget < 105.0) {
                double bestUpper = 0.0;
                for (std::size_t m = 1; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                    bestUpper = std::max(bestUpper, lockIn_.trackConfidence(m));
                }
                if (bestUpper < 0.42) hop1LockW = 0.0;
            }
            if (cand.snrProm >= 0.60 && hop1LockC < initC - 2.5) {
                hop1LockW = 0.0;
            }
            if (hop1LockW >= 0.32 && std::abs(hop1LockC - initC) <= 38.0) {
                const double w0 = std::clamp(hop1LockW * 0.64, 0.0, 0.60);
                initC = (1.0 - w0) * initC + w0 * hop1LockC;
            }
        }
        const double pllSeedRms = lockIn_.compositeCarrierRms();
        const bool highSnrSeed = (spectralRms >= baseGate * 3.2);
        const double seedCarrierAmp = highSnrSeed
            ? ((pllSeedRms > 1e-7) ? std::max(pllSeedRms, carrierBandRms * 0.35) : (carrierBandRms * 0.55))
            : ((pllSeedRms > 1e-7) ? std::max(pllSeedRms, spectralRms * 0.20) : (spectralRms * 0.35));
        filtTargetHz_ = prelimTarget;
        monoKalman_.seed(initC, seedCarrierAmp, 1.8);
        for (auto& hk : harmKalman_) hk.reset();
        pitchHist_.fill(initC);
        pitchHistCount_ = 1;
        pitchHistHead_ = 1;
        noteTrackHops_ = 1;
        repluckClampHops_ = 0;
        pegCatchupHops_ = 0;
        slowPegVotes_ = 0;
        lastSlowPegDelta_ = 0.0;
        lastPegSlew01_ = 0.0;
        return (prelimTarget > 0.0) ? (prelimTarget * std::exp2(initC / 1200.0)) : seedHz;
    }

    // Re-target smoothly if Chromatic peg bend stepped into adjacent semitone or A4 reference changed
    if (filtTargetHz_ > 0.0 && prelimTarget > 0.0 && prelimTarget != filtTargetHz_) {
        const double shiftC = cents(filtTargetHz_, prelimTarget);
        monoKalman_.shiftReference(shiftC);
        for (double& v : pitchHist_) v += shiftC;
        filtTargetHz_ = prelimTarget;
    }

    double rawHz = cand.hz;
    if (std::abs(cents(rawHz, lastMonoHz_)) > 18.0 && cand.clarity < 0.56) {
        rawHz = lastMonoHz_;
    }

    const auto phase = sustainPhase(prelimTarget);
    double trebleHz = 0.0;
    const auto* treblePeak = (prelimTarget >= 880.0 && noteTrackHops_ >= 8 &&
        semitoneOverlapHops_ == 0)
        ? nearestStiffPeak(activePeaks, cand.hz, 1.0) : nullptr;
    const double minTrebleCarrierSnr = (ctx_.config_.noiseSuppression == NoiseSuppression::strong) ? 5.2 : 8.0;
    const bool cleanTreble = treblePeak && treblePeak->snr >= minTrebleCarrierSnr &&
        treblePeak->amplitude >= baseGate * 0.50 &&
        trebleCarrier(treblePeak->hz, baseGate, trebleHz);
    const bool phaseAgrees = cleanTreble || phase.inliers >= 3;
    // A rising envelope alone is not another pluck. Keep the original
    // clamp for ambiguous attacks; release it on independent agreement.
    if (phaseAgrees) repluckClampHops_ = 0;
    else if (onsetActive && noteTrackHops_ > 14) repluckClampHops_ = 9u;

    double preLockCents = cleanTreble ? cents(trebleHz, prelimTarget) : phase.cents;
    double preLockWeight = phaseAgrees ? 0.96 : 0.0;
    const bool preValidLock = phaseAgrees ||
        (noteTrackHops_ >= 2 && repluckClampHops_ == 0 && lockIn_.isActive() &&
         lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, preLockCents, preLockWeight));
    // In a common envelope null, every usable mode has fallen off
    // its crest. Do not carry the preceding turn's open bandwidth into
    // the phase reversal. A new verified motion can re-arm it normally.
    const bool commonNull = !cleanTreble && phase.crests == 0 &&
        (phaseAgrees || (pegCatchupHops_ > 0 && prelimTarget < 880.0)) &&
        !lockIn_.trackOnSlewCrest(0) && !lockIn_.trackOnSlewCrest(1) &&
        !lockIn_.trackOnSlewCrest(2);
    if (commonNull) pegCatchupHops_ = 0;
    const double pllPegSlew = commonNull ? 0.0 : lockIn_.pegSlewStrength();
    if (pllPegSlew >= 0.65) {
        pegCatchupHops_ = 14u; // Keep Kalman convergence open for ~330ms after peg stops until state lands!
        slowPegVotes_ = 0;
    } else if (pegCatchupHops_ > 0) {
        --pegCatchupHops_;
    } else if (preValidLock && noteTrackHops_ >= (cleanTreble ? 10u : 16u) &&
               (!onsetActive || phase.crests >= 3 || cleanTreble) && preLockWeight >= 0.52 &&
               (!lockIn_.hasPartialSurge() || phase.crests >= 3 || cleanTreble) &&
               spectralRms >= baseGate * 1.45) {
        // Dual-domain (FFT peak + PLL phase) slow/late-decay peg consensus:
        // Requires non-beating envelope crest + tight FFT-vs-PLL agreement across consecutive hops.
        int cleanCrestTracks = 0;
        for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
            if (lockIn_.trackConfidence(m) >= 0.48 && lockIn_.trackOnSlewCrest(m)) {
                ++cleanCrestTracks;
            }
        }
        const double rawCandC = cents(cand.hz, prelimTarget);
        const double deltaPll = preLockCents - monoKalman_.x;
        const double deltaSpec = rawCandC - monoKalman_.x;
        const double dist = std::abs(deltaPll);
        const bool loneMicPartial = (isMic && cleanCrestTracks == 1);
        const bool strongSustainSnr = (spectralRms >= baseGate * 3.2);
        const double minSlowDist = (strongSustainSnr && (phase.crests >= 3 || cleanTreble)) ? 0.58 :
                                   (loneMicPartial ? 2.85 : 1.35);
        const double minSlowClarity = loneMicPartial ? 0.78 : 0.56;
        const double agreeTol = loneMicPartial
            ? std::clamp(0.24 + 0.12 * dist, 0.28, 0.85)
            : std::clamp(0.32 + 0.18 * dist, 0.38, 1.45);
        const bool dualDomain = cleanCrestTracks >= 1 && deltaPll * deltaSpec > 0.0 &&
            std::abs(rawCandC - preLockCents) <= agreeTol &&
            cand.snrProm >= (loneMicPartial ? 0.45 : 0.22) && cand.clarity >= minSlowClarity &&
            (!loneMicPartial || lockIn_.trackAtCrest(0) || lockIn_.trackAtCrest(1));
        const bool trebleMove = cleanTreble && deltaPll * deltaSpec > 0.0 &&
            std::abs(rawCandC - preLockCents) <= std::min(2.4, 0.36 + 0.32 * dist);
        const bool multipleCrests = strongSustainSnr && phase.crests >= 4 && dist <= 18.0;
        if (dist >= minSlowDist && dist <= 48.0 && (dualDomain || trebleMove || multipleCrests)) {
            const bool stagnantWhisperTail = (hmm_.voicedPeakRms_ < baseGate * 18.0 &&
                                              spectralRms < baseGate * 1.85 && dist < 2.20 &&
                                              slowPegVotes_ >= 1u &&
                                              std::abs(preLockCents - lastSlowPreLockCents_) < 0.035);
            if (deltaPll * lastSlowPegDelta_ <= 0.0 || dist + 0.20 < std::abs(lastSlowPegDelta_)) {
                slowPegVotes_ = 1u;
            } else if (!stagnantWhisperTail) {
                ++slowPegVotes_;
            }
            lastSlowPreLockCents_ = preLockCents;
            lastSlowPegDelta_ = deltaPll;
            const unsigned needVotes = (trebleMove || multipleCrests ||
                                        (cleanCrestTracks >= 2 && dist >= 2.2)) ? 3u
                                      : ((cleanCrestTracks >= 2) ? 4u : 5u);
            if (slowPegVotes_ >= needVotes) {
                pegCatchupHops_ = 11u;
                slowPegVotes_ = 0u;
            }
        } else {
            slowPegVotes_ = 0u;
            lastSlowPegDelta_ = 0.0;
        }
    } else {
        slowPegVotes_ = 0u;
        lastSlowPegDelta_ = 0.0;
    }
    const bool pegActiveOrCatchingUp = (semitoneOverlapHops_ == 0) && ((pllPegSlew >= 0.35) || (pegCatchupHops_ > 0));

    double detCents = cents(rawHz, prelimTarget);
    if (repluckClampHops_ > 0) {
        --repluckClampHops_;
        detCents = std::clamp(detCents, monoKalman_.x - 1.60, monoKalman_.x + 0.95);
    } else if (noteTrackHops_ <= 5 && detCents > monoKalman_.x + 1.10) {
        detCents = monoKalman_.x + 1.10;
    } else if (!onsetActive && noteTrackHops_ > 18 && spectralRms < baseGate * 2.2 &&
               !pegActiveOrCatchingUp &&
               (cand.snrProm < 0.42 || lockIn_.maxConfidence() < 0.48)) {
        detCents = std::clamp(detCents, monoKalman_.x - 0.85, monoKalman_.x + 0.85);
    }

    pitchHist_[pitchHistHead_] = detCents;
    pitchHistHead_ = (pitchHistHead_ + 1) % pitchHist_.size();
    if (pitchHistCount_ < pitchHist_.size()) ++pitchHistCount_;
    if (noteTrackHops_ < 10000) ++noteTrackHops_;

    double medCents = detCents;
    if (pitchHistCount_ >= 3) {
        const double a = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 1) % pitchHist_.size()];
        const double b = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 2) % pitchHist_.size()];
        const double c = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 3) % pitchHist_.size()];
        medCents = std::max(std::min(a, b), std::min(std::max(a, b), c));
        if (pegActiveOrCatchingUp && ((a > b && b > c) || (a < b && b < c))) {
            medCents = 0.72 * a + 0.28 * b;
        }
    }

    // Fuse spectral estimate with Fletcher-destretched Carrier-Tracking PLL consensus
    double fusedCents = medCents;
    double lockCents = 0.0;
    double lockWeight = 0.0;
    bool hasValidLock = false;
    if (phaseAgrees) {
        hasValidLock = true;
        lockCents = preLockCents;
        lockWeight = preLockWeight;
        // Do not invert trust as the FFT leaves a coherent phase cluster.
        // Preserve normal beat-node damping until a genuine slew is verified.
        fusedCents = lockCents;
    } else if (noteTrackHops_ >= 2 && repluckClampHops_ == 0 &&
               lockIn_.isActive() &&
               lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, lockCents, lockWeight)) {
        hasValidLock = true;
        if (isMic && prelimTarget < 105.0) {
            double bestUpperHarmConf = 0.0;
            for (std::size_t m = 1; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                bestUpperHarmConf = std::max(bestUpperHarmConf, lockIn_.trackConfidence(m));
            }
            if (bestUpperHarmConf < 0.38) {
                lockWeight = std::min(lockWeight, 0.24);
            }
        }
        int pllActiveTracksNow = 0;
        for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
            if (lockIn_.trackConfidence(m) >= 0.42) ++pllActiveTracksNow;
        }
        double effLockW = lockWeight;
        if ((noteTrackHops_ < 9 || onsetActive) && (pllActiveTracksNow < 2 || lockCents < medCents - 1.5)) {
            const double atkRamp = std::clamp(static_cast<double>(noteTrackHops_ - 1) / 8.0, 0.12, 1.0);
            effLockW *= atkRamp * (onsetActive ? 0.38 : 1.0);
        }
        const double diffLM = std::abs(lockCents - medCents);
        if (semitoneOverlapHops_ > 0 && diffLM > 2.0) {
            effLockW *= 0.12;
        }
        const double pllDistFromKal = std::abs(lockCents - monoKalman_.x);
        const double medDistFromKal = std::abs(medCents - monoKalman_.x);
        const bool pllLeadingPeg = pegActiveOrCatchingUp &&
                                   ((pllDistFromKal > medDistFromKal) ||
                                    (pegCatchupHops_ > 0 && (std::abs(medCents) <= 22.0 || medDistFromKal <= pllDistFromKal + 4.5)));
        const double specTrust = std::clamp((cand.snrProm - 0.10) / 0.52, 0.0, 1.0) * (pllLeadingPeg ? 0.10 : 1.0);
        if (diffLM <= 1.25 || (pllLeadingPeg && diffLM <= 24.0)) {
            const double leadW = (pllLeadingPeg && pllActiveTracksNow >= 2)
                ? std::max(effLockW, 0.96)
                : effLockW;
            fusedCents = (1.0 - leadW) * medCents + leadW * lockCents;
        } else if (diffLM <= 2.60) {
            const double tBlend = (diffLM - 1.25) / 1.35;
            const double w = effLockW * (1.0 - 0.62 * specTrust * tBlend);
            fusedCents = (1.0 - w) * medCents + w * lockCents;
        } else if (diffLM <= 28.0 && cand.snrProm > 0.08) {
            const double huberRatio = 2.60 / diffLM;
            const double w = effLockW * huberRatio * (1.0 - 0.62 * specTrust);
            fusedCents = (1.0 - w) * medCents + w * lockCents;
        } else if (cand.snrProm <= 0.08 && lockWeight >= 0.45) {
            fusedCents = lockCents;
        }
    }

    // Clear catch-up latch immediately once monoKalman_.x lands within 0.15c of new post-turn pitch!
    if (pegCatchupHops_ > 0 && pllPegSlew < 0.35) {
        const double targetRef = hasValidLock ? lockCents : fusedCents;
        // A fast turn can end before the phase filters reach the new
        // frequency. Let several agreeing crest observations settle first.
        if ((std::abs(targetRef - monoKalman_.x) <= 0.15 &&
             ((!cleanTreble && phase.crests < 3) || pegCatchupHops_ <= 5)) || lockIn_.maxConfidence() < 0.38) {
            pegCatchupHops_ = 0;
        }
    }
    const double verifiedPegFollow01 = pegActiveOrCatchingUp ? 1.0 : 0.0;
    lastPegSlew01_ = verifiedPegFollow01;

    // Carrier-Envelope & PLL-Coherence Gated Bandwidth
    const double liMaxConf = lockIn_.maxConfidence();
    const double pllCarrierRms = lockIn_.compositeCarrierRms();
    const bool highSnrAttackWindow = (noteTrackHops_ <= 26 && spectralRms >= baseGate * 3.2);
    const double kalmanCarrierAmp = highSnrAttackWindow
        ? ((pllCarrierRms > 1e-7) ? std::max(pllCarrierRms, carrierBandRms * 0.30) : (carrierBandRms * 0.55))
        : ((pllCarrierRms > 1e-7) ? std::max(pllCarrierRms, spectralRms * 0.20) : spectralRms);

    const double absRefFloor = std::max(baseGate * 0.90, noiseFloorRms * 1.15);
    const double margin01 = std::clamp((spectralRms - absRefFloor * 0.72) / std::max(1e-7, absRefFloor * 1.85), 0.02, 1.0);
    const double lifeCarrier = (monoKalman_.peakAmp > 1e-8)
        ? std::clamp(kalmanCarrierAmp / (monoKalman_.peakAmp * 0.28), 0.08, 1.0)
        : 1.0;
    if (!onsetActive && noteTrackHops_ > 16 && spectralRms < baseGate * 1.35 && verifiedPegFollow01 < 0.25) {
        fusedCents = std::clamp(fusedCents, monoKalman_.x - 0.14, monoKalman_.x + 0.14);
    }
    int activePllCnt = 0;
    for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
        if (lockIn_.trackConfidence(m) >= 0.42) ++activePllCnt;
    }
    if (!onsetActive && noteTrackHops_ >= 6 && activePllCnt <= 1 && verifiedPegFollow01 < 0.25) {
        fusedCents = std::clamp(fusedCents, monoKalman_.x - 2.6, monoKalman_.x + 2.6);
    }
    // Keep wide excursion check strictly for pllTailScale,
    // passing ONLY verifiedPegFollow01 into monoKalman_.step so vibrato/spurs/beats never lose damping!
    const bool activePegExcursion = (verifiedPegFollow01 >= 0.35) ||
                                    (lockWeight >= 0.50 && spectralRms >= baseGate * 1.55 &&
                                     ((activePllCnt >= 2 && std::abs(fusedCents - monoKalman_.x) > 4.6) ||
                                      (activePllCnt >= 1 && std::abs(monoKalman_.vel) > 11.0)));
    const double pllTailScale = activePegExcursion
        ? 1.0
        : ((lifeCarrier * lifeCarrier) + verifiedPegFollow01 * (1.0 - lifeCarrier * lifeCarrier));
    const double pllProm = (liMaxConf >= 0.46)
        ? ((0.30 + 0.70 * liMaxConf * liMaxConf) * pllTailScale)
        : 0.0;
    const double effProm = std::max(cand.snrProm * (margin01 * margin01), pllProm);
    const double gammaSnr = std::clamp(effProm * (0.45 + 0.55 * std::max(cand.clarity, liMaxConf)),
                                       0.015, 1.0);

    const double baseFcMin = isMic ? 0.026 : 0.10;
    const bool cleanHighSnrBass = (prelimTarget >= 68.0 && prelimTarget < 115.0 &&
                                   activePllCnt >= 2 && spectralRms >= baseGate * 3.2);
    const unsigned settleHops = (prelimTarget < 68.0) ? 30u : (cleanHighSnrBass ? 28u : 15u);
    const bool initialConverging = (noteTrackHops_ <= settleHops) &&
        !(noteTrackHops_ >= 6 && activePllCnt <= 1 && monoKalman_.x < -4.0) &&
        (fusedCents < monoKalman_.x || (noteTrackHops_ >= 3 && std::abs(fusedCents - monoKalman_.x) > (cleanHighSnrBass ? 0.85 : 2.0)));
    const double settlePeakFc = cleanHighSnrBass ? 2.95 : 1.85;
    const double fcMin = initialConverging
        ? (baseFcMin + (settlePeakFc - baseFcMin) * gammaSnr)
        : baseFcMin;
    const double betaSpeed = isMic ? 0.165 : 0.185;

    const double prevKalX = monoKalman_.x;
    double outCents = monoKalman_.step(fusedCents, kalmanCarrierAmp, gammaSnr, dt,
                                       ctx_.config_.inputProfile, fcMin, betaSpeed, verifiedPegFollow01);
    if (noteTrackHops_ <= 12) {
        const double loBound = std::min(prevKalX, fusedCents);
        const double hiBound = std::max(prevKalX, fusedCents);
        if (outCents < loBound) {
            outCents = loBound;
            monoKalman_.x = outCents;
            monoKalman_.vel *= 0.25;
        } else if (outCents > hiBound) {
            outCents = hiBound;
            monoKalman_.x = outCents;
            monoKalman_.vel *= 0.25;
        }
    }
    return prelimTarget * std::exp2(outCents / 1200.0);
}

}  // namespace model110::detail
