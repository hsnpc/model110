#include "mono/mono_engine.hpp"
#include <utility>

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

MonoEngine::Voices MonoEngine::voices(const PeakFrame& pf, double hz, double upperHz) noexcept {
    Voices v;
    const auto clear = [](const Peak& p) noexcept { return p.snr >= 4.0 && p.sharpness >= 0.40 && p.coherence >= 0.45; };
    for (const auto& p : pf.peaks) {
        const double e = p.amplitude * p.amplitude;
        v.all += e;
        // Higher up the harmonics of a stiff string lie too close to tell.
        if (!clear(p) || p.hz > 10.5 * hz) continue;
        const double k = std::max(1.0, std::round(p.hz / hz));
        if (std::abs(cents(p.hz, k * hz)) > 60.0) v.beside += e;
    }
    for (int k = 1; k <= 10; ++k) {
        const double at = k * hz;
        if (at > upperHz) break;
        const auto* p = nearestPeak(pf, at, std::max(pf.bin * 0.6, at * 0.02));
        if (!p || !clear(*p)) continue;
        const double off = cents(p->hz / k, hz);
        if (std::abs(off) > 40.0) continue;
        const double e = p->amplitude * p->amplitude, w = p->amplitude / std::sqrt(static_cast<double>(k));
        v.own += e;
        if (k % 2) v.odd += e;
        if (k % 3) v.third += e;
        v.weight += w;
        v.offset += w * off;
    }
    return v;
}

// Once the plucked note has faded, what is left of it, or the room, is not a
// new note. Only the same note may come back until something is plucked, the
// sound swells and stays, or a clear tone beside the old note goes on.
void MonoEngine::waitForGrowth(HopEvidence& hop) noexcept {
    if (fadedHz_ <= 0.0) return;
    const double level = hop.peaks.musicalRms;
    fadedRms_ = std::min(fadedRms_, level);
    swellHops_ = level > 1.7 * fadedRms_ + 0.05 * hop.baseGate ? swellHops_ + 1 : 0;
    const Voices v = voices(hop.peaks, fadedHz_, hop.upperHz);
    besideHops_ = v.beside > 0.40 * v.all && v.beside > 3.0 * v.own ? besideHops_ + 1 : 0;
    if (swellHops_ >= 12 || besideHops_ >= 12 || --fadedHops_ == 0) {
        fadedHz_ = 0.0;
        return;
    }
    for (auto& c : hop.stateObs)
        if (c.valid && std::abs(cents(c.hz, fadedHz_)) > 72.0) c = SwipeCandidate{};
}

void MonoEngine::fade(HopEvidence& hop, double hz) noexcept {
    fadedHz_ = hz;
    fadedRms_ = hop.peaks.musicalRms;
    fadedHops_ = 420;
    swellHops_ = besideHops_ = 0;
}

// Hold the note that grew at the pluck while its own harmonics keep sounding.
// If nothing was on display before the pluck, the normal choice stands unless
// it explains clearly less of what grew, which is how a phantom is built.
void MonoEngine::followGrowth(HopEvidence& hop) noexcept {
    if (!hop.chromaticMode || ctx_.config_.inputProfile != InputProfile::mic) {
        grownHz_ = wasShownHz_ = 0.0;
        grownWatch_ = 0;
        forgetFaded();
        return;
    }
    const auto& v = growth_.verdict();
    const double shown = hmm_.isVoiced() ? hmm_.activeHz_ : 0.0;
    if (restingHz_ > 0.0) fadedHz_ = std::exchange(restingHz_, 0.0);
    if (v.serial != grownSerial_) {
        grownSerial_ = v.serial;
        // A pluck too soft to be shown in its time says nothing about a later sound.
        const bool named = v.hz > 0.0 && static_cast<double>(input_.end_ - v.at) < 0.6 * input_.rate_;
        const bool hold = named && v.ringing && v.before > 0.0 && !v.soft;
        grownTop_ = grownShare_ = grownOdd_ = grownThird_ = 0.0;
        grownHz_ = hold ? v.hz : 0.0;
        grownWatch_ = named && !hold && !v.sudden ? 42u : 0u;
        grownLost_ = thinHops_ = besideHops_ = sharedHops_ = 0;
        grownBeside_ = 1.0;
        mayFade_ = true;
        fadedHz_ = 0.0;
    }
    grownTop_ = std::max(grownTop_, hop.peaks.musicalRms);
    // Quieter than while the note was ringing.
    const bool died = hop.peaks.musicalRms < 0.6 * grownTop_;
    if (grownWatch_ > 0) {
        --grownWatch_;
        const double r = shown > v.hz ? shown / v.hz : v.hz / std::max(1.0, shown), n = std::round(r);
        const bool related = n >= 2.0 && n <= 24.0 && std::abs(cents(r, n)) < 45.0;
        // Still the note from before the pluck, which has little of what grew.
        const bool stuck = grownWatch_ < 36 && v.before > 0.0 && std::abs(cents(shown, v.before)) <= 72.0;
        if (shown > 0.0 && (std::abs(cents(shown, v.hz)) <= 72.0 || (related && growth_.explains(shown) < 0.70) ||
                            (stuck && growth_.explains(shown) < 0.30))) {
            grownHz_ = v.hz;
            grownWatch_ = 0;
        }
    }
    if (grownHz_ <= 0.0) {
        if (mayFade_ && fadedHz_ <= 0.0 && shown <= 0.0 && wasShownHz_ > 0.0 && v.hz > 0.0 && std::abs(cents(wasShownHz_, v.hz)) <= 72.0 && died) {
            fade(hop, v.hz);
        }
        wasShownHz_ = shown;
        waitForGrowth(hop);
        return;
    }
    wasShownHz_ = shown;

    // Only lines that stand clear of the room keep the note alive and move it.
    const Voices s = voices(hop.peaks, grownHz_, hop.upperHz);
    const double share = s.all > 0.0 ? s.own / s.all : 0.0;
    grownShare_ = std::max(grownShare_, share);
    // The player slid or slurred to another note without plucking.
    const bool slur = s.beside > 0.30 * s.all && s.beside > 3.0 * s.own;
    besideHops_ = slur ? besideHops_ + 1 : 0;
    // Only every second or third harmonic is left while the sound is as full as
    // before: the string was touched at a node, or a wind note jumped up. A
    // bass string dying away loses them too, but more slowly than its level.
    if (share >= 0.5 && !died) {
        grownOdd_ = std::max(grownOdd_, s.odd / s.own);
        grownThird_ = std::max(grownThird_, s.third / s.own);
        const bool thin = (grownOdd_ >= 0.20 && s.odd < 0.05 * s.own) || (grownThird_ >= 0.20 && s.third < 0.05 * s.own);
        thinHops_ = thin ? thinHops_ + 1 : 0;
    } else {
        thinHops_ = 0;
    }
    // A slur to a fifth above or an octave below keeps many of the old
    // harmonics, but brings others that a note sounding alone did not have.
    const double besideShare = s.all > 0.0 ? s.beside / s.all : 0.0;
    grownBeside_ = std::min(grownBeside_, besideShare);
    sharedHops_ = !died && grownBeside_ < 0.10 && besideShare > 0.35 ? sharedHops_ + 1 : 0;
    if (s.weight <= 0.0 || share < (died ? 0.12 : std::max(0.12, 0.25 * grownShare_)))
        grownLost_ += slur ? 4u : died ? 1u : 2u;
    else {
        grownLost_ = 0;
        grownHz_ *= std::exp2(std::clamp(s.offset / s.weight, -30.0, 30.0) / 1200.0);
    }
    const bool left = thinHops_ >= 10 || sharedHops_ >= 10;
    if (grownLost_ > 12 || left) {
        const double hz = grownHz_;
        if (!died || besideHops_ >= 4 || left) {
            grownHz_ = 0.0;
            mayFade_ = !left;
            return;
        }
        clearMonoTrackState();
        fade(hop, hz);
        waitForGrowth(hop);
        return;
    }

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
