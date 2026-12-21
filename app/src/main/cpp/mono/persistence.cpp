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
                    // A tone at a multiple of 25 or 30 Hz repeats at the
                    // mains lag too. Verify a full cycle of the candidate
                    // itself and reject measurable supply-frequency energy.
                    // Near twice the mains frequency require 2f and 3f.
                    if (c.hz >= 90.0) {
                        const double root = hop.peaks.cleanAmpNearHz(c.hz);
                        const bool supported = c.hz >= 2.4 * line ||
                            (hop.peaks.cleanAmpNearHz(c.hz * 2.0) >= 0.10 * root &&
                             hop.peaks.cleanAmpNearHz(c.hz * 3.0) >= 0.06 * root);
                        if (supported && root >= 0.60 * hop.peaks.strongest &&
                            hop.peaks.cleanAmpNearHz(line) < 0.10 * root &&
                            repeatingLineWave(2.0 * c.hz)) continue;
                    }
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

    // A sudden increase of an even partial can temporarily remove the
    // fundamental from the main scorer. Keep it eligible only while the
    // short spectrum independently resolves coherent 1f, 3f and 2f or 4f
    // at the same spacing, without evidence for a separate octave attack.
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        hop.shortTreblePeaks && hmm_.isVoiced() && hmm_.voicedHops_ >= 7 &&
        hmm_.activeHz_ > 575.0 && hmm_.activeHz_ <= 1150.0 && hop.liveOctaveUpHz <= 0.0 &&
        !hop.stateObs[static_cast<std::size_t>(hmm_.activeState_)].valid) {
        const auto& sh = *hop.shortTreblePeaks;
        const auto* root = nearestPeak(sh, hmm_.activeHz_, hmm_.activeHz_ * 0.008);
        if (root && root->snr >= 7.0 && root->sharpness >= 0.66 && root->coherence >= 0.80 &&
            root->amplitude >= std::max(hop.baseGate * 1.5, sh.strongest * 0.15) &&
            sh.strongest >= root->amplitude * 1.8) {
            const auto present = [&](int order, double ratio) noexcept {
                const double freq = root->hz * order;
                const auto* line = nearestPeak(sh, freq, freq * 0.002);
                return line && line->snr >= 4.0 && line->sharpness >= 0.60 &&
                    line->coherence >= 0.72 && line->amplitude >= root->amplitude * ratio;
            };
            if (present(3, 0.04) && (present(2, 1.8) || present(4, 1.8))) {
                const auto idx = static_cast<std::size_t>(hmm_.activeState_);
                hop.stateObs[idx] = SwipeCandidate{true, hmm_.activeState_, hmm_.activeMatchedStr_,
                    root->hz, hmm_.activeTargetHz_, 2.05, root->coherence, 0.65};
                hop.fromShortTreble[idx] = true;
                hop.fromSubBass[idx] = false;
            }
        }
    }

    // A promoted mid or long window can reintroduce the old root.
    // Discard that observation only after scoring the octave attack.
    if (hop.liveOctaveUpHz > 0.0 && legatoSwitchHops_ > 0 && hmm_.isVoiced() &&
        CausalPitchHmm::isUpperIntegerOvertone(hop.liveOctaveUpHz, hmm_.activeHz_)) {
        for (const auto& c : hop.stateObs) {
            if (c.valid && c.score >= 1.96 && std::abs(cents(c.hz, hop.liveOctaveUpHz)) <= 18.0) {
                hop.stateObs[static_cast<std::size_t>(hmm_.activeState_)] = {};
                break;
            }
        }
    }

    // After an octave transition, the slower window can still favor
    // the previous note. Require renewed energy at its own fundamental
    // before it displaces a still-supported upper note.
    if (hop.chromaticMode && ctx_.config_.inputProfile == InputProfile::mic &&
        hop.shortTreblePeaks && hmm_.isVoiced() && hmm_.activeHz_ > 1150.0 &&
        hmm_.prevNoteHops_ >= 48 && hmm_.prevNoteHz_ > 575.0 && hmm_.prevNoteHz_ <= 1150.0 &&
        (std::abs(cents(hmm_.activeHz_, 2.0 * hmm_.prevNoteHz_)) <= 45.0 ||
         std::abs(cents(hmm_.activeHz_, 4.0 * hmm_.prevNoteHz_)) <= 45.0)) {
        const auto& sh = *hop.shortTreblePeaks;
        const double old = sh.cleanAmpNearHz(hmm_.prevNoteHz_);
        if (sh.cleanAmpNearHz(hmm_.activeHz_) > std::max(old * 0.18, hop.baseGate * 0.6) &&
            old <= hop.peaks.cleanAmpNearHz(hmm_.prevNoteHz_) * 1.5) {
            const auto hasLine = [&](double hz) noexcept {
                const auto* pk = nearestPeak(sh, hz, std::max(sh.bin, hz * 0.018));
                return pk && pk->snr >= 3.5 && pk->sharpness >= 0.45 && pk->coherence >= 0.55 &&
                    pk->amplitude >= old * 0.12;
            };
            for (auto& c : hop.stateObs) {
                if (!c.valid) continue;
                // Reject a half-frequency alias of the tail only if the
                // new lower candidate lacks its own fundamental and 3f.
                const bool alias = std::abs(cents(c.hz * 2.0, hmm_.prevNoteHz_)) < 45.0 &&
                    !hasLine(c.hz) && !hasLine(c.hz * 3.0);
                if (alias || std::abs(cents(c.hz, hmm_.prevNoteHz_)) < 45.0) c = {};
            }
        }
    }
}

}  // namespace model110::detail
