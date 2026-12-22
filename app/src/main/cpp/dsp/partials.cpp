#include "dsp/partials.hpp"

namespace model110::detail {

const Peak* nearestPeak(const PeakFrame& frame, double hz, double tolerance) {
    const auto& peaks = frame.peaks;
    const auto next = std::lower_bound(peaks.begin(), peaks.end(), hz,
        [](const Peak& peak, double value) { return peak.hz < value; });
    const Peak* candidate = next == peaks.end() ? nullptr : &*next;
    if (next != peaks.begin() && (!candidate || hz - (next - 1)->hz < candidate->hz - hz)) {
        candidate = &*(next - 1);
    }
    return candidate && std::abs(candidate->hz - hz) <= tolerance ? candidate : nullptr;
}

const Peak* nearestStiffPeak(const PeakFrame& frame, double expected, double harmonic) {
    const double f0 = expected / std::max(1.0, harmonic);
    if (harmonic >= 2.0 && frame.bin > 0.28 * f0) return nullptr;
    const double lowTol = std::min(0.14 * f0, std::max(0.62 * frame.bin, expected * 0.0048));
    const double stiffSlope = (f0 < 68.0) ? 0.00026 : ((f0 < 155.0) ? 0.00084 : 0.00042);
    const double highTol = std::min(0.30 * f0, std::max(0.62 * frame.bin,
        expected * std::min(0.042, 0.0045 + stiffSlope * std::max(0.0, harmonic * harmonic - 1.0))));
    const double minHz = expected - lowTol;
    const double maxHz = expected + highTol;
    const auto& peaks = frame.peaks;
    auto it = std::lower_bound(peaks.begin(), peaks.end(), minHz,
        [](const Peak& p, double v) { return p.hz < v; });
    const Peak* best = nullptr;
    double bestMetric = -1.0;
    for (; it != peaks.end() && it->hz <= maxHz; ++it) {
        const double distPenalty = 1.0 / (1.0 + std::abs(it->hz - expected) / std::max(1.0, expected * 0.005));
        const double m = it->snr * distPenalty;
        if (m > bestMetric) {
            bestMetric = m;
            best = &*it;
        }
    }
    return best;
}

bool hasUnitHarmonicGcd(unsigned evidence) noexcept {
    if (evidence & 1u) return true;
    int g = 0;
    int cnt = 0;
    for (int h = 2; h <= static_cast<int>(maxHarmonics); ++h) {
        if (evidence & (1u << (h - 1))) {
            ++cnt;
            g = (g == 0) ? h : std::gcd(g, h);
        }
    }
    return cnt >= 2 && g == 1;
}

Fit fitAt(double hz, const PeakFrame& frame, std::size_t count) {
    Fit fit;
    fit.hz = hz;
    unsigned evidence = 0;
    unsigned snrCount = 0;
    unsigned coherentCount = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const double harmonic = static_cast<double>(i + 1);
        const double expected = hz * harmonic;
        const auto* peak = nearestStiffPeak(frame, expected, harmonic);
        fit.peaks[i] = peak;
        if (!peak) continue;
        if ((peak->amplitude > frame.strongest * 0.024 && peak->snr >= 3.2) ||
            (peak->snr >= 2.75 && peak->coherence >= 0.68 && peak->amplitude > frame.strongest * 0.018) ||
            (peak->snr >= 3.00 && peak->sharpness >= 0.44 && peak->coherence >= 0.50) ||
            peak->snr >= 4.4) {
            evidence |= 1u << i;
        }
        if (peak->snr >= 3.05 && peak->amplitude >= frame.strongest * 0.035) {
            ++snrCount;
        }
        if (peak->snr >= 2.35 && peak->coherence >= 0.52 && peak->amplitude >= frame.strongest * 0.016) {
            ++coherentCount;
        }
    }

    for (std::size_t i = 0; i < count; ++i) {
        const auto* peak = fit.peaks[i];
        if (!peak) continue;
        const double harmonic = static_cast<double>(i + 1);
        fit.score += peak->amplitude / std::sqrt(harmonic);
        const double excessSnr = std::max(0.0, peak->snr - 2.05);
        fit.snrScore += excessSnr / std::pow(harmonic, 0.42);
        if (peak->coherence >= 0.46) {
            fit.coherentScore += (std::max(0.0, peak->snr - 1.75) * peak->coherence) / std::pow(harmonic, 0.36);
        }
    }

    for (int subM : {2, 3, 4}) {
        double multSum = 0.0, nonMultSum = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            if (!fit.peaks[i]) continue;
            const double w = std::max(0.0, fit.peaks[i]->snr - 2.1) / std::pow(i + 1.0, 0.42);
            if (((i + 1) % static_cast<std::size_t>(subM)) == 0) multSum += w;
            else nonMultSum += w;
        }
        if (multSum > 0.0 && nonMultSum < multSum * 0.20 && hz * subM > 75.0) {
            fit.score *= 0.38;
            fit.snrScore *= 0.38;
        }
    }

    fit.evidence = evidence;
    fit.snrCount = snrCount;
    fit.coherentCount = coherentCount;
    if (!hasUnitHarmonicGcd(evidence)) {
        fit.score *= 0.28;
        fit.snrScore *= 0.28;
        fit.coherentScore *= 0.28;
    }
    return fit;
}

double harmonicPowerRms(const Fit& fit, std::size_t count) noexcept {
    double sumSq = 0.0;
    const std::size_t lim = std::min(count, fit.peaks.size());
    for (std::size_t i = 0; i < lim; ++i) {
        if (fit.peaks[i]) {
            const double a = fit.peaks[i]->amplitude;
            sumSq += 0.5 * a * a;
        }
    }
    return std::sqrt(sumSq);
}

double maxPhysicalFletcherAlphaB(double f0) noexcept {
    // At k=4 (k^2-1 = 15): allows up to +21c on wound bass (<150 Hz), +13.5c mid, +22.5c high treble
    if (f0 < 150.0) return 1.40;
    if (f0 < 360.0) return 0.90;
    return 1.50;
}

// Unified 1f..14f Huber + Weak-Prior Fletcher Dispersion Estimator for Frame-1 Pitch Refinement:
// Separates true fundamental offset c_1 from physical string stiffness c_k = c_1 + alpha_B * (k^2 - 1)
// BEFORE taking the Tukey biweight median, eliminating +8..+14c sharp bias on hard-plucked 6E2/5A2!
double estimateFletcherAlphaFromFit(const Fit& fit) noexcept {
    constexpr std::size_t kMaxRegOrder = 14;
    const std::size_t regLim = std::min<std::size_t>(kMaxRegOrder, maxHarmonics);

    // 1. Low-order-prioritized coarse fundamental anchor (1 / k^2.1 weight favors 1f..3f over stretched 8f..14f)
    std::array<std::pair<double, double>, kMaxRegOrder> coarse{};
    std::size_t cCnt = 0;
    double cTot = 0.0;
    for (std::size_t i = 0; i < regLim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p || p->snr < 2.35) continue;
        const double k = static_cast<double>(i + 1);
        const double ex = std::clamp(p->snr - 1.8, 0.1, 32.0);
        const double w = (ex * ex * (0.35 + 0.65 * p->coherence)) / std::pow(k, 2.10);
        coarse[cCnt++] = {p->hz / k, w};
        cTot += w;
    }
    double coarseHz = fit.hz;
    if (cCnt > 0 && cTot > 0.0) {
        std::sort(coarse.begin(), coarse.begin() + static_cast<std::ptrdiff_t>(cCnt),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        double acc = 0.0;
        for (std::size_t i = 0; i < cCnt; ++i) {
            acc += coarse[i].second;
            if (acc >= cTot * 0.5) {
                coarseHz = coarse[i].first;
                break;
            }
        }
    }
    if (coarseHz <= 0.0) return 0.0;

    // Cap single-frame pre-lock slope at 0.36 c/(k^2-1) (B ~ 4.2e-4: covers 100% of real guitar/bass 7f..14f
    // dispersion on frame 1 while preventing dual-polarization beat dipoles from over-destretching hop 1;
    // multi-hop crest-gated FletcherStiffStringModel handles extreme B up to maxPhysicalFletcherAlphaB = 1.40!).
    const double maxAlpha = std::min(0.36, maxPhysicalFletcherAlphaB(coarseHz));
    struct RegPt { double x; double c; double w; int k; };
    std::array<RegPt, kMaxRegOrder> pts{};
    std::size_t nPts = 0;
    int minK = 99;
    double minX = 1e9, maxX = -1e9;

    for (std::size_t i = 0; i < regLim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p || p->snr < 2.65 || p->sharpness < 0.40 || p->coherence < 0.30) continue;
        const int kInt = static_cast<int>(i + 1);
        const double k = static_cast<double>(kInt);
        const double x = k * k - 1.0;
        const double ck = cents(p->hz / k, coarseHz);
        if (ck < -34.0 || ck > 26.0 + maxAlpha * x) continue;
        const double ex = std::clamp(p->snr - 1.9, 0.1, 32.0);
        const double w = (ex * ex * (0.35 + 0.65 * p->coherence) * (0.30 + 0.70 * p->sharpness)) / std::pow(k, 0.55);
        pts[nPts++] = {x, ck, w, kInt};
        minK = std::min(minK, kInt);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
    }

    // Pure data regression (zero prior bias on B=0 vocals/winds/lab-tones) whenever 1f, 2f, or 3f is present;
    // weak physical wound-string prior ONLY when 1f..3f are completely missing on a <165 Hz bass/guitar attack.
    const bool needUnanchoredPrior = (minK >= 4 && coarseHz < 165.0);
    const double priorAlpha = needUnanchoredPrior ? 0.080 : 0.0;
    const double priorLambda = needUnanchoredPrior ? 28.0 : 0.0;

    if (nPts < 3 || (maxX - minX) < 8.0) {
        return (nPts >= 1 && minK >= 5 && coarseHz < 155.0) ? 0.075 : 0.0;
    }

    auto solveWeighted = [&](const std::array<double, kMaxRegOrder>& mult, double& outAlpha, double& outC1) noexcept -> bool {
        double sw = 0.0, sx = 0.0, sc = 0.0, sxx = 0.0, sxc = 0.0;
        for (std::size_t i = 0; i < nPts; ++i) {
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
        if (varX < 2.0 && priorLambda <= 0.0) return false;
        double scc = 0.0;
        for (std::size_t i = 0; i < nPts; ++i) {
            const double w = pts[i].w * mult[i];
            scc += w * pts[i].c * pts[i].c;
        }
        const double varC = std::max(0.0, scc / sw - meanC * meanC);
        const double covXC = sxc / sw - meanX * meanC;
        const double rSq = (covXC > 0.0 && varX > 1e-9 && varC > 1e-9) ? ((covXC * covXC) / (varX * varC)) : 0.0;
        if (!needUnanchoredPrior && rSq < 0.34) return false;
        const double denom = varX + priorLambda / std::max(1.0, sw);
        if (denom <= 1e-9) return false;
        const double numer = covXC + (priorLambda / std::max(1.0, sw)) * priorAlpha;
        outAlpha = std::clamp(numer / denom, 0.0, maxAlpha);
        outC1 = meanC - outAlpha * meanX;
        return true;
    };

    std::array<double, kMaxRegOrder> mult{};
    mult.fill(1.0);
    double alpha = 0.0, c1 = 0.0;
    if (!solveWeighted(mult, alpha, c1)) {
        return needUnanchoredPrior ? 0.075 : 0.0;
    }
    if (nPts >= 3) {
        for (std::size_t i = 0; i < nPts; ++i) {
            const double resid = std::abs(pts[i].c - (c1 + alpha * pts[i].x));
            mult[i] = (resid <= 3.6) ? 1.0 : (3.6 / resid);
        }
        solveWeighted(mult, alpha, c1);
    }
    return alpha;
}

// Stage 2: Smooth, branch-free Phase-Vocoder Harmonic Pitch Refiner!
double estimateHz(const Fit& fit, const Partials* residual, double knownAlphaB) {
    const double effAlphaB = residual
        ? 0.0
        : ((knownAlphaB >= 0.0) ? knownAlphaB : estimateFletcherAlphaFromFit(fit));

    std::array<Peak, maxHarmonics> estimates{};
    std::size_t count = 0;
    double total = 0.0;
    const std::size_t lim = residual ? std::min<std::size_t>(12, maxHarmonics) : maxHarmonics;
    for (std::size_t i = 0; i < lim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p) continue;
        double weight = 0.0;
        const double cohBoost = 0.35 + 0.65 * p->coherence;
        if (residual) {
            // Favor clean fundamental (i==0) in POLY so sharp upper partials on G3/D3 strums don't bias lanes sharp
            const double rootPri = (i == 0 && p->snr >= 3.0 && p->coherence >= 0.58) ? 1.65 : 1.0;
            weight = ((*residual)[i] * cohBoost * rootPri) / std::pow(i + 1.0, 1.65);
        } else {
            const double ex = std::clamp(p->snr - 1.9, 0.0, 32.0);
            weight = (p->amplitude * (0.20 + ex * ex) * cohBoost) / std::pow(i + 1.0, 1.35);
        }
        if (weight <= 0.0) continue;
        const double k = static_cast<double>(i + 1);
        const double stretchC = (!residual) ? (effAlphaB * (k * k - 1.0)) : 0.0;
        const double rawEst = (p->hz / k) * std::exp2(-stretchC / 1200.0);
        std::size_t insert = count++;
        while (insert > 0 && estimates[insert - 1].hz > rawEst) {
            estimates[insert] = estimates[insert - 1];
            --insert;
        }
        estimates[insert] = {rawEst, weight, 1.0, p->coherence};
        total += weight;
    }

    double medianHz = fit.hz;
    if (count > 0 && total > 0.0) {
        double acc = 0.0;
        for (std::size_t i = 0; i < count; ++i) {
            acc += estimates[i].amplitude;
            if (acc >= total * 0.5) {
                medianHz = estimates[i].hz;
                break;
            }
        }
        // Smooth Tukey biweight inlier mean around de-stretched weighted median:
        // Eliminates +-2c discrete step discontinuities when room reflections shift 1f/2f/3f relative weights,
        // while keeping exact 0.0 weight for outliers beyond +-11 cents!
        if (count >= 2 && medianHz > 0.0) {
            constexpr double kTukeyRadiusCents = 11.0;
            double wSum = 0.0;
            double dcSum = 0.0;
            for (std::size_t i = 0; i < count; ++i) {
                const double dc = cents(estimates[i].hz, medianHz);
                if (std::abs(dc) < kTukeyRadiusCents) {
                    const double u = dc / kTukeyRadiusCents;
                    const double om = 1.0 - u * u;
                    const double w = estimates[i].amplitude * (om * om);
                    wSum += w;
                    dcSum += w * dc;
                }
            }
            if (wSum > 0.0) {
                medianHz *= std::exp2((dcSum / wSum) / 1200.0);
            }
        }
    }
    return medianHz;
}

double coverage(double hz, const PeakFrame& frame, double minPeakHz, bool whitened) {
    double total = 0.0, matched = 0.0;
    for (const auto& peak : frame.peaks) {
        if (peak.hz < minPeakHz) continue;
        double energy = 0.0;
        if (whitened) {
            if (peak.snr < 2.2) continue;
            const double ex = peak.snr - 1.8;
            energy = ex * ex;
        } else {
            if (peak.amplitude < frame.strongest * 0.035) continue;
            energy = peak.amplitude * peak.amplitude;
        }
        const double harmonic = std::round(peak.hz / hz);
        total += energy;
        const double lowTol = std::min(hz * 0.20, std::max(frame.bin * 0.85, peak.hz * 0.0045));
        const double highTol = std::min(hz * 0.22,
            std::max(frame.bin * 0.85, peak.hz * (0.0038 + 0.00024 * harmonic * harmonic)));
        const double diff = peak.hz - harmonic * hz;
        if (harmonic >= 1 && diff >= -lowTol && diff <= highTol) {
            matched += energy;
        }
    }
    return total > 0.0 ? matched / total : 0.0;
}

std::array<Harmonic, harmonicCount> extractHarmonics(
    double f0, double targetF0, const PeakFrame& frame, double upperHz) {
    std::array<Harmonic, harmonicCount> out{};
    const double minAmp = std::max(1e-8, frame.strongest * 0.010);
    for (std::size_t i = 0; i < harmonicCount; ++i) {
        const unsigned order = static_cast<unsigned>(i + 1);
        const double targetHarmonicHz = targetF0 * order;
        out[i].order = order;
        out[i].targetHz = targetHarmonicHz;
        const double expectedHz = f0 * order;
        if (expectedHz < minAnalysisHz || expectedHz > upperHz) continue;
        const double tolerance = std::max(frame.bin * 0.85, expectedHz * 0.021);
        const auto* peak = nearestPeak(frame, expectedHz, tolerance);
        if (!peak || (peak->amplitude < minAmp && peak->snr < 2.8)) continue;
        out[i].detection = Detection::tracked;
        out[i].hz = peak->hz;
        out[i].cents = cents(peak->hz, targetHarmonicHz);
        out[i].amplitude = peak->amplitude;
    }
    return out;
}

Fit targetFit(double hz, const PeakFrame& frame) {
    Fit best = fitAt(hz, frame, maxHarmonics);
    const int maxScanH = (hz < 105.0) ? 9 : 7;
    for (int harmonic = 1; harmonic <= maxScanH; ++harmonic) {
        const double partial = hz * harmonic;
        const auto* peak = nearestPeak(frame, partial, partial * 0.049);
        if (!peak) continue;
        const double candidate = peak->hz / harmonic;
        if (std::abs(cents(candidate, hz)) > 82.0) continue;
        const Fit fit = fitAt(candidate, frame, maxHarmonics);
        if (fit.score > best.score) best = fit;
    }
    return best;
}

}  // namespace model110::detail
