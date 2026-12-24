#pragma once

#include "analysis_context.hpp"
#include "dsp/kalman.hpp"
#include "mono/evidence.hpp"
#include "mono/growth.hpp"
#include "mono/stiffness.hpp"
#include "mono/partial_motion.hpp"
#include "mono/treble_sidecar.hpp"

namespace model110::detail {

class MonoEngine {
public:
    MonoEngine(AnalysisContext& context, const FrontEnd& input)
        : ctx_(context), input_(input) {}
    MonoEngine(const MonoEngine&) = delete;
    MonoEngine& operator=(const MonoEngine&) = delete;

    void reset() noexcept;
    void clearMonoTrackState() noexcept;
    // After a mute or a change of mode or preset, a note that faded before no
    // longer holds others back.
    void forgetFaded() noexcept { fadedHz_ = restingHz_ = 0.0; }
    // Every hop, also below the gate: the rule needs the sound before a pluck.
    void observe() noexcept {
        if (ctx_.config_.stringCount == 0 && ctx_.config_.lockedTargetHz <= 0.0 &&
            ctx_.config_.inputProfile == InputProfile::mic)
            growth_.observe(input_.ring_, input_.end_, input_.rate_);
    }
    void tickIdleSilence(double rms) noexcept {
        hmm_.tickIdleSilence(rms);
        if (restingHz_ > 0.0 && ++restHops_ > 42) restingHz_ = 0.0;  // a second of silence
    }
    void learnIdle(bool fastCalibrating, double baseGate);
    bool isVoiced() const noexcept { return hmm_.isVoiced(); }
    double lastHz() const noexcept { return lastMonoHz_; }
    double activeHz() const noexcept { return hmm_.activeHz_; }
    bool fastGlide() const noexcept { return monoKalman_.initialized && std::abs(monoKalman_.vel) > 52.0; }
    bool hasSustainLock(bool strong) const noexcept {
        return lockIn_.isActive() && lockIn_.maxConfidence() >= (strong ? 0.48 : 0.52);
    }
    Frame analyse(Frame& result, const PeakFrame& peaks, const Spectrum& spectrum,
                  std::size_t size, double lowerHz, double upperHz, const FreezeMask& freeze,
                  double baseGate, double effectiveGate, bool ultraDeepLocked);

private:
    AnalysisContext& ctx_;
    const FrontEnd& input_;

    // A ringing A2 followed by E3 and a missing-root A1 both contain 110
    // and 165 Hz. Only the former has an established upper, followed later
    // by a different, independently supported harmonic series. Preserve
    // that history when the HMM changes notes or briefly goes unvoiced.
    // Indices: 0 = old 2f / new 3f, 1 = old 3f / new 2f,
    // 2 = old 1.5f / new 2f. All are relative to the putative bass f.
    struct BassAntecedent {
        double hz = 0.0;
        std::array<double, 3> level{};
        std::array<std::uint64_t, 3> alone{};
        std::uint64_t seen = 0;
    };

    struct SuppressedLegatoNote {
        double hz = 0.0;
        double minAmp = 0.0;
        unsigned hops = 0;
    };

    struct SustainPhase {
        double cents = 0.0;
        unsigned inliers = 0, crests = 0;
    };

    // Short-window evidence and the weak-start veto must cover the same notes.
    static constexpr double weakStartLineHz = 880.0;

    using SeedPool = std::array<double, 96>;
    std::size_t collectSeeds(const NsdfResult& nsdf, const PeakFrame& peaks,
                             double lowerHz, double upperHz, SeedPool& rawPool) const;

    // bass.cpp
    static double bassLine(const PeakFrame& pf, double hz) noexcept;
    void rememberBassSource(const PeakFrame& pf) noexcept;
    bool splitBassPair(const PeakFrame& pf, double f, int freshIndex = -1) noexcept;
    bool repeatingLineWave(double lineHz) const noexcept;

    // legato.cpp
    bool isSuppressedLegatoFundamental(double fTest, double tolCents = 46.0) const noexcept;
    void recordSuppressedLegatoNote(double oldHz, double curAmp, unsigned holdHops = 104u) noexcept;
    static bool matchesPassiveNoteHarmonic(double fTest, double candHz, double refOldHz, int maxOrder = 7) noexcept;

    // octave_decision.cpp
    static double freshLowerSeries(const PeakFrame& fast, const PeakFrame& slow,
                                   const Peak& high, double activeHz) noexcept;
    static bool isIsolatedWoodenActionKnock(const PeakFrame& pf,
                                            const PeakFrame* altPf,
                                            double pkHz,
                                            double candTrebleHz) noexcept;
    static double resolvedLowLadder(const PeakFrame& pf) noexcept;
    static bool hasIndependentLowerNote(const PeakFrame& pf, double f0, const Peak& upper) noexcept;

    // treble.cpp
    double confirmTrebleLine(const PeakFrame& pf,
                             const PeakFrame& mainPf,
                             double upperHz,
                             double gate,
                             double passiveActiveHz = 0.0,
                             double legatoTargetHz = 0.0) noexcept;

    // mono_engine.cpp
    void resetNoteLoopOnly() noexcept;
    bool resolveMonoTarget(double hz, double& outTargetHz, int& outMatchedString) const;
    int resolveHmmStateIndex(double hz, int matchedString) const noexcept;
    int activeHmmVoiceCount() const noexcept;

    // candidates.cpp
    static bool isPrimeOrUnitHarmonic(int k) noexcept;
    static bool isTwoNoteDyadSuperposition(const Fit& fit,
                                           std::size_t count,
                                           double candHz,
                                           double prevHz,
                                           double lingerOldHz,
                                           unsigned prevVoicedHops) noexcept;

    // scoring.cpp
    void evaluateSwipeCandidates(const NsdfResult& nsdf,
                                 const PeakFrame& peaks,
                                 double lowerHz,
                                 double upperHz,
                                 double baseGate,
                                 bool onsetActive,
                                 std::array<SwipeCandidate, CausalPitchHmm::kMaxVoices + 1>& outStates,
                                 double confirmedLineHz = 0.0,
                                 double liveOctaveUpHz = 0.0,
                                 double legatoTargetHz = 0.0) const;

    // settling.cpp
    struct CycleObservation {
        std::uint64_t end = 0;
        double target = 0.0, live = 0.0, level = 0.0;
        double center = 0.0, output = 0.0;
        unsigned age = 0;
    } cycle_{};
    // Short-lived evidence for consecutive published observations only.
    struct TurnObservation {
        std::uint64_t end = 0;
        double hz = 0.0, target = 0.0, level = 0.0;
        unsigned bridges = 0;
    } turn_{};
    struct CarrierRun {
        std::uint64_t end = 0;
        double target = 0.0, hz = 0.0, level = 0.0;
    } carrierRun_{};
    struct StackRun {
        std::uint64_t end = 0;
        double target = 0.0;
    } stackRun_{};
    struct SparseRun {
        std::uint64_t end = 0;
        double target = 0.0, offset = 0.0;
        unsigned age = 0;
    } sparseRun_{};
    // Evidence for the display only. Store the measured gap even when
    // the competing partial makes its display weight zero.
    enum class RootFit { split, quiet, reversal, dominant };
    struct RootRun {
        std::uint64_t end = 0;
        double target = 0.0, gap = 0.0;
        RootFit fit = RootFit::split;
    } rootRun_{};
    void reconcileRoot(Pitch& pitch, const HopEvidence& hop) noexcept;
    struct ReversalRun {
        std::uint64_t end = 0;
        double target = 0.0, offset = 0.0, carrier = 0.0;
        unsigned age = 0;
    } reversalRun_{}, clampRun_{};
    TurnObservation measurePlateau(const Pitch& pitch, double guide, double gate) const noexcept;
    void acceptPlateau(Pitch& pitch, const TurnObservation& plateau) noexcept;
    bool followPlateau(Pitch& pitch, double guide, double gate) noexcept;
    bool followCarrier(Pitch& pitch, double guide, double lag, double gate) noexcept;
    void balanceBass(Pitch& pitch, const HopEvidence& hop, double lag) const noexcept;
    bool followCycle(Pitch& pitch, double guide, double gate, bool continuing) noexcept;
    void refineTurn(Pitch& pitch, const HopEvidence& hop) noexcept;

    // Keep the competing partial estimate separate from the pitch and
    // phase histories. Only a consecutive observation may extend it.
    struct PartialEstimate {
        std::uint64_t end = 0;
        double target = 0.0;
        double hz = 0.0;
        bool split = false;
    } partialEstimate_{};

    // Output-only history. Keep the measured frequency in Hz, independent
    // of any temporary semitone change in the candidate search.
    struct PartialTrack {
        std::uint64_t end = 0;
        double target = 0.0, hz = 0.0, carrier = 0.0;
        double separation = 0.0;
        unsigned gaps = 0;
        bool split = false;
        std::uint8_t leadHops = 0;  // Recent, confirmed split movement only.
    } partialTrack_{};
    bool partialMotionBlocked_ = false;
    PartialMotion partialMotion_{};
    double corroboratedHz_ = 0.0;
    double upperLockHz_ = 0.0;
    void publishPartial(Pitch& pitch, const HopEvidence& hop, bool originalCarrier) noexcept;
    double followSplit(const PartialTrack& previous, double gate, double& separation, std::uint8_t& leadHops) noexcept;

    // strobe.cpp
    void estimatePartialPitch(double prelimTarget, double baseGate, double innovation,
                              double median, double lockCents, bool hasValidLock,
                              bool phaseAgrees, bool onsetActive, double spectralRms) noexcept;
    bool trebleCarrier(double guide, double gate, double& hz) const noexcept;
    SustainPhase sustainPhase(double target) const noexcept;
    double stepQuadraturePitchLoop(const SwipeCandidate& cand,
                                   double prelimTarget,
                                   const PeakFrame& activePeaks,
                                   double noiseFloorRms,
                                   double baseGate,
                                   bool sameNoteTrack,
                                   bool onsetActive) noexcept;

    // Relative motion of persistent spectral partials. Absolute frequency
    // history is independent of chromatic target changes and tuning reference.
    struct PartialMotionFrame {
        double hz = 0.0, bin = 0.0, baseHz = 0.0;
        std::array<double, 12> partialHz{}, amplitude{};
    };
    static constexpr std::size_t motionSpan = 6;
    std::array<PartialMotionFrame, motionSpan> motionHistory_{};
    unsigned motionCount_ = 0, motionHead_ = 0, motionFollowHops_ = 0;
    double motionVerifiedHz_ = 0.0;
    int motionDirection_ = 0;
    // Output-only pitch follower, kept out of acquisition and HMM history.
    double motionOutputHz_ = 0.0, motionOutputTargetHz_ = 0.0;
    unsigned motionOutputAge_ = 0;
    std::uint64_t motionOutputSequence_ = 0;
    double motionPhaseOffset_ = 0.0;
    void resetPartialMotion() noexcept;
    bool confirmPartialMotion(const SwipeCandidate& cand, const PeakFrame& peaks,
                              double baseGate, double target, bool onsetActive) noexcept;

    void followContinuingOutput(Frame& frame, const SwipeCandidate& cand,
                                const PeakFrame& peaks, double baseGate,
                                bool sameNoteTrack, bool onsetActive) noexcept;

    // A frequency-indexed history survives target-boundary crossings. Keep
    // only a few resolved lines, never views into a previous FFT buffer.
    struct AttackHistory {
        struct Line { double hz = 0.0, amp = 0.0; };
        using Snapshot = std::array<Line, 8>;
        std::array<Snapshot, 4> recent{};
        std::uint64_t sequence = 0;
        unsigned count = 0;
        double root = 0.0, upper = 0.0;
        unsigned remaining = 0;
    };
    AttackHistory attack_{};
    void checkSparseAttack(HopEvidence& hop) noexcept;

    // Per-hop stages in execution order.
    Frame finishMonoFrame(Frame& result,
                          const NsdfResult& nsdf,
                          const PeakFrame& peaks,
                          std::size_t size,
                          double lowerHz,
                          double upperHz,
                          const FreezeMask& freeze,
                          double baseGate,
                          double effectiveGate,
                          const PeakFrame* bootShort);
    void analyseMidrange(HopEvidence& hop, const NsdfResult& nsdf);
    void mergeShortWindow(HopEvidence& hop, const PeakFrame* bootShort);
    void mergeLongWindow(HopEvidence& hop, Frame& result, const NsdfResult& nsdf);
    void mergeSubBass(HopEvidence& hop);
    void updatePersistence(HopEvidence& hop);
    void suppressOvertones(HopEvidence& hop);
    const Peak* trebleHandoff(const HopEvidence& hop, double publishedHz) const noexcept;
    void recoverPartialSeries(Frame& frame, const HopEvidence& hop, const NsdfResult& nsdf, double establishedHz);
    void reconcileResonance(HopEvidence& hop, const NsdfResult& nsdf);
    void verifyTreble(HopEvidence& hop);
    void checkSeriesTransitions(HopEvidence& hop, double hmmEnvRms, bool attackBlank);
    double corroboratedRoot(const HopEvidence& hop, double high) const;
    Frame selectAndPublish(HopEvidence& hop, Frame& result, double hmmEnvRms);

    // The corrections to the displayed cents added after 0.0.8 changed 0.1 to
    // 0.3 % of the frames, and no note, on 3,247 real notes and 710 tuning
    // clips. They rest in the mode that was measured. Locked targets, string
    // presets and pickup input still use them.
    static constexpr bool outputCorrections = false;
    bool plainOutput(const HopEvidence& hop) const noexcept {
        return !outputCorrections && hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic;
    }

    // growth_follow.cpp
    void followGrowth(HopEvidence& hop) noexcept;
    // Clear lines, not room noise, in the present sound, set against one note.
    struct Voices { double all = 0.0, own = 0.0, odd = 0.0, third = 0.0, beside = 0.0, weight = 0.0, offset = 0.0; };
    static Voices voices(const PeakFrame& pf, double hz, double upperHz) noexcept;
    void waitForGrowth(HopEvidence& hop) noexcept;
    void fade(HopEvidence& hop, double hz) noexcept;
    GrowthJudge growth_{};
    std::uint64_t grownSerial_ = 0;
    double grownHz_ = 0.0;                      // note held by the rule, 0 for none
    unsigned grownLost_ = 0, grownWatch_ = 0;   // hops without support, hops left to object
    double fadedHz_ = 0.0, fadedRms_ = 0.0, wasShownHz_ = 0.0;  // the plucked note after it has died away
    unsigned fadedHops_ = 0, swellHops_ = 0, besideHops_ = 0, thinHops_ = 0;
    double grownTop_ = 0.0, grownShare_ = 0.0;  // loudest since the pluck, best share of the held note
    double restingHz_ = 0.0;                    // the faded note during a dip below the gate
    double grownBeside_ = 1.0;                  // least that sounded beside the held note
    unsigned restHops_ = 0, sharedHops_ = 0;
    bool mayFade_ = true;
    double grownOdd_ = 0.0, grownThird_ = 0.0;  // best part of it on harmonics its octave, its twelfth lack

    CausalPitchHmm hmm_{};
    FletcherStiffStringModel fletcher_{};
    int trackedStateIdx_ = 0;
    double lastMonoHz_ = 0.0, lastTargetHz_ = 0.0, lastClarity_ = 0.0;
    int lastMatchedString_ = -1;
    std::size_t acqCount_ = 0;
    std::array<double, 4> acqBuf_{};
    unsigned repluckClampHops_ = 0;
    std::array<double, 7> pitchHist_{};
    std::size_t pitchHistCount_ = 0, pitchHistHead_ = 0;
    unsigned noteTrackHops_ = 0;
    unsigned pllCoastHops_ = 0;
    double lowPersistHz_ = 0.0;
    mutable double pendingLowPersistHz_ = 0.0;
    mutable double pendingLowPersistScore_ = 0.0;
    unsigned lowPersistHops_ = 0;
    unsigned recentTrebleHoldHops_ = 0;
    unsigned semitoneOverlapHops_ = 0;
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevTrebleCandHz_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevTrebleCandScore_{};
    std::uint64_t prevLineSeq_ = 0;
    double prevLineHz_ = 0.0, prevLineSnr_ = 0.0, prevLineCoh_ = 0.0, prevLineSharp_ = 0.0;
    double lastSlowPreLockCents_ = 0.0;
    double prevOctBaseHz_ = 0.0;
    std::array<double, 3> prevOctSh1f_{};
    std::array<double, 3> prevOctSh2f_{};
    unsigned upwardOctaveHops_ = 0;
    double upwardOctaveTargetHz_ = 0.0;
    std::array<SuppressedLegatoNote, 3> suppressedLegato_{};
    std::array<BassAntecedent, 3> bassPrior_{};
    double legatoPrevMidBaseHz_ = 0.0;
    double legatoPrevShBaseHz_ = 0.0;
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevMidStateAmp0_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevMidStateAmp1_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> maxMidStateAmp_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevShStateAmp0_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> prevShStateAmp1_{};
    std::array<double, CausalPitchHmm::kMaxVoices + 1> maxShStateAmp_{};
    unsigned legatoSwitchHops_ = 0;
    double legatoTargetHz_ = 0.0;
    std::array<unsigned, CausalPitchHmm::kMaxVoices + 1> prevTrebleAge_{};
    unsigned pegCatchupHops_ = 0;
    unsigned slowPegVotes_ = 0;
    double lastSlowPegDelta_ = 0.0;
    double lastPegSlew01_ = 0.0;
    double filtTargetHz_ = 0.0;
    KalmanOneEuroTracker monoKalman_{};
    std::array<KalmanOneEuroTracker, harmonicCount> harmKalman_{};
    std::array<Harmonic, harmonicCount> lastHarmonics_{};

    Spectrum overlapMiddle_{middleSize}, overlapLong_{longSize};
    TrebleHarmonicSidecar trebleSidecar_{};
    NsdfDetector overlapMidNsdf_{middleSize};
    Spectrum subSpec1024_{1024}, subSpec2048_{2048};
    NsdfDetector nsdf_{longSize};
    NsdfDetector subNsdf_{2048};
    LockInStrobeBank lockIn_{};

    // Last consistent published line. Independent of the note selector.
    struct DecayTrack {
        double hz = 0.0, peak = 0.0, reference = 0.0;
        unsigned locked = 0, recovered = 0;
        bool overtone = false;
        std::array<double, harmonicCount> phase{};
    } decay_{};
    void measureDecay(Frame& frame, const HopEvidence& hop) noexcept;

    // Separate phase bank for output corrections. Never feeds the pitch tracker.
    LockInStrobeBank recoveredBank_{};
    std::uint64_t recoveredSequence_ = 0;
    double recoveredHz_ = 0.0, recoveredTarget_ = 0.0;

    // Two independently observed sides of an envelope dip, for output only.
    double postDipHz_ = 0.0;
    unsigned postDipAge_ = 0;
};

}  // namespace model110::detail
