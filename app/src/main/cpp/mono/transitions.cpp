#include "mono/mono_engine.hpp"

namespace model110::detail {
namespace {

// A stretched upper partial can fall outside the tracker's integer-ratio
// tolerance. Fit (frequency / order)^2 against order^2 - 1 using only
// *lower* orders. The candidate itself gets no vote in the prediction.
bool explainsUpperLine(const PeakFrame& bank, double f, double line) {
    const int order = static_cast<int>(std::floor(line / f));
    if (order < 6 || order > 12 || line > (order + 0.78) * f) return false;
    double sx = 0, sy = 0, sxx = 0, sxy = 0, syy = 0;
    int count = 0, last = 0;
    for (int k = 1; k < order; ++k) {
        const double expected = f * k;
        const double lo = expected - std::max(0.65 * bank.bin, expected * 0.010);
        const double hi = expected + std::min(f * 0.48, expected * (0.01 + 0.001 * (k*k - 1)));
        const auto& peaks = bank.peaks;
        auto it = std::lower_bound(peaks.begin(), peaks.end(), lo,
            [](const Peak& p, double v) { return p.hz < v; });
        const Peak* best = nullptr;
        for (; it != peaks.end() && it->hz <= hi; ++it) {
            if (it->snr >= 2.5 && it->amplitude >= 0.045 * bank.strongest &&
                (!best || best->amplitude < it->amplitude)) best = &*it;
        }
        if (!best) continue;
        const double x = k*k - 1.0;
        const double ratio = best->hz / expected;
        const double y = ratio * ratio;
        sx += x;
        sy += y;
        sxx += x*x;
        sxy += x*y;
        syy += y*y;
        last = k;
        ++count;
    }
    if (count < 5 || last < order - 2) return false;
    const double slope = (count*sxy - sx*sy) / (count*sxx - sx*sx);
    const double base = (sy - slope*sx) / count;
    if (slope <= 0 || slope > 0.0022 || std::abs(base - 1.0) > 0.025 ||
        syy - base*sy - slope*sxy > 0.0001 * count) return false;
    const double predicted = f * order * std::sqrt(base + slope*(order*order - 1));
    return std::abs(cents(line, predicted)) < 12.0;
}

const Peak* strongestNear(const PeakFrame& bank, double expected, double tolerance) {
    const auto& peaks = bank.peaks;
    auto it = std::lower_bound(peaks.begin(), peaks.end(), expected - tolerance,
        [](const Peak& p, double v) { return p.hz < v; });
    const Peak* best = nullptr;
    for (; it != peaks.end() && it->hz <= expected + tolerance; ++it) {
        if (!best || best->amplitude < it->amplitude) best = &*it;
    }
    return best;
}

}  // namespace

void MonoEngine::checkSeriesTransitions(HopEvidence& hop, double hmmEnvRms, bool attackBlank) {
    if (!hop.chromaticMode || ctx_.config_.inputProfile != InputProfile::mic ||
        !hmm_.isVoiced() || hmm_.voicedHops_ < 5 || hop.liveOctaveUpHz > 0.0 ||
        hop.prePllTracks < 3 || hop.prePllConf < 0.62 || hop.prePllF0 <= 0.0 ||
        !hop.shortTreblePeaks) return;
    const double f = hop.prePllF0;
    if (f < 74.0 || f > 550.0 || std::abs(cents(f, hmm_.activeHz_)) > 40.0) return;
    const auto& bank = hop.peaks;
    const auto& fast = *hop.shortTreblePeaks;
    const auto* root = strongestNear(bank, f, std::max(1.12 * bank.bin, 0.027 * f));
    if (!root || root->amplitude < 0.10 * bank.strongest || root->snr < 1.7) return;
    auto& current = hop.stateObs[static_cast<std::size_t>(hmm_.activeState_)];
    for (auto& next : hop.stateObs) {
        if (!next.valid || next.score < 1.25 || next.stateIdx == hmm_.activeState_) continue;
        const bool nominated = legatoSwitchHops_ && legatoTargetHz_ > 0.0 &&
            std::abs(cents(next.hz, legatoTargetHz_)) < 48.0;
        if (next.hz > f * 6.0) {
            // Withdraw the forced handoff only. The new line can win on
            // its own merits, without suppressing a live lower series.
            if (nominated && current.valid && current.score > 2.0 &&
                explainsUpperLine(bank, f, next.hz)) {
                legatoSwitchHops_ = 0;
                legatoTargetHz_ = 0.0;
            }
            continue;
        }
        const int order = static_cast<int>(std::round(next.hz / f));
        if ((order != 4 && order != 5) || std::abs(cents(next.hz, order*f)) > 44.0 ||
            !hop.subBassPeaks) continue;
        const auto& slow = *hop.subBassPeaks;
        const auto* earlier = strongestNear(slow, next.hz, 0.024 * next.hz);
        const auto* line = nearestPeak(bank, next.hz, std::max(0.86 * bank.bin, 0.012 * next.hz));
        const auto* recent = nearestPeak(fast, next.hz, std::max(fast.bin, 0.014 * next.hz));
        if (!line || root->amplitude < line->amplitude * 0.20 ||
            (recent && recent->amplitude > line->amplitude * 1.65)) continue;
        const bool ringing = earlier && earlier->snr >= 1.8 && earlier->amplitude >= line->amplitude * 0.12;
        const bool phaseLocked = lockIn_.trackConfidence(order - 1) > 0.65 &&
            lockIn_.trackHz(order - 1) > 0.0 &&
            std::abs(cents(lockIn_.trackHz(order - 1), next.hz)) < 28.0;
        if (!ringing && !phaseLocked &&
            !(hop.prePllTracks >= 4 && root->amplitude > line->amplitude * 0.55 &&
              root->snr >= 2.5 && earlier && earlier->snr >= 1.5)) continue;
        int support = 0;
        for (int k = 2; k <= 6; ++k) {
            if (k == order) continue;
            const auto* p = strongestNear(bank, k*f, std::max(bank.bin, k*f * 0.019));
            if (p && p->amplitude >= bank.strongest * 0.055 && p->snr >= 1.20) ++support;
        }
        if (support == 0 || (support == 1 && (hop.prePllTracks < 4 ||
            root->amplitude < line->amplitude * 0.42))) continue;
        // A candidate can be strong without actually winning. Preserve
        // the complete posterior in that case, including legitimate gaps
        // and tuning across a semitone boundary. Preview only after all
        // the spectral checks, with no changes to the live tracker.
        auto preview = hmm_;
        const auto winner = preview.step(hop.stateObs, hop.nActiveVoices, hop.onsetActive,
            hop.hardPluckOnset, attackBlank, hop.strongMode, true, hmmEnvRms, hop.baseGate,
            hop.semitoneSwitchOnset, hop.confirmedTrebleRestrike, 0.0, 0);
        if (!winner.valid || winner.stateIdx != next.stateIdx) continue;

        // Only restore the existing PLL trajectory, never divide the
        // contested line to manufacture a new fundamental.
        if (!current.valid) {
            if (resolveHmmStateIndex(f, hmm_.activeMatchedStr_) != hmm_.activeState_) continue;
            current = {true, hmm_.activeState_, hmm_.activeMatchedStr_, f,
                       hmm_.activeTargetHz_, 1.8, hop.prePllConf, 0.65};
        }
        current.score = std::max(1.8, current.score);
        next.score = std::min(next.score, current.score - 0.65);
        return;
    }
}

// A crest can disappear long enough for the tracker to switch states.
// Correct only the published estimate, and only for a measured lower
// series that predates the switch or has a resolved stretched ladder.
double MonoEngine::corroboratedRoot(const HopEvidence& hop, double high) const {
    if (!hop.subBassPeaks || !hop.shortTreblePeaks) return 0.0;
    const auto& bank = hop.peaks;
    const auto& slow = *hop.subBassPeaks;
    if (bank.strongest < 2.5 * hop.baseGate || bank.bgNoiseRatio > 0.30) return 0.0;
    const bool missing = high <= 0.0;
    if (missing) {
        // If a complete low series survives a brief dropout, the loudest
        // line may alternate between orders three and five. Only follow
        // the fifth if the lower lines independently agree in two windows.
        const double prior = (recoveredSequence_ && ctx_.sequence_ == recoveredSequence_ + 1)
            ? recoveredHz_ : (hmm_.releaseAnchorHops_ ? hmm_.releaseAnchorHz_ : 0.0);
        if (prior >= 112.0 && prior <= 325.0) {
            const auto* fifth = strongestNear(bank, 5 * prior, 0.14 * prior);
            if (fifth && fifth->snr >= 5.0 && fifth->amplitude > 0.45 * bank.strongest) high = fifth->hz;
        }
    }
    if (high <= 0.0) {
        const auto top = std::max_element(bank.peaks.begin(), bank.peaks.end(),
            [](const Peak& a, const Peak& b) { return a.amplitude < b.amplitude; });
        if (top == bank.peaks.end()) return 0.0;
        high = top->hz;
    }
    if (high < 560.0 || high > 1650.0) return 0.0;
    const auto* line = strongestNear(bank, high, 0.012 * high);
    if (!line || line->snr < 3.2 || line->amplitude < 0.26 * bank.strongest) return 0.0;
    const auto* attack = strongestNear(*hop.shortTreblePeaks, high, 0.013 * high);
    if (attack && attack->amplitude > line->amplitude * 1.60) return 0.0;

    for (int order : {4, 5}) {
        const double guide = line->hz / order;
        const auto nearRoot = [&](double hz) {
            return hz > 0.0 && std::abs(cents(guide, hz)) < 62.0;
        };
        const bool linked = (hmm_.prevNoteHops_ && nearRoot(hmm_.prevNoteHz_)) ||
            (hmm_.releaseAnchorHops_ && nearRoot(hmm_.releaseAnchorHz_)) ||
            (recoveredSequence_ && ctx_.sequence_ == recoveredSequence_ + 1 && nearRoot(recoveredHz_));
        if (!linked && order == 4 && (missing || hmm_.voicedHops_ < 4)) continue;
        const auto* fundamental = strongestNear(bank, guide, guide * 0.027);
        const auto* earlier = strongestNear(slow, guide, guide * 0.030);
        if (!fundamental || !earlier || fundamental->snr < (linked ? 1.75 : 2.3) || earlier->snr < (linked ? 1.65 : 2.0) ||
            fundamental->amplitude < line->amplitude * (linked ? 0.24 : 0.35) ||
            earlier->amplitude < slow.strongest * 0.14 ||
            std::abs(cents(fundamental->hz, earlier->hz)) > 36.0) continue;

        int hits = 0;
        const bool shared = linked || (order == 4 && fundamental->snr > 3.0 &&
            fundamental->amplitude > line->amplitude * 0.48 &&
            earlier->amplitude >= slow.strongest * 0.36 && earlier->snr >= 3.2);
        if (order == 4 && !shared) continue;
        double sum = fundamental->hz, weight = 1.0;
        for (int k = 2; k <= 6; ++k) {
            if (k == order) continue;
            const auto* p = strongestNear(bank, guide * k, guide * k * 0.021);
            if (!p || p->snr < (shared ? 1.3 : 3.0) ||
                p->amplitude < line->amplitude * (shared ? 0.065 : 0.13)) continue;
            ++hits;
            if (k < order) {
                sum += k * p->hz;
                weight += k*k;
            }
        }
        if (hits < (shared ? 2 : 3) || weight <= 1.0) continue;
        if (!linked && order == 4 && weight < 10.0 && hits < 3) continue;
        const double measured = sum / weight;
        const double spread = cents(guide, measured);
        if (spread < (shared ? -13.0 : 8.0) || spread > 39.0 ||
            std::abs(cents(measured, fundamental->hz)) > 31.0) continue;
        return measured;
    }
    return 0.0;
}

}  // namespace model110::detail
