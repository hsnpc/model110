#pragma once

#include "dsp/partials.hpp"
#include "dsp/kalman.hpp"

namespace model110::detail {

struct Profile {
    Partials ratios{};
    bool learned = false;
};

struct Voice {
    std::size_t slot = 0;
    Fit fit{};
    double hz = 0.0;
    double coherence = 0.0;
    double root = 0.0;
};

class StringTracker {
public:
    explicit StringTracker(const Config& config);

    void updateConfig(const Config& config);

    void reset() noexcept;

    void lostSignal() noexcept;

    bool hasActiveStrings() const noexcept;

    void fillFreezeMask(FreezeMask& mask, bool protectAllTargets = false) const noexcept;

    void restorePublished(Frame& result) const noexcept;

    void analyse(const PeakFrame& frame, InputProfile inputProfile, NoiseSuppression nsMode,
                 ResponseMode responseMode, double baseGate, Frame& result);

private:
    void configureTargets(const Config& config, bool preserveUnchanged);

    Partials subtractShared(const Fit& fit, const PeakFrame& frame,
                            const std::array<Voice, maxPolyStrings>& voices, std::size_t count) const;

    void learn(const Voice& voice, double strongest);

    std::array<double, maxPolyStrings> targets_{};
    std::size_t count_ = 0;
    std::array<std::size_t, maxPolyStrings> order_{};
    std::array<unsigned, maxPolyStrings> hits_{};
    std::array<unsigned, maxPolyStrings> missGrace_{};
    std::array<double, maxPolyStrings> lastHz_{};
    std::array<double, maxPolyStrings> stage1Hz_{};
    std::array<double, maxPolyStrings> smoothHz_{};
    std::array<KalmanOneEuroTracker, maxPolyStrings> polyKalman_{};
    std::array<Profile, maxPolyStrings> profiles_{};
};

}  // namespace model110::detail
