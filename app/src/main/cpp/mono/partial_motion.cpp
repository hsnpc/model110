#include "mono/partial_motion.hpp"

namespace model110::detail {

double PartialMotion::follow(std::uint64_t end, unsigned hop, double anchorHz,
                             double delta, const std::array<Group, 3>& high,
                             double carrierOffset) noexcept {
    // Compare each surviving order against itself in absolute cents. A
    // different dominant harmonic must not move the reference frequency.
    unsigned paired = 0;
    double speed = 0.0, movement = 0.0;
    if (reference_ > 0.0 && end_ + hop == end) {
        const double shift = cents(anchorHz, reference_);
        for (unsigned i = 0; i < high.size(); ++i) {
            const auto& a = upper_[i];
            const auto& b = high[i];
            if (a.level <= 0 || b.level <= 0 || b.level < 0.4 * a.level ||
                a.level < 0.4 * b.level) continue;
            const double change = shift + b.offset - a.offset;
            speed += std::abs(change);
            movement += change;
            ++paired;
        }
    }
    end_ = end;
    reference_ = anchorHz;
    upper_ = high;
    quiet_ = paired >= 2 && speed < 0.20 * paired ? std::min(quiet_ + 1, 12u) : 0;
    // When all three orders resolve the carrier, use their median.
    // The separated upper voice alone is not an absolute pitch reference.
    if (paired == 3) {
        const auto [lo, hi] = std::minmax({high[0].offset, high[1].offset, high[2].offset});
        const double consensus = high[0].offset + high[1].offset + high[2].offset - hi - lo;
        if (hi - lo < 0.4 && std::abs(consensus + carrierOffset) < 2.5) {
            // Prefer displacement during a common slew. Restore the
            // absolute reference when the group is no longer moving.
            const double weight = std::min(0.8, std::abs(movement) / paired);
            return (1.0 - weight) * consensus + weight * movement / paired;
        }
    }
    if (quiet_ < 3) return delta;
    // In a stationary stack the lower group can move as components
    // cancel. Pay down the offset while retaining a residual response.
    return 0.1 * delta - 0.012 * carrierOffset;
}

double PartialMotion::retire(std::uint64_t end, unsigned hop, double carrierOffset) const noexcept {
    if (end_ + hop != end || quiet_ < 3) return 0.75;
    return std::min(0.75, std::abs(carrierOffset) / 12.0);
}

}  // namespace model110::detail
