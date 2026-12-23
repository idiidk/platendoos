// bpmdelta: a sortable "BPM Δ" column in the track list showing how far each track's tempo is from the master deck.
//
// Displays the percentage pitch change needed to match the master deck's BPM (e.g. "+2.4%", "-1.8%", or "+1.2% 2×"
// when matching at half/double tempo), and sorts by |Δ%| so the closest-tempo tracks float to the top of any playlist
// or Spotify search. Re-sorts live as the master tempo moves.
//   config: bpmdelta=0 to disable
//           bpmdelta_title=BPM Δ      header name
//           bpmdelta_halftime=1       also match half/double tempo (½× / 2×)
#include "../core/rbmod.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <atomic>
#include <string>

using namespace rbm;

// Its settings (core/settings.h): what the settings window and the config file's list show of them.
namespace opt {
const Setting title{"bpmdelta_title", "BPM Δ", {.label = "Title of the column"}};
const Setting halftime{"bpmdelta_halftime", true, {.label = "Also match half and double tempo (½× / 2×)"}};
}  // namespace opt

static const int kColumnId = 54;  // unused by rekordbox (54-57; 55=keycolumn, 56=betterkey, 57=bettergrid)

static volatile bool g_on = true;
static double g_lastMaster = 0;
static std::atomic<double> g_sortedMaster{0};
static std::atomic<bool> g_halftime{true};
static double g_timerMaster = 0;
static double g_refreshedAt = 0;
static double g_sortedAt = 0;

static double bpmOf(const char* track) {
    double b = trackBpm(track);
    if (b > 0) return b;
    const char* uri = trackPath(track);
    if (!uri || !*uri) return 0;
    std::string note = trackNote(uri, "bt_bpm");
    if (note.empty()) return 0;
    double nb = atof(note.c_str());
    return (nb >= 30 && nb <= 300) ? nb : 0;
}

static bool deltaFor(const char* track, double mb, bool halfDouble, double* pctOut, const char** tagOut) {
    if (mb <= 0) return false;
    double tb = bpmOf(track);
    if (tb <= 0) return false;
    double best = (mb - tb) / tb * 100.0;
    const char* tag = "";
    if (halfDouble) {
        double d2 = (mb - tb * 2.0) / (tb * 2.0) * 100.0;
        if (fabs(d2) < fabs(best)) best = d2, tag = " 2×";
        double dh = (mb - tb * 0.5) / (tb * 0.5) * 100.0;
        if (fabs(dh) < fabs(best)) best = dh, tag = " ½×";
    }
    *pctOut = best;
    if (tagOut) *tagOut = tag;
    return true;
}

static std::string text(const char* track) {
    double pct = 0;
    const char* tag = "";
    if (!deltaFor(track, g_lastMaster, g_halftime.load(std::memory_order_relaxed), &pct, &tag)) return "";
    if (fabs(pct) < 0.05) pct = 0.0;
    char buf[32];
    if (pct == 0.0) snprintf(buf, sizeof buf, "0.0%%%s", tag);
    else snprintf(buf, sizeof buf, "%+.1f%%%s", pct, tag);
    return buf;
}

static int compare(const char* a, const char* b) {
    double mb = g_sortedMaster.load(std::memory_order_relaxed);
    bool hd = g_halftime.load(std::memory_order_relaxed);
    double pa = 0, pb = 0;
    bool oka = deltaFor(a, mb, hd, &pa, nullptr);
    bool okb = deltaFor(b, mb, hd, &pb, nullptr);
    if (!oka) return okb ? 1 : 0;  // tracks without BPM sort to the bottom
    if (!okb) return -1;
    double aa = fabs(pa), ab = fabs(pb);
    if (fabs(aa - ab) < 1e-4) return (pa > pb) - (pa < pb);
    return aa < ab ? -1 : 1;
}

static std::string title() { return opt::title.text(); }

static void tick() {
    bool hd = opt::halftime.integer() != 0;
    bool hdChanged = hd != g_halftime.exchange(hd, std::memory_order_relaxed);
    double mb = masterBpm(), t = now();
    g_lastMaster = mb;
    bool moved = fabs(mb - g_timerMaster) >= 0.05 || hdChanged;
    if (moved && t - g_refreshedAt >= 0.25) {
        g_timerMaster = mb;
        g_refreshedAt = t;
        bool sort = hdChanged || t - g_sortedAt >= 1.0;
        if (sort) g_sortedMaster = mb, g_sortedAt = t;
        refreshColumn(kColumnId, sort);
    } else if (!moved && fabs(mb - g_sortedMaster.load()) >= 0.05 && t - g_refreshedAt >= 0.3) {
        g_sortedMaster = mb, g_sortedAt = t;
        refreshColumn(kColumnId, true);
    }
}

#ifdef _WIN32
namespace rbm { void modOffForHooks(const char* mod); }
static void init() {
    const HookId need[] = {HK_paint_getString, HK_sorter_setCompFunc, HK_header_restore1, HK_header_restore2, HK_header_restore3,
                           HK_header_restore4, HK_column_index1};
    for (HookId h : need)
        if (!hookPatched(h)) {
            logf("bpmdelta: off, a rekordbox hook it needs has no site in this build (hook #%d)", (int)h);
            rbm::modOffForHooks("bpmdelta");
            g_on = false;
            return;
        }
}
#else
static void init() {}
#endif

RBM_COLUMN({.id = kColumnId, .title = title, .text = text, .compare = compare, .width = 86, .after = 29, .enabled = &g_on});
RBM_MOD({.name = "bpmdelta", .init = init, .tick = tick, .enabled = &g_on,
         .title = "BPM difference",
         .about = "A column showing each track's tempo distance (%) from the master deck, sorted closest first (including half/double time).",
         .area = "lists", .order = 15, .live = true});
