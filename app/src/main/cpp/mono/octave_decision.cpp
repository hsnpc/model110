#include "mono/mono_engine.hpp"

namespace model110::detail {

double MonoEngine::freshLowerSeries(const PeakFrame& fast, const PeakFrame& slow,
                               const Peak& high, double activeHz) noexcept {
    if (activeHz >= 860.0) return 0.0;
    for (int n = 10; n >= 2; --n) {
        const double root = high.hz / static_cast<double>(n);
        if (root < 90.0 || root > 1150.0 || std::abs(cents(root, activeHz)) < 68.0 ||
            CausalPitchHmm::isUpperIntegerOvertone(root, activeHz)) continue;
        auto fresh = [&](int h) noexcept {
            const double hz = h * root;
            const double nearOld = std::max(1.0, std::round(hz / activeHz)) * activeHz;
            if (std::abs(cents(hz, nearOld)) < 42.0) return false;
            const auto* p = nearestPeak(fast, hz, std::max(fast.bin * 0.85, hz * 0.016));
            return p && p->snr >= 3.0 && p->sharpness >= 0.40 &&
                p->amplitude >= std::max(high.amplitude * (h == 1 ? 0.065 : 0.16),
                                         slow.cleanAmpNearHz(hz) * 1.24);
        };
        if (!fresh(1)) continue;
        for (int h = 2; h <= 6; ++h) {
            if (h % n != 0 && fresh(h)) return root;
        }
    }
    return 0.0;
}

bool MonoEngine::isIsolatedWoodenActionKnock(const PeakFrame& pf,
                                        const PeakFrame* altPf,
                                        double pkHz,
                                        double candTrebleHz) noexcept {
    if (candTrebleHz < 1850.0 || pkHz < 360.0 || pkHz > 1145.0 || pkHz >= candTrebleHz * 0.48) {
        return false;
    }
    for (int k : {2, 3}) {
        if (std::abs(cents(candTrebleHz, pkHz * static_cast<double>(k))) <= 46.0) {
            return false;
        }
    }
    if (pkHz < 850.0 && std::abs(cents(candTrebleHz, pkHz * 4.0)) <= 42.0) {
        const double lowThud = pf.bandCleanRms(68.0, 260.0);
        const double pkAmp = std::max(1e-9, pf.cleanAmpNearHz(pkHz));
        if (lowThud < pkAmp * 0.45) {
            return false;
        }
    }
    auto hasHarmIn = [&](const PeakFrame& f, double hHz) noexcept -> bool {
        if (hHz >= 4780.0 || std::abs(cents(hHz, candTrebleHz)) <= 55.0) return false;
        const auto* ph = nearestPeak(f, hHz, std::max(f.bin * 1.25, hHz * 0.022));
        return (ph && ph->snr >= 2.65 && ph->sharpness >= 0.38);
    };
    if (hasHarmIn(pf, pkHz * 2.0) || hasHarmIn(pf, pkHz * 3.0)) return false;
    if (altPf && (hasHarmIn(*altPf, pkHz * 2.0) || hasHarmIn(*altPf, pkHz * 3.0))) return false;

    const PeakFrame& checkPf = altPf ? *altPf : pf;
    for (int divM = 2; divM <= 7; ++divM) {
        const double f0 = pkHz / static_cast<double>(divM);
        if (f0 < 60.0) break;
        if (f0 > 480.0) continue;
        int sibHits = 0;
        for (int m = 1; m <= 6; ++m) {
            if (m == divM) continue;
            const double fm = f0 * static_cast<double>(m);
            const auto* pm = nearestPeak(checkPf, fm, std::max(checkPf.bin * 1.15, fm * 0.020));
            if (pm && pm->snr >= 2.75 && pm->sharpness >= 0.38) {
                if (++sibHits >= 2) return false;
            }
        }
    }
    return true;
}

double MonoEngine::resolvedLowLadder(const PeakFrame& pf) noexcept {
    for (const auto& root : pf.peaks) {
        if (root.hz > 1150.0) break;
        if (root.hz < 4.0 * pf.bin || root.snr < 3.25 ||
            (root.sharpness < 0.30 && root.snr < 8.0) ||
            root.amplitude < pf.strongest * 0.075) continue;
        int hits = 1;
        // Refit the spacing as each order arrives. Multiplying the
        // short-window 1f bin error by k loses valid 4f..7f peaks.
        double sumKF = root.hz, sumKK = 1.0;
        for (int k = 2; k <= 7; ++k) {
            const double expected = k * (sumKF / sumKK);
            const auto* pk = nearestPeak(pf, expected, std::max(0.90 * pf.bin, 0.009 * expected));
            if (pk && pk->snr >= 3.0 && (pk->sharpness >= 0.28 || pk->snr >= 8.0 ||
                (pk->coherence >= 0.75 && pk->sharpness >= 0.20)) &&
                pk->amplitude >= std::max(pf.strongest * 0.025, root.amplitude * 0.07)) {
                sumKF += k * pk->hz;
                sumKK += k * k;
                if (++hits >= 5 || (hits == 4 && root.hz >= 880.0)) return sumKF / sumKK;
            } else if (k <= 3) break;
        }
    }
    return 0.0;
}

bool MonoEngine::hasIndependentLowerNote(const PeakFrame& pf, double f0, const Peak& upper) noexcept {
    const auto order = static_cast<int>(std::lround(upper.hz / f0));
    if (order < 2) return true;
    int independent = 0;
    for (int k = 1; k <= 7; ++k) {
        if (k % order == 0) continue;
        const auto* p = nearestStiffPeak(pf, k * f0, k);
        if (!p || p->snr < 3.5 || p->sharpness < 0.38 ||
            p->amplitude < upper.amplitude * 0.08) continue;
        if (k == 1 && p->amplitude >= upper.amplitude * 0.62 && p->snr >= 5.0)
            return true;
        if (++independent >= 2) return true;
    }
    return false;
}

namespace {

// In a single-source amplitude swell the phase of 2f follows twice
// the phase of 1f. Compare the relative phase before and after the
// rise. A fresh octave can coincide in frequency but start a new cycle.
bool phaseLinkedOctave(const FrontEnd& input, double hz) noexcept {
    // Separate Hann tapers reject the dominant 2f when measuring 1f.
    constexpr auto n = shortSize / 2;
    if (input.end_ < 4 * n) return false;
    const double c = std::cos(tau * hz / input.rate_);
    const double s = std::sin(tau * hz / input.rate_);
    const double cw = 2.0 * std::cos(tau / n);
    struct Phase { double x, y, rootPower, upperPower; };
    const auto measure = [&](std::uint64_t start) {
        double w0 = 1.0, w1 = cw * 0.5, re = 1.0, im = 0.0;
        double x = 0.0, y = 0.0, a = 0.0, b = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double v = (1.0 - w0) * input.ring_[(start + i) & (ringSize - 1)];
            x += v * re;
            y += v * im;
            a += v * (re * re - im * im);
            b += v * (2.0 * re * im);
            const double next = re * c - im * s;
            im = im * c + re * s;
            re = next;
            const double w = cw * w0 - w1;
            w1 = w0;
            w0 = w;
        }
        // z2 times the complex conjugate of z1 squared.
        const double u = x * x - y * y, v = 2 * x * y;
        return Phase{a * u + b * v, b * u - a * v, x * x + y * y, a * a + b * b};
    };
    const auto then = measure(input.end_ - 4 * n);
    const auto now = measure(input.end_ - n);
    // An absent pre-existing partial has no reliable reference phase.
    if (then.rootPower <= 0.0 || then.upperPower < 0.0004 * then.rootPower ||
        now.rootPower < 0.78 * then.rootPower) return false;
    const double dot = now.x * then.x + now.y * then.y;
    const double cross = now.x * then.y - now.y * then.x;
    // A positive projection within eight degrees preserves relative phase.
    return std::abs(cross) < 0.14 * dot;
}

// A dominant partial of a real bass can carry almost all the energy.
// Recover an upper series only if the waveform period, measured root
// and several distinct partials agree, with no coherent lower family.
const Peak* dividedSeries(const HopEvidence& hop, const NsdfResult& nsdf, double low,
                          bool continuing) noexcept {
    if (!hop.subBassPeaks || !nsdf.valid || nsdf.clarity < (continuing ? 0.84 : 0.86) ||
        std::abs(cents(nsdf.hz, low * 3.0)) > 28.0) return nullptr;
    const auto& mid = hop.peaks;
    const auto& slow = *hop.subBassPeaks;
    const auto* root = nearestPeak(mid, nsdf.hz, nsdf.hz * 0.009);
    if (!root || root->snr < 7.0 || root->coherence < 0.55 ||
        root->amplitude < std::max(0.65 * mid.strongest, 4.0 * hop.baseGate)) return nullptr;
    const auto* prior = nearestPeak(slow, root->hz, root->hz * 0.010);
    const auto* recent = hop.shortTreblePeaks
        ? nearestPeak(*hop.shortTreblePeaks, root->hz, root->hz * 0.012) : nullptr;
    const bool early = recent && recent->snr >= 7.0 && recent->coherence > 0.68 &&
                       recent->amplitude >= 0.48 * hop.shortTreblePeaks->strongest;
    const auto* slowSecond = prior ? nearestPeak(slow, 2.0 * prior->hz, prior->hz * 0.016) : nullptr;
    const bool pair = slowSecond && slowSecond->snr >= 5.0 && slowSecond->amplitude >= 0.25 * slow.strongest;
    if (!early && (!prior || prior->amplitude < slow.strongest * 0.24 ||
        (prior->snr < 4.0 && !(pair && root->snr > 12.0 && nsdf.clarity >= 0.90))))
        return nullptr;

    const double f = root->hz / 3.0;
    const auto supported = [&](const PeakFrame& bank, double hz, double threshold) {
        const auto* p = nearestPeak(bank, hz, std::max(0.42 * bank.bin, hz * 0.010));
        return p && p->snr >= 3.0 && p->sharpness >= 0.32 &&
               p->amplitude > threshold * bank.strongest;
    };
    // Off-grid resonances in one short window do not by themselves
    // support a bass. Retain quiet nonshared modes in the longer window.
    for (int k : {1, 2, 4, 5, 7, 8, 10, 11}) {
        const double floor = (k == 1) ? 0.055 : 0.10;
        if (supported(slow, f * k, floor) || supported(mid, f * k, floor * 2.0) ||
            (supported(mid, f * k, floor * 0.65) && supported(slow, f * k, floor * 0.50)))
            return nullptr;
    }
    int count = 0;
    for (int k = 2; k <= 5; ++k) {
        const double threshold = continuing ? 0.040 : 0.10;
        if (supported(mid, root->hz * k, threshold) ||
            (prior && supported(slow, prior->hz * k, threshold))) ++count;
        else if (k == 2 && !early) return nullptr;
    }
    // On quiet tails the slow bank retains a clean octave pair. Permit
    // it only on an uninterrupted recovery with a strong waveform period.
    if (continuing && pair && prior && prior->coherence >= 0.70 && count > 0 &&
        nsdf.clarity > 0.94 && root->snr > 16.0) return root;
    return count >= (continuing ? 2 : 3) ? root : nullptr;
}

// The adaptive floor can erase a decaying root before its upper
// partials. Use a Goertzel recurrence to measure the raw Hann-windowed
// response at one frequency. The main lobe and its flanks are checked
// only after the two upper modes and the contested output agree.
double ringAmplitude(const FrontEnd& input, double hz) noexcept {
    constexpr auto n = middleSize;
    if (input.end_ < n) return 0.0;
    const double c = 2.0 * std::cos(tau * hz / input.rate_);
    const double cw = 2.0 * std::cos(tau / n);
    double v0 = 0.0, v1 = 0.0, w0 = 1.0, w1 = cw * 0.5;
    for (std::size_t j = 0; j < n; ++j) {
        const double x = input.ring_[(input.end_ - n + j) & (ringSize - 1)];
        const double v = (1.0 - w0) * x + c * v0 - v1;
        v1 = v0;
        v0 = v;
        const double w = cw * w0 - w1;
        w1 = w0;
        w0 = w;
    }
    return 2.0 * std::sqrt(std::max(0.0, v0*v0 + v1*v1 - c*v0*v1)) / n;
}

double fadingSeries(const FrontEnd& input, const HopEvidence& hop, const NsdfResult& nsdf,
                    double high, bool continuing) noexcept {
    if (!hop.shortTreblePeaks) return 0.0;
    const auto& mid = hop.peaks;
    const auto& fast = *hop.shortTreblePeaks;
    const auto* fourth = nearestPeak(mid, high, high * 0.018);
    if (!fourth || fourth->snr < (continuing ? 2.5 : 4.0) ||
        fourth->amplitude < std::max(0.20 * mid.strongest, 3.0 * hop.baseGate)) return 0.0;
    const double line = fourth->hz;
    const auto* third = nearestPeak(mid, 0.75 * line, 0.006 * line);
    if (!third || third->snr < (continuing ? 1.2 : 3.0) ||
        third->coherence < (continuing ? 0.50 : 0.70) ||
        third->amplitude < fourth->amplitude * 0.22) return 0.0;
    const double spread = cents(line * 0.75, third->hz);
    if (spread < (continuing ? -3.0 : 1.0) || spread > 10.0) return 0.0;
    // A separate rising upper attack or its own partials defeat this repair.
    const auto* attack = nearestPeak(fast, line, 0.012 * line);
    if (attack && attack->amplitude > fourth->amplitude * 1.45) return 0.0;
    for (int k : {2, 3}) {
        for (const auto* bank : {&mid, &fast}) {
            const auto* upper = nearestPeak(*bank, k * line, k * line * 0.012);
            if (upper && upper->snr > 3.0 && upper->amplitude > fourth->amplitude * 0.06)
                return 0.0;
        }
    }
    // Fit f_k/k = f_1 * exp2(b * (k*k-1) / 1200) to the two modes.
    // The third is stretched by 8b, the fourth by 15b. A noisy
    // difference between modes must not extrapolate an arbitrary root.
    const double stretch = std::clamp(spread, 0.0, 6.0) / (15.0 - 8.0);
    const double f = third->hz / 3.0 * std::exp2(-8.0 * stretch / 1200.0);
    const double level = ringAmplitude(input, f);
    if (level < std::max(hop.baseGate, fourth->amplitude * (continuing ? 0.08 : 0.18))) return 0.0;
    const bool periodic = nsdf.valid && nsdf.clarity >= 0.72 && std::abs(cents(nsdf.hz, f)) < 18.0;
    const double spacing = 2.0 * input.rate_ / middleSize;
    const double side = std::max(ringAmplitude(input, f - spacing),
                                 ringAmplitude(input, f + spacing));
    if (level < side * (continuing ? 0.35 : (periodic ? 0.60 : 1.20))) return 0.0;
    return f;
}

// Check a short, dominant resonance independently of the long window.
// Its higher modes may be inharmonic. Veto lower harmonic spacing and
// defer to an existing same-register candidate.
static const Peak* isolatedResonance(const HopEvidence& hop, const NsdfResult& nsdf) noexcept {
    const auto& sh = *hop.shortTreblePeaks;
    const auto it = std::max_element(sh.peaks.begin(), sh.peaks.end(),
        [](const Peak& a, const Peak& b) { return a.amplitude < b.amplitude; });
    if (it == sh.peaks.end() || it->hz < 220.0 || it->hz > 1150.0 ||
        it->snr < 9.0 || it->sharpness < 0.65 || it->coherence < 0.82 ||
        sh.bgNoiseRatio > 0.14 || it->amplitude < sh.rawSpectralRms ||
        it->amplitude < 3.0 * hop.baseGate) return nullptr;
    const double f = it->hz, a = it->amplitude;
    if (nsdf.valid && nsdf.clarity >= 0.55 && nsdf.hz < f * 0.76 &&
        CausalPitchHmm::isUpperIntegerOvertone(f, nsdf.hz)) return nullptr;
    if (sh.bandCleanRms(38.0, f * 0.80) > a * 0.13 ||
        sh.bandCleanRms(1.20 * f, hop.upperHz) > a * 0.62) return nullptr;
    for (const auto& c : hop.stateObs)
        if (c.valid && c.hz < f * 1.15 && c.score >= 1.3) return nullptr;
    for (const auto& p : sh.peaks) {
        if (p.snr < 3.0 || p.amplitude < a * 0.018) continue;
        if (p.hz < f * 0.84 && CausalPitchHmm::isUpperIntegerOvertone(f, p.hz))
            return nullptr;
        if (p.hz > 1.18 * f && p.hz < 2.65 * f &&
            std::abs(p.hz / f - 2.0) > 0.09) return nullptr;
    }
    return &*it;
}

// Verify a putative lower family with raw, non-overlapping measurements.
// The stationary floor can erase a sustained 1f from the long spectrum,
// so an absent spectral candidate is not by itself a veto.
struct Carrier {
    double level = 0.0, re = 0.0, im = 0.0;
};

Carrier windowedLine(const FrontEnd& in, double hz, unsigned age) noexcept {
    const auto n = 3 * in.hop_;
    const auto start = in.end_ - n * (age + 1);
    const double c = std::cos(tau * hz / in.rate_), s = std::sin(tau * hz / in.rate_);
    const double w = 2.0 * std::cos(tau / n);
    double re = 1.0, im = 0.0, x = 0.0, y = 0.0, h = 1.0, last = 0.5 * w;
    for (std::size_t j = 0; j < n; ++j) {
        const double v = in.ring_[(start + j) & (ringSize - 1)] * (1.0 - h);
        x += re * v;
        y += im * v;
        const double a = re * c + im * s;
        im = im * c - re * s;
        re = a;
        const double next = w * h - last;
        last = h;
        h = next;
    }
    return {2.0 * std::hypot(x, y) / n, x, y};
}

double measuredLower(const FrontEnd& in, const HopEvidence& hop, const NsdfResult& nsdf,
                     double upper, double prior, double rms) noexcept {
    if (!hop.shortTreblePeaks || in.end_ < 9 * in.hop_ || hop.confirmedTrebleRestrike ||
        hop.semitoneSwitchOnset || rms <= hop.baseGate || upper < 200.0) return 0.0;
    const auto& sh = *hop.shortTreblePeaks;
    const double step = in.rate_ / (3.0 * in.hop_);
    for (int order : {2, 3}) {
        const double f = upper / order;
        if (f < 6.0 * step) break;
        const bool known = prior > 0.0 && std::abs(cents(f, prior)) < 18.0;
        const bool period = nsdf.valid && nsdf.clarity >= 0.82 && std::abs(cents(f, nsdf.hz)) < 15.0;
        if (order == 2 && (!known || !period || nsdf.clarity < 0.94)) continue;
        const auto* first = nearestPeak(sh, f, std::min(0.020 * f, 0.6 * step));
        if (!first || first->amplitude < rms * (known ? 0.06 : 0.12)) continue;
        const auto root = windowedLine(in, f, 0);
        const auto old = windowedLine(in, f, 1);
        const auto prev = windowedLine(in, f, 2);
        if (root.level < rms * (known ? 0.08 : 0.23) || old.level < rms * 0.10 ||
            prev.level < rms * 0.10) continue;
        // After a new attack the earlier root may still be ringing.
        // Require it to remain dominant on both sides of the rise.
        if (hop.onsetActive && (root.level < rms || old.level < rms)) continue;
        const auto upperNow = windowedLine(in, upper, 0);
        const auto upperOld = windowedLine(in, upper, 1);
        const auto upperPast = windowedLine(in, upper, 2);
        if (upperNow.level < 0.025 * rms || upperOld.level < 0.025 * rms ||
            upperNow.level > 2.0 * std::max(upperPast.level, upperOld.level) ||
            std::hypot(root.level, upperNow.level) > 1.12 * std::max(std::hypot(old.level, upperOld.level),
                                                                    std::hypot(prev.level, upperPast.level))) continue;
        const double pair = (order == 2 ? 3 : 2) * f;
        if (pair >= in.rate_ * 0.43) continue;
        const double sibling = windowedLine(in, pair, 0).level;
        const double oldSibling = windowedLine(in, pair, 1).level;
        // A new high note can bring an independent octave pair.
        const bool audible = upper * 2.0 < in.rate_ * 0.43;
        const double doubleLevel = audible ? windowedLine(in, upper * 2.0, 0).level : 0.0;
        if (order == 2) {
            if (sibling < rms * 0.018 || oldSibling < rms * 0.018 || !audible ||
                doubleLevel > 0.075 * upperNow.level) continue;
            const auto* line = nearestPeak(hop.peaks, f, 0.007 * f);
            if (line && line->snr >= 8.0 && line->amplitude >= 0.28 * rms &&
                std::abs(cents(line->hz, nsdf.hz)) < 9.0) return line->hz;
        } else {
            if (doubleLevel > 0.10 * upperNow.level &&
                windowedLine(in, upper * 2.0, 2).level < 0.06 * upperPast.level) continue;
            const bool strongRoot = root.level >= 1.05 * rms && old.level > 1.00 * rms &&
                                    upperNow.level < 0.50 * root.level && upperOld.level < 0.55 * old.level;
            if ((sibling < rms * 0.075 || oldSibling < rms * 0.075) && !strongRoot) continue;
            if (!period && !known && !strongRoot) continue;
            if (!audible && !period && !known) continue;
        }
        const auto shift = [&](const Carrier& a, const Carrier& b) {
            const double phase = std::atan2(a.im * b.re - a.re * b.im, a.re * b.re + a.im * b.im);
            return step * std::remainder(phase / tau - f / step, 1.0);
        };
        const double latest = shift(root, old);
        const double previous = shift(old, prev);
        if (std::abs(cents(f + latest, f + previous)) < 6.0 &&
            std::abs(cents(f + latest, f)) < 12.0 &&
            std::abs(cents(f + latest, first->hz)) < 14.0)
            return f + 0.5 * (latest + previous);
    }
    return 0.0;
}

}  // namespace

// A short, bright pluck can put most of its energy into 3f while the
// lower candidates fall through the acquisition gates. Check the actual
// decision, so a successful lower track (including its beat handling)
// passes through untouched. Do not feed a repair into noise adaptation,
// the HMM or the next note's octave and legato history.
void MonoEngine::recoverPartialSeries(Frame& frame, const HopEvidence& hop,
                                      const NsdfResult& nsdf, double establishedHz) {
    if (!hop.chromaticMode || hop.liveOctaveUpHz > 0.0 ||
        ctx_.config_.inputProfile != InputProfile::mic) return;
    const bool missing = frame.mono.detection != Detection::tracked;
    const auto publish = [&](const PeakFrame& pf, double hz, double quality, bool coherentAttack = false) {
        const bool continuing = recoveredSequence_ > 0 && ctx_.sequence_ == recoveredSequence_ + 1 &&
                                std::abs(cents(recoveredHz_, hz)) < 55.0;
        int str = -1;
        double target = 0.0;
        if (!resolveMonoTarget(hz, target, str)) return false;
        recoveredBank_.stepHop(hz, target, input_.ring_, input_.end_, input_.hop_,
                               input_.rate_, ctx_.config_.inputProfile, hop.baseGate, &pf,
                               0.0, !continuing);
        double measured = 0.0, confidence = 0.0;
        int carriers = 0;
        if (hz > 200.0 && recoveredBank_.estimateFundamentalHz(0.0, measured, confidence, carriers) &&
            carriers >= 2 && confidence >= 0.55 && std::abs(cents(measured, hz)) < 10.0) {
            hz = measured;
        }
        double previousOnGrid = 0.0;
        if (continuing && resolveMonoTarget(recoveredTarget_, previousOnGrid, str) &&
            std::abs(cents(hz, previousOnGrid)) <= chromaticMarginCents)
            target = previousOnGrid;
        else if (!resolveMonoTarget(hz, target, str)) return false;
        recoveredBank_.setDisplayTarget(target);
        recoveredSequence_ = ctx_.sequence_;
        recoveredHz_ = hz;
        recoveredTarget_ = target;
        // A new line needs two independent observations. A verified
        // high strike already passed both disjoint sample blocks.
        if (missing && !continuing && !coherentAttack) return true;
        frame.mono = tracked(hz, target);
        frame.matchedString = str;
        frame.clarity = std::clamp(quality, 0.0, 0.90);
        frame.harmonics = extractHarmonics(hz, target, pf, hop.upperHz);
        for (std::size_t i = 0; i < frame.harmonics.size(); ++i) {
            auto& h = frame.harmonics[i];
            if (h.detection != Detection::tracked) continue;
            h.phaseRad = recoveredBank_.trackPhaseRad(i);
            h.confidence = recoveredBank_.trackConfidence(i);
            const double carrier = recoveredBank_.trackHz(i);
            if (carrier > 0.0 && h.confidence >= 0.48 && recoveredBank_.trackAtCrest(i) &&
                std::abs(cents(carrier, h.hz)) < 16.0) h.hz = carrier;
            else h.hz = hz * static_cast<double>(i + 1);
            h.cents = cents(h.hz, h.targetHz);
        }
        return true;
    };

    const double publishedHz = missing ? 0.0 : frame.mono.hz;
    if (!missing && !hop.inAttackBlank && !legatoSwitchHops_ && hmm_.voicedHops_ >= 3) {
        const double prior = hmm_.prevNoteHops_ > 0 ? hmm_.prevNoteHz_ : 0.0;
        const double measured = measuredLower(input_, hop, nsdf, publishedHz, prior, frame.rms);
        if (measured > 0.0 && publish(*hop.shortTreblePeaks, measured, 0.80)) return;
    }

    if (const auto* line = trebleHandoff(hop, publishedHz)) {
        // Preserve the normal tracking filter when the two estimates agree.
        if (missing || std::abs(cents(line->hz, publishedHz)) > 55.0) {
            if (publish(*hop.shortTreblePeaks, line->hz, line->coherence, true)) return;
        }
    }

    // Use only measured energy during acquisition. The repair phase bank
    // requires a second observation to start publishing into a blank.
    if (hop.shortTreblePeaks && !hop.inAttackBlank && establishedHz <= 0.0 &&
        !legatoSwitchHops_ && missing && !hmm_.isVoiced() && recentTrebleHoldHops_ == 0 &&
        ctx_.liveSignalHops_ <= 20u) {
        const auto* root = isolatedResonance(hop, nsdf);
        if (root && publish(*hop.shortTreblePeaks, root->hz, root->coherence)) return;
    }

    if (hop.inAttackBlank) {
        // The tracker repeats its pre-impact pitch during a blank. When
        // that pitch had just been repaired, only carry the correction
        // if a measured root and octave still support it in the slow
        // bank and the present waveform period agrees. Never fill a gap.
        if (missing || frame.mono.hz < 53.0 || frame.mono.hz > lowWindowHz ||
            !hop.subBassPeaks || !recoveredSequence_ || recoveredSequence_ + 1 != ctx_.sequence_ ||
            std::abs(cents(recoveredHz_, 3.0 * frame.mono.hz)) > 28.0 ||
            !nsdf.valid || nsdf.clarity < 0.72 || std::abs(cents(nsdf.hz, recoveredHz_)) > 18.0)
            return;
        const auto& slow = *hop.subBassPeaks;
        const auto* root = nearestPeak(slow, recoveredHz_, recoveredHz_ * 0.012);
        const auto* octave = root ? nearestPeak(slow, root->hz * 2.0, root->hz * 0.018) : nullptr;
        if (root && root->amplitude >= slow.strongest * 0.6 && root->snr > 5.0 &&
            octave && octave->snr >= 6.0 && octave->amplitude > slow.strongest * 0.16 &&
            bassLine(slow, frame.mono.hz) < slow.strongest * 0.065 &&
            bassLine(slow, 2.0 * frame.mono.hz) < slow.strongest * 0.08)
            publish(slow, root->hz, root->coherence);
        return;
    }

    // A sub-bass decision can also be a false divisor of a mature note.
    // Require the same fundamental in both windows and a full upper ladder.
    // Real bass energy in either of the first two lines vetoes the repair.
    if (!missing && frame.mono.hz >= 26.0 && frame.mono.hz < 53.0 && hop.subBassPeaks) {
        const double low = frame.mono.hz;
        const bool resuming = recoveredSequence_ > 0 && ctx_.sequence_ == recoveredSequence_ + 1;
        const double prior = resuming ? recoveredHz_ : establishedHz;
        if (prior <= 0.0 || std::abs(cents(prior, low * 3.0)) > 38.0) return;
        const auto& slow = *hop.subBassPeaks;
        const auto& mid = hop.peaks;
        const auto* first = nearestPeak(mid, prior, prior * 0.02);
        const auto* corroboration = nearestPeak(slow, prior, prior * 0.02);
        if (!first || !corroboration || first->snr < 4.0 || corroboration->snr < 5.0 ||
            std::abs(cents(first->hz, corroboration->hz)) > 24.0 ||
            corroboration->amplitude < slow.strongest * 0.60) return;
        const double a = std::max(first->amplitude, corroboration->amplitude);
        const auto level = [&](double hz) { return std::max(bassLine(mid, hz), bassLine(slow, hz)); };
        if (level(low) >= 0.05 * a || level(low * 2.0) >= 0.08 * a || level(low * 5.0) >= 0.18 * a)
            return;
        // A third-dominant real bass can retain a weak but coherent
        // nonshared series even with both lower harmonics absent.
        // Test weaker lines at entry, when the risk of masking a
        // genuine bass transition is highest. During recovery weak
        // resonances must not interrupt an established upper series.
        const double threshold = resuming ? 0.115 : 0.065;
        int independent = 0;
        for (int k : {4, 5, 7, 8, 10, 11}) {
            const double expected = low * k;
            const auto support = [&](const PeakFrame& pf) {
                const auto* p = nearestPeak(pf, expected, expected * 0.006);
                return p && p->snr >= 3.0 && p->sharpness >= 0.40 ? p->amplitude : 0.0;
            };
            const double evidence = std::max(support(mid), support(slow));
            if (level(expected) >= 0.20 * a) return;
            if (evidence >= threshold * a) ++independent;
            if (independent >= 2) return;
        }
        // Match each window to its own 1f. Higher string partials can be
        // stretched, and a weaker peak may be closer to an exact multiple.
        const auto supported = [&](const PeakFrame& bank, double root, int order) {
            const double expected = root * order;
            const auto* p = nearestStiffPeak(bank, expected, order);
            return p && p->snr >= 2.8 && p->sharpness >= 0.38 &&
                   p->amplitude > a * (order == 2 ? 0.09 : 0.14);
        };
        for (int k : {2, 3, 4}) {
            if (!supported(mid, first->hz, k) && !supported(slow, corroboration->hz, k)) return;
        }
        publish(mid, first->hz, first->coherence);
        return;
    }

    if (!missing && frame.mono.hz >= 53.0 && frame.mono.hz <= lowWindowHz && nsdf.hz > 0.0) {
        const bool continuing = recoveredSequence_ && ctx_.sequence_ == recoveredSequence_ + 1 &&
                                std::abs(cents(recoveredHz_, nsdf.hz)) < 35.0;
        if (const auto* upper = dividedSeries(hop, nsdf, frame.mono.hz, continuing)) {
            if (publish(hop.peaks, upper->hz, upper->coherence)) return;
        }
    }
    const double lower = corroboratedRoot(hop, missing ? 0.0 : frame.mono.hz);
    if (lower > 0.0 && publish(hop.peaks, lower, 0.78)) return;

    // An impact can interrupt a sustained series and leave one bright
    // partial as the tracker's winner. Require the original 1f in the
    // long bank, independent current partials, and the same upper line
    // before the impact. Never infer a new root from a harmonic ratio.
    if (!missing && hop.subBassPeaks && hop.shortTreblePeaks &&
        frame.mono.hz >= weakStartLineHz && frame.mono.hz <= 1150.0 &&
        attack_.sequence == ctx_.sequence_ && attack_.count == attack_.recent.size()) {
        const bool continuing = recoveredSequence_ && ctx_.sequence_ == recoveredSequence_ + 1 &&
            hmm_.prevNoteHops_ && hmm_.voicedHops_ <= 16 &&
            std::abs(cents(recoveredHz_, hmm_.prevNoteHz_)) < 35.0;
        const double f = continuing ? recoveredHz_ : establishedHz;
        const auto inspectSeries = [&]() {
            if (f < 68.0 || f > frame.mono.hz * 0.52) return false;
            const int order = static_cast<int>(std::lround(frame.mono.hz / f));
            if (order > 8 || std::abs(cents(frame.mono.hz, order * f)) > 32.0) return false;
            const auto& slow = *hop.subBassPeaks;
            const auto& fast = *hop.shortTreblePeaks;
            const auto* root = nearestPeak(slow, f, std::max(1.5 * slow.bin, 0.012 * f));
            const auto* upper = nearestPeak(hop.peaks, frame.mono.hz, 0.01 * frame.mono.hz);
            if (!root || root->snr < 5.0 || root->coherence < 0.55 ||
                root->amplitude < 0.18 * slow.strongest || !upper) return false;
            const double now = fast.cleanAmpNearHz(upper->hz);
            if (now > upper->amplitude * 1.80) return false;
            // A new octave may already be present in both windows by
            // the time the tracker changes notes. Look for a coherent
            // upper series that has separated from the old comb while
            // the old root decays. A growing 2f alone is insufficient.
            if (order == 2 && upper->amplitude >= 0.65 * hop.peaks.strongest &&
                std::abs(cents(upper->hz, 2.0 * root->hz)) > 10.0 &&
                fast.cleanAmpNearHz(root->hz) < 0.85 * root->amplitude) {
                const auto resolved = [&](int k) {
                    const double expected = k * upper->hz;
                    const auto* p = nearestPeak(fast, expected, expected * 0.004);
                    return p && p->snr >= 4.0 && p->coherence >= 0.72 &&
                        p->amplitude >= fast.strongest * (k == 1 ? 0.65 : 0.035) &&
                        std::abs(cents(p->hz, 2.0 * k * root->hz)) > 8.0;
                };
                if (resolved(1) && resolved(2) && resolved(3)) return false;
            }
            if (!continuing) {
                int seen = 0;
                for (std::size_t i = 1; i < attack_.recent.size(); ++i) {
                    for (const auto& line : attack_.recent[i]) {
                        if (std::abs(line.hz - upper->hz) <= 0.014 * upper->hz &&
                            line.amp >= 0.52 * now) {
                            ++seen;
                            break;
                        }
                    }
                }
                if (seen < 2) return false;
            }
            // A new attack at the overtone can bring up a new series
            // even when that line was already present.
            for (int k : {2, 3}) {
                const auto* p = nearestPeak(fast, upper->hz * k, upper->hz * k * 0.012);
                if (p && p->snr >= 3.0 && p->coherence >= 0.6 &&
                    p->amplitude > fast.strongest * 0.16 &&
                    p->amplitude > 1.6 * hop.peaks.cleanAmpNearHz(p->hz)) return false;
            }
            int support = 0;
            const auto sibling = [&](const PeakFrame& bank, int k) {
                const auto* p = nearestStiffPeak(bank, root->hz * k, k);
                return p && p->snr >= 2.5 && p->coherence >= 0.45 &&
                       p->amplitude > 0.12 * bank.strongest;
            };
            for (int k = 1; k <= 5; ++k) {
                if (k % order == 0) continue;
                if (sibling(hop.peaks, k) || sibling(fast, k)) ++support;
            }
            // Allow a single current 1f only in uninterrupted recovery,
            // backed by both lower overtones in the slower bank.
            const bool fading = continuing && support == 1 && order > 3 &&
                sibling(hop.peaks, 1) && root->snr >= 10.0 && sibling(slow, 2) && sibling(slow, 3);
            if (support < 2 && !fading) return false;
            return publish(hop.peaks, root->hz, root->coherence);
        };
        if (inspectSeries()) return;
    }

    if (!missing && frame.mono.hz >= 560.0 && frame.mono.hz <= 1650.0) {
        const bool continuing = recoveredSequence_ && ctx_.sequence_ == recoveredSequence_ + 1 &&
                                std::abs(cents(recoveredHz_ * 4.0, frame.mono.hz)) < 55.0;
        const double decay = fadingSeries(input_, hop, nsdf, frame.mono.hz, continuing);
        if (decay > 0.0 && publish(hop.peaks, decay, 0.78)) return;
    }

    if (!hop.shortTreblePeaks || (!missing && (frame.mono.hz < 750.0 || frame.mono.hz > 1500.0))) return;
    const auto& fast = *hop.shortTreblePeaks;
    const auto inspect = [&](const PeakFrame& pf) {
        if (pf.strongest < 3.0 * hop.baseGate || pf.bgNoiseRatio > 0.29) return false;
        const auto strongest = std::max_element(pf.peaks.begin(), pf.peaks.end(),
            [](const Peak& a, const Peak& b) { return a.amplitude < b.amplitude; });
        if (strongest == pf.peaks.end()) return false;
        const auto* third = &*strongest;
        // During decay the true fundamental may overtake the third. Only
        // re-enter on that spacing if the previous note agrees as well.
        if (missing && hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ > 0.0 &&
            std::abs(cents(third->hz, hmm_.releaseAnchorHz_)) <= 32.0) {
            third = nearestPeak(pf, third->hz * 3.0, third->hz * 0.023);
            if (!third || third->amplitude < strongest->amplitude * 0.30) return false;
        }
        if (third->hz < 3.0 * 260.0 || third->hz > 3.0 * 480.0 ||
            third->snr < (third == &*strongest ? 5.0 : 2.3) || third->coherence < 0.40) return false;
        if (!missing && std::abs(cents(frame.mono.hz, third->hz)) > 42.0) return false;
        const double f = third->hz / 3.0;
        const double a = third->amplitude;
        const bool prior = hmm_.releaseAnchorHops_ > 0 && hmm_.releaseAnchorHz_ > 0.0 &&
                           std::abs(cents(hmm_.releaseAnchorHz_, f)) < 85.0;
        const bool continuing = recoveredSequence_ > 0 && ctx_.sequence_ == recoveredSequence_ + 1 &&
                                std::abs(cents(recoveredHz_, f)) < 55.0;
        const bool periodic = nsdf.valid && nsdf.clarity >= 0.58 && std::abs(cents(nsdf.hz, f)) < 26.0;
        const auto line = [&](int order, double level, double snr) -> const Peak* {
            const auto* p = nearestPeak(pf, f * order, std::max(0.55 * pf.bin, 0.009 * f * order));
            return p && p->amplitude > std::max(level * a, hop.baseGate * 0.45) &&
                   p->snr >= snr && p->coherence >= 0.45 ? p : nullptr;
        };
        // A beat can cancel one lower partial while the other two
        // stay sharp. Keep requiring all three lines and strong SNR
        // on the others before relaxing a relative amplitude test.
        const bool linked = !missing && (prior || continuing);
        const auto* first = line(1, linked ? 0.045 : 0.083, continuing ? 1.8 : 2.65);
        const auto* second = line(2, linked ? 0.018 : 0.055, (prior || continuing) ? 1.45 : 2.65);
        const auto* fourth = line(4, 0.022, 2.55);
        if (!first || !second) return false;
        const bool beat = linked && first->snr >= 5.0 && second->snr >= 5.0 &&
                          std::abs(cents(first->hz, second->hz * 0.5)) < 14.0;
        if ((first->amplitude < 0.083 * a || second->amplitude < 0.055 * a) &&
            (!beat || !fourth || fourth->snr < 5.0)) return false;
        // Without a fourth line require a previously supported fundamental
        // and substantial independent energy in both lower lines.
        if (!fourth && !(beat && continuing && first->snr > 12.0 && second->snr > 12.0) &&
            (!(prior || continuing) || first->amplitude < a * 0.20 ||
                        second->amplitude < a * 0.12)) return false;
        if (!prior && !continuing && !periodic && (first->snr < 5.0 || second->snr < 4.0)) return false;
        if (missing && !prior && !continuing && !(periodic && fourth && first->snr > 5.0)) return false;
        // Protect independent upper attacks, including a fresh upper
        // harmonic that is not yet visible in the longer window.
        const bool lowerLadder = missing && (prior || continuing) && fourth &&
            second->amplitude > 0.18 * a && fourth->amplitude > 0.12 * a;
        for (int k : {2, 3}) {
            const auto* upper = nearestPeak(fast, third->hz * k, third->hz * k * 0.016);
            if (upper && upper->snr >= 3.0 &&
                upper->amplitude > fast.strongest * (lowerLadder ? 0.16 : (k == 2 ? 0.060 : 0.040))) return false;
        }
        double hz = (first->hz + second->hz * 0.5 + f) / 3.0;
        return publish(pf, hz, (first->coherence + second->coherence + third->coherence) / 3.0);
    };
    if (!inspect(fast)) inspect(hop.peaks);
}

void MonoEngine::suppressOvertones(HopEvidence& hop) {
    // A swell of 2f can erase the 1f score even when both 1f and 3f
    // stay phase-coherent. Keep the measured root eligible while the
    // two independent odd lines persist in both analysis windows.
    if (hop.chromaticMode && hmm_.isVoiced() && hmm_.voicedHops_ >= 6 &&
        hop.liveOctaveUpHz <= 0.0 && hop.shortTreblePeaks && !legatoSwitchHops_) {
        auto& current = hop.stateObs[static_cast<std::size_t>(hmm_.activeState_)];
        if (!current.valid) {
            for (const auto& upper : hop.stateObs) {
                // Leave one bin of tolerance for refinement across a band edge.
                if (!upper.valid || upper.hz < weakStartLineHz - hop.peaks.bin ||
                    upper.hz > 1150.0 + hop.peaks.bin ||
                    std::abs(cents(upper.hz, 2.0 * hmm_.activeHz_)) > 5.0) continue;
                const auto& fast = *hop.shortTreblePeaks;
                const auto* root = nearestPeak(hop.peaks, hmm_.activeHz_, hmm_.activeHz_ * 0.004);
                if (!root || root->snr < 6.0 || root->coherence < 0.78 ||
                    root->amplitude < std::max(2.0 * hop.baseGate, 0.12 * hop.peaks.strongest)) continue;
                const auto* second = nearestPeak(fast, 2.0 * root->hz, 0.003 * root->hz);
                if (!second || second->coherence < 0.68 ||
                    second->amplitude < 0.6 * fast.strongest) continue;
                const auto* recent = nearestPeak(fast, root->hz, root->hz * 0.004);
                if (!recent || recent->snr < 6.0 || recent->coherence < 0.75 ||
                    recent->amplitude < root->amplitude * 0.70) continue;
                const auto supportsRoot = [&](const PeakFrame& bank) {
                    const auto* third = nearestPeak(bank, 3.0 * root->hz, root->hz * 0.009);
                    return third && third->snr >= 3.0 && third->coherence >= 0.70 &&
                           third->amplitude >= root->amplitude * 0.025 &&
                           bank.cleanAmpNearHz(2 * second->hz) < 0.005 * bank.strongest &&
                           bank.cleanAmpNearHz(3 * second->hz) < 0.005 * bank.strongest;
                };
                if (!supportsRoot(hop.peaks) || !supportsRoot(fast) ||
                    !phaseLinkedOctave(input_, root->hz)) continue;
                double target = 0.0;
                int str = -1;
                if (!resolveMonoTarget(root->hz, target, str) ||
                    resolveHmmStateIndex(root->hz, str) != hmm_.activeState_) continue;
                // Give the two interpretations equal score. Keep the
                // existing tracker continuity prior and the measured 1f.
                current = {true, hmm_.activeState_, str, root->hz, target, upper.score,
                           std::min(root->coherence, recent->coherence), root->snr / (root->snr + 14.0)};
                break;
            }
        }
    }
    if (hop.chromaticMode && (!hmm_.isVoiced() || hmm_.activeHz_ >= 740.0)) {
        double fastPureHiHz = 0.0;
        double fastPureHiAmp = 0.0;
        auto scanPureHi = [&](const PeakFrame& pf) {
            for (const auto& pk : pf.peaks) {
                if (pk.hz < 740.0 || pk.hz > hop.upperHz) continue;
                const bool qualHi = (pk.snr >= 5.20 && pk.sharpness >= 0.54) ||
                                    (pk.hz >= 1150.0 && pk.snr >= 3.85 && pk.sharpness >= 0.58 && pk.coherence >= 0.55);
                if (!qualHi ||
                    pk.amplitude < std::max(hop.baseGate * 0.40, pf.musicalStrongest * 0.07)) {
                    continue;
                }
                bool subRoot = false;
                for (int divK : {2, 3, 4, 5}) {
                    const double sf = pk.hz / static_cast<double>(divK);
                    if (sf < 185.0) continue;
                    const auto* spk1 = nearestPeak(pf, sf, std::max(pf.bin * 1.30, sf * 0.025));
                    const auto* spk2 = nearestPeak(*hop.activeMonoPeaks, sf, std::max(hop.activeMonoPeaks->bin * 1.30, sf * 0.025));
                    if ((spk1 && spk1->snr >= 3.10 && spk1->sharpness >= 0.40 && spk1->amplitude >= pk.amplitude * 0.12) ||
                        (spk2 && spk2->snr >= 3.10 && spk2->sharpness >= 0.40 && spk2->amplitude >= pk.amplitude * 0.12)) {
                        subRoot = true;
                        break;
                    }
                }
                if (!subRoot && pk.amplitude > fastPureHiAmp) {
                    fastPureHiHz = pk.hz;
                    fastPureHiAmp = pk.amplitude;
                }
            }
        };
        scanPureHi(hop.peaks);
        if (hop.activeMonoPeaks != &hop.peaks) {
            scanPureHi(*hop.activeMonoPeaks);
        }
        if (hop.shortTreblePeaks.has_value()) {
            scanPureHi(*hop.shortTreblePeaks);
        }
        if (fastPureHiHz >= 740.0) {
            for (int s = 1; s <= hop.nActiveVoices; ++s) {
                auto& lc = hop.stateObs[static_cast<std::size_t>(s)];
                if (lc.valid && fastPureHiHz >= 780.0 && lc.hz >= 260.0 && lc.hz < 520.0 &&
                    std::abs(cents(fastPureHiHz, lc.hz * 3.0)) <= 48.0) {
                    const Fit lf3 = fitAt(lc.hz, *hop.activeMonoPeaks, 4);
                    const double a1 = (lf3.peaks[0] && lf3.peaks[0]->snr >= 2.50) ? lf3.peaks[0]->amplitude : 0.0;
                    const double a2 = (lf3.peaks[1] && lf3.peaks[1]->snr >= 2.80) ? lf3.peaks[1]->amplitude : 0.0;
                    const double a3 = (lf3.peaks[2] && lf3.peaks[2]->snr >= 2.80) ? lf3.peaks[2]->amplitude : 0.0;
                    const double a4 = (lf3.peaks[3] && lf3.peaks[3]->snr >= 2.80) ? lf3.peaks[3]->amplitude : 0.0;
                    const Fit lf3Mid = fitAt(lc.hz, hop.peaks, 4);
                    const double m1 = (lf3Mid.peaks[0] && lf3Mid.peaks[0]->snr >= 2.50) ? lf3Mid.peaks[0]->amplitude : 0.0;
                    const double m2 = (lf3Mid.peaks[1] && lf3Mid.peaks[1]->snr >= 2.80) ? lf3Mid.peaks[1]->amplitude : 0.0;
                    const double m3 = (lf3Mid.peaks[2] && lf3Mid.peaks[2]->snr >= 2.80) ? lf3Mid.peaks[2]->amplitude : 0.0;
                    const double m4 = (lf3Mid.peaks[3] && lf3Mid.peaks[3]->snr >= 2.80) ? lf3Mid.peaks[3]->amplitude : 0.0;
                    const double refMain3 = std::max(a3, hop.baseGate);
                    const double refMid3  = std::max(m3, hop.baseGate);
                    const bool hollowMain = (a3 > 0.0 && a1 < refMain3 * 0.55 && a2 < refMain3 * 0.10 && a4 < refMain3 * 0.10);
                    const bool hollowMid  = (m3 == 0.0) || (m1 < refMid3 * 0.55 && m2 < refMid3 * 0.10 && m4 < refMid3 * 0.10);
                    if (hollowMain && hollowMid) {
                        lc = SwipeCandidate{};
                        continue;
                    }
                }
                if (!lc.valid || lc.hz < 26.0 || lc.hz >= 210.0 || fastPureHiHz <= lc.hz * 4.5) continue;
                int sbCnt = 0;
                const auto* mainHiPk = nearestPeak(*hop.activeMonoPeaks, fastPureHiHz,
                                                   std::max(hop.activeMonoPeaks->bin * 2.2, fastPureHiHz * 0.024));
                const double mainHiRefAmp = mainHiPk ? mainHiPk->amplitude : (fastPureHiAmp * 0.50);
                const auto* midHiPk = nearestPeak(hop.peaks, fastPureHiHz,
                                                  std::max(hop.peaks.bin * 2.2, fastPureHiHz * 0.024));
                const double midHiRefAmp = midHiPk ? midHiPk->amplitude : (fastPureHiAmp * 0.65);
                for (int step : {-2, -1, 1, 2}) {
                    const double sbHz = fastPureHiHz + static_cast<double>(step) * lc.hz;
                    if (sbHz < 160.0 || sbHz > hop.upperHz || std::abs(sbHz - fastPureHiHz) < 22.0) continue;
                    const double tolMain = std::max(hop.activeMonoPeaks->bin * 1.6, lc.hz * 0.085);
                    const double tolMid  = std::max(hop.peaks.bin * 1.6, lc.hz * 0.085);
                    const auto* sbMain = nearestPeak(*hop.activeMonoPeaks, sbHz, tolMain);
                    const auto* sbMid  = nearestPeak(hop.peaks, sbHz, tolMid);
                    bool hitSb = (sbMain && sbMain->snr >= 2.70 && sbMain->amplitude >= mainHiRefAmp * 0.12) ||
                                 (sbMid  && sbMid->snr  >= 2.85 && sbMid->amplitude  >= midHiRefAmp  * 0.14);
                    if (!hitSb && hop.shortTreblePeaks.has_value() && lc.hz >= 78.0) {
                        const auto* sbSh = nearestPeak(*hop.shortTreblePeaks, sbHz,
                                                       std::max(hop.shortTreblePeaks->bin * 1.35, lc.hz * 0.085));
                        if (sbSh && sbSh->snr >= 4.20 && sbSh->amplitude >= fastPureHiAmp * 0.24) {
                            hitSb = true;
                        }
                    }
                    if (hitSb) ++sbCnt;
                }
                if (sbCnt >= ((lc.hz < 64.0) ? 2 : 1)) continue;
                if (lc.hz < 64.0) {
                    const PeakFrame& lowPf = (hop.fromSubBass[static_cast<std::size_t>(s)] && hop.subBassPeaks.has_value())
                        ? *hop.subBassPeaks
                        : *hop.activeMonoPeaks;
                    const Fit lfSub = fitAt(lc.hz, lowPf, 10);
                    double maxSubA = hop.baseGate * 0.5;
                    double subPow = 0.0;
                    int subOwn2to10 = 0;
                    int curSubRun = 0, maxSubRun = 0;
                    for (std::size_t hi = 0; hi < 10; ++hi) {
                        if (lfSub.peaks[hi] && lfSub.peaks[hi]->snr >= 2.70 && lfSub.peaks[hi]->sharpness >= 0.40) {
                            maxSubA = std::max(maxSubA, lfSub.peaks[hi]->amplitude);
                            subPow += lfSub.peaks[hi]->amplitude * lfSub.peaks[hi]->amplitude;
                            if (hi >= 1) ++subOwn2to10;
                            ++curSubRun;
                            maxSubRun = std::max(maxSubRun, curSubRun);
                        } else {
                            curSubRun = 0;
                        }
                    }
                    const bool genuineSubBassLadder = (subOwn2to10 >= 4 && maxSubRun >= 3 &&
                                                       subPow >= (fastPureHiAmp * fastPureHiAmp) * 0.14);
                    if (!genuineSubBassLadder && fastPureHiAmp >= maxSubA * 0.16) {
                        lc = SwipeCandidate{};
                    }
                    continue;
                }
                const Fit lf4 = fitAt(lc.hz, *hop.activeMonoPeaks, 10);
                const double l0a = (lf4.peaks[0] && lf4.peaks[0]->snr >= 2.40) ? lf4.peaks[0]->amplitude : 0.0;
                double maxLow16 = std::max(l0a, hop.baseGate * 0.5);
                double lowPow16 = l0a * l0a;
                int own26 = 0;
                int own7to10 = 0;
                bool hasOdd135 = (lf4.peaks[0] && lf4.peaks[0]->snr >= 2.65);
                for (std::size_t hi = 1; hi < 6; ++hi) {
                    if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.70) {
                        maxLow16 = std::max(maxLow16, lf4.peaks[hi]->amplitude);
                        lowPow16 += lf4.peaks[hi]->amplitude * lf4.peaks[hi]->amplitude;
                    }
                }
                for (std::size_t hi = 1; hi < 6; ++hi) {
                    if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.70 && lf4.peaks[hi]->amplitude >= maxLow16 * 0.06) {
                        ++own26;
                        if (hi == 2 || hi == 4) hasOdd135 = true;
                    }
                }
                for (std::size_t hi = 6; hi < 10; ++hi) {
                    if (lf4.peaks[hi] && lf4.peaks[hi]->snr >= 2.90 && lf4.peaks[hi]->sharpness >= 0.42 &&
                        lf4.peaks[hi]->amplitude >= maxLow16 * 0.06) {
                        ++own7to10;
                    }
                }
                const bool hasOwn23 =
                    (lf4.peaks[1] && lf4.peaks[1]->snr >= 3.00 && lf4.peaks[1]->amplitude >= maxLow16 * 0.08 &&
                     lf4.peaks[2] && lf4.peaks[2]->snr >= 2.85 && lf4.peaks[2]->amplitude >= maxLow16 * 0.06);
                const bool richOwnSeries = ((own26 + own7to10) >= 4) ||
                                           (own26 >= 2 && hasOdd135 && lowPow16 >= (mainHiRefAmp * mainHiRefAmp) * 0.10);
                if (!hasOwn23 && !richOwnSeries && mainHiRefAmp >= maxLow16 * 0.18) {
                    lc = SwipeCandidate{};
                }
            }
        }
    }
    // Disjoint sets: no candidate may contribute to its own rejection.
    constexpr double lowCeilingHz = 1150.0;
    double bestMergedLowScore = 0.0;
    double domUpperMidPairPow = 0.0;
    int domUpperMidIdx = -1;
    for (int s = 1; s <= hop.nActiveVoices; ++s) {
        const auto& c = hop.stateObs[static_cast<std::size_t>(s)];
        if (c.valid && c.hz >= 65.0 && c.hz <= lowCeilingHz) {
            bool skipIsolatedMidHiKnock = false;
            if (c.hz >= 880.0 &&
                (!hmm_.isVoiced() || hmm_.activeHz_ >= 1145.0)) {
                const PeakFrame& mhPf = (hop.fromShortTreble[static_cast<std::size_t>(s)] && hop.shortTreblePeaks.has_value())
                    ? *hop.shortTreblePeaks
                    : *hop.activeMonoPeaks;
                const Fit mh4 = fitAt(c.hz, mhPf, 4);
                const double p0A = mh4.peaks[0] ? mh4.peaks[0]->amplitude : (hop.baseGate * 0.5);
                const bool own23 =
                    (mh4.peaks[1] && mh4.peaks[1]->snr >= 2.95 && mh4.peaks[1]->sharpness >= 0.42 &&
                     mh4.peaks[1]->amplitude >= p0A * 0.045) ||
                    (mh4.peaks[2] && mh4.peaks[2]->snr >= 2.95 && mh4.peaks[2]->sharpness >= 0.42 &&
                     mh4.peaks[2]->amplitude >= p0A * 0.035);
                if (!own23) {
                    for (int hs = 1; hs <= hop.nActiveVoices; ++hs) {
                        const auto& hc = hop.stateObs[static_cast<std::size_t>(hs)];
                        if (hc.valid && hc.hz > std::max(1480.0, c.hz * 1.55) &&
                            std::abs(cents(hc.hz, c.hz * 2.0)) > 45.0 &&
                            std::abs(cents(hc.hz, c.hz * 3.0)) > 45.0) {
                            skipIsolatedMidHiKnock = true;
                            break;
                        }
                    }
                }
            }
            if (!skipIsolatedMidHiKnock && c.score > bestMergedLowScore) bestMergedLowScore = c.score;
            if (c.hz >= 480.0 && c.score >= 1.26) {
                const Fit mFit = fitAt(c.hz, *hop.activeMonoPeaks, 2);
                if (mFit.peaks[0] && mFit.peaks[0]->snr >= 3.00 &&
                    mFit.peaks[1] && mFit.peaks[1]->snr >= 3.00) {
                    const double pairPow = mFit.peaks[0]->amplitude * mFit.peaks[0]->amplitude +
                                           mFit.peaks[1]->amplitude * mFit.peaks[1]->amplitude;
                    if (pairPow > domUpperMidPairPow) {
                        domUpperMidPairPow = pairPow;
                        domUpperMidIdx = s;
                    }
                }
            }
        }
    }
    const double lowDomThresh = hop.strongMode ? 1.55 : 1.75;
    if (bestMergedLowScore >= 1.26) {
        const double prevRef = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            auto& c = hop.stateObs[static_cast<std::size_t>(s)];
            if (!c.valid || c.hz <= lowCeilingHz) continue;
            const PeakFrame& hiFrame = (hop.fromShortTreble[static_cast<std::size_t>(s)] && hop.shortTreblePeaks.has_value())
                ? *hop.shortTreblePeaks
                : *hop.activeMonoPeaks;
            const Fit hiFit = fitAt(c.hz, hiFrame, 4);
            const double hi1fAmp = hiFit.peaks[0] ? hiFit.peaks[0]->amplitude : 0.0;
            const bool hasReal2f = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.85 &&
                                    hiFit.peaks[0] && hiFit.peaks[1]->amplitude >= hiFit.peaks[0]->amplitude * 0.06);
            bool integerOvertoneOfLow = false;
            double lowBaseMaxAmp = 0.0;
            double lowFund1fAmp = 0.0;
            int bestLowIdx = -1;
            for (int ls = 1; ls <= hop.nActiveVoices; ++ls) {
                const auto& lc = hop.stateObs[static_cast<std::size_t>(ls)];
                if (ls == s || !lc.valid || lc.hz < 30.0 || lc.hz > lowCeilingHz || lc.score < 1.26) continue;
                if (CausalPitchHmm::isUpperIntegerOvertone(c.hz, lc.hz)) {
                    const Fit lFit = fitAt(lc.hz, *hop.activeMonoPeaks, 4);
                    if (((lc.hz < 210.0 && c.hz > lc.hz * 7.5) ||
                         (lc.hz >= 850.0 && c.hz > lc.hz * 3.5)) &&
                        !(lFit.peaks[1] && lFit.peaks[1]->snr >= 2.80) &&
                        !(lFit.peaks[2] && lFit.peaks[2]->snr >= 2.80)) {
                        continue;
                    }
                    if (lc.hz >= 360.0 && lc.hz < 520.0 && c.hz >= 1145.0 &&
                        std::abs(cents(c.hz, lc.hz * 3.0)) <= 48.0) {
                        const double same3Main = (lFit.peaks[2] && lFit.peaks[2]->snr >= 2.40)
                            ? lFit.peaks[2]->amplitude : hi1fAmp;
                        const Fit lFitMid = fitAt(lc.hz, hop.peaks, 4);
                        const double same3Mid = (lFitMid.peaks[2] && lFitMid.peaks[2]->snr >= 2.40)
                            ? lFitMid.peaks[2]->amplitude : hi1fAmp;
                        const bool realLowMain =
                            (lFit.peaks[1] && lFit.peaks[1]->snr >= 2.85 && lFit.peaks[1]->amplitude >= same3Main * 0.10) ||
                            (lFit.peaks[0] && lFit.peaks[0]->snr >= 2.60 && lFit.peaks[0]->amplitude >= same3Main * 0.60);
                        const bool realLowMid =
                            (lFitMid.peaks[1] && lFitMid.peaks[1]->snr >= 2.85 && lFitMid.peaks[1]->amplitude >= same3Mid * 0.10) ||
                            (lFitMid.peaks[0] && lFitMid.peaks[0]->snr >= 2.60 && lFitMid.peaks[0]->amplitude >= same3Mid * 0.60);
                        if (!realLowMain && !realLowMid) {
                            continue;
                        }
                    }
                    if (lFit.peaks[0] && lFit.peaks[0]->snr >= 3.10 && lFit.peaks[0]->sharpness >= 0.48) {
                        lowFund1fAmp = std::max(lowFund1fAmp, lFit.peaks[0]->amplitude);
                        if (bestLowIdx < 0 || lc.score > hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score) {
                            bestLowIdx = ls;
                        }
                    }
                    if (lc.score >= 1.50 || (lFit.peaks[0] && lFit.peaks[0]->snr >= 3.40)) {
                        integerOvertoneOfLow = true;
                        for (int h = 0; h < 3; ++h) {
                            if (lFit.peaks[h]) lowBaseMaxAmp = std::max(lowBaseMaxAmp, lFit.peaks[h]->amplitude);
                        }
                    }
                }
            }
            const auto* sameWinHiPk = nearestPeak(*hop.activeMonoPeaks, c.hz, std::max(hop.activeMonoPeaks->bin * 1.6, c.hz * 0.024));
            const double sameWinHi1fAmp = sameWinHiPk ? sameWinHiPk->amplitude : hi1fAmp;
            const double lowBaseCandHz = (bestLowIdx > 0) ? hop.stateObs[static_cast<std::size_t>(bestLowIdx)].hz : 0.0;
            const bool directOctaveOfStrong1f =
                (bestLowIdx > 0 && lowBaseCandHz >= 960.0 &&
                 std::abs(cents(c.hz, lowBaseCandHz * 2.0)) <= 45.0 &&
                 lowFund1fAmp >= std::max(hop.baseGate * 0.35, sameWinHi1fAmp * 0.65));
            const Fit bestLowFit3 = (bestLowIdx > 0) ? fitAt(lowBaseCandHz, *hop.activeMonoPeaks, 3) : Fit{};
            const bool suspectHalfClickUnderTreble =
                (bestLowIdx > 0 && lowBaseCandHz >= 740.0 &&
                 std::abs(cents(c.hz, lowBaseCandHz * 2.0)) <= 48.0 &&
                 lowFund1fAmp < sameWinHi1fAmp * 0.42 &&
                 (!bestLowFit3.peaks[2] || bestLowFit3.peaks[2]->snr < 2.65) &&
                 (!bestLowFit3.peaks[0] || bestLowFit3.peaks[0]->coherence < 0.56));
            // If a real lower fundamental is simultaneously ringing
            // (even when 4f of a >=960 Hz string like C6 gives 2f C7 a non-zero second partial), suppress the 2f octave!
            if (integerOvertoneOfLow &&
                ((hi1fAmp < lowBaseMaxAmp * 2.20) ||
                 directOctaveOfStrong1f ||
                 (!hasReal2f && !suspectHalfClickUnderTreble && lowFund1fAmp >= hi1fAmp * 0.12))) {
                if (bestLowIdx > 0 && hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score < (hop.strongMode ? 1.88 : 1.72) &&
                    lowFund1fAmp >= hi1fAmp * 0.14) {
                    hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score =
                        std::max(hop.stateObs[static_cast<std::size_t>(bestLowIdx)].score,
                                 std::min(c.score * 0.94, hop.strongMode ? 1.96 : 1.82));
                }
                c = SwipeCandidate{};
                continue;
            }
            const bool isVerifiedNonHarmLegato = (!integerOvertoneOfLow &&
                legatoSwitchHops_ > 0 && legatoTargetHz_ > 1150.0 &&
                std::abs(cents(c.hz, legatoTargetHz_)) <= 48.0);
            const double hi2fAmp = (hiFit.peaks[1] && hiFit.peaks[1]->snr >= 2.60) ? hiFit.peaks[1]->amplitude : 0.0;
            const double hiPairPow = hi1fAmp * hi1fAmp + hi2fAmp * hi2fAmp;
            if (!isVerifiedNonHarmLegato && domUpperMidPairPow > 0.0 && hiPairPow < domUpperMidPairPow * 0.28 &&
                !(prevRef > 1150.0 && std::abs(cents(c.hz, prevRef)) <= 62.0)) {
                if (domUpperMidIdx > 0 && hop.stateObs[static_cast<std::size_t>(domUpperMidIdx)].score < (hop.strongMode ? 1.88 : 1.72)) {
                    hop.stateObs[static_cast<std::size_t>(domUpperMidIdx)].score =
                        std::max(hop.stateObs[static_cast<std::size_t>(domUpperMidIdx)].score,
                                 std::min(c.score * 0.94, hop.strongMode ? 1.96 : 1.82));
                }
                c = SwipeCandidate{};
                continue;
            }
            if (bestMergedLowScore < lowDomThresh) continue;
            if (isVerifiedNonHarmLegato) continue;
            if (prevRef > 1150.0 && std::abs(cents(c.hz, prevRef)) <= 62.0) continue;
            if (!hasReal2f || bestMergedLowScore >= c.score * 0.85) {
                c = SwipeCandidate{};
            }
        }
    }

    // When the fundamental is weak, the HMM can prefer a cleaner 2f or 3f
    // even though that period fails to explain the other coherent peaks.
    // Compare already-scored roots. Never synthesize a missing candidate.
    if (!hop.chromaticMode || hop.liveOctaveUpHz > 0.0 || legatoSwitchHops_ > 0) return;
    const auto& bank = *hop.activeMonoPeaks;
    for (auto& upper : hop.stateObs) {
        if (!upper.valid || upper.hz >= weakStartLineHz || upper.hz < 68.0 || upper.score < 1.45) continue;
        const bool retry = hmm_.isVoiced() && upper.stateIdx == hmm_.activeState_;
        if (retry && hmm_.voicedHops_ > 12u) continue;
        const SwipeCandidate* best = nullptr;
        for (const auto& lower : hop.stateObs) {
            if (!lower.valid || lower.hz < 34.0 || lower.score < 2.85 ||
                lower.clarity < 0.78 || lower.hz > upper.hz * 0.52) continue;
            if (hmm_.isVoiced() && !retry && lower.stateIdx != hmm_.activeState_) continue;
            const int order = static_cast<int>(std::round(upper.hz / lower.hz));
            if (order < 2 || order > 4 || std::abs(cents(upper.hz, lower.hz * order)) > 30.0) continue;
            const auto* main = nearestPeak(bank, upper.hz, std::max(bank.bin, upper.hz * 0.012));
            if (!main || main->amplitude < bank.strongest * 0.80) continue;
            int independent = 0, hits = 0;
            double strongest = 0.0, shared = 0.0;
            for (int k = 1; k <= 12; ++k) {
                const double hz = lower.hz * k;
                if (hz > hop.upperHz) break;
                const auto* p = nearestPeak(bank, hz, std::max(0.85 * bank.bin, hz * 0.012));
                if (!p || p->snr < 3.5 || p->coherence < 0.45 ||
                    p->amplitude < bank.strongest * 0.04) continue;
                ++hits;
                if (k % order == 0) {
                    if (k > order) shared += p->amplitude * p->amplitude;
                    continue;
                }
                // In the main register exclude attack thumps below the
                // dominant peak. At sub-bass spacings the resolved low
                // orders themselves can carry the only usable evidence.
                if (k <= order && lower.hz >= 68.0) continue;
                ++independent;
                strongest = std::max(strongest, p->amplitude);
            }
            if (independent < 2 || hits < 4 || strongest < main->amplitude * 0.16) continue;
            // A well-supported upper series can coexist with faint lines
            // at half its spacing, for example during a wind overblow.
            if (shared > main->amplitude * main->amplitude * 0.42) continue;
            if (!best || best->score < lower.score) best = &lower;
        }
        if (!best) continue;
        if (retry) {
            if (hmm_.voicedHops_ < 2 || best->clarity < 0.80) continue;
            // Request one pass through the existing verified downward
            // handoff. Keep every ordinary HMM release and hold rule.
            legatoSwitchHops_ = 1;
            legatoTargetHz_ = best->hz;
        } else {
            upper.score = std::min(upper.score, best->score - 1.40);
        }
    }
}

}  // namespace model110::detail
