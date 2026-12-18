// platendoos patcher: the window's state and commands, shared by macOS and Windows (see patcher.h).
#include "patcher.h"
#include "../core/webui.h"
#include "patcher_gen.h"
#include "../core/portable_paths.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <filesystem>

namespace web = rbm::webui;

namespace patcher {

// Off unless the config asks for it (<mod>=1): the mod says it hasn't run on this system yet (RBM_MOD .untested).
static bool offUnlessAsked(const char* mod) {
    for (const gen::Mod& m : gen::kMods)
        if (!strcmp(m.name, mod)) {
#ifdef _WIN32
            return m.untestedWin;
#else
            return m.untestedMac;
#endif
        }
    return false;
}

std::string humanSize(double bytes) {
    char b[32];
    if (bytes >= 1e9) snprintf(b, sizeof b, "%.1f GB", bytes / 1e9);
    else snprintf(b, sizeof b, "%.0f MB", bytes / 1e6);
    return b;
}

std::vector<Check> modChecks(const std::vector<bool>& found, bool mac) {
    using namespace gen;
    const char* const* hookMod = mac ? kHookMod_mac : kHookMod_win;
    auto missing = [&](const char* mod) {
        std::vector<std::string> m;
        for (int i = 0; i < kHooks; i++)
            if (!strcmp(hookMod[i], mod) && (i >= (int)found.size() || !found[i])) m.push_back(kHookName[i]);
        return m;
    };
    auto list = [](const std::vector<std::string>& v) {
        std::string s;
        for (size_t i = 0; i < v.size() && i < 4; i++) s += (i ? ", " : "") + v[i];
        if (v.size() > 4) s += " and " + std::to_string(v.size() - 4) + " more";
        return s;
    };
    std::vector<std::string> core = missing("core");
    std::vector<Check> out;
    for (const Mod& m : kMods) {
        Check c{"ok", m.name, m.summary, m.author};
        if (!(mac ? m.mac : m.win)) {
            c.state = "off";
            c.detail = mac ? "Windows only" : "macOS only for now";
        } else if (!core.empty()) {
            c.state = "fail";
            c.detail = "platendoos can't start in this rekordbox (missing " + list(core) + ")";
        } else {
            std::vector<std::string> miss = missing(m.name);
            if (!strcmp(m.name, "keycolumn"))
                for (auto& h : missing("columns")) miss.push_back(h);
            if (!miss.empty()) {
                // macOS: a hook left out is just never called; Windows switches the whole mod off (core/image_win.cpp)
                c.state = mac ? "warn" : "fail";
                c.detail = std::string(mac ? "may not work fully" : "will be off") + ": this rekordbox lacks " + list(miss);
            }
        }
        if (c.state == "ok" && offUnlessAsked(m.name))
            c.detail += " (off by default: not yet tested on this system; tick it to try)";
        out.push_back(c);
    }
    return out;
}

FILE* openUtf8(const std::string& path, const char* mode) {
#ifdef _WIN32
    std::wstring m(mode, mode + strlen(mode));
    return _wfopen(std::filesystem::u8path(path).c_str(), m.c_str());
#else
    return fopen(path.c_str(), mode);
#endif
}

// The config's lines (this computer's, or a portable copy's), and the mods it turns off (<mod>=0, as core's
// modEnabled reads it).
std::vector<std::string> readConfig(const std::string& path = configFile()) {
    {   // a config from before it had the .txt
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path now = fs::u8path(path), old = now;
        old.replace_extension();
        if (fs::exists(old, ec) && !fs::exists(now, ec)) fs::rename(old, now, ec);
    }
    std::vector<std::string> lines;
    if (FILE* f = openUtf8(path, "r")) {
        char line[1024];
        while (fgets(line, sizeof line, f)) {
            std::string s(line);
            s.erase(s.find_last_not_of("\r\n") + 1);
            lines.push_back(s);
        }
        fclose(f);
    }
    return lines;
}
std::string keyOf(const std::string& line) {
    size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) return "";
    std::string k = line.substr(0, eq);
    k.erase(0, k.find_first_not_of(" \t"));
    if (!k.empty()) k.erase(k.find_last_not_of(" \t") + 1);
    return k;
}
// Mods that are off by default (RBM_MOD's .untested for this platform).
static std::set<std::string> defaultModsOff() {
    std::set<std::string> off;
    for (auto& m : gen::kMods)
        if (offUnlessAsked(m.name)) off.insert(m.name);
    return off;
}
// (Mods that are off unless asked for, RBM_MOD's .untested for this platform, count as off until the config says <mod>=1.)
std::set<std::string> modsOff() {
    std::set<std::string> off = defaultModsOff();
    for (auto& l : readConfig()) {
        std::string k = keyOf(l);
        for (auto& m : gen::kMods)
            if (k == m.name && atof(l.substr(l.find('=') + 1).c_str()) == 0 && !l.substr(l.find('=') + 1).empty()) off.insert(k);
            else if (k == m.name) off.erase(k);
    }
    return off;
}
// Writes the choices: <mod>=0 for the mods turned off, <mod>=1 where the config had one off that is on now (and
// for a mod that is off unless asked for, when it is ticked); every other line stays. path: this computer's config,
// or a portable copy's (which starts with only these lines).
bool saveChoices(const Options& o, const std::string& path = configFile()) {
    const std::set<std::string>& off = o.off;
    std::vector<std::string> lines = readConfig(path);
    std::set<std::string> done;
    for (auto& l : lines) {
        std::string k = keyOf(l);
        for (auto& m : gen::kMods)
            if (k == m.name) l = k + (off.count(k) ? "=0" : "=1"), done.insert(k);
    }
    for (auto& k : off)
        if (!done.count(k) && !offUnlessAsked(k.c_str())) lines.push_back(k + "=0");  // (off anyway without a line)
    for (auto& m : gen::kMods)
        if (offUnlessAsked(m.name) && !off.count(m.name) && !done.count(m.name)) lines.push_back(std::string(m.name) + "=1");
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), ec);
    FILE* f = openUtf8(path, "w");
    if (!f) return false;
    for (auto& l : lines) fprintf(f, "%s\n", l.c_str());
    return fclose(f) == 0;
}

// ---- a portable copy that takes this computer's rekordbox library and settings along (patcher.h) ---------------
namespace {

namespace fs = std::filesystem;
namespace pt = rbm::portable;
#ifdef _WIN32
const pt::Layout& kLayout = pt::kWindows;
#else
const pt::Layout& kLayout = pt::kMac;
#endif
fs::path p8(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

// What stays here of rekordbox's settings folder (rekordbox6) when it is copied: the streaming services' logins
// (<service>Setting.txt and their folders), what is only temporary there, and rekordbox's own login, which goes
// along by itself when asked for (login below; core/portable_paths.h).
bool leftHere(const std::string& name) {
    static const char* const kNames[] = {"RekordboxCloudServiceGrantData.tmp", ".beatport", ".beatsource", ".cache", "Upmgr rekordbox temp", "EMS debug"};
    for (const char* n : kNames)
        if (name == n) return true;
    if (pt::loginFile(name)) return true;
    const std::string tail = "Setting.txt";
    return name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0;
}

struct Piece {
    fs::path from;
    std::string to;  // in the data folder
    bool settings;   // rekordbox's settings folder: without leftHere's
    bool shared = false;  // a folder a copy for the other system uses too: added to, nothing of it replaced
};
struct Plan {
    fs::path data, library;     // the copy's data folder; this computer's library folder (master.db in it)
    std::vector<Piece> pieces;  // the library last: a copy with a master.db has all of it
    Source src;
    bool own = false;           // the copy has a library of its own: nothing is taken
    bool none = false;          // no library on this computer
};
Plan plan(const std::string& made) {
    Plan p;
    std::error_code ec;
    p.src = source();
    p.data = p8(made) / "data";
    std::string libraryTo = std::string(kLayout.library) + "/rekordbox";
    p.own = fs::exists(p.data / p8(libraryTo) / "master.db", ec);
    fs::path settings = p8(p.src.settings) / "rekordbox6";
    std::string said = pt::masterDbDir(settings / "rekordbox3.settings");  // (moved to another drive in rekordbox's Preferences)
    p.library = !said.empty() && fs::exists(p8(said) / "master.db", ec) ? p8(said) : p8(p.src.library) / "rekordbox";
    p.none = !fs::exists(p.library / "master.db", ec);
    p.pieces.push_back({settings, std::string(kLayout.settings) + "/rekordbox6", true});
    p.pieces.push_back({p8(p.src.mods), kLayout.mods, false});
    p.pieces.push_back({p8(p.src.music) / "rekordbox" / "Sampler", "Music/rekordbox/Sampler", false, true});
    for (auto& [from, to] : p.src.files) p.pieces.push_back({p8(from), to, false, false});
    p.pieces.push_back({p.library, libraryTo, false});
    return p;
}

// Every file of a piece: fn(file, its path in the piece). Links to folders aren't followed. "" or what went wrong.
std::string eachFile(const Piece& p, const std::function<std::string(const fs::path&, const fs::path&)>& fn) {
    std::error_code ec;
    if (!fs::exists(p.from, ec)) return "";
    if (!fs::is_directory(p.from, ec)) return fn(p.from, fs::path());
    auto it = fs::recursive_directory_iterator(p.from, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e;
        bool dir = it->is_directory(e);
        if ((p.settings && it.depth() == 0 && leftHere(pt::u8(it->path().filename()))) || (dir && it->is_symlink(e))) {
            if (dir) it.disable_recursion_pending();
            continue;
        }
        if (dir || !it->is_regular_file(e)) continue;
        std::string err = fn(it->path(), it->path().lexically_relative(p.from));
        if (!err.empty()) return err;
    }
    return ec ? "Reading " + pt::u8(p.from) + " failed: " + ec.message() : "";
}
uint64_t sizeOf(const Piece& p, uint64_t block = 0) {  // (block: in blocks that size, one more for each file)
    uint64_t n = 0;
    eachFile(p, [&](const fs::path& f, const fs::path&) {
        std::error_code ec;
        uint64_t s = fs::file_size(f, ec);
        if (!ec) n += block ? (s + block - 1) / block * block + block : s;
        return std::string();
    });
    return n;
}
std::string copyPiece(const Piece& p, const fs::path& to, const std::function<void(uint64_t)>& copied) {
    return eachFile(p, [&](const fs::path& f, const fs::path& rel) {
        std::error_code ec;
        fs::path d = rel.empty() ? to : to / rel;
        fs::create_directories(d.parent_path(), ec);
        if (!fs::copy_file(f, d, fs::copy_options::overwrite_existing, ec)) return "Copying " + pt::u8(f) + " failed: " + ec.message();
        copied(fs::file_size(d, ec));
        return std::string();
    });
}

// The mods' folder settings (<mod>_dir) that name a folder outside the copy go: the default folder, inside it,
// is used instead (a cache on another drive would be shared with this computer's platendoos). The lines removed.
std::vector<std::string> ownFolders(const fs::path& config, const std::string& data) {
    std::vector<std::string> lines = readConfig(pt::u8(config)), kept, gone;
    for (auto& l : lines) {
        std::string k = keyOf(l), v = k.empty() ? "" : l.substr(l.find('=') + 1);
        v.erase(0, v.find_first_not_of(" \t"));
        for (char& c : v) if (c == '\\') c = '/';
        bool folder = k.size() > 4 && k.compare(k.size() - 4, 4, "_dir") == 0 && !v.empty();
        if (folder && !(v.size() > data.size() && pt::sameText(v.substr(0, data.size()), data) && v[data.size()] == '/')) gone.push_back(l);
        else kept.push_back(l);
    }
    if (gone.empty()) return gone;
    if (FILE* f = openUtf8(pt::u8(config), "w")) {
        for (auto& l : kept) fprintf(f, "%s\n", l.c_str());
        fclose(f);
    }
    return gone;
}

// A piece made in the staging folder put where it goes. A shared one is added to what is there: only the files
// the copy doesn't have yet.
std::error_code putInPlace(const Piece& piece, const fs::path& made, const fs::path& dest) {
    std::error_code ec, none;
    if (!piece.shared || !fs::is_directory(dest, none)) {
        fs::remove_all(dest, ec);
        fs::create_directories(dest.parent_path(), ec);
        fs::rename(made, dest, ec);
        return ec;
    }
    return pt::addMissing(made, dest);
}

// This computer's rekordbox login into a rekordbox settings folder of the copy (to: its rekordbox6, in place or
// being made). The line for the log; *taken: whether there was one to take; *err when it couldn't be written.
std::string login(const Plan& p, const fs::path& to, bool* taken, std::string* err) {
    fs::path here = p8(p.src.settings) / "rekordbox6";
    *taken = pt::hasLogin(here);
    if (!*taken) return "rekordbox isn't logged in on this computer";
    if (!pt::copyLogin(here, to)) *err = "The rekordbox login couldn't be copied to " + pt::u8(to);
    return "this computer's rekordbox login: the copy starts logged in, and anyone who has the copy can use the account in it";
}

}  // namespace

bool portableLeftovers(const std::string& folder, const std::string& payload) {
    static const char* const kOurs[] = {"data", "platendoos.app", "platendoos.exe", "platendoos.ico", "rekordbox", "rbmods", "rbmods.dll", "rbportable.dll",
                                         "rbmods.pdb", "LICENSE", "NOTICE.md"};
    std::error_code ec;
    for (auto& e : fs::directory_iterator(p8(folder), ec)) {
        std::string name = pt::u8(e.path().filename());
        bool ours = !name.empty() && name[0] == '.';  // (the system's own files, and a copy that was being made)
        for (const char* n : kOurs) ours = ours || name == n;
        if (!ours && !payload.empty()) ours = fs::exists(p8(payload) / e.path().filename(), ec);
        if (!ours) return false;
    }
    return !ec;
}

std::string portableNote() {
    return "This folder is a portable platendoos, made by the platendoos patcher.\n\n"
           "On a Mac, open platendoos.app; on a Windows PC, start platendoos.exe (each is here when the patcher for that system "
           "made a copy into this folder). It is rekordbox with the mods, and everything rekordbox and the mods write stays in "
           "the data folder here: the library, the settings, the login, the mods' config and caches. A rekordbox installed on "
           "the computer keeps its own and never sees this one's. The folder can be renamed or moved, to a drive in any format "
           "both systems read (exFAT or FAT32, as a stick for rekordbox's players has).\n\n"
           "The audio device and the window's place are kept for each computer the copy is started on; on a computer with a "
           "rekordbox of its own they start as that rekordbox has them.\n\n"
           "If the copy was made with a rekordbox login, the data folder holds it: whoever has this folder can use that "
           "account in it. Before giving the drive away, make the portable copy again with the login option off, or "
           "remove the data folder.\n\n"
           "This file is what makes it portable: without it, platendoos uses the computer's own rekordbox library and "
           "settings. To update the copy, make the portable copy again into this folder: the data stays.\n";
}

bool portableLoggedIn(const std::string& made) {
    for (const pt::Layout* l : {&pt::kMac, &pt::kWindows})
        if (pt::hasLogin(p8(made) / "data" / p8(l->settings) / "rekordbox6")) return true;
    return false;
}

std::string takeLogin(const std::string& made, const Step& step, double at) {
    Plan p = plan(made);
    if (portableLoggedIn(made)) {  // (in this system's half, or in the other's: shared at the copy's start)
        step("The copy has a rekordbox login of its own: kept as it is", at);
        return "";
    }
    bool taken = false;
    std::string err, line = login(p, p.data / p8(kLayout.settings) / "rekordbox6", &taken, &err);
    if (err.empty()) step(taken ? "Taking along " + line : line + ": the copy asks for the login at its first start", at);
    return err;
}

void leaveLogin(const std::string& made, const Step& step, double at) {
    if (pt::dropLogin(p8(made) / "data")) step("The rekordbox login that was in the copy is taken out: rekordbox asks for it at the copy's next start", at);
}

std::string takeProblem(const std::string& made) {
    Plan p = plan(made);
    if (p.own || p.none) return "";
    // (rekordbox's database can't be copied whole while rekordbox writes it; PLATENDOOS_TAKE_OPEN=1: tried anyway, for tests)
    if (rekordboxOpen() && !getenv("PLATENDOOS_TAKE_OPEN"))
        return "rekordbox is open: quit it first, so that its library can be copied whole. (Or make a copy that starts fresh.)";
    return "";
}

uint64_t takeSize(const std::string& made, uint64_t block) {
    Plan p = plan(made);
    uint64_t n = 0;
    if (!p.own && !p.none)
        for (auto& piece : p.pieces) n += sizeOf(piece, block);
    return n;
}

std::string takeData(const std::string& made, bool withLogin, const Step& step, double from, double to) {
    Plan p = plan(made);
    std::error_code ec;
    if (p.own) {
        step("The copy has a rekordbox library of its own: kept as it is (this computer's library and settings are not copied over it)", to);
        if (!withLogin) leaveLogin(made, step, to);
        return withLogin ? takeLogin(made, step, to) : "";
    }
    if (p.none) {
        step("No rekordbox library on this computer to take along: the copy starts fresh", to);
        if (!withLogin) leaveLogin(made, step, to);
        return withLogin ? takeLogin(made, step, to) : "";
    }
    uint64_t total = 0, done = 0;
    for (auto& piece : p.pieces) total += sizeOf(piece);
    step("Taking this computer's rekordbox library and settings along (" + humanSize((double)total) + ")", from);
    // Made beside where it goes and moved in when complete (the library last): a copy that fails halfway leaves
    // the data folder as it was.
    fs::path stage = p.data / ".taking";
    fs::remove_all(stage, ec);
    auto fail = [&](const std::string& why) {
        std::error_code e;
        fs::remove_all(stage, e);
        return why;
    };
    double last = from;
    auto copied = [&](uint64_t n) {
        done += n;
        double at = from + (to - from) * 0.95 * (total ? (double)done / total : 1);
        if (at - last > 0.01) step("", at), last = at;
    };
    // rekordbox's database, as it was when the copy started: rekordboxAgent may still write it after rekordbox quit
    auto stamp = [&] {
        std::string s;
        for (const char* name : {"master.db", "master.db-wal"}) {
            std::error_code e;
            fs::path f = p.library / name;
            s += fs::exists(f, e) ? std::to_string(fs::file_size(f, e)) + "@" + std::to_string((long long)fs::last_write_time(f, e).time_since_epoch().count()) + " " : "- ";
        }
        return s;
    };
    for (auto& piece : p.pieces) {
        bool library = &piece == &p.pieces.back();
        std::string before = library ? stamp() : "";
        std::string err = copyPiece(piece, stage / p8(piece.to), copied);
        if (!err.empty()) return fail(err);
        for (int again = 0; library && stamp() != before; again++) {
            if (again == 2) return fail("rekordbox's library kept changing while it was copied: quit rekordbox, wait a moment, and try again.");
            before = stamp();
            for (const char* name : {"master.db", "master.db-wal", "master.db-shm"}) {
                fs::path f = p.library / name, d = stage / p8(piece.to) / name;
                fs::remove(d, ec);
                if (fs::exists(f, ec) && !fs::copy_file(f, d, fs::copy_options::overwrite_existing, ec)) return fail("Copying " + pt::u8(f) + " failed: " + ec.message());
            }
        }
    }
    // The full paths in the settings: this computer's folders become the copy's (the library's own folder first:
    // it may be anywhere).
    std::string data = pt::u8(p.data);
    std::vector<std::pair<std::string, std::string>> swaps{{pt::u8(p.library), data + "/" + kLayout.library + "/rekordbox"}};
    for (auto& [here, there] : p.src.folders) swaps.push_back({pt::u8(p8(here)), data + "/" + there});
    pt::swapPaths(pt::textFiles(stage, kLayout), swaps);
    std::vector<std::string> gone = ownFolders(stage / p8(kLayout.mods) / "config.txt", data);
    // The login: this computer's when asked for (one the copy has stays when this computer has none), else none
    // at all (rekordbox's settings file has some of it too).
    std::string loginErr, loginLine;
    bool taken = false;
    fs::path settingsMade = stage / p8(kLayout.settings) / "rekordbox6", settingsWas = p.data / p8(kLayout.settings) / "rekordbox6";
    if (withLogin) loginLine = login(p, settingsMade, &taken, &loginErr);
    if (!loginErr.empty()) return fail(loginErr);
    if (!taken) pt::dropLoginValues(settingsMade);
    if (withLogin && !taken && pt::hasLogin(settingsWas)) pt::copyLogin(settingsWas, settingsMade);
    for (auto& piece : p.pieces) {
        fs::path made1 = stage / p8(piece.to), dest = p.data / p8(piece.to);
        if (!fs::exists(made1, ec)) continue;
        if (std::error_code e = putInPlace(piece, made1, dest)) return fail(pt::u8(dest) + " couldn't be put in place: " + e.message());
    }
    fs::remove_all(stage, ec);
    if (!withLogin) pt::dropLogin(p.data);  // (also the one of a copy for the other system here: it would be shared)
    // (the audio device and the window's place in those settings are this computer's: core/portable_paths.h)
    pt::settingsAreOf(p.data, kLayout, pt::thisComputer());
    step("  the library, rekordbox's settings, the sampler's sounds and the mods' settings: they are the copy's own from here on", to);
    for (auto& l : gone) step("  " + l + " is a folder outside the copy: the copy uses its own", to);
    if (withLogin) step("  " + (taken ? loginLine : loginLine + (portableLoggedIn(made) ? ": the copy keeps the login it has" : ": the copy asks for the login at its first start")), to);
    step(std::string("  not ") + (withLogin ? "the streaming services' logins" : "the logins (rekordbox asks for them in the copy)") +
         ", the mods' caches, or the music: tracks keep the paths they have on this computer", to);
    step("  the audio device and the window's place are kept per computer: on another one they start as the rekordbox installed there has them", to);
    return "";
}

namespace {

web::Window* g_win;
Target g_target;
Options g_opt;
std::vector<std::string> g_steps;
double g_progress = 0;
std::string g_phase = "finding";  // finding, ready, working, done, failed, removed
std::string g_error;
std::string g_job = "install";    // what working / done / failed are about: install, uninstall, portable
std::string g_made;               // the portable copy made last
std::string g_source;             // the rekordbox chosen in the window ("": the newest installed)
std::vector<std::string> g_others;  // rekordboxes chosen from elsewhere, kept in the window's list

std::string checksJson(const std::vector<Check>& v) {
    using web::jsonStr;
    std::string j = "[";
    for (size_t i = 0; i < v.size(); i++)
        j += std::string(i ? "," : "") + "{\"state\":" + jsonStr(v[i].state) + ",\"label\":" + jsonStr(v[i].label) +
             ",\"detail\":" + jsonStr(v[i].detail) +
             (v[i].author.empty() ? std::string() : ",\"author\":" + jsonStr(v[i].author)) + "}";
    return j + "]";
}

void send() {
    using web::jsonStr;
    auto b = [](bool x) { return x ? "true" : "false"; };
    const Target& t = g_target;
    std::string j = "{\"platform\":" + jsonStr(platformName()) + ",\"patcher\":" + jsonStr(patcherVersion() + (strcmp(gen::kEdition, "public") ? " (full, internal)" : ""));
    j += std::string(",\"found\":") + b(t.found) + ",\"app\":" + jsonStr(t.app) + ",\"version\":" + jsonStr(t.version);
    j += ",\"build\":" + jsonStr(t.build) + ",\"tested\":" + b(t.tested) + ",\"supported\":" + b(t.supported);
    // the rekordboxes to choose from: the installed ones, and those chosen from elsewhere
    std::vector<Rekordbox> sources = rekordboxes();
    for (auto& app : g_others) {
        bool listed = false;
        for (auto& r : sources) listed = listed || r.app == app;
        if (!listed) sources.push_back({app, rekordboxVersion(app)});
    }
    j += ",\"sources\":[";
    for (size_t i = 0; i < sources.size(); i++)
        j += std::string(i ? "," : "") + "{\"app\":" + jsonStr(sources[i].app) + ",\"version\":" + jsonStr(sources[i].version) + "}";
    j += "]";
    j += ",\"problem\":" + jsonStr(t.problem) + ",\"dest\":" + jsonStr(t.dest);
    j += std::string(",\"installed\":") + b(t.installed) + ",\"phase\":" + jsonStr(g_phase) + ",\"error\":" + jsonStr(g_error);
    j += ",\"job\":" + jsonStr(g_job) + ",\"made\":" + jsonStr(g_made) + ",\"canPortable\":" + b(t.portable) +
         ",\"portableProblem\":" + jsonStr(t.portableProblem);
    j += std::string(",\"flx4\":") + b(g_opt.flx4) + ",\"desktop\":" + b(g_opt.desktop) + ",\"takeData\":" + b(g_opt.takeData) + ",\"takeLogin\":" + b(g_opt.takeLogin);
    j += std::string(",\"slim\":") + b(g_opt.slim) + ",\"slimFor\":" + jsonStr(slimFor());
    j += ",\"off\":[";
    for (auto it = g_opt.off.begin(); it != g_opt.off.end(); ++it) j += (it == g_opt.off.begin() ? "" : ",") + jsonStr(*it);
    j += "]";
    j += ",\"notes\":" + checksJson(t.notes) + ",\"mods\":" + checksJson(t.mods);
    j += ",\"progress\":" + std::to_string(g_progress) + ",\"steps\":[";
    for (size_t i = 0; i < g_steps.size(); i++) j += (i ? "," : "") + jsonStr(g_steps[i]);
    j += "]}";
    web::post(g_win, j);
}

void step(const std::string& s, double progress) {
    onMain([s, progress] {
        if (!s.empty()) g_steps.push_back(s);
        g_progress = progress;
        send();
    });
}

void refind(const std::string& phase) {
    g_phase = "finding";
    send();
    std::string source = g_source;
    background([phase, source] {
        Target t = find(source);
        onMain([t, phase] {
            g_target = t;
            if (g_phase == "finding") g_phase = phase;
            send();
        });
    });
}

// job: install, uninstall, or portable (into folder).
void run(const std::string& job, const std::string& folder = "") {
    g_phase = "working";
    web::setCanClose(g_win, false);
    g_job = job;
    g_steps.clear();
    g_error.clear();
    g_progress = 0;
    send();
    Target t = g_target;
    Options o = g_opt;
    std::string source = g_source;
    background([t, o, job, folder, source] {
        bool remove = job == "uninstall", portable = job == "portable";
        std::string made;
        std::string err = remove ? uninstall(t, step) : portable ? makePortable(t, o, folder, step, &made) : install(t, o, step);
        if (err.empty() && !remove) {
            std::string config = portable ? portableConfigFile(made) : configFile();
            bool ok = saveChoices(o, config);
            std::string line = o.off.empty() ? "Every mod on" : std::to_string(o.off.size()) + (o.off.size() == 1 ? " mod" : " mods") + " turned off";
            step(ok ? line + (portable ? " in the portable copy (its own config, in its data folder)" : " (change it any time in the badge's window or the config)")
                    : "Your mod choices couldn't be saved in " + config, 1);
        }
        Target now = find(source);
        onMain([err, remove, now, made] {
            g_error = err;
            g_target = now;
            if (!made.empty()) g_made = made;
            if (err.empty()) g_progress = 1;
            g_phase = !err.empty() ? "failed" : remove ? "removed" : "done";
            web::setCanClose(g_win, true);
            send();
        });
    });
}

void onMessage(const std::string& m) {
    std::string cmd = web::jsonGet(m, "cmd");
    bool busy = g_phase == "working" || g_phase == "finding";
    if (cmd == "option" && !busy) {
        std::string name = web::jsonGet(m, "name");
        bool on = web::jsonGet(m, "on") == "true";
        if (name == "flx4") g_opt.flx4 = on;
        if (name == "desktop") g_opt.desktop = on;
        if (name == "takeData") g_opt.takeData = on;
        if (name == "takeLogin") g_opt.takeLogin = on;
        if (name == "slim") g_opt.slim = on;
    } else if (cmd == "mod" && !busy) {
        std::string name = web::jsonGet(m, "name");
        if (web::jsonGet(m, "on") == "true") g_opt.off.erase(name);
        else g_opt.off.insert(name);
    } else if (cmd == "defaultmods" && !busy) {
        g_opt.off = defaultModsOff();
    } else if (cmd == "allmods" && !busy) {
        if (web::jsonGet(m, "on") == "true") g_opt.off.clear();
        else for (auto& md : gen::kMods) g_opt.off.insert(md.name);
    } else if (cmd == "install" && !busy && g_target.supported) {
        return run("install");
    } else if (cmd == "uninstall" && !busy && g_target.installed) {
        return run("uninstall");
    } else if (cmd == "portable" && !busy && g_target.portable) {
        return pickFolder([](const std::string& folder) {
            if (!folder.empty() && g_phase != "working" && g_phase != "finding") run("portable", folder);
        });
    } else if ((cmd == "source" || cmd == "pickSource") && !busy) {
        auto use = [](const std::string& app) {
            if (app.empty() || g_phase == "working" || g_phase == "finding") return send();  // (cancelled: the list shows what is in use again)
            bool installed = false;
            for (auto& r : rekordboxes()) installed = installed || r.app == app;
            if (!installed && !rekordboxVersion(app).empty() && std::find(g_others.begin(), g_others.end(), app) == g_others.end()) g_others.push_back(app);
            g_source = app;
            g_steps.clear();
            g_error.clear();
            g_progress = 0;
            refind("ready");
        };
        if (cmd == "source") return use(web::jsonGet(m, "app"));
        return pickRekordbox(use);
    } else if (cmd == "again" && !busy) {
        g_steps.clear();
        g_error.clear();
        g_progress = 0;
        return refind("ready");
    } else if (cmd == "open") {
        launch(g_target);
    } else if (cmd == "reveal") {
        reveal(g_job == "portable" && !g_made.empty() ? g_made : g_target.dest);
    } else if (cmd == "openUrl") {
        openUrl(web::jsonGet(m, "url"));
    } else if (cmd == "close") {
        if (g_phase != "working") quit();
        return;
    }
    send();
}

}  // namespace

void start() {
    g_opt.off = modsOff();
    g_opt.slim = slimFor() == "Apple Silicon";
    g_win = web::open("patcher", "patcher", "platendoos patcher", 640, 720, onMessage);
    refind("ready");
}

int cli(const std::vector<std::string>& args) {
    std::string cmd, arg, source;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == "--rekordbox" && i + 1 < args.size()) source = args[++i];
        else if (cmd.empty()) cmd = args[i];
        else if (arg.empty()) arg = args[i];
    }
    Target t = find(source);
    printf("platendoos patcher %s, %s edition\n", patcherVersion().c_str(), gen::kEdition);
    auto print = [](const char* head, const std::vector<Check>& v) {
        printf("%s\n", head);
        for (auto& c : v) printf("  [%-4s] %-14s %s\n", c.state.c_str(), c.label.c_str(), c.detail.c_str());
    };
    print("rekordbox:", t.checks);
    print("for the user:", t.notes);
    print("mods:", t.mods);
    std::string offList;
    for (auto& m : modsOff()) offList += " " + m;
    printf("mods turned off:%s\n", offList.empty() ? " none" : offList.c_str());
    printf("destination: %s%s\n", t.dest.c_str(), t.installed ? " (installed)" : "");
    if (!t.problem.empty()) printf("problem: %s\n", t.problem.c_str());
    printf("portable copy: %s\n", t.portable ? "can be made (--portable <folder>, --portable-fresh <folder>)" : t.portableProblem.c_str());
    if (cmd == "--check") return t.supported ? 0 : 1;
    Step step = [](const std::string& s, double p) { if (!s.empty()) printf("%3d%%  %s\n", (int)(p * 100), s.c_str()), fflush(stdout); };
    std::string err;
    Options o;
    o.off = modsOff();
    if (const char* f = getenv("PLATENDOOS_FLX4")) o.flx4 = strcmp(f, "0") != 0;
    if (const char* f = getenv("PLATENDOOS_LOGIN")) o.takeLogin = strcmp(f, "0") != 0;
    o.slim = slimFor() == "Apple Silicon";
    if (const char* f = getenv("PLATENDOOS_SLIM")) o.slim = !slimFor().empty() && strcmp(f, "0") != 0;
    if (cmd == "--install") {
        if (!t.supported) return 1;
        err = install(t, o, step);
        if (err.empty() && !saveChoices(o)) err = "the mod choices couldn't be saved in " + configFile();
    } else if ((cmd == "--portable" || cmd == "--portable-fresh") && !arg.empty()) {
        if (!t.portable) return 1;
        o.takeData = cmd == "--portable";
        std::string made;
        err = makePortable(t, o, arg, step, &made);
        if (err.empty() && !saveChoices(o, portableConfigFile(made))) err = "the mod choices couldn't be saved in " + portableConfigFile(made);
        if (err.empty()) printf("portable copy: %s\n", made.c_str());
    } else if (cmd == "--uninstall") {
        err = uninstall(t, step);
    } else {
        printf("usage: --check | --install | --uninstall | --portable <folder> | --portable-fresh <folder>  [--rekordbox <rekordbox to use>]\n");
        return 2;
    }
    if (!err.empty()) printf("failed: %s\n", err.c_str());
    return err.empty() ? 0 : 1;
}

bool windowOpen() { return web::visible(g_win); }
bool busy() { return g_phase == "working"; }

}  // namespace patcher
