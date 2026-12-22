#pragma once

#include "dsp/spectrum.hpp"

namespace model110::detail {

// ============================================================================
// Stage 1: Clean-Room Band-Limited & Stationary-Whitened NSDF Detector
// Computes exact Normalized Square Difference Function n(tau) in [-1, +1] via
// zero-phase spectral stationary-noise subtraction + Wiener-Khinchin FFT.
// Unmasks quiet treble strings (2B3/1E4) even inside loud compressor/fan noise
// while preserving 0.00-cent time-domain accuracy in quiet rooms.
// ============================================================================
struct NsdfKeyMax {
    double lag = 0.0;
    double hz = 0.0;
    double clarity = 0.0;
    double hnrDb = 0.0;
    double periodRetention = 1.0;
};

struct NsdfResult {
    bool valid = false;
    double hz = 0.0;
    double clarity = 0.0;
    double maxClarity = 0.0;
    std::vector<NsdfKeyMax> maxima;
};

class NsdfDetector {
public:
    explicit NsdfDetector(std::size_t maxWindowSize);

    void reset() noexcept;

    NsdfResult analyse(const std::array<float, ringSize>& ring,
                       std::uint64_t end,
                       std::size_t winSize,
                       double rate,
                       double lowerHz,
                       double upperHz,
                       const FreezeMask& freeze = {},
                       bool onsetActive = false,
                       NoiseSuppression nsMode = NoiseSuppression::standard,
                       InputProfile inputProfile = InputProfile::mic,
                       double baseGate = 0.0005,
                       bool allowInfrasonic = false,
                       bool upperHarmonicBandOnly = false,
                       double customHpHz = 0.0);

    // Direct clarity lookup near a specific expected fundamental
    double clarityNearHz(const NsdfResult& res, double targetHz, double maxCentsTol = 58.0) const noexcept;

    // Two-period correlation retention r'(2*tau0)/r'(tau0) lookup near targetHz
    double retentionNearHz(const NsdfResult& res, double targetHz, double maxCentsTol = 58.0) const noexcept;

private:
    void ensureBitReverse(std::size_t N);

    void fftTransform(std::size_t N);

    double evalNsdfAtLag(std::size_t W, double invN, double totalSq, double lagF) const noexcept;

    void recordKeyMax(std::size_t pk, std::size_t minLag, std::size_t maxLag,
                      std::size_t W, double invN, double totalSq,
                      double rate, NsdfResult& out) const;

    std::size_t maxW_ = 4096;
    std::size_t fftCap_ = 8192;
    std::size_t activeN_ = 0;
    std::vector<std::size_t> reverse_;
    std::vector<double> cosine_, sine_, real_, imag_, specRe_, specIm_, buf_, prefixSq_, nsdf_, powerScratch_;
    std::vector<double> env2048_, env4096_, floor2048_, floor4096_;
    std::vector<std::uint8_t> frozenBin_;
    bool seeded2048_ = false;
    bool seeded4096_ = false;
    bool ambientCal2048_ = false;
    bool ambientCal4096_ = false;
    unsigned settleHops2048_ = 0;
    unsigned settleHops4096_ = 0;
};

}  // namespace model110::detail
