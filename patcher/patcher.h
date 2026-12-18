// platendoos patcher: installs platendoos for the rekordbox on this computer, from the files it carries (the mods,
// their models and pages; never any of rekordbox's files).
//   macOS:   makes ~/Applications/platendoos.app: a copy of /Applications/rekordbox 7/rekordbox.app, patched to load
//            librbmods.dylib (patcher/macho.h), with the FLX4 mapping and an inverted icon, signed for this Mac.
//   Windows: puts platendoos.exe, rbmods.dll and rbmods\ in %LOCALAPPDATA%\Programs\platendoos with a Start menu
//            shortcut; rekordbox's files stay as they are, except the FLX4 mapping (with permission; the original
//            is kept next to it).
// It also makes a portable copy (makePortable) in a folder of the user's choosing, for a USB stick: a platendoos
// folder with its own copy of rekordbox (taken from this computer's, with the FLX4 mapping in it), the mods, and a
// data folder for everything rekordbox and the mods write, so that it runs on any computer without touching the
// rekordbox there (Windows: tools/win/portable.cpp; macOS: core/plat_mac.mm portableStart). Unless asked for a fresh
// one, the copy starts with this computer's rekordbox library and settings in its data folder (takeData below).
// The window is ui/patcher.html (core/webui.h); patcher.cpp is the shared logic, install_mac.mm / install_win.cpp
// the platform parts.
#pragma once
#include <stdint.h>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace patcher {

// One line of the window's check list, or one mod.
struct Check {
    std::string state;  // ok, warn, fail, off (a mod not made for this platform)
    std::string label;
    std::string detail;
    std::string author;  // contributor handle (optional, mods only)
};

struct Target {
    bool found = false;
    std::string app;      // rekordbox's app (macOS) or rekordbox.exe (Windows)
    std::string version;  // e.g. 7.2.19
    std::string build;    // LC_UUID (macOS) / <TimeDateStamp>-<SizeOfImage> (Windows)
    bool tested = false;  // the build platendoos was tested with
    bool supported = false;
    std::string problem;  // why it can't be installed ("" if it can)
    std::vector<Check> notes;   // for the window: only what the user needs to know or do, in plain words
    std::vector<Check> checks;  // the technical details (build, hook sites, table...): --check only
    std::vector<Check> mods;    // per mod: will it work here
    std::string table;    // Windows: an address table the patcher made for this build (patcher/retable.h), for install
    std::string dest;     // where platendoos goes
    bool installed = false;
    bool portable = false;        // a portable copy can be made (rekordbox found and supported, the patcher complete)
    std::string portableProblem;  // why not ("" if it can)
};

struct Options {
    std::set<std::string> off;  // mods turned off (the config's <mod>=0); the rest are on
    bool flx4 = true;     // the DDJ-FLX4 mapping for four decks and stems
    bool desktop = false; // Windows: a desktop shortcut too
    bool takeData = true; // a portable copy starts with this computer's rekordbox library and settings (false: fresh)
    bool takeLogin = true; // a portable copy starts with this computer's rekordbox login (false: rekordbox asks for it)
    bool slim = false;    // Mac: a portable copy for Macs of this one's kind only (thin_mac.h: about 1 GB smaller); on by default on Apple Silicon
};

// A progress line for the window and how far the whole job is (0..1); any thread.
using Step = std::function<void(const std::string& line, double progress)>;

// A rekordbox platendoos can be made from.
struct Rekordbox {
    std::string app;      // as Target::app
    std::string version;
};

// Platform parts.
std::vector<Rekordbox> rekordboxes();  // the installed ones, newest first (PLATENDOOS_SOURCE: that one instead)
std::string rekordboxVersion(const std::string& app);  // "" when app isn't a rekordbox
// What can be done with a rekordbox: app, or "" for the newest installed one. The window lets the user choose
// (another installed version, or a rekordbox elsewhere, such as one unpacked from its installer): an install and a
// portable copy are both made from the one chosen.
Target find(const std::string& app = "");
void pickRekordbox(std::function<void(const std::string&)> done);  // the system's chooser for a rekordbox elsewhere (main thread; "" cancelled)
std::string install(const Target& t, const Options& o, const Step& step);  // "" or what went wrong (background thread)
std::string uninstall(const Target& t, const Step& step);
// A portable copy in folder (its "platendoos" subfolder, or folder itself when that is a portable copy already,
// which is then updated and keeps its data). *made: the portable folder. "" or what went wrong (background thread).
std::string makePortable(const Target& t, const Options& o, const std::string& folder, const Step& step, std::string* made);
std::string portableConfigFile(const std::string& made);  // the config inside a portable copy
// Where this computer's rekordbox and the mods keep what a portable copy can take along (full paths).
struct Source {
    std::string settings;  // Pioneer's settings folder (rekordbox6 is in it)
    std::string library;   // Pioneer's library folder as it is unless moved (rekordbox, with master.db, is in it)
    std::string mods;      // the mods' folder (config.txt)
    std::string music;     // the Music folder (rekordbox/Sampler is in it)
    std::vector<std::pair<std::string, std::string>> files;    // single files more: where it is, where it goes in the data folder
    std::vector<std::pair<std::string, std::string>> folders;  // for the full paths in the settings: a folder here, what it is in the data folder
};
Source source();
bool rekordboxOpen();  // a rekordbox (or a platendoos) is running on this computer
void pickFolder(std::function<void(const std::string&)> done);  // the system's folder chooser (main thread; "" cancelled)
void launch(const Target& t);
void reveal(const std::string& path);
void openUrl(const std::string& url);
void onMain(std::function<void()> fn);
void background(std::function<void()> fn);
void quit();
std::string platformName();  // "macOS" / "Windows"
std::string slimFor();       // Mac: the kind of Mac a slim portable copy runs on ("Apple Silicon" / "Intel"); "" where there is no such choice
std::string payloadDir();    // the files platendoos is made from
std::string patcherVersion();
std::string configFile();    // platendoos's config (core/core.cpp): mac ~/Library/Application Support/rekordbox-mods/config.txt,
                             // win %APPDATA%\rekordbox-mods\config.txt

// Shared (patcher.cpp). The per-mod list from which hooks this rekordbox has (found[i] for hooks.def's hook i;
// mac: which platform).
std::vector<Check> modChecks(const std::vector<bool>& found, bool mac);
std::string humanSize(double bytes);

// Shared: a portable copy (made: its folder) that starts with this computer's rekordbox library and settings
// (Options::takeData). They are copied into its data folder: the library (database and analysis files; from where
// rekordbox's settings say it is), rekordbox's settings, the sampler's sounds, the mods' config and data. Left here:
// the streaming services' logins, the mods' caches, and the music itself (tracks keep the paths they have on this
// computer). The full paths in the settings are changed to the copy's own folders, so that it reads and writes
// nothing of this computer's. A copy that has a library of its own already (it was started, or took one before)
// keeps it: nothing is copied over it.
// rekordbox's own login (Options::takeLogin; core/portable_paths.h "Login") goes along when asked for, with the
// library or without (takeLogin: a fresh copy, or one that keeps its library); a copy that has a login keeps it.
// Without it, nothing of the login is in the copy: one it had is taken out (leaveLogin; that is how a login is
// removed from a stick before it is given away), in the copy for the other system in the same folder too.
std::string takeProblem(const std::string& made);  // "" or why it can't be done now (rekordbox is open: checked before anything is made)
uint64_t takeSize(const std::string& made, uint64_t block = 0);  // how much would be copied (0: nothing); block: as install_mac's treeSize
std::string takeData(const std::string& made, bool withLogin, const Step& step, double from, double to);  // "" or what went wrong; progress from..to
std::string takeLogin(const std::string& made, const Step& step, double at);  // the login alone; "" or what went wrong
void leaveLogin(const std::string& made, const Step& step, double at);        // no login in the copy (takeData without it does this itself)
bool portableLoggedIn(const std::string& made);  // whether a copy holds a login (for either system: they share it)
// Whether a folder without portable.txt holds nothing but what a portable copy is made of (one that failed halfway,
// or was made by an earlier patcher for the other system): it can be made there again. payload: a folder whose
// files a copy has too ("" for none).
bool portableLeftovers(const std::string& folder, const std::string& payload = "");
std::string portableNote();  // portable.txt's text (the same from both platforms' patchers: one folder can hold both copies)

// Shared: opens the window and looks for rekordbox (patcher.cpp).
void start();
bool windowOpen();  // the app quits once the window is closed (and nothing is being installed)
bool busy();
// Without a window: --check prints what the window would show, --install / --uninstall do it, --portable <folder>
// makes a portable copy there and --portable-fresh <folder> one that starts without this computer's library and
// settings (for testing and scripts; PLATENDOOS_DEST=<path> installs elsewhere,
// PLATENDOOS_SOURCE=<rekordbox.app, on Windows rekordbox.exe> takes that rekordbox instead of the installed one,
// PLATENDOOS_FLX4=0 leaves the FLX4 mapping out, PLATENDOOS_LOGIN=0 the rekordbox login). The exit status.
// The command line: --check | --install | --uninstall | --portable <folder> | --portable-fresh <folder>, each with
// an optional --rekordbox <app> (the rekordbox to use instead of the newest installed, as the window's choice).
int cli(const std::vector<std::string>& args);

}  // namespace patcher
