// Windows GDI+ layered popup overlay for phrasebar.cpp (see phrasebar_overlay.h).
// Matches the macOS RBMPhraseBadge look and click-to-align behavior without stealing focus from rekordbox.
#include "phrasebar_overlay.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

const Gdiplus::FontFamily* uiFont() {
    static const Gdiplus::FontFamily* f = [] {
        for (const wchar_t* name : {L"Segoe UI", L"Arial", L"Tahoma"}) {
            auto* family = new Gdiplus::FontFamily(name);
            if (family->GetLastStatus() == Gdiplus::Ok && family->IsAvailable()) {
                return (const Gdiplus::FontFamily*)family;
            }
            delete family;
        }
        return Gdiplus::FontFamily::GenericSansSerif();
    }();
    return f;
}

HWND mainWindow() {
    struct Find { HWND best; LONG area; } f{nullptr, 0};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            DWORD pid = 0;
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

bool hiddenNow(HWND host) {
    if (IsIconic(host)) return true;
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return wine && GetForegroundWindow() != host;
}

double scaleOf(HWND h) {
    UINT dpi = GetDpiForWindow(h);
    return dpi ? dpi / 96.0 : 1.0;
}

Gdiplus::Color rgb(double r, double g, double b, double a = 1.0) {
    return Gdiplus::Color((BYTE)lround(std::clamp(a, 0.0, 1.0) * 255.0),
                          (BYTE)lround(std::clamp(r, 0.0, 1.0) * 255.0),
                          (BYTE)lround(std::clamp(g, 0.0, 1.0) * 255.0),
                          (BYTE)lround(std::clamp(b, 0.0, 1.0) * 255.0));
}

void roundedRect(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = 2.0f * r;
    if (d > w) d = w;
    if (d > h) d = h;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

bool g_clickAlign = true;

LRESULT CALLBACK badgeProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCHITTEST) return g_clickAlign ? HTCLIENT : HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_LBUTTONDOWN && g_clickAlign) {
        int deck = (int)(intptr_t)GetWindowLongPtrW(h, GWLP_USERDATA);
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        phraseui::onClick(deck, shift);
        return 0;
    }
    if (m == WM_RBUTTONDOWN && g_clickAlign) {
        int deck = (int)(intptr_t)GetWindowLongPtrW(h, GWLP_USERDATA);
        phraseui::onClick(deck, true);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

struct BadgeLayer {
    HWND wnd = nullptr, owner = nullptr;
    HDC dc = nullptr;
    HBITMAP bmp = nullptr, old = nullptr;
    void* bits = nullptr;
    int w = 0, h = 0, x = 0, y = 0;

    bool ensure(HWND host, int deck) {
        static bool registered = false;
        if (!registered) {
            ULONG_PTR token;
            Gdiplus::GdiplusStartupInput in;
            Gdiplus::GdiplusStartup(&token, &in, nullptr);
            WNDCLASSW wc{};
            wc.lpfnWndProc = badgeProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"platendoos.phrasebar";
            wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32649));  // IDC_HAND
            RegisterClassW(&wc);
            registered = true;
        }
        if (wnd && (owner != host || !IsWindow(wnd))) destroy();
        if (!wnd) {
            wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                  L"platendoos.phrasebar", L"", WS_POPUP,
                                  0, 0, 1, 1, host, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (wnd) SetWindowLongPtrW(wnd, GWLP_USERDATA, (LONG_PTR)deck);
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
        dc = nullptr; bmp = nullptr; bits = nullptr; w = h = 0;
    }

    Gdiplus::Bitmap* canvas(int width, int height) {
        if (width != w || height != h) {
            freeBitmap();
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
            bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!bmp) return nullptr;
            dc = CreateCompatibleDC(nullptr);
            old = (HBITMAP)SelectObject(dc, bmp);
            w = width; h = height;
        }
        memset(bits, 0, (size_t)w * h * 4);
        return new Gdiplus::Bitmap(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
    }

    void show(int px, int py) {
        x = px; y = py;
        POINT dst{x, y}, src{0, 0};
        SIZE size{w, h};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(wnd, nullptr, &dst, &size, dc, &src, 0, &blend, ULW_ALPHA);
        if (!IsWindowVisible(wnd)) ShowWindow(wnd, SW_SHOWNOACTIVATE);
    }

    void hide() {
        if (wnd && IsWindowVisible(wnd)) ShowWindow(wnd, SW_HIDE);
    }
};

void drawBadge(Gdiplus::Graphics& g, float bw, float bh, const phraseui::DeckPhrase& s, int sizeMode) {
    using namespace Gdiplus;
    float r = 7.0f;

    double pulse = (s.warnLevel == 2 && s.playing) ? (1.0 - 0.35 * s.beatFrac) : 1.0;
    Color accent = s.warnLevel == 2 ? rgb(1.0, 0.26, 0.26, pulse)
                 : s.warnLevel == 1 ? rgb(1.0, 0.68, 0.12, 1.0)
                                    : rgb(0.18, 0.62, 1.0, 1.0);
    Color bg = s.warnLevel == 2 ? rgb(0.18, 0.05, 0.06, 0.92)
             : s.warnLevel == 1 ? rgb(0.16, 0.11, 0.04, 0.92)
                                : rgb(0.06, 0.08, 0.11, 0.90);

    GraphicsPath box;
    roundedRect(box, 0.5f, 0.5f, bw - 1.0f, bh - 1.0f, r);
    SolidBrush bgBrush(bg);
    g.FillPath(&bgBrush, &box);

    // Bottom phrase progress track & fill
    float barH = sizeMode == 0 ? 4.0f : 5.0f;
    float tx = 6.0f, ty = bh - barH - 4.0f, tw = bw - 12.0f;
    GraphicsPath trackPath;
    roundedRect(trackPath, tx, ty, tw, barH, barH * 0.5f);
    SolidBrush trackBrush(rgb(1.0, 1.0, 1.0, 0.12));
    g.FillPath(&trackBrush, &trackPath);

    float fw = std::max(barH, (float)(tw * s.progress));
    GraphicsPath fillPath;
    roundedRect(fillPath, tx, ty, fw, barH, barH * 0.5f);
    SolidBrush accentBrush(accent);
    g.FillPath(&accentBrush, &fillPath);

    // Border
    double borderAlpha = s.warnLevel > 0 ? 0.90 : 0.45;
    Color borderCol = Color((BYTE)lround(borderAlpha * accent.GetA()), accent.GetR(), accent.GetG(), accent.GetB());
    Pen borderPen(borderCol, s.warnLevel == 2 ? 1.8f : 1.2f);
    GraphicsPath borderPath;
    roundedRect(borderPath, 0.75f, 0.75f, bw - 1.5f, bh - 1.5f, r - 0.5f);
    g.DrawPath(&borderPen, &borderPath);

    // Main counter text: e.g. "13/16"
    float mainPt = sizeMode == 0 ? 14.0f : sizeMode == 2 ? 22.0f : 18.0f;
    float subPt = sizeMode == 0 ? 10.0f : sizeMode == 2 ? 13.0f : 11.5f;
    const FontFamily* family = uiFont();
    Font mainFont(family, mainPt, FontStyleBold, UnitPixel);
    Font subFont(family, subPt, FontStyleBold, UnitPixel);

    wchar_t barBuf[16], totBuf[16];
    swprintf(barBuf, 16, L"%d", s.barInPhrase);
    swprintf(totBuf, 16, s.hasOffset ? L"/%d\u2022" : L"/%d", s.phraseBars);

    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
    RectF mainBox, subBox;
    g.MeasureString(barBuf, -1, &mainFont, PointF(0, 0), &fmt, &mainBox);
    g.MeasureString(totBuf, -1, &subFont, PointF(0, 0), &fmt, &subBox);

    float availH = bh - barH - 6.0f;
    float textY = std::max(2.0f, (availH - mainBox.Height) * 0.5f);
    float subY = textY + (mainBox.Height - subBox.Height) * 0.72f;
    SolidBrush mainBrush(s.warnLevel > 0 ? accent : Color(255, 255, 255, 255));
    SolidBrush subBrush(rgb(0.65, 0.65, 0.65, 1.0));
    g.DrawString(barBuf, -1, &mainFont, PointF(8.0f, textY), &fmt, &mainBrush);
    g.DrawString(totBuf, -1, &subFont, PointF(8.0f + mainBox.Width + 1.0f, subY), &fmt, &subBrush);

    // 4-beat indicator dots on the right
    float dotD = sizeMode == 0 ? 5.0f : sizeMode == 2 ? 7.5f : 6.0f;
    float dotGap = sizeMode == 0 ? 3.5f : 4.5f;
    float dotsW = 4.0f * dotD + 3.0f * dotGap;
    float dotsX = bw - dotsW - 8.0f;
    float dotsY = (availH - dotD) * 0.5f + 1.0f;
    for (int i = 0; i < 4; i++) {
        bool lit = (i + 1) == s.beatInBar;
        bool past = (i + 1) < s.beatInBar;
        Color dc = lit ? accent
                 : past ? Color((BYTE)lround(0.35 * accent.GetA()), accent.GetR(), accent.GetG(), accent.GetB())
                        : rgb(1.0, 1.0, 1.0, 0.16);
        SolidBrush db(dc);
        g.FillEllipse(&db, dotsX + i * (dotD + dotGap), dotsY, dotD, dotD);
    }
}

BadgeLayer g_badge[4];

}  // namespace

namespace phraseui {

void hideAll() {
    for (int d = 0; d < 4; d++) g_badge[d].hide();
}

void update(const DeckPhrase states[4], const Rect deckRects[4], int deckCount, int sizeMode, bool clickAlign) {
    g_clickAlign = clickAlign;
    HWND host = mainWindow();
    if (!host || hiddenNow(host) || deckCount <= 0) { hideAll(); return; }

    double sc = scaleOf(host);
    float lw = sizeMode == 0 ? 94.0f : sizeMode == 2 ? 142.0f : 116.0f;
    float lh = sizeMode == 0 ? 30.0f : sizeMode == 2 ? 44.0f : 36.0f;
    int pw = (int)lround(lw * sc);
    int ph = (int)lround(lh * sc);

    for (int d = 0; d < 4; d++) {
        if (d >= deckCount || deckRects[d].w <= 0 || !states[d].active) {
            g_badge[d].hide();
            continue;
        }
        BadgeLayer& l = g_badge[d];
        if (!l.ensure(host, d)) continue;

        // Toggle WS_EX_TRANSPARENT based on clickAlign so click-through works when disabled.
        LONG_PTR ex = GetWindowLongPtrW(l.wnd, GWL_EXSTYLE);
        LONG_PTR wantEx = clickAlign ? (ex & ~WS_EX_TRANSPARENT) : (ex | WS_EX_TRANSPARENT);
        if (wantEx != ex) SetWindowLongPtrW(l.wnd, GWL_EXSTYLE, wantEx);

        Gdiplus::Bitmap* bmp = l.canvas(pw, ph);
        if (!bmp) continue;
        {
            Gdiplus::Graphics g(bmp);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            g.ScaleTransform((Gdiplus::REAL)sc, (Gdiplus::REAL)sc);
            drawBadge(g, lw, lh, states[d], sizeMode);
        }
        delete bmp;

        // JUCE screen coordinates are logical pixels (y down); multiply by DPI scale.
        Rect dr = deckRects[d];
        int px = (int)lround((dr.x + dr.w - lw - 8.0) * sc);
        int py = (int)lround((dr.y + dr.h - lh - 4.0) * sc);
        l.show(px, py);
    }
}

}  // namespace phraseui
