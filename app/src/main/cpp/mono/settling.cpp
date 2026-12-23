#include "mono/mono_engine.hpp"
#include "mono/settling.hpp"

namespace model110::detail {

LocalSlope localSlope(const FrontEnd& input, std::uint64_t end, double guide,
                      std::size_t width) noexcept {
    const std::size_t n = width ? width : input.hop_;
    const double w = tau * guide / input.rate_;
    const double c = std::cos(w), s = std::sin(w);
    const double cw = std::cos(tau / (2 * n)), sw = std::sin(tau / (2 * n));
    double re = 1.0, im = 0.0, wr = 1.0, wi = 0.0;
    // Three Hann windows, each 2n wide, at n/2 spacing.
    std::array<double, 3> x{}, y{};
    const auto start = end - 3 * n;
    for (std::size_t i = 0; i < 3 * n; ++i) {
        const double a = input.ring_[(start + i) & (ringSize - 1)];
        const double xr = a * re, yi = -a * im;
        if (i < 2 * n) { x[0] += xr * (1 - wr); y[0] += yi * (1 - wr); }
        if (i >= n / 2 && i < 2 * n + n / 2) {
            x[1] += xr * (1 - wi);
            y[1] += yi * (1 - wi);
        }
        if (i >= n) { x[2] += xr * (1 + wr); y[2] += yi * (1 + wr); }
        const double old = re, oldW = wr;
        re = c * re - s * im;
        im = s * old + c * im;
        wr = cw * wr - sw * wi;
        wi = sw * oldW + cw * wi;
    }
    const auto slope = [&](unsigned i) {
        const double step = std::atan2(y[i + 1] * x[i] - x[i + 1] * y[i],
                                       y[i + 1] * y[i] + x[i + 1] * x[i]);
        return cents(guide + step * input.rate_ * 2.0 / (tau * n), guide);
    };
    const double f = slope(0), g = slope(1);
    return {0.5 * (f + g), std::hypot(x[1], y[1]) / n, std::abs(f - g), g - f};
}

namespace {

// Distinguish a repeating turn from a single tuning adjustment. Walk the
// recent carrier backwards, re-centering the phase fit on each observation.
// Require two complete, opposing legs of similar size and stable energy.
struct CycleFit {
    double live = 0.0, level = 0.0, center = 0.0, motion = 0.0;
};

double oscillatingLine(const FrontEnd& input, double guide, double gate, CycleFit& fit) noexcept {
    const auto n = input.hop_;
    if (guide * n < 5.0 * input.rate_ || 2.0 * guide > 0.39 * input.rate_ ||
        input.end_ < 44 * n || 44 * n > ringSize) return 0.0;
    const auto now = localSlope(input, input.end_, guide);
    if (now.level < 3.0 * gate || std::abs(now.offset) > 14.0 || now.spread > 4.0)
        return 0.0;
    double last = now.offset;
    double lo = last, hi = last;
    double peak[3]{};
    unsigned peakAge[3]{};
    unsigned highAt = 0, lowAt = 0;
    double recentTravel = 0.0;
    unsigned count = 0;
    int dir = 0;
    for (unsigned j = 1; j <= 40; ++j) {
        const double center = guide * std::exp2(last / 1200.0);
        const auto old = localSlope(input, input.end_ - j * n, center);
        if (old.level < 0.44 * now.level || old.level > 1.9 * now.level ||
            old.spread > 4.75 || std::abs(old.offset) > 9.5) return 0.0;
        if (j <= 2) recentTravel = std::max(recentTravel, std::abs(old.offset));
        last += old.offset;
        // Stop early on a settled pitch.
        if (j == 5 && hi - lo < 1.0 && std::abs(last - now.offset) < 1.0) return 0.0;
        if ((dir >= 0 && last < hi - 3.0) || (dir <= 0 && last > lo + 3.0)) {
            const int next = dir != 0 ? -dir : (last < hi - 3.0 ? -1 : 1);
            if (dir != 0) {
                peakAge[count] = next < 0 ? highAt : lowAt;
                peak[count++] = next < 0 ? hi : lo;
            }
            dir = next;
            if (count == 3) break;
            hi = lo = last;
            highAt = lowAt = j;
        }
        if (last < lo) { lo = last; lowAt = j; }
        if (last > hi) { hi = last; highAt = j; }
    }
    if (count < 3) return 0.0;
    // At 42 observations/s, this is roughly 1.6 to 2.8 Hz. A single
    // reversal, a faster modulation or a moving center is insufficient.
    const unsigned first = peakAge[1] - peakAge[0], second = peakAge[2] - peakAge[1];
    const double span = std::abs(peak[1] - peak[0]);
    if (first < 5 || second < 5 || first > second + 4 || second > first + 4 ||
        first + second < 15 || first + second > 26 || span < 14.0 || span > 48.0 ||
        std::abs(peak[0] - peak[2]) > 7.0) return 0.0;
    const double center = 0.5 * (peak[1] + peak[0]);

    // The shorter, even-width fit is about 3/4 of a hop more recent.
    // Require both the second harmonic and the signed slope to agree.
    const double recent = guide * std::exp2(now.offset / 1200.0);
    const auto half = 2 * ((n + 2) / 4);
    const auto fresh = localSlope(input, input.end_, recent, half);
    const auto upper = localSlope(input, input.end_, 2.0 * recent, half);
    if (fresh.level < 0.8 * now.level || fresh.level > 1.2 * now.level ||
        upper.level < std::max(2.0 * gate, 0.14 * fresh.level) ||
        std::abs(upper.offset - fresh.offset) > 1.25 ||
        std::abs(upper.change - fresh.change) > 0.6 || std::abs(fresh.offset) > 7.5 ||
        std::abs(fresh.offset - 1.5 * now.change) > 2.2) return 0.0;
    if (std::abs(now.offset + fresh.offset - center) > 0.70 * span) return 0.0;
    for (unsigned k = 0; k < 3; ++k) {
        const auto check = localSlope(input, input.end_ - peakAge[k] * n,
                                      2.0 * guide * std::exp2(peak[k] / 1200.0));
        if (check.level < 0.30 * upper.level || check.level > 2.0 * upper.level ||
            std::abs(check.offset) > 3.0) return 0.0;
    }
    // Blend the observed line with the measured center of this cycle.
    // No equal-tempered grid or stored pitch is used for this estimate.
    // A completed cycle can stay in the window after the player stops.
    // As both short phase slopes settle, follow the measured line fully.
    const double speed = std::max(now.spread, 2.0 * fresh.spread);
    const double fade = std::max(3.0 * speed, recentTravel);
    const double weight = 0.60 + 0.40 * std::clamp(2.0 - fade, 0.0, 1.0);
    const double shift = center + weight * (now.offset + fresh.offset - center);
    fit = {recent * std::exp2(fresh.offset / 1200.0), fresh.level,
           guide * std::exp2(center / 1200.0), fresh.change};
    return guide * std::exp2(shift / 1200.0);
}

// If the root drifts away from two clear upper orders during decay,
// compare relative motion rather than forcing their pitches into tune.
double handoffWeight(const FrontEnd& input, double hz, const LocalSlope& live,
                     double gate) noexcept {
    if (3 * hz >= 0.40 * input.rate_ || std::abs(live.offset) > 4.0) return 0.65;
    const auto prev = localSlope(input, input.end_ - input.hop_, hz);
    if (live.level > prev.level || live.level < 0.75 * prev.level) return 0.65;
    const double sign = live.offset > 0 ? 1.0 : -1.0;
    for (unsigned k = 2; k <= 3; ++k) {
        const auto after = localSlope(input, input.end_, k * hz);
        const auto before = localSlope(input, input.end_ - input.hop_, k * hz);
        if (after.level < std::max(gate, 0.20 * live.level) ||
            before.level < std::max(gate, 0.20 * prev.level) ||
            before.spread > 1.0 || after.spread > 1.0 ||
            std::abs(after.offset) > 8.0 ||
            sign * (after.offset - live.offset) > -1.5 ||
            sign * (after.offset - before.offset) > 0.15) return 0.65;
    }
    // Retain a slow response while the fundamental alone is drifting.
    return 0.10;
}

// When a low order separates from several higher ones, an apparent
// turn can be a change in which partial carries the most energy.
// Measure a coherent group, bounding both spread and distance from
// the published pitch. Indices here are zero-based.
bool upperGroup(const LockInStrobeBank& bank, double hz, unsigned first, unsigned count,
                double stretch, double confidence, unsigned requiredCrests,
                double maxSpread, double limit, double& mean) noexcept {
    double lo = limit, hi = -limit, sum = 0.0;
    unsigned crests = 0;
    for (unsigned i = first; i < first + count; ++i) {
        if (bank.trackConfidence(i) <= confidence) return false;
        const double order = i + 1.0;
        const double shift = bank.trackCentsRelativeTo(i, hz) - stretch * (order * order - 1.0);
        if (std::abs(shift) >= limit) return false;
        lo = std::min(lo, shift);
        hi = std::max(hi, shift);
        sum += shift;
        if (bank.trackOnSlewCrest(i)) ++crests;
    }
    if (crests < requiredCrests || hi - lo >= maxSpread || lo * hi <= 0.0) return false;
    mean = sum / count;
    return true;
}

double bassDrift(const LockInStrobeBank& bank, const HopEvidence& hop, unsigned age,
                 double hz, double lag, double velocity, double stretch) noexcept {
    if (age < 16 || std::abs(velocity) < 5.0 || std::abs(velocity) > 90.0) return 0.0;
    const double root = bank.trackConfidence(0);
    // With a very weak root, 2f can keep pulling the tracker after
    // the other orders settle. Require all four upper crests against it.
    if (root < 0.25 && bank.trackConfidence(1) > 0.60 && age >= 24 &&
        hop.turnSupported && std::abs(velocity) > 10.0 && std::abs(lag) < 1.5) {
        const double low = bank.trackCentsRelativeTo(1, hz) - 3.0 * stretch;
        double group;
        if (std::abs(low) > 2.0 &&
            upperGroup(bank, hz, 4, 4, stretch, 0.60, 4, 4.0, 4.0, group) &&
            low * group < 0.0 && velocity * group < 0.0 && std::abs(group) > 0.8)
            return 0.25 * group;
    }
    // A single unstable fundamental can dominate even with a high
    // confidence score. The de-stretched group must oppose it.
    // A second reliable low order can expose a biased stretch fit.
    // Leave fast re-centering to the ordinary tracker.
    if (root > 0.60 && !hop.hardPluckOnset && std::abs(lag) < 3.0 &&
        bank.trackOnSlewCrest(0) && bank.trackConfidence(1) < 0.50) {
        const double low = bank.trackCentsRelativeTo(0, hz);
        double group;
        if (std::abs(low) > 8.0 &&
            upperGroup(bank, hz, 4, 4, stretch, 0.50, 3, 6.0, 18.0, group) &&
            low * group < 0.0 && std::abs(group) > 2.0 && std::abs(group) < 12.0)
            return 0.20 * group;
    }
    return 0.0;
}

// A bright companion line may pull the upper orders away from a
// clearly resolved root. Verify the root on the PCM twice before
// applying any weight to it. An amplitude trough invalidates the fit.
double splitDrift(const FrontEnd& input, const LockInStrobeBank& bank,
                  double hz, double gate, double lag) noexcept {
    if (bank.trackConfidence(0) <= 0.60 || !bank.trackOnSlewCrest(0) ||
        6.0 * hz >= 0.40 * input.rate_) return 0.0;
    const double low = bank.trackCentsRelativeTo(0, hz);
    double group;
    if (low * lag <= 0.0 || !upperGroup(bank, hz, 3, 3, 0.0, 0.60, 3, 3.0, 20.0, group) ||
        low * group >= 0.0) return 0.0;
    const auto root = localSlope(input, input.end_, hz);
    const double gap = std::abs(group - root.offset);
    if (root.level <= 4.0 * gate || root.spread >= 1.0 ||
        std::abs(root.offset) <= 3.0 || std::abs(root.offset) >= 15.0 ||
        root.offset * low <= 0.0 || std::abs(root.offset - lag) >= 2.0 ||
        std::abs(root.offset - low) >= 4.0 || gap <= 6.0 || gap >= 20.0) return 0.0;
    const auto previous = localSlope(input, input.end_ - 2 * input.hop_, hz);
    if (previous.spread >= 1.5 || std::abs(previous.offset - root.offset) >= 0.50 ||
        root.level <= 0.80 * previous.level || previous.level <= 0.65 * root.level) return 0.0;
    return 0.20 * root.offset;
}

}  // namespace

void MonoEngine::balanceBass(Pitch& pitch, const HopEvidence& hop, double lag) const noexcept {
    // A weak bass fundamental can leave a single lower partial driving the
    // fast follower against the spectrum and the rest of the phase bank.
    // Require a coherent, independent upper group at its amplitude crests.
    if (noteTrackHops_ >= 24 &&
        !hop.onsetActive && !hop.hardPluckOnset &&
        motionOutputHz_ <= 0.0 && lastPegSlew01_ > 0.0 &&
        lockIn_.trackConfidence(0) < 0.25 && lockIn_.trackConfidence(1) >= 0.60 &&
        std::abs(lag) < 2.0) {
        const double low = lockIn_.trackCentsRelativeTo(1, pitch.hz) - fletcher_.stretchAtOrder(1);
        if (low * lag < 0.0 && std::abs(low) > 0.5) {
            unsigned count = 0;
            double sum = 0.0;
            for (unsigned i = 2; i < LockInStrobeBank::kTrackHarmonics; ++i) {
                if (lockIn_.trackConfidence(i) < 0.60 || !lockIn_.trackOnSlewCrest(i)) continue;
                const double delta = lockIn_.trackCentsRelativeTo(i, pitch.hz) - fletcher_.stretchAtOrder(i);
                if (delta * lag > 0.0 && std::abs(delta) < 3.0) {
                    ++count;
                    sum += delta;
                }
            }
            if (count >= 4) {
                const double corrected = pitch.hz * std::exp2(0.25 * sum / (count * 1200.0));
                if (std::abs(cents(corrected, pitch.targetHz)) <= chromaticMarginCents &&
                    insideChromaticRange(corrected, ctx_.config_.referenceHz))
                    pitch = tracked(corrected, pitch.targetHz);
            }
        }
    }
}

bool MonoEngine::followCycle(Pitch& pitch, double guide, double gate, bool continuing) noexcept {
    const auto n = input_.hop_;
    const auto end = input_.end_;
    // An independently verified cycle supersedes a stale plateau, even
    // if the previous motion follower is still catching up.
    CycleFit fit;
    const double line = oscillatingLine(input_, guide, gate, fit);
    const bool recentCycle = cycle_.end + n == end && cycle_.target == pitch.targetHz;
    const auto valid = [&](double hz) {
        return hz > 0.0 && std::abs(cents(hz, pitch.targetHz)) <= 50.0 &&
               insideChromaticRange(hz, ctx_.config_.referenceHz);
    };
    if (valid(line)) {
        double output = line;
        const double origin = recentCycle ? cycle_.output : (continuing ? turn_.hz : pitch.hz);
        const double step = cents(line, origin);
        // Ease an initial jump against the measured motion while the
        // carrier is moving. A stationary line needs no such ramp.
        if (step * fit.motion < 0.0 && std::abs(fit.motion) > 0.15 &&
            std::abs(step) > 4.0 && std::abs(step) < 36.0) {
            const double eased = origin * std::exp2(std::copysign(4.0, step) / 1200.0);
            if (valid(eased)) output = eased;
        }
        // Restore part of the measured excursion when the center
        // pulls the reported tone back against the phase velocity.
        const double shift = cents(fit.live, line);
        if (shift * fit.motion > 0.0 && std::abs(fit.motion) > 0.15 &&
            std::abs(shift) > 0.50 && output == line) {
            const double move = std::clamp(shift, -2.0, 2.0);
            const double next = step + move;
            const double current = line * std::exp2(move / 1200.0);
            if (valid(current) && (std::abs(next) <= 4.0 || std::abs(next) < std::abs(step)))
                output = current;
        }
        cycle_ = {end, pitch.targetHz, fit.live, fit.level, fit.center, output, 0};
        pitch = tracked(output, pitch.targetHz);
        turn_ = {};
        return true;
    }

    // A cycle can leave the history while the underlying tracker still
    // lags. Re-measure both orders before handing back the output.
    constexpr unsigned maxHops = 5;
    // A confirmed plateau may outlast the moving blend. Refit the tone
    // for at most three more hops while the internal estimate converges.
    constexpr unsigned plateauHops = maxHops + 3;
    // At expiry the ordinary estimate may still be moving away from
    // the carrier. Switch to a fresh two-order measurement only when
    // both the long and short phase slopes agree. The previous pitch
    // is a search center, never a substitute for a missing observation.
    if (recentCycle && cycle_.age >= plateauHops &&
        2.0 * cycle_.live < input_.rate_ * 0.39 &&
        std::abs(cents(guide, cycle_.live)) < 12.0) {
        const double gap = cents(cycle_.live, pitch.hz);
        if (std::abs(gap) <= 0.5 || std::abs(gap) > 12.0) return false;
        const auto half = 2 * ((n + 2) / 4);
        const auto root = localSlope(input_, end, cycle_.live, half);
        if (root.level < std::max(gate * 3.0, cycle_.level * 0.86) ||
            root.level > cycle_.level * 1.14 || root.spread > 0.22 ||
            std::abs(root.offset) > 0.48) return false;
        const auto upper = localSlope(input_, end, 2.0 * cycle_.live, half);
        const auto full = localSlope(input_, end, cycle_.live);
        const auto second = localSlope(input_, end, 2.0 * cycle_.live);
        if (std::min(upper.level, second.level) < std::max(gate * 2.0, root.level * 0.14) ||
            std::abs(upper.level - second.level) > 0.10 * second.level ||
            std::abs(root.level - full.level) > 0.10 * root.level ||
            std::abs(root.offset - upper.offset) > 0.28 ||
            std::abs(root.offset - full.offset) > 0.28 ||
            std::abs(root.offset - second.offset) > 0.28 ||
            upper.spread > 0.22 || full.spread > 0.22 || second.spread > 0.22)
            return false;
        const double live = cycle_.live * std::exp2(root.offset / 1200.0);
        // Gradually hand back the last fraction of a cent near convergence.
        const double weight = std::clamp((std::abs(gap) - 0.5) / 0.5, 0.0, 1.0);
        const double output = pitch.hz * std::exp2(weight * cents(live, pitch.hz) / 1200.0);
        if (valid(live) && valid(output)) {
            cycle_ = {end, pitch.targetHz, live, root.level, cycle_.center,
                      output, plateauHops + 1};
            pitch = tracked(output, pitch.targetHz);
            return true;
        }
    }
    if (recentCycle && cycle_.age < plateauHops && 2.0 * cycle_.live < input_.rate_ * 0.39 &&
        std::abs(cents(guide, cycle_.live)) < 24.0) {
        const auto half = 2 * ((n + 2) / 4);
        const auto root = localSlope(input_, end, cycle_.live, half);
        const auto upper = localSlope(input_, end, 2.0 * cycle_.live, half);
        const auto history = localSlope(input_, end, cycle_.live);
        const auto previous = localSlope(input_, end - n, cycle_.live, half);
        // A hop is twice the distance between the long-window phase slopes.
        // The shorter fit is about three quarters of a hop more recent.
        const bool steady = std::abs(root.offset) < 1.0 && root.spread < 0.4 &&
                            std::abs(history.offset) < 0.6 && history.spread < 0.4;
        if ((cycle_.age < maxHops || (steady && std::abs(previous.offset) < 1.0 &&
                                      previous.spread < 0.4 && std::abs(upper.offset) < 1.0 &&
                                      std::abs(cents(cycle_.live, cycle_.output)) < 0.5)) &&
            root.level > std::max(gate * 2.0, cycle_.level * 0.78) &&
            root.level < cycle_.level * 1.22 && std::abs(root.offset) < 11.0 &&
            upper.level > std::max(gate * 2.0, root.level * 0.14) &&
            std::abs(upper.offset - root.offset) < 1.25 &&
            root.spread < 3.0 && previous.level > gate &&
            std::abs(root.offset - previous.offset - 2.0 * history.change) < 2.0 &&
            std::abs(root.offset - history.offset - 1.5 * history.change) < 1.5 &&
            std::abs(upper.change - root.change) < 0.35) {
            const double live = cycle_.live * std::exp2(root.offset / 1200.0);
            const double offset = cents(live, cycle_.center);
            const double measured = steady ? live : cycle_.center * std::exp2(0.60 * offset / 1200.0);
            const double gap = cents(measured, pitch.hz);
            const double blend = steady ? 1.0 : double(maxHops - cycle_.age) / maxHops;
            const double output = pitch.hz * std::exp2(blend * gap / 1200.0);
            if (std::abs(offset) < 30.0 && std::abs(gap) > 0.5 &&
                valid(measured) && valid(output)) {
                cycle_ = {end, pitch.targetHz, live, root.level, cycle_.center,
                          output, cycle_.age + 1};
                pitch = tracked(output, pitch.targetHz);
                return true;
            }
        }
    }
    return false;
}

// A new direction can outrun both the re-pluck limiter and the velocity
// accumulated on the previous leg. Verify a sustained physical displacement
// in the PCM history before using a newer observation for this frame alone.
void MonoEngine::refineTurn(Pitch& pitch, const HopEvidence& hop) noexcept {
    const auto n = input_.hop_;
    const auto end = input_.end_;
    const bool continuing = turn_.end + n == end && turn_.target == pitch.targetHz;
    const double guide = hop.turnCandidateHz;
    const double lag = cents(guide, pitch.hz);
    if (noteTrackHops_ < 6 || semitoneOverlapHops_ || hop.semitoneSwitchOnset ||
        hop.inAttackBlank || hop.confirmedTrebleRestrike ||
        postDipHz_ > 0.0 ||
        end < 16 * n || 16 * n > ringSize ||
        guide > input_.rate_ * 0.39)
        return;

    const bool bass = guide * n < 3.0 * input_.rate_;
    // A partial conflict may shift the published reading by less than
    // one cent. Never write it back into selection or filter history.
    const auto apply = [&](double adjustment) {
        if (adjustment == 0.0) return false;
        const double hz = pitch.hz * std::exp2(std::clamp(adjustment, -0.9, 0.9) / 1200.0);
        if (std::abs(cents(hz, pitch.targetHz)) > chromaticMarginCents ||
            !insideChromaticRange(hz, ctx_.config_.referenceHz)) return false;
        pitch = tracked(hz, pitch.targetHz);
        return true;
    };
    if (bass) {
        const double before = pitch.hz;
        balanceBass(pitch, hop, lag);
        if (pitch.hz == before && motionOutputHz_ <= 0.0 && !continuing)
            apply(bassDrift(lockIn_, hop, noteTrackHops_, before, lag, monoKalman_.vel,
                            fletcher_.alphaB));
        return;
    }
    const double gate = hop.baseGate;
    if (!hop.hardPluckOnset && noteTrackHops_ >= 24 && std::abs(lag) <= 35.0 &&
        followCycle(pitch, guide, gate, continuing)) return;
    // Intervening in nearly stationary beating can add a step of
    // its own. Only check a clear filter drift away from the guide.
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
        noteTrackHops_ >= 12 && guide * n >= 5.0 * input_.rate_ &&
        lag * monoKalman_.vel < 0.0 && std::abs(monoKalman_.vel) > 10.0 &&
        std::abs(monoKalman_.vel) < 50.0 &&
        apply(splitDrift(input_, lockIn_, pitch.hz, gate, lag))) return;
    // The slower multi-partial follower may take over after the correction.
    // Finish a handoff only if it still trails the newly measured plateau.
    if (motionOutputHz_ > 0.0 && !continuing) return;
    if (!continuing && !hop.turnSupported) return;

    // During handoff the HMM can trail the new line. Center the phase
    // measurement on the last confirmed frequency, never on a stale winner.
    if (continuing) {
        const double distance = std::abs(cents(guide, turn_.hz));
        const double gap = cents(turn_.hz, pitch.hz);
        const bool weak = !hop.turnSupported || distance > 5.0;
        if (distance <= 18.0 && std::abs(gap) >= 0.9 && std::abs(gap) <= 48.0 &&
            (!weak || turn_.bridges < 2)) {
            const auto live = localSlope(input_, end, turn_.hz);
            const bool steady = live.level >= std::max(gate, 0.65 * turn_.level) &&
                                live.level <= 1.45 * turn_.level;
            // A continuing carrier can drift after the first plateau.
            // Avoid dropping back to a stale output on a modest inflection.
            // Require agreement and stable amplitude for this larger step.
            const bool drifting = hop.turnSupported && distance < 10.0 &&
                std::abs(gap) > 8.0 && live.level >= 0.85 * turn_.level &&
                live.level <= 1.15 * turn_.level &&
                std::abs(cents(guide, turn_.hz) - live.offset) < 12.0;
            double limit = 1.8, spread = weak ? 0.9 : 2.0;
            if (drifting) {
                limit = 10.0;
                spread = 3.5;
            } else if (steady) {
                limit = weak ? 3.0 : 4.0;
                spread = 2.5;
            }
            // A flux spike alone can re-arm the onset timer on a steady
            // partial stack. A fresh loud attack already tripped the blank.
            // Continue through flux only if power and upper phases agree.
            if (hop.hardPluckOnset) {
                if (weak || distance > 2.0 || !steady || live.spread > 0.8 ||
                    std::abs(live.offset) > 1.6 ||
                    live.level < 0.90 * turn_.level || live.level > 1.10 * turn_.level) return;
                double energy[2]{};
                for (unsigned j = 0; j < 2; ++j) {
                    for (unsigned i = 0; i < n; ++i) {
                        const double x = input_.ring_[(end - (j + 1) * n + i) & (ringSize - 1)];
                        energy[j] += x * x;
                    }
                }
                if (energy[0] < 0.85 * energy[1] || energy[0] > 1.15 * energy[1]) return;
                unsigned confirmed = 0;
                for (unsigned k = 2; k <= 5 && turn_.hz * k < input_.rate_ * 0.41; ++k) {
                    const auto partial = localSlope(input_, end, turn_.hz * k);
                    if (partial.level * partial.level * n > 0.02 * energy[0] &&
                        partial.spread < 1.0 && std::abs(partial.offset - live.offset) < 1.5)
                        ++confirmed;
                }
                if (confirmed < 2) return;
            }
            if (live.level >= std::max(gate, 0.45 * turn_.level) &&
                live.spread < spread &&
                std::abs(live.offset) < limit && (gap + live.offset) * gap > 0.0) {
                const double weight = weak || hop.hardPluckOnset ? 0.65 :
                    handoffWeight(input_, turn_.hz, live, gate);
                const double shift = std::clamp(weight * live.offset, -4.0, 4.0);
                const double next = turn_.hz * std::exp2(shift / 1200.0);
                if (std::abs(cents(next, pitch.targetHz)) <= chromaticMarginCents &&
                    insideChromaticRange(next, ctx_.config_.referenceHz)) {
                    pitch = tracked(next, pitch.targetHz);
                    turn_ = {end, next, pitch.targetHz, live.level, weak ? turn_.bridges + 1 : 0u};
                    return;
                }
            }
        }
    }

    if (hop.hardPluckOnset || !hop.turnSupported || motionOutputHz_ > 0.0 ||
        std::abs(lag) < 3.0 || std::abs(lag) > 38.0) return;
    const auto now = localSlope(input_, end, guide);
    if (now.level < 2.0 * gate || now.spread > 1.25 || std::abs(now.offset) > 2.5) return;
    const auto recent = localSlope(input_, end - n, guide);
    if (recent.level < gate || recent.spread > 1.6 ||
        std::abs(now.offset - recent.offset) > 1.4) return;
    const double plateau = 0.5 * (now.offset + recent.offset);
    const double correction = lag + plateau;
    if (correction * lag <= 0.0 || std::abs(correction) < 4.0 ||
        std::abs(correction) > 36.0) return;

    // Follow the latest leg, even if the previous leg went the other way.
    // A single phase jump, a vibrato extremum or a cancellation must not
    // count as a run of movement. Compare slopes, never absolute phase.
    const double sign = correction > 0.0 ? 1.0 : -1.0;
    double last = plateau, travel = 0.0, back = 0.0;
    // Re-center the oscillator at each earlier estimate. A fixed guide
    // loses a fast, high carrier outside its narrow demodulation band.
    double weakest = std::min(now.level, recent.level);
    double strongest = std::max(now.level, recent.level);
    unsigned steps = 0, depth = 1;
    for (unsigned j = 3; j <= 13; j += 2) {
        const double center = guide * std::exp2(last / 1200.0);
        auto prev = localSlope(input_, end - j * n, center);
        prev.offset += last;
        if (prev.level < gate || prev.spread > 4.5) break;
        const double advance = sign * (last - prev.offset);
        if (advance > 16.0) break;
        back += std::max(0.0, -advance);
        if (back > 1.4) break;
        if (advance >= 1.35) ++steps;
        weakest = std::min(weakest, prev.level);
        strongest = std::max(strongest, prev.level);
        travel = sign * (plateau - prev.offset);
        last = prev.offset;
        depth = j;
    }
    if (steps < 3 || depth < 9 || travel < 10.0 || travel < 0.75 * std::abs(correction) ||
        weakest < 0.46 * strongest) return;

    double low = 1e99, high = 0.0;
    for (unsigned j = 0; j < depth + 3; ++j) {
        double power = 0.0;
        for (unsigned i = 0; i < n; ++i) {
            const double x = input_.ring_[(end - (j + 1) * n + i) & (ringSize - 1)];
            power += x * x;
        }
        low = std::min(low, power);
        high = std::max(high, power);
    }
    if (low < std::max(0.10 * high, n * gate * gate) ||
        now.level * now.level * n < 0.008 * high) return;
    // Check relative motion of equal orders on both sides of the ramp.
    // Strong isolated tones have no dependable upper order in this band.
    const double oldGuide = guide * std::exp2(last / 1200.0);
    unsigned agree = 0, disagree = 0;
    for (unsigned k = 2; k <= 5 && guide * k < input_.rate_ * 0.41; ++k) {
        const auto after = localSlope(input_, end, guide * k);
        if (after.level * after.level * n < 0.01 * high || after.spread > 1.4) continue;
        if (oldGuide * k >= input_.rate_ * 0.41) continue;
        const auto before = localSlope(input_, end - depth * n, oldGuide * k);
        if (before.level * before.level * n < 0.01 * high || before.spread > 4.5) continue;
        if (std::abs(sign * (after.offset - before.offset - last) - travel) < 3.0) ++agree;
        else ++disagree;
    }
    const bool single = strongest * strongest * n > high &&
                        std::abs(plateau) < 1.6 && travel >= 12.0 &&
                        weakest > 0.50 * strongest;
    if (disagree > agree || (!agree && !single)) return;
    // An isolated line with rising amplitude can be the crest of a
    // vibrato cycle. Require stable power without harmonic confirmation.
    if (!agree && (weakest < 0.60 * strongest || now.level > 1.12 * recent.level)) return;
    if (steps < 4 && (std::abs(correction) < 5.0 || travel < 16.0 ||
                      (agree < 2 && !(single && now.spread < 0.35)))) return;
    const double corrected = guide * std::exp2(plateau / 1200.0);
    if (std::abs(cents(corrected, pitch.targetHz)) <= 50.0 &&
        insideChromaticRange(corrected, ctx_.config_.referenceHz)) {
        pitch = tracked(corrected, pitch.targetHz);
        turn_ = {end, corrected, pitch.targetHz, now.level};
    }
}

}  // namespace model110::detail
