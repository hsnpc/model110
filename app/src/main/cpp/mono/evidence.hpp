#pragma once

#include "mono/tracker.hpp"
#include "mono/periodicity.hpp"

namespace model110::detail {

// Constructed once on the stack for each voiced or potentially voiced hop.
// Keep the views here so a promoted window remains live through publication.
// Do not copy this object or keep any of its peak references in a tracker.
struct HopEvidence {
    const PeakFrame& peaks;
    const FreezeMask& freeze;
    std::size_t size;
    double lowerHz;
    double upperHz;
    double baseGate;
    bool chromaticMode;
    bool strongMode;
    bool onsetActive;
    bool hardPluckOnset;
    bool inAttackBlank;
    int nActiveVoices;
    bool trackBassOverlap;

    const PeakFrame* activeMonoPeaks = &peaks;
    std::optional<PeakFrame> shortTreblePeaks{};
    std::optional<PeakFrame> promotedPeaks{};
    std::optional<PeakFrame> subBassPeaks{};
    std::optional<PeakFrame> nimbleMidLegPeaks{};
    std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1> stateObs{};
    std::array<bool, CausalPitchHmm::kMaxVoices + 1> fromSubBass{};
    std::array<bool, CausalPitchHmm::kMaxVoices + 1> fromShortTreble{};

    // A continuous HMM winner may bridge a weak observation. Only a
    // high-confidence winner can start independent measurement.
    double turnCandidateHz = 0.0;
    bool turnSupported = false;
    bool semitoneSwitchOnset = false;
    bool shortTrebleRestrike = false;
    bool confirmedTrebleRestrike = false;
    bool midActPassivelyDecaying = false;
    bool pllSteppedPreHmm = false;
    int prePllTracks = 0;
    double prePllF0 = 0.0;
    double prePllConf = 0.0;
    double confirmedLineHz = 0.0;
    double shortLadderHz = 0.0;
    double liveOctaveUpHz = 0.0;
};

}  // namespace model110::detail
