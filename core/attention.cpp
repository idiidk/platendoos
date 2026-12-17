// Needs attention (rbmod.h "needs attention"): the items mods raise, and core's own disk check.
#include "rbmod.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>

namespace rbm::attention {

namespace {  // file-local

struct Entry {
    Item item;
    double until = 0;  // plat::monotonic() it goes at (0: only by clear)
};
// (function statics: the hook-less start in image_mac.mm raises an item before this file's static initialisers may have run)
struct Store {
    std::mutex lock;
    std::map<std::string, Entry> items;  // (lock)
    std::atomic<uint64_t> gen{0};
};
Store& st() {
    static Store* s = new Store;  // (never destroyed: raised from threads that may outlive exit's destructors)
    return *s;
}

const char* levelName(Level l) { return l == Problem ? "problem" : "warning"; }

// Takes out the items whose time is up (st().lock held); what went, for the log.
void sweep(std::vector<std::string>* gone) {
    double t = plat::monotonic();
    for (auto it = st().items.begin(); it != st().items.end();) {
        if (it->second.until > 0 && t >= it->second.until) {
            gone->push_back(it->first);
            it = st().items.erase(it);
        } else ++it;
    }
    if (!gone->empty()) st().gen++;
}
void logGone(const std::vector<std::string>& gone) {
    for (const std::string& k : gone) logf("attention: %s is over", k.c_str());
}

}  // namespace

void raise(const char* key, Level level, const std::string& text, const std::string& todo, double seconds) {
    if (!key || !*key) return;
    bool changed, logIt;
    {
        std::lock_guard<std::mutex> l(st().lock);
        Entry& e = st().items[key];
        changed = e.item.key.empty() || e.item.level != level || e.item.text != text || e.item.todo != todo;
        logIt = e.item.key.empty() || e.item.level != level;  // (a text that only counts down, "7.9 GB free", isn't logged again)
        if (e.item.key.empty()) e.item.key = key, e.item.since = now();
        e.item.level = level, e.item.text = text, e.item.todo = todo;
        e.until = seconds > 0 ? plat::monotonic() + seconds : 0;
        if (changed) st().gen++;
    }
    if (logIt) logf("attention: %s (%s): %s%s%s", key, levelName(level), text.c_str(), todo.empty() ? "" : " / ", todo.c_str());
}

void clear(const char* key) {
    bool had;
    {
        std::lock_guard<std::mutex> l(st().lock);
        had = st().items.erase(key ? key : "") != 0;
        if (had) st().gen++;
    }
    if (had) logf("attention: %s is over", key);
}

std::vector<Item> items() {
    std::vector<Item> out;
    std::vector<std::string> gone;
    {
        std::lock_guard<std::mutex> l(st().lock);
        sweep(&gone);
        for (auto& kv : st().items) out.push_back(kv.second.item);
    }
    logGone(gone);
    std::stable_sort(out.begin(), out.end(), [](const Item& a, const Item& b) {
        return a.level != b.level ? a.level > b.level : a.since < b.since;
    });
    return out;
}

uint64_t generation() {
    std::vector<std::string> gone;
    {
        std::lock_guard<std::mutex> l(st().lock);
        sweep(&gone);
    }
    logGone(gone);
    return st().gen;
}

// ---- the disk check ---------------------------------------------------------------------------

// The volume that holds the home folder (rekordbox's library and analysis files, macOS's swap) and the one that holds
// the mods' cache folder (the default place of the stem cache, recordings): usually the same. On a worker thread every
// 30 s (statfs is quick on an internal disk, but a home folder on a network share may not be).
namespace {
constexpr double kWarnGb = 10, kProblemGb = 3;
constexpr double kUsbWarnGb = 2, kUsbProblemGb = 0.5;

void checkDisk() {
    bool portable = !plat::portableDir().empty();
    bool alert = false;
    Level worstLevel = Warn;
    double worstGb = 0;
    for (const std::string& path : {plat::homeDir(), plat::cacheDir()}) {
        uint64_t f = plat::diskFree(path);  // (0: unknown)
        if (!f) continue;
        bool usb = portable || plat::externalVolume(path);
        double warnGb = usb ? kUsbWarnGb : kWarnGb;
        double problemGb = usb ? kUsbProblemGb : kProblemGb;
        double gb = f / 1e9;
        if (gb >= warnGb) continue;
        Level lvl = gb < problemGb ? Problem : Warn;
        if (!alert || lvl > worstLevel || (lvl == worstLevel && gb < worstGb)) {
            alert = true;
            worstLevel = lvl;
            worstGb = gb;
        }
    }
    if (!alert) return clear("disk");
    char text[96];
    snprintf(text, sizeof text, "The disk is nearly full: %.1f GB free", worstGb);
    raise("disk", worstLevel, text,
          worstLevel == Problem ? "Free some space now: analyses, stems and rekordbox's library can fail to save."
                                : "Free some space, or lower the disk space for stems in Preferences.",
          0);
}
}  // namespace

void start() {
    static std::atomic<bool> busy{false};
    auto check = [] {
        if (busy.exchange(true)) return;  // (the last one still runs)
        plat::background([] {
            checkDisk();
            busy = false;
        });
    };
    plat::onMainAfter(5, check);
    plat::everyOnMain(30, check);
}

}  // namespace rbm::attention
