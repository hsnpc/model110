#include "mono/stiffness.hpp"

namespace model110::detail {

void FletcherStiffStringModel::reset() noexcept {
    alphaB = 0.0;
    peakRms = 0.0;
    seeded = false;
}

double FletcherStiffStringModel::maxPhysicalAlphaB(double targetF0) noexcept {
    return maxPhysicalFletcherAlphaB(targetF0);
}

void FletcherStiffStringModel::update(double targetF0,
            const LockInStrobeBank& lockIn,
            const PeakFrame& peaks,
            double baseGate) noexcept {
    const double refF0 = (lockIn.isActive() && lockIn.maxConfidence() >= 0.46)
        ? lockIn.carrierF0()
        : targetF0;
    if (refF0 <= 0.0) return;
    peakRms = std::max(peakRms, peaks.spectralRms);
    const bool deep = (refF0 < 55.0);
    if (deep && lockIn.pegSlewStrength() >= 0.35) return;
    // Scale-invariant freeze once pluck decays >9 dB below its own peak (or near baseGate) so tail beating never inflates alpha_B!
    if (seeded && (peaks.spectralRms < baseGate * (deep ? 0.85 : 1.85) ||
                   peaks.spectralRms < peakRms * (deep ? 0.16 : 0.36))) return;
    if (!seeded && peaks.spectralRms < baseGate * 1.25 && lockIn.maxConfidence() < 0.62) return;

    constexpr std::size_t kMaxFletcherOrder = 14;
    const double maxAlpha = maxPhysicalAlphaB(refF0);
    struct Pt { double x; double c; double w; bool fromPll; };
    std::array<Pt, kMaxFletcherOrder> pts{};
    std::size_t nPartials = 0;
    std::size_t nPllPartials = 0;
    double minX = 1e9, maxX = -1e9;

    // Below 26 Hz (ultra-long window), use a single spectral frame so PLL vs FFT window-age mismatch never mimics stiffness.
    const bool spectrumOnly = (refF0 < subLowWindowHz);
    for (std::size_t m = 0; m < kMaxFletcherOrder; ++m) {
        const double k = static_cast<double>(m + 1);
        const double x = k * k - 1.0;
        const double expected = refF0 * k;
        double measC = 0.0;
        double w = 0.0;
        bool fromPll = false;

        if (!spectrumOnly && m < LockInStrobeBank::kTrackHarmonics && lockIn.isActive() &&
            lockIn.trackConfidence(m) >= 0.56 && (lockIn.trackAtCrest(m) || (deep && lockIn.trackCnr(m) >= 6.0)) &&
            lockIn.trackMagnitude(m) >= baseGate * 0.40) {
            measC = cents(lockIn.trackHz(m), expected);
            const double conf = lockIn.trackConfidence(m);
            w = (conf * conf) * lockIn.trackMagnitude(m) / std::pow(k, 0.35);
            fromPll = true;
        } else {
            const auto* pk = nearestStiffPeak(peaks, expected, k);
            if (pk && pk->snr >= 5.20 && pk->coherence >= 0.54 && pk->sharpness >= 0.55) {
                measC = cents(pk->hz, expected);
                w = (pk->amplitude * 0.60) * pk->coherence / std::pow(k, 0.48);
            }
        }

        if (w <= 1e-12 || measC < -34.0 || measC > 30.0 + maxAlpha * x) continue;
        pts[nPartials++] = {x, measC, w, fromPll};
        if (fromPll) ++nPllPartials;
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
    }

    if (nPartials < 2 || (nPartials == 2 && nPllPartials < 2) || (maxX - minX) < 3.0) return;

    auto fitPass = [&](const std::array<double, kMaxFletcherOrder>& mult,
                       double& outSlope, double& outIntercept, double& outRSq) noexcept -> bool {
        double sw = 0.0, sx = 0.0, sc = 0.0, sxx = 0.0, sxc = 0.0;
        for (std::size_t i = 0; i < nPartials; ++i) {
            const double w = pts[i].w * mult[i];
            sw  += w;
            sx  += w * pts[i].x;
            sc  += w * pts[i].c;
            sxx += w * pts[i].x * pts[i].x;
            sxc += w * pts[i].x * pts[i].c;
        }
        if (sw <= 1e-12) return false;
        const double meanX = sx / sw;
        const double meanC = sc / sw;
        const double varX = sxx / sw - meanX * meanX;
        if (varX < 2.0) return false;
        const double covXC = sxc / sw - meanX * meanC;
        const double ridge = (nPartials == 2) ? 12.0 : 3.0;
        outSlope = std::clamp(covXC / (varX + ridge), 0.0, maxAlpha);
        outIntercept = meanC - outSlope * meanX;
        double ssTot = 0.0, ssRes = 0.0;
        for (std::size_t i = 0; i < nPartials; ++i) {
            const double w = pts[i].w * mult[i];
            const double dTot = pts[i].c - meanC;
            const double dRes = pts[i].c - (outIntercept + outSlope * pts[i].x);
            ssTot += w * dTot * dTot;
            ssRes += w * dRes * dRes;
        }
        outRSq = (ssTot > 1e-9) ? (1.0 - ssRes / ssTot) : 1.0;
        return true;
    };

    std::array<double, kMaxFletcherOrder> mult{};
    mult.fill(1.0);
    double instAlpha = 0.0, c1 = 0.0, rSq = 0.0;
    if (!fitPass(mult, instAlpha, c1, rSq)) return;
    if (nPartials >= 3) {
        for (std::size_t i = 0; i < nPartials; ++i) {
            const double resid = std::abs(pts[i].c - (c1 + instAlpha * pts[i].x));
            mult[i] = (resid <= 3.5) ? 1.0 : (3.5 / resid);
        }
        fitPass(mult, instAlpha, c1, rSq);
        if (deep && (rSq < 0.78 || nPartials < 4)) instAlpha = 0.0;
        else if (instAlpha > 0.22 && rSq < 0.34) return;
    }
    if (deep && nPartials < 3) return;
    alphaB = seeded ? (0.80 * alphaB + 0.20 * instAlpha) : instAlpha;
    seeded = true;
}

double FletcherStiffStringModel::stretchAtOrder(std::size_t harmonicIdx) const noexcept {
    const double k = static_cast<double>(harmonicIdx + 1);
    return alphaB * (k * k - 1.0);
}

}  // namespace model110::detail
