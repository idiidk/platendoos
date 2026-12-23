// phrasebar: djay Pro-inspired repeating visual phrase counter for each deck (macOS & Windows).
//
// Reads each loaded deck's live beatgrid (DjEngineIF::getBeatGrid -> FormattedBeatGrid) and playhead position
// (DjEngineIF::getPlayingTimeFloatMs) at 30 Hz and renders a high-contrast, beatgrid-synchronized repeating phrase
// counter (e.g. "13/16", 4 beat dots, smooth progress bar, and amber/red warning before the next phrase) near each
// deck's waveform in both 2-deck and 4-deck layouts. Zero hooks in hooks.def.
//
//   - Selectable 4, 8, 16, or 32-bar intervals (phrasebar_bars)
//   - Automatically resets after each interval; independent per deck (decks 1-4)
//   - Visual progress bar + amber/red color warning before the next phrase (phrasebar_warn_bars)
//   - Adjustable phrase alignment: global bar offset (phrasebar_offset) + click any deck's badge to align bar 1,
//     right-click or Shift+click to reset that deck's alignment (phrasebar_click_align)
//
//   config: phrasebar=0 to disable (takes effect live)
//           phrasebar_bars=16          4, 8, 16, or 32 bars per phrase
//           phrasebar_warn_bars=2      bars before phrase end to warn (0, 1, 2, 4)
//           phrasebar_offset=0         global phrase alignment offset in bars (-31..31)
//           phrasebar_size=normal      compact, normal, or large
//           phrasebar_click_align=1    click a deck's counter to align bar 1; right-click/Shift+click to reset
#include "../core/rbmod.h"
#include "phrasebar_overlay.h"
#include "rtti.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace rbm;

namespace opt {
const Setting bars{"phrasebar_bars", 16, {.label = "Phrase length",
    .help = "Repeating bar interval for the phrase counter.",
    .choices = {{"4", "4 bars"}, {"8", "8 bars"}, {"16", "16 bars"}, {"32", "32 bars"}}}};
const Setting warnBars{"phrasebar_warn_bars", 2, {.label = "Warning before next phrase",
    .help = "Highlight the counter amber/red on the final bars of each phrase.",
    .choices = {{"0", "Off"}, {"1", "Last 1 bar"}, {"2", "Last 2 bars"}, {"4", "Last 4 bars"}}}};
const Setting offset{"phrasebar_offset", 0, {.label = "Global phrase offset",
    .help = "Shift bar alignment across all decks (or click a deck's counter directly).",
    .unit = "bars", .min = -31, .max = 31, .step = 1}};
const Setting size{"phrasebar_size", "normal", {.label = "Counter size",
    .choices = {{"compact", "Compact"}, {"normal", "Normal"}, {"large", "Large"}}}};
const Setting clickAlign{"phrasebar_click_align", true, {.label = "Click counter to align phrase",
    .help = "Left-click sets the current bar to 1; right-click or Shift+click resets the deck's offset."}};
}  // namespace opt

static volatile bool g_on = true;

namespace {

// ---- rekordbox symbols (zero hooks) --------------------------------------------------------------------------

const char kEngineGet[] = "__ZN4juce15SingletonHolderIN8djengine10DjEngineIFENS_15CriticalSectionELb0EE3getEv";
const Addr A_engineGet{kEngineGet};
#if RBM_MAC_X86
const Addr A_engine{"__ZN8djengine10DjEngineIF15singletonHolderE"};
#elif !defined(_WIN32)
const Addr A_engine{"SingletonHolder<DjEngineIF>", [] { return adrpAdd("__ZN22ChannelLevelDeviceUnit13timerCallbackEi", 0); }};
#endif
const Addr A_isLoaded{"__ZNK8djengine10DjEngineIF8isLoadedENS_15EnPlayerChannelE"};
const Addr A_isPlaying{"__ZNK8djengine10DjEngineIF9isPlayingENS_15EnPlayerChannelE"};
const Addr A_posMs{"__ZNK8djengine10DjEngineIF21getPlayingTimeFloatMsENS_15EnPlayerChannelE"};
const Addr A_getBeatGrid{"__ZNK8djengine10DjEngineIF11getBeatGridENS_15EnPlayerChannelE"};
const Addr A_nearbyBeatMs{"__ZNK6rbxfrm17FormattedBeatGrid19indexOfNearbyBeatMsEdd"};
const Addr A_beatLenMs{"__ZNK6rbxfrm17FormattedBeatGrid15getBeatLengthMsEi"};

const Addr A_mainComponent{"__ZN13MainComponent11getInstanceEv"};
const Addr A_numChildren{"__ZNK4juce9Component21getNumChildComponentsEv"};
const Addr A_child{"__ZNK4juce9Component17getChildComponentEi"};
const Addr A_screenBounds{"__ZNK4juce9Component15getScreenBoundsEv"};
const Addr A_isShowing{"__ZNK4juce9Component9isShowingEv"};

// Matches juce::ReferenceCountedObjectPtr<const IFormattedBeatGrid> ABI.
struct GridRef {
    void* ptr = nullptr;
    GridRef() = default;
    GridRef(const GridRef&) = delete;
    ~GridRef() {
        if (!ptr) return;
        // JUCE ReferenceCountedObject: atomic<int> refCount at +0x08, magic 0x52434f58 ("RCXO") at +0x0c.
        if (*(const uint32_t*)((const char*)ptr + 0x0c) == 0x52434f58u) {
            auto* rc = (std::atomic<int>*)((char*)ptr + 0x08);
            if (rc->fetch_sub(1, std::memory_order_acq_rel) == 1) deleteObject(ptr);
        }
        ptr = nullptr;
    }
};

struct BeatEntry {
    int32_t kind;   // +0x00
    int32_t pad;    // +0x04
    double ms;      // +0x08
};
static_assert(sizeof(BeatEntry) == 16, "FormattedBeatGrid BeatEntry stride");

#ifdef _WIN32
// Verified in FormattedBeatGrid vtable slots 1/2/6/7/26 on Windows MSVC x64:
constexpr size_t kGridBeginOff = 0x18;
constexpr size_t kGridEndOff = 0x20;
constexpr size_t kGridBarOffsetOff = 0x38;
#else
constexpr size_t kGridBeginOff = 0x10;
constexpr size_t kGridEndOff = 0x18;
constexpr size_t kGridBarOffsetOff = 0x30;
#endif

int numChildren(void* c) { return at<int (*)(void*)>(A_numChildren)(c); }
void* child(void* c, int i) { return at<void* (*)(void*, int)>(A_child)(c, i); }
bool showing(void* c) { return at<bool (*)(void*)>(A_isShowing)(c); }
bool isA(void* c, const char* mangled) { return rtti::is(c, mangled); }

phraseui::Rect screenBounds(void* c) {
#ifdef _WIN32
    phraseui::Rect r{};
    at<void* (*)(void*, phraseui::Rect*)>(A_screenBounds)(c, &r);
    return r;
#else
    return at<phraseui::Rect (*)(void*)>(A_screenBounds)(c);
#endif
}

void* findComponent(void* main, const char* mangled) {
    static ComponentPath path;
    return rbm::findComponent(main, path, [mangled](void* c) { return isA(c, mangled); });
}

void* getEngine() {
#ifdef _WIN32
    return at<void* (*)()>(A_engineGet)();
#else
    return at<void* (*)(uintptr_t)>(A_engineGet)(A_engine + g_slide);
#endif
}

// Per-deck alignment state & track-change detection
int g_deckOffset[4] = {0, 0, 0, 0};
int g_lastTotalBeats[4] = {-1, -1, -1, -1};
double g_lastFirstBeatMs[4] = {-1, -1, -1, -1};
int g_lastRawBar[4] = {0, 0, 0, 0};

void alignDeckToBar1(int d) {
    if (d < 0 || d >= 4) return;
    int globalOff = std::clamp(opt::offset.integer(), -31, 31);
    g_deckOffset[d] = -g_lastRawBar[d] - globalOff;
    logf("phrasebar: deck %d aligned to bar 1 (offset=%d)", d + 1, g_deckOffset[d]);
}

void resetDeckAlign(int d) {
    if (d < 0 || d >= 4) return;
    g_deckOffset[d] = 0;
    logf("phrasebar: deck %d alignment reset", d + 1);
}

phraseui::DeckPhrase readDeckPhrase(void* eng, int d) {
    phraseui::DeckPhrase out;
    out.deck = d;
    int N = opt::bars.integer();
    if (N != 4 && N != 8 && N != 16 && N != 32) N = 16;
    out.phraseBars = N;
    if (!eng || !at<bool (*)(void*, int)>(A_isLoaded)(eng, d)) {
        g_lastTotalBeats[d] = -1;
        g_lastFirstBeatMs[d] = -1;
        g_deckOffset[d] = 0;
        return out;
    }

#ifdef _WIN32
    GridRef grid;
    at<void* (*)(void*, void**, int)>(A_getBeatGrid)(eng, &grid.ptr, d);
#else
    GridRef grid = at<GridRef (*)(void*, int)>(A_getBeatGrid)(eng, d);
#endif
    if (!grid.ptr || *(const uint32_t*)((const char*)grid.ptr + 0x0c) != 0x52434f58u) return out;

    const auto* begin = *(const BeatEntry* const*)((const char*)grid.ptr + kGridBeginOff);
    const auto* end = *(const BeatEntry* const*)((const char*)grid.ptr + kGridEndOff);
    if (!begin || end <= begin) return out;
    int totalBeats = (int)(end - begin);
    if (totalBeats < 2) return out;

    // Reset per-deck manual offset whenever a different track loads on this deck.
    if (totalBeats != g_lastTotalBeats[d] || std::fabs(begin[0].ms - g_lastFirstBeatMs[d]) > 0.5) {
        g_lastTotalBeats[d] = totalBeats;
        g_lastFirstBeatMs[d] = begin[0].ms;
        g_deckOffset[d] = 0;
    }

    double posMs = (double)at<float (*)(void*, int)>(A_posMs)(eng, d);
    // ratio = 1.0 -> returns the beat index at or immediately preceding posMs
    int beatIdx = at<int (*)(const void*, double, double)>(A_nearbyBeatMs)(grid.ptr, posMs, 1.0);
    if (beatIdx < 0) beatIdx = 0;
    if (beatIdx >= totalBeats) beatIdx = totalBeats - 1;

    // If playhead is before beat 0, compute negative beat offset cleanly using beat 0's spacing.
    double beatMs = begin[beatIdx].ms;
    double beatLen = at<double (*)(const void*, int)>(A_beatLenMs)(grid.ptr, beatIdx);
    if (!(beatLen > 10.0 && beatLen < 10000.0)) beatLen = 500.0;

    int effBeatIdx = beatIdx;
    double beatFrac = 0.0;
    if (posMs < begin[0].ms) {
        double before = (begin[0].ms - posMs) / beatLen;
        int negBeats = (int)std::ceil(before);
        effBeatIdx = -negBeats;
        beatFrac = std::clamp(1.0 - (before - std::floor(before)), 0.0, 0.999);
        if (before == std::floor(before)) beatFrac = 0.0;
    } else if (beatIdx == totalBeats - 1 && posMs > beatMs + beatLen) {
        double after = (posMs - beatMs) / beatLen;
        int extra = (int)std::floor(after);
        effBeatIdx = beatIdx + extra;
        beatFrac = std::clamp(after - extra, 0.0, 0.999);
    } else {
        beatFrac = std::clamp((posMs - beatMs) / beatLen, 0.0, 0.999);
    }

    int barOffset = *(const int*)((const char*)grid.ptr + kGridBarOffsetOff);
    if (barOffset < 0) barOffset = 0;

    int relBeat = effBeatIdx - barOffset;
    int barIdx = (int)std::floor((double)relBeat / 4.0);
    int beatInBar = ((relBeat % 4) + 4) % 4;  // 0..3
    g_lastRawBar[d] = barIdx;

    int globalOff = std::clamp(opt::offset.integer(), -31, 31);
    int alignedBar = barIdx + globalOff + g_deckOffset[d];
    int barInPhrase = ((alignedBar % N) + N) % N;  // 0..N-1

    int warn = std::clamp(opt::warnBars.integer(), 0, N - 1);
    int barsLeft = N - barInPhrase;  // N on bar 1, 1 on final bar

    out.active = true;
    out.playing = at<bool (*)(void*, int)>(A_isPlaying)(eng, d);
    out.barInPhrase = barInPhrase + 1;
    out.beatInBar = beatInBar + 1;
    out.beatFrac = beatFrac;
    out.progress = std::clamp(((double)barInPhrase + ((double)beatInBar + beatFrac) / 4.0) / (double)N, 0.0, 1.0);
    out.hasOffset = (g_deckOffset[d] != 0);
    if (warn > 0 && barsLeft <= 1) out.warnLevel = 2;
    else if (warn > 0 && barsLeft <= warn) out.warnLevel = 1;
    else out.warnLevel = 0;
    return out;
}

void readDeckRects(phraseui::Rect out[4], int& count) {
    count = 0;
    for (int i = 0; i < 4; i++) out[i] = {};
    void* main = at<void* (*)()>(A_mainComponent)();
    if (!main) return;
    void* panel = findComponent(main, "N6djplay15PlayerComponent12PlayerPanelLE");
    if (!panel || !showing(panel)) return;
    std::vector<phraseui::Rect> info;
    for (int i = 0, n = numChildren(panel); i < n; i++) {
        void* c = child(panel, i);
        if (showing(c) && isA(c, "N6djplay13TrackInfoViewE")) {
            phraseui::Rect r = screenBounds(c);
            if (r.w > 80 && r.h > 20) info.push_back(r);
        }
    }
    if (info.size() != 2 && info.size() != 4) return;
    std::sort(info.begin(), info.end(), [](const phraseui::Rect& a, const phraseui::Rect& b) {
        return abs(a.y - b.y) > 20 ? a.y < b.y : a.x < b.x;
    });
    count = (int)info.size();
    for (int i = 0; i < count; i++) out[i] = info[i];
}

void updateOverlay() {
    if (!g_on) { phraseui::hideAll(); return; }
    void* eng = getEngine();
    if (!eng) { phraseui::hideAll(); return; }

    phraseui::Rect rects[4];
    int deckCount = 0;
    readDeckRects(rects, deckCount);
    if (deckCount == 0) { phraseui::hideAll(); return; }

    std::string szStr = opt::size.text();
    int szMode = szStr == "compact" ? 0 : szStr == "large" ? 2 : 1;

    phraseui::DeckPhrase states[4];
    for (int d = 0; d < deckCount; d++) {
        if (rects[d].w > 0) states[d] = readDeckPhrase(eng, d);
    }
    phraseui::update(states, rects, deckCount, szMode, opt::clickAlign.on());
}

}  // namespace

namespace phraseui {

void onClick(int deck, bool reset) {
    if (reset) resetDeckAlign(deck);
    else alignDeckToBar1(deck);
}

}  // namespace phraseui

static void init() {
    plat::everyOnMain(0.033, [] { updateOverlay(); });
    logf("phrasebar: repeating visual phrase counter ready (%d-bar interval)", opt::bars.integer());
}

static void onDisable() {
    plat::onMain([] { phraseui::hideAll(); });
}

RBM_MOD({.name = "phrasebar", .init = init, .onDisable = onDisable, .enabled = &g_on,
         .title = "Repeating phrase counter",
         .about = "Independent beatgrid-synced 4/8/16/32-bar phrase counter per deck with progress bar, color warning, and click-to-align.",
         .area = "decks", .order = 42, .live = true});
