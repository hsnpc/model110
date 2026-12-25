#pragma once

#include "dsp/spectrum.hpp"

namespace model110::detail {

struct Fit {
    double hz = 0.0;
    double score = 0.0;
    double snrScore = 0.0;
    double coherentScore = 0.0;
    unsigned evidence = 0;
    unsigned snrCount = 0;
    unsigned coherentCount = 0;
    std::array<const Peak*, maxHarmonics> peaks{};
};

using Partials = std::array<double, maxHarmonics>;

const Peak* nearestPeak(const PeakFrame& frame, double hz, double tolerance);
const Peak* nearestStiffPeak(const PeakFrame& frame, double expected, double harmonic);
bool hasUnitHarmonicGcd(unsigned evidence) noexcept;
Fit fitAt(double hz, const PeakFrame& frame, std::size_t count);
double estimateHz(const Fit& fit, const Partials& residual);
double coverage(double hz, const PeakFrame& frame, double minPeakHz = 0.0, bool whitened = false);
Fit targetFit(double hz, const PeakFrame& frame);

}  // namespace model110::detail
