// parallel: rekordbox's audio pass on three cores instead of one.
//
// CBeatAnalyzeThread::analyze reads the track in blocks and feeds each block, one after the other on the
// analysis thread, to the beat detector (BALibWrapper::SetSample, ~55% of the pass) and the waveform
// builder (WaveCreator::readWaveData, ~35%). The two are independent objects that only read the block,
// so each gets its own serial worker queue: the analysis thread copies the block, hands it over and goes
// on decoding the next one. Every block still reaches each object in order, so the results are the same.
// All exits of the block loop wait for both queues before rekordbox reads the results.
//   config: parallel=0 to disable
#include "../core/rbmod.h"
#include "fastwave_dsp.h"
#include <string.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <string>
#include <vector>

using namespace rbm;

static volatile bool g_on = true;
static const size_t kBatch = 16;      // blocks per queue dispatch (cuts GCD/mutex overhead ~16x)
static const long kMaxBatches = 16;   // batches in flight across both queues (up to 128 blocks ahead per queue)

namespace {  // file-local (one dylib: same-named types in two mods would share their implicit members)
struct BlockPool;
struct Block {
    std::vector<float> l, r;
    std::atomic<int> refs{0};
    BlockPool* pool = nullptr;
};

// Intrusive ref-counted handle to an immutable Block shared between the beats and wave queues (zero control-block allocs).
struct BlockRef {
    Block* p = nullptr;
    BlockRef() = default;
    explicit BlockRef(Block* b) : p(b) { if (p) p->refs.fetch_add(1, std::memory_order_relaxed); }
    BlockRef(const BlockRef& o) : p(o.p) { if (p) p->refs.fetch_add(1, std::memory_order_relaxed); }
    BlockRef(BlockRef&& o) noexcept : p(o.p) { o.p = nullptr; }
    BlockRef& operator=(const BlockRef& o) {
        if (this != &o) { reset(); p = o.p; if (p) p->refs.fetch_add(1, std::memory_order_relaxed); }
        return *this;
    }
    BlockRef& operator=(BlockRef&& o) noexcept {
        if (this != &o) { reset(); p = o.p; o.p = nullptr; }
        return *this;
    }
    ~BlockRef() { reset(); }
    void reset();
    Block* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// Counts free batch slots in the two queues (std::counting_semaphore would do too; this one has no maximum).
struct Room {
    std::mutex m;
    std::condition_variable cv;
    long n;
    explicit Room(long n) : n(n) {}
    void wait() {
        std::unique_lock<std::mutex> l(m);
        cv.wait(l, [&] { return n > 0; });
        n--;
    }
    void signal() {
        { std::lock_guard<std::mutex> l(m); n++; }
        cv.notify_one();
    }
};

// Per analysis thread.
struct BlockPool {
    std::mutex m;
    std::vector<Block*> free;
    BlockRef acquire(const float* l, const float* r, size_t n) {
        Block* b = nullptr;
        {
            std::lock_guard<std::mutex> lk(m);
            if (!free.empty()) {
                b = free.back();
                free.pop_back();
            }
        }
        if (!b) b = new Block;
        b->l.assign(l, l + n);
        if (r && r != l) b->r.assign(r, r + n);
        else b->r.clear();
        b->pool = this;
        b->refs.store(0, std::memory_order_relaxed);
        return BlockRef(b);
    }
    void recycle(Block* b) {
        if (!b) return;
        std::unique_lock<std::mutex> lk(m);
        if (free.size() < (size_t)kMaxBatches * kBatch + 2 * kBatch) {
            free.push_back(b);
            return;
        }
        lk.unlock();
        delete b;
    }
};

inline void BlockRef::reset() {
    if (p) {
        Block* b = p;
        p = nullptr;
        if (b->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) b->pool->recycle(b);
    }
}

struct BeatsItem {
    bool (*orig)(void*, float*, float*, int);
    void* wrapper;
    BlockRef b;
    bool hasR;
    int n;
};
struct WaveItem {
    void (*orig)(void*, float*, float*, unsigned long);
    void* creator;
    BlockRef b;
    bool hasR;
    unsigned long n;
};

struct Pipe {
    plat::Queue beats{"rbmods.parallel.beats"};
    plat::Queue wave{"rbmods.parallel.wave"};
    BlockPool pool;
    Room room{kMaxBatches};
    bool busy = false;
    enum class LastSrc { None, Beats, Wave };
    LastSrc lastSrc = LastSrc::None;
    const float* lastL = nullptr;
    const float* lastR = nullptr;
    size_t lastN = 0;
    BlockRef lastBlock;
    std::vector<BeatsItem> beatsBatch;
    std::vector<WaveItem> waveBatch;
#if defined(__aarch64__) && defined(__APPLE__)
    fastwave_dsp::Scratch waveScratch;
#endif
    Pipe() {
        beatsBatch.reserve(kBatch);
        waveBatch.reserve(kBatch);
    }
};
}  // namespace
static thread_local Pipe* t_pipe;

static Pipe& pipe() {
    if (!t_pipe) t_pipe = new Pipe;  // analysis threads are reused, so one per thread for good
    return *t_pipe;
}

static void submit(plat::Queue& q, std::function<void()> job) {
    Pipe& p = pipe();
    p.busy = true;
    p.room.wait();
    Room* room = &p.room;
    q.async([job = std::move(job), room] {
        job();
        room->signal();
    });
}

// Deduplicates the block copy when an_setSample and an_readWave receive the same (l, r, n) in one loop iteration.
// Only shares across the *other* consumer and clears the slot once consumed so subsequent iterations (which reuse
// the same reader buffers with new audio) always copy fresh samples.
static BlockRef acquireBlock(Pipe& p, Pipe::LastSrc src, const float* l, const float* r, size_t n) {
    if (p.lastSrc != Pipe::LastSrc::None && p.lastSrc != src && p.lastL == l && p.lastR == r && p.lastN == n && p.lastBlock) {
        BlockRef b = std::move(p.lastBlock);
        p.lastSrc = Pipe::LastSrc::None;
        return b;
    }
    BlockRef b = p.pool.acquire(l, r, n);
    p.lastSrc = src;
    p.lastL = l;
    p.lastR = r;
    p.lastN = n;
    p.lastBlock = b;
    return b;
}

static void flushBeats(Pipe& p) {
    if (p.beatsBatch.empty()) return;
    auto batch = std::make_shared<std::vector<BeatsItem>>();
    batch->swap(p.beatsBatch);
    p.beatsBatch.reserve(kBatch);
    submit(p.beats, [batch = std::move(batch)] {
        for (auto& it : *batch) {
            float* bl = it.b->l.data();
            float* br = it.b->r.empty() ? (it.hasR ? bl : nullptr) : it.b->r.data();
            it.orig(it.wrapper, bl, br, it.n);
            it.b.reset();
        }
    });
}

#if defined(__aarch64__) && defined(__APPLE__)
static const Offset O_wcOutA{0x6a0, "__ZN8analyzer11WaveCreator12readWaveDataEPfS1_m", "ldr x19", 7};
static const Offset O_wcOutB{0x6a8, "__ZN8analyzer11WaveCreator12readWaveDataEPfS1_m", "ldr x19", 19};
static const Offset O_wcOutC{0x6b0, "__ZN8analyzer11WaveCreator12readWaveDataEPfS1_m", "ldr x19", 31};
static bool simdWaveLayoutOk() {
    return (size_t)O_wcOutA == 0x6a0 && (size_t)O_wcOutB == 0x6a8 && (size_t)O_wcOutC == 0x6b0;
}
#endif

static void flushWave(Pipe& p) {
    if (p.waveBatch.empty()) return;
    auto batch = std::make_shared<std::vector<WaveItem>>();
    batch->swap(p.waveBatch);
    p.waveBatch.reserve(kBatch);
#if defined(__aarch64__) && defined(__APPLE__)
    fastwave_dsp::Scratch* sc = &p.waveScratch;
    bool useSimd = simdWaveLayoutOk();
    submit(p.wave, [batch = std::move(batch), sc, useSimd] {
        for (auto& it : *batch) {
            float* bl = it.b->l.data();
            float* br = it.b->r.empty() ? (it.hasR ? bl : nullptr) : it.b->r.data();
            if (!useSimd || !fastwave_dsp::readWaveDataFast(it.creator, bl, br, it.n, *sc))
                it.orig(it.creator, bl, br, it.n);
            it.b.reset();
        }
    });
#else
    submit(p.wave, [batch = std::move(batch)] {
        for (auto& it : *batch) {
            float* bl = it.b->l.data();
            float* br = it.b->r.empty() ? (it.hasR ? bl : nullptr) : it.b->r.data();
            it.orig(it.creator, bl, br, it.n);
            it.b.reset();
        }
    });
#endif
}

extern "C" bool rbm_hook_an_setSample(void* wrapper, float* l, float* r, int n) {
    auto orig = RBM_ORIG(an_setSample, bool (*)(void*, float*, float*, int));
    if (!g_on || n <= 0 || !l) {
        if (t_pipe) {
            t_pipe->lastSrc = Pipe::LastSrc::None;
            t_pipe->lastBlock.reset();
            flushBeats(*t_pipe);
            if (t_pipe->busy) t_pipe->beats.sync([] {});  // keep the order
        }
        return orig(wrapper, l, r, n);
    }
    Pipe& p = pipe();
    BlockRef b = acquireBlock(p, Pipe::LastSrc::Beats, l, r, (size_t)n);
    p.beatsBatch.push_back(BeatsItem{orig, wrapper, std::move(b), r != nullptr, n});
    if (p.beatsBatch.size() >= kBatch) flushBeats(p);
    return true;  // (unused by the caller)
}

// quickdeck shows the overview waveform while the track is still being read: every so often (it says when) it gets
// the waveform builder between two blocks, on the queue that feeds it, so that it sees every block before and none
// half done.
static void partialOverview(void* creator, bool queued) {
    auto due = service<bool (*)(const char**, const void**)>("quickdeck.waveDue");
    const char* uri = nullptr;
    const void* thread = nullptr;
    if (!due || !due(&uri, &thread)) return;
    auto show = service<void (*)(const void*, const char*, const void*)>("quickdeck.partialWave");
    if (!show) return;
    if (!queued) return show(creator, uri, thread);
    Pipe& p = pipe();
    flushWave(p);
    std::string u = uri;
    submit(p.wave, [=] { show(creator, u.c_str(), thread); });
}

extern "C" void rbm_hook_an_readWave(void* creator, float* l, float* r, unsigned long n) {
    auto orig = RBM_ORIG(an_readWave, void (*)(void*, float*, float*, unsigned long));
    if (!g_on || n == 0 || !l) {
        if (t_pipe) {
            t_pipe->lastSrc = Pipe::LastSrc::None;
            t_pipe->lastBlock.reset();
            flushWave(*t_pipe);
            if (t_pipe->busy) t_pipe->wave.sync([] {});
        }
        orig(creator, l, r, n);
        partialOverview(creator, false);
        return;
    }
    Pipe& p = pipe();
    BlockRef b = acquireBlock(p, Pipe::LastSrc::Wave, l, r, (size_t)n);
    p.waveBatch.push_back(WaveItem{orig, creator, std::move(b), r != nullptr, n});
    if (p.waveBatch.size() >= kBatch) flushWave(p);
    partialOverview(creator, true);
}

extern "C" void rbm_hook_an_loopEnd(void* scratch) {
    if (Pipe* p = t_pipe; p) {
        p->lastSrc = Pipe::LastSrc::None;
        p->lastBlock.reset();
        flushBeats(*p);
        flushWave(*p);
        if (p->busy) {
            double t0 = now();
            p->beats.sync([] {});
            double t1 = now();
            p->wave.sync([] {});
            double t2 = now();
            p->busy = false;
            if (t2 - t0 > 0.05)
                logf("parallel: waited %.2fs (beats %.2fs, wave %.2fs)", t2 - t0, t1 - t0, t2 - t1);
        }
    }
    RBM_ORIG(an_loopEnd, void (*)(void*))(scratch);
}

#ifndef _WIN32
static const Addr A_waveWhole{"__ZN8analyzer11WaveCreator19createWholeWaveDataEv"};
static const Addr A_waveColor{"__ZN8analyzer11WaveCreator19createColorWaveDataEv"};
static const Addr A_wave3Whole{"__ZN8analyzer11WaveCreator25create3BandsWholeWaveDataEv"};
static const Addr A_wave3Zoom{"__ZN8analyzer11WaveCreator24create3BandsZoomWaveDataEv"};
#endif
// windows-optional: an_createWave
// WaveCreator::createWave builds four independent waveform views sequentially; fan them out across cores.
extern "C" void rbm_hook_an_createWave(void* creator, bool whole, bool color, bool bandWhole, bool bandZoom) {
    auto orig = RBM_ORIG(an_createWave, void (*)(void*, bool, bool, bool, bool));
#ifndef _WIN32
    if (g_on && creator) {
        typedef void (*BuildFn)(void*);
        BuildFn fns[4];
        int n = 0;
        if (whole) fns[n++] = at<BuildFn>(A_waveWhole);
        if (color) fns[n++] = at<BuildFn>(A_waveColor);
        if (bandWhole) fns[n++] = at<BuildFn>(A_wave3Whole);
        if (bandZoom) fns[n++] = at<BuildFn>(A_wave3Zoom);
        if (n >= 2) {
            plat::parallelFor((size_t)n, [&](size_t i) { fns[i](creator); });
            return;
        }
    }
#endif
    orig(creator, whole, color, bandWhole, bandZoom);
}

RBM_MOD({.name = "parallel", .enabled = &g_on,
         .title = "Analysis on three cores",
         .about = "Spreads the heaviest part of analysing a track over three cores instead of one.",
         .area = "analysis", .order = 70});
