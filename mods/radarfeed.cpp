// radarfeed: feed custom ranked collection tracks into rekordbox's Track Suggestion panel (Streaming Radar).
//
// When Streaming Radar is set to LIST (leaving Collection Radar untouched), scrolling to any track in a playlist
// triggers AsyncRelatedTrackSearch::searchTrackSuggestion(..., type=4, seedTrack) -> TrackSuggestion::search() on a
// worker thread. Patching TrackSuggestion's vtable slot 1 lets an external ranker (local HTTP server or JSON file)
// return an ordered list of collection track IDs or file paths, which are resolved via DatabaseIF::getRowDataTrack()
// / isCollectionSong() and placed into the panel's OwnedArray<RowDataTrack> in exact rank order — ready to browse
// and LOAD directly from an XDJ-XZ / CDJ / controller without touching the laptop.
//
// Zero hooks in hooks.def (vtable slot patch only). Falls through to rekordbox's stock Streaming Radar whenever
// neither radarfeed_url nor radarfeed_file provides suggestions for the selected track.
//
//   config: radarfeed=0 to disable
//           radarfeed_url=http://127.0.0.1:8765/suggest   local HTTP endpoint (GET ?id=...&title=...&artist=...&path=...)
//           radarfeed_file=<path>                         JSON map of seed id/path -> [id or path, ...] (default: <config>/radar-suggestions.json)
//           radarfeed_timeout_ms=800                      HTTP request timeout in ms (50..5000)
//           radarfeed_target=streaming                    "streaming" (Streaming Radar only) or "all" (also Collection Radar)
//           radarfeed_log=1                               log seed queries and returned suggestion counts
#include "../core/rbmod.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace rbm;

namespace opt {
const Setting url{"radarfeed_url", "", {.label = "Suggestion server URL",
    .help = "Local HTTP endpoint (e.g. http://127.0.0.1:8765/suggest) queried with ?id=&title=&artist=&path= and returning a JSON array of track IDs or paths."}};
const Setting file{"radarfeed_file", "", {.label = "Suggestions JSON file",
    .help = "Path to a JSON map of seed track ID/path to ordered suggestion IDs/paths (empty: radar-suggestions.json in the config folder)."}};
const Setting target{"radarfeed_target", "streaming", {.label = "Which radar panel to feed",
    .choices = {{"streaming", "Streaming Radar only (leaves Collection Radar alone)"}, {"all", "Both Streaming Radar and Collection Radar"}}}};
const Setting timeoutMs{"radarfeed_timeout_ms", 800, {.label = "HTTP timeout", .unit = "ms", .min = 50, .max = 5000, .step = 50, .advanced = true}};
const Setting log{"radarfeed_log", false, {.label = "Log track suggestion queries", .debug = true}};
}  // namespace opt

static volatile bool g_on = true;

namespace {

const Addr A_tsVtable{"__ZTVN2db15TrackSuggestionE", 0x10};
const Offset V_tsSearch{0x08, "__ZTVN2db15TrackSuggestionE",
    "vt:__ZNK2db15TrackSuggestion6searchERKNS_12RowDataTrackERKN4juce10OwnedArrayIS1_NS4_20DummyCriticalSectionEEERS7_b8MusicKey", 0};
const Offset O_tsType{0x28,
    "__ZNK2db15TrackSuggestion6searchERKNS_12RowDataTrackERKN4juce10OwnedArrayIS1_NS4_20DummyCriticalSectionEEERS7_b8MusicKey",
    "ldr x23", 0};

const Addr A_dbHolder{"SingletonHolder<DatabaseIF>", [] {
    return singleton("__ZN11DetailColorC2Ev",
                     "__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv");
}};
const Addr A_dbGet{"__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv"};
const Addr A_getRow{"__ZN2db10DatabaseIF15getRowDataTrackEjRNS_12RowDataTrackENS_12_browse_typeEl"};
const Addr A_isCollectionSong{"__ZN2db10DatabaseIF16isCollectionSongERKN4juce6StringERNS_12RowDataTrackE"};
const Addr A_rowCtor{"__ZN2db12RowDataTrackC2Ev"};
const Addr A_rowDtor{"__ZN2db12RowDataTrackD2Ev"};
const Addr A_ownedClear{"__ZN4juce10OwnedArrayIN2db12RowDataTrackENS_20DummyCriticalSectionEE10clearQuickEb"};
#ifdef _WIN32
const Addr A_opNew{"__Znwm"};
const Addr A_rowCopyCtor{"__ZN2db12RowDataTrackC2ERKS0_"};
const Addr A_ownedGrow{"__ZN4juce9ArrayBaseIPN2db12RowDataTrackENS_20DummyCriticalSectionEE16setAllocatedSizeEi"};
#else
const Addr A_rowCopy{"__ZN4juce19createCopyIfNotNullIN2db12RowDataTrackEEEPT_PKS3_"};
const Addr A_ownedAdd{"__ZN4juce10OwnedArrayIN2db12RowDataTrackENS_20DummyCriticalSectionEE3addEPS2_"};
#endif
const Addr A_searchHolder{"SingletonHolder<AsyncRelatedTrackSearch>", [] {
    return singleton("__ZNK2db15TrackSuggestion11searchCloudERKNS_12RowDataTrackERN4juce10OwnedArrayIS1_NS4_20DummyCriticalSectionEEE",
                     "__ZN4juce15SingletonHolderIN2db23AsyncRelatedTrackSearchENS_15CriticalSectionELb1EE3getEv");
}};
const Addr A_searchGet{"__ZN4juce15SingletonHolderIN2db23AsyncRelatedTrackSearchENS_15CriticalSectionELb1EE3getEv"};
const Addr A_updateStatus{"__ZN2db23AsyncRelatedTrackSearch23updateTargetTrackStatusERKN4juce6StringE"};

const Offset O_rowId{0x8, "__ZNK2db12RowDataTrack5refIDEv", "add x0", 0};
#ifdef _WIN32
constexpr size_t S_rowDataTrackAlloc = 0x4e0;  // verified sizeof(db::RowDataTrack) on macOS & Windows
#endif
constexpr size_t S_rowDataTrack = 0x520;       // stack scratch headroom

using SearchFn = bool (*)(const void* self, const void* seed, const void* candidates, void* outResults, bool flag, const void* musicKey);
SearchFn g_origSearch = nullptr;

// ---- minimal JSON parsing (array of strings/ints, or object mapping key -> array) -----------------------------

struct SuggestionItem {
    uint32_t id = 0;      // non-zero if numeric track ContentID
    std::string path;     // non-empty if file path (or non-numeric string)
};

void skipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (unsigned char)s[i] <= ' ') ++i;
}

bool parseJsonString(const std::string& s, size_t& i, std::string& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"') return true;
        if (c == '\\' && i < s.size()) {
            char e = s[i++];
            switch (e) {
                case '"': case '\\': case '/': out.push_back(e); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u':
                    if (i + 4 <= s.size()) {
                        unsigned cp = (unsigned)strtoul(s.substr(i, 4).c_str(), nullptr, 16);
                        i += 4;
                        if (cp < 0x80) out.push_back((char)cp);
                        else if (cp < 0x800) {
                            out.push_back((char)(0xC0 | (cp >> 6)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back((char)(0xE0 | (cp >> 12)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                    }
                    break;
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

bool parseJsonItem(const std::string& s, size_t& i, SuggestionItem& item) {
    skipWs(s, i);
    if (i >= s.size()) return false;
    if (s[i] == '"') {
        std::string str;
        if (!parseJsonString(s, i, str)) return false;
        if (!str.empty() && std::all_of(str.begin(), str.end(), [](unsigned char c) { return std::isdigit(c); })) {
            item.id = (uint32_t)strtoul(str.c_str(), nullptr, 10);
        } else {
            item.path = std::move(str);
        }
        return true;
    }
    if (std::isdigit((unsigned char)s[i])) {
        size_t start = i;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
        item.id = (uint32_t)strtoul(s.substr(start, i - start).c_str(), nullptr, 10);
        return item.id != 0;
    }
    if (s[i] == '{') {
        // Accept {"id": 123} or {"path": "/..."} objects inside arrays too
        ++i;
        int depth = 1;
        while (i < s.size() && depth > 0) {
            skipWs(s, i);
            if (i >= s.size()) break;
            if (s[i] == '}') { ++i; --depth; break; }
            if (s[i] == ',') { ++i; continue; }
            std::string k;
            if (!parseJsonString(s, i, k)) return false;
            skipWs(s, i);
            if (i >= s.size() || s[i] != ':') return false;
            ++i;
            skipWs(s, i);
            if (k == "id" || k == "track_id" || k == "content_id") {
                SuggestionItem tmp;
                if (parseJsonItem(s, i, tmp) && tmp.id) item.id = tmp.id;
            } else if (k == "path" || k == "file") {
                std::string p;
                if (parseJsonString(s, i, p)) item.path = std::move(p);
            } else {
                // Skip unknown value
                if (s[i] == '"') { std::string dummy; parseJsonString(s, i, dummy); }
                else if (s[i] == '{' || s[i] == '[') {
                    char open = s[i], close = open == '{' ? '}' : ']';
                    int d = 1; ++i;
                    while (i < s.size() && d > 0) {
                        if (s[i] == '"') { std::string dummy; parseJsonString(s, i, dummy); continue; }
                        if (s[i] == open) ++d; else if (s[i] == close) --d;
                        ++i;
                    }
                } else {
                    while (i < s.size() && s[i] != ',' && s[i] != '}') ++i;
                }
            }
        }
        return item.id != 0 || !item.path.empty();
    }
    return false;
}

bool parseJsonArray(const std::string& s, size_t& i, std::vector<SuggestionItem>& out) {
    skipWs(s, i);
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        skipWs(s, i);
        if (i < s.size() && s[i] == ']') { ++i; return true; }
        SuggestionItem item;
        if (!parseJsonItem(s, i, item)) return false;
        out.push_back(std::move(item));
        skipWs(s, i);
        if (i < s.size() && s[i] == ',') { ++i; continue; }
        if (i < s.size() && s[i] == ']') { ++i; return true; }
        return false;
    }
    return false;
}

bool parseSuggestionResponse(const std::string& body, std::vector<SuggestionItem>& out) {
    size_t i = 0;
    skipWs(body, i);
    if (i >= body.size()) return false;
    if (body[i] == '[') return parseJsonArray(body, i, out);
    if (body[i] == '{') {
        ++i;
        while (i < body.size()) {
            skipWs(body, i);
            if (i < body.size() && body[i] == '}') return false;
            if (i < body.size() && body[i] == ',') { ++i; continue; }
            std::string k;
            if (!parseJsonString(body, i, k)) return false;
            skipWs(body, i);
            if (i >= body.size() || body[i] != ':') return false;
            ++i;
            skipWs(body, i);
            if ((k == "tracks" || k == "suggestions" || k == "ids") && i < body.size() && body[i] == '[') {
                return parseJsonArray(body, i, out);
            }
            if (body[i] == '"') { std::string dummy; parseJsonString(body, i, dummy); }
            else if (body[i] == '{' || body[i] == '[') {
                char open = body[i], close = open == '{' ? '}' : ']';
                int d = 1; ++i;
                while (i < body.size() && d > 0) {
                    if (body[i] == '"') { std::string dummy; parseJsonString(body, i, dummy); continue; }
                    if (body[i] == open) ++d; else if (body[i] == close) --d;
                    ++i;
                }
            } else {
                while (i < body.size() && body[i] != ',' && body[i] != '}') ++i;
            }
        }
    }
    return false;
}

// ---- file feed cache (auto-reloaded on mtime change) ---------------------------------------------------------

std::mutex g_fileMu;
std::string g_loadedPath;
int64_t g_loadedMtime = 0;
std::unordered_map<std::string, std::vector<SuggestionItem>> g_fileMap;

void reloadFileIfNeeded(const std::string& path) {
    std::error_code ec;
    auto ftime = std::filesystem::last_write_time(plat::fsPath(path), ec);
    if (ec) {
        std::lock_guard<std::mutex> l(g_fileMu);
        if (!g_fileMap.empty() && g_loadedPath == path) {
            g_fileMap.clear();
            g_loadedMtime = 0;
        }
        return;
    }
    int64_t mtime = (int64_t)ftime.time_since_epoch().count();
    {
        std::lock_guard<std::mutex> l(g_fileMu);
        if (g_loadedPath == path && g_loadedMtime == mtime) return;
    }
    std::ifstream in(plat::fsPath(path));
    if (!in) return;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text.erase(0, 3);
    }

    std::unordered_map<std::string, std::vector<SuggestionItem>> parsed;
    size_t i = 0;
    skipWs(text, i);
    if (i < text.size() && text[i] == '{') {
        ++i;
        while (i < text.size()) {
            skipWs(text, i);
            if (i >= text.size() || text[i] == '}') break;
            if (text[i] == ',') { ++i; continue; }
            std::string key;
            if (!parseJsonString(text, i, key)) break;
            skipWs(text, i);
            if (i >= text.size() || text[i] != ':') break;
            ++i;
            std::vector<SuggestionItem> arr;
            if (!parseJsonArray(text, i, arr)) break;
            parsed[std::move(key)] = std::move(arr);
        }
    }
    std::lock_guard<std::mutex> l(g_fileMu);
    g_loadedPath = path;
    g_loadedMtime = mtime;
    g_fileMap = std::move(parsed);
    if (opt::log.on()) logf("radarfeed: loaded %zu seed entries from %s", g_fileMap.size(), path.c_str());
}

bool queryFileFeed(uint32_t seedId, const std::string& seedPath, std::vector<SuggestionItem>& out) {
    std::string path = opt::file.text();
    if (path.empty()) path = plat::configDir() + "/radar-suggestions.json";
    reloadFileIfNeeded(path);
    std::lock_guard<std::mutex> l(g_fileMu);
    if (g_fileMap.empty()) return false;
    std::string idKey = std::to_string(seedId);
    if (auto it = g_fileMap.find(idKey); it != g_fileMap.end()) { out = it->second; return true; }
    if (!seedPath.empty()) {
        if (auto it = g_fileMap.find(seedPath); it != g_fileMap.end()) { out = it->second; return true; }
    }
    if (auto it = g_fileMap.find("*"); it != g_fileMap.end()) { out = it->second; return true; }
    return false;
}

// ---- lightweight loopback/HTTP GET client (zero deps, bounded timeout) ---------------------------------------

std::string urlEncode(const std::string& s) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3 / 2);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out.push_back((char)c);
        else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
    }
    return out;
}

#ifdef _WIN32
std::wstring toWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

bool httpGet(const std::string& fullUrl, int timeoutMs, std::string& body) {
    bool isHttps = fullUrl.rfind("https://", 0) == 0;
    if (!isHttps && fullUrl.rfind("http://", 0) != 0) return false;
    std::string rest = fullUrl.substr(isHttps ? 8 : 7);
    std::string hostPort, reqPath = "/";
    if (auto sl = rest.find('/'); sl != std::string::npos) {
        hostPort = rest.substr(0, sl);
        reqPath = rest.substr(sl);
    } else {
        hostPort = rest;
    }
    std::string host = hostPort;
    INTERNET_PORT port = isHttps ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    if (auto col = hostPort.rfind(':'); col != std::string::npos) {
        host = hostPort.substr(0, col);
        unsigned long p = strtoul(hostPort.substr(col + 1).c_str(), nullptr, 10);
        if (p > 0 && p <= 65535) port = (INTERNET_PORT)p;
    }
    if (host.empty()) return false;

    HINTERNET hSess = WinHttpOpen(L"platendoos/radarfeed", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    std::wstring wHost = toWide(host), wPath = toWide(reqPath);
    HINTERNET hConn = WinHttpConnect(hSess, wHost.c_str(), port, 0);
    HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, L"GET", wPath.c_str(), nullptr,
                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                isHttps ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    bool ok = false;
    if (hReq && WinHttpSendRequest(hReq, L"Accept: application/json\r\n", (DWORD)-1L,
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
             && WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX) && status == 200) {
            body.clear();
            char buf[4096];
            DWORD avail = 0;
            while (body.size() < 2 * 1024 * 1024 && WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                DWORD want = (DWORD)std::min<size_t>(avail, sizeof(buf));
                DWORD got = 0;
                if (!WinHttpReadData(hReq, buf, want, &got) || got == 0) break;
                body.append(buf, got);
            }
            ok = true;
        }
    }
    if (hReq) WinHttpCloseHandle(hReq);
    if (hConn) WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return ok;
}
#else
bool httpGet(const std::string& fullUrl, int timeoutMs, std::string& body) {
    if (fullUrl.rfind("http://", 0) != 0) return false;
    std::string rest = fullUrl.substr(7);
    std::string hostPort, reqPath = "/";
    if (auto sl = rest.find('/'); sl != std::string::npos) {
        hostPort = rest.substr(0, sl);
        reqPath = rest.substr(sl);
    } else {
        hostPort = rest;
    }
    std::string host = hostPort, port = "80";
    if (auto col = hostPort.rfind(':'); col != std::string::npos) {
        host = hostPort.substr(0, col);
        port = hostPort.substr(col + 1);
    }
    if (host.empty()) return false;

    struct addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) return false;

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) { freeaddrinfo(res); return false; }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    auto remainingMs = [&]() -> int {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        return ms > 0 ? (int)ms : 0;
    };

    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (rc < 0 && errno != EINPROGRESS) { close(fd); return false; }
    if (rc < 0) {
        struct pollfd pfd{fd, POLLOUT, 0};
        if (poll(&pfd, 1, remainingMs()) <= 0) { close(fd); return false; }
        int err = 0; socklen_t len = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) { close(fd); return false; }
    }

    std::string req = "GET " + reqPath + " HTTP/1.1\r\nHost: " + hostPort +
                      "\r\nConnection: close\r\nAccept: application/json\r\n\r\n";
    size_t sent = 0;
    while (sent < req.size()) {
        int rem = remainingMs();
        if (rem <= 0) { close(fd); return false; }
        struct pollfd pfd{fd, POLLOUT, 0};
        if (poll(&pfd, 1, rem) <= 0) { close(fd); return false; }
        ssize_t n = send(fd, req.data() + sent, req.size() - sent, 0);
        if (n <= 0) { close(fd); return false; }
        sent += (size_t)n;
    }

    std::string raw;
    char buf[4096];
    while (raw.size() < 2 * 1024 * 1024) {
        int rem = remainingMs();
        if (rem <= 0) break;
        struct pollfd pfd{fd, POLLIN, 0};
        int pr = poll(&pfd, 1, rem);
        if (pr <= 0) break;
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, (size_t)n);
    }
    close(fd);

    auto sep = raw.find("\r\n\r\n");
    if (sep == std::string::npos) return false;
    if (raw.find(" 200 ") == std::string::npos || raw.find(" 200 ") > sep) return false;
    body = raw.substr(sep + 4);
    // Handle chunked transfer encoding if server sent it
    if (raw.substr(0, sep).find("chunked") != std::string::npos) {
        std::string decoded;
        size_t p = 0;
        while (p < body.size()) {
            auto cr = body.find("\r\n", p);
            if (cr == std::string::npos) break;
            size_t chunkLen = strtoul(body.substr(p, cr - p).c_str(), nullptr, 16);
            if (chunkLen == 0) break;
            p = cr + 2;
            if (p + chunkLen > body.size()) break;
            decoded.append(body, p, chunkLen);
            p += chunkLen + 2;
        }
        body = std::move(decoded);
    }
    return true;
}
#endif

bool queryHttpFeed(uint32_t seedId, const std::string& title, const std::string& artist,
                   const std::string& path, std::vector<SuggestionItem>& out) {
    std::string base = opt::url.text();
    if (base.empty()) return false;
    char sep = base.find('?') == std::string::npos ? '?' : '&';
    std::string full = base + sep + "id=" + std::to_string(seedId) +
                       "&title=" + urlEncode(title) +
                       "&artist=" + urlEncode(artist) +
                       "&path=" + urlEncode(path);
    int ms = std::clamp(opt::timeoutMs.integer(), 50, 5000);
    std::string body;
    if (!httpGet(full, ms, body)) return false;
    return parseSuggestionResponse(body, out);
}

// ---- TrackSuggestion::search vtable hook ---------------------------------------------------------------------

bool hookSearch(const void* self, const void* seed, const void* candidates, void* outResults, bool flag, const void* musicKey) {
    if (!g_on || !self || !seed || !outResults)
        return g_origSearch(self, seed, candidates, outResults, flag, musicKey);

    int type = *(const int*)((const char*)self + O_tsType);
    // SuggestionType: 3 = Collection Radar (searchLocal), 4 = Streaming Radar (searchCloud).
    bool wantStreamingOnly = opt::target.text() != "all";
    if (wantStreamingOnly ? (type != 4) : (type != 3 && type != 4))
        return g_origSearch(self, seed, candidates, outResults, flag, musicKey);

    uint32_t seedId = *(const uint32_t*)((const char*)seed + O_rowId);
    std::string title = trackTitle((const char*)seed);
    std::string artist = trackArtist((const char*)seed);
    const char* rawPath = trackPath((const char*)seed);
    std::string path = rawPath ? rawPath : "";

    std::vector<SuggestionItem> items;
    bool got = queryHttpFeed(seedId, title, artist, path, items);
    if (!got) got = queryFileFeed(seedId, path, items);
    if (!got) return g_origSearch(self, seed, candidates, outResults, flag, musicKey);

#ifdef _WIN32
    void* db = at<void* (*)()>(A_dbGet)();
#else
    void* db = at<void* (*)(uintptr_t)>(A_dbGet)(A_dbHolder + g_slide);
#endif
    if (!db) return g_origSearch(self, seed, candidates, outResults, flag, musicKey);

    // Clear status message (same as TrackSuggestion::searchCloud) and populate outResults in exact ranked order.
    if (A_searchHolder && A_searchGet && A_updateStatus) {
#ifdef _WIN32
        void* mgr = at<void* (*)()>(A_searchGet)();
#else
        void* mgr = at<void* (*)(uintptr_t)>(A_searchGet)(A_searchHolder + g_slide);
#endif
        if (mgr) {
            JStr empty("");
            at<void (*)(void*, const JStr*)>(A_updateStatus)(mgr, &empty);
        }
    }
#ifdef _WIN32
    at<void (*)(void*)>(A_ownedClear)(outResults);
#else
    at<void (*)(void*, bool)>(A_ownedClear)(outResults, true);
#endif

    alignas(16) uint8_t rowBuf[S_rowDataTrack];
    int added = 0;
    for (const auto& item : items) {
        memset(rowBuf, 0, sizeof(rowBuf));
        at<void (*)(void*)>(A_rowCtor)(rowBuf);
        bool ok = false;
        if (item.id != 0) {
            // browseType = 1 (local collection), device = 0
            ok = at<bool (*)(void*, uint32_t, void*, int, long)>(A_getRow)(db, item.id, rowBuf, 1, 0);
        } else if (!item.path.empty()) {
            JStr jpath(item.path.c_str());
            ok = at<bool (*)(void*, const JStr*, void*)>(A_isCollectionSong)(db, &jpath, rowBuf);
        }
        if (ok) {
#ifdef _WIN32
            // Allocate from rekordbox.exe's own CRT heap and append to OwnedArray<RowDataTrack>.
            if (void* copy = at<void* (*)(size_t)>(A_opNew)(S_rowDataTrackAlloc)) {
                at<void (*)(void*, const void*)>(A_rowCopyCtor)(copy, rowBuf);
                struct WinOwnedArray { void** data; int allocated; int numUsed; };
                auto* arr = (WinOwnedArray*)outResults;
                int need = arr->numUsed + 1;
                if (need > arr->allocated) {
                    int cap = (need + need / 2 + 8) & ~7;
                    at<void (*)(void*, int)>(A_ownedGrow)(outResults, cap);
                }
                arr->data[arr->numUsed++] = copy;
                ++added;
            }
#else
            if (void* copy = at<void* (*)(const void*)>(A_rowCopy)(rowBuf)) {
                at<void* (*)(void*, void*)>(A_ownedAdd)(outResults, copy);
                ++added;
            }
#endif
        }
        at<void (*)(void*)>(A_rowDtor)(rowBuf);
    }

    if (opt::log.on()) {
        logf("radarfeed: type=%d seed=%u (\"%s\" - \"%s\") -> %d/%zu tracks injected",
             type, seedId, artist.c_str(), title.c_str(), added, items.size());
    }
    return true;
}

}  // namespace

static void init() {
    void** slot = (void**)(A_tsVtable + g_slide + V_tsSearch);
    g_origSearch = (SearchFn)patchSlot(slot, (void*)hookSearch);
    if (g_origSearch) {
        logf("radarfeed: hooked TrackSuggestion::search (Streaming Radar custom feed ready)");
    } else {
        logf("radarfeed: failed to patch TrackSuggestion vtable");
    }
}

RBM_MOD({.name = "radarfeed", .init = init, .enabled = &g_on,
         .title = "Custom Streaming Radar feed",
         .about = "Populates the Streaming Radar panel with your own ranked collection tracks from a local HTTP server or JSON file.",
         .area = "lists", .order = 55, .live = true});
