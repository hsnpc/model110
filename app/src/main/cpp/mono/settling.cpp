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
    // A beat crest can also produce a brief split between the lower
    // and upper groups. Require substantial energy from BOTH adjacent
    // lower orders and an independent phase fit on the same window.
    // One hop of overlap accommodates an upper partial fading first.
    double support = 0.0;
    for (unsigned back = 0; back <= 1; ++back) {
        const auto end = input.end_ - back * input.hop_;
        const auto base = back ? localSlope(input, end, hz) : root;
        if (std::abs(base.offset - root.offset) > 1.0 || base.level <= 4.0 * gate) continue;
        const auto second = localSlope(input, end, 2 * hz);
        const auto third = localSlope(input, end, 3 * hz);
        if (std::abs(second.offset - base.offset) > 2.5 ||
            std::abs(third.offset - base.offset) > 2.5 ||
            std::min(second.level, third.level) <= gate) continue;
        const double strength = std::min(second.level, 1.6 * third.level) / base.level;
        support = std::max(support, std::clamp((strength - 0.40) / 0.25, 0.0, 1.0));
    }
    return 0.20 * root.offset * support;
}

// A brief interruption can restart the filter behind the sounding
// pitch. Check five strong partials against both the phase bank and
// the PCM before using this estimate during reacquisition.
double recoveredStack(const FrontEnd& input, const LockInStrobeBank& bank,
                      double hz, double gate, double lag, bool recent) noexcept {
    // A previously verified stack may approach the guide as the filter
    // catches up. Re-measure all five lines even during this handoff.
    if (5.0 * hz >= 0.40 * input.rate_ || std::abs(lag) > (recent ? 4.0 : 2.0)) return 0.0;
    double line;
    if (!upperGroup(bank, hz, 0, 5, 0.0, 0.75, recent ? 4 : 5,
                    recent ? 4.0 : 2.0, 8.0, line) ||
        std::abs(line) < 1.5 || std::abs(line - lag) < (recent ? 1.0 : 2.5)) return 0.0;
    const auto root = localSlope(input, input.end_, hz);
    if (root.level < 5 * gate || root.offset * line <= 0.0 ||
        std::abs(root.offset - line) >= (recent ? 4.5 : 3.0) || std::abs(root.offset) < 3.0) return 0.0;
    // In a run, partials can brighten or fade at different times.
    // Allow one noisier slope only if the other four still agree, all
    // five phases concur and no strong partial reverses direction.
    unsigned clean = 0;
    for (unsigned k = 1; k <= 5; ++k) {
        const auto a = k == 1 ? root : localSlope(input, input.end_, k * hz);
        const auto b = localSlope(input, input.end_ - input.hop_, k * hz);
        if (a.level <= std::max(recent ? gate : 1.5 * gate, 0.15 * root.level) ||
            a.level < 0.75 * b.level || a.level > 1.25 * b.level ||
            a.offset * line <= 0.0 || b.offset * line <= 0.0 ||
            a.spread >= 4.0 || b.spread >= 4.0 ||
            std::abs(a.offset - root.offset) >= (recent ? 4.0 : 2.0) ||
            std::abs(b.offset - a.offset) >= 3.0) return 0.0;
        if (a.spread < (recent ? 3.0 : 1.3) && b.spread < (recent ? 3.0 : 2.0)) ++clean;
    }
    if (clean < (recent ? 4u : 5u)) return 0.0;
    return std::copysign(std::min(std::abs(line), std::abs(root.offset)), line);
}

// A weak or dephasing line can end a five-partial run before the
// filter catches up. Measure the remaining majority again and use
// only part of the residual. Never carry a previous pitch forward.
double trailingStack(const FrontEnd& input, const LockInStrobeBank& bank,
                     double hz, double gate) noexcept {
    if (5.0 * hz >= 0.40 * input.rate_) return 0.0;
    const auto root = localSlope(input, input.end_, hz);
    const double phase = bank.trackCentsRelativeTo(0, hz);
    if (root.level < 5.0 * gate || root.spread >= 1.5 || !bank.trackOnSlewCrest(0) ||
        bank.trackConfidence(0) <= 0.75 || root.offset * phase <= 0.0 ||
        std::abs(root.offset - phase) >= 2.5 || std::abs(phase) >= 8.0 ||
        std::abs(phase) < 1.0) return 0.0;
    unsigned votes = 0;
    for (unsigned k = 1; k < 5; ++k) {
        const double line = bank.trackCentsRelativeTo(k, hz);
        if (bank.trackConfidence(k) <= 0.75 || !bank.trackOnSlewCrest(k) ||
            line * phase <= 0.0 || std::abs(line - phase) >= 3.0) continue;
        const auto partial = localSlope(input, input.end_, (k+1)*hz);
        if (partial.level > gate && partial.spread < 2.5 &&
            std::abs(partial.offset - root.offset) < 2.0 && partial.offset * phase > 0.0)
            ++votes;
    }
    if (votes < 3) return 0.0;
    return 0.60 * std::copysign(std::min(std::abs(phase), std::abs(root.offset)), phase);
}

// At low cycle counts a weak phase lock alone cannot validate a
// reversal. Recheck a strong lower triplet and its amplitude history.
double measuredReversal(const FrontEnd& input, double hz, double gate, double lag) noexcept {
    if (std::abs(lag) < 0.8 || std::abs(lag) > 3.0) return 0.0;
    const auto root = localSlope(input, input.end_, hz);
    if (root.level < 6 * gate || root.offset * lag <= 0.0 ||
        std::abs(root.offset - lag) >= 1.6 || root.spread >= 1.5) return 0.0;
    const auto prior = localSlope(input, input.end_ - input.hop_, hz);
    if (root.level < 0.9 * prior.level || root.level > 1.1 * prior.level ||
        prior.offset * lag <= 0.0 || prior.spread >= 2.0) return 0.0;
    // The two stronger lines can continue through a small ripple at
    // the fundamental. Require both to confirm the spectral estimate.
    double sum = 0.0;
    for (unsigned k = 2; k <= 3; ++k) {
        const auto a = localSlope(input, input.end_, k * hz);
        const auto b = localSlope(input, input.end_ - input.hop_, k * hz);
        if (a.level <= root.level || a.level < 0.9 * b.level || a.level > 1.1 * b.level ||
            a.spread >= 1.0 || b.spread >= 1.5 || a.offset * lag <= 0.0 ||
            b.offset * lag <= 0.0 || std::abs(a.offset - lag) >= 1.0 ||
            std::abs(b.offset - a.offset) >= 1.0) return 0.0;
        sum += a.offset;
    }
    return 0.25 * sum;
}

// The filter can coast past a turn on a weak root. Check that the
// strong middle harmonics have actually changed direction together.
// Require independent phase tracks at crests and repeat the time-domain
// fit one hop earlier. A single bright harmonic cannot trigger this.
double stackBrake(const FrontEnd& input, const LockInStrobeBank& bank, double hz,
                  double gate, double velocity, double stretch) noexcept {
    if (4.0 * hz >= 0.40 * input.rate_) return 0.0;
    double group;
    if (!upperGroup(bank, hz, 1, 3, stretch, 0.65, 3, 3.0, 8.0, group) ||
        group * velocity >= 0.0 || std::abs(group) < 1.5) return 0.0;
    const auto root = localSlope(input, input.end_, hz);
    const double sign = std::copysign(1.0, group);
    // Even a quiet fundamental can reveal that the upper group is
    // moving independently. Avoid a one-hop kick against that line.
    const double limit = root.level >= gate && sign * root.offset < -1.5 ? 0.9 : 3.0;
    double support = std::abs(group);
    unsigned repeated = 0;
    for (unsigned k = 2; k <= 4; ++k) {
        const auto line = localSlope(input, input.end_, k * hz);
        const auto prior = localSlope(input, input.end_ - input.hop_, k * hz);
        const double correction = stretch * (k * k - 1.0);
        const double now = sign * (line.offset - correction);
        if (line.level < std::max(4.0 * gate, 3.0 * root.level) ||
            line.level < 0.78 * prior.level || line.level > 1.22 * prior.level ||
            line.spread > 2.5 || now < 1.0 || now > 10.0) return 0.0;
        support = std::min(support, now);
        if (prior.spread < 2.5 && sign * (prior.offset - correction) > 1.0)
            ++repeated;
    }
    return repeated >= 2 ? sign * std::min(limit, support) : 0.0;
}

// A very strong fundamental with sparse upper partials may outrun
// a nearly stationary guide. Verify the onset of movement against
// the phase tracker and the recent history of upper orders.
double sparseMotion(const FrontEnd& input, const LockInStrobeBank& bank,
                    double hz, double gate, double lag, double velocity) noexcept {
    if (6.0 * hz >= 0.40 * input.rate_ || std::abs(lag) > 1.0 ||
        !bank.trackOnSlewCrest(0) || bank.trackConfidence(0) < 0.8) return 0.0;
    const double low = bank.trackCentsRelativeTo(0, hz);
    if (std::abs(low) < 2.0 || std::abs(low) > 6.0 || low * lag <= 0.0 ||
        low * velocity <= 0.0) return 0.0;
    const auto root = localSlope(input, input.end_, hz);
    if (root.level < 12 * gate || root.spread > 1.5 ||
        root.offset * low <= 0.0 || std::abs(root.offset - low) > 3.0) return 0.0;
    const auto prior = localSlope(input, input.end_ - input.hop_, hz);
    if (root.level < 0.9 * prior.level || root.level > 1.20 * prior.level ||
        prior.spread > 2.5 || prior.offset * low <= 0.0 ||
        std::abs(prior.offset - low) > 1.0) return 0.0;
    // During a ramp the higher lines can lead the fundamental.
    // Require a pair on the preceding window, and at least one
    // of those same orders still advancing on the current window.
    const double sign = std::copysign(1.0, low);
    unsigned confirmed = 0;
    bool live = false;
    for (unsigned k = 2; k <= 6; ++k) {
        const auto upper = localSlope(input, input.end_ - input.hop_, k * hz);
        if (upper.level > 0.08 * prior.level) return 0.0;
        if (upper.level < gate || upper.spread > 4.0 ||
            sign * upper.offset < std::abs(low) || sign * upper.offset > 12.0) continue;
        ++confirmed;
        const auto now = localSlope(input, input.end_, k * hz);
        if (now.level > gate && now.level > 0.75 * upper.level &&
            now.level < 1.3 * upper.level && now.spread < 4.0 &&
            std::abs(now.offset - upper.offset) < 1.5 &&
            sign * now.offset > std::abs(low))
            live = true;
    }
    return confirmed >= 2 && live ? 0.4 * low : 0.0;
}

// A sparse upper stack may fade before the root finishes moving. Recover
// the remaining distance only while the phase and both recent fits still
// support the movement. Never carry the last correction as a measurement.
double sparseResidual(const FrontEnd& input, const LockInStrobeBank& bank,
                      double hz, double gate, double lag, double velocity,
                      double previous, unsigned age) noexcept {
    if (std::abs(lag) > 1.5 || lag * velocity <= 0.0 ||
        bank.trackConfidence(0) < 0.85 || !bank.trackOnSlewCrest(0) ||
        6 * hz >= 0.40 * input.rate_) return 0.0;
    const double low = bank.trackCentsRelativeTo(0, hz);
    if (std::abs(low) < 2.0 || std::abs(low) > 10.0 || low * lag <= 0.0) return 0.0;
    const auto n = input.hop_;
    const auto end = input.end_;
    const auto root = localSlope(input, end, hz);
    const double sign = std::copysign(1.0, low);
    if (root.level < 15 * gate || root.spread > 3.5 || root.offset * low <= 0.0)
        return 0.0;
    const auto prev = localSlope(input, end - n, hz);
    // If the short fit has started to turn, allow a single half-size
    // exit while both the full window and lock still agree. A sign
    // change, falling confidence or an interrupted run ends it outright.
    const bool active = previous * low > 0.0 && age < 3;
    if (active && age > 0 && root.level >= 0.75 * prev.level &&
        root.level <= 1.20 * prev.level && prev.spread < 1.5 &&
        prev.offset * low > 0.0 && std::abs(root.offset - low) < 2.0 &&
        (age == 2 || root.spread > 1.5)) {
        return sign * std::min({0.5 * std::abs(previous), 0.6 * std::abs(low),
                                std::abs(root.offset)});
    }
    if (root.spread > 1.5 || root.level < 0.85 * prev.level || root.level > 1.22 * prev.level ||
        prev.spread > 2.5 || prev.offset * low <= 0.0) return 0.0;
    // A fading, near-stationary residual during deceleration. Require the
    // next two partials to support the root.
    if (previous == 0.0 && std::abs(root.offset) < 2.0 &&
        std::abs(prev.offset) > std::abs(root.offset) && prev.spread < 1.0) {
        double group;
        if (!upperGroup(bank, hz, 0, 3, 0.0, 0.75, 2, 3.0, 6.0, group) || group * low <= 0.0)
            return 0.0;
        for (unsigned k = 2; k <= 3; ++k) {
            const auto line = localSlope(input, end, k * hz);
            if (line.level > 0.06 * root.level || line.level < 0.5 * gate) return 0.0;
        }
        return sign * 0.65 * std::min(std::abs(lag), std::abs(root.offset));
    }
    if (!active || age >= 2 || sign * root.offset < std::abs(low) || sign * root.offset > std::abs(low) + 3.5 ||
        sign * prev.offset < std::abs(low) - 2.0 || sign * prev.offset > 11.0) return 0.0;
    const auto fresh = localSlope(input, end, hz, 2 * ((n + 2) / 4));
    if (fresh.spread > 2.5 || std::abs(fresh.offset - root.offset) > 2.0 ||
        fresh.level < 0.80 * root.level || fresh.level > 1.2 * root.level) return 0.0;
    return std::clamp(0.8 * low, -4.0, 4.0);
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
// Only the published pitch can move. The ordinary detector, phase
// tracks and Kalman state remain the reference on every hop.
bool MonoEngine::followCarrier(Pitch& pitch, double guide, double lag, double gate) noexcept {
    const auto n = input_.hop_;
    const auto end = input_.end_;
    const double hz = pitch.hz;
    if (hz * 3 >= input_.rate_ * 0.40 || lockIn_.trackConfidence(0) <= 0.65 ||
        lockIn_.trackConfidence(1) <= 0.60 || !lockIn_.trackOnSlewCrest(0)) return false;
    const double low = lockIn_.trackCentsRelativeTo(0, hz);
    const double second = lockIn_.trackCentsRelativeTo(1, hz);
    const bool recent = carrierRun_.end + n == end && carrierRun_.target == pitch.targetHz;

    // A spectral flux spike can re-arm the pluck guard during a fine
    // turn. A pair of strong, phase-coherent lines on two successive
    // windows can supply part of the residual without lifting the guard.
    double shift = 0.0, level = 0.0;
    if (!recent && repluckClampHops_ && std::abs(lag) < 1.8) {
        if (std::abs(low) <= 0.55 || std::abs(low) >= 4.0 ||
            low * monoKalman_.vel <= 0.0 || std::abs(monoKalman_.vel) <= 3.0 ||
            std::abs(second - low) >= 0.5 || !lockIn_.trackOnSlewCrest(1) ||
            lockIn_.trackConfidence(2) <= 0.60 || !lockIn_.trackOnSlewCrest(2)) return false;
        // A parallel excursion of all three lines also occurs during
        // beating. Only compensate a third order lagging the lower pair.
        const double third = lockIn_.trackCentsRelativeTo(2, hz);
        if ((low - third) * std::copysign(1.0, low) < 0.35) return false;
        const auto root = localSlope(input_, end, hz);
        if (root.spread >= 0.65 || root.offset * low <= 0.0 ||
            std::abs(root.offset - low) >= 0.60) return false;
        const auto prior = localSlope(input_, end - n, hz);
        if (std::abs(prior.offset - root.offset) >= 1.3 || prior.spread >= 0.70) return false;
        for (unsigned k = 1; k <= 3; ++k) {
            const auto a = k == 1 ? root : localSlope(input_, end, hz * k);
            const auto b = k == 1 ? prior : localSlope(input_, end - n, hz * k);
            // A faint third order is common at a two-string crest.
            // Require a third independently prominent partial.
            if (a.level <= std::max(3.0 * gate, (k == 2 ? 0.20 : 0.30) * root.level) ||
                a.level <= 0.8 * b.level || a.level >= 1.2 * b.level) return false;
            if (k == 2 && (a.spread >= 0.65 || b.spread >= 0.70 ||
                std::abs(a.offset - root.offset) >= 0.30 ||
                std::abs(b.offset - prior.offset) >= 0.35)) return false;
        }
        shift = std::clamp(0.65 * root.offset, -0.95, 0.95);
    } else {
        // A nearly sinusoidal note can outrun the median. Start only
        // when three orders confirm the guide in two overlapping fits.
        if (std::abs(lag) <= (recent ? 1.0 : 4.0) || std::abs(lag) >= 18.0 ||
            low * lag <= 0.0 || second * lag <= 0.0 ||
            std::abs(low - lag) >= (recent ? 5.0 : 3.0)) return false;
        const auto root = localSlope(input_, end, hz);
        if (root.level <= 8 * gate || root.offset * lag <= 0.0) return false;
        level = root.level;
        if (!recent) {
            double secondGain = 1.0;
            for (unsigned k = 1; k <= 3; ++k) {
                const auto a = k == 1 ? root : localSlope(input_, end, hz * k);
                if (a.level <= gate || (k > 1 && a.level >= 0.15 * root.level) ||
                    std::abs(a.offset - lag) >= 2.5 || a.spread >= 1.5) return false;
                const auto b = localSlope(input_, end - n, hz * k);
                if (b.level <= gate || b.spread >= 3.0 || std::abs(b.offset - lag) >= 3.0 ||
                    a.level < 0.60 * b.level || a.level > 1.60 * b.level) return false;
                // Near cancellation the second and third harmonics can
                // trade strength while their phase slopes still agree.
                // Compare their ratio across the two measured windows.
                if (k == 2) secondGain = a.level / b.level;
                if (k == 3 && (a.level < 0.5 * secondGain * b.level ||
                               a.level > 2.0 * secondGain * b.level)) return false;
            }
        } else {
            // Use the old result to bound the step, never as a pitch
            // measurement. Drop out on contradictory or fading evidence.
            if (level <= 0.70 * carrierRun_.level || level >= 1.40 * carrierRun_.level ||
                root.spread >= 5.0 || std::abs(root.offset - low) >= 4.5 ||
                std::abs(second - lag) >= 5.0 ||
                cents(carrierRun_.hz, hz) * lag <= 0.0) return false;
        }
        // A fast reversal can finish during either step of this run.
        // Accept the plateau only if the latest half-width fit agrees.
        // A lagging full window can still be on the preceding leg.
        if (std::abs(lag) > 4.0) {
            const auto half = 2 * ((n + 2) / 4);
            const auto fresh = localSlope(input_, end, hz, half);
            if (std::abs(fresh.offset - root.offset) < 0.75) {
                // A reversal or vibrato crest can look stationary on the
                // fundamental alone. Confirm the stop on recent upper
                // partials before replacing the bounded carrier estimate.
                const auto secondFit = localSlope(input_, end, 2 * hz, half);
                const auto thirdFit = localSlope(input_, end, 3 * hz, half);
                // A stable root across both windows can tolerate one drifting overtone.
                const bool steadyRoot = fresh.spread < 0.25 && root.spread < 0.25 &&
                    std::abs(fresh.offset - root.offset) < 0.25;
                const double secondGap = std::abs(secondFit.offset - fresh.offset);
                const double thirdGap = std::abs(thirdFit.offset - fresh.offset);
                const double near = std::min(secondGap, thirdGap);
                const double far = std::max(secondGap, thirdGap);
                // When a strong line is just outside the agreement band, use
                // the joint error budget of the two upper slopes. Keep the
                // full trajectory test and require a quiet root in both fits.
                const bool coherentStop = !recent && near < 1.0 &&
                    secondGap * secondGap + thirdGap * thirdGap < 2.0 &&
                    std::max(root.spread, fresh.spread) < 0.6 &&
                    std::max(secondFit.spread, thirdFit.spread) < 1.0 &&
                    std::min(secondFit.level, thirdFit.level) > 3.0 * gate;
                if (secondFit.level > gate && thirdFit.level > gate &&
                    (far < 1.0 || (steadyRoot && near < 1.0) || coherentStop) &&
                    followPlateau(pitch, guide, gate)) return true;
            }
        }
        if (recent) {
            // The long phase window can still describe the previous leg.
            // Stop extrapolating when a resolved upper partial has turned
            // against the root and the third line has already slowed down.
            const auto half = 2 * ((n + 2) / 4);
            const auto upper = localSlope(input_, end, 2 * hz, half);
            if (upper.level > 3.0 * gate && upper.offset * lag < 0.0) {
                const auto fresh = localSlope(input_, end, hz, half);
                const auto third = localSlope(input_, end, 3 * hz, half);
                if (third.level > 3.0 * gate && std::abs(fresh.offset - upper.offset) > 2.0 &&
                    third.offset * std::copysign(1.0, lag) < 0.5 * std::abs(lag)) {
                    // A dispersive second harmonic can reverse before the
                    // carrier. Retire the run here, but release part of the
                    // correction on this hop if the root and third still
                    // independently support it. Never extrapolate the exit.
                    const double gap = cents(carrierRun_.hz, hz);
                    if (upper.spread < 2.0 || third.offset * lag <= 0.0 ||
                        fresh.offset * lag <= 0.0 || fresh.spread > 2.0 ||
                        root.spread > 1.0 || third.spread > 2.0 ||
                        std::abs(fresh.offset - root.offset) > 1.5 ||
                        std::abs(gap) > 4.0) return false;
                    shift = std::copysign(std::min({0.70 * std::abs(gap),
                        std::abs(root.offset), std::abs(fresh.offset), 1.8}), lag);
                    level = 0.0;
                }
            }
        }
        if (level > 0.0) {
            const double bound = recent ? std::abs(cents(carrierRun_.hz, hz)) + 3.0 : 3.0;
            const double residual = std::min(std::abs(lag), std::abs(low));
            shift = std::copysign(std::min(bound, (recent ? 0.80 : 0.55) * residual), lag);
        }
    }
    const double next = hz * std::exp2(shift / 1200.0);
    if (std::abs(cents(next, pitch.targetHz)) > chromaticMarginCents ||
        !insideChromaticRange(next, ctx_.config_.referenceHz)) return false;
    pitch = tracked(next, pitch.targetHz);
    if (level > 0.0) carrierRun_ = {end, pitch.targetHz, next, level};
    return true;
}

// Under a sustained attack clamp, an already moving upper group can be
// far ahead of the low-pass estimate. Test both windows of each order.
// Stop when the long fit still contains a different leg of the motion.
static double clampedStack(const FrontEnd& in, double hz, double lag, double gate,
                           bool release) noexcept {
    const auto n = in.hop_;
    if (hz * n < 5 * in.rate_ || 4 * hz >= 0.39 * in.rate_ ||
        std::abs(lag) < (release ? 5.0 : 9.0) || std::abs(lag) > 24.0) return 0.0;
    double sum = 0.0;
    unsigned count = 0;
    for (unsigned k : {1u, 3u, 4u}) {
        const auto fast = localSlope(in, in.end_, k * hz);
        const auto slow = localSlope(in, in.end_, k * hz, 2 * n);
        if (fast.level < 4 * gate || slow.level < 3 * gate ||
            fast.spread > 2.0 || slow.spread > 2.8 ||
            fast.offset * lag <= 0 || std::abs(fast.offset) < (release ? 5.0 : 8.0) ||
            std::abs(fast.offset - slow.offset) > 3.5 ||
            std::abs(fast.offset - lag) > 5.5 ||
            (count && std::abs(fast.offset - sum / count) > 2.5)) return 0.0;
        const auto prior = localSlope(in, in.end_ - n, k * hz);
        if (prior.level < 3 * gate || prior.spread > 2.5 ||
            prior.offset * lag <= 0.0 || std::abs(prior.offset - fast.offset) > 5.0)
            return 0.0;
        sum += fast.offset;
        ++count;
    }
    return sum / count;
}

// On reacquisition a weak fundamental can lag a turn in its two
// strongest neighbours. Compare each resolved line with both the
// candidate and its own more recent phase slope.
static double upperReacquisition(const FrontEnd& input, double hz, double gate, double lag) noexcept {
    const auto n = input.hop_;
    if (hz * n < 3.0 * input.rate_ || 3 * hz >= 0.4 * input.rate_ ||
        std::abs(lag) < 1.0 || std::abs(lag) > 4.0) return 0.0;
    const auto root = localSlope(input, input.end_, hz, 3 * n);
    double sum = 0.0;
    for (unsigned k : {2u, 3u}) {
        const auto a = localSlope(input, input.end_, k * hz, 3 * n);
        if (a.level < 4 * gate || a.level < 5 * root.level ||
            a.spread > 2.0 || a.offset * lag <= 0.0 ||
            std::abs(a.offset - lag) > 1.25 ||
            (k == 3 && std::abs(a.offset - sum) > 0.6)) return 0.0;
        const auto b = localSlope(input, input.end_, k * hz);
        if (b.level < 0.5 * a.level || b.level > 1.5 * a.level ||
            b.spread > 2.0 || b.offset * lag <= 0.0 ||
            std::abs(b.offset - a.offset) > 5.0) return 0.0;
        sum += a.offset;
    }
    return std::copysign(std::min(std::abs(lag), 0.5 * std::abs(sum)), lag);
}

// A real reversal can leave the filtered velocity pointing the wrong
// way while the attack limiter is active. Look for a large displacement
// shared by the root and two upper orders on two time scales.
static double renewedMotion(const FrontEnd& in, double hz, double lag, double gate) noexcept {
    const auto n = in.hop_;
    if (hz * n < 3 * in.rate_ || 3 * hz >= 0.4 * in.rate_ ||
        std::abs(lag) < 4.0 || std::abs(lag) > 32.0) return 0.0;
    double sum = 0.0;
    for (unsigned k = 1; k <= 3; ++k) {
        const auto recent = localSlope(in, in.end_, hz * k);
        const auto longer = localSlope(in, in.end_, hz * k, 2 * n);
        if (recent.level < 4 * gate || longer.level < 4 * gate ||
            recent.spread > 2.0 || longer.spread > 5.0 ||
            recent.offset * lag <= 0.0 || longer.offset * lag <= 0.0 ||
            std::abs(recent.offset) < 7.0 || std::abs(recent.offset) > 30.0 ||
            std::abs(recent.offset - longer.offset) > 5.0 ||
            (k > 1 && std::abs(recent.offset - sum / (k - 1)) > 1.5)) return 0.0;
        sum += recent.offset;
    }
    return sum / 6.0;
}

// A bass reversal may arrive at the upper orders before the spectral
// median turns. Use only tight, unstretched groups. Reject opposing slopes
// and limit the influence of a single transient to a small offset.
static double bassReversal(const FrontEnd& input, double hz, double gate, double vel) noexcept {
    const auto n = input.hop_;
    if (hz * n < input.rate_ || hz * n > 3 * input.rate_) return 0.0;
    double sum = 0.0, low = 100.0, high = -100.0;
    for (unsigned k = 3; k <= 6; ++k) {
        const auto line = localSlope(input, input.end_, hz * k, 2 * n);
        if (line.level < 2 * gate || line.spread > 1.20 || line.offset * vel <= 0 ||
            std::abs(line.offset) > 3.0 || std::abs(line.offset) < 0.5) return 0.0;
        low = std::min(low, line.offset);
        high = std::max(high, line.offset);
        sum += line.offset;
    }
    if (high - low >= 0.65) return 0.0;
    // A partial can cross a beat minimum and briefly line up with the
    // others. Confirm its phase on the preceding hop at the same guide.
    for (unsigned k = 3; k <= 6; ++k) {
        const auto prior = localSlope(input, input.end_ - n, hz * k, 2 * n);
        if (prior.level < gate || prior.spread > 1.20 || prior.offset * vel <= 0.0)
            return 0.0;
    }
    return 0.20 * sum;
}

// In the low register the onset detector can remain active for several
// cycles of a continuous tone. A clipped observation may then trail the
// whole series. Check four well-separated orders on a longer window before
// using the live candidate. Do not release the attack limiter in the tracker.
static double sustainedBass(const FrontEnd& input, double carrier, double gate, double lag) noexcept {
    const auto n = input.hop_;
    if (carrier * n < input.rate_ || carrier * n >= 2 * input.rate_ ||
        std::abs(lag) < 1.5 || std::abs(lag) > 7.0) return 0.0;
    double low = 100.0, high = -100.0;
    for (unsigned order = 5; order <= 8; ++order) {
        const auto line = localSlope(input, input.end_, order * carrier, 3 * n);
        if (line.level < 5 * gate || line.spread > 3.0 ||
            line.offset * lag <= 0.0 || std::abs(line.offset) < 1.5 ||
            std::abs(line.offset - lag) > 3.5) return 0.0;
        low = std::min(low, line.offset);
        high = std::max(high, line.offset);
    }
    if (high - low > 0.55) return 0.0;
    return 0.90 * lag;
}

// Display only. Never add to a correction already applied on this hop.
void MonoEngine::reconcileRoot(Pitch& pitch, const HopEvidence& hop) noexcept {
    const auto n = input_.hop_;
    const auto end = input_.end_;
    const double hz = pitch.hz;
    const double lag = cents(hop.turnCandidateHz, hz);
    const double gate = hop.baseGate;
    if (noteTrackHops_ < 15 || end < 9 * n || 9 * n > ringSize ||
        2 * hz >= input_.rate_ * 0.4) return;
    const auto publish = [&](double correction, RootFit fit) {
        const double next = hz * std::exp2(correction / 1200.0);
        if (std::abs(cents(next, pitch.targetHz)) > chromaticMarginCents ||
            !insideChromaticRange(next, ctx_.config_.referenceHz)) return;
        rootRun_ = {end, pitch.targetHz, lag, fit};
        pitch = tracked(next, pitch.targetHz);
    };
    const auto continuing = [&](const RootRun& run) {
        return run.end + n == end && run.target == pitch.targetHz && run.gap * lag > 0;
    };

    // The carrier may coast through a resolved fundamental toward an
    // inharmonic second order. Start close to the crossing and give the
    // spectrum full weight only after consecutive, same-direction fits.
    const bool extending = continuing(rootRun_);
    if (hz * n < 3 * input_.rate_ || lockIn_.trackConfidence(0) <= 0.7 ||
        (!extending && (std::abs(lag) >= 2.0 || monoKalman_.vel * lag >= 0 ||
                        std::abs(monoKalman_.vel) <= 5.0))) return;
    const bool separated = extending &&
                           (std::abs(rootRun_.gap) >= 5.0 || rootRun_.fit == RootFit::dominant) &&
                           std::abs(lag - rootRun_.gap) < 3.0;
    if (std::abs(lag) >= 8.0 && !separated) return;
    const auto root = localSlope(input_, end, hz, 3 * n);
    const double phase = cents(lockIn_.trackHz(0), hz);
    if (root.level <= 10 * gate || root.spread >= 0.6 || root.offset * lag <= 0 ||
        std::abs(root.offset - lag) >= 0.7 ||
        (!separated && std::abs(phase - root.offset) >= 0.7)) return;
    const auto upper = localSlope(input_, end, 2 * hz, 3 * n);
    if (upper.level * 2 >= root.level) return;
    const bool split = upper.level > gate && upper.spread < 1 &&
                       upper.offset * root.offset < 0 && std::abs(upper.offset) > 1 &&
                       std::abs(root.offset - upper.offset) > 2.5;
    if (!split && !separated) return;
    const auto a = localSlope(input_, end, hz, 2 * n);
    const auto b = localSlope(input_, end, 2 * hz, 2 * n);
    if (a.level <= 10 * gate || a.level <= 2 * b.level || a.spread >= 1.25 ||
        std::abs(a.offset - root.offset) >= 0.85) return;
    const bool confirmed = split && b.level > gate && b.spread < 1 &&
                           std::abs(a.offset - b.offset) > 2.5 &&
                           std::abs(b.offset - upper.offset) < 1;

    // Use the same upper-order confidence on both sides of the gap
    // boundary. Otherwise a nearly equal competitor makes a small
    // oscillation of the measured gap toggle the entire correction.
    const double ratio = std::max(upper.level / root.level, b.level / a.level);
    const double dominance = std::min(1.0, (0.5 - ratio) / 0.2);

    // Once the carrier has separated, the quieter order may fade or
    // pass the carrier. Re-estimate the dominant root on this hop only.
    // Its two slopes, phase and spectrum must still independently agree.
    if (!confirmed || std::abs(lag) >= 8.0 || std::abs(phase - root.offset) >= 0.7) {
        if (!separated || std::abs(root.offset - lag) >= 0.35) return;
        // The short fit is centred three hops in the past. During a
        // coherent bend, the phase reading may be ahead of the longer
        // fit. Bound it by the trend shared by both partials. Never
        // publish an extrapolation.
        const double projected = a.offset + 3 * a.change;
        const double rootMove = a.offset - root.offset;
        const double upperMove = b.offset - upper.offset;
        const bool bend = b.level > gate && upper.level > gate &&
                          rootMove * a.change > 0 && upperMove * b.change > 0 &&
                          std::abs(rootMove - upperMove) < 0.12 &&
                          a.change * b.change > 0 &&
                          std::min(a.spread, b.spread) > 0.25 &&
                          std::abs(a.change - b.change) < 0.15 &&
                          phase > std::min(root.offset, projected) - 0.35 &&
                          phase < std::max(root.offset, projected) + 0.35;
        if (std::abs(phase - root.offset) >= 0.35 && !bend) return;
        // Reduce trust as the upper order approaches the dominance veto
        // or a fresh bend spreads the two short slopes. Use no past pitch.
        const double consistency = bend ? 0.5 : std::min({1.0,
            (1.25 - a.spread) / 0.6, (0.6 - root.spread) / 0.3,
            (0.85 - std::abs(a.offset - root.offset)) / 0.35});
        const double trust = std::min(dominance, consistency);
        const double measured = std::clamp(lag, std::min(phase, root.offset), std::max(phase, root.offset));
        publish(trust * measured, RootFit::dominant);
        return;
    }

    // Compare the second partial against the same order eight hops
    // earlier. Its six-hop fit must be wholly inside the input ring.
    auto fit = extending && rootRun_.fit != RootFit::dominant ? rootRun_.fit : RootFit::split;
    if (!extending && std::abs(lag) < 0.5 && std::abs(root.offset) < 0.65 &&
        end >= 14 * n && 14 * n <= ringSize) {
        const auto past = localSlope(input_, end - 8 * n, 2 * hz, 2 * n);
        if (past.level > gate && past.spread < 1 && (upper.offset - past.offset) * lag <= 0)
            fit = std::abs(upper.offset - past.offset) >= 1.0 ? RootFit::reversal : RootFit::quiet;
    }
    double correction = (extending ? 1.0 : 0.5) * lag;
    if (fit != RootFit::split) {
        // Preserve the original entry gate, including both pitch margins.
        // Opposing travel weakens the case for an immediate correction.
        // A larger reversal can re-establish the display sooner.
        const double original = hz * std::exp2(correction / 1200.0);
        if (std::abs(cents(original, pitch.targetHz)) > chromaticMarginCents ||
            !insideChromaticRange(original, ctx_.config_.referenceHz)) return;
        if (original == hz) {
            publish(correction, RootFit::split);
            return;
        }
        const double onset = fit == RootFit::reversal ? 0.5 : 0.6;
        correction *= std::clamp((std::abs(correction) - onset) / 0.4, 0.0, 1.0);
    }
    // Leave small turns alone. Reach the full dominance check by
    // the first gap that can arm a separated continuation.
    if (std::abs(lag) >= 5.0)
        correction *= dominance;
    else if (std::abs(lag) > 3.0)
        correction *= 1.0 - (1.0 - dominance) * (std::abs(lag) - 3.0) * 0.5;
    publish(correction, fit);
}

void MonoEngine::refineTurn(Pitch& pitch, const HopEvidence& hop) noexcept {
    const auto n = input_.hop_;
    const auto end = input_.end_;
    const bool continuing = turn_.end + n == end && turn_.target == pitch.targetHz;
    const double guide = hop.turnCandidateHz;
    const double lag = cents(guide, pitch.hz);
    if (noteTrackHops_ < 4 || semitoneOverlapHops_ || hop.semitoneSwitchOnset ||
        hop.inAttackBlank || hop.confirmedTrebleRestrike ||
        postDipHz_ > 0.0 ||
        end < 16 * n || 16 * n > ringSize ||
        guide > input_.rate_ * 0.39)
        return;

    const bool bass = guide * n < 3.0 * input_.rate_;
    const bool recentStack = stackRun_.end + n == end && stackRun_.target == pitch.targetHz;
    if ((noteTrackHops_ <= 8 || recentStack) && !continuing && motionOutputHz_ <= 0 &&
        hop.turnSupported && !hop.hardPluckOnset && pitch.hz * n >= 5 * input_.rate_) {
        double offset = recoveredStack(input_, lockIn_, pitch.hz, hop.baseGate, lag, recentStack);
        if (offset == 0.0 && recentStack)
            offset = trailingStack(input_, lockIn_, pitch.hz, hop.baseGate);
        if (offset != 0.0) {
            const double amount = std::clamp(offset, -4.0, 4.0);
            const double hz = pitch.hz * std::exp2(amount / 1200.0);
            if (std::abs(cents(hz, pitch.targetHz)) <= chromaticMarginCents &&
                insideChromaticRange(hz, ctx_.config_.referenceHz)) {
                stackRun_ = {end, pitch.targetHz};
                pitch = tracked(hz, pitch.targetHz);
                return;
            }
        }
    }
    // Partial conflicts and small reversals can affect the published
    // reading without changing filter history. Keep the default below a cent.
    const auto apply = [&](double adjustment, double limit = 0.9) {
        if (adjustment == 0.0) return false;
        const double hz = pitch.hz * std::exp2(std::clamp(adjustment, -limit, limit) / 1200.0);
        if (std::abs(cents(hz, pitch.targetHz)) > chromaticMarginCents ||
            !insideChromaticRange(hz, ctx_.config_.referenceHz)) return false;
        pitch = tracked(hz, pitch.targetHz);
        return true;
    };
    if (!bass && !continuing && hop.turnSupported && !hop.hardPluckOnset &&
        motionOutputHz_ <= 0.0 && noteTrackHops_ >= 20 && !partialMotionBlocked_ &&
        hop.onsetActive && lockIn_.trackConfidence(0) > 0.65) {
        // Ramp in on consecutive independent confirmations. On release
        // discount the distance the original carrier has already covered.
        const bool recent = clampRun_.end + n == end && clampRun_.target == pitch.targetHz &&
                            clampRun_.offset * lag > 0.0;
        const double carrier = pitch.hz;
        if (repluckClampHops_ && std::abs(monoKalman_.vel) < 6.0 && lag * monoKalman_.vel < 0.0) {
            const double lead = clampedStack(input_, carrier, lag, hop.baseGate, false);
            const double limit = recent ? std::min(11.0, std::abs(clampRun_.offset) + 5.5) : 5.5;
            if (apply(lead, limit)) {
                clampRun_ = {end, pitch.targetHz, cents(pitch.hz, carrier), carrier, 0};
                return;
            }
        } else if (recent && !repluckClampHops_ && lag * monoKalman_.vel > 0.0) {
            const double caught = cents(carrier, clampRun_.carrier) * std::copysign(1.0, lag);
            if (caught > 0.0 && caught < std::abs(clampRun_.offset) &&
                apply(clampedStack(input_, carrier, lag, hop.baseGate, true),
                      std::abs(clampRun_.offset) - caught)) return;
        }
    }
    if (!bass && !continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
        !hop.onsetActive && !hop.hardPluckOnset && !partialMotionBlocked_ &&
        noteTrackHops_ <= 10 && !repluckClampHops_ && std::abs(monoKalman_.vel) < 8.0 &&
        apply(upperReacquisition(input_, pitch.hz, hop.baseGate, lag), 1.8)) return;
    if (noteTrackHops_ < 6) return;
    if (bass) {
        const double before = pitch.hz;
        if (hop.turnSupported && hop.onsetActive && repluckClampHops_ &&
            !continuing && motionOutputHz_ <= 0.0 && noteTrackHops_ >= 20 &&
            !partialMotionBlocked_ && lag * monoKalman_.vel > 0.0 && std::abs(monoKalman_.vel) > 3.0 &&
            apply(sustainedBass(input_, before, hop.baseGate, lag), 4.5)) return;
        if (hop.turnSupported && !hop.onsetActive && !hop.hardPluckOnset && !repluckClampHops_ &&
            !continuing && motionOutputHz_ <= 0.0 && noteTrackHops_ >= 8 &&
            !partialMotionBlocked_ && std::abs(lag) < 1.0 && lag * monoKalman_.vel < 0.0 &&
            std::abs(monoKalman_.vel) > 1.5 && std::abs(monoKalman_.vel) < 15.0 &&
            fletcher_.stretchAtOrder(5) < 1.0 &&
            apply(bassReversal(input_, before, hop.baseGate, monoKalman_.vel), 1.4)) return;
        balanceBass(pitch, hop, lag);
        if (pitch.hz == before && motionOutputHz_ <= 0.0 && !continuing)
            apply(bassDrift(lockIn_, hop, noteTrackHops_, before, lag, monoKalman_.vel,
                            fletcher_.alphaB));
        // A weak fundamental can cross a beat trough while its upper
        // partials remain clear. Accept only a small measured residual
        // when two observation lengths confirm the direction of travel.
        const double vel = monoKalman_.vel;
        if (pitch.hz == before && pitch.targetHz * n < 3.0 * input_.rate_ &&
            !continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
            hop.onsetActive && !hop.hardPluckOnset && !repluckClampHops_ &&
            noteTrackHops_ >= 16 && std::abs(vel) > 8.0 && std::abs(vel) < 30.0 &&
            std::abs(lag) < 2.0) {
            const auto root = localSlope(input_, end, before, 3 * n);
            double sum = 0.0;
            unsigned agreeing = 0;
            for (int k = 2; k <= 4; ++k) {
                const auto line = localSlope(input_, end, k * before, 3 * n);
                const double stretch = fletcher_.stretchAtOrder(k - 1);
                const double delta = line.offset - stretch;
                if (line.level < 3 * hop.baseGate || line.spread > 1.0 ||
                    (k == 2 && line.level < 5 * root.level) ||
                    delta * vel <= 0.0 || std::abs(delta) > 2.0) return;
                const auto recent = localSlope(input_, end, k * before, 2 * n);
                if (recent.level > 3 * hop.baseGate && recent.spread < 2.0 &&
                    (recent.offset - stretch) * vel > 0.0) ++agreeing;
                sum += delta;
            }
            if (agreeing >= 2) apply(sum / 12.0, 0.25);
        }
        return;
    }
    const double gate = hop.baseGate;
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
        !partialMotionBlocked_ && noteTrackHops_ >= 12) {
        const double carrier = pitch.hz;
        const bool adjacent = reversalRun_.end + n == end && reversalRun_.target == pitch.targetHz;
        const double prior = adjacent ? reversalRun_.offset : 0.0;
        const double fresh = repluckClampHops_ && lag * monoKalman_.vel < 0.0 ?
            renewedMotion(input_, carrier, lag, gate) : 0.0;

        // A sustained plateau can already explain the displacement. Compare
        // it to the reversal on the original carrier before committing either.
        if ((fresh != 0.0 || adjacent) && !hop.hardPluckOnset &&
            std::abs(lag) >= 3.0 && std::abs(lag) <= 38.0) {
            const auto plateau = measurePlateau(pitch, guide, gate);
            if (plateau.hz > 0.0) {
                acceptPlateau(pitch, plateau);
                return;
            }
        }

        // With a reliable fundamental, defer to the carrier and cycle
        // trackers. Parallel slopes near a vibrato extremum can otherwise
        // trigger a second correction on top of a valid phase track.
        const bool start = fresh != 0.0 && lockIn_.trackConfidence(0) < 0.5;
        double step = 0.0;
        if (start) {
            const double previous = fresh * prior > 0.0 ? std::abs(prior) : 0.0;
            const double limit = std::min(3.35, std::abs(fresh));
            step = std::copysign(std::min(previous + 2.25, limit), fresh);
        } else if (adjacent && prior * lag > 0.0 && reversalRun_.age < 4 &&
                   fresh * prior >= 0.0) {
            // The carrier has already covered part of the lead. On the
            // first weak reading, keep only the part still supported by
            // the root and two independent upper orders.
            const double caught = cents(carrier, reversalRun_.carrier) * std::copysign(1.0, prior);
            double release = 0.85;
            if (reversalRun_.age == 0 && std::abs(lag) >= std::abs(prior)) {
                unsigned votes = 0;
                for (unsigned k = 1; k <= 3; ++k) {
                    const auto fit = localSlope(input_, end, k * carrier);
                    if (fit.level > 4 * gate && fit.spread < 2.0 &&
                        fit.offset * prior > 0 && std::abs(fit.offset - lag) < 5.0)
                        ++votes;
                }
                if (votes == 3) release = 0.0;
            }
            const double remaining = std::abs(prior) - std::max(release, caught);
            if (remaining > 0.0) step = std::copysign(std::min(std::abs(lag), remaining), prior);
        }
        if (apply(step, 3.35)) {
            reversalRun_ = {end, pitch.targetHz, step, carrier, start ? 0u : reversalRun_.age + 1};
            return;
        }
        reversalRun_ = {};
    }
    if (!hop.hardPluckOnset && noteTrackHops_ >= 24 && std::abs(lag) <= 35.0 &&
        followCycle(pitch, guide, gate, continuing)) return;
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported && !hop.hardPluckOnset &&
        noteTrackHops_ >= 12 && guide * n >= 5.0 * input_.rate_ &&
        followCarrier(pitch, guide, lag, gate)) return;
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported && !hop.hardPluckOnset &&
        noteTrackHops_ >= 15 && repluckClampHops_ && lag * monoKalman_.vel < 0.0 &&
        std::abs(monoKalman_.vel) > 10.0 && lockIn_.trackConfidence(0) < 0.5 &&
        3.0 * pitch.hz < input_.rate_ * 0.40 &&
        apply(measuredReversal(input_, pitch.hz, gate, lag))) return;
    // Intervening in nearly stationary beating can add a step of
    // its own. Only check a clear filter drift away from the guide.
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
        noteTrackHops_ >= 12 && guide * n >= 5.0 * input_.rate_ &&
        lag * monoKalman_.vel < 0.0 && std::abs(monoKalman_.vel) > 10.0 &&
        std::abs(monoKalman_.vel) < 50.0 &&
        apply(splitDrift(input_, lockIn_, pitch.hz, gate, lag))) return;
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
        !hop.hardPluckOnset && noteTrackHops_ >= 20 && std::abs(monoKalman_.vel) > 5.0) {
        if (repluckClampHops_ && std::abs(lag) <= 1.0 && std::abs(monoKalman_.vel) > 12.0) {
            const double offset = stackBrake(input_, lockIn_, pitch.hz, gate, monoKalman_.vel,
                                             fletcher_.alphaB);
            const double hz = pitch.hz * std::exp2(offset / 1200.0);
            if (offset != 0.0 && std::abs(cents(hz, pitch.targetHz)) <= chromaticMarginCents &&
                insideChromaticRange(hz, ctx_.config_.referenceHz)) {
                pitch = tracked(hz, pitch.targetHz);
                return;
            }
        }
        if (!repluckClampHops_ && guide * n >= 5.0 * input_.rate_) {
            const double offset = sparseMotion(input_, lockIn_, pitch.hz, gate, lag, monoKalman_.vel);
            if (apply(offset)) {
                if (!hop.onsetActive)
                    sparseRun_ = {end, pitch.targetHz, std::clamp(offset, -0.9, 0.9), 0};
                return;
            }
        }
    }
    if (!continuing && motionOutputHz_ <= 0.0 && hop.turnSupported &&
        !repluckClampHops_ && !hop.hardPluckOnset && !hop.onsetActive && noteTrackHops_ >= 20 &&
        guide * n >= 5.0 * input_.rate_ && std::abs(monoKalman_.vel) > 3.0) {
        const bool recent = sparseRun_.end + n == end && sparseRun_.target == pitch.targetHz;
        const double offset = sparseResidual(input_, lockIn_, pitch.hz, gate, lag, monoKalman_.vel,
                                             recent ? sparseRun_.offset : 0.0, sparseRun_.age);
        if (apply(offset, 4.0)) {
            if (recent && sparseRun_.age < 2 && std::abs(offset) >= std::abs(sparseRun_.offset) * 0.75)
                sparseRun_ = {end, pitch.targetHz, offset, sparseRun_.age + 1};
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
    followPlateau(pitch, guide, gate);
}

// Check the complete trajectory before committing either estimate.
// A rejected fit must leave both the output and its history untouched.
bool MonoEngine::followPlateau(Pitch& pitch, double guide, double gate) noexcept {
    const auto plateau = measurePlateau(pitch, guide, gate);
    if (plateau.hz <= 0.0) return false;
    acceptPlateau(pitch, plateau);
    return true;
}

void MonoEngine::acceptPlateau(Pitch& pitch, const TurnObservation& plateau) noexcept {
    pitch = tracked(plateau.hz, pitch.targetHz);
    turn_ = plateau;
    reversalRun_ = {};
}

MonoEngine::TurnObservation MonoEngine::measurePlateau(
        const Pitch& pitch, double guide, double gate) const noexcept {
    const auto n = input_.hop_;
    const auto end = input_.end_;
    const double lag = cents(guide, pitch.hz);
    const auto now = localSlope(input_, end, guide);
    if (now.level < 2.0 * gate || now.spread > 1.25 || std::abs(now.offset) > 2.5) return {};
    const auto recent = localSlope(input_, end - n, guide);
    if (recent.level < gate || recent.spread > 1.6 ||
        std::abs(now.offset - recent.offset) > 1.4) return {};
    const double plateau = 0.5 * (now.offset + recent.offset);
    const double correction = lag + plateau;
    if (correction * lag <= 0.0 || std::abs(correction) < 4.0 ||
        std::abs(correction) > 36.0) return {};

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
        weakest < 0.46 * strongest) return {};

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
        now.level * now.level * n < 0.008 * high) return {};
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
    if (disagree > agree || (!agree && !single)) return {};
    // An isolated line with rising amplitude can be the crest of a
    // vibrato cycle. Require stable power without harmonic confirmation.
    if (!agree && (weakest < 0.60 * strongest || now.level > 1.12 * recent.level)) return {};
    if (steps < 4 && (std::abs(correction) < 5.0 || travel < 16.0 ||
                      (agree < 2 && !(single && now.spread < 0.35)))) return {};
    const double corrected = guide * std::exp2(plateau / 1200.0);
    if (std::abs(cents(corrected, pitch.targetHz)) <= 50.0 &&
        insideChromaticRange(corrected, ctx_.config_.referenceHz)) {
        return {end, corrected, pitch.targetHz, now.level};
    }
    return {};
}

}  // namespace model110::detail
