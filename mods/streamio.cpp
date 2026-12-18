// streamio: how rekordbox's analysis reads a track's audio.
// CBeatAnalyzeThread::getStreamAt reads 512 frames at a time and calls Thread::yield (sched_yield) after each,
// ~90,000 times per track, and analyze() yields between the stages of every block too; with several tracks
// analysed at once every one can hand the core away. Skipped.
// On macOS, local lossless files (.flac, .wav, .aif, .aiff) are
// stream-decoded directly via AudioToolbox on a background thread starting at analysis begin: this eliminates
// PcmReaderTemplate's 0.7-0.9 s reader-thread sleep waits during the audio pass, shares the decoded PCM with the
// phrase passes with zero extra copy, and publishes mono audio early so Beat This! and betterkey run concurrently
// with WaveCreator instead of waiting for the audio pass to finish.
// Phrase analysis then reads the whole track twice more (Analyze_AB, Analyze_CD), rewinding the reader and decoding
// it again each time. The audio pass's samples are kept instead (as the 16-bit values getStreamAt converts them
// from, so exactly the same floats; tracks up to 15 minutes, ~160 MB) and the phrase passes read those.
//   config: streamio=0 to disable; streamio_phrase=0 to read the audio again for phrase analysis
#include "../core/rbmod.h"
#include "audiofile.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#endif
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting phrase{"streamio_phrase", true, {.label = "Reuse the audio for phrase analysis", .advanced = true}};
}  // namespace opt

static volatile bool g_on = true;

#define YIELD_HOOK(name) \
    extern "C" void rbm_hook_##name() { \
        if (!g_on) RBM_ORIG(name, void (*)())(); \
    }
YIELD_HOOK(gs_yield)
YIELD_HOOK(an_yield0)
YIELD_HOOK(an_yield1)
YIELD_HOOK(an_yield2)
YIELD_HOOK(an_yield3)
YIELD_HOOK(an_yield4)
YIELD_HOOK(an_yield5)

// CBeatAnalyzeThread::getStreamAt(reader, pos, short* L, short* R, block, float* outL, float* outR, count): reads
// count frames from pos into outL/outR (as floats of the 16-bit samples, zero-filled past the end), returns count.
// (unsigned long: rekordbox declares them so; 64-bit on mac, 32-bit on Windows, where size_t would read garbage.)
typedef unsigned long (*GetStreamFn)(void*, void*, unsigned long, int16_t*, int16_t*, unsigned long, float*, float*, unsigned long);

// The reader's setPosition, as analyze() rewinds it before each phrase pass.
#ifdef _WIN32
// MSVC multiple inheritance: getStreamAt gets the whole reader, and analyze() calls setPosition(0) through its pcm
// interface, a sub-object at +0x250, in that vtable's slot 0x28 (`add rcx, 0x250; mov rax, [rcx];
// call [rax+0x28]` with edx 0, before the AB and CD passes; tools/win/verify/streamio.out.json).
static const Offset kPcmInterface{0x250, "__ZN8analyzer18CBeatAnalyzeThread7analyzeEv", "win:reader pcm interface", 0};
static const Offset kSetPositionSlot{0x28, "__ZN8analyzer18CBeatAnalyzeThread7analyzeEv", "win:reader setPosition slot", 0};
static void setPosition(void* reader, int pos) {
    void* pcm = (char*)reader + kPcmInterface;
    (*reinterpret_cast<void (***)(void*, int)>(pcm))[kSetPositionSlot / 8](pcm, pos);
}
#else
static const Offset V_setPosition{0x28, "__ZTVN6rbxfrm17PcmReaderTemplateINS_6Float2EEE",
                                   "vt:__ZN6rbxfrm17PcmReaderTemplateINS_6Float2EE11setPositionEi", 0};
static const Addr A_curThread{"__ZN4juce6Thread16getCurrentThreadEv"};
static const Addr A_threadShouldExit{"__ZNK4juce6Thread16threadShouldExitEv"};
static const Addr A_signalThreadExit{"__ZN4juce6Thread22signalThreadShouldExitEv"};
static void setPosition(void* reader, int pos) {
    (*reinterpret_cast<void (***)(void*, int)>(reader))[V_setPosition / 8](reader, pos);
}
#endif

static const size_t kMaxFrames = 15 * 60 * 48000;

// Streaming background pre-decode of a local lossless file (.flac/.wav/.aif/.aiff).
// l and r are pre-sized to plannedFrames + slack before the worker starts, so the consumer reads
// [0, ready) lock-free after acquiring `ready`.
namespace {
struct Predecode {
    const void* thread = nullptr;
    std::string uri, diskPath;
    int rate = 0;
    long long plannedFrames = 0;
    size_t capacity = 0;
    std::vector<int16_t> l, r;
    std::atomic<size_t> ready{0};
    std::atomic<bool> done{false};
    std::atomic<bool> failed{false};
    std::atomic<bool> cancel{false};
    std::atomic<bool> usedByPass{false};
    std::atomic<bool> notified{false};
    std::mutex mu;
    std::condition_variable cv;
    std::mutex streamMu;
    size_t streamPushed = 0;
};

struct Samples {
    const void* reader = nullptr;
    bool ok = false;      // read from 0 without gaps, and not too long
    bool served = false;  // the current phrase pass was read from here (the reader is still at its start)
    std::shared_ptr<Predecode> pre;  // when set, l/r live in pre->l / pre->r (0..pre->ready)
    std::shared_ptr<LivePcm> live;   // when set, l/r live in live->l / live->r (direct RAM handoff from live capture)
    std::string liveUri;
    bool livePublished = false;
    bool adoptedEarly = false;
    std::vector<int16_t> l, r;

    const int16_t* dataL() const { return live ? live->l.data() : pre ? pre->l.data() : l.data(); }
    const int16_t* dataR() const { return live ? live->r.data() : pre ? pre->r.data() : r.data(); }
    size_t count() const {
        if (live) return (size_t)live->ready.load(std::memory_order_acquire);
        return pre ? pre->ready.load(std::memory_order_acquire) : l.size();
    }
};
}  // namespace

static thread_local Samples t_samples;
static thread_local std::shared_ptr<Predecode> t_pre;
static thread_local std::string t_streamUri;
static thread_local int t_streamRate = 0;
static thread_local int t_streamTotal = 0;
static thread_local std::vector<float> t_streamBuf;
static thread_local bool t_expectMainPass = false;
static thread_local bool t_usedLiveStub = false;

// Services for live capture / analyzer: liveStubPath may ONLY fire once per analysis, for CBeatAnalyzeThread's
// main audio pass (WaveCreator), and only while streamio + phrase reuse are enabled so no other reader ever sees
// the sparse stub WAV.
static bool liveStubReady() { return g_on && opt::phrase.integer() != 0; }
static bool wantLiveStub() {
    if (!g_on || !opt::phrase.integer() || !t_expectMainPass) return false;
    t_expectMainPass = false;
    t_usedLiveStub = true;
    return true;
}
RBM_PROVIDE("streamio", "streamio.liveStubReady", liveStubReady, &g_on);
RBM_PROVIDE("streamio", "streamio.wantLiveStub", wantLiveStub, &g_on);

typedef void (*GridStreamPushFn)(const void* thread, const std::string& uri, int rate, int totalFrames,
                                 const float* mono, size_t n);
typedef void (*GridStreamEndFn)(const void* thread, const std::string& uri);

static void flushKeepStream(const void* thread) {
    if (t_streamBuf.empty() || t_streamUri.empty() || t_streamRate <= 0) return;
    if (auto f = service<GridStreamPushFn>("bettergrid.streamPush"))
        f(thread, t_streamUri, t_streamRate, t_streamTotal, t_streamBuf.data(), t_streamBuf.size());
    t_streamBuf.clear();
}

static bool isLosslessExt(const std::string& p) {
    size_t dot = p.rfind('.');
    if (dot == std::string::npos || p.size() - dot > 6) return false;
    std::string ext = p.substr(dot + 1);
    for (char& c : ext) c = (char)tolower((unsigned char)c);
    return ext == "flac" || ext == "wav" || ext == "aif" || ext == "aiff";
}

static void pushPredecodeAudio(const std::shared_ptr<Predecode>& pre) {
    if (!pre || !pre->usedByPass.load(std::memory_order_acquire) || pre->cancel.load(std::memory_order_acquire))
        return;
    auto fn = service<GridStreamPushFn>("bettergrid.streamPush");
    if (!fn) return;
    std::lock_guard<std::mutex> slk(pre->streamMu);
    size_t avail = pre->ready.load(std::memory_order_acquire);
    if (avail <= pre->streamPushed) return;
    size_t n = avail - pre->streamPushed;
    std::vector<float> mono(n);
    const int16_t* L = pre->l.data() + pre->streamPushed;
    const int16_t* R = pre->r.data() + pre->streamPushed;
    for (size_t i = 0; i < n; i++) mono[i] = (L[i] + R[i]) * (0.5f / 32768.0f);
    pre->streamPushed = avail;
    fn(pre->thread, pre->uri, pre->rate, (int)pre->plannedFrames, mono.data(), n);
}

static void notifyEarly(const std::shared_ptr<Predecode>& pre) {
    if (!pre || !pre->done.load(std::memory_order_acquire) || pre->failed.load(std::memory_order_acquire) ||
        pre->cancel.load(std::memory_order_acquire))
        return;
    if (!pre->usedByPass.load(std::memory_order_acquire)) return;
    if (pre->notified.exchange(true)) return;
    pushPredecodeAudio(pre);
    size_t n = pre->ready.load(std::memory_order_acquire);
    if (n == 0 || pre->rate <= 0) return;
    size_t cap = std::min(n, (size_t)pre->rate * 60 * 20);
    auto mono = std::make_shared<std::vector<float>>(cap);
    const int16_t* L = pre->l.data();
    const int16_t* R = pre->r.data();
    for (size_t i = 0; i < cap; i++) (*mono)[i] = (L[i] + R[i]) * (0.5f / 32768.0f);
    analysisAudioPublish(pre->uri, mono, pre->rate);
    if (auto f = service<GridStreamEndFn>("bettergrid.streamEnd"))
        f(pre->thread, pre->uri);
    if (auto f = service<void (*)(const void*, const std::string&)>("bettergrid.earlyAudio"))
        f(pre->thread, pre->uri);
    if (auto f = service<void (*)(const void*, const std::string&)>("betterkey.earlyAudio"))
        f(pre->thread, pre->uri);
}

// Fast direct 16-bit stereo PCM WAV streamer (avoids AudioToolbox/MediaFoundation overhead on freshly cached WAVs;
// pure C FILE* so it works identically on macOS and Windows).
static bool streamWav16(const std::string& path, int* rate, long long* frames,
                        const std::function<bool(const int16_t*, size_t)>& onChunk) {
    if (path.size() < 4 || strcasecmp(path.c_str() + path.size() - 4, ".wav") != 0) return false;
    FILE* f = plat::openFile(path, "rb");
    if (!f) return false;
    struct Close { FILE* fp; ~Close() { fclose(fp); } } closer{f};
    uint8_t riff[12];
    if (fread(riff, 1, 12, f) != 12 || memcmp(riff, "RIFF", 4) || memcmp(riff + 8, "WAVE", 4)) return false;
    uint16_t fmtTag = 0, ch = 0, bits = 0;
    uint32_t sr = 0, dataBytes = 0;
    bool gotFmt = false, gotData = false;
    for (int iter = 0; iter < 32 && !gotData; iter++) {
        uint8_t hdr[8];
        if (fread(hdr, 1, 8, f) != 8) return false;
        uint32_t sz = (uint32_t)hdr[4] | ((uint32_t)hdr[5] << 8) | ((uint32_t)hdr[6] << 16) | ((uint32_t)hdr[7] << 24);
        if (!memcmp(hdr, "fmt ", 4) && sz >= 16) {
            uint8_t fmt[16];
            if (fread(fmt, 1, 16, f) != 16) return false;
            fmtTag = (uint16_t)(fmt[0] | (fmt[1] << 8));
            ch = (uint16_t)(fmt[2] | (fmt[3] << 8));
            sr = (uint32_t)fmt[4] | ((uint32_t)fmt[5] << 8) | ((uint32_t)fmt[6] << 16) | ((uint32_t)fmt[7] << 24);
            bits = (uint16_t)(fmt[14] | (fmt[15] << 8));
            if (sz > 16 && fseek(f, (long)(sz - 16 + (sz & 1)), SEEK_CUR) != 0) return false;
            gotFmt = true;
        } else if (!memcmp(hdr, "data", 4)) {
            dataBytes = sz;
            gotData = true;
        } else {
            if (fseek(f, (long)(sz + (sz & 1)), SEEK_CUR) != 0) return false;
        }
    }
    if (!gotFmt || !gotData || fmtTag != 1 || ch != 2 || bits != 16 || sr == 0 || dataBytes < 4) return false;
    long long total = (long long)(dataBytes / 4);
    if (rate) *rate = (int)sr;
    if (frames) *frames = total;
    std::vector<int16_t> buf(65536 * 2);  // 256 KB per read (~1.5 s of stereo audio)
    long long left = total;
    while (left > 0) {
        size_t want = (size_t)std::min<long long>(left, 65536);
        size_t got = fread(buf.data(), 4, want, f);
        if (got == 0) break;
        left -= (long long)got;
        if (!onChunk(buf.data(), got)) return false;
    }
    return left == 0;
}

static bool wavFacts(const std::string& path, int* rate, long long* frames) {
    if (path.size() < 4 || strcasecmp(path.c_str() + path.size() - 4, ".wav") != 0) return false;
    FILE* f = plat::openFile(path, "rb");
    if (!f) return false;
    struct Close { FILE* fp; ~Close() { fclose(fp); } } closer{f};
    uint8_t riff[12];
    if (fread(riff, 1, 12, f) != 12 || memcmp(riff, "RIFF", 4) || memcmp(riff + 8, "WAVE", 4)) return false;
    uint16_t fmtTag = 0, ch = 0, bits = 0;
    uint32_t sr = 0, dataBytes = 0;
    bool gotFmt = false, gotData = false;
    for (int iter = 0; iter < 32 && !gotData; iter++) {
        uint8_t hdr[8];
        if (fread(hdr, 1, 8, f) != 8) return false;
        uint32_t sz = (uint32_t)hdr[4] | ((uint32_t)hdr[5] << 8) | ((uint32_t)hdr[6] << 16) | ((uint32_t)hdr[7] << 24);
        if (!memcmp(hdr, "fmt ", 4) && sz >= 16) {
            uint8_t fmt[16];
            if (fread(fmt, 1, 16, f) != 16) return false;
            fmtTag = (uint16_t)(fmt[0] | (fmt[1] << 8));
            ch = (uint16_t)(fmt[2] | (fmt[3] << 8));
            sr = (uint32_t)fmt[4] | ((uint32_t)fmt[5] << 8) | ((uint32_t)fmt[6] << 16) | ((uint32_t)fmt[7] << 24);
            bits = (uint16_t)(fmt[14] | (fmt[15] << 8));
            if (sz > 16 && fseek(f, (long)(sz - 16 + (sz & 1)), SEEK_CUR) != 0) return false;
            gotFmt = true;
        } else if (!memcmp(hdr, "data", 4)) {
            dataBytes = sz;
            gotData = true;
        } else {
            if (fseek(f, (long)(sz + (sz & 1)), SEEK_CUR) != 0) return false;
        }
    }
    if (!gotFmt || !gotData || fmtTag != 1 || ch != 2 || bits != 16 || sr == 0 || dataBytes < 4) return false;
    if (rate) *rate = (int)sr;
    if (frames) *frames = (long long)(dataBytes / 4);
    return true;
}

static void startPredecode(const void* thread, const std::string& uri) {
    if (!g_on || !thread || uri.empty()) return;
    if (t_pre && t_pre->uri == uri && !t_pre->cancel.load() && !t_pre->failed.load()) return;
    if (t_pre) { t_pre->cancel.store(true); t_pre.reset(); }
    std::string diskPath;
    if (!trackFile(uri.c_str(), &diskPath) || diskPath.empty()) {
        auto analysisWav = service<bool (*)(const char*, std::string*)>("trackfiles.analysisWav");
        if (analysisWav) analysisWav(uri.c_str(), &diskPath);
    }
    if (diskPath.empty()) {
        if (uri[0] == '/' || (uri.size() > 2 && uri[1] == ':')) diskPath = uri;
        else return;
    }
    if (!isLosslessExt(diskPath)) return;
    int rate = 0;
    long long frames = 0;
#ifdef __APPLE__
    if (!wavFacts(diskPath, &rate, &frames) && !audiofile::facts(diskPath, &rate, &frames)) return;
#else
    if (!wavFacts(diskPath, &rate, &frames)) return;  // Windows: fast direct WAV streamer
#endif
    if (rate <= 0 || frames <= 0 || (size_t)frames > kMaxFrames) return;

    auto pre = std::make_shared<Predecode>();
    pre->thread = thread;
    pre->uri = uri;
    pre->diskPath = diskPath;
    pre->rate = rate;
    pre->plannedFrames = frames;
    pre->capacity = (size_t)frames + 4096;
    pre->l.resize(pre->capacity);
    pre->r.resize(pre->capacity);
    t_pre = pre;

    try {
        std::thread([pre] {
            size_t off = 0;
            int actualRate = 0;
            long long actualFrames = 0;
            auto onChunk = [&](const int16_t* s, size_t n) -> bool {
                if (pre->cancel.load(std::memory_order_relaxed)) return false;
                if (off + n > pre->capacity) {
                    pre->failed.store(true, std::memory_order_release);
                    return false;
                }
                int16_t* dstL = pre->l.data() + off;
                int16_t* dstR = pre->r.data() + off;
                for (size_t i = 0; i < n; i++) {
                    dstL[i] = s[2 * i];
                    dstR[i] = s[2 * i + 1];
                }
                off += n;
                {
                    std::lock_guard<std::mutex> lk(pre->mu);
                    pre->ready.store(off, std::memory_order_release);
                }
                pre->cv.notify_all();
                pushPredecodeAudio(pre);
                return true;
            };
            bool ok = streamWav16(pre->diskPath, &actualRate, &actualFrames, onChunk);
#ifdef __APPLE__
            if (!ok && off == 0 && !pre->cancel.load(std::memory_order_relaxed))
                ok = audiofile::streamStereo16(pre->diskPath, &actualRate, &actualFrames, onChunk);
#endif
            {
                std::lock_guard<std::mutex> lk(pre->mu);
                if (!ok || off == 0 || pre->cancel.load(std::memory_order_relaxed))
                    pre->failed.store(true, std::memory_order_release);
                pre->done.store(true, std::memory_order_release);
            }
            pre->cv.notify_all();
            if (ok && off > 0 && !pre->cancel.load(std::memory_order_relaxed))
                notifyEarly(pre);
        }).detach();
    } catch (...) {
        pre->failed.store(true);
        pre->done.store(true);
        t_pre.reset();
    }
}

static void streamioStage(const void* thread, const char* uri, const char* stage) {
    if (!g_on || !thread || !stage) return;
    if (!strcmp(stage, "start")) {
        t_samples = Samples();
        t_streamUri.clear();
        t_streamRate = 0;
        t_streamTotal = 0;
        t_streamBuf.clear();
        t_expectMainPass = true;
        t_usedLiveStub = false;
        if (uri && uri[0] && strcmp(uri, "?")) startPredecode(thread, uri);
    } else if (!strcmp(stage, "beat job")) {
        t_expectMainPass = false;
        t_usedLiveStub = false;
        flushKeepStream(thread);
        if (!t_streamUri.empty()) {
            if (auto f = service<GridStreamEndFn>("bettergrid.streamEnd")) f(thread, t_streamUri);
            t_streamUri.clear();
        }
    } else if (!strcmp(stage, "seek table")) {
        t_expectMainPass = false;
        t_usedLiveStub = false;
        if (t_pre) { t_pre->cancel.store(true); t_pre.reset(); }
        t_samples = Samples();
        t_streamUri.clear();
        t_streamBuf.clear();
    }
}
RBM_PROVIDE("streamio", "streamio.stage", streamioStage, &g_on);

static void keep(void* thread, void* reader, size_t pos, const float* l, const float* r, size_t n) {
    Samples& s = t_samples;
    if (pos == 0) {
        s.reader = reader;
        s.pre.reset();
        s.ok = opt::phrase.integer() != 0;
        s.l.clear(), s.r.clear();
        t_streamUri.clear();
        t_streamRate = 0;
        t_streamTotal = 0;
        t_streamBuf.clear();
        int rRate = 0, rLen = 0;
        if (analysisReaderInfo(reader, &rRate, &rLen) && rRate > 0 && rLen > 0) {
            if (s.ok && (size_t)rLen <= kMaxFrames) {
                s.l.reserve((size_t)rLen);
                s.r.reserve((size_t)rLen);
            }
            if ((double)rLen / rRate <= 19.5 * 60.0) {
                std::string uri;
                if (analysisSong(thread, &uri) && !uri.empty()) {
                    t_streamUri = uri;
                    t_streamRate = rRate;
                    t_streamTotal = rLen;
                    t_streamBuf.reserve(65536);
                }
            }
        }
    }
    if (!t_streamUri.empty() && n > 0) {
        size_t old = t_streamBuf.size();
        t_streamBuf.resize(old + n);
        for (size_t i = 0; i < n; i++) t_streamBuf[old + i] = (l[i] + r[i]) * (0.5f / 32768.0f);
        if (t_streamBuf.size() >= 65536) flushKeepStream(thread);
    }
    if (!s.ok || reader != s.reader || pos != s.l.size() || pos + n > kMaxFrames) {
        s.ok = false;
        std::vector<int16_t>().swap(s.l), std::vector<int16_t>().swap(s.r);
        return;
    }
    s.l.resize(pos + n), s.r.resize(pos + n);
    for (size_t i = 0; i < n; i++) s.l[pos + i] = (int16_t)l[i], s.r[pos + i] = (int16_t)r[i];
}

static unsigned long serve(void* reader, size_t pos, float* l, float* r, size_t n) {
    Samples& s = t_samples;
    if (pos == 0) s.served = false;
    if (g_on && opt::phrase.integer() != 0 && s.ok && reader == s.reader && pos + n <= s.count()) {
        const int16_t* L = s.dataL();
        const int16_t* R = s.dataR();
        for (size_t i = 0; i < n; i++) l[i] = L[pos + i], r[i] = R[pos + i];
        s.served = true;
        return (unsigned long)n;
    }
    // Reading from the reader after all: it decodes ahead from where it was last positioned (the pass rewound it
    // to 0), and would wait for reads of the part served from here that never come.
    if (s.served) {
        setPosition(reader, (int)pos);
        s.served = false;
    }
    return 0;
}

static unsigned long serveMainPredecode(void* thread, void* reader, size_t pos, float* l, float* r, size_t n) {
    if (!g_on || n == 0) return 0;
    if (pos == 0) {
        t_expectMainPass = false;
        bool stubOpened = t_usedLiveStub;
        t_usedLiveStub = false;
        t_samples.live.reset();
        t_samples.pre.reset();
        t_samples.adoptedEarly = false;
        std::string uri;
        int rRate = 0, rLen = 0;
        bool hasInfo = analysisReaderInfo(reader, &rRate, &rLen) && rRate > 0 && rLen > 0;
        if (hasInfo && analysisSong(thread, &uri) && !uri.empty()) {
            // Fast path 1: direct RAM PCM already being decoded/finished on the deck player!
            // On macOS, only adopt LivePcm when liveStubPath() handed this analysis the sparse stub WAV (stubOpened):
            // if CBeatAnalyzeThread opened a real SpotifyReader instead, adopting LivePcm would stop pulling from
            // PcmReaderTemplate and deadlock waiting on that reader.
            using LivePcmFn = std::shared_ptr<LivePcm> (*)(const char*);
#ifndef _WIN32
            if (stubOpened)
#endif
            if (auto getLive = service<LivePcmFn>("trackfiles.livePcm")) {
                if (auto live = getLive(uri.c_str()); live && !live->failed.load(std::memory_order_acquire) &&
                    live->rate == rRate && std::llabs((long long)live->totalFrames - (long long)rLen) <= 16) {
                    if (t_pre) { t_pre->cancel.store(true); t_pre.reset(); }
                    t_samples.reader = reader;
                    t_samples.live = live;
                    t_samples.liveUri = uri;
                    t_samples.livePublished = false;
                    t_samples.ok = true;
                    t_samples.served = false;
                    std::vector<int16_t>().swap(t_samples.l);
                    std::vector<int16_t>().swap(t_samples.r);
                    // Adopt any early bettergrid job started from live capture onto this thread (no dummy push).
                    if (auto adopt = service<bool (*)(const void*, const std::string&)>("bettergrid.adopt"))
                        t_samples.adoptedEarly = adopt(thread, uri);
                }
            }
            if (!t_samples.live && stubOpened) {
                // LivePcm was evicted or failed between liveStubPath() and pos==0: abort analysis cleanly so
                // rekordbox never reads the all-zero stub WAV and saves blank waveforms / 0 BPM.
#ifndef _WIN32
                if (void* jt = at<void* (*)()>(A_curThread)()) at<void (*)(void*)>(A_signalThreadExit)(jt);
#endif
                t_samples.ok = false;
                for (size_t i = 0; i < n; i++) l[i] = 0.f, r[i] = 0.f;
                return (unsigned long)n;
            }
            // Fast path 2: lossless file pre-decode from disk (cached FLAC / WAV / AIFF on macOS, WAV on Windows).
            if (!t_samples.live && !t_pre) startPredecode(thread, uri);
        }
        if (!t_samples.live) {
            if (!t_pre || t_pre->failed.load(std::memory_order_acquire) || !hasInfo ||
                t_pre->rate != rRate || std::llabs(t_pre->plannedFrames - (long long)rLen) > 16) {
                if (t_pre) { t_pre->cancel.store(true); t_pre.reset(); }
                return 0;
            }
            t_pre->usedByPass.store(true, std::memory_order_release);
            pushPredecodeAudio(t_pre);
            notifyEarly(t_pre);  // if a fast WAV already finished before pos==0
            t_samples.reader = reader;
            t_samples.pre = t_pre;
            t_samples.ok = true;
            t_samples.served = false;
            std::vector<int16_t>().swap(t_samples.l);
            std::vector<int16_t>().swap(t_samples.r);
        }
    }
    if (auto live = t_samples.live; live && t_samples.reader == reader) {
        int want = (int)std::min<size_t>(pos + n, (size_t)live->totalFrames);
        bool cancelled = false;
        if (live->ready.load(std::memory_order_acquire) < want && !live->done.load(std::memory_order_acquire)) {
#ifndef _WIN32
            void* jt = at<void* (*)()>(A_curThread)();
#endif
            double waitT0 = plat::monotonic();
            std::unique_lock<std::mutex> lk(live->mu);
            while (live->ready.load(std::memory_order_acquire) < want && !live->done.load(std::memory_order_acquire)) {
#ifndef _WIN32
                if (jt && at<bool (*)(void*)>(A_threadShouldExit)(jt)) { cancelled = true; break; }
#endif
                if (plat::monotonic() - waitT0 > 30.0) { cancelled = true; break; }
                live->cv.wait_for(lk, std::chrono::milliseconds(20));
            }
        }
        if (cancelled || live->failed.load(std::memory_order_acquire)) {
            // Stream aborted/failed mid-download: signal CBeatAnalyzeThread to exit cleanly so partial/zero
            // waveforms or beat grids are never saved.
#ifndef _WIN32
            if (void* jt = at<void* (*)()>(A_curThread)()) at<void (*)(void*)>(A_signalThreadExit)(jt);
#endif
            t_samples.live.reset();
            t_samples.ok = false;
            for (size_t i = 0; i < n; i++) l[i] = 0.f, r[i] = 0.f;
            return (unsigned long)n;
        }
        size_t have = (size_t)live->ready.load(std::memory_order_acquire);
        size_t copyN = pos < have ? std::min(n, have - pos) : 0;
        const int16_t* L = live->l.data();
        const int16_t* R = live->r.data();
        for (size_t i = 0; i < copyN; i++) l[i] = (float)L[pos + i], r[i] = (float)R[pos + i];
        for (size_t i = copyN; i < n; i++) l[i] = 0.f, r[i] = 0.f;
        // Once the whole track has arrived, publish mono audio once (bettergrid skips its own earlyPcm publish when
        // streamio.passAudio is active) and trigger betterkey early so key CNN runs in parallel with phrase analysis.
        if (!t_samples.livePublished && live->done.load(std::memory_order_acquire) &&
            !live->failed.load(std::memory_order_acquire) && pos + n >= (size_t)live->totalFrames &&
            !t_samples.liveUri.empty() && live->rate > 0) {
            t_samples.livePublished = true;
            size_t cap = std::min(have, (size_t)live->rate * 60 * 20);
            auto mono = std::make_shared<std::vector<float>>(cap);
            for (size_t i = 0; i < cap; i++) (*mono)[i] = (L[i] + R[i]) * (0.5f / 32768.0f);
            analysisAudioPublish(t_samples.liveUri, mono, live->rate);
            if (auto f = service<void (*)(const void*, const std::string&)>("betterkey.earlyAudio"))
                f(thread, t_samples.liveUri);
        }
        return (unsigned long)n;
    }
    auto pre = t_samples.pre;
    if (!pre || t_samples.reader != reader) return 0;
    size_t want = std::min(pos + n, (size_t)pre->plannedFrames);
    if (pre->ready.load(std::memory_order_acquire) < want && !pre->done.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> lk(pre->mu);
        pre->cv.wait(lk, [&] {
            return pre->ready.load(std::memory_order_acquire) >= want || pre->done.load(std::memory_order_acquire);
        });
    }
    if (pre->failed.load(std::memory_order_acquire)) {
        t_samples.pre.reset();
        t_samples.ok = false;
        return 0;
    }
    size_t have = pre->ready.load(std::memory_order_acquire);
    size_t copyN = pos < have ? std::min(n, have - pos) : 0;
    const int16_t* L = pre->l.data();
    const int16_t* R = pre->r.data();
    for (size_t i = 0; i < copyN; i++) l[i] = (float)L[pos + i], r[i] = (float)R[pos + i];
    for (size_t i = copyN; i < n; i++) l[i] = 0.f, r[i] = 0.f;
    return (unsigned long)n;
}

extern "C" unsigned long rbm_hook_an_streamMain(void* thread, void* reader, unsigned long pos, int16_t* sl, int16_t* sr, unsigned long block,
                                         float* l, float* r, unsigned long n) {
    if (unsigned long got = serveMainPredecode(thread, reader, pos, l, r, n)) return got;
    unsigned long got = RBM_ORIG(an_streamMain, GetStreamFn)(thread, reader, pos, sl, sr, block, l, r, n);
    if (g_on) keep(thread, reader, pos, l, r, got);
    return got;
}
extern "C" unsigned long rbm_hook_an_streamAB(void* thread, void* reader, unsigned long pos, int16_t* sl, int16_t* sr, unsigned long block,
                                       float* l, float* r, unsigned long n) {
    if (unsigned long got = serve(reader, pos, l, r, n)) return got;
    return RBM_ORIG(an_streamAB, GetStreamFn)(thread, reader, pos, sl, sr, block, l, r, n);
}
// The last pass: the samples aren't needed after it.
extern "C" unsigned long rbm_hook_an_streamCD(void* thread, void* reader, unsigned long pos, int16_t* sl, int16_t* sr, unsigned long block,
                                       float* l, float* r, unsigned long n) {
    unsigned long got = serve(reader, pos, l, r, n);
    if (!got) got = RBM_ORIG(an_streamCD, GetStreamFn)(thread, reader, pos, sl, sr, block, l, r, n);
    if (pos + n >= t_samples.count()) {
        t_samples = Samples();
        if (t_pre) { t_pre->cancel.store(true); t_pre.reset(); }
    }
    return got;
}

// "streamio.passAudio": the samples this analysis thread's audio pass has read (16-bit values, from frame 0 on; valid
// on this thread until the phrase passes are done). betterkey hands them to Beat This! and the key CNN at the beat job
// instead of decoding the track once more.
static bool passAudio(const void** reader, const int16_t** l, const int16_t** r, size_t* n) {
    const Samples& s = t_samples;
    if (!g_on || !s.ok || s.count() == 0) return false;
    *reader = s.reader, *l = s.dataL(), *r = s.dataR(), *n = s.count();
    return true;
}
RBM_PROVIDE("streamio", "streamio.passAudio", passAudio, &g_on);

RBM_MOD({.name = "streamio", .enabled = &g_on,
         .title = "Faster reading",
         .about = "Reads a track's audio faster during analysis.",
         .area = "analysis", .order = 90});
