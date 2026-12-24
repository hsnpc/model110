#pragma once

#include "mono/settling.hpp"

namespace model110::detail {

// Short-lived observations only. Neither history controls note selection.
class PartialMotion {
public:
    struct Group {
        double offset = 0.0;
        double level = 0.0;
    };

    // Offsets already have the order-dependent stretch removed.
    double follow(std::uint64_t end, unsigned hop, double anchorHz, double delta,
                  const std::array<Group, 3>& high, double carrierOffset) noexcept;

    double retire(std::uint64_t end, unsigned hop, double carrierOffset) const noexcept;

    struct Consensus {
        std::uint64_t end = 0;
        double target = 0.0, measured = 0.0, before = 0.0;
    };
    Consensus previous{};

    // A decaying disagreement may outlive the observation by a few hops.
    // Revalidate both the note and the direction at each handoff.
    struct Residual {
        std::uint64_t end = 0;
        double target = 0.0, cents = 0.0;
    };
    Residual residual{};

private:
    std::array<Group, 3> upper_{};
    std::uint64_t end_ = 0;
    double reference_ = 0.0;
    unsigned quiet_ = 0;
};

}  // namespace model110::detail
