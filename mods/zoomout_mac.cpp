// zoomout: the decks' enlarged waveforms zoom out further than rekordbox lets them.
// In Performance mode a deck's zoom is a level, 1-7 (UiPlayer +0x53c, saved as Player<n>_WaveViewRatioDJ), that
// UiPlayer::getWaveRatioValueForDJ looks up in a table: 1000 ... 24000 for horizontal waveforms, smaller ones for
// vertical. The waveform view itself draws far larger values: Mix Point Link's own table goes to 1800000. The mod adds
// levels after 7, each a multiple of the layout's last one, the steps Mix Point Link takes above 24000.
//   Zoom out (the - button, the keyboard, a controller): handleSwitchEvent stores min(level, 6) + 1, then asks for its
//   value: the hook there puts the next level in its place if the deck was on 7 or further.
//   Zoom in stores level - 1 for any level: only the value is needed. Reset is rekordbox's (level 5).
//   Everything else (a track loads, the layout changes, rekordbox's own zoom link) asks getWaveRatioValue.
// Without the mod rekordbox shows a saved level past 7 as its level 5, and zooming works on from there.
// The part of the waveform further than the deck's audio reaches: rekordbox computes a deck's waveform from the audio the
// deck has in memory, about 28 s past the playhead (djplay::WaveZoom::readWaveZoom: a piece without its audio is refused
// and tried again later). Its own levels show 12 s past it, so there it is never seen; a level further out stayed blank
// from there on. While a deck is on such a level, a refused piece is computed by a WaveZoom of the mod's own, made as
// rekordbox's edit mode makes one: it reads the track's file. Only local files: a streaming track fills in as it plays.
// With a stem muted the waveform is that of the other stems, which only the deck has: no file for those pieces either.
//   development: command-zoomout (config folder): "out <deck 1-4>", "in <deck>", "reset <deck>": as the zoom buttons
#include "../core/rbmod.h"
#include <algorithm>
#include <atomic>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <stdio.h>
#include <string.h>

using namespace rbm;

static volatile bool g_on = true;

static const Offset O_level{0x53c, "__ZN6djplay8UiPlayer17getWaveRatioValueEv", "ldr x19", 4};  // UiPlayer: the deck's zoom level (Performance mode)
// Mix Point Link is on: as getWaveRatioValue asks (UiPlayer -> UiManager -> ... -> bool). It has levels of its own.
static const Offset O_manager{0x448, "__ZN6djplay8UiPlayer17getWaveRatioValueEv", "ldr x19", 2};
static const Offset O_component{0xe0, "__ZN6djplay8UiPlayer17getWaveRatioValueEv", "ldr x8", 0};
static const Offset O_panel{0x148, "__ZN6djplay8UiPlayer17getWaveRatioValueEv", "ldr x8", 1};
static const Offset O_mpl{0x638, "__ZN6djplay8UiPlayer17getWaveRatioValueEv", "ldr x8", 2};
static bool mixPointLink(void* player) {
    const char* p = (const char*)player;
    for (size_t o : {(size_t)O_manager, (size_t)O_component, (size_t)O_panel}) {
        if (!p) return false;
        p = *(const char* const*)(p + o);
    }
    return p && p[O_mpl] != 0;
}
static const Addr A_getUiPlayer{"__ZN6browse14PlayerAccessor11getUiPlayerEN6djplay9ePlayerIDE"};

static const Addr A_switchEvent{"__ZN6djplay8UiPlayer17handleSwitchEventENS_10eMessageIDENS_9eSwitchIDENS_10eOperateIDEi", intptr_t(0), ""};
enum { SW_ZOOM_IN = 0x35, SW_ZOOM_RESET = 0x36, SW_ZOOM_OUT = 0x37 };  // eSwitchID

static const int kLast = 7;                                    // rekordbox's last level
static const double kFurther[] = {2, 3.5, 5, 10, 20};          // levels 8, 9, ...: times the last one's value
static const int kMax = kLast + (int)std::size(kFurther);

using ValueFn = int (*)(void*, int, bool);

// Each deck's level as last seen: handleSwitchEvent has already overwritten it when the zoom out hook runs. (Main thread.)
static struct { void* player; int level; } g_seen[4];
static void seen(void* player, int level) {
    for (auto& s : g_seen) if (s.player == player) s.level = level;  // (tick says which players there are)
}
static int lastSeen(void* player) {
    for (auto& s : g_seen) if (s.player == player) return s.level;
    return 0;
}

static int valueOf(ValueFn orig, void* player, int level, bool mpl) {
    if (level <= kLast) return orig(player, level, mpl);
    return (int)(orig(player, kLast, mpl) * kFurther[std::min(level, kMax) - kLast - 1]);
}

extern "C" int rbm_hook_zoom_value(void* player, int level, bool mpl) {
    auto orig = RBM_ORIG(zoom_value, ValueFn);
    if (!g_on || mixPointLink(player)) return orig(player, level, mpl);  // (Intel: one jump for both)
    if (plat::isMainThread()) seen(player, level);
    return valueOf(orig, player, level, mpl);
}
extern "C" int rbm_hook_zoom_in(void* player, int level, bool mpl) {
    auto orig = RBM_ORIG(zoom_in, ValueFn);
    if (!g_on) return orig(player, level, mpl);
    seen(player, level);
    return valueOf(orig, player, level, mpl);
}
extern "C" int rbm_hook_zoom_out(void* player, int level, bool mpl) {
    auto orig = RBM_ORIG(zoom_out, ValueFn);
    if (!g_on) return orig(player, level, mpl);
    if (int was = lastSeen(player); level == kLast && was >= kLast) {
        level = std::min(was + 1, kMax);
        *(int*)((char*)player + O_level) = level;  // (what handleSwitchEvent shows and saves next)
    }
    seen(player, level);
    return valueOf(orig, player, level, mpl);
}

// ---- the waveform past the deck's audio --------------------------------------------------------------------------------------

static const Addr A_waveZoomVt{"__ZTVN6djplay8WaveZoomE", 0x10}, A_filterVt{"__ZTVN8analyzer14BandPassFilterE", 0x10};
static const Addr A_criticalSection{"__ZN4juce15CriticalSectionC1Ev"};
#define ZO_READ "__ZN6djplay8WaveZoom12readWaveZoomEmmbbbN4juce5ArrayIiNS1_20DummyCriticalSectionELi0EEE"
static const Offset O_count{0x38, ZO_READ, "ldr x23", 12};  // WaveZoom: points in all (one per ms)
static const Offset O_points{0x48, ZO_READ, "ldr x0", 1};   // WaveZoom: the points, 12 bytes each
static const Offset O_size{0x760, "__ZN6djplay8UiPlayer12loadSongFileEPKN2db20MovableItemBasicInfoENS_9eLoadTypeEbii", "movz x0", 5};  // sizeof(WaveZoom)
static const size_t kPoint = 12;

using ReadFn = int (*)(void*, unsigned long, unsigned long, bool, bool, bool, void*);
using SourceFn = int (*)(void*, const void*);

static void (*o_deleteWave)(void*);
static bool g_deletePatched = false;

static void destroyOwn(void* own) {
    if (!own) return;
    // Call the original WaveZoom::~WaveZoom() directly: deleteObject(own) would re-enter our patched deleteWave()
    // and lock g_farLock while far->lock is held (lock-order inversion vs closeFiles()).
    if (o_deleteWave) o_deleteWave(own);
    else deleteObject(own);
}

namespace {
// A deck's WaveZoom and the mod's own for the same track (null until needed).
struct Far {
    ~Far() {
        // Never invoke JUCE/engine destructors after rekordbox's shutdown has begun.
        if (own && !quitting()) destroyOwn(own);
    }  // (closes the file: waits for its reading thread, so not on the main thread)
    std::mutex lock;
    std::string path;
    void* own = nullptr;
    bool failed = false;
    double used = 0;
    double notBefore = 0;  // the drive didn't answer: not again before then
    // The points the deck's WaveZoom already has, and the bands they are for: rekordbox makes the pieces anew after every zoom,
    // from the points, and would compute those again too.
    std::vector<bool> done;
    int bands = -1;
};
struct FarState {
    std::mutex lock;
    std::map<void*, std::shared_ptr<Far>> map;
};
}  // namespace
// Heap-allocated so exit() never destroys a live mutex/map while a WaveView or background thread still runs.
static FarState& farState() { static auto* s = new FarState(); return *s; }
static std::atomic<bool> g_wanted{false};       // a deck is on a level past rekordbox's (tick)
static std::atomic<bool> g_loading{false};      // a deck is loading: the drive is its (tick)
static thread_local bool t_noWait;       // rekordbox's 100 ms pause after a refused piece isn't needed: the file is next

// As rekordbox makes one where it has no deck to read from (editapp::PaletteWaveForm::initializePalette).
static void* makeWaveZoom(const std::string& path) {
    char* w = (char*)::operator new(O_size);
    memset(w, 0, O_size);
    *(void**)w = (void*)(A_waveZoomVt + g_slide);
    *(int*)(w + 0x60) = *(int*)(w + 0x64) = 1;
    for (int i = 0; i < 18; i++) *(void**)(w + 0xa8 + 0x58 * i) = (void*)(A_filterVt + g_slide);
    at<void (*)(void*)>(A_criticalSection)(w + 0x720);
    JStr file(path.c_str());  // (a juce::File is its path)
    if (int e = RBM_ORIG(zoom_source, SourceFn)(w, &file)) {
        logf("zoomout: %s can't be read for its waveform (%d)", path.c_str(), e);
        destroyOwn(w);
        return nullptr;
    }
    return w;
}

// The track of a deck's WaveZoom (WidgetWaveView::initializeWave; main thread).
extern "C" int rbm_hook_zoom_source(void* wave, const void* file) {
    if (g_on && g_deletePatched && O_size == 0x760 && !RBM_MAC_X86 && !quitting()) {  // (laid out as the mod makes it; Intel: not checked)
        const char* raw = file ? *(const char* const*)file : nullptr;
        std::string path = raw ? raw : "";
        int r = RBM_ORIG(zoom_source, SourceFn)(wave, file);  // (0: set up now; it answers 4 when it was already)
        std::shared_ptr<Far> old;
        {
            auto& st = farState();
            std::lock_guard<std::mutex> l(st.lock);
            auto& far = st.map[wave];
            if (!far || r == 0 || far->path != path) old = std::move(far), far = std::make_shared<Far>(), far->path = path;
        }
        if (old && !quitting()) plat::background([old = std::move(old)]() mutable { old.reset(); });
        return r;
    }
    return RBM_ORIG(zoom_source, SourceFn)(wave, file);
}

static std::shared_ptr<Far> farOf(void* wave) {
    if (quitting()) return nullptr;
    auto& st = farState();
    std::lock_guard<std::mutex> l(st.lock);
    auto it = st.map.find(wave);
    return it == st.map.end() ? nullptr : it->second;
}
// The points of a read that count: it starts early, to settle its filters. 300 points for 3Band (WaveView::create3BandsWaveInfo, the
// only one that sets c), 12 for the other waveform colours (createWaveInfo).
static size_t firstOf(unsigned long from, bool c) { return from ? from + (c ? 300 : 12) : 0; }
static int bandsOf(bool a, bool b, bool c) { return a | b << 1 | c << 2; }
static void setDone(Far& f, size_t start, size_t end, int bands) {  // (far->lock held)
    if (f.bands != bands) f.done.clear(), f.bands = bands;
    if (f.done.size() < end) f.done.resize(end);
    std::fill(f.done.begin() + start, f.done.begin() + end, true);
}
static bool isDone(const Far& f, size_t start, size_t end, int bands) {
    return f.bands == bands && start < end && end <= f.done.size() && std::find(f.done.begin() + start, f.done.begin() + end, false) == f.done.begin() + end;
}

static bool readFar(Far* far, void* wave, unsigned long from, unsigned long n, bool a, bool b, bool c, void* parts) {
    if (quitting()) return false;
    const size_t start = firstOf(from, c);
    char* to0 = *(char**)((char*)wave + O_points);
    const size_t waveCount0 = *(size_t*)((char*)wave + O_count);
    if (!to0 || start >= std::min((size_t)(from + n), waveCount0)) return false;  // (avoid opening/decoding when target buffer isn't ready)
    std::lock_guard<std::mutex> l(far->lock);
    if (quitting() || far->failed || far->path.empty() || far->path[0] != '/') return false;  // (a streaming URI)
    const double began = now();
    if (began < far->notBefore) return false;
    if (!far->own) {
        far->own = makeWaveZoom(far->path);
        far->failed = !far->own;
        if (far->failed) return false;
        logf("zoomout: the waveform past the deck's audio comes from the file: %s", far->path.c_str());
    }
    far->used = began;
    if (RBM_ORIG(zoom_read, ReadFn)(far->own, from, n, a, b, c, parts) < 0) {
        // (rekordbox's reader waits up to 5 s for the drive, and the view waits for this thread when it makes its pieces anew)
        if (now() - began > 1) far->notBefore = now() + 10;
        return false;
    }
    char *to = *(char**)((char*)wave + O_points), *src = *(char**)((char*)far->own + O_points);
    size_t end = std::min({(size_t)(from + n), *(size_t*)((char*)wave + O_count), *(size_t*)((char*)far->own + O_count)});
    if (!to || !src || start >= end) return false;
    memcpy(to + start * kPoint, src + start * kPoint, (end - start) * kPoint);
    setDone(*far, start, end, bandsOf(a, b, c));
    return true;
}

// WaveDataZoom::readWaveData, on the waveform view's own thread: < 0, the piece isn't there.
extern "C" int rbm_hook_zoom_read(void* wave, unsigned long from, unsigned long n, bool a, bool b, bool c, void* parts) {
    auto orig = RBM_ORIG(zoom_read, ReadFn);
    auto far = (g_on && !quitting()) ? farOf(wave) : nullptr;
    if (!far) return orig(wave, from, n, a, b, c, parts);
    const bool muted = parts && *(const int*)((const char*)parts + 0xc) != 0;  // (parts: a juce::Array<int>, the muted stems)
    const size_t start = firstOf(from, c), end = std::min((size_t)(from + n), *(size_t*)((char*)wave + O_count));
    {
        std::lock_guard<std::mutex> l(far->lock);
        // These points are of the other stems now, or of another waveform colour: what was there before isn't any more.
        if (muted || far->bands != bandsOf(a, b, c)) far->done.clear(), far->bands = bandsOf(a, b, c);
        else if (g_wanted && isDone(*far, start, end, bandsOf(a, b, c))) return 0;
    }
    const bool file = g_wanted && !g_loading && !muted && !quitting();
    t_noWait = file;
    int r = orig(wave, from, n, a, b, c, parts);
    t_noWait = false;
    if (r >= 0) {
        if (!g_wanted || muted || start >= end || quitting()) return r;  // (rekordbox's own levels: nothing to remember)
        std::lock_guard<std::mutex> l(far->lock);
        setDone(*far, start, end, bandsOf(a, b, c));
        return r;
    }
    if (!file) return r;
    if (readFar(far.get(), wave, from, n, a, b, c, parts)) return 0;
    RBM_ORIG(zoom_wait, void (*)(int))(100);
    return r;
}
extern "C" void rbm_hook_zoom_wait(int ms) {
    if (!t_noWait) RBM_ORIG(zoom_wait, void (*)(int))(ms);
}

// WidgetWaveView::loadWaveInfo, once per frame, puts one finished piece on screen (or scales one after a zoom) when a piece is
// smaller than the view. Nearly a thousand pieces took half a minute: on a level past rekordbox's it does more of them per
// frame, for up to 3 ms.
static const Addr A_viewVt{"__ZTVN6djplay14WidgetWaveViewE", 0x10};
static const Offset V_loadWaveInfo{0x268, "__ZTVN6djplay14WidgetWaveViewE", "vt:__ZN6djplay14WidgetWaveView12loadWaveInfoEv", 0};
static void (*o_loadWaveInfo)(void*);
static thread_local bool t_placed;
extern "C" void rbm_hook_zoom_place(void* image, void* piece, int width) {
    t_placed = true;
    RBM_ORIG(zoom_place, void (*)(void*, void*, int))(image, piece, width);
}
static void loadWaveInfo(void* view) {
    const double until = g_on && g_wanted ? now() + 0.003 : 0;
    do {
        t_placed = false;
        o_loadWaveInfo(view);
    } while (until > 0 && t_placed && now() < until);
}
// rekordbox deletes a track's WaveZoom (another track on the deck, or none): what the mod has for it goes too.
static const Offset V_delete{0x8, "__ZTVN6djplay8WaveZoomE", "vt:__ZN6djplay8WaveZoomD0Ev", 0};
static void deleteWave(void* wave) {
    std::shared_ptr<Far> far;
    if (!quitting()) {
        auto& st = farState();
        std::lock_guard<std::mutex> l(st.lock);
        if (auto it = st.map.find(wave); it != st.map.end()) far = std::move(it->second), st.map.erase(it);
    }
    o_deleteWave(wave);
    if (far && !quitting()) plat::background([far = std::move(far)]() mutable { far.reset(); });
}
// Synchronously close our own WaveZoom instances before rekordbox's own shutdown tears down JUCE.
static void onQuit() {
    std::map<void*, std::shared_ptr<Far>> drained;
    {
        auto& st = farState();
        std::lock_guard<std::mutex> l(st.lock);
        drained.swap(st.map);
    }
    for (auto& [wave, far] : drained) {
        std::lock_guard<std::mutex> l(far->lock);
        far->failed = true;
        if (far->own) destroyOwn(far->own), far->own = nullptr;
    }
}
static void init() {
    atQuit(onQuit);
    if (!RBM_MAC_X86) {
        if (O_size != 0x760) {
            logf("zoomout: far-level file reading off: WaveZoom size is 0x%zx (expected 0x760)", (size_t)O_size);
        } else {
            void** del = (void**)(A_waveZoomVt + g_slide + V_delete);
            o_deleteWave = (void (*)(void*))*del;
            g_deletePatched = patchSlot(del, (void*)deleteWave);
            if (!g_deletePatched) logf("zoomout: far-level file reading off: WaveZoom destructor slot can't be patched");
        }
    }
    void** slot = (void**)(A_viewVt + g_slide + V_loadWaveInfo);
    o_loadWaveInfo = (void (*)(void*))*slot;  // (before the swap: the views draw on their own thread)
    if (!patchSlot(slot, (void*)loadWaveInfo)) logf("zoomout: far levels fill in slowly: the view's drawing can't be reached");
}

// Closes the files a moment after they were last needed (a USB stick can be taken out).
static void closeFiles() {
    if (quitting()) return;
    std::vector<std::shared_ptr<Far>> idle;
    {
        auto& st = farState();
        std::lock_guard<std::mutex> l(st.lock);
        for (auto& [wave, far] : st.map)
            if (far->lock.try_lock()) {
                if (far->own && now() - far->used > 3) idle.push_back(far);
                far->lock.unlock();
            }
    }
    for (auto& far : idle)
        plat::background([far] {
            if (quitting()) return;
            std::lock_guard<std::mutex> l(far->lock);
            if (!quitting() && far->own && now() - far->used > 3) destroyOwn(far->own), far->own = nullptr;
        });
}

// The levels as they are now: rekordbox also sets one without asking for its value (the saved one, at a load).
static void tick() {
    bool wanted = false, loading = false;
    for (int d = 0; d < deckCount() && d < 4; d++)
        if (void* p = at<void* (*)(int)>(A_getUiPlayer)(d)) {
            g_seen[d] = {p, *(const int*)((const char*)p + O_level)};
            wanted |= g_seen[d].level > kLast && deckLoaded(d);
            loading |= deckLoading(d);
        }
    g_wanted = wanted, g_loading = loading;
    static int n;
    if (++n % 10 == 0) closeFiles();
    std::string cmd = devCommand("zoomout");
    char what[8] = "";
    int d = 0;
    if (cmd.empty() || !A_switchEvent || sscanf(cmd.c_str(), "%7s %d", what, &d) != 2 || d < 1 || d > 4 || !g_seen[d - 1].player) return;
    int sw = !strcmp(what, "out") ? SW_ZOOM_OUT : !strcmp(what, "in") ? SW_ZOOM_IN : SW_ZOOM_RESET;
    void* p = g_seen[d - 1].player;
    int was = g_seen[d - 1].level;
    at<void (*)(void*, int, int, int, int)>(A_switchEvent)(p, 0, sw, 1, 0);
    int level = *(const int*)((const char*)p + O_level);
    logf("zoomout: deck %d %s: level %d -> %d (value %d)", d, what, was, level, valueOf(RBM_ORIG(zoom_out, ValueFn), p, level, false));
}

RBM_MOD({.name = "zoomout", .init = init, .tick = tick, .enabled = &g_on,
         .title = "Zoom out further",
         .about = "The decks' waveforms zoom out up to 20 times further than rekordbox allows, with the same zoom buttons.",
         .area = "decks", .order = 5, .author = "@jipvanb", .live = true});
