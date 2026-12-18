#include "mono/treble_sidecar.hpp"

namespace model110::detail {

TrebleHarmonicSidecar::TrebleHarmonicSidecar() noexcept {
    for (std::size_t i = 0; i < kFftSize; ++i) {
        reverse_[i] = static_cast<std::uint16_t>((reverse_[i >> 1] >> 1) | ((i & 1u) * kHalfSize));
        window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(tau * static_cast<double>(i) / static_cast<double>(kFftSize)));
    }
    for (std::size_t i = 0; i < kHalfSize; ++i) {
        cosine_[i] = static_cast<float>(std::cos(-tau * static_cast<double>(i) / static_cast<double>(kFftSize)));
        sine_[i] = static_cast<float>(std::sin(-tau * static_cast<double>(i) / static_cast<double>(kFftSize)));
    }
    reset();
}

void TrebleHarmonicSidecar::reset() noexcept {
    previousRawEnd_ = 0;
    lastAnalysedRawEnd_ = 0;
    continuousHop_ = false;
    lastHopSamples_ = 0;
    amplitude_.fill(0.0f);
    phase_.fill(0.0f);
    previousPhase_.fill(0.0f);
    idleSpur_.fill(0.0f);
    spurDuty_.fill(0.0f);
}

bool TrebleHarmonicSidecar::isReadyFor(std::uint64_t syncRawEnd) const noexcept {
    return syncRawEnd != 0 && lastAnalysedRawEnd_ == syncRawEnd && maxScanBin_ > minScanBin_ + 8;
}

double TrebleHarmonicSidecar::maxTrebleAlphaB(double f0) noexcept {
    const double t = std::clamp((f0 - 1100.0) / 3100.0, 0.0, 1.0);
    return 3.0 + 13.5 * std::pow(t, 1.15);
}

void TrebleHarmonicSidecar::learnIdle(const std::array<float, rawRingSize>& rawRing,
               std::uint64_t syncRawEnd,
               double sampleRate) noexcept {
    if (sampleRate < 24000.0 || syncRawEnd < kFftSize) return;
    configureBand(sampleRate);
    if (maxScanBin_ <= minScanBin_ + 8) return;
    if (loadZeroMeanWindow(rawRing, syncRawEnd) < 0.25) return;
    transform();
    constexpr float scale = 4.0f / static_cast<float>(kFftSize);
    double powSum = 0.0;
    for (std::size_t k = minScanBin_; k <= maxScanBin_; ++k) {
        const float re = real_[k];
        const float im = imag_[k];
        const float a = std::sqrt(re * re + im * im) * scale;
        amplitude_[k] = a;
        powSum += static_cast<double>(a) * static_cast<double>(a);
    }
    if (std::sqrt(powSum / static_cast<double>(maxScanBin_ - minScanBin_ + 1)) < 1e-7) return;
    for (std::size_t k = minScanBin_ + 2; k + 2 <= maxScanBin_; ++k) {
        const float a = amplitude_[k];
        const float wingRef = median6(
            amplitude_[std::max(minScanBin_, k - 8)],
            amplitude_[std::max(minScanBin_, k - 6)],
            amplitude_[std::max(minScanBin_, k - 4)],
            amplitude_[std::min(maxScanBin_, k + 4)],
            amplitude_[std::min(maxScanBin_, k + 6)],
            amplitude_[std::min(maxScanBin_, k + 8)]);
        const bool narrowSpur = (a >= amplitude_[k - 1] && a > amplitude_[k + 1] &&
                                 a > std::max(1e-10f, wingRef) * 2.55f);
        idleSpur_[k] = 0.90f * idleSpur_[k] + (narrowSpur ? 0.10f : 0.0f);
        spurDuty_[k] = 0.92f * spurDuty_[k] + (narrowSpur ? 0.08f : 0.0f);
    }
}

void TrebleHarmonicSidecar::analyse(const std::array<float, rawRingSize>& rawRing,
             std::uint64_t syncRawEnd,
             double sampleRate,
             std::size_t nominalRawHop,
             double activeFreezeF0) noexcept {
    if (sampleRate < 24000.0 || syncRawEnd < kFftSize) return;
    if (lastAnalysedRawEnd_ == syncRawEnd && syncRawEnd != 0) return;
    configureBand(sampleRate);
    if (maxScanBin_ <= minScanBin_ + 8) return;
    if (loadZeroMeanWindow(rawRing, syncRawEnd) < 0.20) return;
    transform();

    const std::uint64_t rawHop = (previousRawEnd_ != 0 && syncRawEnd > previousRawEnd_)
        ? (syncRawEnd - previousRawEnd_)
        : 0;
    continuousHop_ = (rawHop > 0 && rawHop <= std::max<std::size_t>(kHalfSize, nominalRawHop * 2));
    lastHopSamples_ = continuousHop_ ? static_cast<std::size_t>(rawHop) : 0;

    constexpr float scale = 4.0f / static_cast<float>(kFftSize);
    for (std::size_t k = minScanBin_; k <= maxScanBin_; ++k) {
        previousPhase_[k] = phase_[k];
        const float re = real_[k];
        const float im = imag_[k];
        amplitude_[k] = std::sqrt(re * re + im * im) * scale;
        phase_[k] = std::atan2(im, re);
    }

    for (std::size_t k = minScanBin_ + 2; k + 2 <= maxScanBin_; ++k) {
        const double binHz = static_cast<double>(k) * currentBin_;
        bool nearFrozenHarmonic = false;
        if (activeFreezeF0 >= 1100.0) {
            for (int h = 2; h <= 5; ++h) {
                const double fh = activeFreezeF0 * static_cast<double>(h);
                if (binHz >= fh * 0.96 && binHz <= fh * 1.14) {
                    nearFrozenHarmonic = true;
                    break;
                }
            }
        }
        if (!nearFrozenHarmonic) {
            const float a = amplitude_[k];
            const float wingRef = median6(
                amplitude_[std::max(minScanBin_, k - 8)],
                amplitude_[std::max(minScanBin_, k - 6)],
                amplitude_[std::max(minScanBin_, k - 4)],
                amplitude_[std::min(maxScanBin_, k + 4)],
                amplitude_[std::min(maxScanBin_, k + 6)],
                amplitude_[std::min(maxScanBin_, k + 8)]);
            const bool narrowSpur = (a >= amplitude_[k - 1] && a > amplitude_[k + 1] &&
                                     a > std::max(1e-10f, wingRef) * 2.60f);
            spurDuty_[k] = 0.96f * spurDuty_[k] + (narrowSpur ? 0.04f : 0.0f);
        }
    }

    previousRawEnd_ = syncRawEnd;
    lastAnalysedRawEnd_ = syncRawEnd;
}

TrebleHarmonicSidecar::SidecarPeak TrebleHarmonicSidecar::findOvertone(double f0,
                         int order,
                         double minSnr,
                         double minSharpness,
                         double minAbsAmp) const noexcept {
    SidecarPeak best{};
    if (f0 <= 0.0 || order < 2 || maxScanBin_ <= minScanBin_ + 8) return best;
    const double maxAlpha = maxTrebleAlphaB(f0);
    const double cLo = -15.0;
    const double cHi = std::min(195.0, 18.0 + maxAlpha * static_cast<double>(order * order - 1));
    const double nominalHz = f0 * static_cast<double>(order);
    const double fLo = nominalHz * std::exp2(cLo / 1200.0);
    const double fHi = nominalHz * std::exp2(cHi / 1200.0);
    const double bandMinHz = std::max(4550.0, static_cast<double>(minScanBin_ + 2) * currentBin_);
    const double bandMaxHz = std::min(19000.0, static_cast<double>(maxScanBin_ - 3) * currentBin_);
    if (fHi < bandMinHz || fLo > bandMaxHz) return best;

    const std::size_t b0 = std::max(minScanBin_ + 2,
        static_cast<std::size_t>(std::floor(std::max(bandMinHz, fLo) / currentBin_)));
    const std::size_t b1 = std::min(maxScanBin_ - 3,
        static_cast<std::size_t>(std::ceil(std::min(bandMaxHz, fHi) / currentBin_)));
    if (b1 < b0) return best;

    for (std::size_t k = b0; k <= b1; ++k) {
        const double roughHz = static_cast<double>(k) * currentBin_;
        if (isStationarySpurBin(k, roughHz)) continue;
        const double a = static_cast<double>(amplitude_[k]);
        if (a < minAbsAmp || a < static_cast<double>(amplitude_[k - 1]) || a <= static_cast<double>(amplitude_[k + 1])) {
            continue;
        }

        std::array<double, 28> wings{};
        std::size_t wCnt = 0;
        const std::size_t lEnd = (k > minScanBin_ + 2) ? (k - 2) : minScanBin_;
        const std::size_t lBeg = (lEnd > minScanBin_ + 12) ? (lEnd - 12) : minScanBin_;
        for (std::size_t b = lBeg; b < lEnd && wCnt < wings.size(); ++b) {
            if (!isStationarySpurBin(b, static_cast<double>(b) * currentBin_)) {
                wings[wCnt++] = static_cast<double>(amplitude_[b]);
            }
        }
        const std::size_t rBeg = std::min(maxScanBin_, k + 3);
        const std::size_t rEnd = std::min(maxScanBin_, rBeg + 12);
        for (std::size_t b = rBeg; b <= rEnd && wCnt < wings.size(); ++b) {
            if (!isStationarySpurBin(b, static_cast<double>(b) * currentBin_)) {
                wings[wCnt++] = static_cast<double>(amplitude_[b]);
            }
        }
        if (wCnt < 8) continue;
        const std::size_t qIdx = (wCnt * 42) / 100;
        std::nth_element(wings.begin(), wings.begin() + static_cast<std::ptrdiff_t>(qIdx),
                         wings.begin() + static_cast<std::ptrdiff_t>(wCnt));
        const double localFloor = std::max(1e-9, wings[qIdx] * 1.201);

        const double aL = std::max(1e-12, static_cast<double>(amplitude_[k - 1]));
        const double aR = std::max(1e-12, static_cast<double>(amplitude_[k + 1]));
        const double left = std::log(aL / a);
        const double right = std::log(aR / a);
        const double denom = left + right;
        const double offset = (denom < -1e-12) ? std::clamp(0.5 * (left - right) / denom, -0.5, 0.5) : 0.0;
        const double trueAmp = a * std::exp(std::clamp(-0.25 * (left - right) * offset, 0.0, 0.45));
        const double snr = trueAmp / localFloor;
        if (snr < minSnr) continue;

        const double interpHz = (static_cast<double>(k) + offset) * currentBin_;
        double hz = interpHz;
        double coh = 0.64;
        if (continuousHop_ && lastHopSamples_ > 0) {
            const double curAng = static_cast<double>(phase_[k]) / tau;
            const double prevAng = static_cast<double>(previousPhase_[k]) / tau;
            const double advance = curAng - prevAng -
                static_cast<double>(k) * static_cast<double>(lastHopSamples_) / static_cast<double>(kFftSize);
            const double phaseHz = static_cast<double>(k) * currentBin_ +
                (advance - std::round(advance)) * currentRate_ / static_cast<double>(lastHopSamples_);
            const double errBins = std::abs(phaseHz - interpHz) / std::max(1e-9, currentBin_);
            coh = std::clamp(1.0 - errBins / 0.75, 0.08, 1.0);
            if (snr >= 5.0 && errBins < 0.55) {
                hz = phaseHz;
            }
        }

        const double dc = cents(hz, nominalHz);
        if (dc < cLo || dc > cHi) continue;

        const double curvScore = std::clamp((-denom - 0.38) / 0.84, 0.0, 1.0);
        const double sk2 = 0.5 * (static_cast<double>(amplitude_[k - 2]) + static_cast<double>(amplitude_[k + 2])) / a;
        const double skirtScore = std::clamp((0.36 - sk2) / 0.23, 0.0, 1.0);
        double sharp = std::clamp(0.54 * curvScore + 0.46 * skirtScore, 0.0, 1.0);
        if (sharp < minSharpness && snr >= 7.5 && k >= minScanBin_ + 5 && k + 5 <= maxScanBin_) {
            const double outer = 0.5 * (static_cast<double>(amplitude_[k - 4]) + static_cast<double>(amplitude_[k + 4])) / a;
            if (outer < 0.28) {
                sharp = std::max(sharp, std::clamp((0.36 - outer) / 0.24, 0.0, 0.82));
            }
        }
        if (sharp < minSharpness) continue;

        // Local +/-14-bin (~328 Hz) Wiener spectral flatness guard rejects broad sibilance/friction humps.
        const std::size_t nb0 = (k > minScanBin_ + 14) ? (k - 14) : minScanBin_;
        const std::size_t nb1 = std::min(maxScanBin_, k + 14);
        double logSum = 0.0;
        double arithSum = 0.0;
        std::size_t nbCnt = 0;
        for (std::size_t b = nb0; b <= nb1; ++b) {
            const double v = std::max(1e-12, static_cast<double>(amplitude_[b]));
            logSum += std::log(v);
            arithSum += v;
            ++nbCnt;
        }
        if (nbCnt >= 10) {
            const double locFlat = std::exp(logSum / static_cast<double>(nbCnt)) /
                                   std::max(1e-12, arithSum / static_cast<double>(nbCnt));
            if (locFlat >= 0.72) continue;
        }

        if (!best.valid || snr > best.snr) {
            best.valid = true;
            best.hz = hz;
            best.amplitude = trueAmp;
            best.snr = snr;
            best.coherence = coh;
            best.sharpness = sharp;
            best.stretchCents = dc;
            best.phaseRad = static_cast<double>(phase_[k]);
        }
    }
    return best;
}

TrebleHarmonicSidecar::VerifyResult TrebleHarmonicSidecar::verify(double f0,
                    double p0Snr,
                    double p0Amp,
                    bool hasMain2f) const noexcept {
    VerifyResult res{};
    if (f0 <= 1150.0 || maxScanBin_ <= minScanBin_ + 8) return res;
    const double minAbs = std::max(1e-8, p0Amp * 0.0010);
    res.h2 = findOvertone(f0, 2, 4.45, 0.53, minAbs);
    res.h3 = findOvertone(f0, 3, 4.20, 0.51, minAbs);
    res.h4 = findOvertone(f0, 4, 4.00, 0.51, minAbs);

    if (res.h2.valid && res.h3.valid && res.h3.stretchCents < res.h2.stretchCents - 12.0) {
        res.h3 = SidecarPeak{};
    }
    if (res.h3.valid && res.h4.valid && res.h4.stretchCents < res.h3.stretchCents - 14.0) {
        res.h4 = SidecarPeak{};
    }
    if (res.h2.valid && res.h4.valid && res.h4.stretchCents < res.h2.stretchCents - 12.0) {
        res.h4 = SidecarPeak{};
    }

    res.hitCount = (res.h2.valid ? 1 : 0) + (res.h3.valid ? 1 : 0) + (res.h4.valid ? 1 : 0);
    if (f0 >= 2300.0) {
        res.verified = res.h2.valid ||
                       (res.h3.valid && res.h4.valid) ||
                       (res.h3.valid && p0Snr >= 8.5 && res.h3.snr >= 5.2);
    } else {
        res.verified = (hasMain2f && (res.h3.valid || res.h4.valid)) ||
                       (res.h3.valid && res.h4.valid);
    }
    return res;
}

bool TrebleHarmonicSidecar::hasOddHarmonicEvidence(double fLo, double minAmp) const noexcept {
    if (fLo < 920.0 || maxScanBin_ <= minScanBin_ + 8) return false;
    const auto h3 = findOvertone(fLo, 3, 4.00, 0.50, minAmp);
    if (h3.valid) return true;
    const auto h5 = findOvertone(fLo, 5, 4.00, 0.50, minAmp);
    return h5.valid;
}

float TrebleHarmonicSidecar::median6(float a0, float a1, float a2, float a3, float a4, float a5) noexcept {
    std::array<float, 6> v{a0, a1, a2, a3, a4, a5};
    std::nth_element(v.begin(), v.begin() + 2, v.end());
    const float lo = v[2];
    std::nth_element(v.begin(), v.begin() + 3, v.end());
    return 0.5f * (lo + v[3]);
}

bool TrebleHarmonicSidecar::isStationarySpurBin(std::size_t k, double roughHz) const noexcept {
    if (k < minScanBin_ || k > maxScanBin_) return false;
    if (idleSpur_[k] >= 0.28f) return true;
    if (roughHz >= 13500.0 && spurDuty_[k] >= 0.34f) return true;
    if (k > minScanBin_ && idleSpur_[k - 1] >= 0.34f) return true;
    if (k + 1 <= maxScanBin_ && idleSpur_[k + 1] >= 0.34f) return true;
    return false;
}

void TrebleHarmonicSidecar::configureBand(double sampleRate) noexcept {
    currentRate_ = sampleRate;
    currentBin_ = sampleRate / static_cast<double>(kFftSize);
    const double maxHz = std::min(19200.0, sampleRate * 0.43);
    minScanBin_ = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::floor(4500.0 / currentBin_)), 4, kHalfSize - 4);
    maxScanBin_ = std::clamp<std::size_t>(
        static_cast<std::size_t>(std::ceil(maxHz / currentBin_)), minScanBin_, kHalfSize - 3);
}

double TrebleHarmonicSidecar::loadZeroMeanWindow(const std::array<float, rawRingSize>& rawRing,
                          std::uint64_t syncRawEnd) noexcept {
    std::size_t liveCount = 0;
    float sum = 0.0f;
    float liveWinSum = 0.0f;
    const std::size_t baseIdx = static_cast<std::size_t>((syncRawEnd - kFftSize) & (rawRingSize - 1));
    for (std::size_t i = 0; i < kFftSize; ++i) {
        const float s = rawRing[(baseIdx + i) & (rawRingSize - 1)];
        if (std::abs(s) > 5e-7f) {
            sum += s;
            liveWinSum += window_[i];
            ++liveCount;
        }
    }
    if (liveCount == 0) {
        real_.fill(0.0f);
        imag_.fill(0.0f);
        return 0.0;
    }
    const float mean = sum / static_cast<float>(liveCount);
    for (std::size_t i = 0; i < kFftSize; ++i) {
        const float s = rawRing[(baseIdx + i) & (rawRingSize - 1)];
        real_[reverse_[i]] = (s - mean) * window_[i];
        imag_[reverse_[i]] = 0.0f;
    }
    return std::clamp(static_cast<double>(liveWinSum) / (0.5 * static_cast<double>(kFftSize)), 0.0, 1.0);
}

void TrebleHarmonicSidecar::transform() noexcept {
    for (std::size_t span = 2; span <= kFftSize; span *= 2) {
        const std::size_t half = span / 2;
        const std::size_t step = kFftSize / span;
        for (std::size_t start = 0; start < kFftSize; start += span) {
            for (std::size_t j = 0; j < half; ++j) {
                const std::size_t a = start + j;
                const std::size_t b = a + half;
                const std::size_t k = j * step;
                const float re = real_[b] * cosine_[k] - imag_[b] * sine_[k];
                const float im = real_[b] * sine_[k] + imag_[b] * cosine_[k];
                real_[b] = real_[a] - re;
                imag_[b] = imag_[a] - im;
                real_[a] += re;
                imag_[a] += im;
            }
        }
    }
}

}  // namespace model110::detail
