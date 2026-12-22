#include "poly/string_tracker.hpp"

namespace model110::detail {

namespace {
double expectedPartial(const Voice& voice, const Profile& profile, int harmonic) {
    if (profile.learned && harmonic <= static_cast<int>(maxHarmonics)) {
        return std::max(voice.root * profile.ratios[harmonic - 1] * 1.16,
                        voice.root * 0.030 / std::sqrt(harmonic));
    }

    int before = 0, after = 0;
    for (int distance = 1; distance <= 3; ++distance) {
        const int left = harmonic - distance, right = harmonic + distance;
        if (!before && left >= 1 && left <= static_cast<int>(maxHarmonics) && voice.fit.peaks[left - 1]) {
            before = left;
        }
        if (!after && right <= static_cast<int>(maxHarmonics) && voice.fit.peaks[right - 1]) {
            after = right;
        }
    }
    double predicted = voice.root / harmonic;
    if (before && after) {
        const double t = static_cast<double>(harmonic - before) / (after - before);
        predicted = std::pow(voice.fit.peaks[before - 1]->amplitude, 1.0 - t) *
                    std::pow(voice.fit.peaks[after - 1]->amplitude, t);
    } else if (before || after) {
        const int neighbor = before ? before : after;
        predicted = voice.fit.peaks[neighbor - 1]->amplitude * neighbor / harmonic;
    }
    const double cap = (voice.coherence > 0.82 && before && after)
        ? (voice.root * 3.4 / std::pow(harmonic, 0.50))
        : (voice.root * 1.08 / std::pow(harmonic, 0.97));
    const double envelope = std::min(predicted, cap);
    return std::max(envelope * 1.15, voice.root * 0.085 / std::sqrt(harmonic));
}
}  // namespace

StringTracker::StringTracker(const Config& config) {
    configureTargets(config, false);
}

void StringTracker::updateConfig(const Config& config) {
    configureTargets(config, true);
}

void StringTracker::reset() noexcept {
    hits_.fill(0);
    missGrace_.fill(0);
    lastHz_.fill(0.0);
    stage1Hz_.fill(0.0);
    smoothHz_.fill(0.0);
    for (auto& kt : polyKalman_) kt.reset();
    profiles_.fill({});
}

void StringTracker::lostSignal() noexcept {
    hits_.fill(0);
    missGrace_.fill(0);
    lastHz_.fill(0.0);
    stage1Hz_.fill(0.0);
    smoothHz_.fill(0.0);
    for (auto& kt : polyKalman_) kt.reset();
}

bool StringTracker::hasActiveStrings() const noexcept {
    for (std::size_t i = 0; i < count_; ++i) {
        if (hits_[i] >= 1 && lastHz_[i] > 0.0) return true;
    }
    return false;
}

void StringTracker::fillFreezeMask(FreezeMask& mask, bool protectAllTargets) const noexcept {
    mask.count = 0;
    for (std::size_t i = 0; i < count_ && mask.count < maxPolyStrings; ++i) {
        if (hits_[i] >= 1 && lastHz_[i] > 0.0) {
            mask.hz[mask.count++] = lastHz_[i];
        } else if (protectAllTargets && targets_[i] > 0.0) {
            mask.hz[mask.count++] = targets_[i];
        }
    }
}

void StringTracker::restorePublished(Frame& result) const noexcept {
    for (std::size_t i = 0; i < count_ && i < maxPolyStrings; ++i) {
        if (hits_[i] >= 2 && smoothHz_[i] > 0.0) {
            result.strings[i] = tracked(smoothHz_[i], targets_[i]);
        }
    }
}

void StringTracker::analyse(const PeakFrame& frame, InputProfile inputProfile, NoiseSuppression nsMode,
             ResponseMode responseMode, double baseGate, Frame& result) {
    const double refRms = std::max(1e-9, frame.spectralRms);
    const bool wasAnyActive = hasActiveStrings();
    unsigned prevActiveCount = 0;
    for (std::size_t k = 0; k < count_; ++k) {
        if (hits_[k] >= 2 && smoothHz_[k] > 0.0) ++prevActiveCount;
    }

    const bool noisyBroadband = (frame.bgNoiseRatio >= 0.32);
    const double minMaxSnr = (nsMode == NoiseSuppression::strong)
        ? (noisyBroadband ? 7.2 : 6.2)
        : (inputProfile == InputProfile::pickup
            ? 5.1
            : (noisyBroadband ? 6.4 : (wasAnyActive ? 4.8 : 5.8)));
    const double minCrest = noisyBroadband
        ? 0.25
        : ((inputProfile == InputProfile::pickup) ? 0.145 : (wasAnyActive ? 0.135 : 0.165));
    const double minCleanRms = (inputProfile == InputProfile::mic && !wasAnyActive)
        ? (baseGate * 0.92)
        : (baseGate * 0.35);
    (void)responseMode;
    if (frame.maxSnr < minMaxSnr || frame.strongest < refRms * minCrest || frame.spectralRms < minCleanRms) {
        // Let established chord strings ride out brief beating dips via missGrace_ instead of hard-wiping all 6 bars
        if (prevActiveCount >= 2 && frame.spectralRms >= baseGate * 0.28) {
            for (std::size_t i = 0; i < count_; ++i) {
                if (missGrace_[i] > 0 && smoothHz_[i] > 0.0) {
                    --missGrace_[i];
                    result.strings[i] = tracked(smoothHz_[i], targets_[i]);
                } else {
                    hits_[i] = 0;
                    lastHz_[i] = 0.0;
                    stage1Hz_[i] = 0.0;
                    smoothHz_[i] = 0.0;
                    polyKalman_[i].reset();
                }
            }
            return;
        }
        lostSignal();
        return;
    }

    std::array<Voice, maxPolyStrings> voices{};
    std::size_t found = 0;
    std::array<bool, maxPolyStrings> reproduced{};
    std::array<unsigned, maxPolyStrings> slotReqHits{};
    slotReqHits.fill(2u);

    for (std::size_t i = 0; i < count_;) {
        const auto slot = order_[i];
        const auto begin = i++;
        while (i < count_ && std::abs(cents(targets_[order_[i]], targets_[slot])) < 0.001) ++i;
        const double target = targets_[slot];
        const bool isBassStr = (target < 135.0);  // Covers 6E2 (82.4 Hz), 5A2 (110 Hz), and all Bass strings!
        const bool alreadyLit = (hits_[slot] >= 2 && smoothHz_[slot] > 0.0);

        // Schmitt-trigger hysteresis: firmer entry floor blocks idle 5A room ghosts,
        // gentler hold floor keeps active strings alive through dual-polarization chord beating!
        const double baseRelFloor = isBassStr
            ? ((inputProfile == InputProfile::pickup) ? 0.0065 : (alreadyLit ? 0.0068 : 0.0115))
            : ((inputProfile == InputProfile::pickup) ? 0.0190 : (alreadyLit ? 0.0165 : 0.0240));
        const double absMinFloor = (inputProfile == InputProfile::mic && !alreadyLit)
            ? std::max(0.000025, baseGate * 0.16)
            : 0.000010;
        const double floor = std::max(frame.strongest * baseRelFloor, absMinFloor);

        const Fit fit = targetFit(target, frame);
        const Partials residual = subtractShared(fit, frame, voices, found);
        const double root = residual[0];
        const double snr1 = fit.peaks[0] ? fit.peaks[0]->snr : 0.0;
        double snrEven = std::max(fit.peaks[1] ? fit.peaks[1]->snr : 0.0,
                                  fit.peaks[3] ? fit.peaks[3]->snr : 0.0);
        double snrOdd = std::max(fit.peaks[2] ? fit.peaks[2]->snr : 0.0,
                                 fit.peaks[4] ? fit.peaks[4]->snr : 0.0);
        double resEven = std::max(residual[1], residual[3]);
        double resOdd = std::max(residual[2], residual[4]);
        if (isBassStr) {
            snrEven = std::max(snrEven, fit.peaks[5] ? fit.peaks[5]->snr : 0.0);
            snrOdd  = std::max(snrOdd,  fit.peaks[6] ? fit.peaks[6]->snr : 0.0);
            resEven = std::max(resEven, residual[5]);
            resOdd  = std::max(resOdd,  residual[6]);
        }

        // Phase-advance coherence check (with sustain hysteresis for already-lit chord strings)
        double cohWeightedSum = 0.0;
        double cohWeightTot = 0.0;
        double bestPartialCoh = 0.0;
        const double minCohSnr = alreadyLit ? 1.95 : 2.15;
        for (std::size_t hIdx = 0; hIdx < (isBassStr ? 7u : 5u); ++hIdx) {
            const auto* pk = fit.peaks[hIdx];
            if (pk && pk->snr >= minCohSnr && residual[hIdx] > floor * (alreadyLit ? 0.42 : 0.55)) {
                const double w = pk->snr / std::sqrt(static_cast<double>(hIdx + 1));
                cohWeightedSum += pk->coherence * w;
                cohWeightTot += w;
                bestPartialCoh = std::max(bestPartialCoh, pk->coherence);
            }
        }
        const double meanCoh = (cohWeightTot > 0.0) ? (cohWeightedSum / cohWeightTot) : 0.0;
        const double reqBestCoh = alreadyLit ? 0.40 : 0.48;
        const double reqMeanCoh = alreadyLit ? 0.36 : 0.44;
        if (bestPartialCoh < reqBestCoh || meanCoh < reqMeanCoh) continue;

        // Multi-Harmonic Subspace vs. Inter-Harmonic Continuum GLRT:
        const std::size_t maxSubHarm = isBassStr ? 7u : 5u;
        double llrUpper = 0.0;
        unsigned sharpUpperCnt = 0;
        for (std::size_t hIdx = 1; hIdx < maxSubHarm; ++hIdx) {
            const auto* pk = fit.peaks[hIdx];
            const double resA = residual[hIdx];
            if (!pk || resA <= 1e-9 || pk->snr < (alreadyLit ? 1.85 : 2.05)) continue;
            const double centerHz = target * static_cast<double>(hIdx + 1);
            const double contFloor = std::max({1e-8, floor * 0.42, frame.continuumAroundHz(centerHz, target * 0.42)});
            const double powerRatio = (resA * resA) / (contFloor * contFloor);
            if (powerRatio <= 1.2) continue;
            const double qW = std::clamp(0.25 + 0.75 * pk->sharpness, 0.20, 1.0);
            const double cW = std::clamp(0.20 + 0.80 * pk->coherence, 0.20, 1.0);
            const double hW = 1.0 / std::pow(static_cast<double>(hIdx + 1), 0.35);
            llrUpper += hW * qW * cW * std::log(1.0 + powerRatio);
            if (pk->sharpness >= 0.46 && pk->coherence >= 0.46 && pk->snr >= (alreadyLit ? 2.15 : 2.38)) {
                ++sharpUpperCnt;
            }
        }
        if (inputProfile == InputProfile::mic && isBassStr) {
            const double pk0Sharp = fit.peaks[0] ? fit.peaks[0]->sharpness : 0.0;
            if (!alreadyLit) {
                const bool singleModeCavity = (sharpUpperCnt == 0 || llrUpper < 1.10) &&
                                              !(snr1 >= 18.0 && pk0Sharp >= 0.80 && bestPartialCoh >= 0.86);
                if (singleModeCavity) continue;
            } else if (sharpUpperCnt == 0 && llrUpper < 0.45) {
                if (pk0Sharp < 0.62 || snr1 < 6.5 || root < baseGate * 1.35) {
                    continue;
                }
            }
        }

        const bool noisySingleLine = (frame.bgNoiseRatio >= 0.30 &&
                                      ((std::max(snrEven, snrOdd) < 2.85 && snr1 < 16.0) ||
                                       (std::min(snrEven, snrOdd) < 2.15 && snr1 < 9.5)));
        const double reqSnr1 = alreadyLit ? 2.05 : 2.35;
        const bool validRoot = !noisySingleLine && (root >= floor) &&
                               (snr1 >= reqSnr1 || (snr1 >= (alreadyLit ? 1.72 : 1.90) && std::max(snrEven, snrOdd) >= (alreadyLit ? 2.20 : 2.50)));
        const double missMul = alreadyLit ? (isBassStr ? 0.78 : 0.92) : (isBassStr ? 0.95 : 1.18);
        const double missSnr = alreadyLit ? (isBassStr ? 1.90 : 2.02) : (isBassStr ? 2.08 : 2.25);
        const bool missingRoot = (resEven > floor * missMul && snrEven >= missSnr) &&
                                 (resOdd  > floor * missMul && snrOdd  >= missSnr);
        if (!validRoot && !missingRoot) continue;

        const double hz = estimateHz(fit, &residual);
        if (std::abs(cents(hz, target)) > 82.0) continue;
        if (i - begin == 1 && alreadyLit &&
            frame.bgNoiseRatio >= 0.26 && std::abs(cents(hz, smoothHz_[slot])) > 10.5) {
            continue;
        }
        if (begin > 0 && hz <= std::sqrt(target * targets_[order_[begin - 1]])) continue;
        if (i < count_ && hz > std::sqrt(target * targets_[order_[i]])) continue;

        bool maskedByLowerHarmonic = false;
        for (std::size_t v = 0; v < found; ++v) {
            // Keep strict harmonic masking when only 1-2 strings are plucked (so plucking 6E2 alone never lights 2B3/1E4!),
            // but once an upper string is already actively lit inside a >=4-string strummed chord, allow it to sustain
            // as long as its own independent upper partials (2f/3f) remain above floor!
            const bool inActiveChord = (alreadyLit && prevActiveCount >= 4);
            if (!inActiveChord && voices[v].coherence <= 0.80) continue;
            const double ratio = std::round(hz / voices[v].hz);
            if (ratio >= 2 && std::abs(cents(hz, voices[v].hz * ratio)) < 20.0) {
                const bool extraEvidence = inActiveChord
                    ? ((root > floor * 0.95 || residual[1] > floor * 1.10) &&
                       (residual[1] > floor * 0.95 || residual[2] > floor * 0.85))
                    : (root > frame.strongest * 0.12 &&
                       residual[1] > frame.strongest * 0.075 &&
                       residual[2] > frame.strongest * 0.065);
                if (!extraEvidence) {
                    maskedByLowerHarmonic = true;
                    break;
                }
            }
        }
        if (maskedByLowerHarmonic) continue;

        const double voiceCoh = std::max({coverage(hz, frame), coverage(fit.hz, frame), coverage(target, frame)});
        if (frame.bgNoiseRatio >= 0.34 && std::max(snrEven, snrOdd) < 2.45 && snr1 < 7.5) continue;
        if (frame.bgNoiseRatio >= 0.40 && voiceCoh < 0.13 && snr1 < 5.5) continue;

        const double lastVoiceMeanCoh = meanCoh;
        voices[found++] = {slot, fit, hz, voiceCoh, std::max({root, residual[1] * 0.9, isBassStr ? residual[2] * 0.85 : 0.0})};
        const unsigned reqHits = ((frame.bgNoiseRatio >= 0.40 && voiceCoh < 0.24) || (!wasAnyActive && lastVoiceMeanCoh < 0.60))
            ? 3u
            : 2u;
        for (std::size_t j = begin; j < i; ++j) {
            const std::size_t index = order_[j];
            reproduced[index] = true;
            slotReqHits[index] = reqHits;
            lastHz_[index] = hz;
        }
    }

    // If transitioning from complete idle (!wasAnyActive) with ONLY 1 isolated string detected on MIC,
    // require 3 consecutive hits (~71 ms) to prevent momentary single-string room/body resonance ghosts,
    // while multi-string strums (found >= 2) light up immediately at 2 hits!
    if (!wasAnyActive && found == 1 && inputProfile == InputProfile::mic) {
        slotReqHits[voices[0].slot] = std::max(slotReqHits[voices[0].slot], 3u);
    }

    const double polyFcMin = (inputProfile == InputProfile::pickup) ? 0.34 : 0.20;

    for (std::size_t v = 0; v < found; ++v) {
        const std::size_t slot = voices[v].slot;
        const double hz = voices[v].hz;
        const double voiceAmp = std::max(1e-7, voices[v].root);
        const double snr1 = voices[v].fit.peaks[0] ? voices[v].fit.peaks[0]->snr : 2.5;
        const double voiceQual = std::clamp(0.35 * voices[v].coherence + 0.65 * std::clamp((snr1 - 1.8) / 8.0, 0.15, 1.0), 0.15, 1.0);
        const bool isBassStr = (targets_[slot] < 122.0);
        const unsigned reqHits = slotReqHits[slot];

        std::size_t dupCnt = 0;
        for (std::size_t k = 0; k < count_; ++k) {
            if (std::abs(cents(targets_[k], targets_[slot])) < 0.001) ++dupCnt;
        }
        for (std::size_t k = 0; k < count_; ++k) {
            if (std::abs(cents(targets_[k], targets_[slot])) >= 0.001) continue;
            if (hits_[k] < 8) ++hits_[k];
            missGrace_[k] = (hits_[k] >= 3)
                ? (isBassStr ? 7u : 6u)
                : ((hits_[k] >= reqHits) ? (isBassStr ? 4u : 3u) : 0u);
            const double rawLaneCents = cents(hz, targets_[k]);
            if (smoothHz_[k] <= 0.0 || !polyKalman_[k].initialized) {
                polyKalman_[k].seed(rawLaneCents, voiceAmp, 2.2);
                stage1Hz_[k] = hz;
                smoothHz_[k] = hz;
            } else {
                const double filtCents = polyKalman_[k].step(rawLaneCents, voiceAmp, voiceQual, 0.0238,
                                                             inputProfile, polyFcMin, 0.12);
                smoothHz_[k] = targets_[k] * std::exp2(filtCents / 1200.0);
                stage1Hz_[k] = smoothHz_[k];
            }
            if (hits_[k] < reqHits) continue;
            if (dupCnt == 1) result.strings[k] = tracked(smoothHz_[k], targets_[k]);
            else result.strings[k].detection = Detection::ambiguous;
        }
    }

    if (!wasAnyActive && found == 1 && frame.bgNoiseRatio >= 0.30 && voices[0].coherence < 0.18) {
        const std::size_t sIdx = voices[0].slot;
        if (hits_[sIdx] < 3) {
            result.strings[sIdx] = {Detection::missing, targets_[sIdx], 0.0, 0.0};
        }
    }

    for (std::size_t i = 0; i < count_; ++i) {
        if (!reproduced[i]) {
            if (missGrace_[i] > 0 && smoothHz_[i] > 0.0) {
                --missGrace_[i];
                result.strings[i] = tracked(smoothHz_[i], targets_[i]);
            } else {
                hits_[i] = 0;
                lastHz_[i] = 0.0;
                stage1Hz_[i] = 0.0;
                smoothHz_[i] = 0.0;
                polyKalman_[i].reset();
            }
        }
    }
    if (found == 1) learn(voices.front(), frame.strongest);
}

void StringTracker::configureTargets(const Config& config, bool preserveUnchanged) {
    const std::size_t nextCount = (config.mode == Mode::poly)
        ? std::min(config.stringCount, maxPolyStrings)
        : 0;
    std::array<unsigned, maxPolyStrings> nextHits{};
    std::array<unsigned, maxPolyStrings> nextMissGrace{};
    std::array<double, maxPolyStrings> nextLastHz{};
    std::array<double, maxPolyStrings> nextStage1Hz{};
    std::array<double, maxPolyStrings> nextSmoothHz{};
    std::array<KalmanOneEuroTracker, maxPolyStrings> nextKalman{};
    std::array<Profile, maxPolyStrings> nextProfiles{};

    if (preserveUnchanged && nextCount == count_) {
        for (std::size_t i = 0; i < nextCount; ++i) {
            if (targets_[i] > 0.0 && config.targetsHz[i] > 0.0 &&
                std::abs(cents(config.targetsHz[i], targets_[i])) < 0.05) {
                nextHits[i] = hits_[i];
                nextMissGrace[i] = missGrace_[i];
                nextLastHz[i] = lastHz_[i];
                nextStage1Hz[i] = stage1Hz_[i];
                nextSmoothHz[i] = smoothHz_[i];
                nextKalman[i] = polyKalman_[i];
                nextProfiles[i] = profiles_[i];
            }
        }
    }

    count_ = nextCount;
    targets_.fill(0.0);
    for (std::size_t i = 0; i < count_; ++i) {
        targets_[i] = config.targetsHz[i];
        order_[i] = i;
    }
    std::stable_sort(order_.begin(), order_.begin() + count_,
        [&](std::size_t a, std::size_t b) { return targets_[a] < targets_[b]; });
    hits_ = nextHits;
    missGrace_ = nextMissGrace;
    lastHz_ = nextLastHz;
    stage1Hz_ = nextStage1Hz;
    smoothHz_ = nextSmoothHz;
    polyKalman_ = nextKalman;
    profiles_ = nextProfiles;
}

Partials StringTracker::subtractShared(const Fit& fit, const PeakFrame& frame,
                        const std::array<Voice, maxPolyStrings>& voices, std::size_t count) const {
    Partials residual{};
    for (std::size_t i = 0; i < fit.peaks.size(); ++i) {
        const auto* peak = fit.peaks[i];
        if (!peak) continue;
        double sharedPower = 0.0;
        for (std::size_t j = 0; j < count; ++j) {
            const auto& voice = voices[j];
            const double ratio = peak->hz / voice.hz;
            if (ratio < 1.5 || ratio >= 32.5) continue;
            const int harmonic = static_cast<int>(std::lround(ratio));
            const double tolerance = std::max(frame.bin * 1.18,
                peak->hz * (0.0035 + 0.0002 * harmonic));
            if (std::abs(peak->hz - voice.hz * harmonic) < tolerance) {
                const double estimate = expectedPartial(voice, profiles_[voice.slot], harmonic);
                sharedPower += estimate * estimate;
            }
        }
        residual[i] = std::max(0.0, peak->amplitude - std::sqrt(sharedPower));
    }
    return residual;
}

void StringTracker::learn(const Voice& voice, double strongest) {
    const auto* fundamental = voice.fit.peaks[0];
    if (voice.coherence <= 0.975 || !fundamental || fundamental->amplitude <= strongest * 0.17) return;
    auto& profile = profiles_[voice.slot];
    for (std::size_t i = 0; i < profile.ratios.size(); ++i) {
        const auto* peak = voice.fit.peaks[i];
        const double ratio = peak ? peak->amplitude / fundamental->amplitude : 0.0;
        profile.ratios[i] = profile.learned ? 0.90 * profile.ratios[i] + 0.10 * ratio : ratio;
    }
    profile.learned = true;
}

}  // namespace model110::detail
