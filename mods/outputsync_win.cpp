// outputsync, Windows: rekordbox's own two-device combiner. With PC MASTER OUT and a controller rekordbox knows as a
// "mix device" (DDJ-FLX4, DDJ-400, ... : DeviceDefs::getMixDeviceTargetIndex; not the XDJ-AERO), it plays to two devices
// at once: the controller (WASAPI exclusive for a Pioneer class-compliant unit such as the FLX4, else its ASIO driver;
// the headphones) and the PC's speakers (Windows Audio, shared mode; the master). It combines them in its own
// rb::AudioIODeviceCombiner, a Windows-only class: its thread runs the engine and queues each device's share of the
// block; each device's own thread takes it out in DeviceWrapper::audioDeviceIOCallbackWithContext (one wrapper per
// device). That callback is replaced here (a vtable slot): after rekordbox's copy, the quicker device's channels go
// through a ring buffer that delays them, and the metronome adds its clicks. Which device is the controller: the
// wrapper's flag (+0x30, set by addDevice for the second device, the unit). Latencies: what each device reports
// (getOutputLatencyInSamples: rekordbox's WASAPI code from IAudioClient::GetStreamLatency plus its buffer, ASIO from
// the driver). Bluetooth speakers are usually later than Windows says: set outputsync_ms by ear.
// Not here (macOS only): the row on rekordbox's own Preferences page (the platendoos Preferences window shows the
// settings on rekordbox's Audio page instead), drift compensation, the clocks log, Refresh audio devices.
// Addresses and fields: tools/win/verify/rekordbox-<build>.add (7.2.20, 7.3.0), outputsync.out.json (7.2.19: not yet).
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "outputsync.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace rbm;
using namespace outputsync;

// rekordbox's combiner (Windows-only classes: the names are the Itanium spelling of their RTTI names, as the table
// names them). The wrapper's vtable, its IO callback (found in that vtable by its address: slot 1), the combiner's
// getOutputLatencyInSamples and addDevice (which the fields are read from).
static const Addr A_wrapperVt{"__ZTVN2rb21AudioIODeviceCombiner13DeviceWrapperE", 0x10};
#define WRAPPER_IO "__ZN2rb21AudioIODeviceCombiner13DeviceWrapper32audioDeviceIOCallbackWithContextEPKPKfiPKPfiiRKN4juce28AudioIODeviceCallbackContextE"
static const Addr A_wrapperIO{WRAPPER_IO};
#define COMBINER_LATENCY "__ZN2rb21AudioIODeviceCombiner25getOutputLatencyInSamplesEv"
#define COMBINER_ADD "__ZN2rb21AudioIODeviceCombiner9addDeviceEPN4juce13AudioIODeviceEb"
static const Offset O_combiner{0x10, WRAPPER_IO, "win:combiner", 0};          // the wrapper's combiner ("mov r10,[rcx+0x10]")
static const Offset O_rate{0x268, WRAPPER_IO, "win:combiner rate", 0};        // the combiner's sample rate (double)
static const Offset O_device{0x18, COMBINER_LATENCY, "win:device", 0};        // the wrapper's device
static const Offset O_latencySlot{0xa0, COMBINER_LATENCY, "win:device latency slot", 0};  // getOutputLatencyInSamples
static const Offset O_unit{0x30, COMBINER_ADD, "win:unit", 0};                // set for the controller (bool)

// MSVC RTTI: an object's class name (".?AV..."), read without allocating (the audio thread).
static const char* rttiName(const void* o) {
    if (!o) return "";
    const void* vt = *(void* const*)o;
    if (!vt) return "";
    const uint32_t* col = (const uint32_t*)((void* const*)vt)[-1];
    if (!col || col[0] != 1) return "";
    const char* base = (const char*)col - col[5];
    return base + col[3] + 16;
}
static const char kWrapperClass[] = ".?AUDeviceWrapper@AudioIODeviceCombiner@rb@@";
static const char kCombinerClass[] = ".?AVAudioIODeviceCombiner@rb@@";
static const char kWasapiClass[] = ".?AVWASAPIAudioIODevice@WasapiClasses@rb@@";
static const char kAsioClass[] = ".?AVASIOAudioIODevice@rb@@";

static double g_qpcToSec;
static double qpcNow() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * g_qpcToSec;
}

// The devices whose wrapper callback ran (the audio threads fill these in; the main thread makes the plan from them
// and frees the slots of devices gone quiet). Only values: the main thread never touches rekordbox's objects.
namespace {
struct Seen {
    std::atomic<void*> key{nullptr};  // the DeviceWrapper
    std::atomic<double> last{0};      // QPC seconds of its latest callback
    std::atomic<int> channels{0};
    std::atomic<int> latency{0};      // frames, as the device reports
    std::atomic<double> rate{0};
    std::atomic<int> unit{0};         // 1: the controller (the headphones), 0: the PC's speakers
    std::atomic<int> asio{0};
};
// One device's delay: its channels go through a ring (planar: one second and a block's room per channel). Made on
// the main thread; the audio thread only reads it, except for its own write position and clock. Every block goes
// through the ring, so the delay can change in place (the slider) without a gap: only the read point moves.
struct DevicePlan {
    void* key = nullptr;
    double rate = 0;
    int channels = 0;
    int size = 0;                 // frames per channel in the ring
    volatile int delay = 0;       // frames; the main thread changes it in place
    std::vector<float> ring;
    int pos = 0;                  // audio thread: write index
    double clockAt = 0;           // audio thread: the metronome's clock for this device (QPC seconds at frame 0 of the
    long long clockFrames = -1;   // ...block clockFrames frames ago), steered slowly towards the callbacks' times
};
struct Plan {
    std::vector<DevicePlan> devices;
    std::string desc, layout;
};
}  // namespace

static Seen g_seen[4];
static std::atomic<Plan*> g_plan{nullptr};
static std::atomic<int> g_inUse;
static std::atomic<int> g_badClass;  // a wrapper whose combiner or device isn't of the classes expected: 1 combiner, 2 device

typedef void (*WrapperIO)(void*, const float* const*, int, float* const*, int, int, const void*);
static WrapperIO g_origIO;

// The metronome: a click every half second on every output, timed by the moment the device asks for the block (QPC),
// before the delay. Each device counts its own frames from there, steered slowly towards the callbacks' times so the
// clicks keep an even spacing though the callbacks come irregularly.
static void addClicks(DevicePlan& d, float* const* out, int channels, int frames, double now) {
    if (d.rate <= 0) return;
    double expected = d.clockAt + (double)d.clockFrames / d.rate;
    double err = now - expected;
    if (d.clockFrames < 0 || fabs(err) > 0.05) d.clockAt = now, d.clockFrames = 0, err = 0;
    d.clockAt += err * 0.02;
    double t0 = d.clockAt + (double)d.clockFrames / d.rate;
    for (int f = 0; f < frames; f++) {
        float v = clickAt(t0 + f / d.rate);
        if (v == 0) continue;
        for (int c = 0; c < channels; c++)
            if (out[c]) out[c][f] += v;
    }
    d.clockFrames += frames;
}

// Each block: written into the ring, and the ring's frames from `delay` ago taken out instead.
static void delayBlock(DevicePlan& d, float* const* out, int channels, int frames) {
    int size = d.size, delay = d.delay;
    if (d.ring.empty() || channels != d.channels || frames + delay > size) return;  // (a block larger than the room made)
    for (int c = 0; c < channels; c++) {
        float* io = out[c];
        if (!io) continue;
        float* ring = &d.ring[(size_t)c * size];
        int w = d.pos, r = (d.pos + size - delay) % size;
        for (int f = 0; f < frames; f++) {
            ring[w] = io[f];
            io[f] = ring[r];
            if (++w == size) w = 0;
            if (++r == size) r = 0;
        }
    }
    d.pos = (d.pos + frames) % size;
}

static void wrapperIO(void* self, const float* const* in, int numIn, float* const* out, int numOut, int frames, const void* context) {
    double now = qpcNow();
    g_origIO(self, in, numIn, out, numOut, frames, context);
    if (!g_on || g_broken || !self || !out || numOut <= 0 || frames <= 0) return;
    void* combiner = *(void**)((char*)self + O_combiner);
    if (strcmp(rttiName(combiner), kCombinerClass)) return void(g_badClass = 1);
    void* device = *(void**)((char*)self + O_device);
    const char* cls = rttiName(device);
    bool asio = !strcmp(cls, kAsioClass);
    if (!asio && strcmp(cls, kWasapiClass)) return void(g_badClass = 2);
    double rate = *(double*)((char*)combiner + O_rate);
    if (!(rate >= 8000 && rate <= 768000)) return;
    // Its slot, or a free one (looked up in all slots first: the main thread frees slots, so a free one can come
    // before ours). Only this wrapper's callback adds it, so it never ends up in two slots.
    Seen* mine = nullptr;
    for (auto& s : g_seen)
        if (s.key.load() == self) { mine = &s; break; }
    for (auto& s : g_seen) {
        if (mine) break;
        void* z = nullptr;
        if (s.key.compare_exchange_strong(z, self)) mine = &s;
    }
    if (!mine) return;
    auto latencyOf = (*(int (***)(void*))device)[O_latencySlot / sizeof(void*)];  // a getter: reads a field
    mine->latency.store(latencyOf(device), std::memory_order_relaxed);
    mine->channels.store(numOut, std::memory_order_relaxed);
    mine->rate.store(rate, std::memory_order_relaxed);
    mine->unit.store(*(bool*)((char*)self + O_unit) ? 1 : 0, std::memory_order_relaxed);
    mine->asio.store(asio, std::memory_order_relaxed);
    mine->last.store(now, std::memory_order_release);
    g_inUse++;
    if (Plan* p = g_plan.load())
        for (auto& d : p->devices)
            if (d.key == self && d.channels == numOut) {
                if (g_metronome) addClicks(d, out, numOut, frames, now);
                delayBlock(d, out, numOut, frames);
            }
    g_inUse--;
}

// ---- main thread --------------------------------------------------------------------------

static Plan* makePlan(bool lineUp, const std::string& setting, int offsetMs) {
    struct Dev { void* key; double rate; int channels, latency; bool unit, asio; };
    std::vector<Dev> devs;
    double t = qpcNow();
    for (auto& s : g_seen) {
        void* k = s.key.load();
        if (!k || t - s.last.load(std::memory_order_acquire) > 2) continue;  // (not playing now)
        devs.push_back({k, s.rate.load(), s.channels.load(), s.latency.load(), s.unit.load() != 0, s.asio.load() != 0});
    }
    if (devs.size() < 2) return nullptr;
    std::sort(devs.begin(), devs.end(), [](const Dev& a, const Dev& b) { return a.unit > b.unit; });  // the controller first
    std::vector<Part> parts;
    for (auto& d : devs) parts.push_back({d.latency / d.rate, d.unit});
    std::vector<double> wait = delays(parts, lineUp, setting, offsetMs);
    auto* plan = new Plan;
    char line[256];
    for (size_t i = 0; i < devs.size(); i++) {
        auto& d = devs[i];
        int delay = (int)std::min(llround(wait[i] * d.rate), (long long)d.rate);  // at most 1 s
        snprintf(line, sizeof line, "%s%s (%s) %.0f ms", plan->desc.empty() ? "" : "; ", d.unit ? "the controller" : "the PC's speakers",
                 d.asio ? "ASIO" : "Windows Audio", parts[i].latency * 1000);
        plan->desc += line;
        if (delay) snprintf(line, sizeof line, ", delayed %.0f ms", delay / d.rate * 1000), plan->desc += line;
        DevicePlan dp;
        dp.key = d.key, dp.rate = d.rate, dp.channels = d.channels;
        dp.delay = delay;
        plan->devices.push_back(std::move(dp));
        // the rate and channels too: rings are sized for them, so a change makes a new plan
        snprintf(line, sizeof line, "|%p@%ld,%d,%d", d.key, (long)d.rate, d.channels, (int)d.unit);
        plan->layout += line;
    }
    if (!lineUp) plan->desc = "switched off: nothing delayed";
    else if (offsetMs) snprintf(line, sizeof line, " (fine-tuned %+d ms)", offsetMs), plan->desc += line;
    return plan;
}

// The plan for the devices running now and the settings. Same devices: the delays change in place (no gap).
void outputsync::replan() {
    static std::string lastDesc = "-";
    if (g_broken || !g_origIO) return;
    g_lineUp = opt::lineup.integer() != 0;
    g_offsetMs = std::clamp(opt::offset.integer(), -500, 500);
    Plan* next = makePlan(g_lineUp, opt::ms.text(), g_offsetMs);
    Plan* cur = g_plan.load();
    std::string desc = next ? next->desc : "rekordbox plays to one device: nothing to line up";
    g_canLineUp = next != nullptr, g_planDesc = desc;
    if (next && cur && next->layout == cur->layout) {
        for (size_t d = 0; d < next->devices.size(); d++) cur->devices[d].delay = next->devices[d].delay;
        delete next;
    } else if (next || cur) {
        if (next)
            for (auto& d : next->devices) d.size = (int)d.rate + 8192, d.ring.assign((size_t)d.size * d.channels, 0.f);
        g_plan = next;
        while (g_inUse) Sleep(0);  // the audio threads are done with the old plan
        delete cur;
    }
    if (!g_canLineUp && g_metronome) g_metronome = false;  // (only where there is something to compare)
    if (desc != lastDesc) logf("outputsync: %s", desc.c_str());
    lastDesc = desc;
}

void outputsync::metronomeShown(bool) {}  // (no switch of its own on Windows)

// Wrappers whose callback hasn't run for 10 s (the device closed, PC MASTER OUT switched off): their slots are freed.
static void forgetQuiet() {
    double t = qpcNow();
    for (auto& s : g_seen) {
        void* k = s.key.load();
        if (k && t - s.last.load() > 10) s.key.compare_exchange_strong(k, nullptr);
    }
}

static void settingChanged() {
    if (g_on) replan();
}

void outputsync::platformInit() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcToSec = 1.0 / (double)f.QuadPart;
    for (const Setting* s : {&opt::lineup, &opt::offset, &opt::ms}) s->onChange(&settingChanged);
    // The wrapper's vtable (checked by its RTTI locator), and in it the slot that holds the IO callback.
    void** vt = at<void**>(A_wrapperVt);
    void* io = at<void*>(A_wrapperIO);
    if (strcmp(rttiName(&vt), kWrapperClass)) {
        logf("outputsync: the combiner's vtable isn't DeviceWrapper's (%s): off", rttiName(&vt));
        g_broken = true;
        return;
    }
    int slot = -1, found = 0;
    for (int i = 0; i < 5; i++)
        if (vt[i] == io) slot = i, found++;
    g_origIO = (WrapperIO)io;  // (before the swap: an audio thread may take the new slot at once)
    if (found != 1 || !patchSlot(&vt[slot], (void*)&wrapperIO)) {
        g_origIO = nullptr;
        logf("outputsync: the combiner's IO callback not found in its vtable (%d): off", found);
        g_broken = true;
        return;
    }
    logf("outputsync: in rekordbox's two-device combiner (PC MASTER OUT): DeviceWrapper slot %d", slot);
}

void outputsync::platformTick() {
    static double at = -10;
    std::string cmd = devCommand("outputsync");
    if (cmd == "metronome on" || cmd == "metronome off") {
        g_metronome = cmd == "metronome on" && g_canLineUp;
        logf("outputsync: metronome %s (test command)", g_metronome ? "on" : "off");
    } else if (cmd == "state") {
        for (auto& s : g_seen)
            if (void* k = s.key.load())
                logf("outputsync: wrapper %p: %s, %s, %d channels, %.0f Hz, latency %d frames, last callback %.1f s ago", k,
                     s.unit.load() ? "the controller" : "the PC's speakers", s.asio.load() ? "ASIO" : "WASAPI", s.channels.load(),
                     s.rate.load(), s.latency.load(), qpcNow() - s.last.load());
        logf("outputsync: plan: %s", g_planDesc.c_str());
    }
    if (int bad = g_badClass.exchange(0)) {
        logf("outputsync: the combiner's %s isn't of the class expected: rekordbox's code changed, so this mod stays off",
             bad == 1 ? "owner" : "device");
        g_broken = true;
        Plan* cur = g_plan.exchange(nullptr);
        while (g_inUse) Sleep(0);
        delete cur;
        g_canLineUp = false;
        return;
    }
    if (now() - at < 2) return;
    at = now();
    if (g_broken) return;
    forgetQuiet();
    replan();
}
