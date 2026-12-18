#pragma once

#include "dsp/spectrum.hpp"

namespace model110::detail {

class TrebleHarmonicSidecar {
public:
    static constexpr std::size_t kFftSize = 2048;
    static constexpr std::size_t kHalfSize = kFftSize / 2;

    struct SidecarPeak {
        bool valid = false;
        double hz = 0.0;
        double amplitude = 0.0;
        double snr = 0.0;
        double coherence = 0.65;
        double sharpness = 0.0;
        double stretchCents = 0.0;
        double phaseRad = 0.0;
    };

    struct VerifyResult {
        bool verified = false;
        int hitCount = 0;
        SidecarPeak h2{};
        SidecarPeak h3{};
        SidecarPeak h4{};
    };

    TrebleHarmonicSidecar() noexcept;

    void reset() noexcept;

    bool isReadyFor(std::uint64_t syncRawEnd) const noexcept;

    static double maxTrebleAlphaB(double f0) noexcept;

    void learnIdle(const std::array<float, rawRingSize>& rawRing,
                   std::uint64_t syncRawEnd,
                   double sampleRate) noexcept;

    void analyse(const std::array<float, rawRingSize>& rawRing,
                 std::uint64_t syncRawEnd,
                 double sampleRate,
                 std::size_t nominalRawHop,
                 double activeFreezeF0 = 0.0) noexcept;

    SidecarPeak findOvertone(double f0,
                             int order,
                             double minSnr,
                             double minSharpness,
                             double minAbsAmp = 1e-8) const noexcept;

    VerifyResult verify(double f0,
                        double p0Snr,
                        double p0Amp,
                        bool hasMain2f) const noexcept;

    bool hasOddHarmonicEvidence(double fLo, double minAmp = 1e-8) const noexcept;

private:
    static float median6(float a0, float a1, float a2, float a3, float a4, float a5) noexcept;

    bool isStationarySpurBin(std::size_t k, double roughHz) const noexcept;

    void configureBand(double sampleRate) noexcept;

    double loadZeroMeanWindow(const std::array<float, rawRingSize>& rawRing,
                              std::uint64_t syncRawEnd) noexcept;

    void transform() noexcept;

    std::array<std::uint16_t, kFftSize> reverse_{};
    std::array<float, kFftSize> window_{}, real_{}, imag_{};
    std::array<float, kHalfSize> cosine_{}, sine_{};
    std::array<float, kHalfSize> amplitude_{}, phase_{}, previousPhase_{}, idleSpur_{}, spurDuty_{};
    std::uint64_t previousRawEnd_ = 0;
    std::uint64_t lastAnalysedRawEnd_ = 0;
    double currentRate_ = 48000.0;
    double currentBin_ = 23.4375;
    std::size_t minScanBin_ = 192;
    std::size_t maxScanBin_ = 820;
    std::size_t lastHopSamples_ = 0;
    bool continuousHop_ = false;
};

}  // namespace model110::detail
