// flx4's toasts, mixer marks and tempo gauges on Windows (see flx4_overlay.h), drawn as on the mac (flx4_overlay_mac.mm).
//
// Each is a layered popup window owned by rekordbox's main window: above it (and hidden with it when minimised),
// click-through (WS_EX_TRANSPARENT), never activated, drawn with GDI+ into a premultiplied DIB (per-pixel alpha).
// The rectangles flx4.cpp gives are juce screen coordinates: logical pixels, the window's DPI scale times smaller.
#include "flx4_overlay.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "rbmod.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

// The text's font family: Segoe UI, else the first of Arial, Tahoma that is installed, else GDI+'s generic sans
// serif. GDI+ draws no text at all with a family that isn't installed, and some Windows have no Segoe UI (Wine
// without a font substitute for it, stripped-down installs). Arial before Tahoma: Tahoma has no "→" (the move's
// toasts), and Wine then draws the rest of the line in another font. Made once, on the main thread's first drawing
// (after GdiplusStartup), and kept: nothing is deleted after GDI+'s shutdown that way.
const Gdiplus::FontFamily* uiFont() {
    static const Gdiplus::FontFamily* f = [] {
        for (const wchar_t* name : {L"Segoe UI", L"Arial", L"Tahoma"}) {
            auto* family = new Gdiplus::FontFamily(name);
            if (family->GetLastStatus() == Gdiplus::Ok && family->IsAvailable()) {
                if (wcscmp(name, L"Segoe UI")) rbm::logf("flx4: no Segoe UI font here: the overlays' text is drawn in %ls", name);
                return (const Gdiplus::FontFamily*)family;
            }
            delete family;
        }
        rbm::logf("flx4: no Segoe UI, Arial or Tahoma font here: the overlays' text is drawn in the generic sans serif");
        return Gdiplus::FontFamily::GenericSansSerif();
    }();
    return f;
}

// rekordbox's main window: its largest visible top-level window titled "rekordbox" (as badge_view_win.cpp).
HWND mainWindow() {
    struct Find { HWND best; LONG area; } f{nullptr, 0};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            DWORD pid;
            GetWindowThreadProcessId(h, &pid);
            if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
            wchar_t t[32];
            GetWindowTextW(h, t, 32);
            if (wcscmp(t, L"rekordbox")) return TRUE;
            RECT r;
            GetWindowRect(h, &r);
            Find* f = (Find*)lp;
            LONG a = (r.right - r.left) * (r.bottom - r.top);
            if (a > f->area) f->best = h, f->area = a;
            return TRUE;
        },
        (LPARAM)&f);
    return f.best;
}

// The overlays can't be shown now: rekordbox's window is minimised, or (under Wine) another window has the user's
// attention. On Windows a layered window owned by the main window sits right above it, under whatever else is in
// front. Under Wine it is an unmanaged X11 window, which stays above every other window on the screen: over
// rekordbox's own dialogs, the tool windows and other programs. There the overlays are only shown while the main
// window is the foreground one.
bool hiddenNow(HWND host) {
    if (IsIconic(host)) return true;
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return wine && GetForegroundWindow() != host;
}

double scaleOf(HWND h) {
    UINT dpi = GetDpiForWindow(h);
    return dpi ? dpi / 96.0 : 1.0;
}

std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

LRESULT CALLBACK overlayProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, wp, lp);
}

// A layered window and the picture it shows.
struct Layer {
    HWND wnd = nullptr, owner = nullptr;
    HDC dc = nullptr;
    HBITMAP bmp = nullptr, old = nullptr;
    void* bits = nullptr;
    int w = 0, h = 0, x = 0, y = 0;
    BYTE alpha = 255;

    bool ensure(HWND host) {
        static bool registered;
        if (!registered) {
            ULONG_PTR token;
            Gdiplus::GdiplusStartupInput in;
            Gdiplus::GdiplusStartup(&token, &in, nullptr);
            WNDCLASSW wc{};
            wc.lpfnWndProc = overlayProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"platendoos.flx4";
            RegisterClassW(&wc);
            registered = true;
        }
        if (wnd && (owner != host || !IsWindow(wnd))) destroy();
        if (!wnd) {
            wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"platendoos.flx4", L"",
                                  WS_POPUP, 0, 0, 1, 1, host, nullptr, GetModuleHandleW(nullptr), nullptr);
            owner = host;
        }
        return wnd != nullptr;
    }
    void destroy() {
        if (wnd && IsWindow(wnd)) DestroyWindow(wnd);
        wnd = nullptr;
        freeBitmap();
    }
    void freeBitmap() {
        if (dc) SelectObject(dc, old), DeleteDC(dc);
        if (bmp) DeleteObject(bmp);
        dc = nullptr, bmp = nullptr, bits = nullptr, w = h = 0;
    }
    // A cleared picture of w x h pixels to draw on (premultiplied ARGB, as UpdateLayeredWindow takes it).
    Gdiplus::Bitmap* canvas(int width, int height) {
        if (width != w || height != h) {
            freeBitmap();
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
            bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!bmp) return nullptr;
            dc = CreateCompatibleDC(nullptr);
            old = (HBITMAP)SelectObject(dc, bmp);
            w = width, h = height;
        }
        memset(bits, 0, (size_t)w * h * 4);
        return new Gdiplus::Bitmap(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
    }
    void show(int px, int py) {
        x = px, y = py;
        POINT dst{x, y}, src{0, 0};
        SIZE size{w, h};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
        UpdateLayeredWindow(wnd, nullptr, &dst, &size, dc, &src, 0, &blend, ULW_ALPHA);
        if (!IsWindowVisible(wnd)) ShowWindow(wnd, SW_SHOWNOACTIVATE);
    }
    void setAlpha(BYTE a) {
        alpha = a;
        if (wnd && dc) show(x, y);
    }
    void hide() {
        if (wnd && IsWindowVisible(wnd)) ShowWindow(wnd, SW_HIDE);
    }
};

Gdiplus::Color rgb(double r, double g, double b, double a = 1) {
    return Gdiplus::Color((BYTE)lround(a * 255), (BYTE)lround(r * 255), (BYTE)lround(g * 255), (BYTE)lround(b * 255));
}

void roundedRect(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = 2 * r;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

Layer g_toast[4];
int g_toastShown[4];  // counts showings, so a toast shown again isn't faded out by the one before

void fade(int side, int shown, int step) {
    if (g_toastShown[side] != shown) return;
    constexpr int kSteps = 10;  // over 0.35 s
    if (step >= kSteps) return g_toast[side].hide();
    g_toast[side].setAlpha((BYTE)(255 * (kSteps - 1 - step) / kSteps));
    rbm::plat::onMainAfter(0.035, [=] { fade(side, shown, step + 1); });
}

flx4ui::MixerMarks g_marks;  // as drawn
Layer g_mixer;
std::vector<int> g_drawn;    // what the overlay shows, to redraw only when it changes

// The marks, in juce coordinates (the graphics is scaled and moved to the window).
void drawMarks(Gdiplus::Graphics& g) {
    using namespace Gdiplus;
    using flx4ui::Rect;
    Color blue = rgb(0.16, 0.47, 0.92), orange = rgb(1, 0.55, 0.1);
    // a knob's angle in degrees for GDI+ (clockwise from 3 o'clock): 7 o'clock at 0, 5 o'clock at 127
    auto angle = [](double v) { return (float)(-135 + 270 * v / 127.0 - 90); };
    const FontFamily* family = uiFont();
    for (int d = 0; d < 4; d++) {  // CFX knobs, as rekordbox draws its mixer's knobs
        Rect r = g_marks.cfxKnob[d];
        int val = g_marks.cfxValue[d];
        if (r.w <= 0 || val < 0) continue;
        float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f, rad = std::min(r.w, r.h) / 2.f - 2.5f;
        RectF box(cx - rad, cy - rad, 2 * rad, 2 * rad);
        Pen track(rgb(0.23, 0.23, 0.23), 2);
        g.DrawArc(&track, box, angle(0), 270);
        if (abs(val - 64) > 1) {  // from the centre: the effect's amount
            Pen arc(rgb(0.2, 0.45, 0.95), 2);
            g.DrawArc(&arc, box, angle(64), angle(val) - angle(64));
        }
        double a = angle(val) * kPi / 180;
        Pen pointer(Color(255, 255, 255, 255), 1.8f);
        pointer.SetStartCap(LineCapRound), pointer.SetEndCap(LineCapRound);
        g.DrawLine(&pointer, (float)(cx + cos(a) * rad * 0.55), (float)(cy + sin(a) * rad * 0.55), (float)(cx + cos(a) * (rad - 0.5)),
                   (float)(cy + sin(a) * (rad - 0.5)));
        Rect lr = g_marks.cfxLabel[d];
        Font font(family, 8.5f, FontStyleBold, UnitPixel);
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        center.SetLineAlignment(StringAlignmentCenter);
        SolidBrush white(Color(255, 255, 255, 255));
        g.DrawString(L"CFX", -1, &font, RectF((float)lr.x, lr.y - 1.5f, (float)lr.w, lr.h + 3.f), &center, &white);
    }
    for (int side = 0; side < 4; side++) {
        Rect col = g_marks.column[side];
        if (col.w > 0) {
            GraphicsPath p;
            roundedRect(p, col.x - 3.f, col.y - 3.f, col.w + 6.f, col.h + 6.f, 5);
            Pen pen(blue, 1.5f);
            g.DrawPath(&pen, &p);
        }
        // where the FLX4's knobs and fader are, for the controls still to pick up
        for (int c = 0; c < flx4ui::kControls; c++) {
            int phys = g_marks.phys[side][c];
            if (phys < 0) continue;
            Rect r = g_marks.control[side][c];
            SolidBrush fill(orange);
            if (c == flx4ui::kFader) {
                float y = r.y + r.h - 4 - (r.h - 8) * phys / 127.f;
                g.FillRectangle(&fill, r.x - 3.f, y - 1, r.w + 6.f, 2.f);
            } else {  // a rotary knob: 7 to 5 o'clock
                double a = (-135 + 270 * phys / 127.0) * kPi / 180, rad = std::min(r.w, r.h) / 2.0;
                double dx = sin(a), dy = -cos(a);
                float cx = r.x + r.w / 2.f, cy = r.y + r.h / 2.f;
                Pen pen(orange, 2);
                pen.SetStartCap(LineCapRound), pen.SetEndCap(LineCapRound);
                g.DrawLine(&pen, (float)(cx + dx * rad * 0.3), (float)(cy + dy * rad * 0.3), (float)(cx + dx * rad), (float)(cy + dy * rad));
                g.FillEllipse(&fill, (float)(cx + dx * rad - 2.5), (float)(cy + dy * rad - 2.5), 5.f, 5.f);
            }
        }
    }
}

// The tempo gauge (flx4_overlay.h), in its own 150 x 220 logical pixels with y down; as the mac's RBMFlx4Gauge draws it.
constexpr float kGaugeW = 150, kGaugeH = 220;
constexpr float kTrackX = 44, kTrackTop = 56, kTrackLen = 100;
Layer g_gauge[4];
Layer g_loop[4];              // the decks' loop labels
std::string g_loopDrawn[4];   // as drawn, "" hidden
flx4ui::TempoGauge g_gaugeDrawn[4];  // as drawn, and where (the layer's own position)
bool g_gaugeUp[4];

// Up to two lines: the first bold.
void gaugeText(Gdiplus::Graphics& g, const std::string& text, float x, float y, const Gdiplus::Color& color) {
    using namespace Gdiplus;
    const FontFamily* family = uiFont();
    Font bold(family, 11, FontStyleBold, UnitPixel), regular(family, 11, FontStyleRegular, UnitPixel);
    SolidBrush brush(color);
    std::wstring all = wide(text);
    size_t nl = all.find(L'\n');
    std::wstring first = all.substr(0, nl), second = nl == std::wstring::npos ? L"" : all.substr(nl + 1);
    g.DrawString(first.c_str(), -1, &bold, PointF(x, y), &brush);
    if (!second.empty()) g.DrawString(second.c_str(), -1, &regular, PointF(x, y + 13.5f), &brush);
}

void drawGauge(Gdiplus::Graphics& g, const flx4ui::TempoGauge& t) {
    using namespace Gdiplus;
    Color orange = rgb(1, 0.55, 0.1), blue = rgb(0.16, 0.47, 0.92), grey = rgb(0.6, 0.6, 0.6), white(255, 255, 255, 255);
    GraphicsPath box;
    roundedRect(box, 0, 0, kGaugeW, kGaugeH, 8);
    SolidBrush bg(rgb(0.08, 0.08, 0.08, 0.92));
    g.FillPath(&bg, &box);
    GraphicsPath edge;
    roundedRect(edge, 1, 1, kGaugeW - 2, kGaugeH - 2, 7);
    Pen edgePen(t.caught ? blue : orange, 2);
    g.DrawPath(&edgePen, &edge);
    const FontFamily* family = uiFont();
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    SolidBrush whiteBrush(white), greyBrush(grey), orangeBrush(orange), blueBrush(blue);
    Font title(family, 12, FontStyleBold, UnitPixel), mark(family, 12, FontStyleRegular, UnitPixel), hint(family, 10.5f, FontStyleRegular, UnitPixel);
    std::wstring head = wide(t.title);
    g.DrawString(head.c_str(), -1, &title, RectF(6, 9, kGaugeW - 12, 16), &center, &whiteBrush);
    // the track, "−" (slower) at its top end, "+" at its bottom end, a tick at its middle (0 %)
    GraphicsPath track;
    roundedRect(track, kTrackX - 2, kTrackTop, 4, kTrackLen, 2);
    SolidBrush trackBrush(rgb(0.3, 0.3, 0.3)), tick(rgb(0.5, 0.5, 0.5));
    g.FillPath(&trackBrush, &track);
    g.FillRectangle(&tick, kTrackX - 7, kTrackTop + kTrackLen / 2 - 0.5f, 14.f, 1.f);
    g.DrawString(L"−", -1, &mark, RectF(kTrackX - 10, kTrackTop - 18, 20, 16), &center, &greyBrush);
    g.DrawString(L"+", -1, &mark, RectF(kTrackX - 10, kTrackTop + kTrackLen + 3, 20, 16), &center, &greyBrush);
    float yDeck = kTrackTop + kTrackLen * (float)t.target, yFader = kTrackTop + kTrackLen * (float)t.fader;
    const float textX = 66, textH = 28, lo = 28, hi = kGaugeH - 36 - textH;
    if (t.caught) {
        g.FillRectangle(&blueBrush, kTrackX - 15, yDeck - 1.5f, 30.f, 3.f);
        gaugeText(g, t.deckText, textX, std::clamp(yDeck - textH / 2, lo, hi), blue);
    } else {
        // Where the two sit close, the upper one's text goes above its bar and the lower one's below its own.
        bool close = fabsf(yDeck - yFader) < textH + 4, deckUpper = yDeck < yFader;
        float deckTop = yDeck - textH / 2, faderTop = yFader - textH / 2;
        if (close) {
            float upperTop = std::min(yDeck, yFader) - 3 - textH, lowerTop = std::max(yDeck, yFader) + 3;
            deckTop = deckUpper ? upperTop : lowerTop;
            faderTop = deckUpper ? lowerTop : upperTop;
        }
        // the line from the fader to the deck's tempo, an arrowhead at the deck's
        float dist = yDeck - yFader;
        if (fabsf(dist) > 9) {
            float dir = dist > 0 ? 1.f : -1.f, tip = yDeck - dir * 3;
            Pen line(orange, 1.5f);
            g.DrawLine(&line, kTrackX, yFader + dir * 2, kTrackX, tip - dir * 5);
            PointF head3[3] = {{kTrackX, tip}, {kTrackX - 4, tip - dir * 7}, {kTrackX + 4, tip - dir * 7}};
            g.FillPolygon(&orangeBrush, head3, 3);
        }
        g.FillRectangle(&whiteBrush, kTrackX - 11, yDeck - 1.5f, 22.f, 3.f);
        g.FillRectangle(&orangeBrush, kTrackX - 15, yFader - 1.5f, 30.f, 3.f);
        gaugeText(g, t.deckText, textX, std::clamp(deckTop, lo, hi), white);
        gaugeText(g, t.faderText, textX, std::clamp(faderTop, lo, hi), orange);
    }
    std::wstring hintText = wide(t.hint);
    StringFormat hintFormat;
    hintFormat.SetAlignment(StringAlignmentCenter);
    g.DrawString(hintText.c_str(), -1, &hint, RectF(8, kGaugeH - 34, kGaugeW - 16, 28), &hintFormat, &greyBrush);
}

}  // namespace

namespace flx4ui {

bool windowAvailable() { return mainWindow() != nullptr; }

static flx4ui::Rect g_decks[4];  // where the decks are (setMixerMarks), for the toasts

void toast(int side, const std::string& titleText, const std::string& detailText, int deck) {
    using namespace Gdiplus;
    HWND host = mainWindow();
    if (!host || hiddenNow(host) || side < 0 || side > 3) return;
    Layer& t = g_toast[side];
    if (!t.ensure(host)) return;
    double s = scaleOf(host);
    float lh = detailText.empty() ? 56.f : detailText.find('\n') != std::string::npos ? 100.f : 84.f;
    int w = (int)lround(300 * s), h = (int)lround(lh * s);
    Bitmap* bmp = t.canvas(w, h);
    if (!bmp) return;
    {
        Graphics g(bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform((REAL)s, (REAL)s);
        float lw = 300;
        GraphicsPath box;
        roundedRect(box, 0, 0, lw, lh, 8);
        SolidBrush bg(rgb(0.08, 0.08, 0.08, 0.92));
        g.FillPath(&bg, &box);
        GraphicsPath edge;
        roundedRect(edge, 1, 1, lw - 2, lh - 2, 7);
        Pen pen(rgb(0.16, 0.47, 0.92), 2);
        g.DrawPath(&pen, &edge);
        const FontFamily* family = uiFont();
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        Font big(family, 24, FontStyleBold, UnitPixel), little(family, 12, FontStyleRegular, UnitPixel);
        SolidBrush white(Color(255, 255, 255, 255)), grey(rgb(0.75, 0.75, 0.75));
        std::wstring title = wide(titleText), detail = wide(detailText);
        g.DrawString(title.c_str(), -1, &big, RectF(8, 10, lw - 16, 34), &center, &white);
        if (!detail.empty()) g.DrawString(detail.c_str(), -1, &little, RectF(8, 46, lw - 16, lh - 52), &center, &grey);
    }
    delete bmp;
    // Over the side's half of the decks (above rekordbox's browser, which takes about the lower 40%).
    RECT cr;
    GetClientRect(host, &cr);
    POINT o{0, 0};
    ClientToScreen(host, &o);
    int x = o.x + (int)lround(cr.right * (side & 1 ? 0.75 : 0.25)) - w / 2;
    int y = o.y + (int)lround(cr.bottom * 0.6 * 0.6) - h / 2;
    if (deck >= 0 && deck < 4 && g_decks[deck].w > 0) {  // over that deck (juce's coordinates are logical: times the scale)
        flx4ui::Rect d = g_decks[deck];
        x = (int)lround((d.x + d.w / 2.0) * s) - w / 2, y = (int)lround((d.y + d.h / 2.0) * s) - h / 2;
    }
    t.alpha = 255;
    t.show(x, y);
    int shown = ++g_toastShown[side];
    rbm::plat::onMainAfter(1.4, [side, shown] { fade(side, shown, 0); });
}

void setMixerMarks(const MixerMarks& m) {
    for (int d = 0; d < 4; d++) g_decks[d] = m.deck[d];
    HWND host = mainWindow();
    bool on = host && m.shown && !hiddenNow(host);
    std::vector<int> drawn{on};
    Rect area{};
    auto unite = [&](Rect r) {
        if (r.w <= 0 || r.h <= 0) return;
        if (area.w <= 0) return void(area = r);
        int x = std::min(area.x, r.x), y = std::min(area.y, r.y);
        area = {x, y, std::max(area.x + area.w, r.x + r.w) - x, std::max(area.y + area.h, r.y + r.h) - y};
    };
    for (int side = 0; side < 4 && on; side++) {
        Rect col = m.column[side];
        drawn.insert(drawn.end(), {side, col.x, col.y, col.w, col.h});
        unite(col);
        for (int c = 0; c < kControls; c++) {
            Rect cr = m.control[side][c];
            drawn.insert(drawn.end(), {m.phys[side][c], cr.x, cr.y, cr.w, cr.h});
            unite(cr);
        }
    }
    for (int d = 0; d < 4 && on; d++) {
        Rect k = m.cfxKnob[d], l = m.cfxLabel[d];
        drawn.insert(drawn.end(), {m.cfxValue[d], k.x, k.y, k.w, k.h, l.x, l.y, l.w, l.h});
        unite(k), unite(l);
    }
    if (!on || area.w <= 0) {
        g_mixer.hide();
        g_drawn.clear();
        return;
    }
    if (!g_mixer.ensure(host)) return;
    double s = scaleOf(host);
    drawn.push_back((int)lround(s * 100));
    if (drawn == g_drawn && IsWindowVisible(g_mixer.wnd)) return;
    g_drawn = drawn;
    g_marks = m;
    const int margin = 12;
    int x0 = area.x - margin, y0 = area.y - margin;
    int w = (int)lround((area.w + 2 * margin) * s), h = (int)lround((area.h + 2 * margin) * s);
    Gdiplus::Bitmap* bmp = g_mixer.canvas(w, h);
    if (!bmp) return;
    {
        Gdiplus::Graphics g(bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform((Gdiplus::REAL)s, (Gdiplus::REAL)s);
        g.TranslateTransform((Gdiplus::REAL)-x0, (Gdiplus::REAL)-y0);
        drawMarks(g);
    }
    delete bmp;
    g_mixer.alpha = 255;
    g_mixer.show((int)lround(x0 * s), (int)lround(y0 * s));
}

void setTempoGauge(int side, const TempoGauge& t) {
    if (!t.shown && !g_gaugeUp[side]) return;  // (the usual case: nothing to do)
    HWND host = mainWindow();
    if (!t.shown || !host || hiddenNow(host)) {
        g_gauge[side].hide();
        g_gaugeUp[side] = false;
        return;
    }
    Layer& l = g_gauge[side];
    if (!l.ensure(host)) return;
    double s = scaleOf(host);
    int w = (int)lround(kGaugeW * s), h = (int)lround(kGaugeH * s);
    // In the deck at its right edge (where the FLX4's fader is), else over the side's half of the decks, as the toast
    RECT cr;
    GetClientRect(host, &cr);
    POINT o{0, 0};
    ClientToScreen(host, &o);
    // (the deck isn't known, as in the two-deck layout: beside where the side's toasts go, 300 wide, not over them)
    int x = o.x + (int)lround(cr.right * (side & 1 ? 0.75 : 0.25)) + (int)lround(160 * s);
    int y = o.y + (int)lround(cr.bottom * 0.6 * 0.6) - h / 2;
    if (t.deck >= 0 && t.deck < 4 && g_decks[t.deck].w > 0) {
        Rect d = g_decks[t.deck];
        x = (int)lround((d.x + d.w - 10 - kGaugeW) * s), y = (int)lround((d.y + d.h / 2.0) * s) - h / 2;
    }
    bool same = g_gaugeUp[side] && t == g_gaugeDrawn[side] && l.w == w && l.h == h && l.x == x && l.y == y;
    if (same) return;
    g_gaugeUp[side] = true;
    g_gaugeDrawn[side] = t;
    Gdiplus::Bitmap* bmp = l.canvas(w, h);
    if (!bmp) return;
    {
        Gdiplus::Graphics g(bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform((Gdiplus::REAL)s, (Gdiplus::REAL)s);
        drawGauge(g, t);
    }
    delete bmp;
    l.alpha = 255;
    l.show(x, y);
}

void setLoopLabel(int deck, const std::string& text) {
    using namespace Gdiplus;
    if (deck < 0 || deck > 3 || (text.empty() && g_loopDrawn[deck].empty())) return;  // (the usual case: nothing to do)
    HWND host = mainWindow();
    Layer& l = g_loop[deck];
    if (text.empty() || !host || hiddenNow(host)) {
        l.hide();
        g_loopDrawn[deck].clear();
        return;
    }
    if (!l.ensure(host)) return;
    double s = scaleOf(host);
    const float lw = 190, lh = 26;
    int w = (int)lround(lw * s), h = (int)lround(lh * s);
    RECT cr;
    GetClientRect(host, &cr);
    POINT o{0, 0};
    ClientToScreen(host, &o);
    // At the deck's top, else (two decks on screen) over its side's half, clear of the toasts; deck 3's under deck 1's
    int x = o.x + (int)lround(cr.right * (deck & 1 ? 0.75 : 0.25)) - w / 2;
    int y = o.y + (int)lround(cr.bottom * 0.6 * 0.6) - h / 2 - (int)lround((deck < 2 ? 100 : 68) * s);
    if (g_decks[deck].w > 0) {
        Rect d = g_decks[deck];
        x = (int)lround((d.x + d.w / 2.0) * s) - w / 2, y = (int)lround((d.y + 12) * s);
    }
    if (text == g_loopDrawn[deck] && l.w == w && l.h == h && l.x == x && l.y == y && IsWindowVisible(l.wnd)) return;
    Bitmap* bmp = l.canvas(w, h);
    if (!bmp) return;
    {
        Graphics g(bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform((REAL)s, (REAL)s);
        GraphicsPath box;
        roundedRect(box, 0, 0, lw, lh, 6);
        SolidBrush fill(rgb(1, 0.55, 0.1)), ink(rgb(0.08, 0.08, 0.08));
        g.FillPath(&fill, &box);
        const FontFamily* family = uiFont();
        Font font(family, 13, FontStyleBold, UnitPixel);
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        center.SetLineAlignment(StringAlignmentCenter);
        std::wstring t = wide(text);
        g.DrawString(t.c_str(), -1, &font, RectF(4, 0, lw - 8, lh), &center, &ink);
    }
    delete bmp;
    g_loopDrawn[deck] = text;
    l.alpha = 255;
    l.show(x, y);
}

}  // namespace flx4ui
