// betterstems: separate stems with HTDemucs v4 (Hybrid Transformer Demucs, Meta, MIT licence) instead of rekordbox's
// own engine. HTDemucs scores ~9 dB SDR on MUSDB18 against ~5.8 for rekordbox's default (Spleeter) and ~7.7 for its
// quality option (Hybrid Demucs v3), and on the GPU through CoreML it is faster than either of rekordbox's on the CPU
// (~0.25 s per 7.8 s of audio on an M2 Pro).
//
// The model: tools/models/htdemucs_coreml.sh converts Meta's weights to ~/Library/Application Support/rekordbox-mods/
// htdemucs.mlpackage: the network without its STFT and inverse STFT, which are here (dsp.h), exactly as Demucs
// does them. stemcache's engine wrapper calls separate() for a chunk instead of rekordbox's engine, and keeps its
// stems apart from rekordbox's (their cache key has the model's name). Off without the model.
//   config: betterstems=0 to disable
//           betterstems_grid_first=1   0: stems of a track that is being analysed start at once, next to its beat detection
//           betterstems_warmup=1       0: no first run of the model at launch (Apple Silicon)
//           betterstems_slow=0         Windows, Intel Macs: 1: HTDemucs also where it is slow (on the CPU, or on a
//                                      GPU that needs over a second for a segment); 0: rekordbox's own engine separates there
//           betterstems_safe=0         Windows: 1: the GPU without DirectML's graph fusion from the start, 2: in DirectML's
//                                      safe mode (also without the GPU maker's own kernels). Both are tried by
//                                      themselves, in this order, when the GPU gives unusable stems
//           betterstems_live_rest=0    while a deck plays: a rest after each model segment, this many times the segment's
//                                      own time (1 = the stems take twice as long and the GPU is free half the time)
#include <string.h>
#include <string>
#include "../core/rbmod.h"
#include "../engines/dsp.h"
#include "betterstems_backend.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting gridFirst{"betterstems_grid_first", true, {.label = "Wait for the beat grid before separating", .help = "Off: a track's stems start at once, next to its beat detection."}};
const Setting slow{"betterstems_slow", false, {.label = "Use HTDemucs even where it is slow", .help = "Windows and Intel Macs: on the CPU, or on a GPU that needs over a second for a segment.", .restart = true}};
const Setting liveRest{"betterstems_live_rest", 0, {.label = "Rest between segments while a deck plays", .help = "In times the segment's own duration.", .min = 0, .max = 10, .step = 0.5, .advanced = true}};
const Setting warmup{"betterstems_warmup", true, {.label = "Run the model once at launch", .advanced = true}};
}  // namespace opt

static volatile bool g_on = true;

namespace {

// The model's fixed segment (7.8 s at 44.1 kHz) and spectrogram (Demucs' _spec/_ispec: hop = nfft / 4, the signal
// reflect-padded by 1.5 hops so that the frames line up with the waveform branch).
constexpr int kL = 343980, kNfft = 4096, kHop = 1024, kBins = 2048, kFrames = 336;
constexpr int kPadL = kHop / 2 * 3, kPadR = kPadL + kFrames * kHop - kL, kY = kL + kPadL + kPadR;  // 1536, 1620, 347136
constexpr int kSources = 4;  // drums, bass, other, vocals

struct Fft {
    dsp::RealFFT dft{12};  // kNfft = 4096
    std::vector<float> window, winScale, invEnvelope;  // hann; hann * iscale; 1 / overlap-add window-square sum
    Fft() {
        window.resize(kNfft);
        winScale.resize(kNfft);
        const float iscale = sqrtf(kNfft) / kNfft;
        for (int k = 0; k < kNfft; k++) {
            window[k] = 0.5f - 0.5f * cosf(2 * (float)M_PI * k / kNfft);  // periodic
            winScale[k] = window[k] * iscale;
        }
        // torch.istft (center) over kFrames + 4 frames; output sample i is at 2048 + kPadL + i of its overlap-add.
        invEnvelope.resize(kL);
        for (int i = 0; i < kL; i++) {
            int j = kNfft / 2 + kPadL + i;
            double e = 0;
            for (int t = 0; t < kFrames + 4; t++)
                if (j >= t * kHop && j < t * kHop + kNfft) e += (double)window[j - t * kHop] * window[j - t * kHop];
            invEnvelope[i] = e > 1e-11 ? (float)(1.0 / e) : 0.f;
        }
    }
};
const Fft& fft() {
    static Fft f;
    return f;
}

// Demucs' spectrogram of one channel (kL samples) into the model's input: re and im planes, [kBins][kFrames] each.
// Tiled 16 frames at a time so the [kBins][kFrames] transpose writes contiguous 64-byte bursts.
void spectrogram(const float* x, float* re, float* im) {
    const Fft& f = fft();
    constexpr int kTile = 16;
    thread_local std::vector<float> y, frame, tRe, tIm;
    if (y.size() != (size_t)kY) y.resize((size_t)kY);
    if (frame.size() != (size_t)kNfft) frame.resize((size_t)kNfft);
    if (tRe.size() != (size_t)kTile * kBins) tRe.resize((size_t)kTile * kBins);
    if (tIm.size() != (size_t)kTile * kBins) tIm.resize((size_t)kTile * kBins);
    for (int i = 0; i < kPadL; i++) y[i] = x[kPadL - i];
    memcpy(y.data() + kPadL, x, kL * sizeof(float));
    for (int j = 0; j < kPadR; j++) y[kPadL + kL + j] = x[kL - 2 - j];
    const float scale = 0.5f / sqrtf(kNfft);  // the forward FFT is twice the DFT; torch's "normalized"
    for (int t0 = 0; t0 < kFrames; t0 += kTile) {
        int nt = std::min(kTile, kFrames - t0);
        for (int dt = 0; dt < nt; dt++) {
            const float* yp = y.data() + (t0 + dt) * kHop;
            for (int k = 0; k < kNfft; k++) frame[k] = yp[k] * f.window[k];
            float* orr = tRe.data() + (size_t)dt * kBins;
            float* oi = tIm.data() + (size_t)dt * kBins;
            f.dft.forward(frame.data(), orr, oi);
            orr[0] *= scale;
            oi[0] = 0.f;  // DC (oi[0] is the Nyquist bin, which the model doesn't get)
            for (int b = 1; b < kBins; b++) orr[b] *= scale, oi[b] *= scale;
        }
        for (int b = 0; b < kBins; b++) {
            float* dr = re + (size_t)b * kFrames + t0;
            float* di = im + (size_t)b * kFrames + t0;
            for (int dt = 0; dt < nt; dt++) dr[dt] = tRe[(size_t)dt * kBins + b], di[dt] = tIm[(size_t)dt * kBins + b];
        }
    }
}

// The inverse (Demucs' _ispec): one source channel's re and im planes back to kL samples, added to out.
void inverse(const float* re, const float* im, float* out) {
    const Fft& f = fft();
    constexpr int kTile = 16;
    constexpr size_t kAcc = (size_t)(kNfft + (kFrames + 3) * kHop);
    thread_local std::vector<float> acc, frame, tRe, tIm;
    if (acc.size() != kAcc) acc.resize(kAcc);
    memset(acc.data(), 0, kAcc * sizeof(float));
    if (frame.size() != (size_t)kNfft) frame.resize((size_t)kNfft);
    if (tRe.size() != (size_t)kTile * kBins) tRe.resize((size_t)kTile * kBins);
    if (tIm.size() != (size_t)kTile * kBins) tIm.resize((size_t)kTile * kBins);
    for (int t0 = 0; t0 < kFrames; t0 += kTile) {
        int nt = std::min(kTile, kFrames - t0);
        for (int b = 0; b < kBins; b++) {
            const float* sr = re + (size_t)b * kFrames + t0;
            const float* si = im + (size_t)b * kFrames + t0;
            for (int dt = 0; dt < nt; dt++) tRe[(size_t)dt * kBins + b] = sr[dt], tIm[(size_t)dt * kBins + b] = si[dt];
        }
        for (int dt = 0; dt < nt; dt++) {
            float* ir = tRe.data() + (size_t)dt * kBins;
            float* ii = tIm.data() + (size_t)dt * kBins;
            ii[0] = 0.f;  // DC; the Nyquist bin is 0
            f.dft.inverse(ir, ii, frame.data());
            float* a = acc.data() + (t0 + dt + 2) * kHop;  // torch's frame t + 2 (Demucs pads 2 empty frames on each side)
            for (int k = 0; k < kNfft; k++) a[k] += frame[k] * f.winScale[k];
        }
    }
    const float* a = acc.data() + kNfft / 2 + kPadL;
    for (int i = 0; i < kL; i++) out[i] += a[i] * f.invEnvelope[i];
}

}  // namespace

static std::mutex g_lock;  // the model (one prediction at a time: it fills the GPU anyway)
static std::atomic<int> g_state;  // 0 not loaded, 1 loading, 2 loaded, -1 unavailable
static std::string g_version;

static bool segment(const float* l, const float* r, std::vector<float>& out, double* modelTime = nullptr);

#if RBM_MAC_X86 || defined(_WIN32)
using betterstems_backend::kSlowSegment;

// A test signal for one segment: a kick at 120 BPM over a bass note and a little noise (-25 dB).
static void testSignal(std::vector<float>& l, std::vector<float>& r) {
    l.resize(kL), r.resize(kL);
    unsigned seed = 1;
    for (int i = 0; i < kL; i++) {
        double t = (double)i / 44100, beat = fmod(t, 0.5);
        seed = seed * 1664525u + 1013904223u;
        float noise = ((int)(seed >> 16) - 32768) / 32768.f;
        float v = (float)(0.25 * exp(-beat * 20) * sin(2 * M_PI * 55 * beat * (1 + 2 * exp(-beat * 40))) +
                          0.06 * sin(2 * M_PI * 41.2 * t) + 0.01 * noise);
        l[i] = v, r[i] = v * 0.9f;
    }
}
#endif

#if RBM_MAC_X86
// An Intel Mac, as Windows (betterstems_ort.cpp, betterstems_backend.h): HTDemucs is kept only where it is fast. On
// the GPU one segment of the test signal, twice when the first is slow (the first run also builds the GPU's pipeline:
// it is the warm-up Apple Silicon runs too, and it is checked like every segment, below); over kSlowSegment
// rekordbox's own engine separates. On the CPU (gpu=0 betterstems_slow=1) nothing runs at launch.
static bool fastEnough() {
    bool anyway = opt::slow.integer() != 0;
    if (!setting("gpu").integer()) return true;  // (betterstems_slow=1: the backend didn't load it otherwise)
    std::vector<float> l, r, out;
    testSignal(l, r);
    double took = 0;
    for (int i = 0; i < 2 && (i == 0 || took > kSlowSegment); i++) {
        double t;
        if (!segment(l.data(), r.data(), out, &t)) return false;  // (segment said why)
        took = i ? std::min(took, t) : t;
    }
    logf("betterstems: a segment takes %.2f s on the GPU (Core ML)", took);
    if (!anyway && took > kSlowSegment) {
        logf("betterstems: HTDemucs is slow on this GPU (over %.1f s a segment): rekordbox's own engine separates "
             "(betterstems_slow=1 for HTDemucs anyway)", kSlowSegment);
        std::lock_guard<std::mutex> lk(g_lock);
        betterstems_backend::unload();
        return false;
    }
    return true;
}
#endif

#ifdef _WIN32
// Windows: the backend timed the model on silence; on a GPU one segment of the test signal tells, before any track,
// whether its stems are usable (checked like every segment, below: unusable ones try the GPU's safer modes first).
static bool usableHere() {
    if (!betterstems_backend::onGpu()) return true;  // (the CPU computes right, and a segment there fills cores for seconds)
    std::vector<float> l, r, out;
    testSignal(l, r);
    return segment(l.data(), r.data(), out);  // (segment said why not)
}
#endif

static void loadModel() {
    int expect = 0;
    if (!g_state.compare_exchange_strong(expect, 1)) return;
    bool ok = betterstems_backend::load(&g_version);
#if RBM_MAC_X86
    ok = ok && fastEnough();
#elif defined(_WIN32)
    ok = ok && usableHere();
#endif
    g_state = ok ? 2 : -1;
}

#if RBM_MAC_X86 || defined(_WIN32)
// Windows and Intel Macs: whichever GPU is there runs HTDemucs, and one (on Windows: DirectML, its driver, cause
// unknown) gave noise instead of stems. Each segment's stems are checked: finite, and no source, nor what the sources
// leave of the mix, much louder than the mix (with a floor for quiet passages). Unusable stems: the model again in a
// safer mode where there is one (betterstems_backend::safer), else (or unusable there too) HTDemucs is off for the
// session.
const double kLouder = 2, kLeft = 0.5;  // a source's RMS, the sources' sum's error's: at most this times the mix's
static bool usable(const float* l, const float* r, const std::vector<float>& out, std::string* why) {
    double mix = 0, loudest = 0, rest = 0;
    for (int i = 0; i < kL; i++) mix += (double)l[i] * l[i] + (double)r[i] * r[i];
    for (int c = 0; c < 2; c++) {
        const float* in = c ? r : l;
        for (int i = 0; i < kL; i++) {
            double sum = 0;
            for (int s = 0; s < kSources; s++) {
                float v = out[(size_t)(s * 2 + c) * kL + i];
                if (!std::isfinite(v)) {
                    *why = "not finite";
                    return false;
                }
                sum += v;
            }
            rest += (sum - in[i]) * (sum - in[i]);
        }
    }
    for (int s = 0; s < kSources; s++) {
        double e = 0;
        for (int i = 0; i < 2 * kL; i++) e += (double)out[(size_t)s * 2 * kL + i] * out[(size_t)s * 2 * kL + i];
        loudest = std::max(loudest, e);
    }
    double m = sqrt(mix / (2 * kL)), src = sqrt(loudest / (2 * kL)), res = sqrt(rest / (2 * kL)), quiet = 0.01;
    if (src <= kLouder * m + quiet && res <= kLeft * m + quiet) return true;
    char b[128];
    snprintf(b, sizeof b, "the mix at %.1f dB, a source at %.1f dB, the sources' sum off by %.1f dB",
             20 * log10(m + 1e-9), 20 * log10(src + 1e-9), 20 * log10(res + 1e-9));
    *why = b;
    return false;
}
#endif

namespace {
bool active() {
    if (!g_on) return false;
    if (g_state == 0) loadModel();
    return g_state == 2;
}

std::string version() { return active() ? g_version : ""; }
}  // namespace

const double kGridFirst = 8;  // s a segment waits at most for an analysis' beat stage (betterstems_grid_first)

// Persistent per-segment buffers (mix/mag/spec/wave, ~69 MB each) pooled across segments and chunks
// so separation doesn't allocate/fault/free ~69 MB every segment; idle buffers are released after 30 s.
namespace {
struct SegBuf {
    std::vector<float> mix;   // 2 * kL
    std::vector<float> mag;   // 4 * kBins * kFrames
    std::vector<float> spec;  // kSources * 4 * kBins * kFrames
    std::vector<float> wave;  // kSources * 2 * kL
    void ensureIn() {
        if (mix.size() != (size_t)2 * kL) mix.resize((size_t)2 * kL);
        if (mag.size() != (size_t)4 * kBins * kFrames) mag.resize((size_t)4 * kBins * kFrames);
    }
    void ensureOut() {
        if (spec.capacity() < (size_t)kSources * 4 * kBins * kFrames)
            spec.reserve((size_t)kSources * 4 * kBins * kFrames);
        if (wave.capacity() < (size_t)kSources * 2 * kL)
            wave.reserve((size_t)kSources * 2 * kL);
    }
};
std::mutex g_bufPoolLock;
std::vector<std::unique_ptr<SegBuf>> g_bufPool;
double g_bufPoolLastUsed = 0;

struct SegBufGuard {
    std::unique_ptr<SegBuf> buf;
    SegBufGuard() {
        std::lock_guard<std::mutex> lk(g_bufPoolLock);
        g_bufPoolLastUsed = now();
        if (!g_bufPool.empty()) {
            buf = std::move(g_bufPool.back());
            g_bufPool.pop_back();
        } else {
            buf = std::make_unique<SegBuf>();
        }
    }
    ~SegBufGuard() {
        if (!buf) return;
        std::lock_guard<std::mutex> lk(g_bufPoolLock);
        g_bufPoolLastUsed = now();
        if (g_bufPool.size() < 2) g_bufPool.push_back(std::move(buf));
    }
    SegBuf* operator->() { return buf.get(); }
};
}  // namespace

static void prepSegment(SegBuf& b, const float* l, const float* r) {
    b.ensureIn();
    memcpy(b.mix.data(), l, kL * sizeof(float));
    memcpy(b.mix.data() + kL, r, kL * sizeof(float));
    plat::parallelFor(2, [&](size_t c) {
        float* re = b.mag.data() + (size_t)(2 * c) * kBins * kFrames;
        spectrogram(b.mix.data() + (size_t)c * kL, re, re + (size_t)kBins * kFrames);
    });
}

static void waitGridFirst() {
    // The beat grid first. A track loaded on a deck is analysed and separated at the same moment, and the model would
    // share the GPU (or the cores) with Beat This! and rekordbox's beat detection, which the DJ needs sooner than the
    // stems: a segment waits while an analysis is at its beat stage, a few seconds at most. Not while a deck's stems
    // are needed now (a stem control on: stemcache's "stemcache.stemsNeeded"): then the DJ is waiting for the stems.
    if (!opt::gridFirst.integer()) return;
    double t0 = now();
    auto needed = service<bool (*)()>("stemcache.stemsNeeded");
    auto gridBusy = service<bool (*)()>("bettergrid.busy");
    while ((analysisBeatStage() || (gridBusy && gridBusy())) && !(needed && needed()) && now() - t0 < kGridFirst)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    static std::atomic<int> said{0};
    if (now() - t0 >= 0.3 && said++ < 5) logf("betterstems: waited %.1f s for an analysis' beat stage", now() - t0);
}

static bool runPredict(const SegBuf& inB, std::vector<float>& spec, std::vector<float>& wave, int* levelOut, double* modelTime) {
    std::lock_guard<std::mutex> lk(g_lock);
    if (g_state != 2 && g_state != 1) return false;  // (another thread switched HTDemucs off meanwhile)
    std::string err;
    static int timed;  // the first few segments' model time, for the log (CPU vs GPU)
    double t0 = now();
    if (levelOut) *levelOut = betterstems_backend::level();
    if (!betterstems_backend::predict(inB.mix.data(), kL, inB.mag.data(), kBins, kFrames, kSources, spec, wave, &err)) {
        logf("betterstems: prediction failed: %s", err.c_str());
        return false;
    }
    if (modelTime) *modelTime = now() - t0;
    if (timed < 3) logf("betterstems: segment %d took %.2f s in the model", ++timed, now() - t0);
    return true;
}

static void runInverse(const std::vector<float>& spec, std::vector<float>& wave) {
    plat::parallelFor((size_t)kSources * 2, [&](size_t sc) {
        int s = (int)(sc / 2), c = (int)(sc % 2);
        const float* re = spec.data() + (size_t)(s * 4 + 2 * c) * kBins * kFrames;
        inverse(re, re + (size_t)kBins * kFrames, wave.data() + (size_t)sc * kL);
    });
}

static void addWeighted(std::vector<float>& acc, std::vector<float>& sum, const std::vector<float>& weight,
                        const std::vector<float>& wave, int n, int start) {
    for (int j = 0; j < kL; j++) sum[start + j] += weight[j];
    for (int o = 0; o < 8; o++) {
        float* dst = acc.data() + (size_t)o * n + start;
        const float* src = wave.data() + (size_t)o * kL;
        for (int j = 0; j < kL; j++) dst[j] += weight[j] * src[j];
    }
}

// One model segment (kL samples, planar stereo) -> sources (kSources x 2 x kL, into out). *modelTime: the model's
// own time, s.
static bool segment(const float* l, const float* r, std::vector<float>& out, double* modelTime) {
    SegBufGuard sb;
    sb->ensureOut();
    prepSegment(*sb.buf, l, r);
    waitGridFirst();
    for (;;) {
        int level = 0;
        if (!runPredict(*sb.buf, sb->spec, out, &level, modelTime)) return false;
        runInverse(sb->spec, out);
#if RBM_MAC_X86 || defined(_WIN32)
        std::string why;
        if (usable(l, r, out, &why)) return true;
        std::lock_guard<std::mutex> lk(g_lock);
        if (g_state != 2 && g_state != 1) return false;
        // The model again a level safer where there is one (Windows, on the GPU: without DirectML's graph fusion,
        // then DirectML's safe mode), and this segment again; unusable at the safest too: off.
        logf("betterstems: HTDemucs gave unusable stems (%s)", why.c_str());
        if (betterstems_backend::safer(level)) continue;
        g_state = -1;
        logf("betterstems: HTDemucs is off until rekordbox restarts, rekordbox's own engine separates");
        betterstems_backend::unload();
        return false;
#else
        (void)level;
        return true;
#endif
    }
}

static bool separate(const float* inL, const float* inR, int n, float* const out[8]) {
    if (!active() || n <= 0) return false;
    // Segments across the input, overlapping, cross-faded with triangular weights (as Demucs' apply_model); a
    // shorter input is zero-padded around its middle.
    int count = n <= kL ? 1 : (int)ceil((n - kL) / (0.75 * kL)) + 1;
    // Before each segment the caller gets a turn ("stemcache.betweenSegments", on this thread and outside the model's
    // lock): stemcache separates a window at a deck's playhead there when the DJ is waiting for stems, which is one
    // more call of this function, of one segment.
    auto between = service<void (*)()>("stemcache.betweenSegments");
    if (count == 1) {
        if (between) between();
        std::vector<float> l(kL, 0.f), r(kL, 0.f), res;
        int pad = (kL - n) / 2;
        memcpy(l.data() + pad, inL, (size_t)n * sizeof(float));
        memcpy(r.data() + pad, inR, (size_t)n * sizeof(float));
        double segmentAt = now();
        if (!segment(l.data(), r.data(), res)) return false;
        if (double rest = slowdrive::deckPlays() ? opt::liveRest.number() : 0; rest > 0)
            std::this_thread::sleep_for(std::chrono::duration<double>(std::min(0.5, (now() - segmentAt) * rest)));
        for (int o = 0; o < 8; o++) memcpy(out[o], res.data() + (size_t)o * kL + pad, (size_t)n * sizeof(float));
        return true;
    }
    std::vector<float> weight(kL);
    for (int j = 0; j < kL; j++) weight[j] = (float)std::min(j + 1, kL - j) / (kL / 2);
    std::vector<float> acc((size_t)8 * n, 0.f), sum(n, 0.f);
    SegBufGuard sb[2];
    sb[0]->ensureIn(), sb[0]->ensureOut();
    sb[1]->ensureIn(), sb[1]->ensureOut();
    auto segStart = [&](int k) { return (int)llround((double)k * (n - kL) / (count - 1)); };

    // Double-buffered pipeline: compute segment k+1's STFT and segment k-1's iSTFT + overlap-add on CPU
    // while the GPU runs predict(k).
    prepSegment(*sb[0].buf, inL + segStart(0), inR + segStart(0));

    std::mutex workerMx;
    std::condition_variable workerCv;
    bool workerDone = true;
    int prevLevel = 0;

    for (int k = 0; k < count; k++) {
        if (!g_on || quitting()) return false;
        if (between) between();
        if (!g_on || quitting()) return false;
        waitGridFirst();

        int cur = k & 1;
        int other = 1 - cur;
        bool doPost = (k > 0);
        bool doNext = (k + 1 < count);
        int prevStart = doPost ? segStart(k - 1) : 0;
        int nextStart = doNext ? segStart(k + 1) : 0;
        bool postBad = false;
        std::string postWhy;

        if (doPost || doNext) {
            {
                std::lock_guard<std::mutex> lk(workerMx);
                workerDone = false;
            }
            plat::background([&] {
                if (doPost) {
                    runInverse(sb[other]->spec, sb[other]->wave);
#if RBM_MAC_X86 || defined(_WIN32)
                    if (usable(inL + prevStart, inR + prevStart, sb[other]->wave, &postWhy))
                        addWeighted(acc, sum, weight, sb[other]->wave, n, prevStart);
                    else
                        postBad = true;
#else
                    addWeighted(acc, sum, weight, sb[other]->wave, n, prevStart);
#endif
                }
                if (doNext) prepSegment(*sb[other].buf, inL + nextStart, inR + nextStart);
                {
                    std::lock_guard<std::mutex> lk(workerMx);
                    workerDone = true;
                }
                workerCv.notify_one();
            });
        }

        double segmentAt = now();
        int curLevel = 0;
        bool predOk = runPredict(*sb[cur].buf, sb[cur]->spec, sb[cur]->wave, &curLevel, nullptr);
        // While a deck plays, a rest after each segment (betterstems_live_rest times the segment's own time, half a
        // second at most; 0: none): the model fills the GPU the waveforms are drawn with, segment after segment.
        if (predOk) {
            if (double rest = slowdrive::deckPlays() ? opt::liveRest.number() : 0; rest > 0)
                std::this_thread::sleep_for(std::chrono::duration<double>(std::min(0.5, (now() - segmentAt) * rest)));
        }

        if (doPost || doNext) {
            std::unique_lock<std::mutex> lk(workerMx);
            workerCv.wait(lk, [&] { return workerDone; });
        }

        if (!predOk) return false;

#if RBM_MAC_X86 || defined(_WIN32)
        if (postBad) {
            bool retry = false;
            {
                std::lock_guard<std::mutex> lk(g_lock);
                if (g_state != 2 && g_state != 1) return false;
                logf("betterstems: HTDemucs gave unusable stems (%s)", postWhy.c_str());
                if (betterstems_backend::safer(prevLevel)) {
                    retry = true;
                } else {
                    g_state = -1;
                    logf("betterstems: HTDemucs is off until rekordbox restarts, rekordbox's own engine separates");
                    betterstems_backend::unload();
                    return false;
                }
            }
            if (retry) {
                std::vector<float> fixed;
                if (!segment(inL + prevStart, inR + prevStart, fixed)) return false;
                addWeighted(acc, sum, weight, fixed, n, prevStart);
                // Re-run segment k at the safer level so it uses the safer session too.
                if (!runPredict(*sb[cur].buf, sb[cur]->spec, sb[cur]->wave, &curLevel, nullptr)) return false;
            }
        }
#else
        (void)postBad;
        (void)postWhy;
        (void)prevLevel;
        (void)prevStart;
#endif
        prevLevel = curLevel;
    }

    // Post-process the last segment (count - 1).
    {
        int last = (count - 1) & 1;
        int lastStart = segStart(count - 1);
        runInverse(sb[last]->spec, sb[last]->wave);
#if RBM_MAC_X86 || defined(_WIN32)
        std::string lastWhy;
        if (usable(inL + lastStart, inR + lastStart, sb[last]->wave, &lastWhy)) {
            addWeighted(acc, sum, weight, sb[last]->wave, n, lastStart);
        } else {
            bool retry = false;
            {
                std::lock_guard<std::mutex> lk(g_lock);
                if (g_state != 2 && g_state != 1) return false;
                logf("betterstems: HTDemucs gave unusable stems (%s)", lastWhy.c_str());
                if (betterstems_backend::safer(prevLevel)) {
                    retry = true;
                } else {
                    g_state = -1;
                    logf("betterstems: HTDemucs is off until rekordbox restarts, rekordbox's own engine separates");
                    betterstems_backend::unload();
                    return false;
                }
            }
            if (retry) {
                std::vector<float> fixed;
                if (!segment(inL + lastStart, inR + lastStart, fixed)) return false;
                addWeighted(acc, sum, weight, fixed, n, lastStart);
            }
        }
#else
        addWeighted(acc, sum, weight, sb[last]->wave, n, lastStart);
#endif
    }

    for (int i = 0; i < n; i++) sum[i] = 1.f / sum[i];
    for (int o = 0; o < 8; o++) {
        const float* src = acc.data() + (size_t)o * n;
        for (int i = 0; i < n; i++) out[o][i] = src[i] * sum[i];
    }
    return true;
}

static void tick() {
    static double nextAt = 0;
    double t = now();
    if (t < nextAt) return;
    nextAt = t + 10.0;
    std::vector<std::unique_ptr<SegBuf>> drop;
    {
        std::lock_guard<std::mutex> lk(g_bufPoolLock);
        if (!g_bufPool.empty() && t - g_bufPoolLastUsed > 30.0) drop.swap(g_bufPool);
    }
    if (!drop.empty()) {
        auto box = std::make_shared<std::vector<std::unique_ptr<SegBuf>>>(std::move(drop));
        plat::background([box] {});
    }
}

static void init() {
    if (betterstems_backend::installed())
        startupTask([] {
            loadModel();
#if !defined(_WIN32) && !RBM_MAC_X86  // (an Intel Mac ran its timed segments in loadModel)
            // One segment of silence, so the first track of the session doesn't pay for the model's first run (the
            // GPU pipeline is built then: it took 6 s when it met Beat This!'s first run on a deck load).
            if (g_state != 2 || !opt::warmup.integer()) return;
            double t0 = now();
            std::vector<float> quiet(kL), out;
            if (segment(quiet.data(), quiet.data(), out)) logf("betterstems: model warmed up (%.1f s)", now() - t0);
#endif
        });
    else
        logf("betterstems: no model (tools/models/htdemucs_coreml.sh makes it): rekordbox's own engine separates");
}

// For other mods (see rbmod.h, "between mods"): stemcache separates with HTDemucs while betterstems is on.
RBM_PROVIDE("betterstems", "betterstems.active", active, &g_on);
RBM_PROVIDE("betterstems", "betterstems.version", version, &g_on);
RBM_PROVIDE("betterstems", "betterstems.separate", separate, &g_on);
static int segmentLength() { return kL; }  // an input of this many samples is one run of the model
RBM_PROVIDE("betterstems", "betterstems.segment", segmentLength, &g_on);
// HTDemucs is what will separate, as far as can be told without loading it (on, its model there, not failed): then
// stemcache doesn't let rekordbox load its own model until that one is needed after all.
static bool expected() { return g_on && g_state >= 0 && betterstems_backend::installed(); }
RBM_PROVIDE("betterstems", "betterstems.expected", expected, &g_on);

// The window's sidebar area this mod is shown in (core/settings.h: the first declaration of an area counts).
namespace { const rbm::settings::Area kArea{"stems", "Stems",
    "How stems are separated and which ones are kept.",
    "<path d=\"M3 13V8M6.3 13V3M9.7 13V6M13 13V10\"/>", 20}; }

RBM_MOD({.name = "betterstems", .init = init, .tick = tick, .enabled = &g_on,
         .title = "HTDemucs stems",
         .about = "Separates stems with HTDemucs v4 instead of rekordbox's own engine: cleaner stems.",
         .area = "stems", .order = 20});
