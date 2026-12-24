#include "mono/mono_engine.hpp"
#include "mono/settling.hpp"

namespace model110::detail {

namespace {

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

// Measure motion of the two harmonic groups about separate centers.
// Agreement on relative motion matters more than the louder group's Hz.
double MonoEngine::followSplit(const PartialTrack& prior, double gate, double& separation, std::uint8_t& leadHops) noexcept {
    const double base = prior.carrier;
    const double anchor = cents(prior.hz, base);
    const auto n = input_.hop_;
    if (base * n < 4 * input_.rate_ || 8 * base >= input_.rate_ * 0.4 ||
        input_.end_ < 6 * n || 6 * n > ringSize) return 0.0;
    double lower = 0.0, upper = 0.0;
    std::array<PartialMotion::Group, 3> high{};
    int lowCount = 0, highCount = 0;
    // Width 2n gives a three-hop center delay. When all upper
    // orders resolve, use their within-order slopes to reduce that lag.
    double nearest = 0.0, velocity = 0.0;
    std::array<double, 3> centers{}, changes{};
    unsigned resolved = 0;
    for (unsigned k : {1u, 2u, 3u, 6u, 7u, 8u}) {
        const bool low = k <= 3;
        const auto q = localSlope(input_, input_.end_, k * base, low ? n : 2 * n);
        const double d = q.offset - fletcher_.stretchAtOrder(k - 1) - anchor;
        if (!low && q.level > 2 * gate && q.spread < 3.0 && std::abs(d) < 5.0) {
            centers[resolved] = d;
            changes[resolved++] = q.change;
            nearest += d / 3.0;
            velocity += q.change / 3.0;
        }
        if (low && q.level > 5 * gate && q.spread < 2.5 && std::abs(d) < 8.0) {
            lower += d;
            ++lowCount;
        } else if (!low && q.level > 2 * gate && q.spread < 4.0 &&
                   std::abs(d) < 18.0 && (separation == 0.0 || std::abs(d - separation) < 6.0)) {
            high[k - 6] = {d, q.level};
            upper += d;
            ++highCount;
        }
    }
    if (resolved == 3 && separation != 0.0) {
        const auto [lo, hi] = std::minmax_element(centers.begin(), centers.end());
        const auto [slow, fast] = std::minmax_element(changes.begin(), changes.end());
        // A moving carrier tolerates more slope scatter only if all
        // three orders still agree on its center and direction.
        const bool continuing = anchor * velocity > 0.4 && *slow * *fast > 0.0 &&
                                *hi - *lo < 0.15 && *fast - *slow < std::abs(velocity);
        if (*hi - *lo < 0.35 && (*fast - *slow < 0.32 || continuing) &&
            std::abs(velocity) > 0.24 && velocity * (nearest + 0.5 * velocity) > 0.0) {
            leadHops = 8;
            // Shorten the prediction as the published lead grows relative
            // to the measured displacement per hop.
            const double lead = std::clamp(2.0 - 0.4 * anchor / velocity, 0.60, 1.75);
            const double step = std::clamp(nearest + lead * velocity, -2.0, 2.0);
            return prior.hz * std::exp2(step / 1200.0);
        }
        // Avoid an abrupt handoff when motion subsides but the upper
        // orders still resolve a common center close to the last output.
        if (prior.leadHops && std::abs(anchor) > 0.50 && *hi - *lo < 0.25 &&
            std::abs(nearest) < 2.0 && std::abs(velocity) < 1.6) {
            const double delta = nearest + velocity;
            return prior.hz * std::exp2(std::clamp(0.18 * delta, -0.5, 0.5) / 1200.0);
        }
    }
    if (highCount < 2) return 0.0;
    upper /= highCount;
    if (separation == 0.0) {
        if (std::abs(upper) < 4.0 || !lowCount) return 0.0;
        separation = upper;
    }
    const double top = upper - separation;
    if (!lowCount && (highCount != 3 || std::abs(top) > 4.0)) return 0.0;
    const double bottom = lowCount ? lower / lowCount : top;
    const bool agreeing = lowCount && bottom * top > 0.0 && std::abs(top - bottom) < 4.0;
    const double move = agreeing && std::abs(bottom) > 2.5 ?
        0.25 * (bottom + top) : 0.08 * bottom;
    const double step = partialMotion_.follow(input_.end_, n, prior.hz, move, high, anchor);
    return prior.hz * std::exp2(std::clamp(step, -0.95, 0.95) / 1200.0);
}

// Resolve conflicting measurements without changing the Kalman history
// used to acquire notes or drive the optical strobe.
void MonoEngine::estimatePartialPitch(double prelimTarget, double baseGate, double innovation,
                                      double median, double lockCents, bool hasValidLock,
                                      bool phaseAgrees, bool onsetActive, double spectralRms) noexcept {
    const auto previous = partialEstimate_;
    partialEstimate_ = {};
    const auto n = input_.hop_;
    const double base = prelimTarget * std::exp2(monoKalman_.x / 1200.0);
    const bool adjacent = previous.end + n == input_.end_ && previous.target == prelimTarget;
    const auto line = [&](unsigned order, unsigned width) {
        auto s = localSlope(input_, input_.end_, order * base, width * n);
        s.offset -= fletcher_.stretchAtOrder(order - 1);
        return s;
    };
    const auto consider = [&](double delta, bool split) {
        partialEstimate_ = {input_.end_, prelimTarget, base * std::exp2(delta / 1200.0), split};
    };
    // Two simultaneously sounding pitch clusters. Admit a competing
    // estimate only on a broken low line and two surviving low orders.
    const bool extending = adjacent && previous.split;
    if ((extending || (onsetActive && hasValidLock && !phaseAgrees)) &&
        base * n >= 4 * input_.rate_ &&
        8 * base < input_.rate_ * 0.4 && std::abs(innovation) < 14.0) {
        const double anchor = extending ? cents(previous.hz, base) : 0.0;
        const auto a = line(1, 1), b = line(2, 1), c = line(3, 1);
        if (extending || (std::max(a.spread, b.spread) > 10.0 && std::abs(innovation) > 1.0)) {
            double lo = 99.0, hi = -99.0;
            bool stable = true;
            for (unsigned k = 6; k <= 8; ++k) {
                const auto s = line(k, 2);
                if (s.level < 2.0 * baseGate || s.spread > 4.0) {
                    stable = false;
                    break;
                }
                lo = std::min(lo, s.offset);
                hi = std::max(hi, s.offset);
            }
            const double upper = 0.5 * (lo + hi);
            const double split = upper - anchor;
            if (stable && hi - lo < 4.0 && std::abs(split) > 4.0 && std::abs(split) < 16.0 &&
                (extending || split * innovation > 0)) {
                unsigned count = 0;
                double delta = 0.0;
                for (const auto& s : {a, b, c}) {
                    if (s.level > 5 * baseGate && s.spread < 2.5 &&
                        std::abs(s.offset - anchor) < 3.0 && std::abs(s.offset - upper) > 5.0) {
                        ++count;
                        delta += s.offset - anchor;
                    }
                }
                if (count >= (extending ? 1u : 2u))
                    consider(anchor + 0.08 * delta / count + 0.01 * (innovation - anchor), true);
            }
        }
    }
    // With fewer than two cycles per hop the low line may destabilize
    // while the upper partials still agree with the phase tracker.
    if (noteTrackHops_ >= 20 && base * n >= input_.rate_ && base * n < 2.0 * input_.rate_ &&
        spectralRms < 2.2 * baseGate && hasValidLock &&
        !phaseAgrees && std::abs(median - lockCents) > 8.0 &&
        std::abs(lockCents - monoKalman_.x) < 4.0 &&
        (lockCents - monoKalman_.x) * innovation > 0.0 &&
        std::abs(lockCents - monoKalman_.x) < std::abs(innovation) &&
        line(1, 2).spread > 8.0 && line(1, 3).spread > 8.0) {
        int count = 0;
        for (unsigned k = 4; k <= 8; ++k) {
            const auto s = line(k, 3);
            if (s.level > 0.10 * baseGate && s.spread < 3.0 &&
                std::abs(monoKalman_.x + s.offset - lockCents) < 3.0) ++count;
        }
        if (count >= 4) consider(0.55 * (lockCents - monoKalman_.x), false);
    }
}

// Validate relative motion within a partial. Absolute offsets from
// higher orders alone can include string stretch, so limit the result
// and never feed this observation back into the tracking loop.
static double recoverMasked(const FrontEnd& in, double hz, double gate, double median,
                            double raw, bool moving, double advance) noexcept {
    const auto n = in.hop_;
    if (hz * n < 3 * in.rate_ || 3 * hz >= 0.4 * in.rate_) return 0.0;
    if (moving) {
        if (std::abs(advance) >= 0.4 || std::abs(median) < 0.20 || std::abs(median) >= 1.5) return 0.0;
        double total = 0.0;
        int votes = 0;
        for (unsigned k = 1; k <= 5 && k * hz < 0.4 * in.rate_; ++k) {
            const auto a = localSlope(in, in.end_, k * hz);
            const auto b = localSlope(in, in.end_ - 2 * n, k * hz);
            if (a.level < 3 * gate || b.level < 3 * gate || a.spread > 2 || b.spread > 2 ||
                a.level < 0.6 * b.level || b.level < 0.6 * a.level ||
                std::abs(a.offset) > 5.0 || std::abs(a.offset) < 0.55 ||
                (a.offset - b.offset) * std::copysign(1.0, a.offset) < 0.75) continue;
            if (votes && a.offset * total < 0) return 0.0;
            total += a.offset;
            ++votes;
        }
        if (votes >= 3 && total * median < 0.0 && std::abs(total) <= 3.0 * votes)
            return std::clamp(0.50 * total / votes, -1.0, 1.0);
    } else if (std::abs(advance) < 0.04 && std::abs(median) > 0.12 &&
               std::abs(median) < 1.0 && raw * median > 0.0) {
        // In a fading tail a small spectral correction is safe only
        // when the root is still resolved on the same side.
        const auto root = localSlope(in, in.end_, hz, 2 * n);
        if (root.level > 6 * gate && root.spread < 1.25 &&
            root.offset * median > 0.0 && std::abs(root.offset) < 3.0) {
            // A stationary beat can put both readings on one side for a
            // single hop. Check the preceding window on the same root.
            const auto previous = localSlope(in, in.end_ - n, hz, 2 * n);
            if (previous.level > 6 * gate && previous.spread < 1.25 &&
                previous.offset * median > 0.0 && std::abs(previous.offset) < 3.0 &&
                root.level < previous.level && root.level > 0.65 * previous.level)
                return 0.28 * median;
        }
    }
    return 0.0;
}

// A dispersive low string may lose its lowest orders during decay.
// The third through fifth lines must agree with the phase estimate
// on two time scales after removing the measured stretch. Never alter
// the shared filter or the independent optical phase accumulators.
static bool upperLock(const FrontEnd& in, const FletcherStiffStringModel& model,
                      double hz, double gate) noexcept {
    const auto n = in.hop_;
    if (hz * n < in.rate_ || hz * n > 3 * in.rate_ || model.stretchAtOrder(5) < 2.0)
        return false;
    const auto low = localSlope(in, in.end_, hz, 3 * n);
    // An unresolved root can produce an arbitrary slope at a null.
    // Require a measurable conflict and at least two close matches
    // after compensating for the stretch of each individual order.
    if (low.level < gate || low.spread > 5.0 || std::abs(low.offset) < 4.0 ||
        std::abs(low.offset) > 20.0) return false;
    unsigned confirming = 0;
    for (unsigned k = 3; k <= 5; ++k) {
        const auto a = localSlope(in, in.end_, hz * k, 3 * n);
        const auto b = localSlope(in, in.end_, hz * k, 2 * n);
        const double offset = a.offset - model.stretchAtOrder(k - 1);
        if (a.level < std::max(2 * low.level, 3 * gate) || b.level < 3 * gate ||
            a.spread > 1.0 || b.spread > 1.6 || std::abs(a.offset - b.offset) > 1.2 ||
            std::abs(offset) > 3.0) return false;
        if (std::abs(offset) <= 1.0) ++confirming;
    }
    return confirming >= 2;
}

// A second partial crossing a local minimum can move independently
// of a strong root and its upper partials. Accept a small correction
// only when the unclipped spectrum confirms that group on both spans.
static double clampedResidual(const FrontEnd& in, const FletcherStiffStringModel& model,
                              double hz, double gate, double lag) noexcept {
    const auto n = in.hop_;
    if (hz * n < 2 * in.rate_ || hz * n > 4 * in.rate_ || model.stretchAtOrder(5) < 1.0 ||
        std::abs(lag) < 0.5 || std::abs(lag) > 2.4) return 0.0;
    const auto second = localSlope(in, in.end_, 2 * hz, 2 * n);
    if (second.offset * lag >= 0.0 || second.level < 5 * gate || second.spread <= 0.8)
        return 0.0;
    for (unsigned k : {1u, 3u, 4u}) {
        const auto line = localSlope(in, in.end_, k * hz, 2 * n);
        const auto before = localSlope(in, in.end_ - n, k * hz, 2 * n);
        const double a = line.offset - model.stretchAtOrder(k - 1);
        const double b = before.offset - model.stretchAtOrder(k - 1);
        if (line.level < 10 * gate || before.level < 10 * gate ||
            line.spread > 1.25 || before.spread > 2.0 ||
            a * lag <= 0 || b * lag <= 0 || std::abs(a - lag) > 3.0 ||
            std::abs(a - b) > 1.7 || line.level < 0.6 * before.level) return 0.0;
    }
    // A line just starting to separate can expose a smaller residual.
    // Limit the early blend to the onset of disagreement, before the
    // second order has already slipped far from the other lines.
    if (std::abs(lag) < 0.85) {
        if (std::abs(second.offset) > 2.0 || second.spread > 1.5) return 0.0;
        return 0.65 * lag;
    }
    return 0.9 * lag;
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
    // The display may retire an old offset across a null. Never infer
    // movement from the null, or compete with confirmed peg tracking.
    partialMotionBlocked_ = commonNull || pegActiveOrCatchingUp || landing != 0.0 ||
                            semitoneOverlapHops_ != 0 || !sameNoteTrack;
    if (isMic && sameNoteTrack && !commonNull && !cleanTreble &&
        semitoneOverlapHops_ == 0 && noteTrackHops_ >= 11 &&
        ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        input_.end_ >= 9 * input_.hop_ && 9 * input_.hop_ <= ringSize &&
        !pegActiveOrCatchingUp && landing == 0.0 && spectralRms > 1.1 * baseGate &&
        cand.clarity >= 0.82 && cand.snrProm >= 0.55) {
        estimatePartialPitch(prelimTarget, baseGate, fusedCents - monoKalman_.x, medCents,
                             lockCents, hasValidLock, phaseAgrees, onsetActive, spectralRms);
    } else {
        partialEstimate_ = {};
    }
    // If the phase consensus dissolves, a lagging median can briefly
    // reverse the measurement. Check the same partials before accepting
    // that reversal. Only the parallel estimate sees this observation.
    auto& history = partialMotion_.previous;
    auto& residual = partialMotion_.residual;
    const auto carry = residual;
    residual = {};
    const auto previous = history;
    history = {};
    const auto n = input_.hop_;
    const bool available = isMic && !partialMotionBlocked_ && hasValidLock && !onsetActive && !cleanTreble &&
        ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        !repluckClampHops_ && noteTrackHops_ > 12 && spectralRms > 2 * baseGate;
    if (available) {
        if (phaseAgrees && phase.crests >= 3) {
            history = {input_.end_, prelimTarget, lockCents, monoKalman_.x};
        } else if (!phaseAgrees && previous.target == prelimTarget && previous.end + n == input_.end_ &&
                   input_.end_ >= 9 * n && 9 * n <= ringSize &&
                   std::abs(previous.measured - lockCents) < 1.5 &&
                   std::abs(lockCents - monoKalman_.x) < 6.0 &&
                   std::abs(previous.before - monoKalman_.x) > 0.8 &&
                   (monoKalman_.x - previous.before) * (lockCents - monoKalman_.x) > 0.0 &&
                   (fusedCents - monoKalman_.x) * (lockCents - monoKalman_.x) < 0.0 &&
                   std::abs(medCents - lockCents) > 3.0) {
            const double root = prelimTarget * std::exp2(monoKalman_.x / 1200.0);
            unsigned support = 0, continuing = 0;
            const double remaining = lockCents - monoKalman_.x;
            for (unsigned k = 1; k <= 8 && k * root < input_.rate_ * 0.4; ++k) {
                const auto q = localSlope(input_, input_.end_, k * root, 2 * n);
                const double line = monoKalman_.x + q.offset - fletcher_.stretchAtOrder(k - 1);
                if (q.level > 2 * baseGate && q.spread < 3.0 && std::abs(line - lockCents) < 2.0) {
                    ++support;
                    // Compare the same partial on either side of the turn.
                    const auto before = localSlope(input_, input_.end_ - 3 * n, k * root, 2 * n);
                    if (before.spread < 4.0 && before.level > 2 * baseGate &&
                        before.level < q.level * 2.5 && q.level < before.level * 2.5 &&
                        (q.offset - before.offset) * std::copysign(1.0, remaining) > 0.25)
                        ++continuing;
                }
            }
            // Do not follow the old slope past a nearly closed phase gap.
            const double progress = std::abs(monoKalman_.x - previous.before);
            const double shift = std::abs(previous.measured - lockCents);
            // With less than a cycle per hop, adjacent short fits are
            // unreliable. Only bridge a large residual on a stable lock.
            const bool deep = root * n < input_.rate_ && std::abs(remaining) > 3 * progress &&
                              shift < progress;
            if (support >= 3 && (deep || (continuing >= 2 && shift < 0.5 * progress &&
                std::abs(remaining) > 1.25 * progress))) {
                auto alternative = monoKalman_;
                const double obs = fusedCents + 0.4 * (lockCents - fusedCents);
                const double revised = alternative.step(obs, kalmanCarrierAmp, gammaSnr, dt,
                    ctx_.config_.inputProfile, fcMin, betaSpeed, verifiedPegFollow01);
                corroboratedHz_ = prelimTarget * std::exp2(revised / 1200.0);
            }
        }
    }
    double supportedLock = 0.0;
    if (isMic && sameNoteTrack && hasValidLock && !phaseAgrees && !commonNull &&
        !onsetActive && !repluckClampHops_ && !semitoneOverlapHops_ && noteTrackHops_ >= 20 &&
        ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        activePllCnt >= 3 && std::abs(medCents - lockCents) > 7.0 &&
        std::abs(medCents - lockCents) < 18.0 && std::abs(fusedCents - lockCents) > 4.0 &&
        input_.end_ >= 9 * n && 9 * n <= ringSize) {
        const double phaseHz = prelimTarget * std::exp2(lockCents / 1200.0);
        if (upperLock(input_, fletcher_, phaseHz, baseGate))
            supportedLock = phaseHz;
    }
    const double prevKalX = monoKalman_.x;
    double outCents = monoKalman_.step(fusedCents, kalmanCarrierAmp, gammaSnr, dt,
                                       ctx_.config_.inputProfile, fcMin, betaSpeed, verifiedPegFollow01);
    if (available && !phaseAgrees) {
        double correction = 0.0;
        if (corroboratedHz_ > 0.0) {
            correction = cents(corroboratedHz_, prelimTarget) - outCents;
        } else if (carry.end + n == input_.end_ && carry.target == prelimTarget &&
                   (lockCents - outCents) * carry.cents > 0.0 &&
                   (fusedCents - prevKalX) * carry.cents > 0.0) {
            // The carrier is now catching up. Reduce the residual by at
            // least a third of a cent per hop, never overshooting the PLL.
            const double remaining = std::min(std::abs(carry.cents) - 1.0 / 3.0,
                                              0.5 * std::abs(lockCents - outCents));
            if (remaining > 0.0) {
                correction = std::copysign(remaining, carry.cents);
                corroboratedHz_ = prelimTarget * std::exp2((outCents + correction) / 1200.0);
            }
        }
        if (std::abs(correction) < 1.5 && std::abs(correction) > 1.0 / 3.0)
            residual = {input_.end_, prelimTarget, correction};
    }
    // An envelope edge can temporarily mask a moving line even after
    // a turn was confirmed. Check a fresh, independent phase measurement.
    if (isMic && sameNoteTrack && !hasValidLock && !commonNull && !cleanTreble &&
        repluckClampHops_ && noteTrackHops_ >= 16 && !semitoneOverlapHops_ &&
        ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        input_.end_ >= 9 * n && 9 * n <= ringSize && landing == 0.0 &&
        spectralRms > 3 * baseGate && cand.clarity > 0.9 && cand.snrProm > 0.8 &&
        (pegActiveOrCatchingUp ? !onsetActive : lifeCarrier < 0.85)) {
        const double carrier = prelimTarget * std::exp2(outCents / 1200.0);
        const double recovery = recoverMasked(input_, carrier, baseGate, medCents - outCents,
            detCents - outCents, pegActiveOrCatchingUp, outCents - prevKalX);
        if (recovery != 0.0) corroboratedHz_ = carrier * std::exp2(recovery / 1200.0);
    }
    // If the median still points away while a fresh spectral estimate
    // crosses back to a slow phase lock, temper the lag on that handoff.
    if (available && !phaseAgrees && phase.crests == 0 && activePllCnt >= 3 &&
        noteTrackHops_ >= 16 && cand.clarity > 0.92 && cand.snrProm > 0.85 &&
        std::abs(outCents - prevKalX) < 0.10 && corroboratedHz_ == 0.0 &&
        (medCents - outCents) * (lockCents - outCents) < 0.0 &&
        (detCents - outCents) * (lockCents - outCents) > 0.0 &&
        // Require a substantial disagreement on both sides, not a
        // crossing driven by a single phase excursion near a null.
        std::abs(medCents - outCents) > 0.85 && std::abs(detCents - outCents) > 0.85 &&
        std::abs(lockCents - detCents) < 0.6 && std::abs(medCents - detCents) > 1.75 &&
        std::abs(lockCents - outCents) < 2.5) {
        // Confirm a crossing on the resolved root over a longer aperture.
        const double carrier = prelimTarget * std::exp2(outCents / 1200.0);
        const auto root = localSlope(input_, input_.end_, carrier, 2 * n);
        const auto prior = localSlope(input_, input_.end_ - n, carrier, 2 * n);
        if (root.level > baseGate && root.spread < 3.0 && prior.level > baseGate &&
            root.offset * (lockCents - outCents) > 0.0 && std::abs(root.offset) < 8.0 &&
            prior.offset * root.offset > 0.0 && prior.level < root.level * 1.5 &&
            std::abs(medCents - outCents) > 0.5 * std::abs(detCents - outCents) &&
            std::abs(medCents - outCents) < 2.0 * std::abs(detCents - outCents))
            corroboratedHz_ = prelimTarget * std::exp2((outCents + 0.18 * (lockCents - outCents)) / 1200.0);
    }
    // In a stretched bass stack the spectral median may pull against
    // the phase lock. Check independent upper orders after removing
    // stretch, using a long enough window to resolve adjacent lines.
    if (available && !phaseAgrees && corroboratedHz_ == 0.0 &&
        prelimTarget * n < 2 * input_.rate_ && prelimTarget * n >= input_.rate_ &&
        noteTrackHops_ >= 16 && activePllCnt >= 4 &&
        fletcher_.stretchAtOrder(7) > 3.0 && std::abs(lockCents - medCents) > 1.5 &&
        std::abs(lockCents - outCents) > 0.5 && std::abs(lockCents - outCents) < 2.0 &&
        std::abs(monoKalman_.vel) > 6.0 && (lockCents - outCents) * monoKalman_.vel > 0.0) {
        const double phaseHz = prelimTarget * std::exp2(lockCents / 1200.0);
        unsigned stable = 0;
        for (unsigned k = 4; k <= 8; ++k) {
            const auto fit = localSlope(input_, input_.end_, phaseHz * k, 3 * n);
            const double error = fit.offset - fletcher_.stretchAtOrder(k - 1);
            if (fit.level > 2 * baseGate && fit.spread < 0.5 &&
                std::abs(error) < 1.0) ++stable;
        }
        if (stable >= 4)
            corroboratedHz_ = prelimTarget * std::exp2((outCents + 0.5 * (lockCents - outCents)) / 1200.0);
    }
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
    if (isMic && sameNoteTrack && !onsetActive && !hasValidLock &&
        !partialMotionBlocked_ && repluckClampHops_ && noteTrackHops_ >= 20 &&
        ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
        input_.end_ >= 9 * n && 9 * n <= ringSize && corroboratedHz_ == 0.0) {
        const double carrier = prelimTarget * std::exp2(outCents / 1200.0);
        const double lag = cents(rawHz, carrier);
        if (monoKalman_.vel * lag > 0.0 && std::abs(monoKalman_.vel) < 20.0) {
            const double step = clampedResidual(input_, fletcher_, carrier, baseGate, lag);
            if (step != 0.0) corroboratedHz_ = carrier * std::exp2(step / 1200.0);
        }
    }
    if (supportedLock > 0.0 && std::abs(lockCents - outCents) < 12.0)
        upperLockHz_ = supportedLock;
    return prelimTarget * std::exp2(outCents / 1200.0);
}

}  // namespace model110::detail
