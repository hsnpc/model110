#include "device_trace.hpp"
#include <atomic>
#include <chrono>
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>
#include <vector>

namespace model110::device_trace {
namespace {

using Clock = std::chrono::steady_clock;
constexpr std::size_t capacity = 4096;
struct Event {
    char kind = 'P';
    std::uint64_t sequence = 0;
    std::int64_t us = 0;
    std::uint64_t input = 0, center = 0, queued = 0, dropped = 0;
    int device = 0, rate = 0;
    double gain = 0, peakDb = 0, rmsDb = 0;
    int status = 0;
    double hz = 0, target = 0, cents = 0, clarity = 0;
    double partial[4]{}, confidence[4]{};
    double jsMs = 0, display = 0, readout = 0;
    std::uint64_t acceptedSequence = 0;
    int bandSource = 0;
    double bandSpeed = 0;
};

// The control command owns allocation and formatting. No audio callback uses this lock.
std::mutex guard;
std::vector<Event> events;
std::size_t count = 0;
Clock::time_point origin;
std::atomic<int> session{0};
int serial = 0;
int deviceId = 0, sampleRate = 0;
thread_local float gain = 0;

bool append(int token, Event& event) noexcept {
    const std::lock_guard<std::mutex> lock(guard);
    if (token == 0 || token != session.load()) return false;
    event.us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - origin).count();
    event.device = deviceId;
    event.rate = sampleRate;
    events[count++ % capacity] = event;
    return true;
}

}  // namespace

std::string control(Command command) {
    std::vector<Event> snapshot;
    std::size_t total;
    {
        const std::lock_guard<std::mutex> lock(guard);
        session.store(0);
        total = count;
        snapshot.swap(events);
        count = 0;
        if (command == Command::start) {
            events.resize(capacity);
            origin = Clock::now();
            serial = serial == 2147483647 ? 1 : serial + 1;
            session.store(serial);
            return "MODEL110 started\n";
        }
    }
    if (command != Command::dump) return "MODEL110 cleared\n";
    std::ostringstream out;
    out.imbue(std::locale::classic());
    const std::size_t first = total > capacity ? total - capacity : 0;
    out << "MODEL110 total=" << total << " overwritten=" << first << '\n'
        << "stage,us,seq,input,center,queued,dropped,device,rate,gain,peak_db,rms_db,status,"
           "hz,target,cents,clarity,h1,c1,h2,c2,h3,c3,h4,c4,js_ms,display_c,readout_c,accepted_seq,band1_source,band1_bps\n"
        << std::setprecision(10);
    for (std::size_t i = first; i < total; ++i) {
        const Event& e = snapshot[i % capacity];
        out << e.kind << ',' << e.us << ',' << e.sequence << ',' << e.input << ',' << e.center
            << ',' << e.queued << ',' << e.dropped << ',' << e.device << ',' << e.rate << ','
            << e.gain << ',' << e.peakDb << ',' << e.rmsDb << ',' << e.status << ',' << e.hz
            << ',' << e.target << ',' << e.cents << ',' << e.clarity;
        for (int h = 0; h < 4; ++h) out << ',' << e.partial[h] << ',' << e.confidence[h];
        out << ',' << e.jsMs << ',' << e.display << ',' << e.readout
            << ',' << e.acceptedSequence << ',' << e.bandSource << ',' << e.bandSpeed << '\n';
    }
    out << "MODEL110 end\n";
    return out.str();
}

void route(int device, int rate) noexcept {
    const std::lock_guard<std::mutex> lock(guard);
    deviceId = device;
    sampleRate = rate;
}

void batchGain(float current) noexcept {
    gain = current;
}

void frame(const Frame& f, bool published, std::size_t queued, std::uint64_t dropped) noexcept {
    const int token = session.load();
    if (!token || f.activeMode != Mode::mono) return;
    Event e;
    e.kind = published ? 'P' : 'H';
    e.sequence = f.sequence;
    e.input = f.inputSamples;
    e.center = f.centerSample;
    e.queued = queued;
    e.dropped = dropped;
    e.gain = gain;
    e.peakDb = f.peakDbfs;
    e.rmsDb = f.rmsDbfs;
    e.status = f.muted ? -1 : static_cast<int>(f.mono.detection);
    e.hz = f.mono.hz;
    e.target = f.mono.targetHz;
    e.cents = f.mono.cents;
    e.clarity = f.clarity;
    for (int h = 0; h < 4; ++h) {
        e.partial[h] = f.harmonics[h].hz;
        e.confidence[h] = f.harmonics[h].confidence;
    }
    append(token, e);
}

int poll(const Frame& f) noexcept {
    const int token = session.load();
    if (!token || f.activeMode != Mode::mono) return 0;
    Event e;
    e.kind = 'J';
    e.sequence = f.sequence;
    e.input = f.inputSamples;
    e.hz = f.mono.hz;
    return append(token, e) ? token : 0;
}

void web(int token, std::uint64_t sequence, int stage, double jsMs, bool visible,
         double hz, double targetHz, double cents, double displayCents, double readoutCents,
         std::uint64_t acceptedSequence, int bandSource, double bandSpeed) noexcept {
    if (stage < 0 || stage > 4 || !token || token != session.load()) return;
    Event e;
    e.kind = "AMDBR"[stage];  // accepted, missing, debounce, muted, rendered
    e.sequence = sequence;
    e.jsMs = jsMs;
    e.status = visible;
    e.hz = hz;
    e.target = targetHz;
    e.cents = cents;
    e.display = displayCents;
    e.readout = readoutCents;
    e.acceptedSequence = acceptedSequence;
    if (stage == 4) {
        e.bandSource = bandSource;
        e.bandSpeed = bandSpeed;
    }
    append(token, e);
}

}  // namespace model110::device_trace
