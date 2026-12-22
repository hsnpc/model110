#pragma once

#include "tuner.hpp"
#include <string>

namespace model110::device_trace {

// Only linked into Android Debug. No PCM, strings from the UI or device names.
enum class Command { clear, start, dump };
std::string control(Command command);
void route(int device, int sampleRate) noexcept;
void batchGain(float gain) noexcept;
void frame(const Frame& f, bool published, std::size_t queued, std::uint64_t dropped) noexcept;
int poll(const Frame& f) noexcept;
void web(int session, std::uint64_t sequence, int stage, double jsMs, bool visible,
         double hz, double targetHz, double cents, double displayCents, double readoutCents,
         std::uint64_t acceptedSequence = 0, int bandSource = 0, double bandSpeed = 0.0) noexcept;

}  // namespace model110::device_trace
