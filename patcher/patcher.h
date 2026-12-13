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
// rekordbox there (Windows: tools/win/portable.cpp; macOS: core/plat_mac.mm portableStart).
// The window is ui/patcher.html (core/webui.h); patcher.cpp is the shared logic, install_mac.mm / install_win.cpp
// the platform parts.
#pragma once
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
};

// A progress line for the window and how far the whole job is (0..1); any thread.
using Step = std::function<void(const std::string& line, double progress)>;

// Platform parts.
Target find();
std::string install(const Target& t, const Options& o, const Step& step);  // "" or what went wrong (background thread)
std::string uninstall(const Target& t, const Step& step);
// A portable copy in folder (its "platendoos" subfolder, or folder itself when that is a portable copy already,
// which is then updated and keeps its data). *made: the portable folder. "" or what went wrong (background thread).
std::string makePortable(const Target& t, const Options& o, const std::string& folder, const Step& step, std::string* made);
std::string portableConfigFile(const std::string& made);  // the config inside a portable copy
void pickFolder(std::function<void(const std::string&)> done);  // the system's folder chooser (main thread; "" cancelled)
void launch(const Target& t);
void reveal(const std::string& path);
void onMain(std::function<void()> fn);
void background(std::function<void()> fn);
void quit();
std::string platformName();  // "macOS" / "Windows"
std::string payloadDir();    // the files platendoos is made from
std::string patcherVersion();
std::string configFile();    // platendoos's config (core/core.cpp): mac ~/Library/Application Support/rekordbox-mods/config.txt,
                             // win %APPDATA%\rekordbox-mods\config.txt

// Shared (patcher.cpp). The per-mod list from which hooks this rekordbox has (found[i] for hooks.def's hook i;
// mac: which platform).
std::vector<Check> modChecks(const std::vector<bool>& found, bool mac);
std::string humanSize(double bytes);

// Shared: opens the window and looks for rekordbox (patcher.cpp).
void start();
bool windowOpen();  // the app quits once the window is closed (and nothing is being installed)
bool busy();
// Without a window: --check prints what the window would show, --install / --uninstall do it, --portable <folder>
// makes a portable copy there (for testing and scripts; PLATENDOOS_DEST=<path> installs elsewhere,
// PLATENDOOS_SOURCE=<rekordbox.app, on Windows rekordbox.exe> takes that rekordbox instead of the installed one,
// PLATENDOOS_FLX4=0 leaves the FLX4 mapping out). The exit status.
int cli(const std::string& cmd, const std::string& arg);

}  // namespace patcher
