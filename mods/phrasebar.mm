// phrasebar: djay Pro-inspired repeating visual phrase counter for each deck (macOS).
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
#import <AppKit/AppKit.h>
#include "../core/rbmod.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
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
#else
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

struct JRect { int x = 0, y = 0, w = 0, h = 0; };

// Matches juce::ReferenceCountedObjectPtr<const IFormattedBeatGrid> ABI (non-trivial dtor -> sret in x8/rdi).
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

struct DeckPhrase {
    bool active = false;
    bool playing = false;
    int deck = 0;
    int barInPhrase = 1;    // 1..N
    int phraseBars = 16;    // 4, 8, 16, 32
    int beatInBar = 1;      // 1..4
    double beatFrac = 0.0;  // 0..1 within current beat
    double progress = 0.0;  // 0..1 across full phrase
    int warnLevel = 0;      // 0 normal, 1 amber, 2 urgent red (final bar)
    int rawBarIndex = 0;    // un-offset absolute bar index (for click-to-align)
    bool hasOffset = false; // non-zero per-deck alignment offset
};

const char* className(void* c) { return *(const char**)((char*)(*(void***)c)[-1] + 8); }
bool isA(void* c, const char* mangled) { return strstr(className(c), mangled) != nullptr; }
int numChildren(void* c) { return at<int (*)(void*)>(A_numChildren)(c); }
void* child(void* c, int i) { return at<void* (*)(void*, int)>(A_child)(c, i); }
bool showing(void* c) { return at<bool (*)(void*)>(A_isShowing)(c); }
JRect screenBounds(void* c) { return at<JRect (*)(void*)>(A_screenBounds)(c); }

void* findComponent(void* main, const char* mangled) {
    static ComponentPath path;
    return rbm::findComponent(main, path, [mangled](void* c) { return isA(c, mangled); });
}

NSWindow* mainWindow() {
    NSWindow* best = nil;
    for (NSWindow* w in NSApp.windows) {
        if (!w.visible || ![w.title isEqualToString:@"rekordbox"]) continue;
        if (!best || w.frame.size.width * w.frame.size.height > best.frame.size.width * best.frame.size.height) best = w;
    }
    return best;
}

NSRect onWindowRect(NSView* host, JRect r) {
    double top = NSMaxY(NSScreen.screens[0].frame);
    NSRect s = NSMakeRect(r.x, top - r.y - r.h, r.w, r.h);
    return [host convertRect:[host.window convertRectFromScreen:s] fromView:nil];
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

DeckPhrase readDeckPhrase(void* eng, int d) {
    DeckPhrase out;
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

    GridRef grid = at<GridRef (*)(void*, int)>(A_getBeatGrid)(eng, d);
    if (!grid.ptr || *(const uint32_t*)((const char*)grid.ptr + 0x0c) != 0x52434f58u) return out;

    const auto* begin = *(const BeatEntry* const*)((const char*)grid.ptr + 0x10);
    const auto* end = *(const BeatEntry* const*)((const char*)grid.ptr + 0x18);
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

    int barOffset = *(const int*)((const char*)grid.ptr + 0x30);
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

void readDeckRects(JRect out[4], int& count) {
    count = 0;
    for (int i = 0; i < 4; i++) out[i] = {};
    void* main = at<void* (*)()>(A_mainComponent)();
    if (!main) return;
    void* panel = findComponent(main, "N6djplay15PlayerComponent12PlayerPanelLE");
    if (!panel || !showing(panel)) return;
    std::vector<JRect> info;
    for (int i = 0, n = numChildren(panel); i < n; i++) {
        void* c = child(panel, i);
        if (showing(c) && isA(c, "N6djplay13TrackInfoViewE")) {
            JRect r = screenBounds(c);
            if (r.w > 80 && r.h > 20) info.push_back(r);
        }
    }
    if (info.size() != 2 && info.size() != 4) return;
    std::sort(info.begin(), info.end(), [](const JRect& a, const JRect& b) {
        return abs(a.y - b.y) > 20 ? a.y < b.y : a.x < b.x;
    });
    count = (int)info.size();
    for (int i = 0; i < count; i++) out[i] = info[i];
}

}  // namespace

// ---- Native AppKit visual phrase badge -----------------------------------------------------------------------

@interface RBMPhraseBadge : NSView
@property DeckPhrase state;
@property int sizeMode;  // 0 compact, 1 normal, 2 large
@end

@implementation RBMPhraseBadge
- (BOOL)isFlipped { return YES; }

- (NSView*)hitTest:(NSPoint)p {
    if (!opt::clickAlign.on()) return nil;
    return NSPointInRect(p, self.frame) ? self : nil;
}

- (void)mouseDown:(NSEvent*)event {
    if (!opt::clickAlign.on()) return;
    if (event.modifierFlags & NSEventModifierFlagShift) resetDeckAlign(self.state.deck);
    else alignDeckToBar1(self.state.deck);
}

- (void)rightMouseDown:(NSEvent*)event {
    (void)event;
    if (!opt::clickAlign.on()) return;
    resetDeckAlign(self.state.deck);
}

- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    const DeckPhrase s = self.state;
    if (!s.active) return;
    NSRect b = self.bounds;
    double r = 7.0;

    // Color palette: crisp cyan-blue normal, warm amber warning, pulsing coral-red final bar
    double pulse = (s.warnLevel == 2 && s.playing) ? (1.0 - 0.35 * s.beatFrac) : 1.0;
    NSColor* accent = s.warnLevel == 2
        ? [NSColor colorWithSRGBRed:1.0 green:0.26 blue:0.26 alpha:pulse]
        : s.warnLevel == 1
        ? [NSColor colorWithSRGBRed:1.0 green:0.68 blue:0.12 alpha:1.0]
        : [NSColor colorWithSRGBRed:0.18 green:0.62 blue:1.0 alpha:1.0];

    NSColor* bg = s.warnLevel == 2
        ? [NSColor colorWithSRGBRed:0.18 green:0.05 blue:0.06 alpha:0.92]
        : s.warnLevel == 1
        ? [NSColor colorWithSRGBRed:0.16 green:0.11 blue:0.04 alpha:0.92]
        : [NSColor colorWithSRGBRed:0.06 green:0.08 blue:0.11 alpha:0.90];

    [[NSBezierPath bezierPathWithRoundedRect:b xRadius:r yRadius:r] setClip];
    [bg setFill];
    NSRectFill(b);

    // Subtle phrase-progress background wash along the bottom bar
    double barH = self.sizeMode == 0 ? 4.0 : 5.0;
    NSRect track = NSMakeRect(6, b.size.height - barH - 4, b.size.width - 12, barH);
    [[NSColor colorWithWhite:1.0 alpha:0.12] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:track xRadius:barH / 2 yRadius:barH / 2] fill];

    NSRect fill = NSMakeRect(track.origin.x, track.origin.y, std::max(barH, track.size.width * s.progress), barH);
    [accent setFill];
    [[NSBezierPath bezierPathWithRoundedRect:fill xRadius:barH / 2 yRadius:barH / 2] fill];

    // Border
    [accent colorWithAlphaComponent:s.warnLevel > 0 ? 0.90 : 0.45];
    [[accent colorWithAlphaComponent:s.warnLevel > 0 ? 0.90 : 0.45] setStroke];
    NSBezierPath* border = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(b, 0.75, 0.75) xRadius:r - 0.5 yRadius:r - 0.5];
    border.lineWidth = s.warnLevel == 2 ? 1.8 : 1.2;
    [border stroke];

    // Main counter text: e.g. "13/16"
    double mainPt = self.sizeMode == 0 ? 14.0 : self.sizeMode == 2 ? 22.0 : 18.0;
    double subPt = self.sizeMode == 0 ? 10.0 : self.sizeMode == 2 ? 13.0 : 11.5;
    NSFont* mainFont = [NSFont monospacedDigitSystemFontOfSize:mainPt weight:NSFontWeightBold];
    NSFont* subFont = [NSFont monospacedDigitSystemFontOfSize:subPt weight:NSFontWeightSemibold];

    NSString* barStr = [NSString stringWithFormat:@"%d", s.barInPhrase];
    NSString* totStr = [NSString stringWithFormat:@"/%d", s.phraseBars];

    NSMutableAttributedString* label = [NSMutableAttributedString new];
    [label appendAttributedString:[[NSAttributedString alloc] initWithString:barStr
        attributes:@{NSFontAttributeName: mainFont,
                     NSForegroundColorAttributeName: s.warnLevel > 0 ? accent : NSColor.whiteColor}]];
    [label appendAttributedString:[[NSAttributedString alloc] initWithString:totStr
        attributes:@{NSFontAttributeName: subFont,
                     NSForegroundColorAttributeName: [NSColor colorWithWhite:0.65 alpha:1.0]}]];
    if (s.hasOffset) {
        [label appendAttributedString:[[NSAttributedString alloc] initWithString:@"•"
            attributes:@{NSFontAttributeName: subFont, NSForegroundColorAttributeName: accent}]];
    }
    NSSize lsz = label.size;
    double topPad = (b.size.height - barH - 6 - lsz.height) * 0.5;
    [label drawAtPoint:NSMakePoint(8, std::max(2.0, topPad))];

    // 4-beat indicator dots on the right side
    double dotD = self.sizeMode == 0 ? 5.0 : self.sizeMode == 2 ? 7.5 : 6.0;
    double dotGap = self.sizeMode == 0 ? 3.5 : 4.5;
    double dotsW = 4 * dotD + 3 * dotGap;
    double dotsX = b.size.width - dotsW - 8;
    double dotsY = (b.size.height - barH - 6 - dotD) * 0.5 + 1;
    for (int i = 0; i < 4; i++) {
        NSRect dr = NSMakeRect(dotsX + i * (dotD + dotGap), dotsY, dotD, dotD);
        bool lit = (i + 1) == s.beatInBar;
        bool past = (i + 1) < s.beatInBar;
        NSColor* c = lit ? accent : past ? [accent colorWithAlphaComponent:0.35] : [NSColor colorWithWhite:1.0 alpha:0.16];
        [c setFill];
        [[NSBezierPath bezierPathWithOvalInRect:dr] fill];
    }
}
@end

static RBMPhraseBadge* g_badge[4];

static void hideAll() {
    for (int d = 0; d < 4; d++) {
        if (g_badge[d]) g_badge[d].hidden = YES;
    }
}

static void updateOverlay() {
    if (!g_on) { hideAll(); return; }
    NSView* host = mainWindow().contentView;
    if (!host) { hideAll(); return; }

    void* eng = at<void* (*)(uintptr_t)>(A_engineGet)(A_engine + g_slide);
    if (!eng) { hideAll(); return; }

    JRect rects[4];
    int deckCount = 0;
    readDeckRects(rects, deckCount);
    if (deckCount == 0) { hideAll(); return; }

    std::string szStr = opt::size.text();
    int szMode = szStr == "compact" ? 0 : szStr == "large" ? 2 : 1;
    double w = szMode == 0 ? 94 : szMode == 2 ? 142 : 116;
    double h = szMode == 0 ? 30 : szMode == 2 ? 44 : 36;

    for (int d = 0; d < 4; d++) {
        if (d >= deckCount || rects[d].w <= 0) {
            if (g_badge[d]) g_badge[d].hidden = YES;
            continue;
        }
        DeckPhrase st = readDeckPhrase(eng, d);
        if (!st.active) {
            if (g_badge[d]) g_badge[d].hidden = YES;
            continue;
        }
        RBMPhraseBadge* v = g_badge[d];
        if (!v) {
            v = g_badge[d] = [[RBMPhraseBadge alloc] initWithFrame:NSZeroRect];
            [host addSubview:v positioned:NSWindowAbove relativeTo:nil];
        } else if (v.superview != host) {
            [v removeFromSuperview];
            [host addSubview:v positioned:NSWindowAbove relativeTo:nil];
        }
        NSRect dr = onWindowRect(host, rects[d]);
        // Anchor near the bottom-right corner of the deck's TrackInfoView (right above/beside the overview waveform).
        double x = NSMaxX(dr) - w - 8;
        double y = host.isFlipped ? (NSMaxY(dr) - h - 4) : (NSMinY(dr) + 4);
        NSRect frame = NSMakeRect(std::round(x), std::round(y), w, h);
        if (!NSEqualRects(v.frame, frame)) v.frame = frame;
        v.sizeMode = szMode;
        v.state = st;
        v.hidden = NO;
        v.needsDisplay = YES;
    }
}

static void init() {
    plat::everyOnMain(0.033, [] { updateOverlay(); });
    logf("phrasebar: repeating visual phrase counter ready (%d-bar interval)", opt::bars.integer());
}

static void onDisable() {
    plat::onMain([] { hideAll(); });
}

RBM_MOD({.name = "phrasebar", .init = init, .onDisable = onDisable, .enabled = &g_on,
         .title = "Repeating phrase counter",
         .about = "Independent beatgrid-synced 4/8/16/32-bar phrase counter per deck with progress bar, color warning, and click-to-align.",
         .area = "decks", .order = 42, .live = true});
