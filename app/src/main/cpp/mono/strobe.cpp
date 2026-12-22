#include "mono/mono_engine.hpp"

namespace model110::detail {

namespace {

// Estimate slopes separately on each side of a common amplitude minimum.
// No phase difference across the minimum enters either fit.
struct LocalSlope {
    double offset, level, spread, change;  // Signed change between consecutive slopes.
};

LocalSlope localSlope(const FrontEnd& input, std::uint64_t end, double guide,
                      std::size_t width = 0) noexcept {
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

// Distinguish a repeating turn from a single tuning adjustment. Walk the
// recent carrier backwards, re-centering the phase fit on each observation.
// Require two complete, opposing legs of similar size and stable energy.
double oscillatingLine(const FrontEnd& input, double guide, double gate) noexcept {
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

// Look back at most 13 hops (~310 ms). This is a corroboration path for
// automatic MIC output. It never writes the tracker, capture or pitch state.
double recoverTurn(const FrontEnd& input, double base, double gate,
                   std::array<double, harmonicCount>& carrierHz, double& priorOffset) noexcept {
    constexpr std::size_t depth = 13;
    const auto n = input.hop_;
    // Three cycles per hop keep adjacent harmonics outside the main lobe.
    // Also bound the unambiguous phase step for the shortest windows.
    if (input.end_ < n * depth || n * depth > ringSize ||
        base < 3.0 * input.rate_ / n || base > input.rate_ * 0.40)
        return 0.0;
    std::array<double, depth> energy{};
    for (unsigned j = 0; j < depth; ++j) {
        const auto pos = input.end_ - n * (j + 1);
        for (unsigned k = 0; k < n; ++k) {
            const double a = input.ring_[(pos + k) & (ringSize - 1)];
            energy[j] += a * a;
        }
    }
    // Require a common power minimum at least 14 dB below both
    // measurement windows. A dying envelope alone cannot trigger this.
    const auto quietest = std::min_element(energy.begin(), energy.begin() + 9);
    const auto dip = static_cast<unsigned>(quietest - energy.begin());
    if (dip < 3 || energy[0] < n * gate * gate || energy[0] < 0.30 * energy[2]) return 0.0;
    const auto prior = dip + 3;
    if (energy[dip] > 0.035 * std::min(energy[1], energy[prior]) ||
        energy[0] > 10 * energy[prior] || energy[0] < 0.03 * energy[prior]) return 0.0;
    // The two windows never overlap, even at the nearest eligible dip.
    // Normally ask for agreement of distinct partials. A dominant sine
    // must give much tighter phase-slope estimates over both windows.
    bool clearFundamental = false;
    std::array<double, harmonicCount> measured{};
    unsigned agree = 0;
    double sum = 0.0, priorSum = 0.0;
    for (unsigned order = 1; order <= 5 && order * base < input.rate_ * 0.41; ++order) {
        const double guide = base * order;
        const auto after = localSlope(input, input.end_, guide);
        const auto before = localSlope(input, input.end_ - n * (prior - 1), guide);
        if (after.level < gate * 0.25 || before.level < gate * 0.25 ||
            after.level * after.level * n < 0.005 * energy[1] ||
            before.level * before.level * n < 0.005 * energy[prior]) continue;
        if (std::abs(before.offset) > 3.5 || std::abs(after.offset) > 23.0 ||
            before.spread > 1.0 || after.spread > 1.0) return 0.0;
        if (agree && std::abs(after.offset - sum / agree) > 1.8) return 0.0;
        if ((after.offset - before.offset) * after.offset <= 0.0 ||
            std::abs(after.offset - before.offset) < 2.5) return 0.0;
        if (order <= measured.size())
            measured[order - 1] = guide * std::exp2(after.offset / 1200.0);
        sum += after.offset;
        priorSum += before.offset;
        ++agree;
        if (order == 1 && before.spread < 0.48 && after.spread < 0.48 &&
            after.level * after.level * n >= 1.68 * energy[1] &&
            before.level * before.level * n >= 1.68 * energy[prior]) {
            clearFundamental = true;
            break;
        }
    }
    if ((!clearFundamental && agree < 2) || std::abs(sum / agree) < 2.6) return 0.0;
    priorOffset = priorSum / agree;
    carrierHz = measured;
    return base * std::exp2(sum / (1200.0 * agree));
}

// A plateau needs fresh phase evidence on both sides of a movement.
// Compare equal orders so a fixed amount of stretch cancels out.
double settledCarrier(const FrontEnd& in, double base, double gate, double delta) noexcept {
    const auto n = in.hop_;
    if (base * n < 3.0 * in.rate_ || in.end_ < 10 * n || base >= in.rate_ * 0.39)
        return 0.0;
    const auto root = localSlope(in, in.end_, base);
    if (root.level < gate || root.spread > 0.6 || root.offset * delta <= 0.0 ||
        std::abs(root.offset - delta) > 8.0 || std::abs(root.offset) < 0.90) return 0.0;
    // Reject a turning point of vibrato. The immediately preceding slope
    // must already be on the same plateau as the latest estimate.
    const auto recent = localSlope(in, in.end_ - n, base);
    if (recent.spread > 0.85 || std::abs(recent.offset - root.offset) > 0.65 ||
        recent.level < gate) return 0.0;
    const auto early = localSlope(in, in.end_ - 7 * n, base);
    const double move = root.offset - early.offset;
    if (early.spread > 4.0 || move * root.offset <= 0.0 || std::abs(move) < 3.5 ||
        std::abs(move) > 38.0 || early.level < gate) return 0.0;

    double low = 1e99, high = 0.0, latest = 0.0;
    for (unsigned j = 0; j < 10; ++j) {
        double sum = 0.0;
        for (unsigned i = 0; i < n; ++i) {
            const double x = in.ring_[(in.end_ - (j + 1) * n + i) & (ringSize - 1)];
            sum += x * x;
        }
        if (j == 0) latest = sum;
        low = std::min(low, sum);
        high = std::max(high, sum);
    }
    if (latest < 0.42 * high || low < 0.045 * high || low < n * gate * gate) return 0.0;
    if (std::min(root.level, early.level) < 0.15 * std::sqrt(high / n)) return 0.0;
    unsigned agree = 0, other = 0;
    for (unsigned k = 2; k <= 5 && k * base < in.rate_ * 0.42; ++k) {
        const double guide = base * k;
        const auto after = localSlope(in, in.end_, guide);
        if (after.level * after.level * n < high * 0.01 || after.spread > 1.1) continue;
        const auto before = localSlope(in, in.end_ - 7 * n, guide);
        if (before.level * before.level * n < high * 0.01 || before.spread > 4.0) continue;
        const double travel = after.offset - before.offset;
        if (travel * move > 0.0 && std::abs(travel - move) <= std::min(3.0, 0.5 * std::abs(move))) ++agree;
        else ++other;
    }
    const bool isolated = root.level * root.level * n > 1.15 * high &&
                          early.level * early.level * n > 1.15 * high &&
                          root.spread < 0.3 && early.spread < 1.25;
    const bool supported = (agree > 0 && agree >= other) || (other == 0 && isolated);
    return supported ? root.offset : 0.0;
}

}  // namespace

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
        end < 16 * n || 16 * n > ringSize || guide * n < 3.0 * input_.rate_ ||
        guide > input_.rate_ * 0.39)
        return;

    const double gate = hop.baseGate;
    // An independently verified cycle supersedes a stale plateau, even
    // if the previous motion follower is still catching up.
    if (!hop.hardPluckOnset && noteTrackHops_ >= 24 && std::abs(lag) <= 35.0) {
        const double line = oscillatingLine(input_, guide, gate);
        if (line > 0.0 && std::abs(cents(line, pitch.targetHz)) <= 50.0 &&
            insideChromaticRange(line, ctx_.config_.referenceHz)) {
            pitch = tracked(line, pitch.targetHz);
            turn_ = {};
            return;
        }
    }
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

bool MonoEngine::trebleCarrier(double guide, double gate, double& hz) const noexcept {
    const std::size_t n = input_.hop_ / 2;
    if (n < 32 || input_.end_ < 6 * n) return false;
    const double step = tau * guide / input_.rate_;
    const double c = std::cos(step), s = std::sin(step);
    const double cw = std::cos(tau / n), sw = std::sin(tau / n);
    double cr = 1.0, si = 0.0, prevRe = 0.0, prevIm = 0.0;
    std::array<double, 5> slopes{};
    unsigned count = 0;
    bool prevGood = false;
    for (std::size_t b = 0; b < 6; ++b) {
        double re = 0.0, im = 0.0, power = 0.0, wr = 1.0, wi = 0.0;
        const auto start = input_.end_ - (6 - b) * n;
        for (std::size_t j = 0; j < n; ++j) {
            const double x = input_.ring_[(start + j) & (ringSize - 1)];
            const double v = (1.0 - wr) * x;
            re += v * cr;
            im -= v * si;
            power += v * x;
            const double next = cr * c - si * s;
            si = cr * s + si * c;
            cr = next;
            const double nextW = wr * cw - wi * sw;
            wi = wr * sw + wi * cw;
            wr = nextW;
        }
        const double p = re * re + im * im;
        const bool good = p > 0.20 * n * power && p > 0.04 * n * n * gate * gate;
        if (good && prevGood) {
            const double dot = re * prevRe + im * prevIm;
            const double cross = im * prevRe - re * prevIm;
            const double angle = std::atan2(dot < 0.0 ? -cross : cross, std::abs(dot));
            slopes[count++] = guide + angle * input_.rate_ / (tau * n);
        }
        prevGood = good;
        prevRe = re;
        prevIm = im;
    }
    if (count < 3) return false;
    auto mid = slopes.begin() + count / 2;
    std::nth_element(slopes.begin(), mid, slopes.begin() + count);
    double sum = 0.0;
    unsigned agree = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (std::abs(cents(slopes[i], *mid)) <= 0.35) {
            sum += slopes[i];
            ++agree;
        }
    }
    if (agree < 3 || std::abs(cents(*mid, guide)) > 4.0) return false;
    hz = sum / agree;
    return true;
}

MonoEngine::SustainPhase MonoEngine::sustainPhase(double target) const noexcept {
    SustainPhase result;
    if (noteTrackHops_ < 10 || semitoneOverlapHops_ > 0 || !lockIn_.isActive()) return result;
    constexpr auto N = LockInStrobeBank::kTrackHarmonics;
    std::array<double, N> values{};
    std::array<bool, N> crest{};
    unsigned n = 0;
    for (std::size_t i = 0; i < N; ++i) {
        if (lockIn_.trackConfidence(i) < 0.60 || lockIn_.trackCnr(i) < 4.0 ||
            lockIn_.trackHz(i) <= 0.0) continue;
        const double val = lockIn_.trackCentsRelativeTo(i, target) - fletcher_.stretchAtOrder(i);
        if (std::abs(val - monoKalman_.x) > 32.0) continue;
        values[n] = val;
        crest[n++] = lockIn_.trackOnSlewCrest(i);
    }
    if (n < 3) return result;
    auto sorted = values;
    const auto mid = sorted.begin() + n / 2;
    std::nth_element(sorted.begin(), mid, sorted.begin() + n);
    const double center = *mid;
    const double radius = target < 68.0 ? 0.70 : 0.48;
    for (unsigned i = 0; i < n; ++i) {
        if (std::abs(values[i] - center) > radius) continue;
        result.cents += values[i];
        ++result.inliers;
        if (crest[i]) ++result.crests;
    }
    if (result.inliers < 3 || result.inliers * 2 <= n) return {};
    result.cents /= result.inliers;
    return result;
}

void MonoEngine::resetPartialMotion() noexcept {
    motionCount_ = motionHead_ = motionFollowHops_ = 0;
    motionVerifiedHz_ = 0.0;
    motionDirection_ = 0;
    motionOutputHz_ = motionOutputTargetHz_ = 0.0;
    motionOutputAge_ = 0;
    motionOutputSequence_ = 0;
    motionPhaseOffset_ = 0.0;
    postDipHz_ = 0.0;
    postDipAge_ = 0;
}

bool MonoEngine::confirmPartialMotion(const SwipeCandidate& cand, const PeakFrame& peaks,
                                     double baseGate, double target, bool onsetActive) noexcept {
    // This path can only accelerate an already selected continuing note.
    // It neither nominates pitch candidates nor bridges a missing observation.
    if (noteTrackHops_ < 14 || semitoneOverlapHops_ != 0 ||
        cand.hz < 68.0 || cand.hz > 880.0 || cand.clarity < 0.82 ||
        cand.snrProm < 0.60 || peaks.spectralRms < baseGate * 2.0 ||
        peaks.bin > cand.hz * 0.12 || target <= 0.0) {
        motionCount_ = motionHead_ = motionFollowHops_ = 0;
        return false;
    }
    const auto prev = (motionHead_ + motionSpan - 1) % motionSpan;
    if (motionCount_ && (peaks.bin != motionHistory_[prev].bin ||
                         std::abs(cents(cand.hz, motionHistory_[prev].hz)) > 22.0)) {
        motionCount_ = motionHead_ = motionFollowHops_ = 0;
    }
    auto& now = motionHistory_[motionHead_];
    now = {};
    now.hz = cand.hz;
    now.baseHz = lastMonoHz_;
    now.bin = peaks.bin;
    for (std::size_t i = 0; i < now.partialHz.size(); ++i) {
        const double k = static_cast<double>(i + 1);
        const double expected = cand.hz * k;
        if (expected >= input_.rate_ * 0.43) break;
        const auto* p = nearestStiffPeak(peaks, expected, k);
        if (!p || p->snr < 4.0 || p->sharpness < 0.48 || p->coherence < 0.53 ||
            p->amplitude < std::max(baseGate * 0.12, peaks.strongest * 0.03)) continue;
        now.partialHz[i] = p->hz;
        now.amplitude[i] = p->amplitude;
    }
    motionHead_ = (motionHead_ + 1) % motionSpan;
    motionCount_ = std::min<unsigned>(motionCount_ + 1, motionSpan);
    if (onsetActive) {
        // The separate crest check may use these measurements. The normal
        // directional follower must still re-arm after any onset.
        motionFollowHops_ = 0;
        return false;
    }
    if (motionCount_ < motionSpan) return false;
    const auto& first = motionHistory_[motionHead_];
    const auto& middle = motionHistory_[(motionHead_ + 2) % motionSpan];
    const double displacement = cents(now.hz, first.hz);
    const int direction = displacement > 0.0 ? 1 : -1;
    const double span = std::abs(displacement);
    const double firstLeg = direction * cents(middle.hz, first.hz);
    const double lastLeg = direction * cents(now.hz, middle.hz);
    const double lag = cents(now.hz, lastMonoHz_);
    // Multiple persistent partials must move with the pitch candidate. A low
    // envelope alone, a strong isolated harmonic, or a single phase reversal
    // cannot open the loop. Relative motion cancels fixed partial stretching.
    unsigned agreeing = 0, still = 0;
    int orderGcd = 0;
    for (std::size_t i = 0; i < now.partialHz.size(); ++i) {
        bool complete = true;
        double minAmp = 1e99, maxAmp = 0.0;
        for (const auto& frame : motionHistory_) {
            if (frame.partialHz[i] <= 0.0) { complete = false; break; }
            minAmp = std::min(minAmp, frame.amplitude[i]);
            maxAmp = std::max(maxAmp, frame.amplitude[i]);
        }
        if (!complete || minAmp < maxAmp * 0.36) continue;
        const double d1 = direction * cents(middle.partialHz[i], first.partialHz[i]);
        const double d2 = direction * cents(now.partialHz[i], middle.partialHz[i]);
        const double d = d1 + d2;
        if (std::abs(d) < 1.4) ++still;
        if (d1 < 0.7 || d2 < 0.7 || std::abs(d - span) > std::max(2.6, span * 0.30) ||
            std::abs(d1 - firstLeg) > std::max(2.0, span * 0.26) ||
            std::abs(d2 - lastLeg) > std::max(2.0, span * 0.26)) continue;
        ++agreeing;
        orderGcd = std::gcd(orderGcd, static_cast<int>(i + 1));
    }
    const bool motion = span >= 4.0 && firstLeg >= 1.1 && lastLeg >= 1.1 &&
                        agreeing >= 3 && orderGcd == 1 && agreeing > still &&
                        direction * lag >= 3.5;
    if (motion) {
        motionFollowHops_ = 10;
        motionVerifiedHz_ = now.hz;
        motionDirection_ = direction;
        return true;
    }
    // After the verified movement slows, permit convergence only at the new
    // frequency with sustained tonal evidence. Never carry an open loop
    // across a reversal, an onset, a source change, or a common trough.
    if (motionFollowHops_ > 0) {
        --motionFollowHops_;
        const double fromVerified = cents(now.hz, motionVerifiedHz_);
        if (std::abs(fromVerified) <= 5.5 && motionDirection_ * lag >= 1.2 &&
            still >= 3 && motionDirection_ * fromVerified >= -1.5) return true;
        if (motionDirection_ * lag < 0.0 || std::abs(fromVerified) > 10.0 ||
            motionDirection_ * fromVerified < -2.0) motionFollowHops_ = 0;
    }
    return false;
}

void MonoEngine::followContinuingOutput(Frame& frame, const SwipeCandidate& cand,
                                       const PeakFrame& peaks, double baseGate,
                                       bool sameNoteTrack, bool onsetActive) noexcept {
    // The original note selection, release, Kalman and harmonic history remain
    // the input to the next detection hop. Only this published measurement may
    // use newer, independently corroborated pitch motion. No new voiced frame
    // can be created here, even when an earlier motion was verified.
    if (!sameNoteTrack || semitoneOverlapHops_ != 0 ||
        (motionOutputSequence_ && ctx_.sequence_ != motionOutputSequence_ + 1)) {
        resetPartialMotion();
        return;
    }
    motionOutputSequence_ = ctx_.sequence_;
    const double base = frame.mono.hz;
    const double target = frame.mono.targetHz;
    if (base <= 0.0 || target <= 0.0) {
        resetPartialMotion();
        return;
    }
    const double dt = static_cast<double>(input_.hop_) / input_.rate_;
    const double delta = cents(cand.hz, base);
    const bool eligible = noteTrackHops_ >= 18 && cand.hz >= 68.0 && cand.hz <= 880.0 &&
                          cand.clarity >= 0.82 && cand.snrProm >= 0.52 &&
                          peaks.spectralRms >= baseGate * 2.0 &&
                          std::abs(delta) < 155.0;
    // A close two-source beat can briefly agree across several carriers.
    // Only rescue an established automatic MIC track with a large lag in
    // both absolute and musical units. Smaller turns keep their damping.
    const bool automaticMic = ctx_.config_.inputProfile == InputProfile::mic &&
                              ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0;
    const bool checkLag = automaticMic && eligible && std::abs(cand.hz - base) >= 2.0 &&
                          std::abs(delta) >= 12.0 && std::abs(delta) < 100.0 &&
                          cand.clarity >= 0.86 && cand.snrProm >= 0.78 &&
                          peaks.spectralRms >= baseGate * 6.0 && !lockIn_.hasPartialSurge();
    // The quadrature loop is deliberately slow during a common null.
    // A fresh pair of consistent post-dip observations
    // may catch up the displayed pitch only, with a short expiry.
    std::array<double, harmonicCount> carrierHz{};
    double priorOffset = 0.0;
    if (automaticMic && noteTrackHops_ >= 14 && motionOutputHz_ <= 0.0 && cand.clarity >= 0.65 &&
        std::abs(delta) < 30.0) {
        const double recovered = recoverTurn(input_, base, baseGate, carrierHz, priorOffset);
        if (recovered > 0.0) {
            if (postDipHz_ > 0.0 && std::abs(cents(recovered, postDipHz_)) < 1.4) {
                postDipHz_ = std::sqrt(recovered * postDipHz_);
                postDipAge_ = 4;
            } else {
                postDipHz_ = recovered;
                postDipAge_ = 0;
            }
        } else if (postDipAge_ > 1 && frame.rms >= baseGate &&
                   std::abs(cents(postDipHz_, cand.hz)) < 18.0) {
            --postDipAge_;
        } else {
            postDipHz_ = 0.0;
            postDipAge_ = 0;
        }
    } else {
        postDipHz_ = 0.0;
        postDipAge_ = 0;
    }
    if (postDipAge_ && std::abs(cents(postDipHz_, base)) < 25.0 &&
        insideChromaticRange(postDipHz_, ctx_.config_.referenceHz)) {
        // Accept the full proposal before tapering it. A correction outside
        // this target must never enter solely through the final half step.
        // If the filter already lagged before the dip, that offset is
        // not part of the new turn. Use the observed change between
        // matching carriers until the spectral estimate catches up.
        const double jump = cents(postDipHz_, base);
        const bool disputed = std::abs(cents(postDipHz_, cand.hz)) > 4.0;
        const bool lagging = priorOffset * jump > 0.0 && std::abs(priorOffset) > 2.0;
        const double step = disputed && lagging ? jump - priorOffset : jump;
        const double factor = std::min(1.0, postDipAge_ / 2.0);
        const double corrected = base * std::exp2(factor * step / 1200.0);
        if (std::abs(cents(postDipHz_, target)) <= chromaticMarginCents &&
            std::abs(cents(corrected, target)) <= chromaticMarginCents) {
            frame.mono = tracked(corrected, target);
            // Keep the existing phase reference and independent ring levels.
            // Refresh a ring only with evidence from that specific order.
            for (std::size_t i = 0; i < frame.harmonics.size(); ++i) {
                auto& h = frame.harmonics[i];
                if (carrierHz[i] <= 0.0 || h.detection != Detection::tracked ||
                    h.targetHz <= 0.0 || h.hz <= 0.0) continue;
                if (std::abs(cents(h.hz, carrierHz[i])) <= 24.0) {
                    h.hz = carrierHz[i];
                    h.cents = cents(h.hz, h.targetHz);
                }
            }
        }
    }
    if (onsetActive && postDipHz_ > 0.0) {
        motionCount_ = motionHead_ = motionFollowHops_ = 0;
        return;
    }
    // An envelope rise can span many hops of a peg turn. Keep the measured
    // peaks for corroboration while the attack clamp holds the estimate.
    if (onsetActive && (!automaticMic || (!checkLag && motionOutputHz_ <= 0.0))) {
        resetPartialMotion();
        return;
    }
    const bool spectralMotion = confirmPartialMotion(cand, peaks, baseGate,
                                                     filtTargetHz_, onsetActive);
    double phaseMin = 1e9, phaseMax = -1e9, phaseSum = 0.0;
    unsigned phaseCount = 0, spectralCount = 0;
    std::array<bool, LockInStrobeBank::kTrackHarmonics> phaseValid{};
    if (eligible) {
        for (std::size_t i = 0; i < 12; ++i) {
            const double k = static_cast<double>(i + 1);
            const auto* p = nearestStiffPeak(peaks, cand.hz * k, k);
            if (p && p->snr >= 3.1 && p->sharpness >= 0.37 && p->coherence >= 0.45 &&
                p->amplitude >= std::max(baseGate * 0.10, peaks.strongest * 0.025)) ++spectralCount;
        }
        for (std::size_t i = 0; i < phaseValid.size(); ++i) {
            if (lockIn_.trackConfidence(i) < 0.52 || lockIn_.trackCnr(i) < 2.8 ||
                lockIn_.trackHz(i) <= 0.0) continue;
            const double q = cents(lockIn_.trackHz(i), cand.hz * static_cast<double>(i + 1)) -
                             fletcher_.stretchAtOrder(i);
            if (std::abs(q) > 8.0) continue;
            phaseMin = std::min(phaseMin, q);
            phaseMax = std::max(phaseMax, q);
            phaseSum += q;
            ++phaseCount;
            phaseValid[i] = true;
        }
    }
    const bool phaseAgreement = phaseCount >= 2 && phaseMax - phaseMin <= 4.5;
    const bool multiplePartials = spectralCount >= 3;
    const double raw = cents(cand.hz, filtTargetHz_);
    const double direction = delta >= 0.0 ? 1.0 : -1.0;
    bool directional = false;
    if (eligible && phaseAgreement && multiplePartials && pitchHistCount_ >= pitchHist_.size()) {
        const double oldest = pitchHist_[pitchHistHead_];
        double prev = oldest, reverse = 0.0;
        for (std::size_t i = 1; i < pitchHist_.size(); ++i) {
            const double next = pitchHist_[(pitchHistHead_ + i) % pitchHist_.size()];
            reverse += std::max(0.0, direction * (prev - next));
            prev = next;
        }
        const double travel = direction * (raw - oldest);
        directional = travel >= 4.5 && reverse <= travel * 0.12 + 0.35 &&
                      std::abs(raw - prev) <= 18.0;
    }
    const bool starting = motionOutputHz_ <= 0.0;
    // Only rescue a genuinely stalled output. Ordinary motion that the
    // existing loop already follows keeps its original damping and phase path.
    bool stalled = false;
    if (motionCount_ >= motionSpan && motionHistory_[motionHead_].baseHz > 0.0) {
        const auto& first = motionHistory_[motionHead_];
        const double travel = std::abs(cents(cand.hz, first.hz));
        const double outputTravel = std::abs(cents(base, first.baseHz));
        stalled = travel >= 4.0 && outputTravel <= std::max(1.1, travel * 0.24);
    }
    // Compare recent FFT observations against the independent phase slopes.
    // Require three consecutive observations ahead of the filtered pitch
    // in the same direction. Only phase slopes at independent envelope
    // crests can vote, so a common null cannot authorize catch-up.
    bool lagConfirmed = false;
    std::array<bool, LockInStrobeBank::kTrackHarmonics> supported{};
    if (checkLag && motionCount_ >= 3 && multiplePartials) {
        unsigned votes = 0;
        int divisor = 0;
        for (std::size_t i = 0; i < supported.size(); ++i) {
            if (lockIn_.trackConfidence(i) < 0.62 || lockIn_.trackCnr(i) < 4.0 ||
                !lockIn_.trackOnSlewCrest(i) || lockIn_.trackHz(i) <= 0.0) continue;
            const double k = static_cast<double>(i + 1);
            const double correction = fletcher_.stretchAtOrder(i);
            const double pll = cents(lockIn_.trackHz(i), cand.hz * k) - correction;
            if (std::abs(pll) > 8.0 || direction * (pll + delta) < 7.0) continue;
            double low = 1e99, high = 0.0;
            for (unsigned j = 1; j <= 3; ++j) {
                const auto& h = motionHistory_[(motionHead_ + motionSpan - j) % motionSpan];
                if (h.partialHz[i] <= 0.0 || std::abs(cents(h.hz, cand.hz)) > 12.0 ||
                    direction * cents(h.hz, h.baseHz) < 8.0 ||
                    direction * (h.hz - h.baseHz) < 1.5) break;
                const double residual = cents(h.partialHz[i], h.hz * k) - correction;
                if (std::abs(residual) > 8.0 || (j == 1 && std::abs(residual - pll) > 5.0)) break;
                low = std::min(low, h.amplitude[i]);
                high = std::max(high, h.amplitude[i]);
                if (j == 3 && low > 0.45 * high && low > peaks.strongest * 0.07) {
                    supported[i] = true;
                    ++votes;
                    divisor = std::gcd(divisor, static_cast<int>(i + 1));
                }
            }
        }
        lagConfirmed = divisor == 1 && (votes >= 3 || (supported[0] && supported[1]));
    }
    // Only persistent physical partial motion may start a correction.
    // A momentary PLL agreement can occur during unequal-source beating.
    const bool confirmed = lagConfirmed || (!onsetActive && eligible &&
        (!starting || (stalled && std::abs(delta) >= 9.0)) &&
        (spectralMotion || (!starting && directional && std::abs(delta) >= 2.8)));
    const bool continuing = !starting && !onsetActive && eligible && multiplePartials && phaseAgreement &&
                            std::abs(cents(cand.hz, motionOutputHz_)) <= 16.0;
    if (!starting && eligible && !confirmed &&
        std::abs(delta) <= 3.0) {
        // The original estimate has caught the movement (including reversals).
        motionOutputHz_ = 0.0;
        motionOutputAge_ = 0;
    } else if (confirmed || continuing) {
        const double offset = phaseAgreement ? std::clamp(phaseSum / phaseCount, -4.0, 4.0) * 0.35 : 0.0;
        const double measured = cand.hz * std::exp2(offset / 1200.0);
        if (starting) motionOutputHz_ = base;
        const double error = cents(measured, motionOutputHz_);
        motionOutputHz_ *= std::exp2(std::clamp(error * 0.65, -28.0, 28.0) / 1200.0);
        motionOutputAge_ = 14;
    } else if (!starting) {
        // A brief fall in broadband clarity during a re-pluck does not
        // invalidate a pitch already measured on two distinct carriers.
        bool sameCarrier = false;
        if (onsetActive && cand.clarity < 0.65 &&
            std::abs(cents(cand.hz, motionOutputHz_)) < 8.0) {
            unsigned matched = 0;
            for (std::size_t i = 0; i < 4; ++i) {
                if (lockIn_.trackConfidence(i) >= 0.58 && lockIn_.trackHz(i) > 0.0 &&
                    std::abs(cents(lockIn_.trackHz(i), cand.hz * (i + 1.0)) -
                             fletcher_.stretchAtOrder(i)) < 7.0) ++matched;
            }
            sameCarrier = matched >= 2;
        }
        if ((cand.clarity < 0.65 && !sameCarrier) ||
            (onsetActive && std::abs(cents(cand.hz, motionOutputHz_)) >= 36.0) ||
            cand.hz < 68.0 || cand.hz > 880.0 ||
            std::abs(cents(cand.hz, motionOutputHz_)) > 85.0 ||
            std::abs(cents(cand.hz, base)) > 155.0) {
            motionOutputHz_ = 0.0;
            motionOutputAge_ = 0;
        } else if (motionOutputAge_ > 0) {
            --motionOutputAge_;
            // A short evidence gap can be an envelope minimum. Hold the last
            // supported value rather than trusting a solitary phase reversal.
        } else {
            motionOutputHz_ *= std::exp2(std::clamp(cents(base, motionOutputHz_) * 0.40, -12.0, 12.0) / 1200.0);
        }
    }
    if (motionOutputHz_ > 0.0 && std::abs(cents(motionOutputHz_, base)) < 1.1) {
        motionOutputHz_ = 0.0;
        motionOutputAge_ = 0;
    }
    double newTarget = target;
    int newString = frame.matchedString;
    if (motionOutputHz_ > 0.0) {
        const bool chromatic = ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0;
        if (chromatic && !insideChromaticRange(motionOutputHz_, ctx_.config_.referenceHz)) {
            motionOutputHz_ = 0.0;
        } else {
            double previousOnGrid = 0.0;
            int previousMatched = -1;
            if (chromatic && motionOutputTargetHz_ > 0.0)
                resolveMonoTarget(motionOutputTargetHz_, previousOnGrid, previousMatched);
            if (previousOnGrid > 0.0 &&
                std::abs(cents(motionOutputHz_, previousOnGrid)) <= chromaticMarginCents) {
                newTarget = previousOnGrid;
            } else if (!resolveMonoTarget(motionOutputHz_, newTarget, newString)) {
                motionOutputHz_ = 0.0;
                newTarget = target;
                newString = frame.matchedString;
            }
            if (!chromatic && newString != frame.matchedString) {
                motionOutputHz_ = 0.0;
                newTarget = target;
                newString = frame.matchedString;
            }
        }
    }
    if (motionOutputHz_ > 0.0) {
        frame.mono = tracked(motionOutputHz_, newTarget);
        frame.matchedString = newString;
    }
    motionOutputTargetHz_ = frame.mono.targetHz;
    if (motionOutputHz_ <= 0.0 && motionPhaseOffset_ == 0.0) return;
    motionPhaseOffset_ = std::remainder(motionPhaseOffset_ + tau * (target - frame.mono.targetHz) * dt, tau);
    for (std::size_t i = 0; i < frame.harmonics.size(); ++i) {
        auto& h = frame.harmonics[i];
        const double order = static_cast<double>(i + 1);
        h.targetHz = frame.mono.targetHz * order;
        h.phaseRad = std::remainder(h.phaseRad + order * motionPhaseOffset_, tau);
        if (h.detection != Detection::tracked || h.hz <= 0.0 || motionOutputHz_ <= 0.0) continue;
        // A shared pitch movement does not validate a partial at its own beat
        // minimum. Only an independently qualified carrier can follow faster.
        const double harmonicGuide = motionOutputHz_ * order * std::exp2(fletcher_.stretchAtOrder(i) / 1200.0);
        bool partialStable = false;
        if (motionCount_ >= motionSpan) {
            double lo = 1e99, hi = 0.0;
            for (const auto& m : motionHistory_) {
                lo = std::min(lo, m.amplitude[i]);
                hi = std::max(hi, m.amplitude[i]);
            }
            partialStable = hi > 0.0 && lo >= hi * 0.55;
        }
        const bool measuredPhase = (confirmed || continuing) && phaseAgreement && phaseValid[i] &&
                                   (lockIn_.trackAtCrest(i) || partialStable);
        if ((lagConfirmed && supported[i]) || measuredPhase) {
            const double proposed = lockIn_.trackHz(i);
            const double deviation = cents(proposed, harmonicGuide);
            if (std::abs(deviation) <= 10.0)
                h.hz = harmonicGuide * std::exp2(0.80 * deviation / 1200.0);
        } else if (h.confidence < 0.48) {
            // The existing unqualified-phase fallback uses the fundamental
            // and estimated stretch. Use the corrected fundamental here too.
            h.hz = harmonicGuide;
        }
        h.cents = cents(h.hz, h.targetHz);
    }
}

double MonoEngine::stepQuadraturePitchLoop(const SwipeCandidate& cand,
                               double prelimTarget,
                               const PeakFrame& activePeaks,
                               double noiseFloorRms,
                               double baseGate,
                               bool sameNoteTrack,
                               bool onsetActive) noexcept {
    const bool isMic = (ctx_.config_.inputProfile == InputProfile::mic);
    const double dt = std::max(0.005, static_cast<double>(input_.hop_) / input_.rate_);
    const double spectralRms = activePeaks.spectralRms;
    const double carrierBandRms = (prelimTarget > 0.0)
        ? std::max(1e-8, activePeaks.bandCleanRms(prelimTarget * 0.82, std::min(input_.rate_ * 0.45, prelimTarget * 6.4)))
        : spectralRms;

    if (!sameNoteTrack || lastMonoHz_ <= 0.0 || !monoKalman_.initialized) {
        const double recentOldHz = (hmm_.prevNoteHz_ > 0.0) ? hmm_.prevNoteHz_
                                 : ((hmm_.releaseAnchorHops_ > 44u) ? hmm_.releaseAnchorHz_ : 0.0);
        const bool fromAdjacentSemitone =
            (recentOldHz > 0.0 && prelimTarget > 0.0 &&
             std::abs(cents(prelimTarget, recentOldHz)) > 55.0 &&
             std::abs(cents(prelimTarget, recentOldHz)) <= 145.0);
        if (fromAdjacentSemitone) {
            acqCount_ = 0;
        }
        double seedHz = cand.hz;
        double relaxDeBiasCents = 0.0;
        if (acqCount_ >= 2 && std::abs(cents(acqBuf_[acqCount_ - 1], cand.hz)) <= 18.0) {
            const std::size_t n = std::min(acqCount_, acqBuf_.size());
            const double firstHz = acqBuf_[0];
            const double lastAcqHz = acqBuf_[n - 1];
            std::array<double, 4> tmp{};
            for (std::size_t k = 0; k < n; ++k) tmp[k] = acqBuf_[k];
            // Four entries at most; keep the partial range explicit for strict GCC builds.
            for (std::size_t k = 1; k < n; ++k) {
                const double value = tmp[k];
                std::size_t j = k;
                while (j > 0 && tmp[j - 1] > value) {
                    tmp[j] = tmp[j - 1];
                    --j;
                }
                tmp[j] = value;
            }
            if (n == 2) {
                seedHz = (cents(firstHz, lastAcqHz) > 0.8 && cents(lastAcqHz, prelimTarget > 0.0 ? prelimTarget : lastAcqHz) > -6.0)
                    ? std::sqrt(tmp[0] * tmp[1])
                    : tmp[1];
            } else {
                seedHz = (cents(firstHz, lastAcqHz) > 0.8) ? tmp[n / 3] : tmp[n / 2];
            }
            if ((fletcher_.seeded && fletcher_.alphaB > 0.15 && cents(seedHz, cand.hz) > 1.5) ||
                (cand.snrProm >= 0.55 && cents(seedHz, cand.hz) < -2.2)) {
                seedHz = cand.hz;
            }
            const double rawSeedC = (prelimTarget > 0.0) ? cents(seedHz, prelimTarget) : 0.0;
            const double dropCents = cents(firstHz, lastAcqHz);
            if (dropCents > 0.20 && rawSeedC > 2.2) {
                relaxDeBiasCents = std::min(rawSeedC * 0.80, std::clamp(dropCents * 1.65, 0.0, 8.0));
            }
        }
        acqCount_ = 0;
        double initC = ((prelimTarget > 0.0) ? cents(seedHz, prelimTarget) : 0.0) - relaxDeBiasCents;
        double hop1LockC = 0.0, hop1LockW = 0.0;
        if (prelimTarget > 0.0 && lockIn_.isActive() &&
            lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, hop1LockC, hop1LockW)) {
            if (isMic && prelimTarget < 105.0) {
                double bestUpper = 0.0;
                for (std::size_t m = 1; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                    bestUpper = std::max(bestUpper, lockIn_.trackConfidence(m));
                }
                if (bestUpper < 0.42) hop1LockW = 0.0;
            }
            if (cand.snrProm >= 0.60 && hop1LockC < initC - 2.5) {
                hop1LockW = 0.0;
            }
            if (hop1LockW >= 0.32 && std::abs(hop1LockC - initC) <= 38.0) {
                const double w0 = std::clamp(hop1LockW * 0.64, 0.0, 0.60);
                initC = (1.0 - w0) * initC + w0 * hop1LockC;
            }
        }
        const double pllSeedRms = lockIn_.compositeCarrierRms();
        const bool highSnrSeed = (spectralRms >= baseGate * 3.2);
        const double seedCarrierAmp = highSnrSeed
            ? ((pllSeedRms > 1e-7) ? std::max(pllSeedRms, carrierBandRms * 0.35) : (carrierBandRms * 0.55))
            : ((pllSeedRms > 1e-7) ? std::max(pllSeedRms, spectralRms * 0.20) : (spectralRms * 0.35));
        filtTargetHz_ = prelimTarget;
        monoKalman_.seed(initC, seedCarrierAmp, 1.8);
        for (auto& hk : harmKalman_) hk.reset();
        pitchHist_.fill(initC);
        pitchHistCount_ = 1;
        pitchHistHead_ = 1;
        noteTrackHops_ = 1;
        repluckClampHops_ = 0;
        pegCatchupHops_ = 0;
        slowPegVotes_ = 0;
        lastSlowPegDelta_ = 0.0;
        lastPegSlew01_ = 0.0;
        return (prelimTarget > 0.0) ? (prelimTarget * std::exp2(initC / 1200.0)) : seedHz;
    }

    // Re-target smoothly if Chromatic peg bend stepped into adjacent semitone or A4 reference changed
    if (filtTargetHz_ > 0.0 && prelimTarget > 0.0 && prelimTarget != filtTargetHz_) {
        const double shiftC = cents(filtTargetHz_, prelimTarget);
        monoKalman_.shiftReference(shiftC);
        for (double& v : pitchHist_) v += shiftC;
        filtTargetHz_ = prelimTarget;
    }

    double rawHz = cand.hz;
    if (std::abs(cents(rawHz, lastMonoHz_)) > 18.0 && cand.clarity < 0.56) {
        rawHz = lastMonoHz_;
    }

    const auto phase = sustainPhase(prelimTarget);
    double trebleHz = 0.0;
    const auto* treblePeak = (prelimTarget >= 880.0 && noteTrackHops_ >= 8 &&
        semitoneOverlapHops_ == 0)
        ? nearestStiffPeak(activePeaks, cand.hz, 1.0) : nullptr;
    const double minTrebleCarrierSnr = (ctx_.config_.noiseSuppression == NoiseSuppression::strong) ? 5.2 : 8.0;
    const bool cleanTreble = treblePeak && treblePeak->snr >= minTrebleCarrierSnr &&
        treblePeak->amplitude >= baseGate * 0.50 &&
        trebleCarrier(treblePeak->hz, baseGate, trebleHz);
    const bool phaseAgrees = cleanTreble || phase.inliers >= 3;
    // A rising envelope alone is not another pluck. Keep the original
    // clamp for ambiguous attacks; release it on independent agreement.
    if (phaseAgrees) repluckClampHops_ = 0;
    else if (onsetActive && noteTrackHops_ > 14) repluckClampHops_ = 9u;

    double preLockCents = cleanTreble ? cents(trebleHz, prelimTarget) : phase.cents;
    double preLockWeight = phaseAgrees ? 0.96 : 0.0;
    const bool preValidLock = phaseAgrees ||
        (noteTrackHops_ >= 2 && repluckClampHops_ == 0 && lockIn_.isActive() &&
         lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, preLockCents, preLockWeight));
    // In a common envelope null, every usable mode has fallen off
    // its crest. Do not carry the preceding turn's open bandwidth into
    // the phase reversal. A new verified motion can re-arm it normally.
    const bool commonNull = !cleanTreble && phase.crests == 0 &&
        (phaseAgrees || (pegCatchupHops_ > 0 && prelimTarget < 880.0)) &&
        !lockIn_.trackOnSlewCrest(0) && !lockIn_.trackOnSlewCrest(1) &&
        !lockIn_.trackOnSlewCrest(2);
    if (commonNull) pegCatchupHops_ = 0;
    const double pllPegSlew = commonNull ? 0.0 : lockIn_.pegSlewStrength();
    if (pllPegSlew >= 0.65) {
        pegCatchupHops_ = 14u; // Keep Kalman convergence open for ~330ms after peg stops until state lands!
        slowPegVotes_ = 0;
    } else if (pegCatchupHops_ > 0) {
        --pegCatchupHops_;
    } else if (preValidLock && noteTrackHops_ >= (cleanTreble ? 10u : 16u) &&
               (!onsetActive || phase.crests >= 3 || cleanTreble) && preLockWeight >= 0.52 &&
               (!lockIn_.hasPartialSurge() || phase.crests >= 3 || cleanTreble) &&
               spectralRms >= baseGate * 1.45) {
        // Dual-domain (FFT peak + PLL phase) slow/late-decay peg consensus:
        // Requires non-beating envelope crest + tight FFT-vs-PLL agreement across consecutive hops.
        int cleanCrestTracks = 0;
        for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
            if (lockIn_.trackConfidence(m) >= 0.48 && lockIn_.trackOnSlewCrest(m)) {
                ++cleanCrestTracks;
            }
        }
        const double rawCandC = cents(cand.hz, prelimTarget);
        const double deltaPll = preLockCents - monoKalman_.x;
        const double deltaSpec = rawCandC - monoKalman_.x;
        const double dist = std::abs(deltaPll);
        const bool loneMicPartial = (isMic && cleanCrestTracks == 1);
        const bool strongSustainSnr = (spectralRms >= baseGate * 3.2);
        const double minSlowDist = (strongSustainSnr && (phase.crests >= 3 || cleanTreble)) ? 0.58 :
                                   (loneMicPartial ? 2.85 : 1.35);
        const double minSlowClarity = loneMicPartial ? 0.78 : 0.56;
        const double agreeTol = loneMicPartial
            ? std::clamp(0.24 + 0.12 * dist, 0.28, 0.85)
            : std::clamp(0.32 + 0.18 * dist, 0.38, 1.45);
        const bool dualDomain = cleanCrestTracks >= 1 && deltaPll * deltaSpec > 0.0 &&
            std::abs(rawCandC - preLockCents) <= agreeTol &&
            cand.snrProm >= (loneMicPartial ? 0.45 : 0.22) && cand.clarity >= minSlowClarity &&
            (!loneMicPartial || lockIn_.trackAtCrest(0) || lockIn_.trackAtCrest(1));
        const bool trebleMove = cleanTreble && deltaPll * deltaSpec > 0.0 &&
            std::abs(rawCandC - preLockCents) <= std::min(2.4, 0.36 + 0.32 * dist);
        const bool multipleCrests = strongSustainSnr && phase.crests >= 4 && dist <= 18.0;
        if (dist >= minSlowDist && dist <= 48.0 && (dualDomain || trebleMove || multipleCrests)) {
            const bool stagnantWhisperTail = (hmm_.voicedPeakRms_ < baseGate * 18.0 &&
                                              spectralRms < baseGate * 1.85 && dist < 2.20 &&
                                              slowPegVotes_ >= 1u &&
                                              std::abs(preLockCents - lastSlowPreLockCents_) < 0.035);
            if (deltaPll * lastSlowPegDelta_ <= 0.0 || dist + 0.20 < std::abs(lastSlowPegDelta_)) {
                slowPegVotes_ = 1u;
            } else if (!stagnantWhisperTail) {
                ++slowPegVotes_;
            }
            lastSlowPreLockCents_ = preLockCents;
            lastSlowPegDelta_ = deltaPll;
            const unsigned needVotes = (trebleMove || multipleCrests ||
                                        (cleanCrestTracks >= 2 && dist >= 2.2)) ? 3u
                                      : ((cleanCrestTracks >= 2) ? 4u : 5u);
            if (slowPegVotes_ >= needVotes) {
                pegCatchupHops_ = 11u;
                slowPegVotes_ = 0u;
            }
        } else {
            slowPegVotes_ = 0u;
            lastSlowPegDelta_ = 0.0;
        }
    } else {
        slowPegVotes_ = 0u;
        lastSlowPegDelta_ = 0.0;
    }
    // Re-open the existing tracker only on an independently measured
    // continuing voice. Never convert a missing observation into a pitch.
    double landing = 0.0;
    if (isMic && sameNoteTrack && !commonNull &&
        noteTrackHops_ >= 11 && semitoneOverlapHops_ == 0 &&
        ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        cand.clarity > 0.72 && cand.snrProm > 0.35 && spectralRms >= baseGate * 1.3) {
        const double base = prelimTarget * std::exp2(monoKalman_.x / 1200.0);
        const double delta = cents(cand.hz, base);
        if (std::abs(delta) > 0.4 && std::abs(delta) < 26.0) {
            const double shift = settledCarrier(input_, base, baseGate, delta);
            // At a vibrato extremum a short plateau can momentarily
            // oppose the running trajectory. If so, let the ordinary
            // tracker reverse first before accelerating a small step.
            const bool againstMotion = monoKalman_.vel * shift < 0.0 &&
                std::abs(monoKalman_.vel) * dt > 0.2 * std::abs(shift);
            if (!againstMotion && std::abs(shift) < 25.0 && std::abs(shift) >= 1.2) {
                landing = shift;
                pegCatchupHops_ = std::max(pegCatchupHops_, 3u);
            }
        }
    }
    const bool pegActiveOrCatchingUp = (semitoneOverlapHops_ == 0) && ((pllPegSlew >= 0.35) || (pegCatchupHops_ > 0));

    double detCents = cents(rawHz, prelimTarget);
    if (repluckClampHops_ > 0) {
        --repluckClampHops_;
        detCents = std::clamp(detCents, monoKalman_.x - 1.60, monoKalman_.x + 0.95);
    } else if (noteTrackHops_ <= 5 && detCents > monoKalman_.x + 1.10) {
        detCents = monoKalman_.x + 1.10;
    } else if (!onsetActive && noteTrackHops_ > 18 && spectralRms < baseGate * 2.2 &&
               !pegActiveOrCatchingUp &&
               (cand.snrProm < 0.42 || lockIn_.maxConfidence() < 0.48)) {
        detCents = std::clamp(detCents, monoKalman_.x - 0.85, monoKalman_.x + 0.85);
    }

    pitchHist_[pitchHistHead_] = detCents;
    pitchHistHead_ = (pitchHistHead_ + 1) % pitchHist_.size();
    if (pitchHistCount_ < pitchHist_.size()) ++pitchHistCount_;
    if (noteTrackHops_ < 10000) ++noteTrackHops_;

    double medCents = detCents;
    if (pitchHistCount_ >= 3) {
        const double a = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 1) % pitchHist_.size()];
        const double b = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 2) % pitchHist_.size()];
        const double c = pitchHist_[(pitchHistHead_ + pitchHist_.size() - 3) % pitchHist_.size()];
        medCents = std::max(std::min(a, b), std::min(std::max(a, b), c));
        if (pegActiveOrCatchingUp && ((a > b && b > c) || (a < b && b < c))) {
            medCents = 0.72 * a + 0.28 * b;
        }
    }

    // Fuse spectral estimate with Fletcher-destretched Carrier-Tracking PLL consensus
    double fusedCents = medCents;
    double lockCents = 0.0;
    double lockWeight = 0.0;
    bool hasValidLock = false;
    if (phaseAgrees) {
        hasValidLock = true;
        lockCents = preLockCents;
        lockWeight = preLockWeight;
        // Do not invert trust as the FFT leaves a coherent phase cluster.
        // Preserve normal beat-node damping until a genuine slew is verified.
        fusedCents = lockCents;
    } else if (noteTrackHops_ >= 2 && repluckClampHops_ == 0 &&
               lockIn_.isActive() &&
               lockIn_.blendedFundamentalCents(prelimTarget, fletcher_.alphaB, lockCents, lockWeight)) {
        hasValidLock = true;
        if (isMic && prelimTarget < 105.0) {
            double bestUpperHarmConf = 0.0;
            for (std::size_t m = 1; m < LockInStrobeBank::kTrackHarmonics; ++m) {
                bestUpperHarmConf = std::max(bestUpperHarmConf, lockIn_.trackConfidence(m));
            }
            if (bestUpperHarmConf < 0.38) {
                lockWeight = std::min(lockWeight, 0.24);
            }
        }
        int pllActiveTracksNow = 0;
        for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
            if (lockIn_.trackConfidence(m) >= 0.42) ++pllActiveTracksNow;
        }
        double effLockW = lockWeight;
        if ((noteTrackHops_ < 9 || onsetActive) && (pllActiveTracksNow < 2 || lockCents < medCents - 1.5)) {
            const double atkRamp = std::clamp(static_cast<double>(noteTrackHops_ - 1) / 8.0, 0.12, 1.0);
            effLockW *= atkRamp * (onsetActive ? 0.38 : 1.0);
        }
        const double diffLM = std::abs(lockCents - medCents);
        if (semitoneOverlapHops_ > 0 && diffLM > 2.0) {
            effLockW *= 0.12;
        }
        const double pllDistFromKal = std::abs(lockCents - monoKalman_.x);
        const double medDistFromKal = std::abs(medCents - monoKalman_.x);
        const bool pllLeadingPeg = pegActiveOrCatchingUp &&
                                   ((pllDistFromKal > medDistFromKal) ||
                                    (pegCatchupHops_ > 0 && (std::abs(medCents) <= 22.0 || medDistFromKal <= pllDistFromKal + 4.5)));
        const double specTrust = std::clamp((cand.snrProm - 0.10) / 0.52, 0.0, 1.0) * (pllLeadingPeg ? 0.10 : 1.0);
        if (diffLM <= 1.25 || (pllLeadingPeg && diffLM <= 24.0)) {
            const double leadW = (pllLeadingPeg && pllActiveTracksNow >= 2)
                ? std::max(effLockW, 0.96)
                : effLockW;
            fusedCents = (1.0 - leadW) * medCents + leadW * lockCents;
        } else if (diffLM <= 2.60) {
            const double tBlend = (diffLM - 1.25) / 1.35;
            const double w = effLockW * (1.0 - 0.62 * specTrust * tBlend);
            fusedCents = (1.0 - w) * medCents + w * lockCents;
        } else if (diffLM <= 28.0 && cand.snrProm > 0.08) {
            const double huberRatio = 2.60 / diffLM;
            const double w = effLockW * huberRatio * (1.0 - 0.62 * specTrust);
            fusedCents = (1.0 - w) * medCents + w * lockCents;
        } else if (cand.snrProm <= 0.08 && lockWeight >= 0.45) {
            fusedCents = lockCents;
        }
    }

    // Clear catch-up latch immediately once monoKalman_.x lands within 0.15c of new post-turn pitch!
    if (pegCatchupHops_ > 0 && pllPegSlew < 0.35) {
        const double targetRef = hasValidLock ? lockCents : fusedCents;
        // A fast turn can end before the phase filters reach the new
        // frequency. Let several agreeing crest observations settle first.
        if ((std::abs(targetRef - monoKalman_.x) <= 0.15 &&
             ((!cleanTreble && phase.crests < 3) || pegCatchupHops_ <= 5)) || lockIn_.maxConfidence() < 0.38) {
            pegCatchupHops_ = 0;
        }
    }
    const double verifiedPegFollow01 = pegActiveOrCatchingUp ? 1.0 : 0.0;
    lastPegSlew01_ = verifiedPegFollow01;

    // Carrier-Envelope & PLL-Coherence Gated Bandwidth
    const double liMaxConf = lockIn_.maxConfidence();
    const double pllCarrierRms = lockIn_.compositeCarrierRms();
    const bool highSnrAttackWindow = (noteTrackHops_ <= 26 && spectralRms >= baseGate * 3.2);
    const double kalmanCarrierAmp = highSnrAttackWindow
        ? ((pllCarrierRms > 1e-7) ? std::max(pllCarrierRms, carrierBandRms * 0.30) : (carrierBandRms * 0.55))
        : ((pllCarrierRms > 1e-7) ? std::max(pllCarrierRms, spectralRms * 0.20) : spectralRms);

    const double absRefFloor = std::max(baseGate * 0.90, noiseFloorRms * 1.15);
    const double margin01 = std::clamp((spectralRms - absRefFloor * 0.72) / std::max(1e-7, absRefFloor * 1.85), 0.02, 1.0);
    const double lifeCarrier = (monoKalman_.peakAmp > 1e-8)
        ? std::clamp(kalmanCarrierAmp / (monoKalman_.peakAmp * 0.28), 0.08, 1.0)
        : 1.0;
    if (!onsetActive && noteTrackHops_ > 16 && spectralRms < baseGate * 1.35 && verifiedPegFollow01 < 0.25) {
        fusedCents = std::clamp(fusedCents, monoKalman_.x - 0.14, monoKalman_.x + 0.14);
    }
    int activePllCnt = 0;
    for (std::size_t m = 0; m < LockInStrobeBank::kTrackHarmonics; ++m) {
        if (lockIn_.trackConfidence(m) >= 0.42) ++activePllCnt;
    }
    if (!onsetActive && noteTrackHops_ >= 6 && activePllCnt <= 1 && verifiedPegFollow01 < 0.25) {
        fusedCents = std::clamp(fusedCents, monoKalman_.x - 2.6, monoKalman_.x + 2.6);
    }
    // Keep wide excursion check strictly for pllTailScale,
    // passing ONLY verifiedPegFollow01 into monoKalman_.step so vibrato/spurs/beats never lose damping!
    const bool activePegExcursion = (verifiedPegFollow01 >= 0.35) ||
                                    (lockWeight >= 0.50 && spectralRms >= baseGate * 1.55 &&
                                     ((activePllCnt >= 2 && std::abs(fusedCents - monoKalman_.x) > 4.6) ||
                                      (activePllCnt >= 1 && std::abs(monoKalman_.vel) > 11.0)));
    const double pllTailScale = activePegExcursion
        ? 1.0
        : ((lifeCarrier * lifeCarrier) + verifiedPegFollow01 * (1.0 - lifeCarrier * lifeCarrier));
    const double pllProm = (liMaxConf >= 0.46)
        ? ((0.30 + 0.70 * liMaxConf * liMaxConf) * pllTailScale)
        : 0.0;
    const double effProm = std::max(cand.snrProm * (margin01 * margin01), pllProm);
    const double gammaSnr = std::clamp(effProm * (0.45 + 0.55 * std::max(cand.clarity, liMaxConf)),
                                       0.015, 1.0);

    const double baseFcMin = isMic ? 0.026 : 0.10;
    const bool cleanHighSnrBass = (prelimTarget >= 68.0 && prelimTarget < 115.0 &&
                                   activePllCnt >= 2 && spectralRms >= baseGate * 3.2);
    const unsigned settleHops = (prelimTarget < 68.0) ? 30u : (cleanHighSnrBass ? 28u : 15u);
    const bool initialConverging = (noteTrackHops_ <= settleHops) &&
        !(noteTrackHops_ >= 6 && activePllCnt <= 1 && monoKalman_.x < -4.0) &&
        (fusedCents < monoKalman_.x || (noteTrackHops_ >= 3 && std::abs(fusedCents - monoKalman_.x) > (cleanHighSnrBass ? 0.85 : 2.0)));
    const double settlePeakFc = cleanHighSnrBass ? 2.95 : 1.85;
    const double fcMin = initialConverging
        ? (baseFcMin + (settlePeakFc - baseFcMin) * gammaSnr)
        : baseFcMin;
    const double betaSpeed = isMic ? 0.165 : 0.185;

    if (landing != 0.0) fusedCents = monoKalman_.x + landing;
    const double prevKalX = monoKalman_.x;
    double outCents = monoKalman_.step(fusedCents, kalmanCarrierAmp, gammaSnr, dt,
                                       ctx_.config_.inputProfile, fcMin, betaSpeed, verifiedPegFollow01);
    if (noteTrackHops_ <= 12) {
        const double loBound = std::min(prevKalX, fusedCents);
        const double hiBound = std::max(prevKalX, fusedCents);
        if (outCents < loBound) {
            outCents = loBound;
            monoKalman_.x = outCents;
            monoKalman_.vel *= 0.25;
        } else if (outCents > hiBound) {
            outCents = hiBound;
            monoKalman_.x = outCents;
            monoKalman_.vel *= 0.25;
        }
    }
    return prelimTarget * std::exp2(outCents / 1200.0);
}

}  // namespace model110::detail
