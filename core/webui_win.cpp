// rbm::webui on Windows: a top-level tool window owned by rekordbox's main window, hosting a WebView2 (see webui.h).
// rekordbox ships WebView2Loader.dll next to rekordbox.exe; it is loaded at run time (nothing to link against).
#include "webui.h"
#include "plat.h"
#include "rbmod.h"
#include <winsock2.h>  // (before windows.h: the local server of webui_browser_win.inc)
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include <WebView2.h>
#pragma comment(lib, "ws2_32.lib")
extern "C" BOOLEAN NTAPI SystemFunction036(PVOID buffer, ULONG bytes);  // RtlGenRandom (advapi32)

namespace rbm::webui {

struct Window {
    std::string id;
    HWND hwnd = nullptr;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* web = nullptr;
    std::function<void(const std::string&)> onMessage;
    std::string page;
    bool loaded = false;
    std::vector<std::string> queue;  // posted before the page loaded
    double reloadedAt = -1e9;        // after its renderer went (seconds; the patcher links this file without core, so no rbm::now)
    // A window in a browser outside rekordbox instead (webui_browser_win.inc): no hwnd, no web view.
    bool browser = false;
    SOCKET stream = INVALID_SOCKET;  // its page's event stream (`loaded` while it has one)
    std::string title;
    int width = 0, height = 0;       // default logical client size (96-DPI px)
    ULONGLONG askedAt = 0;           // when the browser was last asked to show it (GetTickCount64)
    bool canClose = true;            // (setCanClose)
    bool hasBounds = false;
    RECT bounds{};                   // last non-minimized, non-maximized window rect
    RECT savedBounds{};              // last bounds written to (or loaded from) windows.txt
};

namespace {

std::map<std::string, Window*>& windows() {
    static std::map<std::string, Window*> m;
    return m;
}

std::wstring wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string narrow(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string s(n - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

#include "webui_browser_win.inc"

// What the server's threads handed over, on the main thread.
void browser::onEvent(browser::Event* e) {
    auto it = windows().find(e->id);
    if (it == windows().end() || !it->second->browser) return;
    Window* w = it->second;
    if (e->kind == Event::Message) {
        if (w->onMessage) w->onMessage(e->body);
    } else if (e->kind == Event::Connected) {
        w->stream = e->sock;
        w->loaded = true;
        std::vector<std::string> q;
        q.swap(w->queue);
        for (const std::string& j : q) push(w->id, nullptr, j);
    } else if (w->stream == e->sock) {  // (Gone, and not of a page another one replaced)
        w->stream = INVALID_SOCKET;
        w->loaded = false;
        w->askedAt = 0;  // closed
        w->queue.clear();  // (the next page asks for the whole state)
    }
}

// A COM callback object around a lambda.
template <class I, class... Args>
struct Callback final : I {
    std::function<HRESULT(Args...)> fn;
    ULONG refs = 1;
    explicit Callback(std::function<HRESULT(Args...)> f) : fn(std::move(f)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(I)) {
            *out = static_cast<I*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs;
        if (!r) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... a) override { return fn(a...); }
};

ICoreWebView2Environment* g_env = nullptr;
bool g_envPending = false;
std::vector<Window*> g_waiting;  // windows waiting for the environment

// rekordbox's main window: this process's visible top-level window titled "rekordbox" (the largest, if several).
// Not just the largest or the foreground one: while rekordbox starts or reads a playlist, one of its dialogs
// ("Muziekstukken lezen...") can be both, and a tool window it owns goes when the dialog does. nullptr if the
// main window isn't there (the tool window then has no owner).
HWND findMainWindow() {
    struct Best { DWORD pid; HWND hwnd; long area; } best{GetCurrentProcessId(), nullptr, 0};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            Best* b = (Best*)lp;
            DWORD p = 0;
            GetWindowThreadProcessId(h, &p);
            if (p != b->pid || !IsWindowVisible(h) || IsIconic(h) || GetWindow(h, GW_OWNER)) return TRUE;
            wchar_t title[32] = L"";
            GetWindowTextW(h, title, 32);
            if (wcscmp(title, L"rekordbox")) return TRUE;
            RECT r;
            GetWindowRect(h, &r);
            long area = (r.right - r.left) * (r.bottom - r.top);
            if (area > b->area) b->area = area, b->hwnd = h;
            return TRUE;
        },
        (LPARAM)&best);
    return best.hwnd;
}

void deliver(Window* w, const std::string& json) {
    if (w->browser) return (void)browser::push(w->id, nullptr, json);
    if (w->web) w->web->PostWebMessageAsJson(wide(json).c_str());
}

void resize(Window* w) {
    if (!w->controller) return;
    RECT r;
    GetClientRect(w->hwnd, &r);
    w->controller->put_Bounds(r);
}

// The thread's DPI awareness set to the main window's for as long as this lives. WebView2 takes one DPI awareness
// per browser process (its --embedded-browser-webview-dpi-awareness) and refuses a host window with another
// (CreateCoreWebView2Controller: ERROR_INVALID_STATE, the window stays blank). A window gets the awareness of the
// thread at the moment it is made, and rekordbox's (JUCE's) code is not always in its usual one when a mod opens a
// window from inside it: under Wine the Preferences command runs DPI unaware, so that window came out unaware and
// stayed blank after any other tool window had been open.
struct DpiScope {
    DPI_AWARENESS_CONTEXT old = nullptr;
    explicit DpiScope(HWND like) {
        DPI_AWARENESS_CONTEXT want = like ? GetWindowDpiAwarenessContext(like) : nullptr;
        if (want) old = SetThreadDpiAwarenessContext(want);  // (no main window, the patcher: as the thread is)
    }
    ~DpiScope() {
        if (old) SetThreadDpiAwarenessContext(old);
    }
};

void createController(Window* w) {
    DpiScope dpi(w->hwnd);  // (the callback below runs later, from the message loop)
    auto done = new Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>(
        [w](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
            if (FAILED(hr) || !c) {
                rbm::logf("webui: no web view for %s (0x%08lx)", w->id.c_str(), (unsigned long)hr);
                return S_OK;
            }
            w->controller = c;
            c->AddRef();
            c->get_CoreWebView2(&w->web);
            ICoreWebView2Controller2* c2 = nullptr;
            if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2))) && c2) {
                COREWEBVIEW2_COLOR bg{255, 30, 30, 30};
                c2->put_DefaultBackgroundColor(bg);
                c2->Release();
            }
            ICoreWebView2Settings* st = nullptr;
            if (SUCCEEDED(w->web->get_Settings(&st)) && st) {
                st->put_AreDefaultContextMenusEnabled(FALSE);
                st->put_IsStatusBarEnabled(FALSE);
                st->put_AreDevToolsEnabled(FALSE);
                st->Release();
            }
            resize(w);
            c->put_IsVisible(TRUE);

            EventRegistrationToken tok;
            w->web->add_WebMessageReceived(
                new Callback<ICoreWebView2WebMessageReceivedEventHandler, ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>(
                    [w](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                        LPWSTR s = nullptr;
                        if (SUCCEEDED(a->TryGetWebMessageAsString(&s)) && s) {
                            std::string msg = narrow(s);
                            CoTaskMemFree(s);
                            if (w->onMessage) w->onMessage(msg);
                        }
                        return S_OK;
                    }),
                &tok);
            // The page's renderer went (killed or crashed): the page is blank until it is loaded again. Once it is
            // back it asks for the whole state (rbm.ready()), so what was queued for the old page can go.
            w->web->add_ProcessFailed(
                new Callback<ICoreWebView2ProcessFailedEventHandler, ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*>(
                    [w](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
                        COREWEBVIEW2_PROCESS_FAILED_KIND kind = COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
                        a->get_ProcessFailedKind(&kind);
                        bool again = GetTickCount64() / 1000.0 - w->reloadedAt < 10;  // a page that takes it down each time isn't reloaded in a loop
                        rbm::logf("webui: %s.html's web view process failed (kind %d)%s", w->page.c_str(), (int)kind,
                                  kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED ? "" : again ? ", not reloaded again" : ", reloading");
                        if (kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED || again) return S_OK;
                        w->loaded = false;
                        w->queue.clear();
                        w->reloadedAt = GetTickCount64() / 1000.0;
                        w->web->Reload();
                        return S_OK;
                    }),
                &tok);
            w->web->add_NavigationCompleted(
                new Callback<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*>(
                    [w](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
                        if (w->loaded) return S_OK;
                        w->loaded = true;
                        std::vector<std::string> q;
                        q.swap(w->queue);
                        for (const std::string& j : q) deliver(w, j);
                        return S_OK;
                    }),
                &tok);

            ICoreWebView2_3* w3 = nullptr;
            if (SUCCEEDED(w->web->QueryInterface(IID_PPV_ARGS(&w3))) && w3) {
                std::wstring dir = wide(plat::resourcesDir() + "/ui");
                for (wchar_t& ch : dir) if (ch == L'/') ch = L'\\';
                w3->SetVirtualHostNameToFolderMapping(L"platendoos.ui", dir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                w3->Release();
            } else {
                rbm::logf("webui: WebView2 runtime too old for virtual host mapping");
            }
            w->web->Navigate(wide("https://platendoos.ui/" + w->page + ".html").c_str());
            return S_OK;
        });
    g_env->CreateCoreWebView2Controller(w->hwnd, done);
    done->Release();
}

void withEnvironment(Window* w) {
    if (g_env) return createController(w);
    g_waiting.push_back(w);
    if (g_envPending) return;
    g_envPending = true;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // fails harmlessly if the thread already has a mode
    HMODULE loader = LoadLibraryW(L"WebView2Loader.dll");
    using CreateEnv = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                               ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
    auto create = loader ? (CreateEnv)GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions") : nullptr;
    if (!create) {
        rbm::logf("webui: WebView2Loader.dll not found");
        g_envPending = false;
        g_waiting.clear();
        return;
    }
    std::wstring data = wide(plat::cacheDir() + "/webview2");
    for (wchar_t& ch : data) if (ch == L'/') ch = L'\\';
    auto done = new Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>(
        [](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            g_envPending = false;
            std::vector<Window*> ws;
            ws.swap(g_waiting);
            if (FAILED(hr) || !env) {
                rbm::logf("webui: WebView2 environment failed (0x%08lx)", (unsigned long)hr);
                return S_OK;
            }
            g_env = env;
            env->AddRef();
            for (Window* w : ws) createController(w);
            return S_OK;
        });
    HRESULT hr = create(nullptr, data.c_str(), nullptr, done);
    done->Release();
    if (FAILED(hr)) {
        rbm::logf("webui: CreateCoreWebView2EnvironmentWithOptions failed (0x%08lx)", (unsigned long)hr);
        g_envPending = false;
        g_waiting.clear();
    }
}

// Per-window bounds (x, y, w, h in screen pixels) kept in <configDir>/windows.txt, clamped inside the nearest
// monitor's work area on open so a window never comes back off-screen after a display is unplugged.
bool persistableId(const std::string& id) {
    if (id.empty() || id == "patcher") return false;
    for (char c : id)
        if (c <= ' ') return false;
    return true;
}

std::wstring boundsFile() {
    std::string dir = plat::configDir();
    if (dir.empty()) return L"";
    std::wstring p = wide(dir + "/windows.txt");
    for (wchar_t& c : p) if (c == L'/') c = L'\\';
    return p;
}

std::map<std::string, RECT> readAllBounds(const std::wstring& path) {
    std::map<std::string, RECT> out;
    if (path.empty()) return out;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return out;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char key[128];
        long x = 0, y = 0, w = 0, h = 0;
        if (sscanf(line, "%127s %ld %ld %ld %ld", key, &x, &y, &w, &h) == 5 && w > 0 && h > 0)
            out[key] = RECT{x, y, x + w, y + h};
    }
    fclose(f);
    return out;
}

bool loadBounds(const std::string& id, RECT* out) {
    if (!persistableId(id)) return false;
    auto all = readAllBounds(boundsFile());
    auto it = all.find(id);
    if (it == all.end()) return false;
    *out = it->second;
    return true;
}

void recordBounds(Window* w) {
    if (!w || !w->hwnd || IsIconic(w->hwnd) || IsZoomed(w->hwnd) || !IsWindowVisible(w->hwnd)) return;
    RECT r{};
    if (GetWindowRect(w->hwnd, &r) && r.right > r.left && r.bottom > r.top) {
        w->bounds = r;
        w->hasBounds = true;
    }
}

void saveBounds(Window* w) {
    if (!w || !w->hasBounds || !persistableId(w->id)) return;
    if (EqualRect(&w->bounds, &w->savedBounds)) return;
    std::wstring path = boundsFile();
    if (path.empty()) return;
    auto all = readAllBounds(path);
    all[w->id] = w->bounds;
    std::wstring tmp = path + L".tmp" + std::to_wstring(GetCurrentProcessId());
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return;
    bool ok = true;
    for (const auto& [k, r] : all) {
        if (fprintf(f, "%s %ld %ld %ld %ld\n", k.c_str(), (long)r.left, (long)r.top,
                    (long)(r.right - r.left), (long)(r.bottom - r.top)) < 0)
            ok = false;
    }
    ok = fclose(f) == 0 && ok;
    if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        w->savedBounds = w->bounds;
    } else {
        DeleteFileW(tmp.c_str());
    }
}

void minTrackSize(const Window* w, DWORD style, DWORD exStyle, UINT dpi, int* minW, int* minH) {
    if (!dpi) dpi = 96;
    int cw = std::min(w->width, 600);
    int ch = std::min(w->height, 360);
    RECT mr{0, 0, MulDiv(cw, (int)dpi, 96), MulDiv(ch, (int)dpi, 96)};
    AdjustWindowRectExForDpi(&mr, style ? style : WS_OVERLAPPEDWINDOW, FALSE, exStyle, dpi);
    *minW = mr.right - mr.left;
    *minH = mr.bottom - mr.top;
}

void clampToWorkArea(RECT* r, int minW, int minH) {
    HMONITOR mon = MonitorFromRect(r, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof mi};
    if (!mon || !GetMonitorInfoW(mon, &mi)) return;
    const RECT& wa = mi.rcWork;
    int waW = wa.right - wa.left;
    int waH = wa.bottom - wa.top;
    int w = std::max(minW, (int)(r->right - r->left));
    int h = std::max(minH, (int)(r->bottom - r->top));
    if (waW > 0 && w > waW) w = waW;
    if (waH > 0 && h > waH) h = waH;
    int x = std::clamp((int)r->left, (int)wa.left, std::max((int)wa.left, (int)wa.right - w));
    int y = std::clamp((int)r->top, (int)wa.top, std::max((int)wa.top, (int)wa.bottom - h));
    r->left = x;
    r->top = y;
    r->right = x + w;
    r->bottom = y + h;
}

LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) {
        auto* cs = (CREATESTRUCTW*)lp;
        if (cs && cs->lpCreateParams) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
    }
    Window* w = (Window*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
        case WM_GETMINMAXINFO:
            if (w && w->width > 0 && w->height > 0) {
                UINT dpi = GetDpiForWindow(h);
                DWORD style = (DWORD)GetWindowLongPtrW(h, GWL_STYLE);
                DWORD exStyle = (DWORD)GetWindowLongPtrW(h, GWL_EXSTYLE);
                int minW = 0, minH = 0;
                minTrackSize(w, style, exStyle, dpi, &minW, &minH);
                MINMAXINFO* mmi = (MINMAXINFO*)lp;
                mmi->ptMinTrackSize.x = minW;
                mmi->ptMinTrackSize.y = minH;
                return 0;
            }
            break;
        case WM_DPICHANGED:
            if (const RECT* r = (const RECT*)lp) {
                SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (w) {
                resize(w);
                recordBounds(w);
            }
            return 0;
        case WM_SIZE:
            if (w) {
                resize(w);
                if (wp == SIZE_RESTORED) recordBounds(w);
            }
            return 0;
        case WM_MOVE:
            if (w) recordBounds(w);
            return 0;
        case WM_EXITSIZEMOVE:
            if (w) {
                recordBounds(w);
                saveBounds(w);
            }
            return 0;
        case WM_CLOSE:   // hide; open() shows it again (vetoed while canClose is false)
            if (w && !w->canClose) {
                MessageBeep(MB_OK);
                return 0;
            }
            if (w) {
                recordBounds(w);
                saveBounds(w);
            }
            ShowWindow(h, SW_HIDE);
            return 0;
        case WM_DESTROY:
            if (w) saveBounds(w);
            return 0;
        case WM_ERASEBKGND:
            return 1;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void registerClass() {
    static bool done = false;
    if (done) return;
    done = true;
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = nullptr;  // the web view paints (WM_ERASEBKGND is ignored)
    wc.lpszClassName = L"PlatendoosToolWindow";
    RegisterClassW(&wc);
}

}  // namespace

Window* open(const char* id, const char* page, const char* title, int width, int height,
             std::function<void(const std::string&)> onMessage) {
    auto it = windows().find(id);
    if (it != windows().end() && it->second->browser) {  // in the browser: to the front, or shown again after it was closed there
        Window* w = it->second;
        w->onMessage = std::move(onMessage);
        ULONGLONG t = GetTickCount64();
        if (w->loaded) browser::run(L"focus", w->id, w->page, w->width, w->height, w->title);
        else if (!w->askedAt || t - w->askedAt > 5000) w->askedAt = t, browser::run(L"open", w->id, w->page, w->width, w->height, w->title);  // (not twice while the browser starts)
        return w;
    }
    if (it != windows().end() && !IsWindow(it->second->hwnd)) {  // destroyed with its owner: make a new one
        windows().erase(it);
        it = windows().end();
    }
    if (it != windows().end()) {
        Window* w = it->second;
        w->onMessage = std::move(onMessage);
        ShowWindow(w->hwnd, IsIconic(w->hwnd) ? SW_RESTORE : SW_SHOW);
        // Above the other tool windows (SetForegroundWindow alone may not raise it among rekordbox's owned windows).
        SetWindowPos(w->hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(w->hwnd);
        return w;
    }
    registerClass();
    Window* w = new Window;
    w->id = id;
    w->page = page;
    w->width = width;
    w->height = height;
    w->onMessage = std::move(onMessage);
    if (browser::enabled() && browser::start()) {
        w->browser = true;
        w->title = title;
        w->askedAt = GetTickCount64();
        windows()[id] = w;
        browser::run(L"open", w->id, w->page, width, height, w->title);
        rbm::logf("webui: %s opened in the browser", id);
        return w;
    }

    HWND owner = findMainWindow();
    DpiScope dpiScope(owner);  // the window and its web view in the main window's DPI awareness (see DpiScope)
    UINT dpi = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
    if (!dpi) dpi = 96;
    RECT r{0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};
    DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
    int ww = r.right - r.left, wh = r.bottom - r.top, x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    RECT saved{};
    if (loadBounds(w->id, &saved)) {
        int minW = 0, minH = 0;
        minTrackSize(w, style, 0, dpi, &minW, &minH);
        clampToWorkArea(&saved, minW, minH);
        x = saved.left;
        y = saved.top;
        ww = saved.right - saved.left;
        wh = saved.bottom - saved.top;
        w->savedBounds = saved;
    } else {
        RECT o;
        if (owner && GetWindowRect(owner, &o)) {
            x = o.left + ((o.right - o.left) - ww) / 2;
            y = o.top + ((o.bottom - o.top) - wh) / 2;
            RECT def{x, y, x + ww, y + wh};
            int minW = 0, minH = 0;
            minTrackSize(w, style, 0, dpi, &minW, &minH);
            clampToWorkArea(&def, minW, minH);
            x = def.left;
            y = def.top;
            ww = def.right - def.left;
            wh = def.bottom - def.top;
        }
    }
    w->hwnd = CreateWindowExW(0, L"PlatendoosToolWindow", wide(title).c_str(), style, x, y, ww, wh, owner, nullptr,
                              GetModuleHandleW(nullptr), w);
    if (!w->hwnd) {
        rbm::logf("webui: CreateWindow failed (%lu)", GetLastError());
        delete w;
        return nullptr;
    }
    SetWindowLongPtrW(w->hwnd, GWLP_USERDATA, (LONG_PTR)w);
    // a dark title bar (Windows 10 1809+/11), looked up at run time
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
        using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        if (auto set = (SetAttr)GetProcAddress(dwm, "DwmSetWindowAttribute")) {
            BOOL on = TRUE;
            set(w->hwnd, 20, &on, sizeof on);
        }
    }
    // the platendoos icon (resource 1 of the module this code is in: rbmods.dll, or the patcher), at this DPI
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&open, &self);
    UINT wdpi = GetDpiForWindow(w->hwnd);
    for (auto [which, metric] : {std::pair{ICON_SMALL, SM_CXSMICON}, std::pair{ICON_BIG, SM_CXICON}}) {
        int px = GetSystemMetricsForDpi(metric, wdpi ? wdpi : 96);
        if (HICON icon = (HICON)LoadImageW(self, MAKEINTRESOURCEW(1), IMAGE_ICON, px, px, 0))
            SendMessageW(w->hwnd, WM_SETICON, which, (LPARAM)icon);
    }
    windows()[id] = w;
    ShowWindow(w->hwnd, SW_SHOW);
    recordBounds(w);
    SetForegroundWindow(w->hwnd);
    withEnvironment(w);
    RECT wr{};
    GetWindowRect(w->hwnd, &wr);
    wchar_t ot[128] = L"";
    if (owner) GetWindowTextW(owner, ot, 128);
    rbm::logf("webui: %s opened at %ld,%ld %ldx%ld (owner '%s', visible %d)", id, wr.left, wr.top, wr.right - wr.left,
              wr.bottom - wr.top, narrow(ot).c_str(), IsWindowVisible(w->hwnd) ? 1 : 0);
    return w;
}

void post(Window* w, const std::string& json) {
    if (!w) return;
    if (w->loaded) return deliver(w, json);
    // A page that never loads (no WebView2) mustn't keep every post of the session: the newest are enough, a page
    // asks for the whole state anyway once it is up (rbm.ready()).
    if (w->queue.size() >= 32) w->queue.erase(w->queue.begin());
    w->queue.push_back(json);
}

// (A browser's window: while its page is there, and from open() until the page has had time to get there: a mod
// that finds its window not visible takes it for closed.)
bool visible(Window* w) {
    if (w && w->browser) return w->loaded || (w->askedAt && GetTickCount64() - w->askedAt < 15000);
    return w && IsWindowVisible(w->hwnd);
}
// An owned window always stays above its owner: an ordinary one has no owner, and a taskbar button of its own so it
// can be found again behind rekordbox.
void setFloating(Window* w, bool floats) {
    if (!w || !w->hwnd) return;  // (a browser's window: nothing to own)
    HWND owner = floats ? findMainWindow() : nullptr;
    if ((HWND)GetWindowLongPtrW(w->hwnd, GWLP_HWNDPARENT) == owner) return;
    SetWindowLongPtrW(w->hwnd, GWLP_HWNDPARENT, (LONG_PTR)owner);
    LONG_PTR ex = GetWindowLongPtrW(w->hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(w->hwnd, GWL_EXSTYLE, floats ? ex & ~(LONG_PTR)WS_EX_APPWINDOW : ex | WS_EX_APPWINDOW);
    SetWindowPos(w->hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void setCanClose(Window* w, bool canClose) {
    if (!w || w->canClose == canClose) return;
    w->canClose = canClose;
    if (w->hwnd) {
        if (HMENU sys = GetSystemMenu(w->hwnd, FALSE))
            EnableMenuItem(sys, SC_CLOSE, MF_BYCOMMAND | (canClose ? MF_ENABLED : MF_GRAYED));
    }
}

// Windows has no cheap occlusion query; minimised is the case that matters.
bool onScreen(Window* w) { return visible(w) && (w->browser || !IsIconic(w->hwnd)); }

void close(Window* w) {
    if (w && w->browser) {  // the page closes its window; the program too, for a browser that doesn't let a page
        w->askedAt = 0;
        if (!w->loaded) return;
        browser::push(w->id, "close", "1");
        browser::run(L"close", w->id, w->page, w->width, w->height, w->title);
        return;
    }
    if (w && w->hwnd) {
        recordBounds(w);
        saveBounds(w);
        ShowWindow(w->hwnd, SW_HIDE);
    }
}

}  // namespace rbm::webui
