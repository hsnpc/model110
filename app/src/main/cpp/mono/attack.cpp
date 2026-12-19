#include "mono/mono_engine.hpp"

namespace model110::detail {

namespace {

// A sparse but genuine bass may lack 1f entirely. Require at least
// two fading harmonics and two resolved lines outside that series.
// Independent low support or a persistent upper family vetoes the split.
template <class Amplitude>
bool isolatedUpperLine(const PeakFrame& pf, const Peak& lead, double level,
                       double low, double bin, const Amplitude& amplitude) noexcept {
    int unrelated = 0, fading = 0;
    double lastLine = 0.0;
    for (const auto& l : pf.peaks) {
        if (l.amplitude < level * 0.045 || l.snr < 3.0 ||
            l.sharpness < 0.42 || std::abs(l.hz - lead.hz) < 2.0 * bin) continue;
        if (l.hz < low * 3.25 || l.hz > lead.hz * 1.05) return false;
        const double now = amplitude(l.hz);
        if (now > lead.amplitude * 0.28) return false;
        if (now > 0.30 * l.amplitude || l.hz - lastLine < 2.0 * pf.bin) continue;
        lastLine = l.hz;
        const double order = l.hz / low;
        if (std::abs(order - std::round(order)) >= 0.16) ++unrelated;
        else if (l.amplitude >= level * 0.20) ++fading;
    }
    return unrelated >= 2 && fading >= 2;
}

}  // namespace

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

    // A second strike can refresh both a sparse root and its inharmonic
    // mode after the original handoff has expired. Require the same pair
    // and a resolved rise in each line before offering the root again.
    if (a.root > 0.0 && a.upper > 0.0 && !a.remaining && hmm_.isVoiced() &&
        std::abs(cents(a.root, hmm_.activeHz_)) < 40.0 &&
        hop.liveOctaveUpHz <= 0.0 && hop.shortLadderHz <= 0.0 && a.count == a.recent.size()) {
        const auto* root = nearestPeak(fast, a.root, a.root * 0.016);
        const auto* mode = nearestPeak(fast, a.upper, a.upper * 0.010);
        if (root && mode && root->snr >= 4.0 && root->coherence >= 0.65 &&
            root->amplitude >= std::max(fast.strongest * 0.50, hop.baseGate * 3.0) &&
            mode->snr >= 4.0 && mode->amplitude >= root->amplitude * 0.05 &&
            mode->amplitude <= root->amplitude * 0.50 &&
            std::max(amplitude(2 * a.root), amplitude(3 * a.root)) < root->amplitude * 0.12) {
            for (std::size_t age = 1; age <= a.recent.size(); ++age) {
                if (previous(a.root, age) < root->amplitude * 0.30 &&
                    previous(a.upper, age) < mode->amplitude * 0.35) {
                    a.remaining = 6;
                    break;
                }
            }
        }
    }

    // Two separately ringing lines can later be scored as adjacent
    // partials of a lower note. Require a previously verified sparse
    // strike, a stable pair and no independent low partial. Stop at the
    // established-note boundary so a quiet tail cannot renew the rescue.
    if (a.root > 0.0 && hmm_.isVoiced() && hmm_.voicedHops_ >= 4 && hmm_.voicedHops_ <= 24 &&
        std::abs(cents(hmm_.activeHz_, a.root)) < 40.0) {
        const auto* ref = nearestPeak(fast, a.root, a.root * 0.017);
        if (ref && ref->snr >= 7.0 && ref->coherence >= 0.80 &&
            ref->amplitude > std::max(fast.strongest * 0.65, 3.0 * hop.baseGate) &&
            previous(ref->hz, 4) > ref->amplitude * 0.45) {
            const double level = ref->amplitude;
            for (auto& c : hop.stateObs) {
                if (!c.valid || c.hz <= 0.0 || c.hz > 180.0 || ref->hz < 1.95 * c.hz ||
                    ref->hz > 4.1 * c.hz || !CausalPitchHmm::isUpperIntegerOvertone(ref->hz, c.hz)) continue;
                const int order = static_cast<int>(std::lround(ref->hz / c.hz));
                const auto partner = [&](int k) {
                    const double hz = k * c.hz;
                    return amplitude(hz) > level * 0.22 && previous(hz, 4) > level * 0.20;
                };
                if (!partner(order + 1) && (order <= 2 || !partner(order - 1))) continue;
                const auto lowSupport = [&](const PeakFrame& bank) {
                    const int limit = order >= 4 ? 2 : 1;
                    for (int h = 1; h <= limit; ++h) {
                        const auto* p = nearestPeak(bank, h * c.hz, h * c.hz * 0.018);
                        if (p && p->snr >= 2.0 && p->amplitude >= level * 0.045) return true;
                    }
                    return false;
                };
                if (lowSupport(hop.peaks) || (hop.subBassPeaks && lowSupport(*hop.subBassPeaks))) continue;
                c.score = std::min(c.score, 1.0);
                a.remaining = std::max(a.remaining, 2u);
            }
        }
    }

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
    const Peak* possible = nullptr;
    double jointRise = 0.0;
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
            // A tone can disappear into the learned floor of the short
            // window while remaining strong and resolved in the main bank.
            // Only borrow an established anchor for a clean independent rise.
            const double oldNow = amplitude(old);
            const bool mainAnchor = tail == 0.0 && oldNow == 0.0 &&
                hmm_.isVoiced() && hmm_.voicedHops_ >= 6 && old == active &&
                p.snr >= 16.0 && p.coherence >= 0.85 && p.sharpness >= 0.78 &&
                recent >= v * 0.40 && before < v * 0.15 && v >= fast.strongest * 0.80 &&
                fast.bgNoiseRatio < 0.08 && v > 4.0 * hop.baseGate;
            double anchor = tail;
            if (mainAnchor) {
                const auto* prev = nearestPeak(hop.peaks, old, 0.012 * old);
                if (!prev || prev->snr < 8.0 || prev->coherence < 0.80 ||
                    prev->amplitude < hop.peaks.strongest * 0.75 ||
                    prev->amplitude < v * 0.25 || prev->amplitude > v * 1.50 ||
                    std::max(hop.peaks.cleanAmpNearHz(2*old), hop.peaks.cleanAmpNearHz(3*old)) >
                        prev->amplitude * 0.12) continue;
                anchor = prev->amplitude;
            }
            if (before > v * 0.35 || recent > v * 1.35 ||
                anchor < v * 0.14 || oldNow > 1.30 * tail ||
                std::max(amplitude(2*f), amplitude(3*f)) > v * 0.17) continue;
            const double oldSeries = std::max({previous(old * 2, 3), previous(old * 3, 3),
                previous(old * 2, 4), previous(old * 3, 4), previous(old * 4, 3), previous(old * 4, 4)});
            if (oldSeries > anchor * 0.22) continue;
            // Neither a new lower line nor the older note's resolved series
            // should explain this peak. Piano strikes commonly bring up
            // several partials together, including non-integral pairs.
            if (hop.shortLadderHz > 0.0 ||
                std::max(amplitude(2*old), amplitude(3*old)) > anchor * 0.20) continue;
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
            double bright = 0.0;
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
                    if (p.sharpness < 0.68 && (p.snr < 9.0 || oldNow < v * 0.30)) continue;
                }
            } else {
                // Above the middle register a single adjacent line can be
                // another part of the same attack. Leave that case to the
                // normal scorer unless a separate mode corroborates it.
                const double distance = std::abs(cents(f, old));
                if (p.snr < 8.0 || p.coherence < 0.84 || p.sharpness < 0.68 ||
                    recent < v * 0.20 || before > v * 0.23 || oldSeries > anchor * 0.07 ||
                    std::max(amplitude(2*f), amplitude(3*f)) > v * 0.07 ||
                    std::max(amplitude(2*old), amplitude(3*old)) > anchor * 0.13 ||
                    (std::max(f, old) > 700.0 && distance < 135.0)) continue;
                // Once both tails fall away, a dominant new line need
                // not wait for a measurable remainder of the older note.
                const bool takeover = resolvingTail && p.snr >= 12.0 && p.coherence >= 0.90 &&
                    v > fast.strongest * 0.90 && distance > 135.0;
                if (!mainAnchor && !takeover && (oldNow < anchor * 0.23 ||
                    (oldNow < v * 0.40 && oldNow < anchor * 0.44))) continue;
                // A large interval alone gives little evidence either way.
                // Nominate one line, then require a separate window to see
                // the rise before starting a verified legato transition.
                if (mainAnchor || (!takeover && distance > 620.0)) {
                    const auto* slow = nearestPeak(hop.peaks, f, std::max(2.1 * hop.peaks.bin, 0.015 * f));
                    if (!slow || slow->amplitude < v * 0.025 || slow->amplitude > v * 0.80 ||
                        recent < v * 0.40 || oldNow > 1.10 * tail) continue;
                    if (p.coherence < 0.85 || p.sharpness < 0.80 || p.snr < 10.0 ||
                        (v < fast.strongest * 0.60 && oldNow > v * 0.75)) {
                        if (!possible || possible->amplitude < v) possible = &p;
                        continue;
                    }
                    // Two inharmonic modes can rise together. The brighter
                    // mode must be new as well, and unrelated to the old note.
                    for (const auto& h : fast.peaks) {
                        if (h.hz < 2.2 * f || h.amplitude < v || h.amplitude > 2.5 * v ||
                            h.snr < 6.0 || h.sharpness < 0.55 || h.coherence < 0.70 ||
                            std::abs(h.hz / f - std::round(h.hz / f)) < 0.20 ||
                            previous(h.hz, 1) < 0.25 * h.amplitude ||
                            std::max(previous(h.hz, 3), previous(h.hz, 4)) > 0.20 * h.amplitude ||
                            CausalPitchHmm::isUpperIntegerOvertone(h.hz, old)) continue;
                        bright = h.hz;
                        break;
                    }
                }
            }
            jointRise = bright;
            upper = bright > 0.0 ? bright : mode;
            fresh = &p;
        }
    }

    // A decaying cluster can leave the tracker unvoiced or latched to
    // a common divisor. Check for a new line relative to the observed
    // tails, even if the previous winner no longer explains any of them.
    const bool sparse = !fresh && hop.liveOctaveUpHz <= 0.0 && hop.shortLadderHz <= 0.0;
    if (sparse && a.count == a.recent.size() && fast.bgNoiseRatio < 0.14 && fast.rawHiFlatness < 0.80) {
        for (const auto& p : fast.peaks) {
            const double f = p.hz, v = p.amplitude;
            if (f < 195.0 || f > 1145.0 || v < fast.strongest * 0.68 || v < 5.0 * hop.baseGate ||
                p.snr < 12.0 || p.coherence < 0.85 || p.sharpness < 0.45 ||
                previous(f, 1) < v * 0.30 || std::max(previous(f, 3), previous(f, 4)) > v * 0.16 ||
                std::max(amplitude(2*f), amplitude(3*f)) > v * 0.08 ||
                (old > 0.0 && std::abs(cents(old, f)) < 75.0)) continue;

            // A step down can make a new second partial the leading line.
            // Check the half-frequency in both windows. The root and
            // the previous note may be unresolved in the short window.
            const auto* half = nearestPeak(hop.peaks, 0.5 * f, 0.010 * f);
            if (amplitude(0.5 * f) > 0.32 * v ||
                (half && half->amplitude > 0.04 * v && old > 0.0 &&
                 std::abs(cents(0.5 * f, old)) < 250.0)) continue;

            // The same line must be emerging in the slower window.
            // A settled line in both banks can be a beating partial.
            const auto* emerging = nearestPeak(hop.peaks, f, std::max(hop.peaks.bin * 2.1, f * 0.011));
            if (!emerging || emerging->amplitude < v * 0.035 || emerging->amplitude > v * 0.72) continue;

            // Require two resolved neighbors. At least one must also
            // have been ringing in both short windows before this rise.
            bool anchor = false, conflict = false;
            int others = 0;
            double lastLine = 0.0;
            for (const auto& l : hop.peaks.peaks) {
                if (l.amplitude < 0.14 * v || l.snr < 3.0 || l.sharpness < 0.45 ||
                    std::abs(l.hz - f) < 1.8 * fast.bin) continue;
                if (l.hz < 190.0 || CausalPitchHmm::isIntegerHarmonicOrSub(l.hz, f)) {
                    conflict = true;
                    break;
                }
                if (l.hz > 1145.0 || l.coherence < 0.70 || l.hz - lastLine < 1.35 * fast.bin) continue;
                lastLine = l.hz;
                ++others;
                const double tail = std::min(previous(l.hz, 3), previous(l.hz, 4));
                if (anchor || tail < 0.35 * v || l.amplitude < v * 0.40) continue;
                const double now = amplitude(l.hz);
                if (now >= v * 0.25 && now <= tail * 1.18 &&
                    std::max(amplitude(2*l.hz), amplitude(3*l.hz)) < tail * 0.10)
                    anchor = true;
            }
            if (!conflict && anchor && others >= 2) {
                // A partial of a fading note can split and rise in the
                // short window. Protect a still-resolved harmonic family
                // with low orders outside the proposed new line.
                if (old > 0.0) {
                    int count = 0;
                    bool lowOrder = false;
                    for (int k = 1; k <= 8; ++k) {
                        const double hz = k * old;
                        if (std::abs(hz - f) < 1.8 * fast.bin) continue;
                        const auto* line = nearestPeak(hop.peaks, hz, std::min(0.3 * old, 0.016 * hz));
                        if (!line || line->amplitude < 0.30 * v || line->snr < 4.0 ||
                            line->coherence < 0.70) continue;
                        lowOrder |= k <= 3;
                        ++count;
                    }
                    if (lowOrder && count >= 3) continue;
                }
                fresh = &p;
                break;
            }
        }
    }
    const bool restart = sparse && fresh && gap;

    // An attack may precede the start of the short history. Only
    // reconsider an early bass if its apparent series is disintegrating
    // and there is independent evidence of other ringing pitches.
    bool isolated = false;
    if (sparse && !fresh && a.count >= 2 && fast.bgNoiseRatio < 0.12 &&
        old < 180.0 && hmm_.voicedHops_ < 12) {
        const Peak* lead = nullptr;
        for (const auto& q : fast.peaks) {
            if (q.hz <= 1145.0 && q.amplitude >= 0.88 * fast.strongest && q.snr >= 8.0 &&
                q.sharpness >= 0.75 && q.coherence >= 0.80 &&
                (!lead || q.amplitude > lead->amplitude)) lead = &q;
        }
        if (lead && previous(lead->hz, 1) >= lead->amplitude * 0.60 &&
            previous(lead->hz, 2) >= lead->amplitude * 0.60) {
            const double f = lead->hz;
            const auto& pf = hop.peaks;
            const auto* ref = nearestPeak(pf, f, std::max(pf.bin, f * 0.012));
            if (ref && ref->amplitude >= lead->amplitude * 0.77 && ref->snr >= 15.0 &&
                ref->sharpness >= 0.70 && ref->coherence >= 0.75) {
                for (auto& c : hop.stateObs) {
                    if (!c.valid || c.hz < 30.0 || c.hz >= 180.0 || f < 4.5 * c.hz ||
                        (old > 0.0 && std::abs(cents(c.hz, old)) > 45.0) ||
                        !CausalPitchHmm::isUpperIntegerOvertone(f, c.hz)) continue;
                    if (isolatedUpperLine(pf, *lead, ref->amplitude, c.hz, fast.bin, amplitude)) {
                        c = {};
                        isolated = true;
                        fresh = lead;
                        break;
                    }
                }
            }
        }
    }

    // Recheck a measured sparse note one hop at a time while lower
    // neighbors still compete. Stop on a new attack or loss of the peak.
    if (sparse && !fresh && !a.remaining && a.root > 0.0 && a.upper <= 0.0 &&
        hmm_.isVoiced() && hmm_.voicedHops_ < 20 && std::abs(cents(hmm_.activeHz_, a.root)) < 40.0) {
        const auto* leader = nearestPeak(fast, a.root, 0.017 * a.root);
        if (leader && leader->amplitude >= fast.strongest * 0.74 && leader->snr >= 7.0 &&
            leader->coherence > 0.80 && leader->sharpness >= 0.64 &&
            previous(a.root, 1) >= leader->amplitude * 0.57 &&
            previous(a.root, 2) >= leader->amplitude * 0.57) {
            int others = 0;
            double lastLine = 0.0;
            for (const auto& l : hop.peaks.peaks) {
                if (l.hz <= 0.42 * a.root || l.hz >= 0.93 * a.root ||
                    l.amplitude < 0.14 * leader->amplitude || l.snr < 3.0 ||
                    l.sharpness < 0.45 || l.coherence < 0.7 || l.hz - lastLine < 1.35 * fast.bin) continue;
                lastLine = l.hz;
                if (!CausalPitchHmm::isUpperIntegerOvertone(a.root, l.hz) && ++others >= 2) {
                    a.remaining = 1;
                    break;
                }
            }
        }
    }

    // A provisional line only enters an empty observation slot.
    // It cannot trigger the legato boost or suppress another voice.
    if (!fresh && possible && !a.remaining) {
        double target;
        int str;
        if (resolveMonoTarget(possible->hz, target, str)) {
            const int idx = resolveHmmStateIndex(possible->hz, str);
            auto& candidate = hop.stateObs[idx];
            if (!candidate.valid) {
                candidate = {true, idx, str, possible->hz, target, 1.50, possible->coherence,
                             possible->snr / (possible->snr + 14.0)};
                hop.fromShortTreble[idx] = true;
                hop.fromSubBass[idx] = false;
            }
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
    // Offer one new observation per hop for six hops per rise. Keep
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
    // A much brighter simultaneous mode can outscore the struck line
    // again one hop later. Recheck both lines during the initial handoff.
    // A later independent attack at the upper pitch must still be eligible.
    const double modeLevel = a.upper > 0.0 ? amplitude(a.upper) : 0.0;
    if (a.upper > 0.0 && (jointRise > 0.0 || (!fresh && a.remaining >= 2 &&
        a.upper > 2.2 * a.root && std::abs(a.upper / a.root - std::round(a.upper / a.root)) > 0.20 &&
        modeLevel <= 1.45 * previous(a.upper, 2) &&
        modeLevel >= pk->amplitude &&
        modeLevel < pk->amplitude * 2.5 &&
        pk->coherence > 0.85 && pk->snr > 8.0))) {
        for (auto& other : hop.stateObs)
            if (other.valid && std::abs(cents(other.hz, a.upper)) < 35.0)
                other.score = std::min(other.score, 1.35);
    }
    // A verified independent rise can interrupt the post-release
    // guard. The harmonic handoff applies only to the competing bass.
    if (restart) {
        hop.onsetActive = true;
        c.score = std::max(c.score, 4.0);
    }
    // The cluster test above already requires two unrelated tails and
    // an independently rising, measured peak. Recheck the first three
    // orders before overriding a false common divisor of those tails.
    if (sparse && fresh && !isolated && active > 0.0 && active < 180.0 &&
        fresh->hz > active * 4.0 && CausalPitchHmm::isUpperIntegerOvertone(fresh->hz, active)) {
        bool supported = false;
        for (int n = 1; n <= 3; ++n) {
            const auto* low = nearestPeak(hop.peaks, n * active, 0.018 * n * active);
            if (low && low->snr >= 3.0 && low->amplitude > 0.08 * fresh->amplitude)
                supported = true;
        }
        if (!supported) {
            hop.liveOctaveUpHz = fresh->hz;
            if (hmm_.isVoiced()) hop.stateObs[hmm_.activeState_] = {};
        }
    }
    if (isolated) {
        const double refHz = hmm_.isVoiced() ? hmm_.activeHz_ : hmm_.releaseAnchorHz_;
        if (refHz > 0.0 && refHz < 180.0 && CausalPitchHmm::isUpperIntegerOvertone(pk->hz, refHz)) {
            hop.liveOctaveUpHz = pk->hz;
            if (hmm_.isVoiced()) hop.stateObs[hmm_.activeState_] = {};
        }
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
