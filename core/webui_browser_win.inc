// rbm::webui in a browser outside rekordbox, for rekordbox under Wine (Linux). Part of core/webui_win.cpp.
//
// WebView2 under Wine is slow to start (its GPU process fails twice first), draws white windows and loses its
// windows' place: the same pages are better off in the computer's own browser. Only when the environment variable
// PLATENDOOS_UI_OPEN names a program (the Linux launcher sets it; nothing on Windows does, so there every window
// is a WebView2 as before, and none of this runs):
//   - a small HTTP server on 127.0.0.1 (a random port, every path under a random token of this run) serves ui/
//     and carries the bridge: the page's rbm.send() is a POST to <token>/send?w=<id>, what the mod posts comes
//     as server-sent events from <token>/events?w=<id> (ui/common.js, the third transport there);
//   - open() runs  <program> open|focus|close <id> <page> <url> <width> <height> <title>  which shows the URL
//     in a window of its own (Wine starts a Linux program given as a Z:\ path: the launcher's script runs a
//     browser's app window).
// A window counts as open (visible) while its page holds the event stream.
//
// The server's threads only read and write sockets; what they receive is handed to the main thread (a posted
// message to a message-only window), where the mods' onMessage runs as it does for a WebView2.

namespace browser {

const UINT WM_BRIDGE = WM_APP + 71;

struct Event {
    enum Kind { Message, Connected, Gone } kind;
    std::string id, body;
    SOCKET sock = INVALID_SOCKET;
};

std::wstring g_program;   // PLATENDOOS_UI_OPEN, empty: not used
SOCKET g_listen = INVALID_SOCKET;
int g_port = 0;
std::string g_token;
std::wstring g_dir;       // ui/ (with a trailing backslash)
HWND g_sink = nullptr;    // the main thread's message-only window
std::mutex g_lock;        // g_streams
std::map<std::string, SOCKET> g_streams;  // window id -> its page's event stream

bool enabled() {
    static int on = -1;
    if (on < 0) {
        wchar_t buf[1024];
        DWORD n = GetEnvironmentVariableW(L"PLATENDOOS_UI_OPEN", buf, 1024);
        if (n > 0 && n < 1024) g_program = buf;
        on = g_program.empty() ? 0 : 1;
    }
    return on == 1;
}

bool sendAll(SOCKET s, const char* p, size_t n) {
    while (n) {
        int k = send(s, p, (int)(n > 1 << 20 ? 1 << 20 : n), 0);
        if (k <= 0) return false;
        p += k, n -= k;
    }
    return true;
}

void reply(SOCKET s, const char* status, const char* type, const std::string& body) {
    char head[256];
    int n = snprintf(head, sizeof head,
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                     "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     status, type, body.size());
    if (sendAll(s, head, n)) sendAll(s, body.data(), body.size());
}

void hand(Event* e) {
    if (!PostMessageW(g_sink, WM_BRIDGE, 0, (LPARAM)e)) delete e;
}

// The value of a header (lower-case name with the colon) in the request's head.
std::string header(const std::string& head, const char* name) {
    std::string lower = head;
    for (char& c : lower) c = (char)tolower((unsigned char)c);
    size_t at = lower.find(std::string("\r\n") + name);
    if (at == std::string::npos) return "";
    at += 2 + strlen(name);
    size_t end = head.find("\r\n", at);
    std::string v = head.substr(at, end == std::string::npos ? std::string::npos : end - at);
    while (!v.empty() && v.front() == ' ') v.erase(0, 1);
    return v;
}

// One request per connection. The event stream's connection stays: this thread then waits for the page to go.
void serve(SOCKET s) {
    DWORD wait = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&wait, sizeof wait);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&wait, sizeof wait);
    std::string req;
    size_t headEnd = std::string::npos;
    char buf[8192];
    while (headEnd == std::string::npos && req.size() < 32768) {
        int k = recv(s, buf, sizeof buf, 0);
        if (k <= 0) return (void)closesocket(s);
        req.append(buf, k);
        headEnd = req.find("\r\n\r\n");
    }
    if (headEnd == std::string::npos) return (void)closesocket(s);
    std::string head = req.substr(0, headEnd + 2), body = req.substr(headEnd + 4);
    size_t sp1 = head.find(' '), sp2 = head.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) return (void)closesocket(s);
    std::string method = head.substr(0, sp1), target = head.substr(sp1 + 1, sp2 - sp1 - 1), query;
    size_t q = target.find('?');
    if (q != std::string::npos) query = target.substr(q + 1), target = target.substr(0, q);

    // Only this computer's browser on the address it was given, and only under this run's token: another site's
    // page can't name the token, and a request sent to another name (DNS rebinding) carries another Host.
    std::string prefix = "/" + g_token + "/";
    if (header(head, "host:") != "127.0.0.1:" + std::to_string(g_port) || target.compare(0, prefix.size(), prefix)) {
        reply(s, "404 Not Found", "text/plain", "");
        return (void)closesocket(s);
    }
    std::string name = target.substr(prefix.size()), id;
    if (query.compare(0, 2, "w=") == 0) id = query.substr(2, query.find('&') - 2);
    for (char c : id)
        if (!isalnum((unsigned char)c) && c != '_' && c != '-') id.clear();

    if (method == "POST" && name == "send" && !id.empty()) {
        size_t want = (size_t)strtoull(header(head, "content-length:").c_str(), nullptr, 10);
        if (want > (4u << 20)) return (void)closesocket(s);
        while (body.size() < want) {
            int k = recv(s, buf, sizeof buf, 0);
            if (k <= 0) return (void)closesocket(s);
            body.append(buf, k);
        }
        body.resize(want);
        hand(new Event{Event::Message, id, body});
        reply(s, "204 No Content", "text/plain", "");
    } else if (method == "GET" && name == "ping") {
        reply(s, "204 No Content", "text/plain", "");
    } else if (method == "GET" && name == "events" && !id.empty()) {
        const char* ok = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: keep-alive\r\n\r\n: platendoos\n\n";
        if (!sendAll(s, ok, strlen(ok))) return (void)closesocket(s);
        wait = 0;  // the stream is only read to notice its end
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&wait, sizeof wait);
        SOCKET old = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> g(g_lock);
            auto it = g_streams.find(id);
            if (it != g_streams.end()) old = it->second;
            g_streams[id] = s;
        }
        if (old != INVALID_SOCKET) shutdown(old, SD_BOTH);  // a second page of this window: the newest has it (the old one's thread closes it)
        hand(new Event{Event::Connected, id, "", s});
        while (recv(s, buf, sizeof buf, 0) > 0) {}
        {
            std::lock_guard<std::mutex> g(g_lock);
            auto it = g_streams.find(id);
            if (it != g_streams.end() && it->second == s) g_streams.erase(it);
            closesocket(s);  // (under the lock: push() never writes to a closed or reused socket)
        }
        hand(new Event{Event::Gone, id, "", s});
        return;
    } else if (method == "GET") {  // a file of ui/: a plain name, nothing that leaves the folder
        bool plain = !name.empty() && name[0] != '.';
        for (char c : name) plain = plain && (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-');
        std::string data;
        FILE* f = plain ? _wfopen((g_dir + std::wstring(name.begin(), name.end())).c_str(), L"rb") : nullptr;
        if (f) {
            size_t k;
            while ((k = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, k);
            fclose(f);
            size_t dot = name.rfind('.');
            std::string ext = dot == std::string::npos ? "" : name.substr(dot);
            reply(s, "200 OK",
                  ext == ".html" ? "text/html; charset=utf-8" : ext == ".js" ? "text/javascript; charset=utf-8" : ext == ".css" ? "text/css; charset=utf-8" :
                  ext == ".png" ? "image/png" : ext == ".svg" ? "image/svg+xml" : "application/octet-stream", data);
        } else {
            reply(s, "404 Not Found", "text/plain", "");
        }
    } else {
        reply(s, "405 Method Not Allowed", "text/plain", "");
    }
    shutdown(s, SD_SEND);
    while (recv(s, buf, sizeof buf, 0) > 0) {}  // (until the browser has read the answer and closed)
    closesocket(s);
}

// To the window's page, if it is there.
bool push(const std::string& id, const char* event, const std::string& json) {
    std::string msg = std::string(event ? std::string("event: ") + event + "\n" : "") + "data: " + json + "\n\n";
    std::lock_guard<std::mutex> g(g_lock);
    auto it = g_streams.find(id);
    if (it == g_streams.end()) return false;
    if (!sendAll(it->second, msg.data(), msg.size())) {
        shutdown(it->second, SD_BOTH);  // its thread ends and reports the page gone
        return false;
    }
    return true;
}

void onEvent(Event* e);  // (below, with the windows)

LRESULT CALLBACK sinkProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_BRIDGE) {
        Event* e = (Event*)lp;
        onEvent(e);
        delete e;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// The server and the main thread's message window, made at the first open(). false: not possible (logged).
bool start() {
    static int state = 0;  // 1 running, -1 failed
    if (state) return state > 0;
    state = -1;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return false;
    g_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int len = sizeof a;
    if (g_listen == INVALID_SOCKET || bind(g_listen, (sockaddr*)&a, sizeof a) || listen(g_listen, 16) || getsockname(g_listen, (sockaddr*)&a, &len)) {
        rbm::logf("webui: no local server for the browser windows (%d): WebView2 windows instead", WSAGetLastError());
        return false;
    }
    g_port = ntohs(a.sin_port);
    unsigned char rnd[16];
    if (!SystemFunction036(rnd, sizeof rnd)) return false;
    for (unsigned char c : rnd) {
        char hex[3];
        snprintf(hex, sizeof hex, "%02x", c);
        g_token += hex;
    }
    g_dir = wide(plat::resourcesDir() + "/ui/");
    for (wchar_t& ch : g_dir) if (ch == L'/') ch = L'\\';
    WNDCLASSW wc{};
    wc.lpfnWndProc = sinkProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PlatendoosUiBridge";
    RegisterClassW(&wc);
    g_sink = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!g_sink) return false;
    std::thread([] {
        for (;;) {
            SOCKET s = accept(g_listen, nullptr, nullptr);
            if (s == INVALID_SOCKET) break;
            std::thread(serve, s).detach();
        }
    }).detach();
    rbm::logf("webui: tool windows open in a browser outside rekordbox (PLATENDOOS_UI_OPEN), served on 127.0.0.1:%d", g_port);
    state = 1;
    return true;
}

// <program> <verb> <id> <page> <url> <width> <height> <title>
void run(const wchar_t* verb, const std::string& id, const std::string& page, int width, int height, const std::string& title) {
    std::string clean = title;
    for (char& c : clean) if (c == '"' || c == '\\') c = ' ';
    std::wstring cmd = L"\"" + g_program + L"\" " + verb + L" \"" + wide(id) + L"\" \"" + wide(page) + L"\" \"" +
                       wide("http://127.0.0.1:" + std::to_string(g_port) + "/" + g_token + "/" + page + ".html?w=" + id) + L"\" " +
                       std::to_wstring(width) + L" " + std::to_wstring(height) + L" \"" + wide(clean) + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
        rbm::logf("webui: PLATENDOOS_UI_OPEN's program didn't start (%lu)", GetLastError());
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

}  // namespace browser
