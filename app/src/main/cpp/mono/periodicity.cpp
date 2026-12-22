#include "mono/periodicity.hpp"

namespace model110::detail {

NsdfDetector::NsdfDetector(std::size_t maxWindowSize)
    : maxW_(maxWindowSize),
      fftCap_(maxWindowSize * 2),
      reverse_(fftCap_),
      cosine_(fftCap_ / 2),
      sine_(fftCap_ / 2),
      real_(fftCap_),
      imag_(fftCap_),
      specRe_(fftCap_),
      specIm_(fftCap_),
      buf_(maxWindowSize),
      prefixSq_(maxWindowSize + 1),
      nsdf_(maxWindowSize),
      env2048_(2049, 0.0),
      env4096_(4097, 0.0),
      floor2048_(2049, 0.0),
      floor4096_(4097, 0.0),
      frozenBin_(4097, 0) {
    for (std::size_t i = 0; i < fftCap_ / 2; ++i) {
        cosine_[i] = std::cos(-tau * i / fftCap_);
        sine_[i] = std::sin(-tau * i / fftCap_);
    }
}

void NsdfDetector::reset() noexcept {
    seeded2048_ = false;
    seeded4096_ = false;
    ambientCal2048_ = false;
    ambientCal4096_ = false;
    settleHops2048_ = 0;
    settleHops4096_ = 0;
    std::fill(env2048_.begin(), env2048_.end(), 0.0);
    std::fill(env4096_.begin(), env4096_.end(), 0.0);
    std::fill(floor2048_.begin(), floor2048_.end(), 0.0);
    std::fill(floor4096_.begin(), floor4096_.end(), 0.0);
}

NsdfResult NsdfDetector::analyse(const std::array<float, ringSize>& ring,
                   std::uint64_t end,
                   std::size_t winSize,
                   double rate,
                   double lowerHz,
                   double upperHz,
                   const FreezeMask& freeze,
                   bool onsetActive,
                   NoiseSuppression nsMode,
                   InputProfile inputProfile,
                   double baseGate,
                   bool allowInfrasonic,
                   bool upperHarmonicBandOnly,
                   double customHpHz) {
    NsdfResult out;
    const std::size_t W = std::min(winSize, maxW_);
    if (W < 256 || end < W) return out;
    const std::size_t N = W * 2;

    // 4th-order Butterworth High-Pass Filter removes room/desk/VBUS infrasonic rumble BEFORE NSDF.
    // When upperHarmonicBandOnly is active, cuts <142 Hz low-frequency fan/compressor roar so 6E2/5A2/Bass
    // overtones (2f..8f) recover clean T0 periodicity without 50-130 Hz rumble inflating m(tau)!
    const double minHpFloor = (allowInfrasonic || inputProfile == InputProfile::pickup) ? 11.0 : 14.5;
    const double hpHz = (customHpHz > 0.0)
        ? customHpHz
        : (upperHarmonicBandOnly ? 142.0 : std::clamp(lowerHz * 0.72, minHpFloor, 54.0));
    const double w0 = tau * hpHz / rate;
    const double cosW0 = std::cos(w0);
    const double alpha = std::sin(w0) / 1.4142135623730951;
    const double invA0 = 1.0 / (1.0 + alpha);
    const double b0 = 0.5 * (1.0 + cosW0) * invA0;
    const double b1 = -(1.0 + cosW0) * invA0;
    const double b2 = b0;
    const double a1 = (-2.0 * cosW0) * invA0;
    const double a2 = (1.0 - alpha) * invA0;

    // Gentle 1-pole low-pass at 2900 Hz keeps thermal HF hiss out of m(tau)
    const double lpCut = std::min(rate * 0.42, 2900.0);
    const double lpAlpha = 1.0 - std::exp(-tau * lpCut / rate);

    struct BiquadState {
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        double step(double x, double cb0, double cb1, double cb2, double ca1, double ca2) noexcept {
            const double y = cb0 * x + cb1 * x1 + cb2 * x2 - ca1 * y1 - ca2 * y2;
            x2 = x1; x1 = x;
            y2 = y1; y1 = y;
            return y;
        }
    } s1{}, s2{};
    double lpState = 0.0;

    const std::size_t preWarm = static_cast<std::size_t>(std::min<std::uint64_t>(128, end - W));
    const std::uint64_t warmStart = end - W - preWarm;
    for (std::size_t i = 0; i < preWarm; ++i) {
        const double raw = ring[(warmStart + i) & (ringSize - 1)];
        const double h = s2.step(s1.step(raw, b0, b1, b2, a1, a2), b0, b1, b2, a1, a2);
        lpState += lpAlpha * (h - lpState);
    }

    double mean = 0.0;
    const std::uint64_t startIdx = end - W;
    constexpr std::size_t kBlk = 16;
    std::size_t liveSamples = 0;
    for (std::size_t b = 0; b < W; b += kBlk) {
        double blkMax = 0.0;
        for (std::size_t j = 0; j < kBlk && (b + j) < W; ++j) {
            blkMax = std::max(blkMax, std::abs(static_cast<double>(ring[(startIdx + b + j) & (ringSize - 1)])));
        }
        if (blkMax > 5e-7) liveSamples += std::min<std::size_t>(kBlk, W - b);
    }
    for (std::size_t i = 0; i < W; ++i) {
        const double raw = ring[(startIdx + i) & (ringSize - 1)];
        const double h = s2.step(s1.step(raw, b0, b1, b2, a1, a2), b0, b1, b2, a1, a2);
        lpState += lpAlpha * (h - lpState);
        buf_[i] = lpState;
        mean += lpState;
    }
    const double nsdfLiveFrac = std::clamp(static_cast<double>(liveSamples) / static_cast<double>(W), 0.0, 1.0);
    mean /= static_cast<double>(W);

    double rawSqSum = 0.0;
    for (std::size_t i = 0; i < W; ++i) {
        buf_[i] -= mean;
        rawSqSum += buf_[i] * buf_[i];
    }
    if (rawSqSum <= 1e-16) return out;

    // Forward FFT of zero-padded filtered waveform
    ensureBitReverse(N);
    for (std::size_t i = 0; i < N; ++i) {
        real_[reverse_[i]] = (i < W) ? buf_[i] : 0.0;
        imag_[reverse_[i]] = 0.0;
    }
    fftTransform(N);

    // Stationary spectral whitening when N == 4096 (W=2048) or N == 8192 (W=4096):
    // Reconstructs exact zero-phase whitened waveform buf_[0..W-1] so NSDF bounds [-1, +1] remain exact!
    const bool canWhiten = (N == 4096 || N == 8192);
    if (canWhiten) {
        auto& envVec = (N == 8192) ? env4096_ : env2048_;
        auto& floorVec = (N == 8192) ? floor4096_ : floor2048_;
        bool& seeded = (N == 8192) ? seeded4096_ : seeded2048_;
        bool& ambientCal = (N == 8192) ? ambientCal4096_ : ambientCal2048_;
        unsigned& settleHops = (N == 8192) ? settleHops4096_ : settleHops2048_;
        if (!ambientCal && !upperHarmonicBandOnly) {
            if (!seeded && N == 8192 && seeded2048_ && ambientCal2048_) {
                for (std::size_t k = 0; k <= 4096; ++k) {
                    floor4096_[k] = floor2048_[k / 2] * 1.55;
                    env4096_[k] = floor4096_[k];
                }
                seeded = true;
                ambientCal = false;
                settleHops = 8;
            } else if (N == 4096 && seeded4096_ && ambientCal4096_) {
                for (std::size_t k = 0; k <= 2048; ++k) {
                    floor2048_[k] = floor4096_[k * 2] * 0.65;
                    env2048_[k] = floor2048_[k];
                }
                seeded = true;
                ambientCal = true;
                settleHops = 4;
            }
        }

        const std::size_t half = N / 2;
        const double binHz = rate / static_cast<double>(N);
        const std::size_t bLow = std::max<std::size_t>(2, static_cast<std::size_t>(std::ceil(hpHz / binHz)));
        const std::size_t bHigh = std::min<std::size_t>(half, static_cast<std::size_t>(std::ceil(lpCut / binHz)));

        double bandPowSum = 0.0;
        double bandMagSum = 0.0;
        std::size_t bandCnt = 0;
        if (powerScratch_.size() < half + 1) powerScratch_.resize(half + 1, 0.0);
        for (std::size_t k = 0; k <= half; ++k) {
            const double mag = std::hypot(real_[k], imag_[k]);
            powerScratch_[k] = mag;
            if (k >= bLow && k <= bHigh) {
                bandPowSum += mag * mag;
                bandMagSum += mag;
                ++bandCnt;
            }
        }
        const double bandRms = std::sqrt(bandPowSum);
        const double meanMag = (bandCnt > 0) ? (bandMagSum / static_cast<double>(bandCnt)) : 0.0;

        double bgPowSum = 0.0;
        double bgMagSum = 0.0;
        std::size_t bgCnt = 0;
        const double bgCap = meanMag * 1.85 + 1e-12;
        for (std::size_t k = bLow; k <= bHigh; ++k) {
            const double mag = powerScratch_[k];
            if (mag <= bgCap) {
                bgPowSum += mag * mag;
                bgMagSum += mag;
                ++bgCnt;
            }
        }
        const double bgScale = (bgCnt > 0 && bandCnt > 0)
            ? (static_cast<double>(bandCnt) / static_cast<double>(bgCnt))
            : 1.0;
        const double bgNoiseRatio = (bandRms > 1e-12)
            ? std::clamp(std::sqrt(bgPowSum * bgScale) / bandRms, 0.0, 1.0)
            : 0.0;
        const double bgMeanMag = (bgCnt > 0) ? (bgMagSum / static_cast<double>(bgCnt)) : 0.0;

        std::fill(frozenBin_.begin(), frozenBin_.begin() + static_cast<std::ptrdiff_t>(half + 1), 0);
        for (std::size_t v = 0; v < freeze.count; ++v) {
            const double f0 = freeze.hz[v];
            if (f0 <= 0.0) continue;
            for (int h = 1; h <= 12; ++h) {
                const double fh = f0 * static_cast<double>(h);
                if (fh >= lpCut * 1.05) break;
                const int center = static_cast<int>(std::lround(fh / binHz));
                const int tol = std::max(3, static_cast<int>(std::ceil(fh * 0.010 / binHz)));
                const int k0 = std::max(1, center - tol);
                const int k1 = std::min(static_cast<int>(half), center + tol);
                for (int b = k0; b <= k1; ++b) {
                    frozenBin_[static_cast<std::size_t>(b)] = 1;
                }
            }
        }

        const bool strongMode = (nsMode == NoiseSuppression::strong);
        const double rawTimeRms = std::sqrt(std::max(0.0, rawSqSum) / static_cast<double>(W));
        const double nsdfFillComp = 1.0 / std::max(0.14, nsdfLiveFrac);
        if (nsdfLiveFrac < 0.18 || rawTimeRms < 1e-6) {
            // Ignore dead digital-zero warmup frames
        } else if (upperHarmonicBandOnly && seeded) {
            // Read-only floor usage on auxiliary upper-band pass so wideband floor state is never altered
        } else if (!seeded) {
            const bool micAmbientBoot = (inputProfile == InputProfile::mic && !onsetActive &&
                                         (bgNoiseRatio >= 0.10 || rawTimeRms * nsdfFillComp < baseGate * 11.0));
            if (micAmbientBoot || bgNoiseRatio >= 0.30) {
                for (std::size_t k = 0; k <= half; ++k) {
                    const double compM = powerScratch_[k] * nsdfFillComp;
                    envVec[k] = compM;
                    floorVec[k] = frozenBin_[k] ? (bgMeanMag * nsdfFillComp) : (compM * 0.98);
                }
                settleHops = 10;
                ambientCal = (nsdfLiveFrac >= 0.96);
            } else {
                for (std::size_t k = 0; k <= half; ++k) {
                    envVec[k] = powerScratch_[k];
                    floorVec[k] = std::min(powerScratch_[k], bgMeanMag);
                }
                settleHops = 0;
                ambientCal = false;
            }
            seeded = true;
        } else if (!ambientCal && !upperHarmonicBandOnly && !onsetActive && freeze.count == 0 &&
                   ((inputProfile == InputProfile::mic &&
                     (bgNoiseRatio >= 0.065 || rawTimeRms * nsdfFillComp < baseGate * 1.35) &&
                     rawTimeRms * nsdfFillComp < baseGate * ((bgNoiseRatio >= 0.20) ? 64.0 : 8.5)) ||
                    bgNoiseRatio >= 0.30)) {
            for (std::size_t k = 0; k <= half; ++k) {
                const double compM = powerScratch_[k] * nsdfFillComp;
                envVec[k] = compM;
                if (nsdfLiveFrac >= 0.96) {
                    floorVec[k] = 0.30 * floorVec[k] + 0.70 * (compM * 0.98);
                } else {
                    floorVec[k] = std::max(floorVec[k] * 0.92, compM * 0.96);
                }
            }
            settleHops = 10;
            if (nsdfLiveFrac >= 0.96) ambientCal = true;
        } else {
            const bool ultraClean = (bgNoiseRatio < 0.18);
            const bool settling = (settleHops > 0 && !onsetActive && freeze.count == 0);
            const double baseAlphaUp = settling ? 0.20 : (strongMode ? 0.046 : 0.026);
            const double alphaDown = settling ? 0.16 : 0.042;
            if (settling) --settleHops;
            for (std::size_t k = 0; k <= half; ++k) {
                const double m = powerScratch_[k];
                const double prevEnv = envVec[k];
                envVec[k] = prevEnv * 0.70 + m * 0.30;
                const double targetEnv = envVec[k];
                double localRef = 1e30;
                bool anyRef = false;
                for (std::size_t d : {std::size_t(6), std::size_t(8), std::size_t(13), std::size_t(17)}) {
                    if (k > d + 1) { localRef = std::min(localRef, floorVec[k - d]); anyRef = true; }
                    if (k + d <= half) { localRef = std::min(localRef, floorVec[k + d]); anyRef = true; }
                }
                if (!anyRef) localRef = bgMeanMag;
                const bool swellingEntrance = (!settling && targetEnv > prevEnv * 1.035 && targetEnv > localRef * 2.2);
                if (!frozenBin_[k]) {
                    if (targetEnv < floorVec[k]) {
                        floorVec[k] += alphaDown * (targetEnv - floorVec[k]);
                    } else if (!onsetActive && !swellingEntrance) {
                        const double effAlpha = (ultraClean && m > bgMeanMag * 6.0) ? 0.005 : baseAlphaUp;
                        floorVec[k] += effAlpha * (targetEnv - floorVec[k]);
                    }
                }
            }
        }

        // Reconstruct zero-phase whitened time-domain buffer:
        // Auto-bypasses broadband subtraction in quiet rooms / piezo while keeping stationary motor-line notches!
        double floorBandPow = 0.0;
        for (std::size_t k = bLow; k <= bHigh; ++k) {
            floorBandPow += floorVec[k] * floorVec[k];
        }
        const double floorTimeRms = std::sqrt((2.0 * floorBandPow) / (static_cast<double>(N) * static_cast<double>(W)));
        const double quietScale = strongMode
            ? std::clamp((floorTimeRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.38), 0.06, 1.0)
            : std::clamp((floorTimeRms - baseGate * 0.72) / std::max(1e-7, baseGate * 1.65), 0.06, 1.0);
        const double broadbandScale = (inputProfile == InputProfile::pickup)
            ? 0.06
            : quietScale;
        const double fullSubBeta = (inputProfile == InputProfile::pickup) ? 1.52 : (strongMode ? 1.78 : 1.52);
        const double minBroadbandG = strongMode ? 0.11 : 0.13;
        const double broadbandFloorG = 1.0 - broadbandScale * (1.0 - minBroadbandG);
        specRe_[0] = 0.0;
        specIm_[0] = 0.0;
        specRe_[half] = 0.0;
        specIm_[half] = 0.0;
        const double spurSubBeta = strongMode ? 1.78 : 1.52;
        for (std::size_t k = 1; k < half; ++k) {
            const double mag = powerScratch_[k];
            const double nbFloor = std::max({
                floorVec[k],
                floorVec[k - 1] * 0.78,
                (k + 1 <= half) ? floorVec[k + 1] * 0.78 : 0.0
            });
            double localBase = 1e30;
            bool anyBase = false;
            for (std::size_t d : {std::size_t(6), std::size_t(8), std::size_t(13), std::size_t(17)}) {
                if (k > d + 1) { localBase = std::min(localBase, floorVec[k - d]); anyBase = true; }
                if (k + d <= half) { localBase = std::min(localBase, floorVec[k + d]); anyBase = true; }
            }
            if (!anyBase) localBase = bgMeanMag;
            const bool isStationaryToneBin = (nbFloor > std::max(1e-12, localBase) * 1.95) &&
                                             (floorTimeRms > baseGate * 0.14 || nbFloor > bgMeanMag * 2.3);
            const double sub = isStationaryToneBin
                ? (spurSubBeta * nbFloor)
                : ((fullSubBeta * broadbandScale) * nbFloor);
            const double rawG = (mag > sub && mag > 1e-15) ? ((mag - sub) / mag) : 0.0;
            const double g = isStationaryToneBin ? rawG : std::max(broadbandFloorG, rawG);
            const double re = real_[k] * g;
            const double im = imag_[k] * g;
            // Conjugate spectrum for exact IFFT via forward fftTransform(N):
            specRe_[k] = re;
            specIm_[k] = -im;
            specRe_[N - k] = re;
            specIm_[N - k] = im;
        }
        for (std::size_t k = 0; k < N; ++k) {
            real_[reverse_[k]] = specRe_[k];
            imag_[reverse_[k]] = specIm_[k];
        }
        fftTransform(N);

        const double invN = 1.0 / static_cast<double>(N);
        double cleanMean = 0.0;
        for (std::size_t i = 0; i < W; ++i) {
            buf_[i] = real_[i] * invN;
            cleanMean += buf_[i];
        }
        cleanMean /= static_cast<double>(W);
        prefixSq_[0] = 0.0;
        for (std::size_t i = 0; i < W; ++i) {
            buf_[i] -= cleanMean;
            prefixSq_[i + 1] = prefixSq_[i] + buf_[i] * buf_[i];
        }
        if (prefixSq_[W] <= 1e-16) return out;

        // Forward FFT of clean finite-support buf_[0..W-1] for exact linear autocorrelation
        for (std::size_t i = 0; i < N; ++i) {
            real_[reverse_[i]] = (i < W) ? buf_[i] : 0.0;
            imag_[reverse_[i]] = 0.0;
        }
        fftTransform(N);
    } else {
        prefixSq_[0] = 0.0;
        for (std::size_t i = 0; i < W; ++i) {
            prefixSq_[i + 1] = prefixSq_[i] + buf_[i] * buf_[i];
        }
    }

    if (powerScratch_.size() < N) powerScratch_.resize(N, 0.0);
    for (std::size_t k = 0; k < N; ++k) {
        powerScratch_[k] = real_[k] * real_[k] + imag_[k] * imag_[k];
    }
    for (std::size_t k = 0; k < N; ++k) {
        real_[reverse_[k]] = powerScratch_[k];
        imag_[reverse_[k]] = 0.0;
    }
    fftTransform(N);

    const double effUpperHz = std::min(upperHz, std::min(1350.0, rate * 0.25));
    if (effUpperHz <= lowerHz * 1.02) return out;

    const std::size_t minLag = std::max<std::size_t>(4, static_cast<std::size_t>(std::floor(rate / effUpperHz)));
    const std::size_t maxLag = std::min<std::size_t>(
        (W * 3) / 4,
        static_cast<std::size_t>(std::ceil(rate / std::max(12.0, lowerHz * 0.92))) + 2
    );
    if (maxLag <= minLag + 2) return out;

    const double invN = 1.0 / static_cast<double>(N);
    const double totalSq = prefixSq_[W];
    nsdf_[0] = 1.0;
    for (std::size_t lag = 1; lag <= maxLag + 1 && lag < W; ++lag) {
        const double r = real_[lag] * invN;
        const double m = prefixSq_[W - lag] + (totalSq - prefixSq_[lag]);
        nsdf_[lag] = (m > 1e-18) ? std::clamp(2.0 * r / m, -1.0, 1.0) : 0.0;
    }

    // Extract positive-lobe Key Maxima after first zero crossing
    std::size_t lag = 1;
    while (lag <= maxLag && nsdf_[lag] > 0.0) ++lag;

    bool inPositiveLobe = false;
    std::size_t bestLagInLobe = 0;
    double bestValInLobe = -1.0;
    out.maxima.clear();

    for (; lag <= maxLag; ++lag) {
        const double v = nsdf_[lag];
        if (v > 0.0) {
            if (!inPositiveLobe) {
                inPositiveLobe = true;
                bestLagInLobe = lag;
                bestValInLobe = v;
            } else if (v > bestValInLobe) {
                bestLagInLobe = lag;
                bestValInLobe = v;
            }
        } else if (inPositiveLobe) {
            recordKeyMax(bestLagInLobe, minLag, maxLag, W, invN, totalSq, rate, out);
            inPositiveLobe = false;
        }
    }
    if (inPositiveLobe && bestLagInLobe > 0 && bestLagInLobe < maxLag &&
        nsdf_[bestLagInLobe] >= nsdf_[bestLagInLobe - 1] &&
        nsdf_[bestLagInLobe] >= nsdf_[bestLagInLobe + 1]) {
        recordKeyMax(bestLagInLobe, minLag, maxLag, W, invN, totalSq, rate, out);
    }

    if (out.maxima.empty()) return out;

    // First Key Maximum >= k * maxClarity (prevents sub-octave 2*T0 drops while locking onto true period T0)
    const double kThresh = out.maxClarity * 0.86;
    for (const auto& km : out.maxima) {
        if (km.clarity >= kThresh) {
            out.valid = true;
            out.hz = km.hz;
            out.clarity = km.clarity;
            break;
        }
    }
    return out;
}

double NsdfDetector::clarityNearHz(const NsdfResult& res, double targetHz, double maxCentsTol) const noexcept {
    double best = 0.0;
    for (const auto& km : res.maxima) {
        if (std::abs(cents(km.hz, targetHz)) <= maxCentsTol) {
            best = std::max(best, km.clarity);
        }
    }
    return best;
}

double NsdfDetector::retentionNearHz(const NsdfResult& res, double targetHz, double maxCentsTol) const noexcept {
    double best = -1.0;
    for (const auto& km : res.maxima) {
        if (std::abs(cents(km.hz, targetHz)) <= maxCentsTol) {
            best = std::max(best, km.periodRetention);
        }
    }
    return (best >= 0.0) ? best : 0.90;
}

void NsdfDetector::ensureBitReverse(std::size_t N) {
    if (activeN_ == N) return;
    activeN_ = N;
    reverse_[0] = 0;
    for (std::size_t i = 1; i < N; ++i) {
        reverse_[i] = (reverse_[i >> 1] >> 1) | ((i & 1) * (N / 2));
    }
}

void NsdfDetector::fftTransform(std::size_t N) {
    const std::size_t twiddleStride = fftCap_ / N;
    for (std::size_t span = 2; span <= N; span *= 2) {
        const std::size_t half = span / 2;
        const std::size_t step = (N / span) * twiddleStride;
        for (std::size_t start = 0; start < N; start += span) {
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

double NsdfDetector::evalNsdfAtLag(std::size_t W, double invN, double totalSq, double lagF) const noexcept {
    if (lagF < 1.0) return 1.0;
    const std::size_t idx = static_cast<std::size_t>(std::floor(lagF));
    if (idx + 1 >= W) return 0.0;
    const double frac = lagF - static_cast<double>(idx);
    const double m0 = prefixSq_[W - idx] + (totalSq - prefixSq_[idx]);
    const double n0 = (m0 > 1e-18) ? std::clamp(2.0 * (real_[idx] * invN) / m0, -1.0, 1.0) : 0.0;
    const double m1 = prefixSq_[W - (idx + 1)] + (totalSq - prefixSq_[idx + 1]);
    const double n1 = (m1 > 1e-18) ? std::clamp(2.0 * (real_[idx + 1] * invN) / m1, -1.0, 1.0) : 0.0;
    return (1.0 - frac) * n0 + frac * n1;
}

void NsdfDetector::recordKeyMax(std::size_t pk, std::size_t minLag, std::size_t maxLag,
                  std::size_t W, double invN, double totalSq,
                  double rate, NsdfResult& out) const {
    if (pk < minLag || pk > maxLag) return;
    const double y1 = nsdf_[pk - 1];
    const double y2 = nsdf_[pk];
    const double y3 = nsdf_[pk + 1];
    const double denom = y1 - 2.0 * y2 + y3;
    double delta = 0.0;
    double peakVal = y2;
    if (std::abs(denom) > 1e-12) {
        delta = std::clamp(0.5 * (y1 - y3) / denom, -0.5, 0.5);
        peakVal = std::clamp(y2 - 0.25 * (y1 - y3) * delta, 0.0, 1.0);
    }
    const double refinedLag = static_cast<double>(pk) + delta;
    if (refinedLag <= 0.0) return;
    const double hz = rate / refinedLag;

    const double rClamped = std::clamp(peakVal, 1e-4, 0.9995);
    const double hnrDb = 10.0 * std::log10(rClamped / (1.0 - rClamped));

    double retention = 0.95;
    const double lag2 = refinedLag * 2.0;
    if (lag2 + 2.0 < static_cast<double>((W * 7) / 8)) {
        const double n2 = std::max({
            evalNsdfAtLag(W, invN, totalSq, lag2 - 1.0),
            evalNsdfAtLag(W, invN, totalSq, lag2),
            evalNsdfAtLag(W, invN, totalSq, lag2 + 1.0)
        });
        retention = (peakVal > 0.05) ? std::clamp(n2 / peakVal, 0.0, 1.05) : 0.0;
    }
    out.maxima.push_back({refinedLag, hz, peakVal, hnrDb, retention});
    out.maxClarity = std::max(out.maxClarity, peakVal);
}

}  // namespace model110::detail
