#include "mono/mono_engine.hpp"

namespace model110::detail {

void MonoEngine::checkSparseAttack(HopEvidence& hop) noexcept {
    auto& a = attack_;
    if (!hop.chromaticMode || ctx_.config_.inputProfile != InputProfile::mic ||
        !hop.shortTreblePeaks) {
        a = {};
        return;
    }
    const auto& fast = *hop.shortTreblePeaks;
    if (a.sequence + 1 != ctx_.sequence_) a = {};
    a.sequence = ctx_.sequence_;
    const auto previous = [&](double hz, std::size_t age) {
        const double delta = std::max(0.82 * fast.bin, hz * 0.018);
        for (const auto& l : a.recent[age - 1])
            if (std::abs(l.hz - hz) < delta) return l.amp;
        return 0.0;
    };
    const auto amplitude = [&](double hz) {
        const auto* p = nearestPeak(fast, hz, std::max(0.85 * fast.bin, 0.017 * hz));
        return p ? p->amplitude : 0.0;
    };
    // The older note may have dropped out just as a new line starts.
    // A brief jump to a high mode can also hide the original reference.
    // Only consult recent HMM anchors with measured pre-attack energy.
    const bool gap = !hmm_.isVoiced() && hmm_.releaseAnchorHops_ >= 66u;
    const double active = gap ? hmm_.releaseAnchorHz_ : hmm_.activeHz_;
    const bool flash = active > 1450.0 && hmm_.prevNoteHops_ >= 55u;
    const double old = flash ? hmm_.prevNoteHz_ : active;

    // Two separately struck, neighboring pitches can look like a pair of
    // consecutive high orders of an absent bass. Use only
    // the observed pair, never a root inferred from the spacing alone.
    if (a.root > 0.0 && hmm_.isVoiced() && hmm_.prevNoteHops_ > 0 &&
        std::abs(cents(hmm_.activeHz_, a.root)) < 40.0 && hmm_.voicedHops_ >= 3) {
        const double other = hmm_.prevNoteHz_;
        const double joint = std::min(amplitude(a.root), amplitude(other));
        if (joint > fast.strongest * 0.25 && joint > 2.0 * hop.baseGate) {
            for (auto& c : hop.stateObs) {
                if (!c.valid || c.hz <= 0.0 || c.hz > 80.0 || std::min(a.root, other) < 10.0 * c.hz) continue;
                // Long after a sparse handoff, two clear ringing lines can
                // outlast the ordinary score. Let the live line compete
                // against extreme subharmonics without excluding real bass.
                if (hmm_.voicedHops_ > 20 && joint > fast.strongest * 0.50 &&
                    std::min(a.root, other) > 16.0 * c.hz)
                    a.remaining = std::max(a.remaining, 4u);
                const double k = std::round(a.root / c.hz);
                const double j = std::round(other / c.hz);
                if (std::abs(j - k) != 1.0 || std::abs(cents(a.root, k * c.hz)) > 25.0 ||
                    std::abs(cents(other, j * c.hz)) > 25.0) continue;
                const auto supportsBass = [&](const PeakFrame& bank) {
                    for (int h = 1; h <= 8; ++h) {
                        const auto* p = nearestPeak(bank, h * c.hz, std::max(bank.bin, 0.018 * h * c.hz));
                        if (p && p->snr >= 2.0 && p->amplitude > 0.05 * joint) return true;
                    }
                    return false;
                };
                if (!supportsBass(hop.peaks) && !supportsBass(fast) &&
                    (!hop.subBassPeaks || !supportsBass(*hop.subBassPeaks))) {
                    // Recheck the measured line across the next two hops.
                    // Otherwise removing the phantom can leave an observation gap.
                    c = {};
                    a.remaining = std::max(a.remaining, 3u);
                }
            }
        }
    }

    // Restrict the fallback to a separate, resolved rise within the
    // octave. Existing full-series and treble detectors run unchanged.
    const bool resolvingTail = a.remaining && a.root > 0.0 &&
        hmm_.voicedHops_ > 20 && hmm_.prevNoteHops_ > 0 &&
        std::abs(cents(hmm_.activeHz_, a.root)) < 40.0;
    const Peak* fresh = nullptr;
    double upper = 0.0;
    if (a.count == a.recent.size() && (gap || flash || hmm_.voicedHops_ >= 2) && old >= 185.0 && old <= 1145.0 &&
        hop.liveOctaveUpHz == 0.0 && fast.bgNoiseRatio < 0.19 && fast.rawHiFlatness < 0.74) {
        for (const auto& p : fast.peaks) {
            const double f = p.hz, v = p.amplitude;
            if (f < 195.0 || f > 1145.0 || v < fast.strongest * 0.40 || v < 2.0 * hop.baseGate ||
                p.snr < 3.0 || p.coherence < 0.60 || p.sharpness < 0.46 ||
                f > old * 1.90 || old > f * 1.90 ||
                std::abs(f - old) < 1.30 * fast.bin || std::abs(cents(f, old)) < 75.0 ||
                (fresh && v <= fresh->amplitude)) continue;

            // Keep a pre-rise reference while a new peak sharpens. At
            // 48 kHz the third and fourth prior hops are 71 and 95 ms old.
            const double before = std::max(previous(f, 3), previous(f, 4));
            const double recent = previous(f, 1);
            const double tail = std::max(previous(old, 3), previous(old, 4));
            if (before > v * 0.35 || recent > v * 1.35 ||
                tail < v * 0.14 || amplitude(old) > 1.30 * tail ||
                std::max(amplitude(2*f), amplitude(3*f)) > v * 0.17) continue;
            const double oldSeries = std::max({previous(old * 2, 3), previous(old * 3, 3),
                previous(old * 2, 4), previous(old * 3, 4), previous(old * 4, 3), previous(old * 4, 4)});
            if (oldSeries > tail * 0.22) continue;
            // Neither a new lower line nor the older note's resolved series
            // should explain this peak. Piano strikes commonly bring up
            // several partials together, including non-integral pairs.
            if (hop.shortLadderHz > 0.0 ||
                std::max(amplitude(2*old), amplitude(3*old)) > tail * 0.20) continue;
            bool competing = false;
            for (const auto& l : fast.peaks) {
                if (l.hz > 0.82 * f) break;
                if (l.amplitude < 0.32 * v || l.snr < 1.5) continue;
                if (CausalPitchHmm::isUpperIntegerOvertone(f, l.hz) ||
                    (l.amplitude > v * 0.38 && previous(l.hz, 3) < l.amplitude * 0.50)) {
                    competing = true;
                    break;
                }
            }
            if (competing) continue;
            // A separately measured upper mode can corroborate a strike.
            // Do not use it to infer the pitch of an unobserved root.
            double mode = 0.0;
            for (const auto& h : fast.peaks) {
                if (h.hz < f * 2.2 || h.amplitude < v * 0.07 || h.amplitude > v * 1.28 ||
                    h.snr < 4.0 || h.sharpness < 0.45 || h.coherence < 0.45 ||
                    std::abs(h.hz / f - std::round(h.hz / f)) < 0.16 ||
                    std::max(previous(h.hz, 3), previous(h.hz, 4)) > h.amplitude * 0.30 ||
                    amplitude(2*h.hz) > h.amplitude * 0.12) continue;
                if (mode <= 0.0 || h.amplitude > amplitude(mode)) mode = h.hz;
            }
            // With no distinct mode, require two observations of a clean
            // line and a substantial, independently ringing older note.
            if (mode > 0.0) {
                if (recent < v * 0.14) {
                    if (p.snr < 5.0 || p.coherence < 0.80 ||
                        previous(mode, 1) < amplitude(mode) * 0.18) continue;
                    if (p.sharpness < 0.68 && (p.snr < 9.0 || amplitude(old) < v * 0.30)) continue;
                }
            } else {
                // Above the middle register a single adjacent line can be
                // another part of the same attack. Leave that case to the
                // normal scorer unless a separate mode corroborates it.
                const double distance = std::abs(cents(f, old));
                if (p.snr < 8.0 || p.coherence < 0.84 || p.sharpness < 0.68 ||
                    recent < v * 0.20 || before > v * 0.23 || oldSeries > tail * 0.07 ||
                    std::max(amplitude(2*f), amplitude(3*f)) > v * 0.07 ||
                    std::max(amplitude(2*old), amplitude(3*old)) > tail * 0.13 ||
                    (std::max(f, old) > 700.0 && distance < 135.0)) continue;
                // Once both tails fall away, a dominant new line need
                // not wait for a measurable remainder of the older note.
                const bool takeover = resolvingTail && p.snr >= 12.0 && p.coherence >= 0.90 &&
                    v > fast.strongest * 0.90 && distance > 135.0;
                if (!takeover && (distance > 620.0 || amplitude(old) < tail * 0.23 ||
                    (amplitude(old) < v * 0.40 && amplitude(old) < tail * 0.44))) continue;
            }
            upper = mode;
            fresh = &p;
        }
    }

    // Retain the strongest resolved lines in descending level order.
    for (std::size_t i = a.recent.size() - 1; i > 0; --i) a.recent[i] = a.recent[i - 1];
    auto& lines = a.recent.front();
    lines = {};
    for (const auto& p : fast.peaks) {
        if (p.amplitude < fast.strongest * 0.025 || p.amplitude <= lines.back().amp) continue;
        auto i = lines.size() - 1;
        while (i && p.amplitude > lines[i-1].amp) {
            lines[i] = lines[i-1];
            --i;
        }
        lines[i] = {p.hz, p.amplitude};
    }
    if (a.count < a.recent.size()) ++a.count;
    if (a.root > 0.0 && !a.remaining &&
        (!hmm_.isVoiced() || std::abs(cents(a.root, hmm_.activeHz_)) > 40.0)) a.root = 0.0;
    if (fresh) {
        a.root = fresh->hz;
        a.upper = upper;
        a.remaining = 6;
    }
    // One new observation per hop, for at most six hops per rise. Keep
    // the measured frequency and select its own spectrum for phase tracking.
    if (!a.remaining) return;
    const auto* pk = nearestPeak(fast, a.root, a.root * 0.020);
    if (!pk || pk->snr < 2.8 || pk->amplitude < fast.strongest * 0.20 ||
        hop.liveOctaveUpHz > 0.0 || (!fresh && hop.hardPluckOnset &&
        legatoTargetHz_ > 0.0 && std::abs(cents(legatoTargetHz_, a.root)) > 75.0 &&
        (a.upper <= 0.0 || std::abs(cents(legatoTargetHz_, a.upper)) > 48.0) &&
        amplitude(legatoTargetHz_) > pk->amplitude * 1.5)) {
        a.remaining = 0;
        return;
    }
    --a.remaining;
    double target;
    int str;
    if (!resolveMonoTarget(pk->hz, target, str)) return;
    const int idx = resolveHmmStateIndex(pk->hz, str);
    auto& c = hop.stateObs[idx];
    if (!c.valid || c.score < 3.5) {
        c = {true, idx, str, pk->hz, target, 3.5, 0.88, 0.82};
        hop.fromShortTreble[idx] = true;
        hop.fromSubBass[idx] = false;
    }
    if (idx != hmm_.activeState_ && hmm_.isVoiced() && std::abs(cents(hmm_.activeHz_, a.root)) > 75.0) {
        legatoTargetHz_ = pk->hz;
        legatoSwitchHops_ = 1;
    } else if (a.upper > 0.0 && legatoTargetHz_ > 0 &&
               std::abs(cents(legatoTargetHz_, a.upper)) < 48.0) {
        legatoTargetHz_ = 0.0;
        legatoSwitchHops_ = 0;
    }
}

}  // namespace model110::detail
