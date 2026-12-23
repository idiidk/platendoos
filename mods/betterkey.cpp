// betterkey: musical key detection with a CNN instead of rekordbox's built-in (DSP) key detector.
//
// When rekordbox analyses a track, this takes the track's audio (the audio pass's samples, or decoded with
// rekordbox's own reader, so it works for streaming tracks too), off the analysis thread (from the start of the
// analysis for tracks the analyzer queued, else from the key stage), runs OpenKeyScan 3 on it (the key CNN design of
// Korzeniowski & Widmer, ISMIR 2018, trained by OpenKeyScan; see engines/keycnn.h), and then, when rekordbox's key job
// asks for the key, reports the CNN's (replace, the default: rekordbox's own detection doesn't run then, unless the
// CNN has no answer) or rekordbox's (compare: both run, and both keys are logged).
// Every analysed track is logged and appended to rekordbox-betterkey.csv next to the log ("-" for rekordbox's key
// when its detection was skipped).
// The "CNN Key" column (id 56) shows the CNN's key and its probability for every track it has seen
// (results are reloaded from the CSV at launch); other mods read them as track notes cnn_key/cnn_prob.
//   config: betterkey=0 to disable
//           betterkey_mode=replace   replace: use the CNN's key (rekordbox's detection skipped); compare: keep rekordbox's key, log both
//           betterkey_min_conf=0     replace only when the CNN's probability is at least this (0..1)
//           betterkey_title=CNN Key  header name of the column
//           betterkey_wait=120       seconds the key stage waits for the CNN's result before it keeps rekordbox's key
//           betterkey_passcheck=0    1: log how the audio pass's samples differ from a decode (development; read by core/analysis.cpp)
#include "../core/rbmod.h"
#include "../engines/keycnn.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>
#include <map>
#include <functional>
#include <future>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <thread>
#include <vector>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting mode{"betterkey_mode", "replace", {.label = "Key to use", .help = "With the network's, rekordbox's own key detection doesn't run.", .choices = {{"replace", "The network's"}, {"compare", "rekordbox's (compare only)"}}}};
const Setting minConf{"betterkey_min_conf", 0, {.label = "Only when the network is at least this sure", .help = "0 to 1. 0: always.", .min = 0, .max = 1, .step = 0.05, .needs = "betterkey_mode=replace"}};
const Setting title{"betterkey_title", "CNN Key", {.label = "Title of the key column"}};
const Setting wait{"betterkey_wait", 120, {.label = "Wait for the network at most", .unit = "s", .min = 0, .max = 600, .step = 5, .advanced = true}};
}  // namespace opt

static const Offset O_jobSpecialInfo{0x60, "__ZN8analyzer13AnalyzeJobKey6DetectEv", "ldr x19", 2};  // AnalyzeJobKey: AnalyzeJobKeySpecialInfo*

static volatile bool g_on = true;
static std::atomic<bool> g_replace{true};
static std::atomic<float> g_minConf{0.f};

namespace {
struct Result { int key = -1; float prob = 0; std::string path; double seconds = 0; };
}  // namespace
static std::mutex g_lock;
static std::map<const void*, std::shared_future<Result>> g_results;  // key job's special info -> CNN result

static const int kColumnId = 56;  // unused by rekordbox

static std::string csvPath() {
    return plat::utf8(plat::fsPath(plat::logFile()).parent_path()) + "/rekordbox-betterkey.csv";
}

// Camelot sort rank per track path, kept next to the note: the column's sort calls compare O(n log n) times,
// so a comparison is one hash lookup per side (no string copies, no note-map walk). Only this mod writes cnn_key.
namespace {
struct SvHash { using is_transparent = void; size_t operator()(std::string_view s) const { return std::hash<std::string_view>()(s); } };
}  // namespace
static std::mutex g_rankLock;
static std::unordered_map<std::string, int, SvHash, std::equal_to<>> g_rank;

// A rank that changes during a sort makes the comparator inconsistent (rekordbox's sort can then run past the list).
// rekordbox sorts on the main thread, so new ranks go into the map there, between sorts; the notes (text, other mods)
// are set at once.
static void putRanks(std::vector<std::pair<std::string, int>> v, bool onlyIfMissing = false) {
    auto put = [v = std::move(v), onlyIfMissing] {
        std::lock_guard<std::mutex> l(g_rankLock);
        for (auto& [uri, rank] : v) {
            if (onlyIfMissing) g_rank.emplace(uri, rank);
            else g_rank[uri] = rank;
        }
    };
    if (plat::isMainThread()) put();
    else plat::onMain(std::move(put));
}

static void note(const std::string& uri, int cnn, float prob, const std::string& rb, std::vector<std::pair<std::string, int>>* batch = nullptr) {
    setTrackNote(uri, "cnn_key", std::to_string(cnn));
    int rank = camelotRank((9 + cnn % 12) % 12, cnn >= 12);
    if (batch) batch->emplace_back(uri, rank);
    else putRanks({{uri, rank}});
    char p[16];
    snprintf(p, sizeof p, "%.3f", prob);
    setTrackNote(uri, "cnn_prob", p);
    setTrackNote(uri, "rb_key", rb);
}

static int keyIndex(const char* name) {
    for (int k = 0; k < 24; k++)
        if (!strcmp(name, keycnn::kKeyNames[k])) return k;
    return -1;
}

// Earlier results, from the CSV (later lines win; parsed off the main thread so startup doesn't stall).
static void loadResults() {
    FILE* f = plat::openFile(csvPath(), "r");
    if (!f) return;
    struct Row { int k = -1; float prob = 0; std::string rb; };
    std::unordered_map<std::string, Row> rows;
    char line[4096];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char rb[16], cnn[16];
        float prob;
        const char* q = strchr(line, '"');
        if (!q || sscanf(line, "%*[^,],%15[^,],%15[^,],%f,", rb, cnn, &prob) != 3) continue;
        std::string uri(q + 1);
        uri = uri.substr(0, uri.find('"'));
        int k = keyIndex(cnn);
        if (k >= 0 && !uri.empty()) rows[uri] = Row{k, prob, rb}, n++;
    }
    fclose(f);
    std::vector<std::pair<std::string, int>> ranks;  // (one trip to the main thread)
    ranks.reserve(rows.size());
    for (const auto& [uri, r] : rows) {
        if (!trackNote(uri, "cnn_key").empty()) continue;  // a live analysis already wrote fresher results
        note(uri, r.k, r.prob, r.rb, &ranks);
    }
    putRanks(std::move(ranks), true);
    if (n > 0) plat::onMain([] { refreshColumn(kColumnId); });
    logf("betterkey: %d earlier results", n);
}

// CNN key in the notation of the track's own key ("8A" or "Am"), with its probability.
static std::string columnText(const char* track) {
    const char* uri = trackPath(track);
    std::string k = uri ? trackNote(uri, "cnn_key") : "";
    if (k.empty()) return "";
    int i = atoi(k.c_str());
    int pc = (9 + i % 12) % 12, own;  // index 0 = A
    bool minor = i >= 12, camelot = true, m;
    parseKey(trackKey(track), &own, &m, &camelot);
    char buf[48];
    snprintf(buf, sizeof buf, "%s  %.0f%%", formatKey(pc, minor, camelot).c_str(), 100 * atof(trackNote(uri, "cnn_prob").c_str()));
    return buf;
}

static int columnCompare(const char* a, const char* b) {
    const char* ua = trackPath(a);
    const char* ub = trackPath(b);
    int x = -1, y = -1;  // no result sorts first
    static std::atomic<bool> offMain{false};  // (putRanks counts on sorts running on the main thread)
    if (!plat::isMainThread() && !offMain.exchange(true)) logf("betterkey: CNN Key sorted off the main thread");
    {
        std::lock_guard<std::mutex> l(g_rankLock);
        if (ua) if (auto it = g_rank.find(std::string_view(ua)); it != g_rank.end()) x = it->second;
        if (ub) if (auto it = g_rank.find(std::string_view(ub)); it != g_rank.end()) y = it->second;
    }
    return x - y;
}

static std::string columnTitle() { return opt::title.text(); }

static const char* const g_modelName = "openkeyscan3";  // for the CSV

// OpenKeyScan's model (openkeyscan.bin).
static keycnn::Model& model() {
    static keycnn::Model m;
    static std::once_flag once;
    std::call_once(once, [] {
        std::string res = plat::resourcesDir() + "/openkeyscan.bin", err;
        if (!std::filesystem::exists(plat::fsPath(res))) logf("betterkey: no model (openkeyscan.bin): rekordbox's keys are kept");
        else if (m.load(res, &err)) logf("betterkey: model loaded (openkeyscan.bin)");
        else logf("betterkey: openkeyscan.bin not loaded: %s: rekordbox's keys are kept", err.c_str());
    });
    return m;
}

typedef bool (*PassAudioFn)(const void** reader, const int16_t** l, const int16_t** r, size_t* n);

// Whether the beat job will get the audio pass's samples (then nothing needs decoding before it).
static bool passAudioComing() { return service<PassAudioFn>("streamio.passAudio") && setting("streamio_phrase").integer() != 0; }

// Decodes the song (analysisAudio) and runs the CNN. Takes its own copy of the path: the song source may go away if
// rekordbox cancels the analysis. free: the audio isn't kept for others after this (the key stage is the last to
// need it); a run started at the beat job leaves that to the key stage (keyJob), bettergrid may not have it yet.
static std::function<Result()> cnnJob(const std::string& uri, bool free = true) {
    return [uri, free]() {
        double t0 = now();
        int rate = 0;
        auto mono = analysisAudio(uri, &rate);
        if (free) analysisAudioDone(uri);
        Result res;
        res.path = uri;
        if (!mono || !g_on || !model().loaded()) return res;
        std::vector<float> p = model().predict(mono->data(), mono->size(), rate);
        res.seconds = now() - t0;
        for (int k = 0; k < (int)p.size(); k++)
            if (p[k] > res.prob) { res.prob = p[k]; res.key = k; }
        if (res.key < 0) logf("betterkey: no result for %s (%zu samples at %d Hz)", res.path.c_str(), mono->size(), rate);
        return res;
    };
}

// Runs a job on its own thread. (Not std::async: its future blocks when dropped while still running.)
static std::shared_future<Result> runAsync(std::function<Result()> job) {
    auto p = std::make_shared<std::promise<Result>>();
    std::shared_future<Result> f = p->get_future().share();
    // (anything thrown on a thread of ours, or by starting it on rekordbox's analysis thread, would end rekordbox:
    // no CNN result then, and rekordbox's key stays)
    try {
        std::thread([p, job] {
            Result r;
            try {
                r = job();
            } catch (...) {
                logf("betterkey: the key detection failed, rekordbox's key kept");
                r = Result();
            }
            p->set_value(std::move(r));
        }).detach();
    } catch (...) {
        logf("betterkey: no thread for the key detection, rekordbox's key kept");
        p->set_value(Result());
    }
    return f;
}

// CNN runs started before the key stage: analysis thread -> the run.
namespace {
struct Prefetched {
    std::string uri;
    std::shared_future<Result> result;
    bool freeAtKey = false;  // the key stage frees the track's audio (started at the beat job)
};
}  // namespace
static std::map<const void*, Prefetched> g_prefetched;

// Service "betterkey.prefetch" (called by the analyzer when an analysis it queued starts, on the analysis thread):
// the key CNN starts right away, next to rekordbox's audio and beat passes, instead of at the key stage.
static void keyPrefetch(const void* thread) {
    if (!g_on || !model().loaded()) return;
    if (passAudioComing()) return;  // the beat job brings the audio, and the CNN starts there (keyAtBeatJob)
    std::string uri;
    if (!analysisSong(thread, &uri)) return;
    auto f = runAsync(cnnJob(uri));
    std::lock_guard<std::mutex> l(g_lock);
    g_prefetched[thread] = {uri, f};
}

// Service "betterkey.beatJob" (called by core's hook on the analysis thread at the beat job, once the audio pass's
// samples are what analysisAudio gives): the CNN (~0.3 s) runs next to rekordbox's beat analysis, so its key is there
// when the key stage asks for it (started at the key stage, that stage waited for it, rekordbox's own detection being
// skipped in replace mode).
static void keyAtBeatJob(const void* thread, const std::string& uri) {
    if (!g_on || !model().loaded()) return;
    {
        std::lock_guard<std::mutex> l(g_lock);
        auto it = g_prefetched.find(thread);
        if (it != g_prefetched.end() && it->second.uri == uri) return;  // running since the analysis started
    }
    auto f = runAsync(cnnJob(uri, false));
    std::lock_guard<std::mutex> l(g_lock);
    g_prefetched[thread] = {uri, f, true};
}

// Service "betterkey.keyJob" (called by core's hook on the analysis thread, right before rekordbox's key job):
// starts (or takes over the prefetched) CNN run for it; rbm_hook_key_getKey waits for the result.
static void keyJob(const void* thread, const std::string& uri, void* info) {
    if (!model().loaded()) return;
    std::shared_future<Result> f;
    bool free = false;
    {
        std::lock_guard<std::mutex> l(g_lock);
        auto it = g_prefetched.find(thread);
        if (it != g_prefetched.end() && it->second.uri == uri) f = it->second.result, free = it->second.freeAtKey;
        if (it != g_prefetched.end()) g_prefetched.erase(it);
    }
    if (free) analysisAudioDone(uri);  // (the run holds its own reference if it still needs it)
    if (!f.valid()) f = runAsync(cnnJob(uri));  // runs next to rekordbox's key job
    std::lock_guard<std::mutex> l(g_lock);
    g_results[info] = f;
}
RBM_PROVIDE("betterkey", "betterkey.prefetch", keyPrefetch, &g_on);
RBM_PROVIDE("betterkey", "betterkey.beatJob", keyAtBeatJob, &g_on);
RBM_PROVIDE("betterkey", "betterkey.earlyAudio", keyAtBeatJob, &g_on);
RBM_PROVIDE("betterkey", "betterkey.keyJob", keyJob, &g_on);

static const char* relation(int a, int b) {
    if (a == b) return "same";
    if (a < 0 || b < 0) return "n/a";
    bool ma = a >= 12, mb = b >= 12;
    int ra = a % 12, rb = b % 12;
    if (ma != mb) {
        int major = ma ? rb : ra, minor = ma ? ra : rb;
        if ((major + 9) % 12 == minor) return "relative";
        if (major == minor) return "parallel";
    } else if ((ra + 7) % 12 == rb || (rb + 7) % 12 == ra) {
        return "fifth";
    }
    return "other";
}

// AnalyzeJobKey::getKey(beats, bpm, pcm, n, flag, a, b) -> key code. rekordbox's own detection (the original) only
// computes the key from its arguments and returns it (no writes but to its own buffers: checked in 7.2.20 on the
// Mac), so in replace mode it runs only when the CNN has no key to give.
extern "C" int rbm_hook_key_getKey(void* job, void* beats, float bpm, void* pcm, unsigned n, bool flag, unsigned a, unsigned b) {
    auto own = [&] { return RBM_ORIG(key_getKey, int (*)(void*, void*, float, void*, unsigned, bool, unsigned, unsigned))(job, beats, bpm, pcm, n, flag, a, b); };
    const void* info = *(void* const*)((const char*)job + O_jobSpecialInfo);
    std::shared_future<Result> f;
    bool found = false;
    {
        std::lock_guard<std::mutex> l(g_lock);
        auto it = g_results.find(info);
        if (it != g_results.end()) {
            f = it->second;
            g_results.erase(it);
            found = true;
        }
    }
    if (!found) {
        int rb = own();
        logf("betterkey: key job finished without a CNN result (rekordbox=%d)", rb);
        return rb;
    }
    bool replace = g_replace;
    int rb = replace ? -1 : own();  // (compare: rekordbox's detection while the CNN runs, as before)
    double waitFrom = now();
    // (the CNN takes a second or two; one that has to decode the track itself from a stream that stalled would hold
    // this analysis thread for good)
    double wait = opt::wait.number();
    wait = std::isfinite(wait) ? std::max(0.0, std::min(wait, 600.0)) : 120;
    if (f.wait_for(std::chrono::milliseconds((long long)(wait * 1000))) != std::future_status::ready) {
        logf("betterkey: no CNN result after %.0f s, rekordbox's key kept", wait);
        return rb >= 0 ? rb : own();
    }
    Result res = f.get();
    double waited = now() - waitFrom;
    if (res.key < 0 || !g_on) return rb >= 0 ? rb : own();  // (no result, or switched off meanwhile)
    bool use = replace && res.prob >= g_minConf;
    if (!use && rb < 0) rb = own();  // (under betterkey_min_conf)
    const char* rbName = rb >= 0 && rb < 24 ? keycnn::kKeyNames[rb] : "-";
    const char* rel = relation(rb, res.key);
    logf("betterkey: rekordbox=%s cnn=%s (%.2f) %s, %.1fs (waited %.1fs)%s  %s", rbName, keycnn::kKeyNames[res.key], res.prob,
         rel, res.seconds, waited, use ? ", using cnn" : "", res.path.c_str());
    note(res.path, res.key, res.prob, rbName);
    plat::onMain([] { refreshColumn(kColumnId); });
    static std::mutex csvLock;
    std::lock_guard<std::mutex> l(csvLock);
    std::string csv = csvPath();
    bool fresh = !std::filesystem::exists(plat::fsPath(csv));
    if (FILE* f = plat::openFile(csv, "a")) {
        // title/artist: noted by the analyzer for tracks it loads (Spotify may relink a track to another URI).
        auto clean = [](std::string s) { for (char& c : s) if (c == '"') c = '\''; return s; };
        if (fresh) fprintf(f, "time,rekordbox,cnn,cnn_prob,relation,used,path,title,artist,model\n");
        fprintf(f, "%.0f,%s,%s,%.3f,%s,%d,\"%s\",\"%s\",\"%s\",%s\n", now(), rbName, keycnn::kKeyNames[res.key], res.prob, rel, use,
                res.path.c_str(), clean(trackNote(res.path, "title")).c_str(), clean(trackNote(res.path, "artist")).c_str(), g_modelName);
        fclose(f);
    }
    return use ? res.key : rb;
}

// windows-optional: an_keyResample
// CBeatAnalyzeThread::analyze resamples the entire track solely for rekordbox's own key detector. Skip it when
// OpenKeyScan is loaded in unconditional replace mode with passAudio available (~80-150 ms saved per track).
extern "C" int rbm_hook_an_keyResample(void* wrapper, float* in, int inLen, float* out, int outLen, float ratio, int ch, int a, float* b) {
    if (g_on && g_replace.load(std::memory_order_relaxed) && g_minConf.load(std::memory_order_relaxed) <= 0.0f &&
        model().loaded() && provided("streamio.passAudio"))
        return 0;
    return RBM_ORIG(an_keyResample, int (*)(void*, float*, int, float*, int, float, int, int, float*))(wrapper, in, inLen, out, outLen, ratio, ch, a, b);
}

static void tick() {
    g_replace = opt::mode.text() == "replace";
    g_minConf = (float)opt::minConf.number();
}

static void init() {
    tick();
    plat::background(loadResults);
    model();
}

RBM_COLUMN({.id = kColumnId, .title = columnTitle, .text = columnText, .compare = columnCompare, .after = 55, .enabled = &g_on});
RBM_MOD({.name = "betterkey", .init = init, .tick = tick, .enabled = &g_on,
         .title = "Keys",
         .about = "Detects keys with a neural network trained for it, which is right more often than rekordbox.",
         .area = "analysis", .order = 30, .live = true});
