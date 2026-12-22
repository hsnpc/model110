#include "mono/lock_in.hpp"

namespace model110::detail {

void LockInStrobeBank::reset() noexcept {
    oscPhase_.fill(0.0);
    targetOscPhase_.fill(0.0);
    ncoF0_ = 0.0;
    displayTargetF0_ = 0.0;
    lastProcessedEnd_ = 0;
    sampleCounter_ = 0;
    samplesOnTarget_ = 0;
    combLen_ = 64;
    subCounter_ = 0;
    sumF0_ = 0.0;
    surgeDetected_ = false;
    pegSlewStrength_ = 0.0;
    coDirSign_ = 0;
    coDirHops_ = 0;
    shortHoldHops_ = 0;
    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        sumRe_[m] = sumIm_[m] = 0.0;
        w1Re_[m] = w1Im_[m] = w2Re_[m] = w2Im_[m] = 0.0;
        f1Nco_[m] = f2Nco_[m] = 0.0;
        effNcoPhaseAcc_[m] = 0.0;
        prevPsi_[m] = 0.0;
        unwrappedPsi_[m] = 0.0;
        hasPrevPsi_[m] = false;
        effNco1PhaseAcc_[m] = 0.0;
        prevPsi1_[m] = 0.0;
        unwrappedPsi1_[m] = 0.0;
        regHead_[m] = 0;
        regCount_[m] = 0;
        instHz_[m] = trackHz_[m] = prevTrackHz_[m] = 0.0;
        histShortHz_[m].fill(0.0);
        phaseResid_[m] = 1.0;
        coh_[m] = cnr_[m] = confidence_[m] = 0.0;
        mag_[m] = cleanMag_[m] = spurRatio_[m] = crestMag_[m] = slewCrestMag_[m] = peakTrackMag_[m] = minDecayMag_[m] = 0.0;
        cents_[m] = 0.0;
        strobePhase_[m] = 0.0;
    }
}

bool LockInStrobeBank::isActive() const noexcept {
    return ncoF0_ > 0.0 && samplesOnTarget_ >= combLen_;
}

bool LockInStrobeBank::isNearFundamental(double f0, double tolCents) const noexcept {
    return ncoF0_ > 0.0 && f0 > 0.0 && std::abs(cents(f0, ncoF0_)) <= tolCents;
}

double LockInStrobeBank::maxConfidence() const noexcept {
    double bestCore = 0.0;
    const std::size_t coreLim = std::min<std::size_t>(5, kTrackHarmonics);
    for (std::size_t m = 0; m < coreLim; ++m) {
        bestCore = std::max(bestCore, confidence_[m]);
    }
    if (ncoF0_ >= 55.0 && bestCore < 0.36) {
        return bestCore;
    }
    double best = bestCore;
    for (std::size_t m = coreLim; m < kTrackHarmonics; ++m) {
        best = std::max(best, confidence_[m]);
    }
    return best;
}

double LockInStrobeBank::compositeCarrierRms() const noexcept {
    double sumSq = 0.0;
    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        if (confidence_[m] >= 0.25) {
            sumSq += 0.5 * cleanMag_[m] * cleanMag_[m];
        }
    }
    return std::sqrt(sumSq);
}

double LockInStrobeBank::trackCentsRelativeTo(std::size_t idx, double refTargetF0) const noexcept {
    if (idx >= kTrackHarmonics || trackHz_[idx] <= 0.0 || refTargetF0 <= 0.0) return 0.0;
    return cents(trackHz_[idx], refTargetF0 * static_cast<double>(idx + 1));
}

bool LockInStrobeBank::trackAtCrest(std::size_t idx) const noexcept {
    return idx < kTrackHarmonics && crestMag_[idx] > 1e-9 && mag_[idx] >= crestMag_[idx] * 0.78;
}

bool LockInStrobeBank::trackOnSlewCrest(std::size_t idx) const noexcept {
    return idx < kTrackHarmonics && slewCrestMag_[idx] > 1e-9 &&
           mag_[idx] >= slewCrestMag_[idx] * 0.62 &&
           phaseResid_[idx] < 0.14 && spurRatio_[idx] < 0.16;
}

void LockInStrobeBank::setDisplayTarget(double refTargetF0) noexcept {
    if (refTargetF0 > 0.0 && refTargetF0 != displayTargetF0_) {
        displayTargetF0_ = refTargetF0;
    }
    if (displayTargetF0_ > 0.0) {
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (trackHz_[m] > 0.0) {
                cents_[m] = cents(trackHz_[m], displayTargetF0_ * static_cast<double>(m + 1));
            }
        }
    }
}

void LockInStrobeBank::stepHop(double seedOrGuideF0,
             double displayTargetF0,
             const std::array<float, ringSize>& ring,
             std::uint64_t end,
             std::size_t hop,
             double rate,
             InputProfile profile,
             double baseGate,
             const PeakFrame* peaks,
             double alphaB,
             bool forceReseed) noexcept {
    isMic_ = (profile == InputProfile::mic);
    const double initF0 = (seedOrGuideF0 > 0.0) ? seedOrGuideF0 : displayTargetF0;
    if ((ncoF0_ <= 0.0 && initF0 <= 0.0) || rate <= 1000.0 || end == 0) return;

    const bool needReseed = forceReseed || (ncoF0_ <= 0.0) ||
                            (seedOrGuideF0 > 0.0 && std::abs(cents(seedOrGuideF0, ncoF0_)) > 96.0);
    std::uint64_t startSample = (end > hop) ? (end - hop) : 0;

    if (needReseed) {
        ncoF0_ = (displayTargetF0 > 0.0 && initF0 >= 55.0 && std::abs(cents(initF0, displayTargetF0)) <= 24.0)
            ? displayTargetF0
            : initF0;
        displayTargetF0_ = (displayTargetF0 > 0.0) ? displayTargetF0 : initF0;
        combLen_ = static_cast<std::size_t>(std::clamp<long>(std::lround(rate / ncoF0_), 6, static_cast<long>(kMaxComb - 2)));
        sampleCounter_ = 0;
        samplesOnTarget_ = 0;
        subCounter_ = 0;
        combRingF0_.fill(0.0f);
        sumF0_ = 0.0;
        surgeDetected_ = false;
        pegSlewStrength_ = 0.0;
        coDirSign_ = 0;
        coDirHops_ = 0;
        shortHoldHops_ = 0;
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            const double fm = ncoF0_ * static_cast<double>(m + 1);
            combRingRe_[m].fill(0.0f);
            combRingIm_[m].fill(0.0f);
            sumRe_[m] = sumIm_[m] = 0.0;
            w1Re_[m] = w1Im_[m] = w2Re_[m] = w2Im_[m] = 0.0;
            f1Nco_[m] = f2Nco_[m] = fm;
            effNcoPhaseAcc_[m] = 0.0;
            prevPsi_[m] = 0.0;
            unwrappedPsi_[m] = 0.0;
            hasPrevPsi_[m] = false;
            effNco1PhaseAcc_[m] = 0.0;
            prevPsi1_[m] = 0.0;
            unwrappedPsi1_[m] = 0.0;
            regHead_[m] = 0;
            regCount_[m] = 0;
            instHz_[m] = trackHz_[m] = prevTrackHz_[m] = fm;
            histShortHz_[m].fill(fm);
            phaseResid_[m] = 1.0;
            coh_[m] = cnr_[m] = confidence_[m] = 0.0;
            mag_[m] = cleanMag_[m] = spurRatio_[m] = crestMag_[m] = slewCrestMag_[m] = peakTrackMag_[m] = minDecayMag_[m] = 0.0;
            cents_[m] = 0.0;
            strobePhase_[m] = 0.0;
        }
        const std::uint64_t preWarm = std::min<std::uint64_t>(end, std::max<std::size_t>(hop, std::min<std::size_t>(2208, combLen_ * 3)));
        startSample = end - preWarm;
    } else {
        if (displayTargetF0 > 0.0 && displayTargetF0 != displayTargetF0_) {
            displayTargetF0_ = displayTargetF0;
        }
        if (lastProcessedEnd_ == end) {
            setDisplayTarget(displayTargetF0_);
            return;
        }
        if (lastProcessedEnd_ > 0 && end > lastProcessedEnd_ && (end - lastProcessedEnd_) <= hop * 4) {
            startSample = lastProcessedEnd_;
        }
        // Smoothly resize 1-period comb null filter without resetting IQ lowpass or unwrapped phase history!
        const std::size_t desiredComb = static_cast<std::size_t>(
            std::clamp<long>(std::lround(rate / ncoF0_), 6, static_cast<long>(kMaxComb - 2)));
        if (desiredComb != combLen_ && sampleCounter_ >= desiredComb) {
            sumF0_ = 0.0;
            for (std::size_t k = 1; k <= desiredComb; ++k) {
                sumF0_ += static_cast<double>(combRingF0_[(sampleCounter_ - k) & kCombMask]);
            }
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                double sRe = 0.0, sIm = 0.0;
                for (std::size_t k = 1; k <= desiredComb; ++k) {
                    const std::size_t idx = (sampleCounter_ - k) & kCombMask;
                    sRe += static_cast<double>(combRingRe_[m][idx]);
                    sIm += static_cast<double>(combRingIm_[m][idx]);
                }
                sumRe_[m] = sRe;
                sumIm_[m] = sIm;
            }
            combLen_ = desiredComb;
        }
    }
    lastProcessedEnd_ = end;

    const double dtSub = static_cast<double>(kSubStep) / rate;
    const double invComb = 1.0 / static_cast<double>(combLen_);
    const double dispF0 = (displayTargetF0_ > 0.0) ? displayTargetF0_ : ncoF0_;

    std::array<double, kTrackHarmonics> phaseInc{};
    std::array<double, kTrackHarmonics> targetPhaseInc{};
    std::array<double, kTrackHarmonics> alphaIq{};
    std::array<double, kTrackHarmonics> bandFcHz{};
    std::array<bool, kTrackHarmonics> activeBand{};
    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        const double k = static_cast<double>(m + 1);
        const double fm = ncoF0_ * k;
        const double minPllHz = (profile == InputProfile::mic && ncoF0_ < 45.0) ? 54.0 : 14.0;
        const bool allowOrder = (m < 6) || (ncoF0_ > 0.0 && ncoF0_ < 68.0);
        activeBand[m] = allowOrder && (fm < rate * 0.45 && fm >= minPllHz);
        phaseInc[m] = tau * fm / rate;
        targetPhaseInc[m] = tau * (dispF0 * k) / rate;
        // Because ncoF0_ tracks the live carrier directly at 0 Hz baseband, we keep a tight, high-SNR IQ bandwidth!
        const double trackOffsetC = (trackHz_[m] > 0.0) ? std::abs(cents(trackHz_[m], fm)) : 0.0;
        const double maxSafeFc = (ncoF0_ < 68.0)
            ? std::min(16.0, ncoF0_ * 0.21)
            : std::min(42.0, ncoF0_ * 0.34);
        const double fcNarrow = std::clamp(0.022 * fm, std::min(3.4, ncoF0_ * 0.10), std::min(9.8, maxSafeFc));
        const double fcWide   = std::clamp(0.046 * fm, std::min(3.0, ncoF0_ * 0.09), maxSafeFc);
        // Smooth C^0 bandwidth interpolation (never toggles near the +-10c NCO deadzone -> zero IIR pole chatter!)
        const double lockBlend = (samplesOnTarget_ > combLen_ * 3)
            ? (std::clamp((coh_[m] - 0.52) / 0.20, 0.0, 1.0) * (1.0 - std::clamp((trackOffsetC - 14.5) / 18.0, 0.0, 1.0)))
            : 0.0;
        const double fcIq = fcWide + lockBlend * (fcNarrow - fcWide);
        bandFcHz[m] = fcIq;
        alphaIq[m] = 1.0 - std::exp(-tau * fcIq / rate);
    }

    // Precompute complex rotation phasors per harmonic track (re-anchored every 64 samples to <1e-15 drift)
    std::array<double, kTrackHarmonics> rotCos{};
    std::array<double, kTrackHarmonics> rotSin{};
    std::array<double, kTrackHarmonics> oscCos{};
    std::array<double, kTrackHarmonics> oscSin{};
    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        if (!activeBand[m]) continue;
        rotCos[m] = std::cos(phaseInc[m]);
        rotSin[m] = std::sin(phaseInc[m]);
        oscCos[m] = std::cos(oscPhase_[m]);
        oscSin[m] = std::sin(oscPhase_[m]);
    }
    if (end > startSample) {
        const double spanSamples = static_cast<double>(end - startSample);
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (!activeBand[m]) continue;
            targetOscPhase_[m] = std::fmod(targetOscPhase_[m] + targetPhaseInc[m] * spanSamples, tau);
            if (targetOscPhase_[m] < 0.0) targetOscPhase_[m] += tau;
        }
    }

    std::size_t reanchorTick = 0;
    for (std::uint64_t s = startSample; s < end; ++s) {
        const double x = static_cast<double>(ring[s & (ringSize - 1)]);
        const std::size_t writeIdx = static_cast<std::size_t>(sampleCounter_ & kCombMask);
        const std::size_t oldIdx = static_cast<std::size_t>((sampleCounter_ - combLen_) & kCombMask);

        const double oldF0 = static_cast<double>(combRingF0_[oldIdx]);
        combRingF0_[writeIdx] = static_cast<float>(ncoF0_);
        sumF0_ += ncoF0_ - oldF0;
        const double uF0 = (samplesOnTarget_ + 1 >= combLen_) ? (sumF0_ * invComb) : ncoF0_;

        const bool reanchorNow = ((++reanchorTick & 63u) == 0u);
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (!activeBand[m]) continue;
            oscPhase_[m] += phaseInc[m];
            if (oscPhase_[m] >= tau) oscPhase_[m] -= tau;

            double cVal = 0.0;
            double sVal = 0.0;
            if (reanchorNow) {
                cVal = std::cos(oscPhase_[m]);
                sVal = std::sin(oscPhase_[m]);
            } else {
                cVal = oscCos[m] * rotCos[m] - oscSin[m] * rotSin[m];
                sVal = oscSin[m] * rotCos[m] + oscCos[m] * rotSin[m];
            }
            oscCos[m] = cVal;
            oscSin[m] = sVal;

            const double zRe =  x * cVal;
            const double zIm = -x * sVal;

            const double oldRe = static_cast<double>(combRingRe_[m][oldIdx]);
            const double oldIm = static_cast<double>(combRingIm_[m][oldIdx]);
            combRingRe_[m][writeIdx] = static_cast<float>(zRe);
            combRingIm_[m][writeIdx] = static_cast<float>(zIm);
            sumRe_[m] += zRe - oldRe;
            sumIm_[m] += zIm - oldIm;

            const double uRe = sumRe_[m] * invComb;
            const double uIm = sumIm_[m] * invComb;
            w1Re_[m] += alphaIq[m] * (uRe - w1Re_[m]);
            w1Im_[m] += alphaIq[m] * (uIm - w1Im_[m]);
            w2Re_[m] += alphaIq[m] * (w1Re_[m] - w2Re_[m]);
            w2Im_[m] += alphaIq[m] * (w1Im_[m] - w2Im_[m]);

            // Identical cascade on NCO frequency cancels NCO slewing group delay identically!
            const double uFm = uF0 * static_cast<double>(m + 1);
            f1Nco_[m] += alphaIq[m] * (uFm - f1Nco_[m]);
            f2Nco_[m] += alphaIq[m] * (f1Nco_[m] - f2Nco_[m]);
        }
        ++sampleCounter_;
        ++samplesOnTarget_;

        if (++subCounter_ >= kSubStep) {
            subCounter_ = 0;
            if (samplesOnTarget_ < combLen_) continue;
            for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
                if (!activeBand[m]) {
                    confidence_[m] = 0.0;
                    continue;
                }
                effNcoPhaseAcc_[m] += tau * f2Nco_[m] * dtSub;
                const double mag = 2.0 * std::hypot(w2Re_[m], w2Im_[m]);
                mag_[m] = (mag_[m] <= 0.0) ? mag : (0.80 * mag_[m] + 0.20 * mag);
                crestMag_[m] = (mag_[m] >= crestMag_[m]) ? mag_[m] : (crestMag_[m] * 0.99886);
                // 0.26s short-horizon crest follows fast natural decay (up to ~35 dB/s) while catching sharp V-shaped beat troughs
                const double slewDecay = std::exp(-dtSub / 0.26);
                slewCrestMag_[m] = (mag_[m] >= slewCrestMag_[m]) ? mag_[m] : (slewCrestMag_[m] * slewDecay);
                if (mag_[m] >= peakTrackMag_[m]) {
                    peakTrackMag_[m] = mag_[m];
                    minDecayMag_[m] = mag_[m];
                } else {
                    minDecayMag_[m] = (minDecayMag_[m] > 0.0) ? std::min(minDecayMag_[m], mag_[m]) : mag_[m];
                }

                effNco1PhaseAcc_[m] += tau * f1Nco_[m] * dtSub;
                const double mag1 = 2.0 * std::hypot(w1Re_[m], w1Im_[m]);
                const double psi1 = std::atan2(w1Im_[m], w1Re_[m]);
                const double psi = std::atan2(w2Im_[m], w2Re_[m]);
                if (!hasPrevPsi_[m]) {
                    prevPsi_[m] = psi;
                    unwrappedPsi_[m] = psi;
                    prevPsi1_[m] = psi1;
                    unwrappedPsi1_[m] = psi1;
                    hasPrevPsi_[m] = true;
                    instHz_[m] = f2Nco_[m];
                } else {
                    const double dPsi = std::remainder(psi - prevPsi_[m], tau);
                    prevPsi_[m] = psi;
                    unwrappedPsi_[m] += dPsi;
                    const double dPsi1 = std::remainder(psi1 - prevPsi1_[m], tau);
                    prevPsi1_[m] = psi1;
                    unwrappedPsi1_[m] += dPsi1;
                    const double instF = f2Nco_[m] + (dPsi / dtSub) / tau;
                    instHz_[m] = 0.84 * instHz_[m] + 0.16 * instF;
                }
                const std::size_t slot = regHead_[m];
                psiRing_[m][slot] = effNcoPhaseAcc_[m] + unwrappedPsi_[m];
                weightRing_[m][slot] = std::max(1e-14, mag * mag);
                psi1Ring_[m][slot] = effNco1PhaseAcc_[m] + unwrappedPsi1_[m];
                weight1Ring_[m][slot] = std::max(1e-14, mag1 * mag1);
                regHead_[m] = (slot + 1) % kRegCap;
                if (regCount_[m] < kRegCap) ++regCount_[m];

                // The reference has advanced to the exclusive hop end. The IQ
                // measurement belongs to sample s, after one oscillator step.
                // Evaluate both at s+1 even if the hop is not a multiple of kSubStep.
                const double remaining = static_cast<double>(end - (s + 1));
                const double reference = targetOscPhase_[m] - remaining * targetPhaseInc[m];
                const double totalMod = std::remainder(oscPhase_[m] + psi, tau);
                strobePhase_[m] = std::remainder(totalMod - reference, tau);
            }
        }
    }

    // Fit |Z|^2-weighted unwrapped-phase linear regression (Tretter 1985 / Kay 1989 CRLB O(1/L^3) variance!)
    surgeDetected_ = false;
    double domMag = 0.0;
    bool domSurged = false;
    const double pllGateRef = isMic_ ? std::min(baseGate, 0.000505) : baseGate;
    std::array<double, kTrackHarmonics> fullHzArr{};
    std::array<double, kTrackHarmonics> shortHzArr{};
    std::array<double, kTrackHarmonics> fast1HzArr{};
    std::array<double, kTrackHarmonics> residFullArr{};
    std::array<double, kTrackHarmonics> residShortArr{};
    std::array<double, kTrackHarmonics> residFast1Arr{};
    std::array<double, kTrackHarmonics> signedLeadArr{};
    std::array<double, kTrackHarmonics> span3ShortArr{};
    std::array<double, kTrackHarmonics> straight5Arr{};
    double maxCleanCarrier = 0.0;

    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        if (!activeBand[m] || regCount_[m] < 4) {
            confidence_[m] = 0.0;
            phaseResid_[m] = 1.0;
            continue;
        }
        const double k = static_cast<double>(m + 1);
        const double fmAnchor = ncoF0_ * k;
        const double omegaAnchor = tau * fmAnchor;

        double dOmegaFull = 0.0;
        double rmsResidFull = 1.0;
        const bool okFull = fitWeightedPhaseSlope(psiRing_[m], weightRing_[m], m, regCount_[m], dtSub, 0.978, omegaAnchor, dOmegaFull, rmsResidFull);

        double dOmegaShort = dOmegaFull;
        double rmsResidShort = rmsResidFull;
        const std::size_t shortLen = std::min<std::size_t>(regCount_[m], 14);
        if (regCount_[m] >= 16) {
            fitWeightedPhaseSlope(psiRing_[m], weightRing_[m], m, shortLen, dtSub, 0.952, omegaAnchor, dOmegaShort, rmsResidShort);
        }

        double dOmegaFast1 = dOmegaShort;
        double rmsResidFast1 = rmsResidShort;
        const std::size_t fast1Len = std::min<std::size_t>(regCount_[m], 12);
        if (regCount_[m] >= 16) {
            fitWeightedPhaseSlope(psi1Ring_[m], weight1Ring_[m], m, fast1Len, dtSub, 0.945, omegaAnchor, dOmegaFast1, rmsResidFast1);
        }

        const double fullHz = okFull ? (fmAnchor + dOmegaFull / tau) : instHz_[m];
        const double shortHz = (regCount_[m] >= 16) ? (fmAnchor + dOmegaShort / tau) : fullHz;
        const double fast1Hz = (regCount_[m] >= 16 && rmsResidFast1 < 0.28) ? (fmAnchor + dOmegaFast1 / tau) : shortHz;
        fullHzArr[m] = fullHz;
        shortHzArr[m] = shortHz;
        fast1HzArr[m] = fast1Hz;
        residFullArr[m] = rmsResidFull;
        residShortArr[m] = rmsResidShort;
        residFast1Arr[m] = rmsResidFast1;
        signedLeadArr[m] = (regCount_[m] >= 16)
            ? (1200.0 * (dOmegaShort - dOmegaFull) / (tau * std::max(1.0, fmAnchor) * 0.693147))
            : 0.0;

        for (std::size_t hk = 0; hk < 5; ++hk) histShortHz_[m][hk] = histShortHz_[m][hk + 1];
        histShortHz_[m][5] = shortHz;
        span3ShortArr[m] = (histShortHz_[m][3] > 0.0 && regCount_[m] >= 20)
            ? cents(shortHz, histShortHz_[m][3])
            : 0.0;
        if (histShortHz_[m][1] > 0.0 && regCount_[m] >= 24) {
            const double net4 = std::abs(cents(histShortHz_[m][5], histShortHz_[m][1]));
            double path4 = 1e-6;
            for (std::size_t hk = 1; hk < 5; ++hk) {
                path4 += std::abs(cents(histShortHz_[m][hk + 1], histShortHz_[m][hk]));
            }
            straight5Arr[m] = std::clamp(net4 / path4, 0.0, 1.0);
        } else {
            straight5Arr[m] = 0.0;
        }

        // Compute stationary full-window trackHz_[m] first so per-bin noise-floor lookup stays consistent before peg-slew promotion
        double baseChosenHz = fullHz;
        const bool baseHealthy = (mag_[m] >= crestMag_[m] * 0.68) && (mag_[m] >= baseGate * 0.14);
        if (regCount_[m] >= 16 && baseHealthy) {
            const double diffCents = std::abs(signedLeadArr[m]);
            if (diffCents > 1.35 && rmsResidShort <= rmsResidFull * 0.86 && rmsResidShort < 0.38) {
                const double slewBlend = std::clamp((diffCents - 1.35) / 3.2, 0.0, 1.0);
                baseChosenHz = (1.0 - slewBlend) * baseChosenHz + slewBlend * shortHz;
            }
        }
        trackHz_[m] = std::clamp(baseChosenHz, fmAnchor * 0.88, fmAnchor * 1.12);

        const double effResid = std::min(rmsResidFull, rmsResidShort * 1.12);
        phaseResid_[m] = effResid;
        const double linCoh = std::exp(-effResid * effResid * 1.40);
        coh_[m] = (coh_[m] <= 0.0) ? linCoh : (0.70 * coh_[m] + 0.30 * linCoh);

        const double localNoise = peaks ? peaks->rawFloorNearHz(trackHz_[m]) : (baseGate * 0.06);
        const double passbandHalfHz = std::max(4.4, bandFcHz[m] * 1.85);
        const double inBandFloor = peaks
            ? std::max(peaks->maxFloorInBand(fmAnchor - passbandHalfHz, fmAnchor + passbandHalfHz),
                       peaks->maxFloorInBand(trackHz_[m] - passbandHalfHz * 0.85, trackHz_[m] + passbandHalfHz * 0.85))
            : localNoise;
        const bool hasInBandSpur = (inBandFloor > localNoise * 1.88 && inBandFloor > baseGate * 0.030);
        const double spurSub = hasInBandSpur ? (inBandFloor * 1.62) : 0.0;
        cleanMag_[m] = std::max(0.0, mag_[m] - spurSub);
        spurRatio_[m] = hasInBandSpur ? (inBandFloor / std::max(1e-8, cleanMag_[m])) : 0.0;
        const double effNoiseRef = std::max(1e-8, hasInBandSpur ? std::max(localNoise, inBandFloor * 0.92) : localNoise);
        cnr_[m] = cleanMag_[m] / effNoiseRef;
        const double cnrGate = std::clamp((cnr_[m] - 1.75) / 1.85, 0.0, 1.0);
        const double absGate = std::clamp((cleanMag_[m] - pllGateRef * 0.060) / std::max(1e-7, pllGateRef * 0.18), 0.0, 1.0);
        const double cohConf = std::clamp((coh_[m] - 0.34) / 0.46, 0.0, 1.0);
        confidence_[m] = absGate * cnrGate * cohConf;
        if (confidence_[m] >= 0.38) {
            maxCleanCarrier = std::max(maxCleanCarrier, cleanMag_[m]);
        }
    }

    // Common-Mode Coherent Peg-Turn Detector across dominant surviving harmonics:
    // - Active after 0.45s initial attack settling
    // - Only dominant clean partials (cleanMag >= 0.18 * maxCleanCarrier) vote
    // - 5-hop straightness >= 0.72 excludes 5-7 Hz sinusoidal vocal vibrato & bidirectional jitter
    // - Opposite-sign partial motion vetoes polarization beats, NEVER vetoing same-sign partials!
    int posVoters = 0, negVoters = 0;
    int posOppose = 0, negOppose = 0;
    // A slow turn can stay below the two-hop coarse motion threshold.
    // Require three high-quality crests to move in the same direction
    // with almost identical slopes before using the short phase estimate.
    unsigned fineVotes = 0;
    double fineMin = 1e9, fineMax = -1e9;
    int survivingCleanCnt = 0;
    bool singleCarrierUltraClean = false;
    double minVoterSpan = 1e9, maxVoterSpan = -1e9, maxVoterLead = 0.0;
    if (samplesOnTarget_ >= static_cast<std::size_t>(rate * 0.48) && maxCleanCarrier > 1e-9) {
        const double minSpanReq = isMic_ ? 0.36 : 0.26;
        const double minLeadReq = isMic_ ? 0.16 : 0.12;
        for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
            if (!activeBand[m] || regCount_[m] < 24 || confidence_[m] < 0.40) continue;
            if (cleanMag_[m] < maxCleanCarrier * 0.18) continue;
            if (spurRatio_[m] >= 0.18 || residShortArr[m] >= 0.15) continue;
            ++survivingCleanCnt;
            if (mag_[m] < slewCrestMag_[m] * 0.58) continue;

            const double leadC = signedLeadArr[m];
            const double span2C = span3ShortArr[m];
            if (span2C > 0.22 || leadC > 0.22) ++posOppose;
            if (span2C < -0.22 || leadC < -0.22) ++negOppose;

            // Strict monotonic straightness >= 0.78 (no high-lead bypass!) blocks 5-7 Hz vocal vibrato 100%!
            if (straight5Arr[m] < 0.78) continue;

            const bool soloCrestOk = !isMic_ || (crestMag_[m] > 1e-9 && mag_[m] >= crestMag_[m] * 0.62);
            const bool soloQual = (soloCrestOk && confidence_[m] >= 0.72 && cnr_[m] >= 8.0 &&
                                   spurRatio_[m] < 0.08 && residShortArr[m] < 0.09 &&
                                   mag_[m] >= slewCrestMag_[m] * 0.72 && straight5Arr[m] >= 0.88 &&
                                   std::abs(span2C) >= (isMic_ ? 0.48 : 0.28));
            if (confidence_[m] >= 0.78 && cnr_[m] >= 8.0 &&
                straight5Arr[m] >= 0.96 && residShortArr[m] <= 0.045 &&
                mag_[m] >= slewCrestMag_[m] * 0.72 &&
                std::abs(span2C) >= 0.085 && std::abs(span2C) < minSpanReq &&
                span2C * leadC > 0.0 && std::abs(leadC) >= 0.045) {
                ++fineVotes;
                fineMin = std::min(fineMin, span2C);
                fineMax = std::max(fineMax, span2C);
            }
            if (span2C >= minSpanReq && leadC >= minLeadReq) {
                ++posVoters;
                if (soloQual) singleCarrierUltraClean = true;
                minVoterSpan = std::min(minVoterSpan, span2C);
                maxVoterSpan = std::max(maxVoterSpan, span2C);
                maxVoterLead = std::max(maxVoterLead, std::max(leadC, span2C * 0.90));
            } else if (span2C <= -minSpanReq && leadC <= -minLeadReq) {
                ++negVoters;
                if (soloQual) singleCarrierUltraClean = true;
                minVoterSpan = std::min(minVoterSpan, span2C);
                maxVoterSpan = std::max(maxVoterSpan, span2C);
                maxVoterLead = std::max(maxVoterLead, std::max(-leadC, -span2C * 0.90));
            }
        }
    }
    const double meanAbsSpan = 0.5 * std::abs(minVoterSpan + maxVoterSpan);
    const bool tightHarmonicAgreement = (maxVoterSpan >= minVoterSpan) &&
        ((maxVoterSpan - minVoterSpan) <= (0.65 + 0.42 * meanAbsSpan));
    const bool allowSingleTailVote = (survivingCleanCnt == 1 && singleCarrierUltraClean);
    const int reqVoters = allowSingleTailVote ? 1 : 2;
    const bool fineMotion = fineVotes >= 3 && fineMax - fineMin <= 0.065 &&
                            posVoters == 0 && negVoters == 0 &&
                            (fineMin > 0.0 ? negOppose == 0 : posOppose == 0);
    const int hopDir = fineMotion ? (fineMin > 0.0 ? 1 : -1)
                     : (!tightHarmonicAgreement) ? 0
                     : ((posVoters >= reqVoters && negOppose == 0) ? 1
                     : ((negVoters >= reqVoters && posOppose == 0) ? -1 : 0));
    if (hopDir != 0) {
        if (hopDir == coDirSign_) {
            if (coDirHops_ < 16) ++coDirHops_;
        } else {
            coDirSign_ = hopDir;
            coDirHops_ = 1;
        }
        const int maxVoters = std::max(posVoters, negVoters);
        const unsigned reqCoHops = allowSingleTailVote ? 3u : 2u;
        if (coDirHops_ >= reqCoHops || (maxVoters >= 3 && maxVoterLead >= 0.85)) {
            const double strength = std::clamp((maxVoterLead - 0.15) / 0.75, 0.82, 1.0);
            pegSlewStrength_ = std::max(pegSlewStrength_ * 0.82, strength);
            if (pegSlewStrength_ >= 0.65) {
                shortHoldHops_ = 7u;
            }
        }
    } else {
        coDirHops_ = 0;
        if (shortHoldHops_ > 0) --shortHoldHops_;
        pegSlewStrength_ *= 0.45;
        if (pegSlewStrength_ < 0.05) pegSlewStrength_ = 0.0;
    }

    // Upgrade trackHz_[m] to 35ms shortHz while verified pegSlewStrength_ >= 0.35 or post-turn 180ms flush is active!
    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        if (!activeBand[m] || regCount_[m] < 4) continue;
        const double k = static_cast<double>(m + 1);
        const double fmAnchor = ncoF0_ * k;
        const double shortOffC = std::abs(cents(shortHzArr[m], fmAnchor));
        const bool inNarrowLockZone = (shortOffC <= 22.0);
        const bool activeShortTrack = (pegSlewStrength_ >= 0.35) || (inNarrowLockZone && shortHoldHops_ > 0);
        if (activeShortTrack && regCount_[m] >= 16 &&
            mag_[m] >= slewCrestMag_[m] * 0.58 &&
            mag_[m] >= pllGateRef * 0.055 &&
            spurRatio_[m] < 0.24 && residShortArr[m] < 0.24) {
            const double diffCents = std::abs(signedLeadArr[m]);
            double slewBlend = 0.0;
            if (pegSlewStrength_ >= 0.35) {
                slewBlend = std::clamp(pegSlewStrength_ * std::clamp((diffCents - 0.18) / 1.05, 0.45, 1.0), 0.0, 1.0);
            }
            if (inNarrowLockZone && shortHoldHops_ > 0 && residShortArr[m] < 0.22) {
                const double holdBlend = 0.88 * (static_cast<double>(shortHoldHops_) / 7.0);
                slewBlend = std::max(slewBlend, holdBlend);
            }
            const double fast1DiffC = std::abs(cents(fast1HzArr[m], shortHzArr[m]));
            const double wFast1 = (inNarrowLockZone && residFast1Arr[m] < 0.18 && fast1DiffC <= 7.5)
                ? std::clamp((0.18 - residFast1Arr[m]) / 0.11, 0.0, 0.82)
                : 0.0;
            const double targetSlewHz = (1.0 - wFast1) * shortHzArr[m] + wFast1 * fast1HzArr[m];
            const double chosenHz = (1.0 - slewBlend) * trackHz_[m] + slewBlend * targetSlewHz;
            trackHz_[m] = std::clamp(chosenHz, fmAnchor * 0.88, fmAnchor * 1.12);
        }
        prevTrackHz_[m] = trackHz_[m];

        if (m >= 1 && confidence_[m] >= 0.40 && mag_[m] > domMag) {
            domMag = mag_[m];
            domSurged = (minDecayMag_[m] > 0.0 && peakTrackMag_[m] > minDecayMag_[m] * 1.40 &&
                         mag_[m] > minDecayMag_[m] * 1.85 + baseGate * 0.16);
        }
        cents_[m] = cents(trackHz_[m], dispF0 * k);
    }
    surgeDetected_ = domSurged;

    // Closed-loop NCO carrier update with +-10c crystal-reference deadzone (zero IIR pole chatter!)
    if (samplesOnTarget_ >= combLen_ * 4) {
        double pllF0 = 0.0, pllConf = 0.0;
        int activeCnt = 0;
        if (estimateFundamentalHz(alphaB, pllF0, pllConf, activeCnt) && pllConf >= 0.46) {
            const double rawErrC = cents(pllF0, ncoF0_);
            if (std::abs(rawErrC) > 18.0) {
                shortHoldHops_ = 0;
            }
            if (std::abs(rawErrC) > 10.0) {
                const double excessC = (rawErrC > 0.0) ? (rawErrC - 10.0) : (rawErrC + 10.0);
                const double stepC = std::clamp(excessC, -38.0, 38.0);
                const double gain = std::clamp(0.50 + 0.42 * pllConf, 0.50, 0.90);
                ncoF0_ *= std::exp2((gain * stepC) / 1200.0);
            }
        }
    }
}

bool LockInStrobeBank::estimateFundamentalHz(double alphaB,
                           double& outF0,
                           double& outConfidence,
                           int& outActiveTracks) const noexcept {
    if (!isActive()) {
        outConfidence = 0.0;
        outActiveTracks = 0;
        return false;
    }
    struct HarmEst {
        double dc;
        double w;
    };
    std::array<HarmEst, kTrackHarmonics> est{};
    std::size_t cnt = 0;
    double bestUpperConf = 0.0;
    for (std::size_t m = 1; m < kTrackHarmonics; ++m) {
        bestUpperConf = std::max(bestUpperConf, confidence_[m]);
    }
    if (ncoF0_ >= 55.0) {
        double bestCore = 0.0;
        const std::size_t coreLim = std::min<std::size_t>(5, kTrackHarmonics);
        for (std::size_t m = 0; m < coreLim; ++m) {
            bestCore = std::max(bestCore, confidence_[m]);
        }
        if (bestCore < 0.36) {
            outConfidence = 0.0;
            outActiveTracks = 0;
            return false;
        }
    }
    const bool loneSub102Mic1f = (isMic_ && ncoF0_ > 0.0 && ncoF0_ < 102.0 && bestUpperConf < 0.38);
    const bool isSub55Bass = (ncoF0_ > 0.0 && ncoF0_ < 55.0);
    const double orderDecayExp = isSub55Bass ? 0.45 : 0.75;
    double wSum = 0.0;
    double cSum = 0.0;
    double bestConf = 0.0;
    for (std::size_t m = 0; m < kTrackHarmonics; ++m) {
        const double conf = confidence_[m];
        if (conf < 0.38 || trackHz_[m] <= 0.0) continue;
        bestConf = std::max(bestConf, conf);
        const double k = static_cast<double>(m + 1);
        const double crestRatio = std::clamp(mag_[m] / std::max(1e-9, crestMag_[m]), 0.08, 1.0);
        const double antiNodeW = crestRatio * crestRatio * crestRatio * crestRatio;
        const double spurPurity = 1.0 / (1.0 + 6.5 * spurRatio_[m] * spurRatio_[m]);
        const double fm = trackHz_[m];
        const bool nearMainsHum = isSub55Bass &&
            (std::abs(fm - 50.0) < 2.3 || std::abs(fm - 60.0) < 2.3 ||
             std::abs(fm - 100.0) < 2.1 || std::abs(fm - 120.0) < 2.1);
        const double humGuard = (nearMainsHum && bestUpperConf >= 0.50) ? 0.12 : 1.0;
        const double phasePurity = isSub55Bass ? (1.0 / (1.0 + 14.0 * phaseResid_[m] * phaseResid_[m])) : 1.0;
        const double power = (isSub55Bass && isMic_) ? cleanMag_[m] : (cleanMag_[m] * cleanMag_[m]);
        const double w = humGuard * phasePurity * spurPurity * power *
                         antiNodeW * (conf * conf * conf) / std::pow(k, orderDecayExp);
        if (w <= 1e-18) continue;
        const double deStretchedF0 = (trackHz_[m] / k) * std::exp2((-alphaB * (k * k - 1.0)) / 1200.0);
        const double dc = cents(deStretchedF0, ncoF0_);
        if (std::abs(dc) > 85.0) continue;
        est[cnt++] = {dc, w};
        wSum += w;
        cSum += w * dc;
    }
    if (cnt == 0 || wSum <= 1e-18) {
        outConfidence = 0.0;
        outActiveTracks = 0;
        return false;
    }

    double meanC = cSum / wSum;
    if (isSub55Bass && cnt >= 3) {
        std::array<HarmEst, kTrackHarmonics> sorted = est;
        for (std::size_t i = 1; i < cnt; ++i) {
            const HarmEst key = sorted[i];
            std::size_t j = i;
            while (j > 0 && sorted[j - 1].dc > key.dc) {
                sorted[j] = sorted[j - 1];
                --j;
            }
            sorted[j] = key;
        }
        double accW = 0.0;
        for (std::size_t i = 0; i < cnt; ++i) {
            accW += sorted[i].w;
            if (accW >= wSum * 0.5) {
                meanC = sorted[i].dc;
                break;
            }
        }
    }
    if (cnt >= 2) {
        double rwSum = 0.0, rcSum = 0.0;
        const double huberRad = isSub55Bass ? 2.2 : 3.5;
        for (std::size_t i = 0; i < cnt; ++i) {
            const double d = std::abs(est[i].dc - meanC);
            const double huber = isSub55Bass
                ? (1.0 / (1.0 + (d / huberRad) * (d / huberRad)))
                : ((d <= huberRad) ? 1.0 : (huberRad / d));
            const double rw = est[i].w * huber;
            rwSum += rw;
            rcSum += rw * est[i].dc;
        }
        if (rwSum > 1e-18) meanC = rcSum / rwSum;
    }
    const bool verifiedSolo1f = (confidence_[0] >= 0.68 && cnr_[0] >= 7.0 &&
                                 spurRatio_[0] < 0.10 && phaseResid_[0] < 0.12 &&
                                 slewCrestMag_[0] > 1e-9 && mag_[0] >= slewCrestMag_[0] * 0.65 &&
                                 !surgeDetected_);
    if (loneSub102Mic1f && !verifiedSolo1f && pegSlewStrength_ < 0.35) {
        meanC = std::clamp(meanC, -2.2, 2.2);
    }
    outF0 = ncoF0_ * std::exp2(meanC / 1200.0);
    outConfidence = bestConf;
    outActiveTracks = static_cast<int>(cnt);
    return true;
}

bool LockInStrobeBank::blendedFundamentalCents(double refTargetF0,
                             double alphaB,
                             double& outCents,
                             double& outWeight) const noexcept {
    double estF0 = 0.0, bestConf = 0.0;
    int activeCnt = 0;
    if (refTargetF0 <= 0.0 || !estimateFundamentalHz(alphaB, estF0, bestConf, activeCnt)) {
        outWeight = 0.0;
        return false;
    }
    outCents = cents(estF0, refTargetF0);
    outWeight = std::clamp((bestConf - 0.36) / 0.38, 0.0, 0.94);
    return true;
}

bool LockInStrobeBank::fitWeightedPhaseSlope(const std::array<double, kRegCap>& pRing,
                           const std::array<double, kRegCap>& wRing,
                           std::size_t m,
                           std::size_t len,
                           double dtSub,
                           double decayGamma,
                           double omegaAnchor,
                           double& outDeltaOmega,
                           double& outRmsResidual) const noexcept {
    if (len < 4) return false;
    const std::size_t startIdx = (regHead_[m] + kRegCap - len) % kRegCap;
    const double psiRef = pRing[startIdx];

    double sw = 0.0, st = 0.0, sy = 0.0, stt = 0.0, sty = 0.0;
    double gammaPow = 1.0;
    for (std::size_t age = 0; age < len; ++age) {
        const std::size_t i = len - 1 - age;
        const std::size_t slot = (startIdx + i) % kRegCap;
        const double w = wRing[slot] * gammaPow;
        gammaPow *= decayGamma;
        const double t = static_cast<double>(i) * dtSub;
        const double y = (pRing[slot] - psiRef) - omegaAnchor * t;
        sw  += w;
        st  += w * t;
        sy  += w * y;
        stt += w * t * t;
        sty += w * t * y;
    }
    if (sw <= 1e-18) return false;
    const double meanT = st / sw;
    const double meanY = sy / sw;
    const double varT = stt / sw - meanT * meanT;
    if (varT <= 1e-12) return false;

    const double covTY = sty / sw - meanT * meanY;
    const double dOmega = covTY / varT;
    const double intercept = meanY - dOmega * meanT;

    double wErrSq = 0.0;
    gammaPow = 1.0;
    for (std::size_t age = 0; age < len; ++age) {
        const std::size_t i = len - 1 - age;
        const std::size_t slot = (startIdx + i) % kRegCap;
        const double w = wRing[slot] * gammaPow;
        gammaPow *= decayGamma;
        const double t = static_cast<double>(i) * dtSub;
        const double y = (pRing[slot] - psiRef) - omegaAnchor * t;
        const double err = y - (intercept + dOmega * t);
        wErrSq += w * err * err;
    }
    outDeltaOmega = dOmega;
    outRmsResidual = std::sqrt(std::max(0.0, wErrSq / sw));
    return true;
}

}  // namespace model110::detail
