// idlewake: three things rekordbox keeps doing while nothing happens (measured idle on a Mac, no deck loaded: 20% of a
// core, 4000 context switches a second). rekordbox's own code, the same on macOS and Windows.
//
// 1. The MIDI output thread (one per MIDI output, djplay::MidiOutputHelper::run) waits 1 ms on its event, over and
//    over: 1000 wake-ups a second to find nothing to send. Messages with a time (the ring) signal the event; "priority"
//    messages don't, they count on the 1 ms poll, and a turn of the loop sends one of them. rekordbox has the other
//    way built in: sendPriorityMessage signals the event when the thread's wait (a field) differs from its first value.
//    Here the wait field is set off that value, so every sender wakes the thread, and the wait itself is 1 ms while
//    priority messages are queued (the same pace as before: one a millisecond) and up to 20 ms when there are none,
//    never past the moment the controller's keep-alive message is due (every 201 ms).
//
// 2. A level meter restarts a timer on every frame it is drawn (LevelMeter::drawMetalTextures, on rekordbox's display
//    thread): "if I'm not drawn for a while, set my level to 0". Each restart wakes JUCE's timer thread: per meter, per
//    frame (four meters at 120 fps: 480 a second). While the meter's level is 0 the timer has nothing to do, so the
//    restart is left out; a timer still running then fires once, sets 0 to 0 and stops, as it would have.
//
// 3. Every mixer channel, the master and the sampler run two envelope followers on their audio all the time
//    (EnvelopeGeneratorArray::processBlock: copies, a filter chain, peak history, a gain ramp; 2% of a core, a quarter
//    of the audio thread with nothing playing). Only the Color FX "gate / comp" reads them (GateCore, CompCore:
//    getEnvelopePtr, getAverage). Here a channel whose input has been exactly zero for 2 million samples (42 s at
//    48 kHz, long past every history in it) skips the followers; the first sample that isn't zero runs them again.
//    idlewake_check=1 counts, for the blocks that would be skipped, whether running the followers changed what the
//    gate reads: it never did (see the log line it writes), so nothing that listens to them can tell.
//    What does differ: the followers' own block counters stand still while skipped, so after such a silence their
//    first peak window ends up to one window earlier or later than it would have.
//    No lock, allocation or logging on the audio thread.
//
// Windows (MSVC): the same code with other field offsets (the table; tools/win/verify/idlewake.out.json). The
// helper's fields sit 0x40-0x60 further on; the meter's two startTimer calls are in a small function both its draw
// paths call (OpenGL drawTextures and the software draw), the second one a tail jump: that jump is the hook there;
// the meter's level is +0x340. The envelope followers' processBlock is slot 2 of EnvelopeGeneratorArray's vtable
// (MSVC puts the overload processBlock(float*, float*, int) before it) and is swapped only where that slot holds the
// table's address of it. Each part's addresses, fields and hook are optional there: a build whose table lacks them
// runs without that part (the log says which). Not yet run on a Windows PC: off there until idlewake=1 (.untested).
//   config: idlewake=0 to disable; idlewake_midi=0, idlewake_meters=0, idlewake_envelope=0 for one of the three;
//   idlewake_check=1 (for testing) runs the envelope followers anyway and logs whether their output changed
#include "../core/rbmod.h"
#include <atomic>
#include <string.h>

using namespace rbm;

// Windows: every table entry below is optional (file ""), so a build whose table lacks a part's entries switches off
// only that part (checked where the part starts), not the whole mod. macOS: required, as they always were.
#ifdef _WIN32
#define PART_OPT , ""
#define PART_OPT_ADDR , intptr_t(0), ""
#else
#define PART_OPT
#define PART_OPT_ADDR
#endif

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting midi{"idlewake_midi", true, {.label = "Rest the MIDI output thread"}};
const Setting meters{"idlewake_meters", true, {.label = "Rest the level meters' timers"}};
const Setting envelope{"idlewake_envelope", true, {.label = "Rest the envelope followers on silence"}};
const Setting fxring{"idlewake_fxring", true, {.label = "Skip bypassed FX ring writes on silence", .help = "Stops bypassed FX layers from dirtying hundreds of MB of ring buffers while silent."}};
const Setting pollers{"idlewake_pollers", true, {.label = "Coalesce 1 ms Merge FX / DMX polling loops"}};
const Setting dlspin{"idlewake_dlspin", true, {.label = "Fix 100% CPU spin in streaming download queue"}};
const Setting stretch{"idlewake_stretch", true, {.label = "Remove 2 ms sleep per block in Master Tempo worker"}};
const Setting check{"idlewake_check", false, {.label = "Check the skipped envelope followers", .debug = true}};
const Setting log{"idlewake_log", false, {.label = "Log what was left out every 10 seconds", .debug = true}};
}  // namespace opt

static volatile bool g_on = true;
static volatile bool g_midi = true, g_meters = true, g_envelope = true, g_check = false;  // read in the tick
static volatile bool g_fxring = true, g_pollers = true, g_dlspin = true, g_stretch = true, g_anyPlaying = false;

// ---- 1: the MIDI output thread ---------------------------------------------------------------------------------------

static const char kMidiRun[] = "__ZN6djplay16MidiOutputHelper3runEv";
static const Offset O_midiEvent{0x208, kMidiRun, "add x20", 0 PART_OPT};     // MidiOutputHelper: its juce::WaitableEvent
static const Offset O_midiWait{0x1e4, kMidiRun, "ldr x20", 0 PART_OPT};      // int: ms the thread waits; the next int is its first value
static const Offset O_midiKeepAlive{0x1f0, kMidiRun, "ldr x20", 1 PART_OPT}; // MidiMessage*: the keep-alive (nullptr: none)
static const Offset O_midiSentAt{0x200, kMidiRun, "ldr x20", 2 PART_OPT};    // uint32: juce's millisecond counter at the last keep-alive
static const Offset O_midiQueued{0x298, kMidiRun, "ldr x20", 17 PART_OPT};   // size_t: priority messages queued (a std::list's size)
static const Addr A_msCounter{"__ZN4juce4Time21getMillisecondCounterEv" PART_OPT_ADDR};
static const int kIdleMs = 20, kKeepAliveMs = 201;
static std::atomic<int> g_midiIdle, g_midiBusy;
#ifdef _WIN32
// Windows: 0x248 / 0x224 / 0x230 / 0x240 / 0x2f8 (MSVC's std::list keeps its size after the head pointer). The table
// gives the hook only with them, but a hook stays in when its mod is off: it never reads a field the table lacks.
static const bool kMidiFields = O_midiEvent.ok && O_midiWait.ok && O_midiKeepAlive.ok && O_midiSentAt.ok && O_midiQueued.ok && A_msCounter;
#endif

// MidiOutputHelper::run -> bl juce::WaitableEvent::wait(double ms): on the helper's own thread.
extern "C" bool rbm_hook_midiout_wait(void* event, double ms) {
    auto wait = RBM_ORIG(midiout_wait, bool (*)(void*, double));
#ifdef _WIN32
    if (!kMidiFields) return wait(event, ms);
#endif
    char* helper = (char*)event - O_midiEvent;
    int& interval = *(int*)(helper + O_midiWait);
    int first = *(int*)(helper + O_midiWait + 4);
    if (!g_on || !g_midi) {
        if (interval != first) interval = first;
        return wait(event, first);
    }
    bool bumped = (interval == first);
    if (bumped) interval = first + kIdleMs;  // (any other value: sendPriorityMessage then signals the event)
    if (*(size_t*)(helper + O_midiQueued)) {            // one a turn, at rekordbox's own pace
        g_midiBusy.fetch_add(1, std::memory_order_relaxed);
        return wait(event, first);
    }
    double idle = kIdleMs;
    // Honour shorter caller timeouts for scheduled timed MIDI events (when not our initial first-ms call).
    if (!bumped && ms > 0 && ms < idle) idle = ms;
    if (*(void**)(helper + O_midiKeepAlive)) {
        uint32_t since = at<uint32_t (*)()>(A_msCounter)() - *(uint32_t*)(helper + O_midiSentAt);
        double due = (double)kKeepAliveMs - (double)since;
        if (due < 1) due = 1;
        if (due < idle) idle = due;
    }
    g_midiIdle.fetch_add(1, std::memory_order_relaxed);
    return wait(event, idle);
}

// ---- 2: level meters -------------------------------------------------------------------------------------------------

static const char kMeterDraw[] = "__ZN6djplay10LevelMeter17drawMetalTexturesEP12MetalContextRKN4juce9RectangleIfEE";
static const Offset O_meterTimer{0xf0, kMeterDraw, "add x21", 0 PART_OPT};   // LevelMeter: its juce::MultiTimer
static const Offset O_meterLevel{0x418, kMeterDraw, "str x21", 0 PART_OPT};  // int: the level it shows; timer 1 sets it to 0
static std::atomic<int> g_meterSkipped;
#ifdef _WIN32
static const bool kMeterFields = O_meterTimer.ok && O_meterLevel.ok;  // (see kMidiFields)
#endif

// LevelMeter::drawMetalTextures -> bl juce::MultiTimer::startTimer(1, ms), every frame (the second of its two
// startTimer calls; the first, timer 0, is the peak hold and only runs on a new peak). Display thread.
// Windows: LevelMeter's draw (software) and drawTextures (OpenGL) both call a small function that makes the two
// calls, the second as a tail jump (jmp startTimer): that jump is the site, and the meter's level is +0x340.
extern "C" void rbm_hook_meter_timer(void* timer, int id, int ms) {
#ifdef _WIN32
    if (!kMeterFields) return RBM_ORIG(meter_timer, void (*)(void*, int, int))(timer, id, ms);
#endif
    if (g_on && g_meters && *(int*)((char*)timer - O_meterTimer + O_meterLevel) == 0) {
        g_meterSkipped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    RBM_ORIG(meter_timer, void (*)(void*, int, int))(timer, id, ms);
}

// windows-optional: midiout_wait meter_timer fx_ring_write mfx_sleep dmx_clock_sleep dmx_build_sleep dlmgr_sleep sc_dlmgr_sleep ts_fgpr_sleep pts_fgpr_sleep   (a build without the hook runs without that part, the mod stays on)

// ---- 3: envelope followers on silence --------------------------------------------------------------------------------

static const char kEnvProcess[] = "__ZN22EnvelopeGeneratorArray12processBlockERN4juce11AudioBufferIfEEii";
static const Addr A_envVtable{"__ZTV22EnvelopeGeneratorArray" PART_OPT_ADDR};
static const Offset V_envProcess{0x10, "__ZTV22EnvelopeGeneratorArray", "vt:__ZN22EnvelopeGeneratorArray12processBlockERN4juce11AudioBufferIfEEii", 0 PART_OPT};
static const Offset O_bufChannels{0x10, kEnvProcess, "ldr x1", 1 PART_OPT};  // juce::AudioBuffer<float>: float** channels (numChannels: its first int)
static const Offset O_envGenerators{0x20, kEnvProcess, "ldr x0", 3 PART_OPT}; // EnvelopeGeneratorArray: EnvelopeGenerator** (an OwnedArray's data)
static const Offset O_envCount{0x2c, kEnvProcess, "ldr x0", 2 PART_OPT};      // int: how many
static const Addr A_envelopePtr{"__ZNK17EnvelopeGenerator14getEnvelopePtrEv" PART_OPT_ADDR};  // const float*: one value per sample of the block
static const Addr A_envelopeAverage{"__ZNK17EnvelopeGenerator10getAverageEv" PART_OPT_ADDR};  // float
#ifdef _WIN32
// The function the slot must hold before it is swapped (MSVC: slot 2, after processBlock(float*, float*, int)).
static const Addr A_envProcess{kEnvProcess, intptr_t(0), ""};
#endif
static const int64_t kSilentSamples = 2000000;

namespace {
struct Channel {  // one EnvelopeGeneratorArray; audio thread only
    void* array;
    int64_t silent;  // samples of exact zero in a row
};
}  // namespace
static Channel g_channels[32];
static int (*g_envOrig)(void*, void*, int, int);
static std::atomic<int64_t> g_envSkipped, g_envRun, g_checkSame, g_checkChanged;

static Channel* channelOf(void* array) {
    for (Channel& c : g_channels) {
        if (c.array == array) return &c;
        if (!c.array) { c.array = array; return &c; }
    }
    return nullptr;  // (more arrays than rekordbox has: left alone)
}
static bool allZero(const float* p, int n) {  // exactly: +0 or -0, nothing smaller than that counts
    for (int i = 0; i < n; i++) {
        uint32_t bits;
        memcpy(&bits, p + i, 4);
        if (bits & 0x7fffffff) return false;
    }
    return true;
}
// What the gate / comp reads of an array: every generator's envelope of this block and its average.
static uint64_t outputsOf(void* array, int n) {
    uint64_t h = 1469598103934665603ull;
    void** gens = *(void***)((char*)array + O_envGenerators);
    for (int g = 0, count = *(int*)((char*)array + O_envCount); g < count; g++) {
        const uint32_t* env = (const uint32_t*)at<const float* (*)(void*)>(A_envelopePtr)(gens[g]);
        for (int i = 0; env && i < n; i++) h = (h ^ env[i]) * 1099511628211ull;
        float avg = at<float (*)(void*)>(A_envelopeAverage)(gens[g]);
        uint32_t bits;
        memcpy(&bits, &avg, 4);
        h = (h ^ bits) * 1099511628211ull;
    }
    return h;
}

// EnvelopeGeneratorArray::processBlock(AudioBuffer<float>&, int start, int n): 0 done, 1 not (wrong channel count or
// block size, as the original says itself). Audio thread.
static int envProcess(void* array, void* buffer, int start, int n) {
    if (!g_on || !g_envelope || n <= 0 || *(int*)buffer != 2) return g_envOrig(array, buffer, start, n);
    Channel* c = channelOf(array);
    float** ch = *(float***)((char*)buffer + O_bufChannels);
    if (!c || !allZero(ch[0] + start, n) || !allZero(ch[1] + start, n)) {
        if (c) c->silent = 0;
        g_envRun.fetch_add(1, std::memory_order_relaxed);
        return g_envOrig(array, buffer, start, n);
    }
    if (c->silent < kSilentSamples) {
        c->silent += n;
        g_envRun.fetch_add(1, std::memory_order_relaxed);
        return g_envOrig(array, buffer, start, n);
    }
    if (g_check) {  // run it and see whether anything the gate reads changed
        uint64_t before = outputsOf(array, n);
        int r = g_envOrig(array, buffer, start, n);
        (before == outputsOf(array, n) ? g_checkSame : g_checkChanged).fetch_add(1, std::memory_order_relaxed);
        return r;
    }
    g_envSkipped.fetch_add(1, std::memory_order_relaxed);
    return 0;
}

// ---- 4: bypassed FX RingBuffer::write on silence --------------------------------------------------------------------
// EffectLayerBase::processEffect writes its 3 MB RingBuffer on every 128-sample block even when m_activeEffect == -1
// (FX off) and the channel is silent, cycling dirty 16 KB pages across ~78-100 buffers every ~9 s. Once a full lap of
// exact zeros has been written (ring capacity samples), the buffer already holds all zeros, so further silent writes
// are skipped until the first non-zero sample arrives. Audio thread: no locks, allocations or logging.
#ifndef _WIN32
static const Offset O_ringBufPtr{0x18, "__ZN10RingBuffer5clearEv", "ldr", 1};
#endif

namespace {
struct RingTrack {
    void* ring;
    void* buf;       // RingBuffer's backing buffer pointer: resets silence if reallocated
    int64_t silent;  // consecutive exact-zero samples written
};
}  // namespace
static RingTrack g_fxRings[256];
static std::atomic<int64_t> g_fxRingSkipped, g_fxRingRun;

static RingTrack* ringTrackOf(void* ring) {
    for (RingTrack& r : g_fxRings) {
        if (r.ring == ring) return &r;
        if (!r.ring) { r.ring = ring; return &r; }
    }
    return nullptr;
}

extern "C" void rbm_hook_fx_ring_write(void* ring, const float* left, const float* right, int n, int dir) {
    auto orig = RBM_ORIG(fx_ring_write, void (*)(void*, const float*, const float*, int, int));
#ifndef _WIN32
    if (!g_on || !g_fxring || !ring || !left || !right || n <= 0 || dir != 0) {
        return orig(ring, left, right, n, dir);
    }
    int cap = *(int*)ring;  // RingBuffer +0x00: capacity per channel (verified in RingBuffer::write)
    if (cap <= 0 || cap > 4 * 1024 * 1024) return orig(ring, left, right, n, dir);
    RingTrack* r = ringTrackOf(ring);
    if (!r) return orig(ring, left, right, n, dir);
    void* curBuf = *(void**)((char*)ring + O_ringBufPtr);
    if (r->buf != curBuf) { r->buf = curBuf; r->silent = 0; }
    if (!allZero(left, n) || !allZero(right, n)) {
        r->silent = 0;
        g_fxRingRun.fetch_add(1, std::memory_order_relaxed);
        return orig(ring, left, right, n, dir);
    }
    if (r->silent < cap) {
        r->silent += n;
        g_fxRingRun.fetch_add(1, std::memory_order_relaxed);
        return orig(ring, left, right, n, dir);
    }
    g_fxRingSkipped.fetch_add(1, std::memory_order_relaxed);
#else
    orig(ring, left, right, n, dir);
#endif
}

// ---- 5: 1 ms polling loops (Merge FX, DMX lighting) -----------------------------------------------------------------
// MFXBuilder::run loops Thread::sleep(1) until 4 ms pass; LightingClockController::run until 6 ms; DMXBuilder::run
// until 12 ms. Sleeping the loop's own target period cuts wake-ups 4x-12x with identical cadence.
static std::atomic<int64_t> g_pollCoalesced;

extern "C" void rbm_hook_mfx_sleep(int ms) {
    auto orig = RBM_ORIG(mfx_sleep, void (*)(int));
    if (g_on && g_pollers && ms == 1) {
        g_pollCoalesced.fetch_add(1, std::memory_order_relaxed);
        return orig(g_anyPlaying ? 4 : 10);
    }
    orig(ms);
}

extern "C" void rbm_hook_dmx_clock_sleep(int ms) {
    auto orig = RBM_ORIG(dmx_clock_sleep, void (*)(int));
    if (g_on && g_pollers && ms == 1) {
        g_pollCoalesced.fetch_add(1, std::memory_order_relaxed);
        return orig(6);
    }
    orig(ms);
}

extern "C" void rbm_hook_dmx_build_sleep(int ms) {
    auto orig = RBM_ORIG(dmx_build_sleep, void (*)(int));
    if (g_on && g_pollers && ms == 1) {
        g_pollCoalesced.fetch_add(1, std::memory_order_relaxed);
        return orig(12);
    }
    orig(ms);
}

// ---- 6: streaming DownloadManager sleep(0) busy-spin fix ------------------------------------------------------------
// DownloadManager::managerThreadRun and SoundCloudDownloadManager::managerThreadRun call Thread::sleep(0) (sched_yield)
// in a tight loop while holding two CriticalSections when active downloads == maxDecks, burning 100% of a CPU core.
static std::atomic<int64_t> g_dlSpinFixed;

extern "C" void rbm_hook_dlmgr_sleep(int ms) {
    auto orig = RBM_ORIG(dlmgr_sleep, void (*)(int));
    if (g_on && g_dlspin && ms == 0) {
        g_dlSpinFixed.fetch_add(1, std::memory_order_relaxed);
        return orig(2);
    }
    orig(ms);
}

extern "C" void rbm_hook_sc_dlmgr_sleep(int ms) {
    auto orig = RBM_ORIG(sc_dlmgr_sleep, void (*)(int));
    if (g_on && g_dlspin && ms == 0) {
        g_dlSpinFixed.fetch_add(1, std::memory_order_relaxed);
        return orig(2);
    }
    orig(ms);
}

// ---- 7: Master Tempo worker unnecessary sleep(2) removal ------------------------------------------------------------
// TimeStretchFGPR::run and PitchTimeStretchFGPR::run already block on CommonMessageQueue::recvCommonMessage(-1), yet
// sleep 2 ms after every block. Removing that sleep improves refill responsiveness on seeks/hot cues/tempo jumps.
// A per-thread burst guard falls back to sleep(1) if called >64 times within 1 ms (e.g. spurious null during shutdown).
static std::atomic<int64_t> g_stretchSkipped;

static void stretchSleepHook(void (*orig)(int), int ms) {
    if (g_on && g_stretch && ms == 2) {
        static thread_local double t_winStart = 0;
        static thread_local int t_burst = 0;
        double t = now();
        if (t - t_winStart > 0.001) {
            t_winStart = t;
            t_burst = 0;
        }
        if (++t_burst <= 64) {
            g_stretchSkipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        return orig(1);
    }
    orig(ms);
}

extern "C" void rbm_hook_ts_fgpr_sleep(int ms) {
    stretchSleepHook(RBM_ORIG(ts_fgpr_sleep, void (*)(int)), ms);
}

extern "C" void rbm_hook_pts_fgpr_sleep(int ms) {
    stretchSleepHook(RBM_ORIG(pts_fgpr_sleep, void (*)(int)), ms);
}

// ---------------------------------------------------------------------------------------------------------------------

// Whether this rekordbox build has what each part needs (macOS: always; the mod is off without it). Main thread, init.
static bool g_haveMidi = true, g_haveMeters = true, g_haveEnvelope = true, g_haveCheck = true;

static void tick() {  // main thread, every 0.1 s
    g_midi = opt::midi.integer() && g_haveMidi;
    g_meters = opt::meters.integer() && g_haveMeters;
    g_envelope = opt::envelope.integer() && g_haveEnvelope;
    g_fxring = opt::fxring.integer();
    g_pollers = opt::pollers.integer();
    g_dlspin = opt::dlspin.integer();
    g_stretch = opt::stretch.integer();
    g_check = opt::check.integer() && g_haveCheck;
    bool playing = false;
    for (int ch = 0; ch < deckCount() && ch < 8; ch++) playing |= deckPlaying(ch);
    g_anyPlaying = playing;
    static int ticks;
    if (++ticks % 100) return;  // every 10 s, with idlewake_log=1 or the check on
    static int64_t same, changed;
    int64_t s = g_checkSame.load(), c = g_checkChanged.load();
    if (g_check && (s != same || c != changed))
        logf("idlewake: check: of the audio blocks that would be skipped, %lld left the envelopes as they were, %lld changed them (since launch)", (long long)s, (long long)c);
    same = s, changed = c;
    if (opt::log.integer())
        logf("idlewake: in 10 s: MIDI %d idle/%d busy; %d meter skips; env %lld/%lld; fxring %lld/%lld; poll %lld; dlspin %lld; stretch %lld",
             g_midiIdle.exchange(0), g_midiBusy.exchange(0), g_meterSkipped.exchange(0),
             (long long)g_envRun.exchange(0), (long long)g_envSkipped.exchange(0),
             (long long)g_fxRingRun.exchange(0), (long long)g_fxRingSkipped.exchange(0),
             (long long)g_pollCoalesced.exchange(0), (long long)g_dlSpinFixed.exchange(0),
             (long long)g_stretchSkipped.exchange(0));
}

static void init() {
#ifdef _WIN32
    g_haveMidi = kMidiFields && hookPatched(HK_midiout_wait);
    g_haveMeters = kMeterFields && hookPatched(HK_meter_timer);
    g_haveEnvelope = A_envVtable && A_envProcess && V_envProcess.ok && O_bufChannels.ok && O_envGenerators.ok && O_envCount.ok;
    g_haveCheck = A_envelopePtr && A_envelopeAverage;
    void** slot = g_haveEnvelope ? (void**)(at<char*>(A_envVtable) + 0x10 + V_envProcess) : nullptr;
    if (slot && *slot != at<void*>(A_envProcess)) {  // (the slot doesn't hold processBlock: leave the vtable alone)
        logf("idlewake: EnvelopeGeneratorArray's vtable slot +%#zx isn't processBlock in this build, the envelope followers run as before", (size_t)V_envProcess);
        g_haveEnvelope = false, slot = nullptr;
    }
    auto part = [](bool have) { return have ? "in" : "not in this build's table, left as rekordbox does it"; };
    logf("idlewake: the MIDI output thread's wait %s; the level meters' timer %s; the envelope followers %s", part(g_haveMidi), part(g_haveMeters), part(g_haveEnvelope));
    if (!slot) return;
#else
    void** slot = (void**)(at<char*>(A_envVtable) + 0x10 + V_envProcess);
#endif
    g_envOrig = (int (*)(void*, void*, int, int))*slot;
    if (!patchSlot(slot, (void*)&envProcess)) logf("idlewake: the envelope followers' vtable could not be changed, they run as before");
}

RBM_MOD({.name = "idlewake", .init = init, .tick = tick, .enabled = &g_on,
         .title = "Idle work",
         .about = "Less work while nothing plays.",
         .area = "speed", .order = 60, .untested = "win", .live = true});
