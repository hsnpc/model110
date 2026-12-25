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

// Stage 2: Smooth, branch-free Phase-Vocoder Harmonic Pitch Refiner!
double estimateHz(const Fit& fit, const Partials& residual) {
    std::array<Peak, maxHarmonics> estimates{};
    std::size_t count = 0;
    double total = 0.0;
    const std::size_t lim = std::min<std::size_t>(12, maxHarmonics);
    for (std::size_t i = 0; i < lim; ++i) {
        const auto* p = fit.peaks[i];
        if (!p) continue;
        const double cohBoost = 0.35 + 0.65 * p->coherence;
        // Favor clean fundamental (i==0) in POLY so sharp upper partials on G3/D3 strums don't bias lanes sharp
        const double rootPri = (i == 0 && p->snr >= 3.0 && p->coherence >= 0.58) ? 1.65 : 1.0;
        const double weight = (residual[i] * cohBoost * rootPri) / std::pow(i + 1.0, 1.65);
        if (weight <= 0.0) continue;
        const double rawEst = p->hz / static_cast<double>(i + 1);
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
