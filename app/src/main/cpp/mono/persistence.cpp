#include "mono/mono_engine.hpp"

namespace model110::detail {

void MonoEngine::updatePersistence(HopEvidence& hop) {
    // Do not let the faster short window acquire an overtone before
    // the low-frequency window has enough cycles to score its true root.
    if (hop.shortLadderHz > 0.0 && !hmm_.isVoiced()) {
        for (auto& c : hop.stateObs) {
            if (c.valid && CausalPitchHmm::isUpperIntegerOvertone(c.hz, hop.shortLadderHz))
                c = SwipeCandidate{};
        }
    }

    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic && hop.shortTreblePeaks) {
        const double anchor = hmm_.isVoiced() ? hmm_.activeHz_ :
            (recentTrebleHoldHops_ > 0 && hmm_.releaseAnchorHops_ >= 48u ? hmm_.releaseAnchorHz_ : 0.0);
        if (anchor >= 880.0) {
            const auto& pf = *hop.shortTreblePeaks;
            const auto* pk = nearestPeak(pf, anchor, std::max(pf.bin * 1.5, anchor * 0.022));
            if (pk && pk->snr >= 5.0 && pk->amplitude >= hop.baseGate * 0.14) {
                for (auto& c : hop.stateObs) {
                    if (!c.valid || c.hz >= 0.75 * anchor) continue;
                    const bool subharmonic = CausalPitchHmm::isUpperIntegerOvertone(pk->hz, c.hz) &&
                        !hasIndependentLowerNote(pf, c.hz, *pk);
                    // A weak sympathetic line is not a fresh, lower
                    // pluck. The normal idle gate or an independently
                    // resolved series can establish the new note.
                    const bool weakTail = !hop.strongMode && hop.shortLadderHz <= 0.0 &&
                        pf.cleanAmpNearHz(c.hz) < hop.baseGate * 0.90 &&
                        pf.bandCleanRms(c.hz * 0.96, c.hz * 1.04) < hop.baseGate * 0.90;
                    if (subharmonic || weakTail) c = SwipeCandidate{};
                }
            }
        }
    }

    const bool checkStationaryMains = hop.chromaticMode && !hmm_.isVoiced() &&
        (ctx_.config_.inputProfile == InputProfile::mic || hop.peaks.rawSpectralRms < 0.038);
    if (checkStationaryMains) {
        for (double line : {50.0, 60.0}) {
            if (!repeatingLineWave(line)) continue;
            for (auto& c : hop.stateObs) {
                if (!c.valid || c.hz > 720.0) continue;
                const double ratio2 = 2.0 * c.hz / line;
                const double ratio3 = 3.0 * c.hz / line;
                if (std::abs(ratio2 - std::round(ratio2)) < 0.042 ||
                    (c.hz < line && std::abs(ratio3 - std::round(ratio3)) < 0.042)) {
                    c = {};
                }
            }
        }
    }

    // Advance multi-frame <74.8 Hz harmonic-period persistence once per hop
    if (pendingLowPersistHz_ > 0.0) {
        if (lowPersistHz_ > 0.0 && std::abs(cents(pendingLowPersistHz_, lowPersistHz_)) <= 20.0) {
            if (lowPersistHops_ < 100u) ++lowPersistHops_;
            lowPersistHz_ = 0.5 * lowPersistHz_ + 0.5 * pendingLowPersistHz_;
        } else {
            lowPersistHz_ = pendingLowPersistHz_;
            lowPersistHops_ = 1u;
        }
    } else if (!hmm_.isVoiced()) {
        lowPersistHz_ = 0.0;
        lowPersistHops_ = 0u;
    }

    // Buffer the highest-scoring pre-lock observation (not the lowest occupied MIDI state index!)
    if (!hmm_.isVoiced()) {
        const auto best = std::max_element(hop.stateObs.begin() + 1, hop.stateObs.begin() + hop.nActiveVoices + 1,
            [](const SwipeCandidate& a, const SwipeCandidate& b) { return a.score < b.score; });
        if (!best->valid || (acqCount_ > 0 && std::abs(cents(best->hz, acqBuf_[acqCount_ - 1])) > 18.0)) {
            acqCount_ = 0;
        }
        if (best->valid) {
            if (acqCount_ == acqBuf_.size()) {
                std::move(acqBuf_.begin() + 1, acqBuf_.end(), acqBuf_.begin());
                --acqCount_;
            }
            acqBuf_[acqCount_++] = best->hz;
        }
    }

    // Carrier-Tracking PLL Sustain Coasting & Live Peg-Turn Observation Injection:
    // Once a note has been verified by multi-harmonic SWIPE'+HMM (>=4 hops), allow high-coherence narrowband
    // PLL tracks (even a single surviving 2f or 3f partial!) to sustain the note and glide smoothly across
    // chromatic semitones while turning the peg, yielding immediately if a fresh pluck onset excites another string!
    const unsigned maxPllCoastHops = hop.strongMode ? 132u : 265u;
    if (hmm_.isVoiced() && hmm_.voicedHops_ >= 4 && !hop.inAttackBlank && !hop.hardPluckOnset && !hop.onsetActive &&
        hop.pllSteppedPreHmm && hop.prePllConf >= (hop.strongMode ? 0.46 : 0.50) && hop.prePllF0 >= hop.lowerHz && hop.prePllF0 <= hop.upperHz &&
        !lockIn_.hasPartialSurge() && pllCoastHops_ < maxPllCoastHops) {
        bool strongCompetingNewNote = false;
        const double compThresh = hop.strongMode ? 1.62 : 1.45;
        for (int s = 1; s <= hop.nActiveVoices; ++s) {
            const auto& c = hop.stateObs[static_cast<std::size_t>(s)];
            if (c.valid && std::abs(cents(c.hz, hop.prePllF0)) > ((hop.onsetActive || semitoneOverlapHops_ > 0) ? 62.0 : 85.0) && c.score >= compThresh) {
                if (CausalPitchHmm::isUpperIntegerOvertone(c.hz, hop.prePllF0)) continue;
                strongCompetingNewNote = true;
                break;
            }
        }
        if (!strongCompetingNewNote) {
            double coastTarget = 0.0;
            int coastStr = -1;
            if (resolveMonoTarget(hop.prePllF0, coastTarget, coastStr)) {
                const int coastState = resolveHmmStateIndex(hop.prePllF0, coastStr);
                const bool validTrackStep = (coastState == hmm_.activeState_) ||
                    (hop.chromaticMode && std::abs(coastState - hmm_.activeState_) <= 1);
                if (validTrackStep && coastState >= 1 && coastState <= CausalPitchHmm::kMaxVoices) {
                    auto& slot = hop.stateObs[static_cast<std::size_t>(coastState)];
                    const double selfHoldThresh = hop.strongMode ? 1.25 : 1.10;
                    if (slot.valid && slot.score >= selfHoldThresh) {
                        pllCoastHops_ = 0;
                    } else {
                        ++pllCoastHops_;
                        double coastHz = hop.prePllF0;
                        if (lastMonoHz_ > 0.0 && hop.prePllTracks <= 2) {
                            const double maxStepC = (lockIn_.pegSlewStrength() >= 0.35)
                                ? 16.0
                                : ((pllCoastHops_ <= 3) ? 1.10 : 2.85);
                            const double dcCoast = std::clamp(cents(hop.prePllF0, lastMonoHz_), -maxStepC, maxStepC);
                            coastHz = lastMonoHz_ * std::exp2(dcCoast / 1200.0);
                        }
                        slot.valid = true;
                        slot.stateIdx = coastState;
                        slot.matchedString = coastStr;
                        slot.hz = coastHz;
                        slot.targetHz = coastTarget;
                        slot.score = std::max(slot.score, (hop.strongMode ? 1.22 : 1.08) + 0.65 * hop.prePllConf);
                        slot.clarity = std::max(slot.clarity, hop.prePllConf);
                        slot.snrProm = std::max(slot.snrProm, std::clamp(0.22 + 0.68 * hop.prePllConf * hop.prePllConf, 0.12, 0.88));
                    }
                }
            }
        }
    }
}

}  // namespace model110::detail
