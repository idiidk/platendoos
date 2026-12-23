// fastviterbi: optimizes madmom::HiddenMarkovModel::viterbi (rekordbox's high-precision beat/downbeat decoder)
// and fixes its 32-bit backpointer index overflow on very long recordings.
//
// rekordbox's madmom::HiddenMarkovModel<BarTransitionModel, RNNDownBeatTrackingObservationModel>::viterbi:
//  1. Copies every transition array out of nc::NdArray via toStlVector() and recomputes nc::log() on every track.
//  2. Copies the entire Viterbi score vector with std::vector<double>::assign() on every frame instead of swapping
//     two buffers.
//  3. Adds the per-state constant observation log-density inside the inner incoming-edge loop and stores best score /
//     backpointer to RAM on every improvement (forcing pointer-aliasing reloads of pointers[s+1]).
//  4. Computes the backpointer matrix size (num_states * num_frames) in 32-bit registers (mul w22, w25, w23), which
//     overflows modulo 2^32 on multi-hour DJ mixes and causes an under-allocated heap buffer / OOB write.
//
// This replaces viterbi() with a cache-friendly, register-accumulated, pointer-swapping 64-bit-indexed decoder that
// caches pre-logged transition tables across tracks.
//   config: fastviterbi=0 to disable; fastviterbi_check=1 (debug) compares against rekordbox's original and logs diffs
#include "../core/rbmod.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

using namespace rbm;

namespace opt {
const Setting check{"fastviterbi_check", false, {.label = "Verify fast Viterbi output against rekordbox", .debug = true}};
}  // namespace opt

static volatile bool g_on = true;
static volatile bool g_check = false;

namespace {

// Exact memory layout of NumCpp's nc::NdArray<T> in rekordbox 7 (arm64 and x86_64, 0x28 bytes).
template <typename T>
struct NcArray {
    uint32_t endianess;  // +0x00
    uint32_t rows;       // +0x04
    uint32_t cols;       // +0x08
    uint32_t size;       // +0x0c
    uint32_t pad;        // +0x10
    T*       array;      // +0x18 (allocated with ::operator new, freed with ::operator delete)
    uint8_t  ownsPtr;    // +0x20
    uint8_t  pad2[7];    // +0x21..+0x27
};
static_assert(sizeof(NcArray<uint32_t>) == 0x28, "NcArray size mismatch");
static_assert(offsetof(NcArray<uint32_t>, rows) == 0x04, "NcArray::rows offset mismatch");
static_assert(offsetof(NcArray<uint32_t>, cols) == 0x08, "NcArray::cols offset mismatch");
static_assert(offsetof(NcArray<uint32_t>, size) == 0x0c, "NcArray::size offset mismatch");
static_assert(offsetof(NcArray<uint32_t>, array) == 0x18, "NcArray::array offset mismatch");
static_assert(offsetof(NcArray<uint32_t>, ownsPtr) == 0x20, "NcArray::ownsPtr offset mismatch");

// Return type of HiddenMarkovModel::viterbi: std::pair<nc::NdArray<uint32_t>, double> (0x30 bytes, sret on arm64 & x86_64).
struct ViterbiResult {
    NcArray<uint32_t> path;  // +0x00..+0x27
    double logProb;          // +0x28
};
static_assert(sizeof(ViterbiResult) == 0x30, "ViterbiResult size mismatch");
static_assert(offsetof(ViterbiResult, logProb) == 0x28, "ViterbiResult::logProb offset mismatch");

struct LogTableEntry {
    uint64_t hash = 0;
    size_t numStates = 0;
    size_t numTrans = 0;
    std::vector<double> logProbs;
    std::vector<double> logInit;
};

constexpr size_t kLogCacheCap = 8;
std::mutex g_cacheMu;
std::vector<std::shared_ptr<const LogTableEntry>> g_logCache;
std::atomic<long> g_calls{0}, g_cacheHits{0}, g_checkMismatches{0};

uint64_t hashDoubles(const double* a, size_t na, const double* b, size_t nb) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const double* p, size_t n) {
        h = (h ^ n) * 1099511628211ull;
        if (!p || !n) return;
        for (size_t i = 0; i < n; ++i) {
            uint64_t bits;
            memcpy(&bits, p + i, 8);
            h = (h ^ bits) * 1099511628211ull;
        }
    };
    mix(a, na);
    mix(b, nb);
    return h;
}

std::shared_ptr<const LogTableEntry> getLogTables(const double* probs, size_t numTrans,
                                                  const double* init, size_t numStates) {
    uint64_t h = hashDoubles(probs, numTrans, init, numStates);
    {
        std::lock_guard<std::mutex> l(g_cacheMu);
        for (auto& e : g_logCache) {
            if (e->hash == h && e->numStates == numStates && e->numTrans == numTrans) {
                g_cacheHits.fetch_add(1, std::memory_order_relaxed);
                return e;
            }
        }
    }
    auto entry = std::make_shared<LogTableEntry>();
    entry->hash = h;
    entry->numStates = numStates;
    entry->numTrans = numTrans;
    entry->logProbs.resize(numTrans);
    for (size_t i = 0; i < numTrans; ++i) entry->logProbs[i] = std::log(probs[i]);
    entry->logInit.resize(numStates);
    for (size_t i = 0; i < numStates; ++i) entry->logInit[i] = std::log(init[i]);
    {
        std::lock_guard<std::mutex> l(g_cacheMu);
        if (g_logCache.size() >= kLogCacheCap) g_logCache.erase(g_logCache.begin());
        g_logCache.push_back(entry);
    }
    return entry;
}

ViterbiResult runFastViterbi(const void* hmm, const NcArray<float>* obs, bool* ok) {
    *ok = false;
    ViterbiResult empty{{0, 1, 0, 0, 0, nullptr, 0, {}}, -std::numeric_limits<double>::infinity()};
    if (!hmm || !obs) return empty;

    const char* base = (const char*)hmm;
    const auto& statesArr   = *(const NcArray<uint32_t>*)(base + 0x00);
    const auto& ptrsArr     = *(const NcArray<uint32_t>*)(base + 0x28);
    const auto& probsArr    = *(const NcArray<double>*)(base + 0x50);
    const void* obsModel    = (const void*)(base + 0x130);
    const auto& obsPtrsArr  = *(const NcArray<uint32_t>*)(base + 0x138);
    const auto& initArr     = *(const NcArray<double>*)(base + 0x168);

    uint32_t numFrames = obs->rows;
    if (ptrsArr.size <= 1 || numFrames == 0) return empty;
    size_t numStates = (size_t)(ptrsArr.size - 1);
    size_t numTrans = (size_t)probsArr.size;

    if (!statesArr.array || !ptrsArr.array || !probsArr.array || !obsPtrsArr.array || !initArr.array) return empty;
    if (statesArr.size < numTrans || obsPtrsArr.size < numStates || initArr.size < numStates) return empty;

    // Call virtual RNNDownBeatTrackingObservationModel::log_densities(obs) (vtable slot 0).
    using LogDensFn = NcArray<float> (*)(const void*, const NcArray<float>*);
    void** obsVt = *(void***)obsModel;
    if (!obsVt || !obsVt[0]) return empty;
    NcArray<float> logDens = ((LogDensFn)obsVt[0])(obsModel, obs);
    auto freeLogDens = [&]() {
        if (logDens.ownsPtr && logDens.array) {
            ::operator delete(logDens.array);
            logDens.array = nullptr;
            logDens.ownsPtr = 0;
        }
    };
    if (!logDens.array || logDens.rows < numFrames || logDens.cols == 0) {
        freeLogDens();
        return empty;
    }

    const uint32_t* __restrict states = statesArr.array;
    const uint32_t* __restrict ptrs   = ptrsArr.array;
    const uint32_t* __restrict obsPtrs = obsPtrsArr.array;
    const float* __restrict densData  = logDens.array;
    const size_t densCols = (size_t)logDens.cols;

    // Validate all CSR/observation indices once up front so the inner loop is bounds-safe even across updates.
    if (ptrs[numStates] > numTrans) { freeLogDens(); return empty; }
    for (size_t s = 0; s < numStates; ++s) {
        if (obsPtrs[s] >= densCols || ptrs[s] > ptrs[s + 1]) { freeLogDens(); return empty; }
    }
    for (size_t j = 0; j < ptrs[numStates]; ++j) {
        if (states[j] >= numStates) { freeLogDens(); return empty; }
    }

    auto logs = getLogTables(probsArr.array, numTrans, initArr.array, numStates);
    const double* __restrict logProbs = logs->logProbs.data();

    // 64-bit backpointer index calculation (fixes rekordbox's 32-bit mul w22, w25, w23 overflow on multi-hour mixes).
    if ((size_t)numFrames > std::numeric_limits<size_t>::max() / numStates) {
        freeLogDens();
        return empty;
    }
    const size_t bpElems = numStates * (size_t)numFrames;

    // Reuse thread-local buffers across tracks to avoid repeated large allocations; release oversized buffers afterwards.
    static thread_local std::vector<double> t_prev, t_cur;
    static thread_local std::vector<uint32_t> t_bp;
    t_prev.assign(logs->logInit.begin(), logs->logInit.end());
    t_cur.resize(numStates);
    try {
        t_bp.resize(bpElems);
    } catch (...) {
        freeLogDens();
        return empty;
    }

    double* __restrict prev = t_prev.data();
    double* __restrict cur  = t_cur.data();
    uint32_t* __restrict bp = t_bp.data();
    const double negInf = -std::numeric_limits<double>::infinity();

    for (size_t t = 0; t < (size_t)numFrames; ++t) {
        const float* __restrict densRow = densData + t * densCols;
        uint32_t* __restrict bpRow = bp + t * numStates;
        uint32_t pStart = ptrs[0];
        for (size_t s = 0; s < numStates; ++s) {
            uint32_t pEnd = ptrs[s + 1];
            if (pStart >= pEnd) {
                cur[s] = negInf;
                pStart = pEnd;
                continue;
            }
            uint32_t obsIdx = obsPtrs[s];
            double obsD = (double)densRow[obsIdx];
            double best = negInf;
            uint32_t bestPrev = 0;
            for (uint32_t j = pStart; j < pEnd; ++j) {
                uint32_t st = states[j];
                double cand = prev[st] + logProbs[j];
                if (cand > best) {
                    best = cand;
                    bestPrev = st;
                }
            }
            cur[s] = best + obsD;
            bpRow[s] = bestPrev;
            pStart = pEnd;
        }
        std::swap(prev, cur);
    }

    // Argmax over final frame's scores (now in `prev`).
    uint32_t bestState = 0;
    double bestScore = prev[0];
    for (size_t s = 1; s < numStates; ++s) {
        if (prev[s] > bestScore) {
            bestScore = prev[s];
            bestState = (uint32_t)s;
        }
    }

    uint32_t* outPath = (uint32_t*)::operator new((size_t)numFrames * sizeof(uint32_t));
    uint32_t curState = bestState;
    for (size_t t = numFrames; t-- > 0;) {
        outPath[t] = curState;
        curState = bp[t * numStates + curState];
    }

    freeLogDens();
    // Don't retain gigantic (>128 MB) thread-local backpointer buffers after analyzing a long DJ mix.
    if (t_bp.capacity() > (32u * 1024u * 1024u)) {
        std::vector<uint32_t>().swap(t_bp);
    }

    *ok = true;
    return ViterbiResult{{0, 1, numFrames, numFrames, 0, outPath, 1, {}}, bestScore};
}

}  // namespace

// windows-optional: madmom_viterbi
extern "C" ViterbiResult rbm_hook_madmom_viterbi(const void* hmm, const NcArray<float>* obs) {
    auto orig = RBM_ORIG(madmom_viterbi, ViterbiResult (*)(const void*, const NcArray<float>*));
#ifndef _WIN32
    if (!g_on) return orig(hmm, obs);
    bool ok = false;
    ViterbiResult fast = runFastViterbi(hmm, obs, &ok);
    if (!ok) return orig(hmm, obs);
    g_calls.fetch_add(1, std::memory_order_relaxed);
    if (g_check) {
        ViterbiResult ref = orig(hmm, obs);
        bool same = (ref.path.size == fast.path.size) &&
                    (std::abs(ref.logProb - fast.logProb) <= 1e-6 * (1.0 + std::abs(ref.logProb)));
        if (same && ref.path.array && fast.path.array) {
            same = memcmp(ref.path.array, fast.path.array, ref.path.size * sizeof(uint32_t)) == 0;
        }
        if (!same) {
            long m = g_checkMismatches.fetch_add(1, std::memory_order_relaxed) + 1;
            logf("fastviterbi: check mismatch #%ld (ref logProb=%.6f fast=%.6f, frames=%u)",
                 m, ref.logProb, fast.logProb, fast.path.size);
        }
        if (ref.path.ownsPtr && ref.path.array) ::operator delete(ref.path.array);
    }
    return fast;
#else
    return orig(hmm, obs);
#endif
}

static void tick() {
    g_check = opt::check.on();
}

RBM_MOD({.name = "fastviterbi", .tick = tick, .enabled = &g_on,
         .title = "Faster beat decoding",
         .about = "Speeds up madmom's Viterbi beat/downbeat decoder, caches transition logs, and fixes a 32-bit overflow on long mixes.",
         .area = "analysis", .order = 55, .untested = "win", .live = true});
