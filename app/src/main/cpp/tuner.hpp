#ifndef MODEL110_TUNER_HPP
#define MODEL110_TUNER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace model110 {

inline constexpr std::size_t maxPolyStrings = 8;
inline constexpr std::size_t maxStrings = maxPolyStrings;  // Alias kept for source compatibility.
inline constexpr std::size_t maxMonoStrings = 49;          // Supports harp, gayageum, and custom presets in MONO.
inline constexpr std::size_t harmonicCount = 4;

inline constexpr double minReferenceHz = 380.0;
inline constexpr double maxReferenceHz = 500.0;
// MONO includes C0 - 56c at A4 = 390 Hz and C8 + 56c at A4 = 490 Hz.
// These are physical limits. Automatic targets also follow the live reference.
inline constexpr double minAnalysisHz = 13.5;
inline constexpr double maxAnalysisHz = 4900.0;
inline constexpr double minPolyAnalysisHz = 16.0;
inline constexpr double maxPolyAnalysisHz = 4800.0;

enum class Mode { mono, poly };
enum class Detection { missing, tracked, ambiguous };
enum class InputProfile {
    mic,     // Phone or room mic. POLY: stronger missing-1f recovery + room-multipath damping.
    pickup   // Piezo clip, magnetic pickup, or USB-C Hi-Z interface. POLY: tighter floor.
};
enum class NoiseSuppression {
    standard,  // MONO: a steady tone may be shown until something is played.
               // POLY: adaptive per-bin stationary hum/fan whitening (auto-bypasses in quiet rooms / piezo).
    strong     // MONO: out of silence only a strike brings a note, never a hum that comes by itself.
               // POLY: aggressive spectral whitening + +6 dB relative gate offset for loud fan/AC environments.
};
enum class ResponseMode {  // Read from the settings, used by neither mode.
    fast,      // Direct response (~55 ms): raw vibrato, bends, and bridge saddle intonation.
    standard,  // Balanced continuous 2-pole lock-in response (~175 ms, default).
    stable     // Deep continuous 2-pole lock-in stabilization (~430 ms, smooth vibrato/multipath average).
};

struct Config {
    int sampleRate = 48000;
    Mode mode = Mode::mono;
    InputProfile inputProfile = InputProfile::mic;
    NoiseSuppression noiseSuppression = NoiseSuppression::standard;
    ResponseMode responseMode = ResponseMode::standard;
    // UI exposes 390.0..490.0 Hz; engine accepts 380.0..500.0 Hz to guard float boundary rounding.
    double referenceHz = 440.0;
    double gateDbfs = -66.0;
    // Manual note/string lock target in Hz for MONO (0.0 = unlocked).
    double lockedTargetHz = 0.0;
    // Maximum capture distance in cents when snapping MONO to targetsHz/lockedTargetHz (0.0 = unlimited).
    double monoSnapRangeCents = 0.0;
    // Physical string order with A4, semitone shifts, and temperament/sweetener offsets applied.
    // POLY requires 2..8 strings; MONO accepts 0 (chromatic) or 1..49 strings (preset snap).
    std::array<double, maxMonoStrings> targetsHz{};
    std::size_t stringCount = 0;
};

struct Pitch {
    Detection detection = Detection::missing;
    double targetHz = 0.0;
    double hz = 0.0;
    double cents = 0.0;
};

struct Harmonic {
    Detection detection = Detection::missing;
    unsigned order = 0;       // 1..4 (1f, 2f, 3f, 4f)
    double targetHz = 0.0;    // order * mono.targetHz
    double hz = 0.0;          // Measured partial frequency in Hz
    double cents = 0.0;       // Deviation from ideal integer multiple (reflects string inharmonicity)
    double amplitude = 0.0;   // Linear partial amplitude for strobe ring intensity
    double confidence = 0.0;  // How clearly it stands above noise and room, in [0.0, 1.0]
};

struct Frame {
    std::uint64_t sequence = 0;      // Monotonic frame counter since construction or reset.
    // Positions count input PCM samples since this engine was constructed or reset.
    std::uint64_t inputSamples = 0;  // Samples consumed when this result became available.
    std::uint64_t centerSample = 0;  // Center of the analysis window, corrected for filter delay.
    std::size_t windowSamples = 0;   // Zero when there was insufficient history.
    double rms = 0.0;
    double rmsDbfs = -120.0;         // Input hop RMS level in dBFS.
    double peakDbfs = -120.0;        // Input hop peak level in dBFS (for input level meter).
    double clarity = 0.0;            // Tone periodicity / lock-in confidence in [0.0, 1.0].
    bool clipped = false;            // True if any raw sample in this hop reached >= 0.999 FS.
    bool muted = false;              // True while stomp mute is engaged (ring buffer stays warm).
    Mode mode = Mode::mono;          // Configured mode (mono or poly).
    Mode activeMode = Mode::mono;    // Resolved frame mode (always mono or poly).
    int matchedString = -1;          // 0..stringCount-1 when MONO matched/locked to a string; -1 in chromatic.
    Pitch mono{};
    std::array<Harmonic, harmonicCount> harmonics{};
    std::array<Pitch, maxPolyStrings> strings{};
    std::size_t stringCount = 0;
};

class Tuner {
public:
    explicit Tuner(Config config);
    ~Tuner();

    Tuner(const Tuner&) = delete;
    Tuner& operator=(const Tuner&) = delete;

    using Receiver = std::function<void(const Frame&)>;
    using FrameCallback = void (*)(const Frame&, void* userData);

    // Run on an analysis thread. Emits synchronously for each hop.
    void push(const float* pcm, std::size_t count, const Receiver& receive);
    // Zero-allocation fast path for real-time DSP worker threads.
    void push(const float* pcm, std::size_t count, FrameCallback callback, void* userData);

    // Seamless live reconfiguration: keeps the 16,384-sample ring buffer, phase-vocoder
    // history, and unchanged string harmonic profiles intact whenever sampleRate is unchanged.
    void updateConfig(Config config);
    const Config& config() const noexcept;

    // Stomp mute keeps the PCM ring buffer warm so un-muting locks in a single hop (<24 ms).
    void setMuted(bool muted) noexcept;
    bool isMuted() const noexcept;

    void reset();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

// Lock-free 3-thread bridge for Android (Oboe audio callback -> DSP worker -> 60 Hz JNI UI poll).
// Audio callback methods and UI readLatestFrame() are wait-free, allocation-free, and noexcept.
class RealtimeTuner {
public:
    explicit RealtimeTuner(Config config);
    ~RealtimeTuner();

    RealtimeTuner(const RealtimeTuner&) = delete;
    RealtimeTuner& operator=(const RealtimeTuner&) = delete;

    // 1. Audio Callback Thread (Oboe onAudioReady): wait-free SPSC ring push, 1-based selectedChannel.
    std::size_t writeAudioFloat(const float* interleavedPcm, std::size_t frames,
                                int channels = 1, int selectedChannel = 1) noexcept;
    std::size_t writeAudioInt16(const std::int16_t* interleavedPcm, std::size_t frames,
                                int channels = 1, int selectedChannel = 1) noexcept;

    // 2. DSP Worker Thread: applies pending config/mute/reset and analyses queued PCM samples.
    std::size_t processAvailable(std::size_t maxSamples = 4096);

    // 3. UI / Control Thread (Android JNI @ 60 Hz): lock-free config push & SeqLock frame pull.
    void updateConfig(Config config);
    void setMuted(bool muted) noexcept;
    bool isMuted() const noexcept;
    void requestReset() noexcept;

    bool readLatestFrame(Frame& out) const noexcept;
    std::size_t queuedSamples() const noexcept;
    std::uint64_t droppedSamples() const noexcept;

private:
    class BridgeImpl;
    std::unique_ptr<BridgeImpl> bridge_;
};

}  // namespace model110
#endif
