#pragma once

#include "poly/ear.hpp"

namespace model110::detail {

// The ear of the crowd: how believable it is that a tone sounds beside the accepted
// ones. It goes by the sound itself, the room with it, whether a line was picked there
// or not. Around every harmonic it sees three looks (the one it is asked about, the
// last 0.68 seconds, the last 0.15), what was there before the last strike, and what
// stands half and a third of the way to the harmonics beside it, where a lower tone
// would have lines of its own; all in decibels beside the tone's strongest line. It is
// told whose harmonic it is as well, how loud that tone is and what it is likely to
// sound there. One small net reads every harmonic, the same for all but for a bias; a
// second one weighs what was read, together with what Ear::describe says of the tone
// as a whole. All of it is relative to the tone, so every pitch is measured alike. It
// was taught at 12 kHz, where a place of the spectrum is 1.46 Hz wide.
class Reader {
public:
    static constexpr std::size_t orders = Ear::orders, seen = 41, whole = Ear::extras;      // harmonics; what is seen of each; what is said of the tone

    explicit Reader(std::size_t bins);          // how many places the looks have, the long one twice as many
    void lookAround(const std::vector<float>& slow, const std::vector<float>& brief, double binHz, double upperHz) noexcept;     // once per hop: the long look, twice as fine as the others, and the last moments
    void look(const std::vector<float>& now, const std::vector<float>& before, double binHz, double upperHz) noexcept;           // the look the tones are asked about, and the one before the last strike
    double belief(const Score& x, const Note& n, const Ear::Others& others, std::size_t count, const Ear::Input& in) const noexcept;     // log odds; in: what Ear::describe says

private:
    std::vector<float> now_, slow_, brief_, before_;     // loudness: 60 dB are 1 (Ear, whose word is taken for what the others sound: 40)
};

}  // namespace model110::detail
