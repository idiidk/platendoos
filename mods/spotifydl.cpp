// spotifydl: watches the Spotify SDK's HTTPS requests, eliminates rekordbox's O(N^2) per-chunk Ogg rescan during
// downloads, and shortens hardcoded Spotify polling sleeps (streaming reader, search, library loaders).
//   config: spotifydl=0 to disable
//           spotifydl_debug=1   also log every audio piece, and the first audio answer in full
#include "../core/rbmod.h"
#include <string.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#endif
#include <atomic>
#include <map>
#include <mutex>
#include <unordered_map>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting debug{"spotifydl_debug", false, {.label = "Also log every audio piece", .debug = true}};
}  // namespace opt

static volatile bool g_on = true;

namespace {
struct SpHTTPHeader { const char* key; const char* value; };
typedef void (*GetDone)(int err, int curl, const char* msg, int status, const SpHTTPHeader* hdrs, unsigned nhdrs,
                        const unsigned char* body, unsigned len, void* ctx);
struct Call {
    GetDone cb;
    void* ctx;
    double t0;
    int err = 0, curl = 0, status = 0;
    unsigned len = 0;
    bool answered = false;
};
struct Download {
    double start = 0, firstByte = 0, blocked = 0, lastEnd = 0, gaps = 0;
    long long bytes = 0;
    int pieces = 0;
    int timers = 0;
    double timerReq = 0, timerActual = 0;
};
struct TimerCtx {
    void (*cb)(void*);
    void* arg;
    unsigned ms;
    double t0;
};
}  // namespace

static std::mutex g_lock;
static std::map<std::string, Download> g_downloads;  // by audio file id
static std::atomic<int> g_activeDownloads{0};

struct OggHeaderCache {
    int f40 = 0;   // ov_pcm_total
    int f68 = 0;   // sampleRate
    int f6c = 0;   // channels (lo16) | bitsPerSample (hi16)
    double at = 0;
};
static std::mutex g_oggLock;
static std::unordered_map<std::string, OggHeaderCache> g_oggCache;

static void pruneDownloadsLocked(double tNow) {
    for (auto it = g_downloads.begin(); it != g_downloads.end();) {
        if (tNow - it->second.lastEnd > 60.0) it = g_downloads.erase(it);
        else ++it;
    }
    g_activeDownloads.store((int)g_downloads.size(), std::memory_order_relaxed);
}

// windows-optional: sp_ogg_open sp_stream_sleep sp_search_sleep sp_lib_sleep sp_lib_async_sleep
extern "C" bool rbm_hook_sp_ogg_open(void* ogg, void* stream, const JStr* path, bool b) {
    auto orig = RBM_ORIG(sp_ogg_open, bool (*)(void*, void*, const JStr*, bool));
    if (!g_on || !ogg || !path || !path->text || !path->text[0]) return orig(ogg, stream, path, b);
    std::string key = path->text;
    {
        std::lock_guard<std::mutex> l(g_oggLock);
        auto it = g_oggCache.find(key);
        if (it != g_oggCache.end() && it->second.f68 > 0 && (it->second.f6c & 0xffff) > 0) {
            *(int*)((char*)ogg + 0x40) = it->second.f40;
            *(int*)((char*)ogg + 0x68) = it->second.f68;
            *(int*)((char*)ogg + 0x6c) = it->second.f6c;
            it->second.at = now();
            return true;
        }
    }
    bool ok = orig(ogg, stream, path, b);
    if (ok) {
        OggHeaderCache c;
        c.f40 = *(const int*)((const char*)ogg + 0x40);
        c.f68 = *(const int*)((const char*)ogg + 0x68);
        c.f6c = *(const int*)((const char*)ogg + 0x6c);
        c.at = now();
        if (c.f68 > 0 && (c.f6c & 0xffff) > 0) {
            std::lock_guard<std::mutex> l(g_oggLock);
            if (g_oggCache.size() >= 64) {
                auto oldest = g_oggCache.begin();
                for (auto it = g_oggCache.begin(); it != g_oggCache.end(); ++it)
                    if (it->second.at < oldest->second.at) oldest = it;
                g_oggCache.erase(oldest);
            }
            g_oggCache[key] = c;
        }
    }
    return ok;
}

extern "C" void rbm_hook_sp_stream_sleep(int ms) {
    auto orig = RBM_ORIG(sp_stream_sleep, void (*)(int));
    orig((g_on && ms > 5) ? 5 : ms);
}
extern "C" void rbm_hook_sp_search_sleep(int ms) {
    auto orig = RBM_ORIG(sp_search_sleep, void (*)(int));
    if (g_on) return;  // unconditional 100 ms delay right before creating SpotifySearchTrackLoader
    orig(ms);
}
extern "C" void rbm_hook_sp_lib_sleep(int ms) {
    auto orig = RBM_ORIG(sp_lib_sleep, void (*)(int));
    orig((g_on && ms > 5) ? 5 : ms);
}
extern "C" void rbm_hook_sp_lib_async_sleep(int ms) {
    auto orig = RBM_ORIG(sp_lib_async_sleep, void (*)(int));
    orig((g_on && ms > 5) ? 5 : ms);
}

static void timerDone(void* p) {
    TimerCtx* tc = (TimerCtx*)p;
    double actual = now() - tc->t0;
    if (g_activeDownloads.load(std::memory_order_relaxed) > 0) {
        std::lock_guard<std::mutex> l(g_lock);
        for (auto& kv : g_downloads) {
            kv.second.timers++;
            kv.second.timerReq += tc->ms / 1000.0;
            kv.second.timerActual += actual;
        }
        if (opt::debug.integer()) logf("spotifydl: timer req=%ums actual=%.1fms", tc->ms, actual * 1000.0);
    }
    void (*cb)(void*) = tc->cb;
    void* arg = tc->arg;
    delete tc;
    if (cb) cb(arg);
}

// windows-optional: sp_timer_start
extern "C" int rbm_hook_sp_timer_start(unsigned ms, void (*cb)(void*), void* arg, void* client) {
    auto orig = RBM_ORIG(sp_timer_start, int (*)(unsigned, void (*)(void*), void*, void*));
    if (!g_on || !cb || !client || g_activeDownloads.load(std::memory_order_relaxed) <= 0)
        return orig(ms, cb, arg, client);
    TimerCtx* tc = new TimerCtx{cb, arg, ms, now()};
    int r = orig(ms, timerDone, tc, client);
    if (r != 0) delete tc;
    return r;
}

static void done(int err, int curl, const char* msg, int status, const SpHTTPHeader* hdrs, unsigned nhdrs,
                 const unsigned char* body, unsigned len, void* ctx) {
    Call* c = (Call*)ctx;
    c->err = err, c->curl = curl, c->status = status, c->len = len, c->answered = true;
    static bool shown;
    if (!shown && opt::debug.integer() && status == 206) {
        shown = true;
        logf("spotifydl: answer: err %d, %d, msg %s, status %d, %u bytes, %u headers", err, curl, msg ? msg : "(null)", status, len, nhdrs);
        for (unsigned i = 0; hdrs && i < nhdrs; i++) logf("spotifydl:   %s: %s", hdrs[i].key ? hdrs[i].key : "?", hdrs[i].value ? hdrs[i].value : "");
    }
    c->cb(err, curl, msg, status, hdrs, nhdrs, body, len, c->ctx);
}

// "https://host/a/b/c?query" -> "host/a/b" (no query, at most two path parts)
static std::string where(const char* url) {
    const char* p = strstr(url, "://");
    p = p ? p + 3 : url;
    std::string s;
    int slashes = 0;
    for (; *p && *p != '?'; p++) {
        if (*p == '/' && ++slashes > 2) break;
        s += *p;
    }
    return s;
}

static void get(const char* url, const SpHTTPHeader* hdrs, unsigned nhdrs, unsigned timeout, GetDone cb, void* ctx, void* client);

// The hook itself is also spotifyfix's gate (whether or not this mod is on): during a Spotify logout the request
// is answered with an error at once, so the download ends instead of locking up with the logout (see spotifyfix).
extern "C" void rbm_hook_sp_https_get(const char* url, const SpHTTPHeader* hdrs, unsigned nhdrs, unsigned timeout,
                                      GetDone cb, void* ctx, void* client) {
    static std::atomic<bool> looked{false};
    static bool (*enter)() = nullptr;
    static void (*leave)() = nullptr;
    if (!looked.load(std::memory_order_acquire)) {
        enter = service<bool (*)()>("spotifyfix.httpEnter");
        leave = service<void (*)()>("spotifyfix.httpLeave");
        looked.store(true, std::memory_order_release);
    }
    if (enter && leave) {
        if (!enter()) {
            if (cb) cb(1, 0, "", 0, nullptr, 0, nullptr, 0, ctx);
            return;
        }
        get(url, hdrs, nhdrs, timeout, cb, ctx, client);
        leave();
    } else {
        get(url, hdrs, nhdrs, timeout, cb, ctx, client);
    }
}

static void get(const char* url, const SpHTTPHeader* hdrs, unsigned nhdrs, unsigned timeout, GetDone cb, void* ctx, void* client) {
    auto orig = RBM_ORIG(sp_https_get, void (*)(const char*, const SpHTTPHeader*, unsigned, unsigned, GetDone, void*, void*));
    if (!g_on || !url) return orig(url, hdrs, nhdrs, timeout, cb, ctx, client);
    long long from = -1, to = -1;
    for (unsigned i = 0; hdrs && i < nhdrs; i++)
        if (hdrs[i].key && !strcasecmp(hdrs[i].key, "range") && hdrs[i].value) sscanf(hdrs[i].value, "bytes=%lld-%lld", &from, &to);
    const char* a = strstr(url, "/audio/");
    std::string id = a ? std::string(a + 7, strcspn(a + 7, "?/")).substr(0, 12) : "";

    Call* c = new Call{cb, ctx, now()};
    orig(url, hdrs, nhdrs, timeout, done, c, client);
    double took = now() - c->t0;
    if (!c->answered) {  // not answered before returning (not seen so far): leave the call to its callback
        logf("spotifydl: %s returned after %.1fs without an answer yet", where(url).c_str(), took);
        return;
    }
    bool failed = c->err || c->status >= 400 || c->status == 0;
    if (!a || failed) {
        if (a && failed) {
            std::lock_guard<std::mutex> l(g_lock);
            g_downloads.erase(id);
            pruneDownloadsLocked(now());
        }
        if (took > 1 || failed)
            logf("spotifydl: %s took %.1fs: status %d, error %d/%d", where(url).c_str(), took, c->status, c->err, c->curl);
    } else if (from >= 0) {
        double tEnd = now();
        std::lock_guard<std::mutex> l(g_lock);
        pruneDownloadsLocked(tEnd);
        if (from == 0) {
            g_downloads[id] = Download{c->t0, tEnd, 0, tEnd, 0};
            g_activeDownloads.store((int)g_downloads.size(), std::memory_order_relaxed);
        }
        auto it = g_downloads.find(id);
        if (it != g_downloads.end()) {
            Download& d = it->second;
            double gap = (from > 0 && d.lastEnd > 0) ? std::max(0.0, c->t0 - d.lastEnd) : 0.0;
            if (opt::debug.integer())
                logf("spotifydl: %s bytes %lld-%lld: %u in %.3fs (gap %.3fs)", id.c_str(), from, to, c->len, took, gap);
            d.pieces++, d.bytes += c->len;
            if (from > 0) d.blocked += took, d.gaps += gap;
            d.lastEnd = tEnd;
            // The SDK asks for 128 KB, then 512 KB pieces, and only the rest of the file at the end.
            if (from > 0 && ((to >= 0 && to - from + 1 < 524288) || (long long)c->len < to - from + 1)) {
                logf("spotifydl: %s downloaded %.1f MB in %.1fs (first byte after %.2fs; %d pieces kept it waiting %.1fs, gaps %.2fs; %d timers req %.2fs actual %.2fs)",
                     id.c_str(), d.bytes / 1e6, tEnd - d.start, d.firstByte - d.start, d.pieces, d.blocked, d.gaps,
                     d.timers, d.timerReq, d.timerActual);
                g_downloads.erase(it);
                g_activeDownloads.store((int)g_downloads.size(), std::memory_order_relaxed);
            }
        }
    }
    delete c;
}

// The window's sidebar area this mod is shown in (core/settings.h: the first declaration of an area counts).
namespace { const rbm::settings::Area kArea{"spotify", "Spotify",
    "Spotify playlists, their audio and their cover art.",
    "<path d=\"M3 5.5c3.5-1.3 7-1 10 .8M3.8 8.3c2.9-1 5.8-.7 8.2.7M4.8 11c2.1-.6 4.1-.4 5.9.5\"/>", 40}; }

RBM_MOD({.name = "spotifydl", .enabled = &g_on,
         .title = "Spotify load times",
         .about = "Logs where a Spotify track's load time goes.",
         .area = "spotify", .order = 90, .live = true});
