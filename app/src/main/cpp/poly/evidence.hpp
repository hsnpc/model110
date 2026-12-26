#pragma once

#include "dsp/common.hpp"

namespace model110::detail {

// How well a set of strings explains the lines of a sound, by one walk up the
// spectrum. Every string expects its harmonics where its stiffness puts them and
// about as loud as the one before; what it finds corrects what it expects next.
// A line may belong to one of the strings or to nobody; a harmonic that is not
// there costs the more, the louder it was expected.
class Evidence {
public:
    static constexpr std::size_t most = 128, strings = 10;
    struct String { double hz = 0.0, stiff = 0.0, doubt = 0.0; };            // doubt: of the stiffness
    struct Reading { double cents = 0.0, unsure = 0.0, lines = 0.0, loud = 0.0; };   // beside where it started; how many lines are its own; how loud

    // now: magnitudes of a look of so many seconds; noise: that of now; old: what was there anyway
    void listen(const std::vector<float>& now, const std::vector<float>& noise, const std::vector<float>& old, double binHz, double seconds) noexcept;
    // log odds of these strings against nobody
    double of(const String* s, std::size_t n, Reading* out = nullptr) const noexcept;
    std::size_t lines() const noexcept { return count_; }

private:
    std::array<double, most> hz_{}, size_{}, nobody_{};  // of every line: where, how loud (dB below the strongest), how likely by itself
    std::size_t count_ = 0;
    std::vector<float> hidden_;                           // dB: how loud a line could be there without being seen
    double bin_ = 1.0, seconds_ = 0.34, top_ = 0.0;
};

}  // namespace model110::detail
