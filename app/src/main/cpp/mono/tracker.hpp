#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

// ========================================================================
// LAYER 1: SWIPE'-Inspired Prime-Weighted Peak-Minus-Valley Comb Scorer
//          (Camacho & Harris, JASA 2008 + Boersma 1993 Lag Persistence)
// Scores all candidate fundamentals in a single unified generative model:
// - Prime harmonics (1, 2, 3, 5, 7, 11) receive full 1/sqrt(k) weight;
//   composites receive reduced weight.
// - Parseval harmonic-subspace concentration & coprime 2-note dyad checks
//   prevent sub-octaves, sympathetic 1/4 flashes (1E4 -> 6E2), and unmuted
//   two-string 4th/5th beat periods (5A2+4D3 -> D1/D2, G3+D4 -> G2).
// - Inter-harmonic valleys ((k - 0.5)*f) & unexplained non-harmonic peaks
//   subtract directly, eliminating fractional subharmonics (e.g. 6E2 -> C1 2/5)
//   and wide low-Q body/Helmholtz rubs.
// ========================================================================
struct SwipeCandidate {
    bool valid = false;
    int stateIdx = 0;        // 1..kMaxHmmVoices voiced state index
    int matchedString = -1;
    double hz = 0.0;
    double targetHz = 0.0;
    double score = 0.0;      // Unified SWIPE' + lag observation score
    double clarity = 0.0;
    double snrProm = 0.0;    // Normalized harmonic SNR prominence in [0, 1]
};

// ========================================================================
// LAYER 2: Causal Voiced/Unvoiced Hidden Markov Model (Online Viterbi)
//          (Mauch & Dixon 2014 pYIN + Boersma 1993 Praat Path Finder)
// State 0 = Unvoiced; States 1..108 = Chromatic MIDI semitones 12..119
// (or States 1..stringCount when snapping to instrument preset strings).
// Replaces ad-hoc streak/grace/cooldown/cage counters with a single MAP
// state trajectory that never drops out & zombie-reseeds mid-decay.
// ========================================================================
struct CausalPitchHmm {
    static constexpr int kMaxVoices = 116;
    std::array<double, kMaxVoices + 1> logPost_{};
    int activeState_ = 0;
    double activeHz_ = 0.0;
    double activeTargetHz_ = 0.0;
    double activeClarity_ = 0.0;
    int activeMatchedStr_ = -1;
    double releaseEnvRms_ = 0.0;
    double minPostReleaseRms_ = 0.0;
    double voicedPeakRms_ = 0.0;
    double lastNotePeakRms_ = 0.0;
    double releaseAnchorHz_ = 0.0;
    unsigned releaseAnchorHops_ = 0;
    unsigned releaseGuardHops_ = 0;
    double prevNoteHz_ = 0.0;
    unsigned prevNoteHops_ = 0;
    unsigned voicedHops_ = 0;

    void reset() noexcept;

    bool isVoiced() const noexcept { return activeState_ > 0 && activeHz_ > 0.0; }

    static bool isUpperIntegerOvertone(double fNew, double fBase) noexcept;

    static bool isIntegerHarmonicOrSub(double fNew, double fOld) noexcept;

    static bool isHarmonicOrSubRatio(double fNew, double fOld) noexcept;

    void tickIdleSilence(double idleRms) noexcept;

    void forceUnvoiced(double currentSpecRms) noexcept;

    // Move to a note settled by other evidence, dropping the present one.
    void adopt(const SwipeCandidate& c) noexcept;

    SwipeCandidate step(const std::array<SwipeCandidate, kMaxVoices + 1>& obs,
                        int numVoiceStates,
                        bool onsetActive,
                        bool hardPluckOnset,
                        bool inAttackBlank,
                        bool strongMode,
                        bool chromaticMode,
                        double spectralRms,
                        double baseGate,
                        bool semitoneOverlapSwitch = false,
                        bool confirmedTrebleRestrike = false,
                        double verifiedOctaveUpHz = 0.0,
                        int verifiedLegatoState = 0) noexcept;
};

}  // namespace model110::detail
