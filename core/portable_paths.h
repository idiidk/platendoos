// A portable platendoos (the patcher's portable copy, for a USB stick) and the full paths in its settings.
//
// Moved: rekordbox writes full paths into its settings at its first start (its library's folder, the recordings',
// the sampler's...), so they name the drive and folder the copy was in then. When it has moved since (another drive
// letter or volume name on another computer, a renamed folder), they are changed to where it is now, before
// rekordbox starts and reads them; else rekordbox would look for its library where the copy used to be (or make a
// new, empty one). Where that was comes from rekordbox's own masterDbDirectory (<data>/<library folder>/rekordbox,
// as the portable copy gave it), so nothing of ours has to remember a path (followMove: tools/win/launcher.cpp and
// core/plat_mac.mm portableStart).
//
// Taken along: a copy that starts with this computer's rekordbox library and settings (the patcher's option) gets
// the same change once, when it is made: this computer's folders become the copy's (swapPaths, from the patcher).
//
// First start: rekordbox's first start for a user on a computer sets up its licence store with an administrator's
// rights (its rbinit helper; macOS asks for an administrator's password in the middle of the start, Windows asks
// through UAC), and then writes a mark into activations.xml in its settings folder, next to its login. A portable
// copy has its own settings folder, without that mark.
//  - macOS: the store is the Mac's, outside any home folder. The mark alone (nothing of the login) is copied from
//    the Mac's own rekordbox before each start, and taken out again on a Mac that has neither it nor this copy's
//    own first start behind it (firstStart).
//  - Windows: the store is in ProgramData, which a copy has of its own in data\, and there rekordbox makes it by
//    itself without rbinit (the folder is the copy's: no administrator needed). rbinit would only ask for an
//    administrator and set up the PC's own store, which the copy never reads. So a copy has the mark from its
//    first start on (firstStartDone). Run under Wine (rekordbox 7.2.20, 2026-12-14); not on a PC.
//
// Login: rekordbox's account login is a handful of small files in its settings folder (kLoginFiles) and a few
// values of rekordbox3.settings (loginValue). None of them is tied to the computer (rekordbox wraps them with keys
// that are in its code), so a copy that has them starts logged in on any computer. The patcher puts this
// computer's in a copy when asked to (takeLogin); a copy never takes one from the computer it is started on. A
// stick with both a Mac and a Windows copy has one data folder with a settings folder for each: the one without a
// login takes the other's at its start (shareLogin); one that was logged out in rekordbox takes the other's out.
// A copy made again without the login has none left (dropLogin). The first-start mark above is in one of those
// files and is each computer's own, so it never goes along.
//
// The computer's own settings: which audio device rekordbox plays through, its routing and buffer, and where its
// window is, belong to the computer rather than to the stick. They are kept for each computer the copy has run
// on, and a computer's first set comes from the rekordbox installed there (computerSettings).
//
// Header only, plain C++ (the Windows launcher is built without the rest of core).
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#pragma comment(lib, "advapi32.lib")
#elif defined(__APPLE__)
#include <unistd.h>
#include <uuid/uuid.h>
#endif

namespace rbm::portable {

inline std::string u8(const std::filesystem::path& p) {
    auto s = p.u8string();
    std::string out(s.begin(), s.end());
    for (char& c : out) if (c == '\\') c = '/';
    return out;
}

inline bool sameText(const std::string& a, const std::string& b) {  // (ASCII case: drive letters)
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return false;
    return true;
}

// Where rekordbox keeps things in the folder it has as its home (a portable copy's data folder).
struct Layout {
    const char* settings;  // Pioneer's settings folder: rekordbox6/rekordbox3.settings is in it
    const char* library;   // Pioneer's library folder: rekordbox/master.db is in it (masterDbDirectory names <library>/rekordbox)
    const char* mods;      // the mods' folder (config.txt)
};
inline constexpr Layout kMac{"Library/Application Support/Pioneer", "Library/Pioneer", "Library/Application Support/rekordbox-mods"};
inline constexpr Layout kWindows{"AppData/Roaming/Pioneer", "AppData/Roaming/Pioneer", "AppData/Roaming/rekordbox-mods"};

inline bool readText(const std::filesystem::path& p, std::string* out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// (written next to the file and moved over it: never half a file)
inline bool writeText(const std::filesystem::path& p, const std::string& text) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path tmp = p;
    tmp += ".platendoos-new";
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        o.write(text.data(), (std::streamsize)text.size());
        if (!o) {
            o.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, p, ec);
    bool ok = !ec;
    if (!ok) fs::remove(tmp, ec);  // (clears ec)
    return ok;
}

// A folder's files moved into another that exists (on the same drive), those it doesn't have yet: nothing there
// is replaced.
inline std::error_code addMissing(const std::filesystem::path& from, const std::filesystem::path& to) {
    namespace fs = std::filesystem;
    std::error_code ec, none;
    std::vector<fs::path> files;  // (listed first: moving while listing would skip some)
    for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (!it->is_directory(none)) files.push_back(it->path());
    for (const fs::path& f : files) {
        fs::path d = to / f.lexically_relative(from);
        if (ec || fs::exists(d, none)) continue;
        fs::create_directories(d.parent_path(), ec);
        if (!ec) fs::rename(f, d, ec);
    }
    return ec;
}

// rekordbox's settings are JUCE's XML: a character outside its plain set is written as &#<code point>; (a home
// folder with an accent in its name), and & " < > by name.
inline void appendUtf8(std::string& out, unsigned long c) {
    if (c < 0x80) out += (char)c;
    else if (c < 0x800) out += (char)(0xC0 | (c >> 6)), out += (char)(0x80 | (c & 0x3F));
    else if (c < 0x10000) out += (char)(0xE0 | (c >> 12)), out += (char)(0x80 | ((c >> 6) & 0x3F)), out += (char)(0x80 | (c & 0x3F));
    else out += (char)(0xF0 | (c >> 18)), out += (char)(0x80 | ((c >> 12) & 0x3F)), out += (char)(0x80 | ((c >> 6) & 0x3F)), out += (char)(0x80 | (c & 0x3F));
}
inline std::string xmlPlain(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        size_t end = s[i] == '&' ? s.find(';', i) : std::string::npos;
        if (end == std::string::npos || end - i > 10) {
            out += s[i++];
            continue;
        }
        std::string name = s.substr(i + 1, end - i - 1);
        if (name == "amp") out += '&';
        else if (name == "quot") out += '"';
        else if (name == "apos") out += '\'';
        else if (name == "lt") out += '<';
        else if (name == "gt") out += '>';
        else if (name.size() > 1 && name[0] == '#') appendUtf8(out, name[1] == 'x' ? strtoul(name.c_str() + 2, nullptr, 16) : strtoul(name.c_str() + 1, nullptr, 10));
        else {
            out += s[i++];
            continue;
        }
        i = end + 1;
    }
    return out;
}
inline std::string xmlEscaped(const std::string& s) {
    static const std::string plain = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,;:-()_+=?!$#@[]/|*%~{}'\\";
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char b = (unsigned char)s[i];
        int len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
        if (i + len > s.size()) len = 1;
        unsigned long c = len == 1 ? b : b & (0xFF >> (len + 1));
        for (int k = 1; k < len; k++) c = (c << 6) | ((unsigned char)s[i + k] & 0x3F);
        i += len;
        if (c < 0x80 && plain.find((char)c) != std::string::npos) out += (char)c;
        else if (c == '&') out += "&amp;";
        else if (c == '"') out += "&quot;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else out += "&#" + std::to_string(c) + ";";
    }
    return out;
}

// The folder rekordbox's library is in, as its settings file says (/ between the folders; "" without one).
inline std::string masterDbDir(const std::filesystem::path& settingsFile) {
    std::string text;
    if (!readText(settingsFile, &text)) return "";
    const std::string key = "name=\"masterDbDirectory\" val=\"";
    size_t a = text.find(key);
    if (a == std::string::npos) return "";
    a += key.size();
    std::string dir = xmlPlain(text.substr(a, text.find('"', a) - a));
    for (char& c : dir) if (c == '\\') c = '/';
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    return dir;
}

// The files full paths are kept in: rekordbox's settings (small text files in its two folders; not the analysis
// files of its library's share folder, thousands of them) and the mods' config.
inline std::vector<std::filesystem::path> textFiles(const std::filesystem::path& data, const Layout& l) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> files{data / fs::path(l.mods) / "config.txt"};
    std::vector<fs::path> dirs{data / fs::path(l.settings)};
    if (std::string(l.library) != l.settings) dirs.push_back(data / fs::path(l.library));
    for (const fs::path& dir : dirs) {
        ec.clear();
        for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code st;
            if (it->is_directory(st)) {
                if (it->path().filename() == "share") it.disable_recursion_pending();
                continue;
            }
            if (st) continue;
            std::string name = u8(it->path().filename());
            if (name.rfind("._", 0) == 0) continue;  // AppleDouble resource fork on FAT32/exFAT
            std::string ext = u8(it->path().extension());
            for (char& c : ext) c = (char)tolower((unsigned char)c);
            if (it->is_regular_file(st) && !st) {
                auto sz = it->file_size(st);
                if (!st && sz < (8u << 20) && (ext == ".settings" || ext == ".xml" || ext == ".json" || ext == ".txt"))
                    files.push_back(it->path());
            }
        }
    }
    return files;
}

// Changes the folders of fromTo (full paths, / between the folders; the first that fits wins, so a folder inside
// another one goes first) in those files, escaping per file kind (.settings/.xml as JUCE XML, .json with \ and "
// escaped, .txt as raw UTF-8). Whole folder names only, and only at the start of a path. One pass over each file:
// what was put in is never changed again (a copy made inside the home folder it takes its paths from).
inline void swapPaths(const std::vector<std::filesystem::path>& files, const std::vector<std::pair<std::string, std::string>>& fromTo) {
    namespace fs = std::filesystem;
    auto with = [](const std::string& p, const char* sep) {
        std::string out;
        for (char c : p) c == '/' ? out += sep : out += c;
        return out;
    };
    auto jsonEscaped = [](const std::string& s) {
        std::string out;
        for (char c : s) {
            if (c == '\\' || c == '"') out += '\\';
            out += c;
        }
        return out;
    };
    std::vector<std::pair<std::string, std::string>> xmlSwaps, jsonSwaps, txtSwaps;
    for (auto& [from, to] : fromTo) {
        if (from.empty() || sameText(from, to)) continue;
        for (const char* sep : {"/", "\\"}) {
            std::string rawFrom = with(from, sep), rawTo = with(to, sep);
            std::string escFrom = xmlEscaped(rawFrom), escTo = xmlEscaped(rawTo);
            if (escFrom != rawFrom) xmlSwaps.push_back({escFrom, escTo});
            xmlSwaps.push_back({rawFrom, escTo});
            jsonSwaps.push_back({jsonEscaped(rawFrom), jsonEscaped(rawTo)});
            txtSwaps.push_back({rawFrom, rawTo});
        }
    }
    if (txtSwaps.empty()) return;
    auto lower = [](char c) { return (char)tolower((unsigned char)c); };
    for (const fs::path& f : files) {
        std::string s, out;
        if (!readText(f, &s)) continue;
        std::string ext = u8(f.extension());
        for (char& c : ext) c = lower(c);
        const auto& swaps = (ext == ".settings" || ext == ".xml") ? xmlSwaps : ext == ".json" ? jsonSwaps : txtSwaps;
        bool changed = false;
        for (size_t i = 0; i < s.size();) {
            const std::pair<std::string, std::string>* hit = nullptr;
            // (not in the middle of a longer path or name: /Volumes/x/Users/me is not /Users/me)
            char before = i ? s[i - 1] : '"';
            if (!isalnum((unsigned char)before) && before != '.' && before != '_' && before != '-' && !((unsigned char)before & 0x80))
                for (auto& sw : swaps) {
                    const std::string& from = sw.first;
                    if (lower(s[i]) != lower(from[0]) || s.size() - i < from.size()) continue;
                    size_t k = 1;
                    while (k < from.size() && lower(s[i + k]) == lower(from[k])) k++;
                    if (k < from.size()) continue;
                    char next = i + from.size() < s.size() ? s[i + from.size()] : '"';
                    if (next != '/' && next != '\\' && next != '"' && next != '<' && next != '\r' && next != '\n') continue;
                    hit = &sw;
                    break;
                }
            if (!hit) {
                out += s[i++];
                continue;
            }
            out += hit->second;
            i += hit->first.size();
            changed = true;
        }
        if (changed) writeText(f, out);
    }
}

// data: the portable copy's data folder now.
inline void followMove(const std::filesystem::path& data, const Layout& l) {
    std::string was = masterDbDir(data / std::filesystem::path(l.settings) / "rekordbox6" / "rekordbox3.settings");
    std::string tail = "/" + std::string(l.library) + "/rekordbox";
    if (was.size() <= tail.size() || !sameText(was.substr(was.size() - tail.size()), tail)) return;  // (moved by hand: left alone)
    was.resize(was.size() - tail.size());
    std::string now = u8(data);
    if (sameText(was, now)) return;
    swapPaths(textFiles(data, l), {{was, now}});
}

// Something that names a computer, as a short text that says nothing about it (FNV-1a of machine; "" for "").
inline std::string computerId(const std::string& machine) {
    if (machine.empty()) return "";
    unsigned long long h = 1469598103934665603ull;
    for (unsigned char c : machine) h = (h ^ c) * 1099511628211ull;
    char hex[17];
    snprintf(hex, sizeof hex, "%016llx", h);
    return hex;
}

// Something that names this computer, the same at every start on it ("" when the system doesn't say): the
// hardware's identifier on a Mac, Windows' machine identifier on a PC. PLATENDOOS_COMPUTER: that text instead (tests:
// a pretend other computer).
inline std::string thisComputer() {
    if (const char* e = getenv("PLATENDOOS_COMPUTER")) return e;
#ifdef _WIN32
    wchar_t buf[256];
    DWORD size = sizeof buf;
    std::wstring w;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf, &size) == ERROR_SUCCESS)
        w = buf;
    else if (size = 256, GetComputerNameW(buf, &size))
        w.assign(buf, size);
    std::string out;
    for (wchar_t c : w) out += (char)(c < 0x80 ? c : '?');
    return out;
#elif defined(__APPLE__)
    uuid_t host;
    uuid_string_t text = "";
    struct timespec wait = {1, 0};
    if (gethostuuid(host, &wait) == 0) uuid_unparse(host, text);
    return text;
#else
    return "";
#endif
}

// Pioneer's settings folder of this computer's own rekordbox: real, as the caller found it. A pretend other
// computer (PLATENDOOS_COMPUTER, tests) has no rekordbox, unless PLATENDOOS_COMPUTER_REKORDBOX names such a folder.
inline std::filesystem::path ownSettings(const std::filesystem::path& real) {
    if (!getenv("PLATENDOOS_COMPUTER")) return real;
    const char* e = getenv("PLATENDOOS_COMPUTER_REKORDBOX");
    return e ? std::filesystem::path(e) : std::filesystem::path();
}

// The "first start done" marks of an activations.xml: its <init_done .../> elements, as written.
inline std::vector<std::string> initMarks(const std::string& xml) {
    std::vector<std::string> out;
    for (size_t a = 0; (a = xml.find("<init_done", a)) != std::string::npos;) {
        size_t b = xml.find('>', a);
        if (b == std::string::npos) break;
        out.push_back(xml.substr(a, b + 1 - a));
        a = b + 1;
    }
    return out;
}

// An activations.xml (mine; "" for none yet) with these marks added. version: the <version .../> element for a new file.
inline std::string withInitMarks(std::string mine, const std::vector<std::string>& marks, const std::string& version = "") {
    std::string add;
    for (const std::string& m : marks) add += "  " + m + "\n";
    size_t end = mine.rfind("</activation_info>");
    if (end == std::string::npos)
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<activation_info>\n  " + (version.empty() ? std::string("<version value=\"6.0\"/>") : version) + "\n" + add + "</activation_info>\n";
    while (end && (mine[end - 1] == ' ' || mine[end - 1] == '\t')) end--;  // (the closing tag's own indent)
    mine.insert(end, add);
    return mine;
}

// Windows, before each start of a portable copy: the copy's activations.xml says rekordbox's first start is done,
// as rekordbox itself writes it (see the top of this file). Nothing when it says so already.
inline void firstStartDone(const std::filesystem::path& data, const Layout& l) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path file = data / fs::path(l.settings) / "rekordbox6" / "activations.xml";
    std::string mine;
    readText(file, &mine);
    if (!initMarks(mine).empty()) return;
    fs::create_directories(file.parent_path(), ec);
    writeText(file, withInitMarks(mine, {"<init_done feature=\"RB_ENTRY\" version=\"\"/>"}));
}

// macOS, before each start of a portable copy. own: Pioneer's settings folder of this computer's own rekordbox ("" when
// unknown), data: the copy's data folder, machine: something that names this computer (any text; "" when unknown).
//  - this computer's rekordbox has the mark and the copy hasn't: the copy gets it (rekordbox's first start was done
//    here, the copy needn't ask for an administrator again).
//  - this computer's rekordbox hasn't, the copy has, and the copy never started on this computer: the copy's is
//    taken out, so that rekordbox does its first start here as it would by itself (it writes the mark again).
// The computers the copy has started on are kept, one line each and not by name, in first-start.txt in the mods'
// folder of the copy.
inline void firstStart(const std::filesystem::path& own, const std::filesystem::path& data, const Layout& l, const std::string& machine) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path file = data / fs::path(l.settings) / "rekordbox6" / "activations.xml",
             note = data / fs::path(l.mods) / "first-start.txt",
             pendingFile = data / fs::path(l.mods) / "first-start-pending.txt";
    std::string theirs, mine, seen, pending, id = computerId(machine);
    if (!own.empty()) readText(own / "rekordbox6" / "activations.xml", &theirs);
    readText(file, &mine);
    readText(note, &seen);
    readText(pendingFile, &pending);
    while (!pending.empty() && (pending.back() == '\n' || pending.back() == '\r')) pending.pop_back();
    std::vector<std::string> here = initMarks(theirs), have = initMarks(mine);
    // If a previous start left out/stripped <init_done> for `pending` so rbinit could run, only promote `pending`
    // into first-start.txt if <init_done> is actually present now (rbinit succeeded rather than being cancelled).
    if (!pending.empty()) {
        if (!have.empty() && seen.find(pending) == std::string::npos) {
            fs::create_directories(note.parent_path(), ec);
            if (!seen.empty() && seen.back() != '\n') seen += '\n';
            seen += pending + "\n";
            writeText(note, seen);
        }
        fs::remove(pendingFile, ec);
    }
    bool known = id.empty() || seen.find(id) != std::string::npos;
    bool hasInit = !have.empty();
    if (!here.empty() && have.empty()) {
        size_t v = theirs.find("<version"), ve = v == std::string::npos ? v : theirs.find('>', v);
        fs::create_directories(file.parent_path(), ec);
        if (writeText(file, withInitMarks(mine, here, ve == std::string::npos ? "" : theirs.substr(v, ve + 1 - v)))) hasInit = true;
    } else if (here.empty() && !have.empty() && !known && !seen.empty()) {
        for (const std::string& m : have) {
            size_t a = mine.find(m), b = a + m.size();
            if (a == std::string::npos) continue;
            while (a && (mine[a - 1] == ' ' || mine[a - 1] == '\t')) a--;
            if (b < mine.size() && mine[b] == '\r') b++;
            if (b < mine.size() && mine[b] == '\n') b++;
            mine.erase(a, b - a);
        }
        if (writeText(file, mine)) hasInit = false;
    }
    if (!known) {
        fs::create_directories(note.parent_path(), ec);
        if (hasInit) {
            if (!seen.empty() && seen.back() != '\n') seen += '\n';
            writeText(note, seen + id + "\n");
        } else {
            writeText(pendingFile, id + "\n");
        }
    }
}

// ---- rekordbox's settings file -----------------------------------------------------------------------------------

// rekordbox's settings file is JUCE's PropertiesFile: <VALUE name="x" val="y"/> lines, or <VALUE name="x"> with
// XML inside and a closing </VALUE>, in <PROPERTIES>. The elements pick(name) says yes to, as written (each
// with its indent and line end), in the file's order; with rest, the file without them.
inline std::vector<std::pair<std::string, std::string>> settingsValues(const std::string& text, bool (*pick)(const std::string&), std::string* rest = nullptr) {
    std::vector<std::pair<std::string, std::string>> out;
    const std::string open = "<VALUE name=\"";
    size_t at = 0, copied = 0;
    if (rest) rest->clear();
    while ((at = text.find(open, at)) != std::string::npos) {
        size_t n = at + open.size(), q = text.find('"', n), gt = q == std::string::npos ? q : text.find('>', q);
        if (gt == std::string::npos) break;
        size_t end = gt + 1;
        if (text[gt - 1] != '/') {
            size_t close = text.find("</VALUE>", gt);
            if (close == std::string::npos) break;
            end = close + 8;
        }
        std::string name = xmlPlain(text.substr(n, q - n));
        if (!pick(name)) {
            at = end;
            continue;
        }
        size_t a = at;
        while (a > copied && (text[a - 1] == ' ' || text[a - 1] == '\t')) a--;
        if (end < text.size() && text[end] == '\r') end++;
        if (end < text.size() && text[end] == '\n') end++;
        out.push_back({name, text.substr(a, end - a)});
        if (rest) rest->append(text, copied, a - copied);
        copied = at = end;
    }
    if (rest) rest->append(text, copied, std::string::npos);
    return out;
}

// A settings file's text with these elements put in (before the end of <PROPERTIES>; a new file for "").
inline std::string withSettingsValues(std::string text, const std::vector<std::pair<std::string, std::string>>& values) {
    std::string add;
    for (auto& v : values) add += v.second;
    if (!add.empty() && add.back() != '\n') add += '\n';
    size_t end = text.rfind("</PROPERTIES>");
    if (end == std::string::npos) return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n<PROPERTIES>\n" + add + "</PROPERTIES>\n";
    while (end && (text[end - 1] == ' ' || text[end - 1] == '\t')) end--;
    text.insert(end, add);
    return text;
}

// Whether a settings file's text is all there (one cut off while it was written has no end: left alone).
inline bool settingsWhole(const std::string& text) { return text.find("</PROPERTIES>") != std::string::npos; }

inline constexpr const char* kSettingsFiles[] = {"rekordbox3.settings", "rekordbox3.backup.settings"};

// ---- the login ---------------------------------------------------------------------------------------------------

// rekordbox's account login in its settings folder (rekordbox6): the account (activations.xml), its tokens, and
// the profile file whose presence decides whether rekordbox shows its login window (djprofile.nxs).
inline constexpr const char* kLoginFiles[] = {"activations.xml", "rb_guser", "rb_rtkn", "rbtkn", "djprofile.nxs"};

inline bool loginFile(const std::string& name) {
    for (const char* n : kLoginFiles)
        if (name == n) return true;
    return false;
}

// The values of rekordbox3.settings that are a login: the account's name, address and cloud tokens, and the
// cloud storage services signed in to for Cloud Library Sync.
inline bool loginValue(const std::string& name) {
    auto starts = [&](const char* s) { return name.rfind(s, 0) == 0; };
    auto has = [&](const char* s) { return name.find(s) != std::string::npos; };
    if (starts("RekordboxToken") || name == "RekordboxRefreshToken" || name == "RekordboxEmailAddress") return true;
    if (name == "RekordboxID" || name == "RekordboxName" || name == "RekordboxDisplayName" || name == "RekordboxImageUrl") return true;
    if (starts("Dropbox") || starts("GoogleDrive") || starts("Inflyte"))
        return has("Token") || has("EmailAddress") || has("ImageUrl") || name == "DropboxID" || name == "GoogleDriveID" || name == "DropboxName" ||
               name == "GoogleDriveName" || name == "DropboxDisplayName" || name == "GoogleDriveDisplayName";
    return false;
}

inline bool hasLogin(const std::filesystem::path& rekordbox6) {
    std::error_code ec;
    return std::filesystem::exists(rekordbox6 / "djprofile.nxs", ec) && std::filesystem::exists(rekordbox6 / "activations.xml", ec);
}

// An activations.xml without its first-start marks (they are each computer's own: firstStart / firstStartDone).
inline std::string withoutInitMarks(std::string xml) {
    for (const std::string& m : initMarks(xml)) {
        size_t a = xml.find(m), b = a + m.size();
        if (a == std::string::npos) continue;
        while (a && (xml[a - 1] == ' ' || xml[a - 1] == '\t')) a--;
        if (b < xml.size() && xml[b] == '\r') b++;
        if (b < xml.size() && xml[b] == '\n') b++;
        xml.erase(a, b - a);
    }
    return xml;
}

// The login of one rekordbox settings folder (rekordbox6) put into another. A first-start mark the target has
// stays; the source's doesn't go along. false when a file couldn't be written (the target may then have part of
// it: rekordbox asks to log in again).
inline bool copyLogin(const std::filesystem::path& from, const std::filesystem::path& to) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!hasLogin(from)) return false;
    fs::create_directories(to, ec);
    bool ok = true;
    for (const char* name : kLoginFiles) {
        std::string text;
        if (!readText(from / name, &text)) {
            fs::remove(to / name, ec);  // (not half of two logins)
            continue;
        }
        if (std::string(name) == "activations.xml") {
            std::string mine;
            readText(to / name, &mine);
            std::vector<std::string> keep = initMarks(mine);
            text = withoutInitMarks(text);
            if (!keep.empty()) text = withInitMarks(text, keep);
        }
        ok = writeText(to / name, text) && ok;
    }
    // The part of it in rekordbox's settings file goes into a settings file the target has, in place of what that
    // had (without one, rekordbox makes that part again from the files).
    std::string src;
    readText(from / kSettingsFiles[0], &src);
    auto values = settingsValues(src, loginValue);
    for (const char* name : kSettingsFiles) {
        std::string text, rest;
        if (!readText(to / name, &text) || !settingsWhole(text)) continue;
        bool had = !settingsValues(text, loginValue, &rest).empty();
        if (had || !values.empty()) ok = writeText(to / name, withSettingsValues(rest, values)) && ok;
    }
    return ok;
}

// rekordbox's settings in a folder (rekordbox6) without the login values of its settings file.
inline void dropLoginValues(const std::filesystem::path& rekordbox6) {
    for (const char* name : kSettingsFiles) {
        std::string text, rest;
        if (readText(rekordbox6 / name, &text) && !settingsValues(text, loginValue, &rest).empty()) writeText(rekordbox6 / name, rest);
    }
}

// The login taken out of a rekordbox settings folder (rekordbox6); its first-start marks stay.
inline void removeLogin(const std::filesystem::path& rekordbox6) {
    std::error_code ec;
    for (const char* name : kLoginFiles) {
        std::string text;
        std::vector<std::string> marks;
        if (std::string(name) == "activations.xml" && readText(rekordbox6 / name, &text)) marks = initMarks(text);
        if (marks.empty()) std::filesystem::remove(rekordbox6 / name, ec);
        else writeText(rekordbox6 / name, withInitMarks("", marks));
    }
    dropLoginValues(rekordbox6);
}

// A copy's note that its half for a platform had a login at its last start (shareLogin).
inline std::filesystem::path loginNote(const std::filesystem::path& data, const Layout& l) { return data / std::filesystem::path(l.mods) / "login.txt"; }

// A copy without any login: both platforms' halves (rekordbox's account and streaming services' *Setting.txt /
// .beatport / .beatsource). Whether there was one.
inline bool dropLogin(const std::filesystem::path& data) {
    namespace fs = std::filesystem;
    std::error_code ec;
    bool was = false;
    const std::string tail = "Setting.txt";
    for (const Layout* l : {&kMac, &kWindows}) {
        fs::path folder = data / fs::path(l->settings) / "rekordbox6";
        was = hasLogin(folder) || was;
        if (fs::exists(folder, ec)) {
            removeLogin(folder);
            std::vector<fs::path> extra;
            std::error_code de;
            for (auto it = fs::directory_iterator(folder, de); !de && it != fs::directory_iterator(); it.increment(de)) {
                std::string name = u8(it->path().filename());
                bool isSetting = name.size() > tail.size() && sameText(name.substr(name.size() - tail.size()), tail);
                if (isSetting || sameText(name, ".beatport") || sameText(name, ".beatsource"))
                    extra.push_back(it->path());
            }
            for (const fs::path& p : extra) {
                std::error_code re;
                fs::remove_all(p, re);
                was = true;
            }
        }
        fs::remove(loginNote(data, *l), ec);
    }
    return was;
}

// Before each start of a portable copy: a stick that has a copy for the other platform too (its settings folder
// in the same data folder) and a login in only that one shares it with this one. A half that had a login at its
// last start and has none now was logged out in rekordbox: the other half's goes too, instead of coming back.
inline void shareLogin(const std::filesystem::path& data, const Layout& mine, const Layout& other) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path a = data / fs::path(mine.settings) / "rekordbox6", b = data / fs::path(other.settings) / "rekordbox6";
    fs::path note = loginNote(data, mine), otherNote = loginNote(data, other);
    auto had = [&] {
        fs::create_directories(note.parent_path(), ec);
        if (!fs::exists(note, ec)) writeText(note, "1\n");
    };
    if (hasLogin(a)) {
        if (fs::exists(otherNote, ec) && !hasLogin(b)) {  // the other platform logged out: propagate cleanly
            removeLogin(a);
            fs::remove(note, ec);
            fs::remove(otherNote, ec);
            return;
        }
        return had();
    }
    if (fs::exists(note, ec)) {
        if (fs::exists(b, ec)) removeLogin(b);
        fs::remove(note, ec);
        fs::remove(otherNote, ec);
    } else if (hasLogin(b) && copyLogin(b, a)) {
        had();
    }
}

// ---- the computer's own settings ---------------------------------------------------------------------------------

// The values of rekordbox3.settings that belong to the computer rather than to the copy: the audio device and its
// routing (audioDeviceManager, and one per mode and connected controller), its buffer, and the window's place.
inline bool computerValue(const std::string& name) {
    if (name.rfind("audioDeviceManager", 0) == 0) return true;
    for (const char* n : {"AudioBufferSize", "MixAsioDisable", "WindowPosX", "WindowPosY", "WindowWidth", "WindowHeight", "FullScreen"})
        if (name == n) return true;
    return false;
}

// What a set of values is, as one short text: to see whether a computer's own rekordbox changed its audio setup.
// The window's place is left out (moving that rekordbox's window is no reason to take its audio setup again), and
// so is the Date rekordbox stamps on a device's setup (it changes without the setup changing).
inline std::string valuesMark(const std::vector<std::pair<std::string, std::string>>& values) {
    std::string all;
    for (auto& v : values)
        if (v.first.rfind("audioDeviceManager", 0) == 0 || v.first == "AudioBufferSize" || v.first == "MixAsioDisable") all += v.second;
    const std::string date = " Date=\"";
    for (size_t a = 0; (a = all.find(date, a)) != std::string::npos;) {
        size_t b = all.find('"', a + date.size());
        if (b == std::string::npos) break;
        all.erase(a, b + 1 - a);
    }
    return computerId(all);
}

// A computer's set as kept in the copy: on the first line the mark of the set the rekordbox installed there had
// at the copy's last start on it ("-" for none), then the elements as written.
inline bool readComputer(const std::filesystem::path& file, std::string* from, std::vector<std::pair<std::string, std::string>>* values) {
    std::string text;
    if (!readText(file, &text)) return false;
    size_t nl = text.find('\n');
    *from = text.substr(0, nl);
    while (!from->empty() && from->back() == '\r') from->pop_back();
    *values = settingsValues(nl == std::string::npos ? "" : text.substr(nl + 1), computerValue);
    return true;
}
inline bool writeComputer(const std::filesystem::path& file, const std::string& from, const std::vector<std::pair<std::string, std::string>>& values) {
    std::string text = (from.empty() ? "-" : from) + "\n";  // (from: the installed rekordbox's mark)
    for (auto& v : values) text += v.second;
    return writeText(file, text);
}

// When a copy is made with a computer's settings in it: they are that computer's (computerSettings).
inline void settingsAreOf(const std::filesystem::path& data, const Layout& l, const std::string& machine) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string id = computerId(machine);
    if (id.empty()) return;
    fs::path dir = data / fs::path(l.mods) / "computers";
    fs::create_directories(dir, ec);
    writeText(dir / "last.txt", id + "\n");
}

// Before each start of a portable copy. own: Pioneer's settings folder of this computer's own rekordbox ("" when
// unknown), data: the copy's data folder, machine: something that names this computer ("": nothing is done).
// The copy's settings file holds the set of the computer it ran on last (computers/last.txt in the mods' folder).
//  - On another computer than last time, that set is put aside for the computer it belongs to
//    (computers/<id>.txt), and this computer's is put in: the one kept for it, or, on a computer the copy hasn't
//    been on, the one of the rekordbox installed here; with neither, none (rekordbox then takes the computer's
//    default device, as at a first start).
//  - When the rekordbox installed here has changed its set since the copy last took it, it is taken again (the
//    setup was changed there, so that is the newer one).
//  - A copy that never kept track (made before this, or fresh) leaves its settings as they are on its first
//    computer, unless that computer has a rekordbox with a setup of its own and the copy has none yet.
inline void computerSettings(const std::filesystem::path& own, const std::filesystem::path& data, const Layout& l, const std::string& machine) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::string id = computerId(machine);
    if (id.empty()) return;
    fs::path file = data / fs::path(l.settings) / "rekordbox6" / "rekordbox3.settings", dir = data / fs::path(l.mods) / "computers";
    std::string text, rest, last, theirs, keptFrom;
    bool hasFile = readText(file, &text);
    if (hasFile && !settingsWhole(text)) return;  // (cut off while it was written: rekordbox has its backup for that)
    readText(dir / "last.txt", &last);
    while (!last.empty() && (last.back() == '\n' || last.back() == '\r')) last.pop_back();
    using Values = std::vector<std::pair<std::string, std::string>>;
    Values mine = settingsValues(text, computerValue, &rest), host, kept;
    if (!own.empty() && readText(own / "rekordbox6" / "rekordbox3.settings", &theirs)) host = settingsValues(theirs, computerValue);
    std::string hostMark = host.empty() ? "-" : valuesMark(host);  // (as kept on a computer's first line)
    if (hostMark.empty()) hostMark = "-";
    bool known = readComputer(dir / (id + ".txt"), &keptFrom, &kept);
    fs::create_directories(dir, ec);
    if (!last.empty() && last != id) {  // (the file's set is another computer's: kept for it, with the mark it had)
        std::string from;
        Values was;
        readComputer(dir / (last + ".txt"), &from, &was);
        if (!writeComputer(dir / (last + ".txt"), from, mine)) return;  // (not put aside: it stays in the file)
    }
    const Values* want = nullptr;  // (null: the file stays as it is)
    static const Values kNone;
    bool changedHere = known && !host.empty() && hostMark != "-" && keptFrom != hostMark;
    if (last == id) {
        if (changedHere) want = &host;
    } else if (last.empty()) {
        if (!host.empty() && (mine.empty() || changedHere)) want = &host;
    } else {
        if (!host.empty() && (!known || changedHere)) want = &host;
        else if (known) want = &kept;
        else want = &kNone;
    }
    // (in this order: when a write fails, what is in the file is still kept for the computer last.txt names)
    if (last != id && !writeText(dir / "last.txt", id + "\n")) return;
    if (want && (hasFile || !want->empty())) {
        fs::create_directories(file.parent_path(), ec);
        if (!writeText(file, withSettingsValues(hasFile ? rest : "", *want))) return;
    }
    writeComputer(dir / (id + ".txt"), hostMark, want ? *want : mine);
}

}  // namespace rbm::portable
