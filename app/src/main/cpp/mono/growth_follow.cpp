#include "mono/mono_engine.hpp"

namespace model110::detail {

void CausalPitchHmm::adopt(const SwipeCandidate& c) noexcept {
    logPost_.fill(-6.0);
    logPost_[static_cast<std::size_t>(c.stateIdx)] = 0.0;
    activeState_ = c.stateIdx;
    activeHz_ = c.hz;
    activeTargetHz_ = c.targetHz;
    activeClarity_ = c.clarity;
    activeMatchedStr_ = c.matchedString;
    releaseEnvRms_ = minPostReleaseRms_ = 0.0;
    releaseGuardHops_ = 0;
    voicedHops_ = 1;
}

// Hold the note that grew at the pluck while its own harmonics keep sounding.
// Only used when other strings were already ringing; a note played into
// silence is left entirely to the normal selection. If nothing was on display
// before the pluck, the normal choice stands unless it rests on vibrations that
// did not grow, which is how a phantom is built.
void MonoEngine::followGrowth(HopEvidence& hop) noexcept {
    if (!hop.chromaticMode || ctx_.config_.inputProfile != InputProfile::mic) {
        grownHz_ = 0.0;
        grownWatch_ = 0;
        return;
    }
    const auto& v = growth_.verdict();
    if (v.serial != grownSerial_) {
        grownSerial_ = v.serial;
        grownHz_ = v.ringing && v.before > 0.0 ? v.hz : 0.0;
        grownWatch_ = v.ringing && v.before <= 0.0 ? 42u : 0u;
        grownLost_ = 0;
    }
    if (grownWatch_ > 0) {
        --grownWatch_;
        const double shown = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
        if (shown > 0.0 && (std::abs(cents(shown, v.hz)) <= 72.0 || growth_.support(shown) < 0.35)) {
            grownHz_ = v.hz;
            grownWatch_ = 0;
        }
    }
    if (grownHz_ <= 0.0) return;

    const PeakFrame& pf = hop.peaks;
    double all = 0.0, own = 0.0, weight = 0.0, offset = 0.0;
    for (const auto& p : pf.peaks) all += p.amplitude * p.amplitude;
    for (int k = 1; k <= 10; ++k) {
        const double at = k * grownHz_;
        if (at > hop.upperHz) break;
        const auto* p = nearestPeak(pf, at, std::max(pf.bin * 0.6, at * 0.02));
        if (!p) continue;
        own += p->amplitude * p->amplitude;
        const double w = p->amplitude / std::sqrt(static_cast<double>(k));
        weight += w;
        offset += w * cents(p->hz / k, grownHz_);
    }
    if (weight <= 0.0 || own < 0.12 * all) {
        if (++grownLost_ > 12) grownHz_ = 0.0;
        if (weight <= 0.0) return;
    } else {
        grownLost_ = 0;
        grownHz_ *= std::exp2(std::clamp(offset / weight, -30.0, 30.0) / 1200.0);
    }
    if (grownHz_ <= 0.0) return;

    double target = 0.0;
    int match = -1;
    if (!resolveMonoTarget(grownHz_, target, match)) return;
    const int state = resolveHmmStateIndex(grownHz_, match);
    auto& mine = hop.stateObs[static_cast<std::size_t>(state)];
    if (!mine.valid || std::abs(cents(mine.hz, grownHz_)) > 60.0) {
        mine = {true, state, match, grownHz_, target, 3.0, 0.80, 0.55};
        hop.fromShortTreble[static_cast<std::size_t>(state)] = false;
        hop.fromSubBass[static_cast<std::size_t>(state)] = false;
    }
    mine.score = std::max(mine.score, 2.4);
    for (auto& c : hop.stateObs)
        if (c.valid && std::abs(cents(c.hz, grownHz_)) > 72.0) c = SwipeCandidate{};
    if (!hmm_.isVoiced() || std::abs(cents(hmm_.activeHz_, grownHz_)) > 72.0) hmm_.adopt(mine);
}

}  // namespace model110::detail
