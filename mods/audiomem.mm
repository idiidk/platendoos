// audiomem: keeps the memory rekordbox's audio thread works with in RAM, so playback doesn't click when the Mac
// runs short of memory. rekordbox's audio callback has 2.9 ms per block (buffer size 128) and reads and writes
// ordinary heap memory. When other apps (or a deck load, which allocates hundreds of MB) push the Mac into
// compressing and swapping memory, macOS takes pages that weren't touched for a few seconds, and the audio thread
// has to wait for each one to come back: 1 to 10 ms for a page, a missed block, 2.9 ms (or more) of silence on
// every deck. Measured on a 16 GB Mac with 8 GB in swap: up to 23 such gaps a minute during plain playback, 2 to
// 10 at every deck load; nine in ten came from the first kind of memory below.
//  - FX history buffers (audiomem_fx): rekordbox keeps 3 MB of the last seconds of audio per channel and FX slot
//    (RingBuffer, 218 of them), and writes about half of them all the time whether an FX is on or not, each 16 KB
//    page once per lap of 9 s. Every buffer that is being written is pinned (mlock): macOS can't take it away any
//    more. They are memory rekordbox touches constantly anyway, so pinning costs nothing while there is memory to
//    spare.
//  - The decks' audio (audiomem_decks): a loaded track sits decoded in memory (PageBuffer), filled at the load and
//    read when the deck gets there, minutes later. A background thread looks at every loaded deck's position four
//    times a second and brings back what the next audiomem_ahead seconds need (4 s on a deck that isn't playing,
//    so pressing play is clean too). A jump further than that (hot cue, needle search) can still meet a missing
//    page.
//  - rekordbox's own code and data (audiomem_code, 90 MB): the data is pinned and the code read through every few
//    seconds (macOS doesn't let code be pinned), so a part of the program the audio thread only runs now and then
//    (at a load) isn't read back from disk at that moment.
//  - A deck load (audiomem_lazy): rekordbox builds the new track's buffers on the main thread and zeroes all of
//    them at once (8 bytes per frame: 127 MB for six minutes, per stem too, and twice per load), which freezes the
//    UI for 0.1 to 0.3 s and makes the Mac find all that memory in one go. With this the buffers come from the
//    system already zero (calloc) and each page is first touched when its audio is written, off the main thread.
// What it can't do: memory the audio thread touches rarely and that isn't in the list (small objects all over the
// heap) can still be away when it is needed. On a Mac that swaps heavily a larger buffer size in rekordbox's audio
// settings (256 or 512) is the wider margin: most of the waits are shorter than 5 ms.
// The log says what was pinned and, once a minute while it happens, how much deck audio had to be brought back.
// From 2 GB of swap in use the chip says so (rbmod.h "needs attention") while the Mac is short of memory now
// (macOS's pressure level warning or critical, or memory being written out to swap): a warning, a problem while deck audio
// has had to be brought back in the last two minutes. Old swap alone (it stays after a shortage) says nothing.
//   config: audiomem=0 to disable (restart)
//           audiomem_fx=0 | audiomem_decks=0 | audiomem_code=0 | audiomem_lazy=0   one part off (restart)
//           audiomem_ahead=20      seconds of audio kept ready ahead of a playing deck
// Test commands (command-audiomem in the config folder): "state" logs the counts; "fx 0", "decks 0", "lazy 0",
// "code 0" (and 1) switch one part while rekordbox runs.
// macOS only for now (.mm): mlock/mincore and rekordbox's mac allocation sites; Windows pages memory out too
// (working-set trimming), the same idea there would need VirtualLock and the Windows call sites.
#import <Foundation/Foundation.h>
#include "../core/rbmod.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <unistd.h>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting decks{"audiomem_decks", true, {.label = "Keep a playing deck's audio ready", .restart = true}};
const Setting ahead{"audiomem_ahead", 20, {.label = "Seconds kept ready ahead of the playhead", .unit = "s", .min = 2, .max = 120, .step = 1, .restart = true, .needs = "audiomem_decks"}};
const Setting fx{"audiomem_fx", true, {.label = "Keep the FX buffers in memory", .restart = true}};
const Setting fxMaxMb{"audiomem_fx_mb", 0, {.label = "Max memory pinned for FX buffers", .help = "0: automatic (192 MB on 16 GB Macs, unlimited on larger Macs).", .unit = "MB", .min = 0, .max = 1024, .step = 32, .restart = true, .advanced = true, .needs = "audiomem_fx"}};
const Setting code{"audiomem_code", true, {.label = "Keep rekordbox's own code in memory", .restart = true}};
const Setting lazy{"audiomem_lazy", true, {.label = "Prepare a deck's buffers off the main thread", .restart = true, .advanced = true}};
}  // namespace opt

static volatile bool g_on = true;

static const Addr A_getPlayingTime{"__ZNK8djengine10DjEngineIF14getPlayingTimeENS_15EnPlayerChannelE"};  // ms
// RingBuffer: its buffer (both channels in one block), and where it writes next (one int per direction).
static const Offset O_ringBuf{0x18, "__ZN10RingBuffer5clearEv", "ldr", 1};
static const Offset O_ringWritePos{0x28, "__ZN10RingBuffer17setWriteSubscriptEiNS_9DirectionE", "str", 0};

namespace {

// The VM page size: 16 KB on Apple Silicon, 4 KB on Intel (and under Rosetta). mincore() reports one byte per page.
const size_t kPage = (size_t)getpagesize();
// The most pages keepDecks looks at in one chunk at a time: 8 MB of audio (24 s at 44.1 kHz) in either half.
#if defined(__x86_64__)
constexpr size_t kMaxPagesAtOnce = 2048;
#else
constexpr size_t kMaxPagesAtOnce = 512;
#endif

enum RingState { kNew, kPinning, kPinned };
// obj: the RingBuffer (null if it couldn't be told), maker: an address in the function that made it, pos: where it
// wrote when last looked at, movedAt: monotonic timestamp when pos last changed.
struct Ring { size_t bytes; RingState state; void* obj; void* maker; bool seen; int pos[2]; double movedAt; };
// One deck buffer: its chunks in track order, each chunkBytes long (8 bytes per frame: a Float4 is two stereo frames
// of two floats, in both halves; on x86_64 only rekordbox's Float2, which read() copies them out to, is 16 bytes).
struct Buf { uint64_t id; size_t chunkBytes; int alive; std::vector<char*> chunks; };
struct State {
    // FX buffers. Held for a map operation only, never across a system call: one FX (Helix) reallocates its
    // buffer from the audio thread, so the hooks below can run there.
    std::mutex ringLock;
    std::unordered_map<void*, Ring> rings;
    std::vector<void*> ringsNew;
    // Deck buffers (built and freed on the main thread and rekordbox's deleter thread, never the audio thread).
    // The keeper holds it while it reads one page, which can take milliseconds.
    std::mutex lock;
    std::vector<Buf*> bufs;
    std::unordered_map<void*, std::pair<Buf*, int>> chunkOf;  // chunk -> its buffer and index
    void* busyChunk = nullptr;       // chunk currently inspected by mincore/madvise outside lock
    std::condition_variable busyCv;  // wakes pagebuf_free if it wants to free busyChunk
    uint64_t nextId = 1;
};
State& st() { static State* s = new State; return *s; }  // never destroyed: hooks run until the process is gone

thread_local Buf* t_building;      // the buffer whose constructor runs on this thread
thread_local void* t_fresh;        // its chunk that came from calloc: needs no bzero

std::atomic<bool> g_fx{false}, g_decks{false}, g_lazy{false}, g_readCode{true};
std::atomic<int> g_ahead{20};
size_t g_fxBudgetBytes = 0;  // 0 = unlimited; auto-capped on <=16 GB Macs so wired FX RAM doesn't trigger swap
struct Deck { std::atomic<bool> loaded{false}, playing{false}; std::atomic<int> ms{0}; };
Deck g_deck[8];
std::atomic<long> g_ringsPinned{0}, g_ringBytes{0}, g_ringsFailed{0}, g_broughtBack{0}, g_playingBack{0}, g_lazyChunks{0}, g_lazyBytes{0};
size_t g_codeBytes;

// ---- FX history buffers ------------------------------------------------------------------------------------------

void ringMade(void* p, size_t n, void* obj, void* maker) {
    if (!p || !n) return;  // also before init has read the switches: rekordbox makes most of them at launch
    // obj is what rekordbox's function had in x19 at the call (x86_64: r12 or r14): its RingBuffer in the builds
    // looked at. Believed only if that object's buffer is this one (it is stored before the bzero).
    if (obj && ((uintptr_t)obj & 7 || (uintptr_t)obj < 0x100000000 || *(void**)((char*)obj + O_ringBuf) != p)) obj = nullptr;
    std::lock_guard<std::mutex> l(st().ringLock);
    st().rings[p] = {n, kNew, obj, maker, false, {0, 0}, 0};
}

void ringFreed(void* p) {
    if (!p) return;
    size_t bytes = 0;
    {
        std::lock_guard<std::mutex> l(st().ringLock);
        auto it = st().rings.find(p);
        if (it == st().rings.end()) return;
        if (it->second.state == kPinned) bytes = it->second.bytes;
        st().rings.erase(it);  // one being pinned right now: pinRings sees it gone and unpins
    }
    if (bytes) {
        munlock(p, bytes);
        g_ringsPinned--, g_ringBytes -= (long)bytes;
    }
}

// rekordbox makes 218 of these buffers (662 MB), one set for every FX it has, and writes about half of them all the
// time (the history every channel's FX unit keeps, FX on or off) and the rest only while their FX is on. A buffer
// is pinned from the moment it is seen being written: its write position is looked at once a second. That the
// channel is silent doesn't make it cheap: when macOS has taken such a page it has to find a free one to give back,
// and under memory pressure that is what takes milliseconds.
// The RingBuffer is read with mach_vm_read_overwrite, which fails instead of crashing on an object freed a moment
// ago (nothing here may hold the lock during a read that can wait for the disk). Where the RingBuffer isn't known,
// the buffers made by EffectLayerBase (the always-written ones) are pinned by the name of the function that made
// them.
void findUsedRings() {
    struct Fresh { void* p; void* obj; void* maker; bool seen; int pos[2]; bool used; };
    std::vector<Fresh> fresh;
    {
        std::lock_guard<std::mutex> l(st().ringLock);
        for (auto& kv : st().rings)
            if (kv.second.state == kNew) fresh.push_back({kv.first, kv.second.obj, kv.second.maker, kv.second.seen, {kv.second.pos[0], kv.second.pos[1]}, false});
    }
    double tNow = now();
    for (auto& f : fresh) {
        if (!f.obj) {
            Dl_info di;
            f.used = !f.seen && f.maker && dladdr(f.maker, &di) && di.dli_sname && strstr(di.dli_sname, "15EffectLayerBase");
            continue;
        }
        int pos[2] = {0, 0}; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)f.obj + O_ringWritePos, sizeof pos, (mach_vm_address_t)pos, &got) != KERN_SUCCESS) continue;
        f.used = f.seen && (pos[0] != f.pos[0] || pos[1] != f.pos[1]);
        f.pos[0] = pos[0], f.pos[1] = pos[1];
    }
    std::lock_guard<std::mutex> l(st().ringLock);
    for (auto& f : fresh) {
        auto it = st().rings.find(f.p);
        if (it == st().rings.end() || it->second.state != kNew || it->second.obj != f.obj) continue;
        it->second.seen = true, it->second.pos[0] = f.pos[0], it->second.pos[1] = f.pos[1];
        if (f.used) {
            it->second.movedAt = tNow;
            st().ringsNew.push_back(f.p);
        }
    }
}

// Unpins FX rings whose write position has stopped advancing for >30 s (FX turned off / idle).
void unpinIdleRings() {
    struct Check { void* p; void* obj; int pos[2]; double movedAt; size_t bytes; };
    std::vector<Check> pinned;
    {
        std::lock_guard<std::mutex> l(st().ringLock);
        for (auto& kv : st().rings)
            if (kv.second.state == kPinned && kv.second.obj)
                pinned.push_back({kv.first, kv.second.obj, {kv.second.pos[0], kv.second.pos[1]}, kv.second.movedAt, kv.second.bytes});
    }
    if (pinned.empty()) return;
    double tNow = now();
    std::vector<std::pair<void*, size_t>> drop;
    for (auto& c : pinned) {
        int pos[2] = {0, 0}; mach_vm_size_t got = 0;
        if (mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)c.obj + O_ringWritePos, sizeof pos, (mach_vm_address_t)pos, &got) != KERN_SUCCESS) continue;
        bool moved = (pos[0] != c.pos[0] || pos[1] != c.pos[1]);
        std::lock_guard<std::mutex> l(st().ringLock);
        auto it = st().rings.find(c.p);
        if (it == st().rings.end() || it->second.state != kPinned || it->second.obj != c.obj) continue;
        it->second.pos[0] = pos[0], it->second.pos[1] = pos[1];
        if (moved) it->second.movedAt = tNow;
        else if (it->second.movedAt > 0 && tNow - it->second.movedAt > 30.0) {
            it->second.state = kNew;
            it->second.seen = true;
            drop.push_back({c.p, it->second.bytes});
        }
    }
    for (auto& d : drop) {
        munlock(d.first, d.second);
        g_ringsPinned--, g_ringBytes -= (long)d.second;
    }
}

// Pins the buffers found in use, respecting the wired-RAM budget on 16 GB Macs.
void pinRings() {
    for (;;) {
        void* p = nullptr; size_t bytes = 0;
        {
            std::lock_guard<std::mutex> l(st().ringLock);
            while (!st().ringsNew.empty() && !p) {
                void* q = st().ringsNew.back();
                st().ringsNew.pop_back();
                auto it = st().rings.find(q);
                if (it == st().rings.end() || it->second.state != kNew) continue;
                if (g_fxBudgetBytes > 0 && (size_t)std::max(0L, g_ringBytes.load()) + it->second.bytes > g_fxBudgetBytes) continue;
                p = q, bytes = it->second.bytes, it->second.state = kPinning;
            }
        }
        if (!p) return;
        int err = mlock(p, bytes) == 0 ? 0 : errno;
        bool gone;
        {
            std::lock_guard<std::mutex> l(st().ringLock);
            auto it = st().rings.find(p);
            gone = it == st().rings.end() || it->second.state != kPinning || it->second.bytes != bytes;
            if (!gone) {
                if (err) st().rings.erase(it);
                else it->second.state = kPinned;
            }
        }
        if (gone) { if (!err) munlock(p, bytes); }  // freed (and perhaps made again) while it was being pinned
        else if (!err) g_ringsPinned++, g_ringBytes += (long)bytes;
        else if (g_ringsFailed++ == 0) logf("audiomem: an FX buffer couldn't be pinned (%s): macOS's limit on pinned memory?", strerror(err));
    }
}

// Test command "fx 0": lets go of every pinned buffer (they are pinned again with "fx 1").
void unpinRings() {
    std::vector<std::pair<void*, size_t>> was;
    {
        std::lock_guard<std::mutex> l(st().ringLock);
        for (auto& kv : st().rings)
            if (kv.second.state == kPinned) kv.second.state = kNew, kv.second.seen = false, was.push_back({kv.first, kv.second.bytes});
    }
    // A buffer freed between the two steps is unpinned twice at worst (the second fails, harmlessly).
    for (auto& w : was) munlock(w.first, w.second), g_ringsPinned--, g_ringBytes -= (long)w.second;
}

// ---- the decks' audio --------------------------------------------------------------------------------------------

void* bufCtor(void* (*orig)(void*, int, int), void* self, int pageSize, int numPages) {
    if (!g_on) return orig(self, pageSize, numPages);
    Buf* b = new Buf{0, 0, 0, {}};
    b->chunks.reserve(numPages > 0 && numPages <= 0x1000 ? numPages : 16);
    t_building = b;
    void* r = orig(self, pageSize, numPages);
    t_building = nullptr;
    t_fresh = nullptr;
    if (b->chunks.empty()) { delete b; return r; }
    std::lock_guard<std::mutex> l(st().lock);
    b->id = st().nextId++;
    b->alive = (int)b->chunks.size();
    st().bufs.push_back(b);
    for (size_t i = 0; i < b->chunks.size(); i++) st().chunkOf[b->chunks[i]] = {b, (int)i};
    return r;
}

// Brings back what the decks will read next. Paged-out pages are prefetched outside st().lock with
// madvise(MADV_WILLNEED) so decompression/swap-in doesn't stall audio/main threads, then touched under one
// lock per chunk so macOS maps the PTEs (MINCORE_INCORE becomes 1) and keeps them hot in LRU.
void keepDecks(bool touchNear) {
    struct ChunkSnap { uint64_t id; size_t chunkBytes; size_t c; char* p; };
    std::vector<ChunkSnap> snaps;
    int ahead = g_ahead.load();
    for (Deck& d : g_deck) {
        if (!d.loaded.load()) continue;
        bool playing = d.playing.load();
        long ms = d.ms.load(), from = ms - 1000, to = ms + (playing ? ahead * 1000L : 4000);
        if (from < 0) from = 0;
        // Which buffers are this deck's isn't known: cover both 44.1 and 48 kHz windows, merged when they overlap.
        struct Win { long f0, f1; long nearEnd; };
        Win wins[2];
        int nWins = 0;
        long f0a = from * 44100 / 1000, f1a = to * 44100 / 1000, na = (ms + 3000) * 44100 / 1000;
        long f0b = from * 48000 / 1000, f1b = to * 48000 / 1000, nb = (ms + 3000) * 48000 / 1000;
        if (f0b <= f1a) {
            wins[nWins++] = {f0a, f1b, nb};
        } else {
            wins[nWins++] = {f0a, f1a, na};
            wins[nWins++] = {f0b, f1b, nb};
        }
        for (int wi = 0; wi < nWins; wi++) {
            size_t b0 = (size_t)wins[wi].f0 * 8, b1 = (size_t)wins[wi].f1 * 8;
            size_t nearB = (size_t)wins[wi].nearEnd * 8;
            // Snapshot all matching chunks under one lock so concurrent pagebuf_free never causes index-shift skips.
            snaps.clear();
            {
                std::lock_guard<std::mutex> l(st().lock);
                for (Buf* b : st().bufs) {
                    size_t chunkBytes = b->chunkBytes, count = b->chunks.size();
                    if (chunkBytes < kPage) continue;
                    for (size_t c = b0 / chunkBytes; c <= b1 / chunkBytes && c < count; c++)
                        if (b->chunks[c]) snaps.push_back({b->id, chunkBytes, c, b->chunks[c]});
                }
            }
            for (const ChunkSnap& s : snaps) {
                size_t lo = s.c * s.chunkBytes < b0 ? b0 - s.c * s.chunkBytes : 0;
                size_t hi = (s.c + 1) * s.chunkBytes > b1 ? b1 - s.c * s.chunkBytes : s.chunkBytes;
                uintptr_t a0 = ((uintptr_t)s.p + lo) & ~(kPage - 1), a1 = ((uintptr_t)s.p + hi + kPage - 1) & ~(kPage - 1);
                if (a1 <= a0) continue;
                uintptr_t near1 = (uintptr_t)s.p + (nearB > s.c * s.chunkBytes ? nearB - s.c * s.chunkBytes : 0);
                size_t n = (a1 - a0) / kPage;
                if (n > kMaxPagesAtOnce) n = kMaxPagesAtOnce;
                // Re-verify chunk membership and pin it against concurrent free while mincore/madvise run unlocked.
                {
                    std::lock_guard<std::mutex> l(st().lock);
                    auto it = st().chunkOf.find(s.p);
                    if (it == st().chunkOf.end() || it->second.first->id != s.id || it->second.second != (int)s.c) continue;
                    st().busyChunk = s.p;
                }
                char in[kMaxPagesAtOnce];
                uintptr_t touchAddrs[kMaxPagesAtOnce];
                size_t nTouch = 0, nAway = 0;
                if (mincore((void*)a0, n * kPage, in) == 0) {
                    uintptr_t runStart = 0;
                    size_t runLen = 0;
                    for (size_t i = 0; i < n; i++) {
                        // Only what macOS took away (or already-resident near pages under pressure): never materialize untouched pages.
                        bool inCore = (in[i] & MINCORE_INCORE) != 0;
                        bool pagedOut = (in[i] & MINCORE_PAGED_OUT) != 0;
                        uintptr_t a = a0 + i * kPage;
                        uintptr_t addr = a < (uintptr_t)s.p ? (uintptr_t)s.p : a;
                        if (!inCore && pagedOut) {
                            touchAddrs[nTouch++] = addr;
                            nAway++;
                            if (runLen == 0) runStart = a, runLen = kPage;
                            else if (runStart + runLen == a) runLen += kPage;
                            else {
                                madvise((void*)runStart, runLen, MADV_WILLNEED);
                                runStart = a, runLen = kPage;
                            }
                        } else if (touchNear && inCore && a < near1) {
                            touchAddrs[nTouch++] = addr;
                        }
                    }
                    if (runLen > 0) madvise((void*)runStart, runLen, MADV_WILLNEED);
                }
                // Fault prefetched pages into pmap + touch near pages under lock, then release busyChunk.
                {
                    std::lock_guard<std::mutex> l(st().lock);
                    if (nTouch > 0) {
                        auto it = st().chunkOf.find(s.p);
                        if (it != st().chunkOf.end() && it->second.first->id == s.id && it->second.second == (int)s.c) {
                            for (size_t i = 0; i < nTouch; i++) {
                                volatile char v = *(volatile char*)touchAddrs[i];
                                (void)v;
                            }
                            g_broughtBack += (long)nAway;
                            if (playing) g_playingBack += (long)nAway;
                        }
                    }
                    st().busyChunk = nullptr;
                }
                st().busyCv.notify_all();
            }
        }
    }
}

// ---- rekordbox's code and data -----------------------------------------------------------------------------------

// Data segments are pinned. Code can't be (macOS refuses mlock on executable memory): it is read through every few
// seconds instead, which keeps its pages counted as in use.
struct Range { uintptr_t at; size_t bytes; };
std::vector<Range> g_code;
size_t g_dataBytes;

void pinImage(const mach_header_64* h, intptr_t slide) {
    const load_command* lc = (const load_command*)(h + 1);
    for (uint32_t i = 0; i < h->ncmds; i++, lc = (const load_command*)((const char*)lc + lc->cmdsize)) {
        if (lc->cmd != LC_SEGMENT_64) continue;
        const segment_command_64* s = (const segment_command_64*)lc;
        if (!strcmp(s->segname, "__TEXT")) g_code.push_back({(uintptr_t)(s->vmaddr + slide), (size_t)s->vmsize}), g_codeBytes += s->vmsize;
        else if (!strcmp(s->segname, "__DATA_CONST") || !strcmp(s->segname, "__DATA")) {
            if (mlock((void*)(s->vmaddr + slide), s->vmsize) == 0) g_dataBytes += s->vmsize;
        }
    }
}

void pinCode() {
    pinImage((const mach_header_64*)_dyld_get_image_header(0), _dyld_get_image_vmaddr_slide(0));
    Dl_info di;
    if (dladdr((void*)&pinCode, &di) && di.dli_fbase)
        for (uint32_t i = 1; i < _dyld_image_count(); i++)
            if ((const void*)_dyld_get_image_header(i) == di.dli_fbase)
                pinImage((const mach_header_64*)di.dli_fbase, _dyld_get_image_vmaddr_slide(i));
}

void readCode() {
    unsigned sum = 0;
    for (const Range& r : g_code)
        for (size_t o = 0; o < r.bytes; o += kPage) sum += *(volatile const unsigned char*)(r.at + o);
    (void)sum;
}

double swapUsedGb() {
    xsw_usage x; size_t n = sizeof x;
    return sysctlbyname("vm.swapusage", &x, &n, nullptr, 0) == 0 ? x.xsu_used / 1073741824.0 : 0;
}

// macOS's own memory pressure level: 1 normal, 2 warning, 4 critical (what Activity Monitor's graph shows).
int pressureLevel() {
    int level = 0; size_t n = sizeof level;
    return sysctlbyname("kern.memorystatus_vm_pressure_level", &level, &n, nullptr, 0) == 0 ? level : 0;
}

// Pages written out to swap since the Mac started.
uint64_t swapOuts() {
    vm_statistics64_data_t v; mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
    return host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&v, &n) == KERN_SUCCESS ? v.swapouts : 0;
}

void summary(const char* when) {
    size_t bufs, bytes = 0;
    {
        std::lock_guard<std::mutex> l(st().lock);
        bufs = st().bufs.size();
        for (Buf* b : st().bufs) bytes += b->chunks.size() * b->chunkBytes;
    }
    logf("audiomem: %s%ld FX buffers pinned (%.0f MB), rekordbox's data pinned (%.0f MB) and its code kept in memory (%.0f MB); %zu deck buffers "
         "(%.0f MB), %ld pages of deck audio brought back so far; %ld buffer parts (%.0f MB) left for the system to zero; swap in use %.1f GB",
         when, g_ringsPinned.load(), g_ringBytes.load() / 1048576.0, g_dataBytes / 1048576.0, g_codeBytes / 1048576.0, bufs, bytes / 1048576.0, g_broughtBack.load(),
         g_lazyChunks.load(), g_lazyBytes.load() / 1048576.0, swapUsedGb());
}

void keeper() {
    pthread_setname_np("rbmods audiomem");
    if (opt::code.integer()) pinCode();
    long lastPinned = -1, lastBack = 0, lastPlayBack = 0;
    double pinnedAt = 0, backAt = now(), codeAt = 0, swapAt = 0, takenAt = -1e9, idleCheckAt = now();
    unsigned round = 0;
    int pressure = 1;
    bool underPressure = false;
    for (;;) {
        usleep(250000);
        parkIfQuitting();
        if (!g_on) continue;
        bool secTick = (round++ % 4 == 0);
        bool anyPlaying = false;
        for (Deck& d : g_deck) if (d.playing.load(std::memory_order_relaxed)) { anyPlaying = true; break; }
        if (secTick) {
            pressure = pressureLevel();
            underPressure = pressure >= 2;  // live macOS pressure only; stale swap from hours ago doesn't count
        }
        if (!g_code.empty() && g_readCode && underPressure && anyPlaying && now() - codeAt >= 4) codeAt = now(), readCode();
        if (g_fx && secTick) {
            if (pressure >= 4) {
                if (g_ringsPinned.load() > 0) unpinRings();  // Critical pressure: release wired FX memory
            } else {
                findUsedRings(), pinRings();
                if (now() - idleCheckAt >= 10) idleCheckAt = now(), unpinIdleRings();
            }
        }
        if (g_decks && ((underPressure && anyPlaying) || secTick)) keepDecks(pressure >= 2 && anyPlaying);
        // One line once the FX buffers have been the same for 5 s (rekordbox makes them at launch), and again
        // whenever their number changes; one a minute while a playing deck's audio has to be brought back.
        long p = g_ringsPinned.load();
        if (p != lastPinned) lastPinned = p, pinnedAt = now();
        else if (pinnedAt && now() - pinnedAt > 5) pinnedAt = 0, summary("");
        long b = g_broughtBack.load();
        long pb = g_playingBack.load();
        if (now() - backAt > 60) {
            long playPages = pb - lastPlayBack;
            long allPages = b - lastBack;
            // Only raise "deck audio taken" when an actively playing deck lost >= 8 MB in the last minute.
            if (playPages >= (long)((8u << 20) / kPage)) {
                logf("audiomem: brought %ld pages (%.1f MB) of playing deck audio back into memory in the last %.0f s: macOS is taking memory away "
                     "(swap in use %.1f GB)", playPages, playPages * kPage / 1048576.0, now() - backAt, swapUsedGb());
                takenAt = now();
            } else if (allPages >= (long)((16u << 20) / kPage) && pressure >= 2) {
                logf("audiomem: prefetched %ld pages (%.1f MB) of deck audio in the last %.0f s (swap in use %.1f GB)",
                     allPages, allPages * kPage / 1048576.0, now() - backAt, swapUsedGb());
            }
            lastBack = b, lastPlayBack = pb, backAt = now();
        }
        if (now() - swapAt >= 30) {  // (a sysctl: cheap, but there is no need for it more often)
            // Swap in use alone says little: macOS leaves swapped pages where they are until they are needed.
            // Alert only on real active shortage: playing deck audio evicted (Problem), Critical pressure (Problem),
            // or Yellow pressure combined with active swap-outs (>32 MB in 30 s) (Warn).
            static uint64_t lastOuts = swapOuts();
            uint64_t outs = swapOuts();
            bool swapping = outs - lastOuts > (32u << 20) / kPage;
            lastOuts = outs;
            swapAt = now();
            double swap = swapUsedGb();
            int curPressure = pressureLevel();
            char text[96];
            snprintf(text, sizeof text, "%.1f GB of swap in use: this Mac is short of memory", swap);
            bool taken = now() - takenAt < 120;
            if (curPressure >= 4 || (taken && curPressure >= 2))
                attention::raise("audiomem.swap", attention::Problem, text,
                                 "macOS took playing deck audio out of memory: close other apps, or set a larger audio buffer (256 or 512) in rekordbox.",
                                 90);
            else if (curPressure >= 2 && swapping && swap >= 2)
                attention::raise("audiomem.swap", attention::Warn, text,
                                 "Close other apps before a set: audio is the first thing to notice.",
                                 90);
            else attention::clear("audiomem.swap");
        }
    }
}

void init() {
    g_fx = opt::fx.integer() != 0;
    int maxMb = opt::fxMaxMb.integer();
    if (maxMb > 0) {
        g_fxBudgetBytes = (size_t)maxMb << 20;
    } else {
        uint64_t mem = 0; size_t n = sizeof mem;
        if (sysctlbyname("hw.memsize", &mem, &n, nullptr, 0) == 0 && mem <= (16ULL << 30))
            g_fxBudgetBytes = 192ULL << 20;  // <=16 GB Mac: don't wire 654 MB of FX rings and push macOS into swap
    }
    g_decks = opt::decks.integer() != 0;
    g_lazy = opt::lazy.integer() != 0;
    int a = opt::ahead.integer();
    g_ahead = a < 2 ? 2 : a > 120 ? 120 : a;
    double swap = swapUsedGb();
    if (swap >= 2 && pressureLevel() >= 2)
        logf("audiomem: %.1f GB of swap in use: this Mac is short of memory, and audio is the first thing to notice. Closing other apps before a set helps", swap);
    else if (swap >= 2)
        logf("audiomem: %.1f GB of swap in use, left from before (memory pressure normal): not a shortage now", swap);
    std::thread(keeper).detach();
}

void tick() {
    void* e = engine();
    int n = deckCount();
    for (int ch = 0; ch < 8; ch++) {
        bool loaded = ch < n && deckLoaded(ch);
        g_deck[ch].ms = loaded && e ? at<int (*)(void*, int)>(A_getPlayingTime)(e, ch) : 0;
        g_deck[ch].playing = loaded && deckPlaying(ch);
        g_deck[ch].loaded = loaded;
    }
    // Test commands: "state", and "fx|decks|lazy|code 0|1" switch one part while rekordbox runs (measuring with and without).
    std::string c = devCommand("audiomem");
    if (c.empty()) return;
    bool v = c.size() > 2 && c.back() == '1';
    if (!c.compare(0, 3, "fx ")) { g_fx = v; if (!v) unpinRings(); }
    else if (!c.compare(0, 6, "decks ")) g_decks = v;
    else if (!c.compare(0, 5, "lazy ")) g_lazy = v;
    else if (!c.compare(0, 5, "code ")) g_readCode = v;
    else if (c != "state") return;
    summary(("command '" + c + "': ").c_str());
}

}  // namespace

RBM_MOD({.name = "audiomem", .init = init, .tick = tick, .enabled = &g_on,
         .title = "Audio memory",
         .about = "Keeps the memory rekordbox's audio works with in RAM, so playback doesn't click when the Mac runs short of memory.",
         .area = "decks", .order = 60});

// ---- hooks -------------------------------------------------------------------------------------------------------

// RingBuffer's constructors and getMemory: bzero(buffer, bytes) right after new float[n]. The RingBuffer itself is
// in x19 there (the trampoline hands it on; x86_64: r12 in the constructors, r14 in getMemory); the hook is entered
// by a jump, so one frame up is that function's own return address: who made the buffer (all three keep a frame
// pointer in both halves).
extern "C" void rbm_ring_zero(void* p, size_t n, void* obj, int which) {
    void (*orig)(void*, size_t) = which == 0 ? RBM_ORIG(ring_zero0, void (*)(void*, size_t))
                                : which == 1 ? RBM_ORIG(ring_zero1, void (*)(void*, size_t)) : RBM_ORIG(ring_zero2, void (*)(void*, size_t));
    orig(p, n);
    ringMade(p, n, obj, __builtin_return_address(1));
}
#if defined(__aarch64__)
#define RING_ZERO(i)                                                                                   \
    asm(".text\n.p2align 2\n.globl _rbm_hook_ring_zero" #i "\n_rbm_hook_ring_zero" #i ":\n"            \
        "mov x2, x19\nmov w3, #" #i "\nb _rbm_ring_zero\n");
RING_ZERO(0)
RING_ZERO(1)
RING_ZERO(2)
#elif defined(__x86_64__)
#define RING_ZERO(i, reg)                                                                              \
    asm(".text\n.p2align 4\n.globl _rbm_hook_ring_zero" #i "\n_rbm_hook_ring_zero" #i ":\n"            \
        "movq %" #reg ", %rdx\nmovl $" #i ", %ecx\njmp _rbm_ring_zero\n");
RING_ZERO(0, r12)
RING_ZERO(1, r12)
RING_ZERO(2, r14)
#endif
// ... and delete[] buffer (x86_64: the destructors' delete[] is a tail call, which a plain hook takes as it is).
#define RING_FREE(i)                                                         \
    extern "C" void rbm_hook_ring_free##i(void* p) {                        \
        ringFreed(p);                                                        \
        RBM_ORIG(ring_free##i, void (*)(void*))(p);                          \
    }
RING_FREE(0)
RING_FREE(1)
RING_FREE(2)

// PageBuffer<Float4>::PageBuffer(pageSize, numPages), from the three places that build one.
#define PAGEBUF_CTOR(i)                                                                              \
    extern "C" void* rbm_hook_pagebuf_ctor##i(void* self, int pageSize, int numPages) {             \
        return bufCtor(RBM_ORIG(pagebuf_ctor##i, void* (*)(void*, int, int)), self, pageSize, numPages); \
    }
PAGEBUF_CTOR(0)
PAGEBUF_CTOR(1)
PAGEBUF_CTOR(2)

// Inside it: one new[] per chunk ...
#if defined(__x86_64__)
// (x86_64: posix_memalign(&p, 16, n), freed with free. calloc's blocks are 16-byte aligned, as every malloc block.)
extern "C" int rbm_hook_pagebuf_new(void** out, size_t align, size_t n) {
    void* p = nullptr;
    int r = 0;
    Buf* b = t_building;
    if (b && g_lazy && n >= kPage && align <= 16) {
        if ((p = calloc(1, n))) *out = p, t_fresh = p, g_lazyChunks++, g_lazyBytes += (long)n;
    }
    if (!p) r = RBM_ORIG(pagebuf_new, int (*)(void**, size_t, size_t))(out, align, n), p = r == 0 ? *out : nullptr;
    if (b && p) {
        if (b->chunks.empty()) b->chunkBytes = n;
        if (n == b->chunkBytes) b->chunks.push_back((char*)p);
    }
    return r;
}
#else
extern "C" void* rbm_hook_pagebuf_new(size_t n) {
    void* p = nullptr;
    Buf* b = t_building;
    if (b && g_lazy && n >= kPage) {
        // Zero from the system, not touched here. operator delete[] frees it like any other block (rekordbox uses
        // the standard operator new, which is malloc).
        if ((p = calloc(1, n))) t_fresh = p, g_lazyChunks++, g_lazyBytes += (long)n;
    }
    if (!p) p = RBM_ORIG(pagebuf_new, void* (*)(size_t))(n);
    if (b && p) {
        if (b->chunks.empty()) b->chunkBytes = n;
        if (n == b->chunkBytes) b->chunks.push_back((char*)p);
    }
    return p;
}
#endif

// ... and its bzero.
extern "C" void rbm_hook_pagebuf_zero(void* p, size_t n) {
    if (p && p == t_fresh) return;
    RBM_ORIG(pagebuf_zero, void (*)(void*, size_t))(p, n);
}

// ~PageBuffer: delete[] of each chunk (x86_64: free).
extern "C" void rbm_hook_pagebuf_free(void* p) {
    if (p) {
        std::unique_lock<std::mutex> l(st().lock);
        auto it = st().chunkOf.find(p);
        if (it != st().chunkOf.end()) {
            Buf* b = it->second.first;
            b->chunks[it->second.second] = nullptr;
            st().chunkOf.erase(it);
            if (--b->alive <= 0) {
                for (size_t i = 0; i < st().bufs.size(); i++)
                    if (st().bufs[i] == b) { st().bufs.erase(st().bufs.begin() + i); break; }
                delete b;
            }
            while (st().busyChunk == p) st().busyCv.wait(l);
        }
    }
    RBM_ORIG(pagebuf_free, void (*)(void*))(p);
}
