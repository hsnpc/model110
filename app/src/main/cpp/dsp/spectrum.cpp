#include "dsp/spectrum.hpp"

namespace model110::detail {

Spectrum::Spectrum(std::size_t size)
    : size_(size), reverse_(size), window_(size), real_(size), imag_(size),
      cosine_(size / 2), sine_(size / 2), amplitude_(size / 2), cleanAmp_(size / 2),
      envAmp_(size / 2, 0.0), floorAmp_(size / 2, 0.0), prevCleanAmp_(size / 2, 0.0),
      prefixCleanAmp_(size / 2 + 1), prefixCleanPower_(size / 2 + 1), previousPhase_(size / 2),
      frozenBin_(size / 2, 0) {
    peaks_.reserve(size / 2);
    for (std::size_t i = 0; i < size; ++i) {
        reverse_[i] = (reverse_[i >> 1] >> 1) | ((i & 1) * size / 2);
        window_[i] = 0.5 - 0.5 * std::cos(tau * i / size);
    }
    for (std::size_t i = 0; i < size / 2; ++i) {
        cosine_[i] = std::cos(-tau * i / size);
        sine_[i] = std::sin(-tau * i / size);
    }
}

void Spectrum::reset() noexcept {
    previousEnd_ = 0;
    floorSeeded_ = false;
    ambientCalibrated_ = false;
    bootSettleHops_ = 0;
    std::fill(envAmp_.begin(), envAmp_.end(), 0.0);
    std::fill(floorAmp_.begin(), floorAmp_.end(), 0.0);
    std::fill(prevCleanAmp_.begin(), prevCleanAmp_.end(), 0.0);
}

void Spectrum::seedFloorFrom(const Spectrum& other) noexcept {
    if (ambientCalibrated_ || !other.ambientCalibrated_) return;
    const std::size_t dstHalf = size_ / 2;
    const std::size_t srcHalf = other.size_ / 2;
    if (dstHalf == 0 || srcHalf == 0) return;
    const double broadbandDensityScale = std::clamp(
        std::pow(static_cast<double>(other.size_) / static_cast<double>(size_), 0.35), 0.65, 1.45);
    for (std::size_t k = 0; k < dstHalf; ++k) {
        const double srcPos = static_cast<double>(k) * static_cast<double>(srcHalf) / static_cast<double>(dstHalf);
        const std::size_t idx = std::min(srcHalf - 1, static_cast<std::size_t>(std::lround(srcPos)));
        const double localCont = multiOffsetContinuumFloor(other.floorAmp_, idx, srcHalf, other.floorAmp_[idx]);
        const bool isNarrowSpur = (other.floorAmp_[idx] > std::max(1e-12, localCont) * 1.85);
        floorAmp_[k] = other.floorAmp_[idx] * (isNarrowSpur ? 1.0 : broadbandDensityScale);
        envAmp_[k] = floorAmp_[k];
    }
    floorSeeded_ = true;
    ambientCalibrated_ = (other.size_ >= size_);
    bootSettleHops_ = (other.size_ >= size_) ? 4 : 8;
}

PeakFrame Spectrum::analyse(const std::array<float, ringSize>& ring, std::uint64_t end,
                  double rate, std::size_t nominalHop, double lowerHz,
                  const FreezeMask& freeze, bool onsetActive,
                  NoiseSuppression nsMode,
                  InputProfile inputProfile,
                  double baseGate, bool probeFirstStrike) {
    const double bin = rate / size_;
    const bool wasContinuous = previousEnd_ != 0 && (end - previousEnd_) <= size_ / 2;
    if (!wasContinuous && nominalHop > 0 && nominalHop <= size_ / 2 && end >= size_ + nominalHop) {
        const std::uint64_t prevEnd = end - nominalHop;
        loadZeroMeanWindow(ring, prevEnd);
        transform();
        for (std::size_t k = 1; k < size_ / 2; ++k) {
            previousPhase_[k] = std::atan2(imag_[k], real_[k]) / tau;
        }
        previousEnd_ = prevEnd;
    }
    const double liveWinFrac = loadZeroMeanWindow(ring, end);
    transform();

    const std::size_t half = size_ / 2;
    // Only extend peak collection when the requested search reaches below
    // the original floor. POLY and higher presets keep their existing bins.
    const double peakFloorHz = lowerHz < 16.0 ? minAnalysisHz : 16.0;
    const double rumbleCutHz = std::clamp(lowerHz * 0.76, 12.0, 46.0);
    const std::size_t rumbleCutBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(rumbleCutHz / bin)));
    const std::size_t musicalStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(65.0 / bin)));
    const std::size_t highStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(185.0 / bin)));
    const double minFluxHz = (inputProfile == InputProfile::mic && lowerHz < 58.0) ? 68.0 : 28.0;
    const double fluxLowHz = std::clamp(lowerHz * 0.85, minFluxHz, 95.0);
    const std::size_t fluxStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(fluxLowHz / bin)));
    const std::size_t fluxEndBin = std::min<std::size_t>(half - 1, static_cast<std::size_t>(std::ceil(2800.0 / bin)));

    const std::size_t hiFlatStartBin = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(1150.0 / bin)));
    const std::size_t hiFlatEndBin = std::min<std::size_t>(
        half - 1, static_cast<std::size_t>(std::floor(std::min(4500.0, rate * 0.44) / bin)));
    double rawPowerSum = 0.0;
    double activeAmpSum = 0.0;
    std::size_t activeBinCnt = 0;
    double hiFlatLogSum = 0.0;
    double hiFlatArithSum = 0.0;
    std::size_t hiFlatCnt = 0;
    amplitude_[0] = 0.0;
    for (std::size_t k = 1; k < half; ++k) {
        amplitude_[k] = std::hypot(real_[k], imag_[k]) * 4.0 / size_;
        if (k >= 2) {
            rawPowerSum += (amplitude_[k] * amplitude_[k]) / 3.0;
        }
        if (k >= rumbleCutBin) {
            activeAmpSum += amplitude_[k];
            ++activeBinCnt;
        }
        if (k >= hiFlatStartBin && k <= hiFlatEndBin) {
            const double aSafe = std::max(1e-12, amplitude_[k]);
            hiFlatLogSum += std::log(aSafe);
            hiFlatArithSum += aSafe;
            ++hiFlatCnt;
        }
    }
    const double rawSpectralRms = std::sqrt(rawPowerSum);
    double rawHiFlatness = 0.0;
    if (hiFlatCnt >= 6 && hiFlatArithSum > static_cast<double>(hiFlatCnt) * 1e-11) {
        const double gm = std::exp(hiFlatLogSum / static_cast<double>(hiFlatCnt));
        const double am = hiFlatArithSum / static_cast<double>(hiFlatCnt);
        rawHiFlatness = std::clamp(gm / std::max(1e-12, am), 0.0, 1.0);
    }
    const double meanAmp = (activeBinCnt > 0) ? (activeAmpSum / static_cast<double>(activeBinCnt)) : 0.0;

    // Estimate broadband background occupancy (distinguishes fan/appliance roar ~0.75 from clean chords/tones <0.08!)
    double bgPowerSum = 0.0;
    double bgAmpSum = 0.0;
    std::size_t bgCnt = 0;
    const double bgCap = meanAmp * 1.85 + 1e-12;
    for (std::size_t k = rumbleCutBin; k < half; ++k) {
        if (amplitude_[k] <= bgCap) {
            bgPowerSum += (amplitude_[k] * amplitude_[k]) / 3.0;
            bgAmpSum += amplitude_[k];
            ++bgCnt;
        }
    }
    const double bgScale = (bgCnt > 0 && activeBinCnt > 0)
        ? (static_cast<double>(activeBinCnt) / static_cast<double>(bgCnt))
        : 1.0;
    const double bgRms = std::sqrt(bgPowerSum * bgScale);
    const double bgMeanAmp = (bgCnt > 0) ? (bgAmpSum / static_cast<double>(bgCnt)) : 0.0;
    const double bgNoiseRatio = (rawSpectralRms > 1e-9)
        ? std::clamp(bgRms / rawSpectralRms, 0.0, 1.0)
        : 0.0;

    // Mark harmonic guard bins around active tracked note(s) so long sustain / wind long-tones never get learned as noise!
    std::fill(frozenBin_.begin(), frozenBin_.end(), 0);
    for (std::size_t v = 0; v < freeze.count; ++v) {
        const double f0 = freeze.hz[v];
        if (f0 <= 0.0) continue;
        for (int h = 1; h <= 16; ++h) {
            const double fh = f0 * static_cast<double>(h);
            if (fh >= rate * 0.48) break;
            const int center = static_cast<int>(std::lround(fh / bin));
            const int tol = std::max(2, static_cast<int>(std::ceil(fh * 0.0095 / bin)));
            const int b0 = std::max(1, center - tol);
            const int b1 = std::min(static_cast<int>(half) - 1, center + tol);
            for (int b = b0; b <= b1; ++b) {
                frozenBin_[static_cast<std::size_t>(b)] = 1;
            }
        }
    }

    const bool strongMode = (nsMode == NoiseSuppression::strong);
    const bool deadSilence = (liveWinFrac < 0.18 || rawSpectralRms < 1e-6);
    const double fillComp = 1.0 / std::max(0.14, liveWinFrac);
    if (deadSilence) {
        // Hardware DMA / screen-recorder digital zero warmup: never calibrate ambient floor to 0.0!
    } else if (!floorSeeded_) {
        const bool micAmbientBoot = (inputProfile == InputProfile::mic && !onsetActive &&
                                     (bgNoiseRatio >= 0.10 || rawSpectralRms * fillComp < baseGate * 11.0));
        // Only the MONO short-window probe can request first-strike
        // protection. A partially filled transient is not a floor sample.
        if (!probeFirstStrike && (micAmbientBoot || bgNoiseRatio >= 0.30)) {
            for (std::size_t k = 1; k < half; ++k) {
                const double compA = amplitude_[k] * fillComp;
                envAmp_[k] = compA;
                floorAmp_[k] = frozenBin_[k] ? (bgMeanAmp * fillComp) : (compA * 0.98);
            }
            bootSettleHops_ = 10;
            ambientCalibrated_ = (liveWinFrac >= 0.96);
        } else {
            for (std::size_t k = 1; k < half; ++k) {
                envAmp_[k] = amplitude_[k];
                floorAmp_[k] = std::min(amplitude_[k], bgMeanAmp);
            }
            bootSettleHops_ = 0;
            ambientCalibrated_ = false;
        }
        floorSeeded_ = true;
    } else if (!ambientCalibrated_ && !onsetActive && freeze.count == 0 &&
               ((inputProfile == InputProfile::mic &&
                 (bgNoiseRatio >= 0.065 || rawSpectralRms * fillComp < baseGate * 1.45) &&
                 rawSpectralRms * fillComp < baseGate * ((bgNoiseRatio >= 0.20 && rawHiFlatness >= 0.45) ? 64.0 : 8.5)) ||
                bgNoiseRatio >= 0.30)) {
        // Deferred / stream-wake ambient calibration (compensates partial Hann fill right as mic stream opens!)
        for (std::size_t k = 1; k < half; ++k) {
            const double compA = amplitude_[k] * fillComp;
            envAmp_[k] = compA;
            if (liveWinFrac >= 0.96) {
                floorAmp_[k] = 0.30 * floorAmp_[k] + 0.70 * (compA * 0.98);
            } else {
                floorAmp_[k] = std::max(floorAmp_[k] * 0.92, compA * 0.96);
            }
        }
        bootSettleHops_ = 10;
        if (liveWinFrac >= 0.96) ambientCalibrated_ = true;
    } else {
        const bool ultraCleanSignal = (bgNoiseRatio < 0.18);
        const bool settling = (bootSettleHops_ > 0 && !onsetActive && freeze.count == 0);
        const double baseAlphaUp = settling ? 0.20 : (strongMode ? 0.046 : 0.026);
        const double alphaDown = settling ? 0.16 : 0.042;  // Balanced with alphaUp so Rayleigh dips never erode mean floor!
        if (settling) --bootSettleHops_;

        for (std::size_t k = 1; k < half; ++k) {
            const double a = amplitude_[k];
            const double prevEnv = envAmp_[k];
            envAmp_[k] = prevEnv * 0.70 + a * 0.30;
            const double targetEnv = envAmp_[k];
            const double localRef = multiOffsetContinuumFloor(floorAmp_, k, half, bgMeanAmp);
            // Do not absorb actively swelling narrowband musical entrances (flute/bowed fade-in)!
            const bool swellingEntrance = (!settling && targetEnv > prevEnv * 1.035 && targetEnv > localRef * 2.2);
            if (!frozenBin_[k]) {
                if (targetEnv < floorAmp_[k]) {
                    floorAmp_[k] += alphaDown * (targetEnv - floorAmp_[k]);
                } else if (!onsetActive && !swellingEntrance) {
                    const bool sub55RoomBin = (inputProfile == InputProfile::mic && (k * bin) < 55.0);
                    const double effAlpha = (ultraCleanSignal && !sub55RoomBin && a > bgMeanAmp * 6.0) ? 0.005 : baseAlphaUp;
                    floorAmp_[k] += effAlpha * (targetEnv - floorAmp_[k]);
                }
            }
        }
    }

    // Adaptive noise-floor scaling:
    // - Full stationary whitening (1.50x / 1.80x) in noisy rooms (fan/AC/dehumidifier)
    // - Smooth auto-bypass (~0.06x) in quiet rooms or clean piezo/pickup direct input so long 10s+ sustain is never eroded!
    double floorPowerSum = 0.0;
    for (std::size_t k = rumbleCutBin; k < half; ++k) {
        floorPowerSum += (floorAmp_[k] * floorAmp_[k]) / 3.0;
    }
    const double floorRms = std::sqrt(floorPowerSum);
    const double quietScale = strongMode
        ? std::clamp((floorRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.38), 0.06, 1.0)
        : std::clamp((floorRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.65), 0.06, 1.0);
    const double broadbandScale = (inputProfile == InputProfile::pickup)
        ? 0.06
        : quietScale;
    const double fullBeta = (inputProfile == InputProfile::pickup) ? 1.50 : (strongMode ? 1.80 : 1.50);
    double strongest = 0.0;
    double musicalStrongest = 0.0;
    double cleanPowerSum = 0.0;
    double musicalPowerSum = 0.0;
    double highPowerSum = 0.0;
    double fluxPowerSum = 0.0;
    cleanAmp_[0] = 0.0;
    prefixCleanAmp_[0] = 0.0;
    prefixCleanPower_[0] = 0.0;

    const double spurBeta = strongMode ? 1.80 : 1.50;
    for (std::size_t k = 1; k < half; ++k) {
        const double nbFloor = std::max({
            floorAmp_[k],
            (k > 1) ? floorAmp_[k - 1] * 0.78 : 0.0,
            (k + 1 < half) ? floorAmp_[k + 1] * 0.78 : 0.0
        });
        const double localRef = multiOffsetContinuumFloor(floorAmp_, k, half, bgMeanAmp);
        // Full-spectrum narrowband stationary spur notch (covers 50/60 Hz mains and sub-synchronous motor harmonics!):
        // Keeps subtracting pre-learned room spurs even when frozenBin_[k] freezes floor updates during an active note!
        const bool isStationarySpur = (nbFloor > std::max(1e-12, localRef) * 1.95) &&
                                      (nbFloor > baseGate * 0.030 || floorRms > baseGate * 0.18);
        const double sub = isStationarySpur
            ? (spurBeta * nbFloor)
            : ((fullBeta * broadbandScale) * nbFloor);
        const double c = std::max(0.0, amplitude_[k] - sub);
        cleanAmp_[k] = c;
        prefixCleanAmp_[k] = prefixCleanAmp_[k - 1] + c;
        const double binPow = (k >= 2) ? ((c * c) / 3.0) : 0.0;
        prefixCleanPower_[k] = prefixCleanPower_[k - 1] + binPow;
        if (k >= 2) {
            strongest = std::max(strongest, c);
            const double p = binPow;
            cleanPowerSum += p;
            if (k >= musicalStartBin) {
                musicalStrongest = std::max(musicalStrongest, c);
                musicalPowerSum += p;
            }
            if (k >= highStartBin) highPowerSum += p;
            if (k >= fluxStartBin && k <= fluxEndBin) {
                const double prevC = prevCleanAmp_[k];
                const double fluxStepReq = (size_ >= 4096) ? 1.18 : 1.36;
                if (c > prevC * fluxStepReq && c > floorAmp_[k] * 0.45) {
                    fluxPowerSum += (c * c - prevC * prevC) / 3.0;
                }
            }
        }
        prevCleanAmp_[k] = c;
    }
    prefixCleanAmp_[half] = prefixCleanAmp_[half - 1];
    prefixCleanPower_[half] = prefixCleanPower_[half - 1];

    const double spectralRms = std::sqrt(cleanPowerSum);
    const double musicalRms = std::sqrt(musicalPowerSum);
    const double highBandRms = std::sqrt(highPowerSum);
    const double onsetFluxRms = std::sqrt(fluxPowerSum);

    peaks_.clear();
    double maxSnr = 1.0;
    const double absFloor = 1e-8;
    const auto hop = end - previousEnd_;
    const bool continuous = previousEnd_ != 0 && hop <= half;
    const double rayleighFactor = strongMode ? 0.90 : 0.86;

    for (std::size_t k = 1; k < half; ++k) {
        const double angle = std::atan2(imag_[k], real_[k]) / tau;
        const double cleanA = cleanAmp_[k];
        if (k > 1 && k + 2 < half && cleanA >= absFloor &&
            cleanA >= cleanAmp_[k - 1] && cleanA > cleanAmp_[k + 1]) {
            const double roughBinHz = k * bin;
            const std::size_t guard = (bin <= 2.20 || roughBinHz < 65.0) ? 2 : 3;
            const std::size_t span = 14;
            // Below 95 Hz on MIC, include sub-rumble bins down to bin 2 so 1/f room air pressure
            // is measured on the low side rather than dividing 35-60 Hz bumps by quiet 70-110 Hz bins.
            const std::size_t minFloorBin = (inputProfile == InputProfile::mic && roughBinHz < 95.0)
                ? 2
                : ((k > rumbleCutBin + guard + 3) ? rumbleCutBin : 1);

            // Order-Statistic CFAR (42nd-percentile Rayleigh-calibrated continuum, E[R]/Q_0.42(R) = 1.201):
            // Matches arithmetic mean on broadband & 1/f room noise while preventing closely-spaced
            // low-bass harmonics (C0 16.35 Hz, B0 30.87 Hz, 6E2 82.41 Hz) from masking each other's SNR!
            auto wingOrderFloor = [&](std::size_t b0, std::size_t b1) noexcept -> double {
                std::array<double, 16> wing{};
                std::size_t cnt = 0;
                for (std::size_t b = b0; b <= b1 && cnt < wing.size(); ++b) {
                    wing[cnt++] = cleanAmp_[b];
                }
                if (cnt == 0) return -1.0;
                if (cnt <= 3) {
                    double s = 0.0;
                    for (std::size_t i = 0; i < cnt; ++i) s += wing[i];
                    return s / static_cast<double>(cnt);
                }
                const std::size_t qIdx = (cnt * 42) / 100;
                std::nth_element(wing.begin(), wing.begin() + static_cast<std::ptrdiff_t>(qIdx),
                                 wing.begin() + static_cast<std::ptrdiff_t>(cnt));
                return wing[qIdx] * 1.201;
            };

            double leftMean = -1.0;
            std::size_t lCnt = 0;
            if (k > minFloorBin + guard) {
                const std::size_t l1 = k - guard;
                const std::size_t l0 = (l1 > minFloorBin + span) ? (l1 - span) : minFloorBin;
                if (l1 > l0) {
                    lCnt = l1 - l0;
                    leftMean = wingOrderFloor(l0, l1 - 1);
                }
            }

            double rightMean = -1.0;
            std::size_t rCnt = 0;
            if (k + guard + 1 < half) {
                const std::size_t r0 = k + guard + 1;
                const std::size_t r1 = std::min(half - 1, r0 + span - 1);
                if (r1 >= r0) {
                    rCnt = r1 - r0 + 1;
                    rightMean = wingOrderFloor(r0, r1);
                }
            }

            double localFloor = spectralRms;
            if (lCnt >= 4 && rCnt >= 4) {
                const double avgBoth = (leftMean * static_cast<double>(lCnt) + rightMean * static_cast<double>(rCnt))
                                       / static_cast<double>(lCnt + rCnt);
                if (inputProfile == InputProfile::mic && roughBinHz < 95.0) {
                    localFloor = std::max(avgBoth, leftMean * 0.90);
                } else {
                    localFloor = std::min(avgBoth, std::min(leftMean, rightMean) * 1.14);
                }
            } else if (lCnt > 0 && rCnt > 0) {
                const double avgBoth = (leftMean * static_cast<double>(lCnt) + rightMean * static_cast<double>(rCnt))
                                       / static_cast<double>(lCnt + rCnt);
                localFloor = (inputProfile == InputProfile::mic && roughBinHz < 95.0 && lCnt >= 2)
                    ? std::max(avgBoth, leftMean * 0.88)
                    : avgBoth;
            } else if (rCnt > 0) {
                localFloor = (inputProfile == InputProfile::mic && roughBinHz < 72.0)
                    ? (rightMean * 1.35)
                    : rightMean;
            } else if (lCnt > 0) {
                localFloor = leftMean;
            }
            // Rayleigh variance + -53 dB Hann-sidelobe dynamic-range guard
            const double floorGuardScale = (bgNoiseRatio >= 0.28) ? 1.0 : std::max(0.22, broadbandScale);
            localFloor = std::max({1e-9, strongest * 0.0022, localFloor, floorAmp_[k] * rayleighFactor * floorGuardScale});

            // Compute frequency offset from gently-debiased mainlobe so neither flank clips to zero!
            const double debias = 0.85 * broadbandScale;
            const double gentleC  = std::max(1e-12, amplitude_[k]     - debias * floorAmp_[k]);
            const double gentleL  = std::max(1e-12, amplitude_[k - 1] - debias * floorAmp_[k - 1]);
            const double gentleR  = std::max(1e-12, amplitude_[k + 1] - debias * floorAmp_[k + 1]);
            const double left = std::log(gentleL / gentleC);
            const double right = std::log(gentleR / gentleC);
            const double denom = left + right;
            const double offset = (denom < -1e-12) ? std::clamp(0.5 * (left - right) / denom, -0.5, 0.5) : 0.0;
            const double trueAmp = cleanA * std::exp(std::clamp(-0.25 * (left - right) * offset, 0.0, 0.45));
            const double snr = trueAmp / localFloor;

            // Hann mainlobe Q-curvature invariant:
            // Ideal Hann sinusoid has -(left + right) in [1.386, 1.610] and +-2-bin skirt/peak <= 0.114,
            // whereas damped low-Q (Q ~ 8-15) guitar-body / soundhole Helmholtz formants exhibit wide skirts.
            const double curv = -denom;
            const double curvScore = std::clamp((curv - 0.38) / 0.84, 0.0, 1.0);
            double skirtScore = curvScore;
            if (k >= 3 && k + 2 < half) {
                const double gentleL2 = std::max(1e-12, amplitude_[k - 2] - debias * floorAmp_[k - 2]);
                const double gentleR2 = std::max(1e-12, amplitude_[k + 2] - debias * floorAmp_[k + 2]);
                const double skirt2 = (roughBinHz < 55.0)
                    ? std::min(gentleL2, gentleR2)
                    : (0.5 * (gentleL2 + gentleR2));
                const double skirtRatio = skirt2 / gentleC;
                skirtScore = std::clamp((0.36 - skirtRatio) / 0.23, 0.0, 1.0);
            }
            double peakSharpness = std::clamp(0.54 * curvScore + 0.46 * skirtScore, 0.0, 1.0);
            // Out-of-unison piano tricord / multi-string course recovery (>=860 Hz, A5..C8):
            // Detuned unison strings (8..24c apart, +-1..3 bins in 2048/4096) flatten +-1..2 bin curvature
            // while dropping steeply outside the +-32c single-semitone cluster at high narrowband SNR.
            if (peakSharpness < 0.80 && roughBinHz >= 1145.0 && snr >= 9.0 &&
                bgNoiseRatio < 0.27 && rawHiFlatness < 0.46) {
                const std::size_t uSpan = std::clamp(
                    static_cast<std::size_t>(std::lround((roughBinHz * 0.019) / std::max(1e-6, bin))),
                    std::size_t(2), std::size_t(7));
                if (k > uSpan && k + uSpan < half) {
                    const double gentleLu = std::max(1e-12, amplitude_[k - uSpan] - debias * floorAmp_[k - uSpan]);
                    const double gentleRu = std::max(1e-12, amplitude_[k + uSpan] - debias * floorAmp_[k + uSpan]);
                    const double outerRatio = 0.5 * (gentleLu + gentleRu) / gentleC;
                    const double maxOuter = std::max(gentleLu, gentleRu) / gentleC;
                    if (outerRatio < 0.28 && maxOuter < 0.38) {
                        // Ensure no lower harmonic-comb sibling sits 68..640 Hz below (above 340 Hz; protects guitar/bass 14f..24f!)
                        const double loHzFloor = std::max(340.0, roughBinHz - 640.0);
                        const std::size_t loCombMin = static_cast<std::size_t>(std::max(1.0, std::floor(loHzFloor / std::max(1e-6, bin))));
                        const std::size_t loCombMax = static_cast<std::size_t>(std::max(1.0, std::floor((roughBinHz - 68.0) / std::max(1e-6, bin))));
                        double maxLoSibling = 0.0;
                        if (loCombMax < k && loCombMin <= loCombMax) {
                            for (std::size_t j = loCombMin; j <= loCombMax; ++j) {
                                maxLoSibling = std::max(maxLoSibling, amplitude_[j] - debias * floorAmp_[j]);
                            }
                        }
                        if (maxLoSibling < gentleC * 0.20) {
                            const double unisonSharp = std::clamp((0.36 - outerRatio) / 0.24, 0.0, 0.86);
                            peakSharpness = std::max(peakSharpness, unisonSharp);
                        }
                    }
                }
            }

            if (trueAmp >= strongest * 0.0020 || snr >= 2.40) {
                const double interpHz = (k + offset) * bin;
                double hz = interpHz;
                double coh = 0.62;
                if (continuous) {
                    const double advance = angle - previousPhase_[k] - k * static_cast<double>(hop) / size_;
                    const double phaseHz = k * bin + (advance - std::round(advance)) * rate / hop;
                    const double errBins = std::abs(phaseHz - interpHz) / std::max(1e-9, bin);
                    coh = std::clamp(1.0 - errBins / 0.72, 0.06, 1.0);
                    if (amplitude_[k] >= floorAmp_[k] * 1.32 && errBins < 0.62) {
                        hz = phaseHz;
                    }
                }
                if (hz >= peakFloorHz * 0.92) {
                    peaks_.push_back({hz, trueAmp, snr, coh, peakSharpness});
                    if (hz >= std::max(14.8, lowerHz * 0.94)) maxSnr = std::max(maxSnr, snr);
                }
            }
        }
        previousPhase_[k] = angle;
    }
    previousEnd_ = end;
    std::sort(peaks_.begin(), peaks_.end(), [](const Peak& a, const Peak& b) { return a.hz < b.hz; });
    return {peaks_, bin, strongest, spectralRms, rawSpectralRms, highBandRms, onsetFluxRms, bgNoiseRatio, maxSnr, musicalStrongest, musicalRms, &cleanAmp_, &floorAmp_, &prefixCleanPower_, half, liveWinFrac, rawHiFlatness};
}

void Spectrum::learnIdleFloor(const std::array<float, ringSize>& ring,
                    std::uint64_t end,
                    NoiseSuppression nsMode) noexcept {
    if (end < size_) return;
    const double liveWinFrac = loadZeroMeanWindow(ring, end);
    if (liveWinFrac < 0.18) return; // Ignore hardware digital-zero silence!
    transform();
    const std::size_t half = size_ / 2;
    double ampSum = 0.0;
    double powSum = 0.0;
    for (std::size_t k = 1; k < half; ++k) {
        amplitude_[k] = std::hypot(real_[k], imag_[k]) * 4.0 / size_;
        ampSum += amplitude_[k];
        if (k >= 2) powSum += (amplitude_[k] * amplitude_[k]) / 3.0;
    }
    if (std::sqrt(powSum) < 1e-6) return; // Ignore digital-zero silence (< -120 dBFS)
    const double fillComp = 1.0 / std::max(0.14, liveWinFrac);
    const double meanA = (half > 1) ? (ampSum / static_cast<double>(half - 1)) : 0.0;
    if (!floorSeeded_ || !ambientCalibrated_) {
        for (std::size_t k = 1; k < half; ++k) {
            const double compA = amplitude_[k] * fillComp;
            envAmp_[k] = compA;
            floorAmp_[k] = std::max(floorAmp_[k] * 0.92, compA * 0.95);
        }
        bootSettleHops_ = 8;
        floorSeeded_ = true;
        if (liveWinFrac >= 0.96) ambientCalibrated_ = true;
        return;
    }
    const bool strongMode = (nsMode == NoiseSuppression::strong);
    const double alphaUp = (bootSettleHops_ > 0) ? 0.22 : (strongMode ? 0.090 : 0.065);
    const double alphaDown = 0.055;
    if (bootSettleHops_ > 0) --bootSettleHops_;
    for (std::size_t k = 1; k < half; ++k) {
        const double a = amplitude_[k];
        envAmp_[k] = envAmp_[k] * 0.65 + a * 0.35;
        const double tEnv = envAmp_[k];
        const double alpha = (tEnv < floorAmp_[k]) ? alphaDown : alphaUp;
        floorAmp_[k] += alpha * (tEnv - floorAmp_[k]);
        (void)meanA;
    }
}

double Spectrum::multiOffsetContinuumFloor(const std::vector<double>& fl,
                                        std::size_t k,
                                        std::size_t half,
                                        double fallback) noexcept {
    double lo = 1e30;
    bool any = false;
    for (std::size_t d : {std::size_t(3), std::size_t(4), std::size_t(7), std::size_t(9)}) {
        if (k > d + 1) { lo = std::min(lo, fl[k - d]); any = true; }
        if (k + d < half) { lo = std::min(lo, fl[k + d]); any = true; }
    }
    return any ? lo : fallback;
}

double Spectrum::loadZeroMeanWindow(const std::array<float, ringSize>& ring, std::uint64_t end) noexcept {
    constexpr std::size_t kBlk = 16;
    std::size_t liveCount = 0;
    double sum = 0.0;
    double liveWinSum = 0.0;
    for (std::size_t b = 0; b < size_; b += kBlk) {
        float blkMax = 0.0f;
        for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
            blkMax = std::max(blkMax, std::abs(ring[(end - size_ + b + j) & (ringSize - 1)]));
        }
        if (blkMax > 5e-7f) {
            for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
                sum += ring[(end - size_ + b + j) & (ringSize - 1)];
                liveWinSum += window_[b + j];
                ++liveCount;
            }
        }
    }
    if (liveCount == 0) {
        std::fill(real_.begin(), real_.end(), 0.0);
        std::fill(imag_.begin(), imag_.end(), 0.0);
        return 0.0;
    }
    const double mean = sum / static_cast<double>(liveCount);
    for (std::size_t b = 0; b < size_; b += kBlk) {
        float blkMax = 0.0f;
        for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
            blkMax = std::max(blkMax, std::abs(ring[(end - size_ + b + j) & (ringSize - 1)]));
        }
        const bool live = (blkMax > 5e-7f);
        for (std::size_t j = 0; j < kBlk && (b + j) < size_; ++j) {
            const std::size_t i = b + j;
            if (!live) {
                real_[reverse_[i]] = 0.0;
                imag_[reverse_[i]] = 0.0;
            } else {
                const double centered = ring[(end - size_ + i) & (ringSize - 1)] - mean;
                real_[reverse_[i]] = centered * window_[i];
                imag_[reverse_[i]] = 0.0;
            }
        }
    }
    return std::clamp(liveWinSum / (0.5 * static_cast<double>(size_)), 0.0, 1.0);
}

void Spectrum::transform() {
    for (std::size_t span = 2; span <= size_; span *= 2) {
        const std::size_t half = span / 2;
        const std::size_t step = size_ / span;
        for (std::size_t start = 0; start < size_; start += span) {
            for (std::size_t j = 0; j < half; ++j) {
                const std::size_t a = start + j, b = a + half, k = j * step;
                const double re = real_[b] * cosine_[k] - imag_[b] * sine_[k];
                const double im = real_[b] * sine_[k] + imag_[b] * cosine_[k];
                real_[b] = real_[a] - re;
                imag_[b] = imag_[a] - im;
                real_[a] += re;
                imag_[a] += im;
            }
        }
    }
}

}  // namespace model110::detail
