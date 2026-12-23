// spotifymeta: fills in blank BPM, Key, and Genre cells on Spotify Search and un-imported Spotify playlist rows
// whenever Platendoos already knows them (from your collection database, bettergrid, betterkey, or genres).
// Zero new binary hooks: plugs into core/columns.cpp's ListViewer::getString hook on both macOS and Windows.
//   config: spotifymeta=0 to disable
//           spotifymeta_bpm=1     fill blank BPM cells
//           spotifymeta_key=1     fill blank Key cells
//           spotifymeta_genre=1   fill blank Genre cells
#include "../core/rbmod.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <unordered_map>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting bpm{"spotifymeta_bpm", true, {.label = "Show known BPM on blank Spotify rows"}};
const Setting key{"spotifymeta_key", true, {.label = "Show known Key on blank Spotify rows"}};
const Setting genre{"spotifymeta_genre", true, {.label = "Show known Genre on blank Spotify rows"}};
}  // namespace opt

static volatile bool g_on = true;

namespace {
struct CachedMeta {
    std::string bpm, key, genre;
    double at = 0;
};
}  // namespace

// Main-thread O(1) cache so 60 fps list painting never touches SQLite per frame.
static std::unordered_map<std::string, CachedMeta> g_cache;
static const size_t kMaxCache = 4096;
static const double kTtl = 12.0;

// Key index (0..23: C..B major, Cm..Bm minor, matching keycnn::kKeyNames) -> Camelot string (e.g. "8B", "5A").
static std::string keyIndexToCamelot(int idx) {
    if (idx < 0 || idx >= 24) return "";
    return formatKey(idx % 12, idx >= 12, true);
}

static const CachedMeta& lookup(const std::string& uri) {
    double t = now();
    auto it = g_cache.find(uri);
    if (it != g_cache.end() && t - it->second.at < kTtl) return it->second;
    if (g_cache.size() >= kMaxCache) g_cache.clear();

    CachedMeta m;
    m.at = t;

    CollectionTrack ct;
    bool inCol = collectionTrack(uri, &ct);
    if (inCol && ct.bpm > 0) {
        char buf[32];
        snprintf(buf, sizeof buf, "%.2f", ct.bpm);
        m.bpm = buf;
    } else {
        std::string nb = trackNote(uri, "bt_bpm");
        double v = nb.empty() ? 0 : atof(nb.c_str());
        if (v >= 30 && v <= 300) {
            char buf[32];
            snprintf(buf, sizeof buf, "%.2f", v);
            m.bpm = buf;
        }
    }

    if (inCol && !ct.key.empty()) {
        m.key = ct.key;
    } else {
        std::string nk = trackNote(uri, "cnn_key");
        if (!nk.empty()) m.key = keyIndexToCamelot(atoi(nk.c_str()));
    }

    if (auto knownGenre = service<bool (*)(const char*, std::string*, bool*)>("genres.known")) {
        std::string g;
        bool written = false;
        if (knownGenre(uri.c_str(), &g, &written) && !g.empty()) m.genre = std::move(g);
    }

    return (g_cache[uri] = std::move(m));
}

static std::string cellFallback(const char* track, int col) {
    if (!g_on || !track || !plat::isMainThread()) return "";
    if (col == 29 && !opt::bpm.integer()) return "";
    if (col == 34 && !opt::key.integer()) return "";
    if (col == 24 && !opt::genre.integer()) return "";
    const char* uri = trackPath(track);
    if (!uri || strncmp(uri, "spotify:", 8) != 0) return "";
    const CachedMeta& m = lookup(uri);
    if (col == 29) return m.bpm;
    if (col == 34) return m.key;
    if (col == 24) return m.genre;
    return "";
}

RBM_PROVIDE("spotifymeta", "spotifymeta.cell", cellFallback, &g_on);
RBM_MOD({.name = "spotifymeta", .enabled = &g_on,
         .title = "Spotify metadata overlay",
         .about = "Fills blank BPM, Key and Genre cells on Spotify Search and un-imported playlists from tracks Platendoos already knows.",
         .area = "spotify", .order = 35, .live = true});
