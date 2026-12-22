#include "mono/mono_engine.hpp"

namespace model110::detail {
namespace {

// Demodulate three adjacent, non-overlapping blocks. Both phase differences
// must support a line near the old pitch. An old FFT peak alone cannot do so.
struct Line {
    double hz = 0.0, amplitude = 0.0;
};

Line measureLine(const FrontEnd& in, double hz, double minimum) noexcept {
    const auto n = in.hop_;
    const double omega = tau * hz / in.rate_;
    const double c = std::cos(omega), s = std::sin(omega);
    double re = 1.0, im = 0.0, lastX = 0.0, lastY = 0.0;
    double shifts[2]{};
    double amp = 0.0;
    for (unsigned block = 0; block < 3; ++block) {
        double x = 0.0, y = 0.0;
        const auto start = in.end_ - (3 - block) * n;
        for (std::size_t j = 0; j < n; ++j) {
            // Periodic Hann. The oscillator runs continuously across blocks.
            const double u = static_cast<double>(j) / n;
            const double v = in.ring_[(start + j) & (ringSize - 1)] * (1.0 - std::cos(tau * u));
            x += v * re;
            y += v * im;
            const double next = re * c + im * s;
            im = im * c - re * s;
            re = next;
        }
        const double a = 2.0 * std::hypot(x, y) / n;
        if (a < minimum || (block && (a < 0.42 * amp || a > 1.42 * amp))) return {};
        if (block) {
            const double turn = std::atan2(y * lastX - x * lastY, x * lastX + y * lastY);
            if (std::abs(turn) > 1.95) return {};
            shifts[block-1] = turn * in.rate_ / (tau * n);
        }
        amp = a;
        lastX = x;
        lastY = y;
    }
    const double f = hz + 0.5 * (shifts[0] + shifts[1]);
    if (std::abs(cents(f, hz)) > 14.0 || std::abs(shifts[0] - shifts[1]) > hz * 0.004)
        return {};
    return {f, amp};
}

}  // namespace

void MonoEngine::measureDecay(Frame& frame, const HopEvidence& hop) noexcept {
    auto& d = decay_;
    if (!hop.chromaticMode || ctx_.config_.inputProfile != InputProfile::mic ||
        frame.clipped || hop.inAttackBlank) {
        d = {};
        return;
    }
    if (d.reference != ctx_.config_.referenceHz) d = {};

    if (frame.mono.detection == Detection::tracked) {
        const double f = frame.mono.hz;
        if (d.hz <= 0.0 || std::abs(cents(f, d.hz)) > 22.0) {
            // A dying string can leave only an upper partial. Preserve
            // normal note selection but never extend that partial as a root.
            const double order = d.hz > 0.0 ? std::round(f / d.hz) : 0.0;
            const bool overtone = d.locked >= 3 && order >= 2.0 && order <= 8.0 &&
                std::abs(cents(f, order * d.hz)) < 45.0 && frame.rms < d.peak * 0.8;
            d = {};
            d.overtone = overtone;
        }
        if (d.overtone && frame.rms > 1.5 * d.peak && d.locked > 0) d.overtone = false;
        d.hz = f;
        d.reference = ctx_.config_.referenceHz;
        d.locked = std::min(20u, d.locked + 1);
        d.peak = std::max(d.peak, frame.rms);
        d.recovered = 0;
        for (std::size_t k = 0; k < harmonicCount; ++k)
            d.phase[k] = frame.harmonics[k].phaseRad;
        return;
    }

    // Do not re-seed the HMM, lower its gate or extend this window from
    // repaired observations. Release immediately on conflicting energy.
    const auto recover = [&]() {
        if (d.overtone || d.locked < 6 || d.recovered >= 24 || d.hz < 115.0 ||
            input_.end_ < input_.hop_ * 3 || d.hz >= input_.rate_ * 0.44 ||
            frame.rms < hop.baseGate * 0.65 || frame.rms > 0.76 * d.peak ||
            hop.liveOctaveUpHz > 0.0 || hop.confirmedTrebleRestrike ||
            hop.semitoneSwitchOnset || legatoSwitchHops_ > 0) return false;
        for (const auto& c : hop.stateObs) {
            if (c.valid && c.score >= 1.5 && std::abs(cents(c.hz, d.hz)) > 55.0) return false;
        }
        const auto root = measureLine(input_, d.hz, std::max(hop.baseGate * 0.65, frame.rms * 0.42));
        if (root.hz <= 0.0) return false;
        std::array<Line, harmonicCount> lines{};
        lines[0] = root;
        double power = root.amplitude * root.amplitude;
        for (std::size_t k = 1; k < lines.size(); ++k) {
            const double ideal = root.hz * (k + 1);
            if (ideal >= input_.rate_ * 0.44) break;
            const auto p = measureLine(input_, ideal, frame.rms * 0.12);
            if (p.hz > 0.0 && std::abs(cents(p.hz, ideal)) < 6.0) {
                lines[k] = p;
                power += p.amplitude * p.amplitude;
            }
        }
        if (power < frame.rms * frame.rms * 1.58) return false;
        int str = -1;
        double target = 0.0;
        if (!resolveMonoTarget(root.hz, target, str)) return false;
        frame.mono = tracked(root.hz, target);
        frame.clarity = std::min(0.90, 0.5 * power / (frame.rms * frame.rms));
        populateEmptyHarmonics(frame.harmonics);
        const double dt = static_cast<double>(input_.hop_) / input_.rate_;
        for (std::size_t k = 0; k < lines.size(); ++k) {
            const auto& p = lines[k];
            if (p.hz <= 0.0) continue;
            const double goal = target * (k + 1);
            // Strobe phase is relative to each display oscillator, not the
            // raw phase of the sinusoid in the last block.
            d.phase[k] = std::remainder(d.phase[k] + tau * (p.hz - goal) * dt, tau);
            frame.harmonics[k] = {Detection::tracked, static_cast<unsigned>(k + 1),
                goal, p.hz, cents(p.hz, goal), p.amplitude, frame.clarity, d.phase[k]};
        }
        ++d.recovered;
        return true;
    };
    if (!recover()) d = {};
}

}  // namespace model110::detail
