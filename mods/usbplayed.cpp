// usbplayed: the green "played" mark in the track lists for tracks played straight from a USB stick, in Performance
// mode, as rekordbox gives tracks played from the collection. (Issue #2.)
//
// How rekordbox does it for the collection:
//  - the rule: each deck's UiPlayer has a PlayHistoryManager (a juce::Timer). A load gives it the track's id and browse
//    type (+0x2c, +0x30: UiPlayer::eventLoadFile); playing starts its countdown, Preferences > Browse "played time"
//    seconds (SettingIF::getCurrentPlayedTime, startCountDown); a pause or unload stops it. When it runs out,
//    timerCallback adds the track to the play history (DatabaseIF::addTrackToPlayHistory → the collection controller's
//    updatePlayedStatus) — unless the browse type is 2, a device: then it does nothing at all. That is why a track
//    played from a stick never gets the mark.
//  - the mark: bit 3 (0x8) of the RowDataTrack's flags (+0x3f8) in the collection controller's row cache (bit 4 is the
//    LINK EXPORT one). ListViewer::paintTextColumn (and the other column painters) read it from the row they paint, in
//    Performance mode, and pick the played colour from it. The lists' rows are the ListViewer's own RowDataTracks
//    (getRowByIndex), so the bit works on any list's rows, a device list's too: rekordbox never sets it there.
//  - the reset: the "played" section of Preferences > View (ViewBrowsePlayedColorComponent) asks "reset all coloring of
//    played tracks?" and on OK calls DatabaseIF::clearAllDjPlayedStatus, which clears bit 3 in every cached row.
//    rekordbox keeps the played ids across restarts (db::PlayedSettingFile, saved when it quits).
//
// With this:
//  - PlayHistoryManager's timerCallback (vtable slot) first looks at what it holds: a device track (type 2) whose
//    countdown ran out is played by rekordbox's own rule. The deck holding that id on a device gives the device and
//    its row (DatabaseIF::getRowDataTrack(id, row, 2, device)), whose file path on the stick is what is remembered (with
//    the id, for a quick first check). Then rekordbox's own timerCallback runs as before.
//  - every 0.25 s the device lists' rows (lists whose BrowseProperty has browse type 2) get bit 3 set for the
//    remembered tracks and cleared for the others; a list whose rows changed is repainted. rekordbox draws the rest.
//  - the reset: the played section's buttonClicked (vtable slots) is wrapped. Whether the DJ said OK can't be seen
//    from outside the dialog, so a cached collection row is used as a witness: one that has bit 3 set, or, when no
//    collection track is played, the first row with the bit set for the length of the dialog and taken off again if
//    the reset didn't happen. Cleared after the click: the reset happened, and the USB marks go too.
//  - nothing is written to the collection (master.db, the played-settings file) or the stick: the bits live in the
//    lists' rows in memory; the remembered paths are kept in <configDir>/usbplayed.txt (usbplayed_keep, as rekordbox
//    keeps its own marks across restarts).
// Windows: the same, through the per-build table (tools/win/verify/usbplayed.out.json). MSVC's
// ViewBrowsePlayedColorComponent has buttonClicked only in its juce::Button::Listener vtable (the subobject mac's
// __ZThn240_ thunk points at), found by the method's address and the vtable's RTTI locator (msvcVtableSlot).
//   config: usbplayed=0 for rekordbox's own behaviour (at the next start)
#include "../core/rbmod.h"
#include "../core/plat.h"
#include "../core/settings.h"
#include <string.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace rbm;

namespace {

volatile bool g_on = true;

namespace opt {
const Setting keep{"usbplayed_keep", true,
    {.label = "Remember played tracks after a restart",
     .help = "As rekordbox does for collection tracks. Off: the marks last until rekordbox quits."}};
const Setting log{"usbplayed_log", false, {.label = "Log each countdown and list update", .debug = true}};
}  // namespace opt

const int kBrowseDevice = 2;  // db::_browse_type of a device (USB / SD); what timerCallback compares with

// ---- rekordbox ----------------------------------------------------------------------------------------------------

// UiPlayer::PlayHistoryManager: its timerCallback (juce::Timer's slot), the deck, the loaded track's id and browse type
// (timerCallback reads id, type, id; the constructor stores the deck, as ePlayerID + 1 below 4, else 0).
const char* const kTimer = "__ZN6djplay8UiPlayer18PlayHistoryManager13timerCallbackEv";
const Addr A_historyVt{"__ZTVN6djplay8UiPlayer18PlayHistoryManagerE"};
const Offset V_historyTimer{0x10, "__ZTVN6djplay8UiPlayer18PlayHistoryManagerE", "vt:__ZN6djplay8UiPlayer18PlayHistoryManager13timerCallbackEv", 0};
const Offset O_historyId{0x2c, kTimer, "ldr x19", 0};
const Offset O_historyType{0x30, kTimer, "ldr x19", 1};
const Offset O_historyDeck{0x28, "__ZN6djplay8UiPlayer18PlayHistoryManagerC1Ei", "str x0", 1};

// Preferences > View's played section: buttonClicked, in the primary vtable and in its juce::Button::Listener part
// (the slot a button calls). Windows: in the Listener's vtable only.
const Addr A_colourVt{"__ZTV30ViewBrowsePlayedColorComponent"};
#ifndef _WIN32
const Offset V_colourClick{0x1a8, "__ZTV30ViewBrowsePlayedColorComponent", "vt:__ZN30ViewBrowsePlayedColorComponent13buttonClickedEPN4juce6ButtonE", 0};
const Offset V_colourClickListener{0x1d0, "__ZTV30ViewBrowsePlayedColorComponent", "vt:__ZThn240_N30ViewBrowsePlayedColorComponent13buttonClickedEPN4juce6ButtonE", 0};
#else
const Addr A_colourClick{"__ZN30ViewBrowsePlayedColorComponent13buttonClickedEPN4juce6ButtonE"};
#endif

// The decks' items (as usbphrases): PlayerAccessor::getMovableItemBasicInfo(ePlayerID) → +0 browse type, +4 the
// device's handle, +0x20 the track's id on it.
const Addr A_deckItem{"__ZN6browse14PlayerAccessor23getMovableItemBasicInfoEN6djplay9ePlayerIDE"};
const size_t O_itemType = 0x0, O_itemDevice = 0x4;
const Offset O_itemId{0x20, "__ZN6djplay8DjplayDB12createObjectEPN2db20MovableItemBasicInfoE", "ldr", 2};

// The database: DatabaseIF (its first field the DatabaseMediator), a device's row, the collection controller and its
// row cache (rekordboxDBController::clearAllPlayedStatus: the state it acts in, 0 or 3; the cache, a
// juce::Array<RowDataTrack*>*; the bit it clears).
const Addr A_dbHolder{"SingletonHolder<DatabaseIF>", [] { return singleton("__ZN11DetailColorC2Ev", "__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv"); }};
const Addr A_dbGet{"__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv"};
const Addr A_getRow{"__ZN2db10DatabaseIF15getRowDataTrackEjRNS_12RowDataTrackENS_12_browse_typeEl"};
const Addr A_mainCtl{"__ZN2db16DatabaseMediator16mainDBControllerEv"};
const Addr A_rowCtor{"__ZN2db12RowDataTrackC2Ev"};
const Addr A_rowDtor{"__ZN2db12RowDataTrackD2Ev"};
const size_t S_rowDataTrack = 0x4e0;
const char* const kClearAll = "__ZN2db21rekordboxDBController20clearAllPlayedStatusEv";
const Offset O_ctlState{0x44, kClearAll, "ldr", 0};
const Offset O_ctlCache{0x88, kClearAll, "ldr", 1};
#ifndef _WIN32
const Offset B_played{3, kClearAll, "tb", 0};
#else
const size_t B_played = 3;  // (Windows clearAllPlayedStatus: test byte [row+0x3f8], 8; verified with its fields)
#endif
const size_t O_arraySize = 0xc;  // juce::Array: data, allocated, used

// A row: its id and flags (the file path: core's trackPath).
const Offset O_rowId{0x8, "__ZNK2db12RowDataTrack5refIDEv", "add x0", 0};
const Offset O_rowFlags{0x3f8, "__ZNK2db12RowDataTrack17isAnalysisEnabledEv", "ldr x0", 1};

// A ListViewer's BrowseProperty and its browse type.
const Offset O_lvBrowseProp{0xf0, "__ZNK6browse10ListViewer14canPlayPreviewEv", "add x0", 0};
const Addr A_browseType{"__ZNK6browse14BrowseProperty13getBrowseTypeEv"};

void* dbif() { return at<void* (*)(uintptr_t)>(A_dbGet)(A_dbHolder + g_slide); }
uint32_t playedBit() { return 1u << B_played; }

// ---- the played tracks --------------------------------------------------------------------------------------------

std::unordered_map<std::string, unsigned> g_played;  // the stick's file paths of the played tracks, and their ids
std::unordered_set<unsigned> g_ids;  // those ids (a quick first check for a row: ids repeat across sticks)
bool g_clear = false;                // the lists may still show marks that are gone (after a reset)

std::string listFile() { return plat::configDir() + "/usbplayed.txt"; }

// "<id>\t<path>" per line
void save() {
    if (!opt::keep.on()) {
        std::error_code ec;
        std::filesystem::remove(plat::fsPath(listFile()), ec);
        return;
    }
    std::string out;
    for (const auto& [path, id] : g_played) out += std::to_string(id) + "\t" + path + "\n";
    if (!plat::writeFileAtomic(listFile(), out.data(), out.size())) logf("usbplayed: can't write %s", listFile().c_str());
}

void load() {
    std::string f;
    if (!opt::keep.on() || !plat::readFile(listFile(), &f)) return;
    size_t at = 0;
    while (at < f.size()) {
        size_t nl = f.find('\n', at);
        if (nl == std::string::npos) nl = f.size();
        std::string line = f.substr(at, nl - at);
        at = nl + 1;
        size_t tab = line.find('\t');
        if (tab == std::string::npos || tab + 1 >= line.size()) continue;
        unsigned id = (unsigned)strtoul(line.c_str(), nullptr, 10);
        if (!id) continue;
        g_played[line.substr(tab + 1)] = id;
        g_ids.insert(id);
    }
    if (!g_played.empty()) logf("usbplayed: %zu played USB tracks remembered from before", g_played.size());
}

void add(const std::string& path, unsigned id) {
    g_played[path] = id;
    g_ids.insert(id);
    save();
}

void forget(const char* why) {
    if (g_played.empty()) return;
    logf("usbplayed: %zu played USB tracks forgotten (%s)", g_played.size(), why);
    g_played.clear();
    g_ids.clear();
    g_clear = true;
    save();
}

// The track's path on the device, "" if the device has no such row (main thread).
std::string devicePath(int dev, unsigned id) {
    alignas(16) char row[S_rowDataTrack + 0x100];
    at<void (*)(void*)>(A_rowCtor)(row);
    bool ok = at<bool (*)(void*, unsigned, void*, int, long)>(A_getRow)(dbif(), id, row, kBrowseDevice, dev);
    const char* p = ok ? trackPath(row) : nullptr;
    std::string path = p ? p : "";
    at<void (*)(void*)>(A_rowDtor)(row);
    return path;
}

void remember(unsigned id, int dev, int deck) {
    std::string path = devicePath(dev, id);
    if (path.empty()) {
        logf("usbplayed: deck %d: no row for device %d's track %u", deck + 1, dev, id);
        return;
    }
    auto it = g_played.find(path);
    if (it != g_played.end() && it->second == id) return;
    logf("usbplayed: deck %d: played %s (device %d, track %u)", deck + 1, path.c_str(), dev, id);
    add(path, id);
}

// A device track's countdown ran out on the deck whose PlayHistoryManager says deckPlus1 (ePlayerID + 1). The deck
// holding that id on a device (another deck can hold the same id from another stick: then the manager's own deck).
void played(unsigned id, int deckPlus1) {
    std::vector<int> decks;
    for (int i = 0; i < deckCount(); i++) {
        const char* item = at<const char* (*)(int)>(A_deckItem)(i);
        if (item && *(const int*)(item + O_itemType) == kBrowseDevice && *(const unsigned*)(item + O_itemId) == id)
            decks.push_back(i);
    }
    if (decks.size() > 1)
        for (int d : decks)
            if (d == deckPlus1 - 1) decks = {d};
    if (decks.empty()) {
        logf("usbplayed: device track %u played, but no deck holds it now", id);
        return;
    }
    for (int d : decks) {
        const char* item = at<const char* (*)(int)>(A_deckItem)(d);
        remember(id, *(const int*)(item + O_itemDevice), d);
    }
}

// ---- PlayHistoryManager::timerCallback ----------------------------------------------------------------------------

using TimerFn = void (*)(void*);
TimerFn g_origTimer;

void onHistoryTimer(void* manager) {
    if (g_on) {
        const char* m = (const char*)manager;
        unsigned id = *(const unsigned*)(m + O_historyId);
        int type = *(const int*)(m + O_historyType);
        if (opt::log.on()) logf("usbplayed: deck %d's played countdown ran out: track %u, browse type %d", *(const int*)(m + O_historyDeck), id, type);
        if (id && type == kBrowseDevice) played(id, *(const int*)(m + O_historyDeck));
    }
    g_origTimer(manager);  // rekordbox's own: for a device track it does nothing
}

// ---- the reset (Preferences > View, played) -----------------------------------------------------------------------

struct Witness {
    char* row = nullptr;
    bool lent = false;  // its bit was set for the dialog
};

char** cacheRows(int* n) {
    *n = 0;
    void** db = (void**)dbif();
    if (!db || !*db) return nullptr;
    char* ctl = at<char* (*)(void*)>(A_mainCtl)(*db);
    if (!ctl) return nullptr;
    int state = *(const int*)(ctl + O_ctlState);
    if (state != 0 && state != 3) return nullptr;  // clearAllPlayedStatus does nothing then
    char* arr = *(char**)(ctl + O_ctlCache);
    if (!arr) return nullptr;
    *n = *(const int*)(arr + O_arraySize);
    return *(char***)arr;
}

Witness witnessBefore() {
    Witness w;
    int n;
    char** rows = cacheRows(&n);
    if (!rows || n <= 0) return w;
    for (int i = 0; i < n; i++)
        if (rows[i] && (*(uint32_t*)(rows[i] + O_rowFlags) & playedBit())) {
            w.row = rows[i];
            return w;
        }
    if (!rows[0]) return w;
    w.row = rows[0];
    w.lent = true;
    *(uint32_t*)(w.row + O_rowFlags) |= playedBit();
    return w;
}

// Whether the reset happened; gives back a lent bit.
bool witnessAfter(const Witness& w) {
    if (!w.row) return false;
    int n;
    char** rows = cacheRows(&n);
    bool there = false;
    for (int i = 0; rows && i < n && !there; i++) there = rows[i] == w.row;
    if (!there) {
        logf("usbplayed: the collection's rows changed during the played reset dialog: can't tell whether it reset");
        return false;
    }
    uint32_t& flags = *(uint32_t*)(w.row + O_rowFlags);
    bool reset = !(flags & playedBit());
    if (!reset && w.lent) flags &= ~playedBit();
    return reset;
}

using ClickFn = void (*)(void*, void*);
ClickFn g_origClick, g_origClickListener;

void clicked(ClickFn orig, void* self, void* button) {
    if (!g_on) return orig(self, button);
    Witness w = witnessBefore();
    orig(self, button);  // the dialog (modal) and the reset, if asked for
    if (witnessAfter(w)) forget("rekordbox's played marks were reset");
}
#ifndef _WIN32
void onClick(void* self, void* button) { clicked(g_origClick, self, button); }
#endif
void onClickListener(void* self, void* button) { clicked(g_origClickListener, self, button); }

// ---- the lists ----------------------------------------------------------------------------------------------------

bool deviceList(void* lv) {
    return at<int (*)(const void*)>(A_browseType)((const char*)lv + O_lvBrowseProp) == kBrowseDevice;
}

void markLists() {
    if (g_ids.empty() && !g_clear) return;
    uint32_t bit = playedBit();
    int set = 0, cleared = 0;
    forEachListViewer([&](void* comp, void* lv) {
        if (!deviceList(lv)) return;
        bool changed = false;
        for (int i = 0, n = listRows(lv); i < n; i++) {
            char* row = (char*)listRow(lv, i);
            if (!row) continue;
            uint32_t& flags = *(uint32_t*)(row + O_rowFlags);
            bool want = false;
            if (g_ids.count(*(const unsigned*)(row + O_rowId))) {
                const char* p = trackPath(row);
                want = p && g_played.count(p);
            }
            if (want == !!(flags & bit)) continue;
            flags ^= bit;
            changed = true;
            (want ? set : cleared)++;
        }
        if (changed) repaintComponent(comp);
    });
    g_clear = false;
    if ((set || cleared) && opt::log.on()) logf("usbplayed: lists: %d rows marked, %d unmarked", set, cleared);
}

// ---- setup --------------------------------------------------------------------------------------------------------

bool patch(uintptr_t vt, size_t slot, void* fn, void** orig, const char* what) {
    void** s = (void**)(at<char*>(vt) + 0x10 + slot);
    if (*s == fn) return true;
    void* old = patchSlot(s, fn);
    if (!old) {
        logf("usbplayed: could not patch %s", what);
        return false;
    }
    *orig = old;
    return true;
}

// Test commands (command-usbplayed in the config folder): "state" (the remembered tracks and the device lists),
// "mark <path>" (remember a track as if its countdown had run out: a device list's row path), "forget".
void testCommand() {
    std::string c = devCommand("usbplayed");
    if (c.empty()) return;
    if (c == "state") {
        logf("usbplayed: %zu played tracks", g_played.size());
        for (const auto& [path, id] : g_played) logf("usbplayed:   %u %s", id, path.c_str());
        for (int i = 0; i < deckCount(); i++) {
            const char* item = at<const char* (*)(int)>(A_deckItem)(i);
            if (item)
                logf("usbplayed: deck %d item type %d dev %d id %u", i + 1, *(const int*)(item + O_itemType),
                     *(const int*)(item + O_itemDevice), *(const unsigned*)(item + O_itemId));
        }
        forEachListViewer([&](void*, void* lv) {
            int n = listRows(lv), marked = 0;
            for (int i = 0; i < n; i++)
                if (const char* row = listRow(lv, i)) marked += !!(*(const uint32_t*)(row + O_rowFlags) & playedBit());
            logf("usbplayed: list %p: browse type %d, %d rows, %d marked played", lv,
                 at<int (*)(const void*)>(A_browseType)((const char*)lv + O_lvBrowseProp), n, marked);
        });
    } else if (!c.compare(0, 5, "mark ")) {
        std::string path = c.substr(5);
        forEachListViewer([&](void*, void* lv) {
            if (!deviceList(lv)) return;
            for (int i = 0, n = listRows(lv); i < n; i++) {
                const char* row = listRow(lv, i);
                const char* p = row ? trackPath(row) : nullptr;
                if (!p || path != p) continue;
                logf("usbplayed: marked %s (test command)", path.c_str());
                add(path, *(const unsigned*)(row + O_rowId));
                return;
            }
        });
    } else if (c == "forget") {
        forget("test command");
    }
}

void tick() {
    static double last;
    double t = now();
    if (!g_on || t - last < 0.25) return;
    last = t;
    static bool patched;
    if (!patched) {
        patched = true;
        if (!patch(A_historyVt, V_historyTimer, (void*)&onHistoryTimer, (void**)&g_origTimer, "PlayHistoryManager::timerCallback")) {
            g_on = false;
            return;
        }
        // without these the marks only miss rekordbox's reset
#ifndef _WIN32
        patch(A_colourVt, V_colourClick, (void*)&onClick, (void**)&g_origClick, "the played reset (buttonClicked)");
        patch(A_colourVt, V_colourClickListener, (void*)&onClickListener, (void**)&g_origClickListener,
              "the played reset (Button::Listener::buttonClicked)");
#else
        void** slot = msvcVtableSlot(A_colourVt, A_colourClick + g_slide, thisDelta(A_colourClick));
        void* old = slot ? patchSlot(slot, (void*)&onClickListener) : nullptr;
        if (old) g_origClickListener = (ClickFn)old;
        else logf("usbplayed: could not patch the played reset (Button::Listener::buttonClicked)");
#endif
    }
    testCommand();
    markLists();
}

void init() {
    if (!g_on) return;
    load();
    if (!opt::keep.on()) save();  // (removes a list kept before)
    logf("usbplayed: played marks for tracks played from USB sticks");
}

}  // namespace

RBM_MOD({.name = "usbplayed", .init = init, .tick = tick, .enabled = &g_on,
         .title = "Played marks for USB tracks",
         .about = "A track played straight from a USB stick gets rekordbox's played colour in the stick's lists, as a "
                  "collection track does (Performance mode). Nothing is written to your collection or the stick.",
         .area = "lists", .order = 40, .live = true});  // (Windows: a real stick's track marked on the PC, 7.2.19, 2026-12-03)
