// skins: customizable UI skins, high-contrast typography, waveform colors, and minimalist performance mode (macOS).
//
// 1. Color theme engine: snapshots rekordbox's 309-entry colorThemeColourId table and remaps ColourThemeLookAndFeel
//    live via juce::LookAndFeel::setColour() + TopLevelWindow::sendLookAndFeelChange(). Ships built-in presets
//    (djay Pro High Contrast, Midnight OLED, Club Amber, Synthwave Neon) and loads community-created JSON skins
//    from <configDir>/skins/<name>.json (supports both high-level palette tokens and exact 0x<colourId> overrides).
// 2. Readability & typography: optionally scales & bolds deck BPM and Key labels inside TrackInfoView (restoring
//    rekordbox's original juce::Font, colour, and bounds cleanly on disable).
// 3. Customizable waveform colors: hooks WaveView::createWaveInfo -> WaveView::fixWaveColor to remap low/mid/high
//    RGB waveform bands per skin (refreshed live via updateVertexWaveColor()).
// 4. Minimalist performance mode & panel visibility: hide unused panels (FX panel, Mixer, Video/Lighting panels)
//    via juce::Component::setVisible(false) and restore them cleanly when switched off.
//
//   config: skins=0 to disable (takes effect live)
//           skins_preset=              empty/default for stock rekordbox, or any <name>.json in <configDir>/skins/
//           skins_big_readouts=1       larger, bold high-contrast BPM and Key readouts on decks
//           skins_wave_colors=1        apply the active skin's custom waveform colors
//           skins_minimal=0            minimalist performance mode (hides FX/Video/Lighting clutter panels)
//           skins_hide_mixer=0         hide the on-screen mixer panel
//           skins_hide_fx=0            hide the Beat FX / CFX panel
#include "../core/rbmod.h"
#import <Cocoa/Cocoa.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>

using namespace rbm;

namespace opt {
const Setting preset{"skins_preset", "", {.label = "UI skin",
    .help = "Loads <name>.json from the skins/ folder live (reloads on save). Edit a built-in JSON or drop a new .json file in the skins folder and it appears here.",
    .list = "skins"}};
const Setting bigReadouts{"skins_big_readouts", true, {.label = "Larger high-contrast BPM & Key readouts",
    .help = "Scales and bolds deck BPM and Key labels when a skin is active."}};
const Setting waveColors{"skins_wave_colors", true, {.label = "Custom waveform colors",
    .help = "Applies the active skin's 3-band waveform palette."}};
const Setting minimal{"skins_minimal", false, {.label = "Minimalist performance mode",
    .help = "Hides non-essential FX, Video, and Lighting panels so decks and waveforms stand out."}};
const Setting hideMixer{"skins_hide_mixer", false, {.label = "Hide on-screen mixer panel"}};
const Setting hideFx{"skins_hide_fx", false, {.label = "Hide effects panel"}};
}  // namespace opt

static volatile bool g_on = true;

namespace {

// ---- rekordbox JUCE & theme symbols --------------------------------------------------------------------------

const Addr A_colorTable{"__ZN10colorThemeL18colorThemeColourIdE"};
const Addr A_defaultLaf{"__ZN4juce11LookAndFeel21getDefaultLookAndFeelEv"};
const Addr A_lafSetColour{"__ZN4juce11LookAndFeel9setColourEiNS_6ColourE"};
const Addr A_numWindows{"__ZN4juce14TopLevelWindow21getNumTopLevelWindowsEv"};
const Addr A_getWindow{"__ZN4juce14TopLevelWindow17getTopLevelWindowEi"};
const Addr A_desktop{"__ZN4juce7Desktop11getInstanceEv"};
const Addr A_desktopComp{"__ZNK4juce7Desktop12getComponentEi"};
const Addr A_sendLafChange{"__ZN4juce9Component21sendLookAndFeelChangeEv"};
const Addr A_repaint{"__ZN4juce9Component7repaintEv"};
const Addr A_settingInstance{"__ZN6djplay9SettingIF11getInstanceEv"};
const Addr A_getThemeMode{"__ZN6djplay9SettingIF24getCurrentColorThemeModeEv"};
const Addr A_updateVertexWave{"__Z21updateVertexWaveColorv", intptr_t(0), ""};
const Addr A_customLabelUpdate{"__ZN11CustomLabel10updateTextEv", intptr_t(0), ""};
const Addr A_listBoxUpdate{"__ZN4juce7ListBox13updateContentEv", intptr_t(0), ""};
const Addr A_updatePlanBtn{"__ZN13MainComponent30updatePlanNameButtonAppearanceEv", intptr_t(0), ""};
const Addr A_getPeer{"__ZNK4juce9Component7getPeerEv", intptr_t(0), ""};
const Addr A_findMetalLayer{"__ZN12MetalHelpers14findMetalLayerEPN4juce13ComponentPeerE", intptr_t(0), ""};
const Addr A_metalAttachTo{"__ZN10MetalLayer8attachToEPN4juce9ComponentE", intptr_t(0), ""};
const Addr A_metalRenderStart{"__ZN10MetalLayer11renderStartEv", intptr_t(0), ""};

const Addr A_mainComponent{"__ZN13MainComponent11getInstanceEv"};
const Addr A_numChildren{"__ZNK4juce9Component21getNumChildComponentsEv"};
const Addr A_child{"__ZNK4juce9Component17getChildComponentEi"};
const Addr A_isShowing{"__ZNK4juce9Component9isShowingEv"};
const Addr A_setVisible{"__ZN4juce9Component10setVisibleEb"};
const Addr A_screenBounds{"__ZNK4juce9Component15getScreenBoundsEv"};
const Addr A_setBounds{"__ZN4juce9Component9setBoundsEiiii"};

// Label typography (optional, same proven symbols as flx4.cpp)
const Addr A_setColour{"__ZN4juce9Component9setColourEiNS_6ColourE", intptr_t(0), ""};
const Addr A_findColour{"__ZNK4juce9Component10findColourEib", intptr_t(0), ""};
const Addr A_labelSetFont{"__ZN4juce5Label7setFontERKNS_4FontE", intptr_t(0), ""};
const Addr A_labelText{"__ZNK4juce5Label7getTextEb", intptr_t(0), ""};
const Offset O_labelFont{0x1b0, "__ZNK4juce5Label7getFontEv", "add x0", 0, X86{0x1e8}, ""};
const Addr A_fontMake{"__ZN4juce4FontC1Efi", intptr_t(0), ""};
const Addr A_fontCopy{"__ZN4juce4FontC1ERKS0_", intptr_t(0), ""};
const Addr A_fontFree{"__ZN4juce4FontD1Ev", intptr_t(0), ""};
const Addr A_fontHeight{"__ZNK4juce4Font9getHeightEv", intptr_t(0), ""};

constexpr int kColorTableCount = 309;  // 0xe7c / 12, verified in colorTheme::updateLookAndFeelColor
constexpr int kLabelTextColour = 0x1000281;

struct RawColorEntry {
    int colourId;
    uint32_t darkArgb;
    uint32_t lightArgb;
};

struct Rgb { float r = 0, g = 0, b = 0; };  // 0..1

struct SkinDef {
    std::string name = "default";
    bool active = false;
    uint32_t bg = 0xFF0A0B0F;
    uint32_t surface = 0xFF141720;
    uint32_t panel = 0xFF1C202B;
    uint32_t border = 0xFF2D3342;
    uint32_t muted = 0xFF9AA3B5;
    uint32_t text = 0xFFFFFFFF;
    uint32_t accent = 0xFF00D4FF;
    uint32_t bpmColor = 0xFFFFFFFF;
    uint32_t keyColor = 0xFF00D4FF;
    float bpmScale = 1.22f;
    float keyScale = 1.18f;
    bool customWave = false;
    Rgb waveLow{0.10f, 0.72f, 1.00f};   // bass
    Rgb waveMid{0.68f, 0.36f, 1.00f};   // mids
    Rgb waveHigh{1.00f, 0.88f, 0.35f};  // highs
    std::unordered_map<int, uint32_t> overrides;
};

// Waveform color state read lock-free on waveform-creation threads.
struct WavePalette {
    std::atomic<bool> active{false};
    std::atomic<float> lr{0.10f}, lg{0.72f}, lb{1.00f};
    std::atomic<float> mr{0.68f}, mg{0.36f}, mb{1.00f};
    std::atomic<float> hr{1.00f}, hg{0.88f}, hb{0.35f};
};
WavePalette g_wave;

// ---- color math helpers --------------------------------------------------------------------------------------

void argbToRgb(uint32_t c, float& r, float& g, float& b, uint8_t& a) {
    a = (uint8_t)((c >> 24) & 0xFF);
    r = ((c >> 16) & 0xFF) / 255.0f;
    g = ((c >> 8) & 0xFF) / 255.0f;
    b = (c & 0xFF) / 255.0f;
}

uint32_t packArgb(uint8_t a, float r, float g, float b) {
    auto ch = [](float v) -> uint32_t { return (uint32_t)std::clamp((int)std::lround(v * 255.0f), 0, 255); };
    return ((uint32_t)a << 24) | (ch(r) << 16) | (ch(g) << 8) | ch(b);
}

void rgbToHsv(float r, float g, float b, float& h, float& s, float& v) {
    float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    v = mx;
    s = mx > 1e-5f ? d / mx : 0.0f;
    if (d < 1e-5f) { h = 0.0f; return; }
    if (mx == r) h = 60.0f * std::fmod((g - b) / d + 6.0f, 6.0f);
    else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
    else h = 60.0f * ((r - g) / d + 4.0f);
}

void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rr = 0, gg = 0, bb = 0;
    if (h < 60)       { rr = c; gg = x; }
    else if (h < 120) { rr = x; gg = c; }
    else if (h < 180) { gg = c; bb = x; }
    else if (h < 240) { gg = x; bb = c; }
    else if (h < 300) { rr = x; bb = c; }
    else              { rr = c; bb = x; }
    r = rr + m; g = gg + m; b = bb + m;
}

uint32_t lerpColor(uint32_t c0, uint32_t c1, float t, uint8_t alpha) {
    t = std::clamp(t, 0.0f, 1.0f);
    uint8_t a0, a1; float r0, g0, b0, r1, g1, b1;
    argbToRgb(c0, r0, g0, b0, a0);
    argbToRgb(c1, r1, g1, b1, a1);
    return packArgb(alpha, r0 + (r1 - r0) * t, g0 + (g1 - g0) * t, b0 + (b1 - b0) * t);
}

uint32_t remapColor(uint32_t stockDark, const SkinDef& skin) {
    uint8_t a; float r, g, b;
    argbToRgb(stockDark, r, g, b, a);
    if (a == 0) return stockDark;  // fully transparent stays transparent
    float h, s, v;
    rgbToHsv(r, g, b, h, s, v);
    float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;

    // Remap rekordbox's blue/cyan accent colours to the skin's accent hue, keeping original value & saturation feel.
    if (s >= 0.35f && h >= 175.0f && h <= 250.0f) {
        uint8_t aa; float ar, ag, ab, ah, as, av;
        argbToRgb(skin.accent, ar, ag, ab, aa);
        rgbToHsv(ar, ag, ab, ah, as, av);
        float nr, ng, nb;
        hsvToRgb(ah, std::clamp(s * (as / 0.85f), 0.2f, 1.0f), std::clamp(v * (av / 0.90f), 0.12f, 1.0f), nr, ng, nb);
        return packArgb(a, nr, ng, nb);
    }
    // Preserve semantic status colours (red warnings, green cues/sync, yellow/orange alerts).
    if (s >= 0.35f) return stockDark;

    // Rekordbox dark mode separates surfaces/borders (lum <= 0.20: #000000..#323232) from foreground
    // text/readouts/icons (lum >= 0.29: #4b4b4b..#ffffff). Keep surfaces distinct and keep dimmed readouts
    // ("00.00", "Not Loaded.", "CUE", empty hot cues, knob tracks) clearly legible above the surface/border.
    if (lum <= 0.06f) {
        return lerpColor(skin.bg, skin.surface, (lum / 0.06f) * 0.55f, a);
    }
    if (lum <= 0.12f) {
        uint32_t midSurf = lerpColor(skin.bg, skin.surface, 0.55f, a);
        return lerpColor(midSurf, skin.panel, (lum - 0.06f) / 0.06f, a);
    }
    if (lum <= 0.22f) {
        return lerpColor(skin.panel, skin.border, (lum - 0.12f) / 0.10f, a);
    }
    if (lum <= 0.58f) {
        uint32_t dimFloor = lerpColor(skin.border, skin.muted, 0.42f, a);
        return lerpColor(dimFloor, skin.muted, (lum - 0.22f) / 0.36f, a);
    }
    return lerpColor(skin.muted, skin.text, (lum - 0.58f) / 0.42f, a);
}

// ---- built-in presets ----------------------------------------------------------------------------------------

SkinDef builtinSkin(const std::string& name) {
    SkinDef s;
    s.name = name;
    if (name == "djay") {
        s.active = true;
        s.bg       = 0xFF07090D;
        s.surface  = 0xFF11151E;
        s.panel    = 0xFF1A202D;
        s.border   = 0xFF2B3447;
        s.muted    = 0xFFA4B0C6;
        s.text     = 0xFFFFFFFF;
        s.accent   = 0xFF00D4FF;
        s.bpmColor = 0xFFFFFFFF;
        s.keyColor = 0xFF00E5FF;
        s.bpmScale = 1.24f;
        s.keyScale = 1.18f;
        s.customWave = true;
        s.waveLow  = {0.06f, 0.78f, 1.00f};  // electric cyan bass
        s.waveMid  = {0.65f, 0.32f, 1.00f};  // violet mids
        s.waveHigh = {1.00f, 0.90f, 0.36f};  // crisp gold highs
    } else if (name == "oled") {
        s.active = true;
        s.bg       = 0xFF000000;
        s.surface  = 0xFF0A0B0F;
        s.panel    = 0xFF13161E;
        s.border   = 0xFF262B38;
        s.muted    = 0xFFA0A8B8;
        s.text     = 0xFFFFFFFF;
        s.accent   = 0xFF2E8BFF;
        s.bpmColor = 0xFFFFFFFF;
        s.keyColor = 0xFF56A8FF;
        s.bpmScale = 1.22f;
        s.keyScale = 1.16f;
        s.customWave = true;
        s.waveLow  = {0.16f, 0.55f, 1.00f};
        s.waveMid  = {0.18f, 0.92f, 0.72f};
        s.waveHigh = {0.95f, 0.97f, 1.00f};
    } else if (name == "club") {
        s.active = true;
        s.bg       = 0xFF0B0805;
        s.surface  = 0xFF16110B;
        s.panel    = 0xFF221A12;
        s.border   = 0xFF3A2D1F;
        s.muted    = 0xFFC2AE96;
        s.text     = 0xFFFFF3E0;
        s.accent   = 0xFFFF9F1C;
        s.bpmColor = 0xFFFFE0B2;
        s.keyColor = 0xFFFFB74D;
        s.bpmScale = 1.20f;
        s.keyScale = 1.15f;
        s.customWave = true;
        s.waveLow  = {1.00f, 0.42f, 0.08f};
        s.waveMid  = {1.00f, 0.74f, 0.16f};
        s.waveHigh = {1.00f, 0.95f, 0.72f};
    } else if (name == "neon") {
        s.active = true;
        s.bg       = 0xFF0A0614;
        s.surface  = 0xFF140D26;
        s.panel    = 0xFF1F1638;
        s.border   = 0xFF392963;
        s.muted    = 0xFFB8A9DC;
        s.text     = 0xFFFFFFFF;
        s.accent   = 0xFFFF2E93;
        s.bpmColor = 0xFFFFFFFF;
        s.keyColor = 0xFF00F5D4;
        s.bpmScale = 1.24f;
        s.keyScale = 1.18f;
        s.customWave = true;
        s.waveLow  = {1.00f, 0.18f, 0.58f};
        s.waveMid  = {0.48f, 0.30f, 1.00f};
        s.waveHigh = {0.00f, 0.96f, 0.84f};
    }
    return s;
}

// ---- minimal JSON loader for community skins (<config>/skins/<name>.json) ------------------------------------

bool parseHexColor(const std::string& s, uint32_t& out) {
    std::string h = s;
    if (!h.empty() && h[0] == '#') h.erase(0, 1);
    else if (h.size() > 2 && h[0] == '0' && (h[1] == 'x' || h[1] == 'X')) h.erase(0, 2);
    if (h.size() != 6 && h.size() != 8) return false;
    char* end = nullptr;
    unsigned long v = strtoul(h.c_str(), &end, 16);
    if (!end || *end != '\0') return false;
    out = h.size() == 6 ? (0xFF000000u | (uint32_t)v) : (uint32_t)v;
    return true;
}

Rgb argbToRgbStruct(uint32_t c) {
    uint8_t a; Rgb r;
    argbToRgb(c, r.r, r.g, r.b, a);
    return r;
}

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (unsigned char)s[i] <= ' ') ++i;
}

bool parseStr(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c == '\\' && i < s.size()) out.push_back(s[i++]);
        else out.push_back(c);
    }
    return false;
}

bool loadCustomSkin(const std::string& filePath, SkinDef& s) {
    std::ifstream in(filePath);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();

    s = builtinSkin("djay");  // start from clean dark defaults so partial JSON skins work nicely
    s.name = "custom:" + filePath;
    s.active = true;
    s.customWave = false;

    size_t i = 0;
    skipWs(text, i);
    if (i >= text.size() || text[i] != '{') return false;
    ++i;
    while (i < text.size()) {
        skipWs(text, i);
        if (i >= text.size() || text[i] == '}') break;
        if (text[i] == ',') { ++i; continue; }
        std::string key;
        if (!parseStr(text, i, key)) break;
        skipWs(text, i);
        if (i >= text.size() || text[i] != ':') break;
        ++i;
        skipWs(text, i);
        if (i >= text.size()) break;

        if ((key == "colours" || key == "colors" || key == "waveform") && text[i] == '{') {
            ++i;
            while (i < text.size()) {
                skipWs(text, i);
                if (i >= text.size() || text[i] == '}') { if (i < text.size()) ++i; break; }
                if (text[i] == ',') { ++i; continue; }
                std::string k2, v2;
                if (!parseStr(text, i, k2)) break;
                skipWs(text, i);
                if (i >= text.size() || text[i] != ':') break;
                ++i;
                if (!parseStr(text, i, v2)) break;
                uint32_t col = 0;
                if (!parseHexColor(v2, col)) continue;
                if (key == "waveform") {
                    s.customWave = true;
                    if (k2 == "low") s.waveLow = argbToRgbStruct(col);
                    else if (k2 == "mid") s.waveMid = argbToRgbStruct(col);
                    else if (k2 == "high") s.waveHigh = argbToRgbStruct(col);
                } else {
                    int cid = (int)strtol(k2.c_str(), nullptr, 0);
                    if (cid != 0) s.overrides[cid] = col;
                }
            }
        } else if (text[i] == '"') {
            std::string val;
            if (!parseStr(text, i, val)) break;
            uint32_t col = 0;
            if (parseHexColor(val, col)) {
                if (key == "bg" || key == "background") s.bg = col;
                else if (key == "surface") s.surface = col;
                else if (key == "panel") s.panel = col;
                else if (key == "border") s.border = col;
                else if (key == "muted") s.muted = col;
                else if (key == "text") s.text = col;
                else if (key == "accent") s.accent = col;
                else if (key == "bpmColor") s.bpmColor = col;
                else if (key == "keyColor") s.keyColor = col;
            }
        } else {
            size_t start = i;
            while (i < text.size() && text[i] != ',' && text[i] != '}') ++i;
            float num = (float)atof(text.substr(start, i - start).c_str());
            if (key == "bpmScale" && num >= 0.8f && num <= 2.0f) s.bpmScale = num;
            else if (key == "keyScale" && num >= 0.8f && num <= 2.0f) s.keyScale = num;
        }
    }
    return true;
}

// ---- LookAndFeel palette application & restore ---------------------------------------------------------------

std::vector<RawColorEntry> g_stockTable;
bool g_themeApplied = false;

void snapshotStockColors() {
    if (!g_stockTable.empty() || !A_colorTable) return;
    const auto* raw = at<const RawColorEntry*>(A_colorTable);
    g_stockTable.assign(raw, raw + kColorTableCount);
}

void collectDesktopWindows(std::vector<void*>& out) {
    auto addUnique = [&](void* w) {
        if (w && std::find(out.begin(), out.end(), w) == out.end()) out.push_back(w);
    };
    if (A_desktop && A_desktopComp) {
        if (void* d = at<void* (*)()>(A_desktop)()) {
            for (int i = 0; i < 64; i++) {
                void* c = at<void* (*)(void*, int)>(A_desktopComp)(d, i);
                if (!c) break;
                addUnique(c);
            }
        }
    }
    int n = at<int (*)()>(A_numWindows)();
    for (int i = 0; i < n; i++) addUnique(at<void* (*)(int)>(A_getWindow)(i));
}

void markViewNeedsDisplay(NSView* v) {
    if (!v) return;
    [v setNeedsDisplay:YES];
    for (NSView* sub in v.subviews) markViewNeedsDisplay(sub);
}

// Forward declarations for component tree helpers defined below.
const char* className(void* c);
bool isA(void* c, const char* mangled);
int numChildren(void* c);
void* child(void* c, int i);
bool showing(void* c);

void repaintShowingTree(void* c, bool refreshWidgets, int depth = 0) {
    if (!c || depth > 48 || !showing(c)) return;
    if (refreshWidgets) {
        const char* cn = className(c);
        if (A_customLabelUpdate && !strcmp(cn, "11CustomLabel")) {
            at<void (*)(void*)>(A_customLabelUpdate)(c);
        } else if (A_listBoxUpdate && (!strcmp(cn, "N4juce7ListBoxE") || !strcmp(cn, "N4juce12TableListBoxE"))) {
            at<void (*)(void*)>(A_listBoxUpdate)(c);
        }
    }
    // Calling Component::repaint() on every showing component (not just the top-level window) invalidates every
    // descendant MetalCachedComponentImage / CachedComponentImage AFTER lookAndFeelChanged() has finished.
    at<void (*)(void*)>(A_repaint)(c);
    for (int i = 0, n = numChildren(c); i < n; i++) {
        repaintShowingTree(child(c, i), refreshWidgets, depth + 1);
    }
}

void repaintAllShowingWindows(bool refreshWidgets) {
    std::vector<void*> wins;
    collectDesktopWindows(wins);
    for (void* w : wins) repaintShowingTree(w, refreshWidgets);
    @autoreleasepool {
        for (NSWindow* win in [NSApp windows]) {
            if (win.visible && win.contentView) markViewNeedsDisplay(win.contentView);
        }
    }
}

void broadcastLookAndFeelChange() {
    // Drop relayout's cached CustomTextButton DrawableImages so buttons re-render with the new palette.
    if (auto* inv = service<void (*)()>("relayout.invalidateButtons")) inv();

    std::vector<void*> wins;
    collectDesktopWindows(wins);
    for (void* w : wins) at<void (*)(void*)>(A_sendLafChange)(w);

    if (A_mainComponent) {
        if (void* main = at<void* (*)()>(A_mainComponent)()) {
            if (A_updatePlanBtn) at<void (*)(void*)>(A_updatePlanBtn)(main);
            // Re-attach MainComponent's MetalLayer so MetalDisplayLink runs finalizeMetal() + initializeMetal()
            // on every MetalRenderer (VirtualDeckComp jog wheel backgrounds & rings, LevelMeter, CpuLoadMeter,
            // WidgetWaveView), rebuilding all pre-rendered GPU textures in the new LookAndFeel palette.
            if (A_getPeer && A_findMetalLayer && A_metalAttachTo && A_metalRenderStart) {
                if (void* peer = at<void* (*)(void*)>(A_getPeer)(main)) {
                    if (void* layer = at<void* (*)(void*)>(A_findMetalLayer)(peer)) {
                        at<void (*)(void*, void*)>(A_metalAttachTo)(layer, main);
                        at<void (*)(void*)>(A_metalRenderStart)(layer);
                    }
                }
            }
        }
    }

    // Repaint every showing component after sendLookAndFeelChange() finishes, plus a short follow-up pass:
    // MetalCachedComponentImage::paintComponent() runs on a background thread and can finish an in-flight frame
    // mid-switch (overwriting validArea = fullBounds) right before our first invalidateAll().
    repaintAllShowingWindows(true);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(100 * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
        repaintAllShowingWindows(false);
    });
}

void applyLookAndFeelSkin(const SkinDef& skin) {
    snapshotStockColors();
    if (g_stockTable.empty() || !A_defaultLaf || !A_lafSetColour) return;
    void* laf = at<void* (*)()>(A_defaultLaf)();
    if (!laf) return;

    int mode = 1;  // dark
    if (A_settingInstance && A_getThemeMode) {
        if (void* setting = at<void* (*)()>(A_settingInstance)()) {
            int m = at<int (*)(void*)>(A_getThemeMode)(setting);
            if (m == 1 || m == 2) mode = m;
        }
    }

    auto setCol = at<void (*)(void*, int, uint32_t)>(A_lafSetColour);
    if (!skin.active) {
        if (!g_themeApplied) return;
        for (const auto& e : g_stockTable) {
            setCol(laf, e.colourId, mode == 2 ? e.lightArgb : e.darkArgb);
        }
        g_themeApplied = false;
        broadcastLookAndFeelChange();
        logf("skins: restored stock rekordbox color theme");
        return;
    }

    // Rekordbox's browse::ListViewer::findTextColour checks `findColour(0x01000600) == Colours::white`
    // as a dark-vs-light mode sentinel; any off-white value (e.g. #FFF3E0 in Club Amber or tinted text
    // in a custom dark skin) flips the browser track list into light mode (pure black text on dark rows).
    float bgR, bgG, bgB; uint8_t bgA;
    argbToRgb(skin.bg, bgR, bgG, bgB, bgA);
    bool darkSkin = (0.2126f * bgR + 0.7152f * bgG + 0.0722f * bgB) < 0.45f;

    for (const auto& e : g_stockTable) {
        uint32_t c;
        if (auto it = skin.overrides.find(e.colourId); it != skin.overrides.end()) c = it->second;
        else if (darkSkin && e.colourId == 0x01000600) c = 0xFFFFFFFFu;
        else c = remapColor(e.darkArgb, skin);
        setCol(laf, e.colourId, c);
    }
    g_themeApplied = true;
    broadcastLookAndFeelChange();
    logf("skins: applied '%s' theme (%zu colour IDs)", skin.name.c_str(), g_stockTable.size());
}

void applyWaveSkin(const SkinDef& skin, bool enableWave) {
    bool want = skin.active && skin.customWave && enableWave;
    bool was = g_wave.active.load(std::memory_order_relaxed);
    bool changed = (want != was) ||
        (want && (g_wave.lr != skin.waveLow.r || g_wave.lg != skin.waveLow.g || g_wave.lb != skin.waveLow.b ||
                  g_wave.mr != skin.waveMid.r || g_wave.mg != skin.waveMid.g || g_wave.mb != skin.waveMid.b ||
                  g_wave.hr != skin.waveHigh.r || g_wave.hg != skin.waveHigh.g || g_wave.hb != skin.waveHigh.b));
    g_wave.lr.store(skin.waveLow.r, std::memory_order_relaxed);
    g_wave.lg.store(skin.waveLow.g, std::memory_order_relaxed);
    g_wave.lb.store(skin.waveLow.b, std::memory_order_relaxed);
    g_wave.mr.store(skin.waveMid.r, std::memory_order_relaxed);
    g_wave.mg.store(skin.waveMid.g, std::memory_order_relaxed);
    g_wave.mb.store(skin.waveMid.b, std::memory_order_relaxed);
    g_wave.hr.store(skin.waveHigh.r, std::memory_order_relaxed);
    g_wave.hg.store(skin.waveHigh.g, std::memory_order_relaxed);
    g_wave.hb.store(skin.waveHigh.b, std::memory_order_relaxed);
    g_wave.active.store(want, std::memory_order_release);
    if (changed && A_updateVertexWave) {
        at<void (*)()>(A_updateVertexWave)();
    }
}

// ---- Deck BPM & Key typography styling (safe juce::Label styling + exact restore) ----------------------------

struct JRect { int x = 0, y = 0, w = 0, h = 0; };
struct FontBuf { alignas(16) unsigned char b[128]; };
struct LabelOrig { uint32_t colour; float height; FontBuf font; };
std::map<void*, LabelOrig> g_styledLabels;

const char* className(void* c) { return *(const char**)((char*)(*(void***)c)[-1] + 8); }
bool isA(void* c, const char* mangled) { return strstr(className(c), mangled) != nullptr; }
int numChildren(void* c) { return at<int (*)(void*)>(A_numChildren)(c); }
void* child(void* c, int i) { return at<void* (*)(void*, int)>(A_child)(c, i); }
bool showing(void* c) { return at<bool (*)(void*)>(A_isShowing)(c); }

bool canStyleLabels() {
    return O_labelFont.ok && A_setColour && A_findColour && A_labelSetFont && A_labelText &&
           A_fontMake && A_fontCopy && A_fontFree && A_fontHeight;
}

bool looksLikeBpm(const std::string& s) {
    if (s.size() < 4 || s.size() > 7) return false;
    bool dot = false; int digits = 0;
    for (char c : s) {
        if (c == '.') { if (dot) return false; dot = true; }
        else if (std::isdigit((unsigned char)c)) ++digits;
        else return false;
    }
    if (!dot || digits < 3) return false;
    double v = atof(s.c_str());
    return v >= 40.0 && v <= 260.0;
}

bool looksLikeKey(const std::string& s) {
    if (s.size() < 2 || s.size() > 3) return false;
    // Camelot (1A..12B)
    if (std::isdigit((unsigned char)s[0])) {
        char last = s.back();
        if (last != 'A' && last != 'B') return false;
        int n = atoi(s.c_str());
        return n >= 1 && n <= 12;
    }
    // Musical key (e.g. Am, F#m, Bb, C#)
    if (s[0] >= 'A' && s[0] <= 'G') {
        if (s.size() == 2) return s[1] == 'm' || s[1] == '#' || s[1] == 'b';
        return (s[1] == '#' || s[1] == 'b') && s[2] == 'm';
    }
    return false;
}

void restoreAllLabels() {
    if (g_styledLabels.empty() || !canStyleLabels()) return;
    for (auto& [l, orig] : g_styledLabels) {
        at<void (*)(void*, int, uint32_t)>(A_setColour)(l, kLabelTextColour, orig.colour);
        at<void (*)(void*, const void*)>(A_labelSetFont)(l, &orig.font);
        at<void (*)(void*)>(A_fontFree)(&orig.font);
    }
    g_styledLabels.clear();
}

void collectLabelsIn(void* c, std::vector<void*>& out, int depth = 0) {
    if (!showing(c)) return;
    if (isA(c, "N4juce5LabelE")) { out.push_back(c); return; }
    if (depth < 4) {
        for (int i = 0, n = numChildren(c); i < n; i++) collectLabelsIn(child(c, i), out, depth + 1);
    }
}

void styleDeckReadouts(const SkinDef& skin, bool enable) {
    if (!canStyleLabels()) return;
    if (!skin.active || !enable) { restoreAllLabels(); return; }
    void* main = at<void* (*)()>(A_mainComponent)();
    if (!main) return;
    static ComponentPath panelPath;
    void* panel = rbm::findComponent(main, panelPath, [](void* c) { return isA(c, "N6djplay15PlayerComponent12PlayerPanelLE"); });
    if (!panel || !showing(panel)) return;

    std::vector<void*> labels;
    for (int i = 0, n = numChildren(panel); i < n; i++) {
        void* c = child(panel, i);
        if (showing(c) && isA(c, "N6djplay13TrackInfoViewE")) collectLabelsIn(c, labels);
    }

    for (void* l : labels) {
        std::string txt = memberString(A_labelText, l, false);
        bool bpm = looksLikeBpm(txt), key = !bpm && looksLikeKey(txt);
        if (!bpm && !key) continue;

        auto it = g_styledLabels.find(l);
        if (it == g_styledLabels.end()) {
            LabelOrig orig;
            orig.colour = at<uint32_t (*)(void*, int, bool)>(A_findColour)(l, kLabelTextColour, false);
            orig.height = at<float (*)(const void*)>(A_fontHeight)((char*)l + O_labelFont);
            at<void (*)(void*, const void*)>(A_fontCopy)(&orig.font, (char*)l + O_labelFont);
            it = g_styledLabels.emplace(l, orig).first;
        }
        uint32_t wantCol = bpm ? skin.bpmColor : skin.keyColor;
        float wantH = std::round(it->second.height * (bpm ? skin.bpmScale : skin.keyScale));
        if (at<uint32_t (*)(void*, int, bool)>(A_findColour)(l, kLabelTextColour, false) != wantCol)
            at<void (*)(void*, int, uint32_t)>(A_setColour)(l, kLabelTextColour, wantCol);
        if (std::fabs(at<float (*)(const void*)>(A_fontHeight)((char*)l + O_labelFont) - wantH) > 0.2f) {
            FontBuf f;
            at<void (*)(void*, float, int)>(A_fontMake)(&f, wantH, 1);  // bold
            at<void (*)(void*, const void*)>(A_labelSetFont)(l, &f);
            at<void (*)(void*)>(A_fontFree)(&f);
        }
    }
}

// ---- Minimalist performance mode & hideable panels -----------------------------------------------------------

std::vector<void*> g_hiddenPanels;

void restoreHiddenPanels() {
    for (void* c : g_hiddenPanels) at<void (*)(void*, bool)>(A_setVisible)(c, true);
    g_hiddenPanels.clear();
}

void walkAndHide(void* c, bool hideMixer, bool hideFx, bool minimal, int depth = 0) {
    if (!c) return;
    bool shouldHide = false;
    if (hideMixer && isA(c, "17MixerControlPanel")) shouldHide = true;
    else if ((hideFx || minimal) && (isA(c, "N9effectGui14RbxEffectPanelE") || isA(c, "N9effectGui8CFXPanelE"))) shouldHide = true;
    else if (minimal && (isA(c, "10VideoPanel") || isA(c, "N6djplay13LightingPanelE"))) shouldHide = true;

    if (shouldHide) {
        if (showing(c)) {
            at<void (*)(void*, bool)>(A_setVisible)(c, false);
            g_hiddenPanels.push_back(c);
        }
        return;
    }
    if (depth < 5) {
        for (int i = 0, n = numChildren(c); i < n; i++) walkAndHide(child(c, i), hideMixer, hideFx, minimal, depth + 1);
    }
}

void syncHiddenPanels(bool hideMixer, bool hideFx, bool minimal) {
    static bool lastM = false, lastF = false, lastMin = false;
    if (hideMixer != lastM || hideFx != lastF || minimal != lastMin) {
        restoreHiddenPanels();
        lastM = hideMixer; lastF = hideFx; lastMin = minimal;
    }
    if (!hideMixer && !hideFx && !minimal) return;
    if (void* main = at<void* (*)()>(A_mainComponent)()) {
        walkAndHide(main, hideMixer, hideFx, minimal);
    }
}

// ---- Skins directory, built-in JSON seeding, dynamic dropdown list & colour-ID export ------------------------

std::string skinsDir() { return plat::configDir() + "/skins"; }

std::string rgbHex(uint32_t argb) {
    char buf[16];
    snprintf(buf, sizeof buf, "#%06X", argb & 0xFFFFFFu);
    return buf;
}

std::string rgbFloatHex(Rgb c) {
    return rgbHex(packArgb(0xFF, c.r, c.g, c.b));
}

void writeSkinJson(const std::string& filePath, const char* displayName, const SkinDef& s) {
    std::ofstream f(filePath);
    if (!f) return;
    char scales[96];
    snprintf(scales, sizeof scales, "  \"bpmScale\": %.2f,\n  \"keyScale\": %.2f,\n", s.bpmScale, s.keyScale);
    f << "{\n"
      << "  \"name\": \"" << displayName << "\",\n"
      << "  \"bg\": \"" << rgbHex(s.bg) << "\",\n"
      << "  \"surface\": \"" << rgbHex(s.surface) << "\",\n"
      << "  \"panel\": \"" << rgbHex(s.panel) << "\",\n"
      << "  \"border\": \"" << rgbHex(s.border) << "\",\n"
      << "  \"muted\": \"" << rgbHex(s.muted) << "\",\n"
      << "  \"text\": \"" << rgbHex(s.text) << "\",\n"
      << "  \"accent\": \"" << rgbHex(s.accent) << "\",\n"
      << "  \"bpmColor\": \"" << rgbHex(s.bpmColor) << "\",\n"
      << "  \"keyColor\": \"" << rgbHex(s.keyColor) << "\",\n"
      << scales
      << "  \"waveform\": {\n"
      << "    \"low\": \"" << rgbFloatHex(s.waveLow) << "\",\n"
      << "    \"mid\": \"" << rgbFloatHex(s.waveMid) << "\",\n"
      << "    \"high\": \"" << rgbFloatHex(s.waveHigh) << "\"\n"
      << "  },\n"
      << "  \"colours\": {}\n"
      << "}\n";
}

void ensureBuiltinSkins() {
    std::string dir = skinsDir();
    std::error_code ec;
    std::filesystem::create_directories(plat::fsPath(dir), ec);
    struct Builtin { const char* id; const char* title; };
    static const Builtin kBuiltins[] = {
        {"djay", "High Contrast (djay-inspired)"},
        {"oled", "Midnight OLED"},
        {"club", "Club Amber"},
        {"neon", "Neon Synthwave"},
    };
    for (const auto& b : kBuiltins) {
        std::string p = dir + "/" + b.id + ".json";
        if (!std::filesystem::exists(plat::fsPath(p), ec)) {
            writeSkinJson(p, b.title, builtinSkin(b.id));
        }
    }
}

void fillSkinList(std::vector<std::string>& out) {
    ensureBuiltinSkins();
    std::error_code ec;
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(plat::fsPath(skinsDir()), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        auto p = entry.path();
        if (p.extension() != ".json") continue;
        std::string stem = p.stem().string();
        if (stem.empty() || stem[0] == '.' || stem == "all-colour-ids") continue;
        names.push_back(stem);
    }
    std::sort(names.begin(), names.end());
    for (auto& n : names) out.push_back(std::move(n));
}

void exportAllColourIds() {
    snapshotStockColors();
    ensureBuiltinSkins();
    std::string outPath = skinsDir() + "/all-colour-ids.json";
    if (!g_stockTable.empty()) {
        std::ofstream f(outPath);
        f << "{\n  \"colours\": {\n";
        for (size_t i = 0; i < g_stockTable.size(); i++) {
            char line[96];
            snprintf(line, sizeof line, "    \"0x%08x\": \"#%08x\"%s\n",
                     g_stockTable[i].colourId, g_stockTable[i].darkArgb,
                     i + 1 < g_stockTable.size() ? "," : "");
            f << line;
        }
        f << "  }\n}\n";
    }
    logf("skins: exported all %zu colour IDs to %s", g_stockTable.size(), outPath.c_str());
    plat::revealPath(outPath);
}

// ---- live state tracking -------------------------------------------------------------------------------------

SkinDef g_currentSkin;
std::string g_lastKey;

}  // namespace

// Hook on WaveView::createWaveInfo -> WaveView::fixWaveColor: remaps RGB waveform output triplets (0..255).
extern "C" void rbm_hook_wave_fix_color(void* view, long idx, float* a, float* b, float* c, float* d, float* e) {
    RBM_ORIG(wave_fix_color, void (*)(void*, long, float*, float*, float*, float*, float*))(view, idx, a, b, c, d, e);
    if (!g_on || !g_wave.active.load(std::memory_order_acquire)) return;
    float lr = g_wave.lr.load(std::memory_order_relaxed), lg = g_wave.lg.load(std::memory_order_relaxed), lb = g_wave.lb.load(std::memory_order_relaxed);
    float mr = g_wave.mr.load(std::memory_order_relaxed), mg = g_wave.mg.load(std::memory_order_relaxed), mb = g_wave.mb.load(std::memory_order_relaxed);
    float hr = g_wave.hr.load(std::memory_order_relaxed), hg = g_wave.hg.load(std::memory_order_relaxed), hb = g_wave.hb.load(std::memory_order_relaxed);
    auto remapTriplet = [&](float* p) {
        if (!p) return;
        // Rekordbox RGB waveform encodes bass -> R, mids -> G, highs -> B (in 0..255).
        float bass = std::clamp(p[0], 0.0f, 255.0f);
        float mid  = std::clamp(p[1], 0.0f, 255.0f);
        float high = std::clamp(p[2], 0.0f, 255.0f);
        p[0] = std::min(255.0f, bass * lr + mid * mr + high * hr);
        p[1] = std::min(255.0f, bass * lg + mid * mg + high * hg);
        p[2] = std::min(255.0f, bass * lb + mid * mb + high * hb);
    };
    remapTriplet(a);
    remapTriplet(b);
    remapTriplet(c);
}

static void init() {
    ensureBuiltinSkins();
    settings::list("skins", fillSkinList);
    settings::action("skins", "skins_open_folder", "Open skins folder",
                     "Opens the skins/ folder in Finder so you can inspect the built-in JSON skins, edit them live, or add your own.",
                     [] { ensureBuiltinSkins(); plat::openPath(skinsDir()); });
    settings::action("skins", "skins_export_ids", "Export all 309 colour IDs",
                     "Writes all-colour-ids.json into the skins/ folder with every rekordbox JUCE colour ID for fine-grained skinning.",
                     exportAllColourIds);
}

static void tick() {
    std::string cmd = devCommand("skins");
    if (cmd == "export") exportAllColourIds();

    if (!g_on) {
        if (g_themeApplied) applyLookAndFeelSkin(SkinDef{});
        applyWaveSkin(SkinDef{}, false);
        restoreAllLabels();
        restoreHiddenPanels();
        g_lastKey.clear();
        return;
    }

    std::string skinName = opt::preset.text();
    if (skinName == "default") skinName.clear();
    std::string skinPath = skinName.empty() ? "" : (skinsDir() + "/" + skinName + ".json");
    time_t mtime = 0;
    if (!skinPath.empty()) {
        struct stat st{};
        if (stat(skinPath.c_str(), &st) == 0) mtime = st.st_mtime;
    }

    std::string key = skinName + "|" + std::to_string(mtime);
    if (key != g_lastKey) {
        g_lastKey = key;
        if (skinName.empty()) {
            g_currentSkin = SkinDef{};
        } else if (loadCustomSkin(skinPath, g_currentSkin)) {
            g_currentSkin.name = skinName;
        } else {
            SkinDef fallback = builtinSkin(skinName);
            if (fallback.active) {
                g_currentSkin = fallback;
            } else {
                logf("skins: skin '%s' not found at %s", skinName.c_str(), skinPath.c_str());
                g_currentSkin = SkinDef{};
            }
        }
        applyLookAndFeelSkin(g_currentSkin);
    }

    applyWaveSkin(g_currentSkin, opt::waveColors.on());
    styleDeckReadouts(g_currentSkin, opt::bigReadouts.on());
    syncHiddenPanels(opt::hideMixer.on(), opt::hideFx.on(), opt::minimal.on());
}

static void onDisable() {
    plat::onMain([] {
        if (g_themeApplied) applyLookAndFeelSkin(SkinDef{});
        applyWaveSkin(SkinDef{}, false);
        restoreAllLabels();
        restoreHiddenPanels();
        g_lastKey.clear();
    });
}

RBM_MOD({.name = "skins", .init = init, .tick = tick, .onDisable = onDisable, .enabled = &g_on,
         .title = "UI skins & performance mode",
         .about = "Customizable high-contrast UI skins loaded from JSON files in the skins/ folder, custom waveform colors, larger BPM/Key readouts, and minimalist mode.",
         .area = "about", .order = 28, .live = true});
