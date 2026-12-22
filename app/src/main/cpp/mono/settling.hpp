#pragma once

#include "dsp/front_end.hpp"

namespace model110::detail {

// Estimate slopes separately on each side of a common amplitude minimum.
// No phase difference across the minimum enters either fit.
struct LocalSlope {
    double offset, level, spread, change;  // Signed change between consecutive slopes.
};

LocalSlope localSlope(const FrontEnd& input, std::uint64_t end, double guide,
                      std::size_t width = 0) noexcept;

}  // namespace model110::detail
