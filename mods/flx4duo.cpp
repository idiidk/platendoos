// flx4duo: two DDJ-FLX4s for four decks: the first controls decks 1 and 2, the second decks 3 and 4, and SHIFT + PLAY on
// either swaps the pairs. flx4duo=0 switches it off. flx4 does the work, for both controllers (mods/flx4.cpp, with
// flx4duo.h): this is its switch. With one FLX4 connected nothing changes.
#include "../core/rbmod.h"

using namespace rbm;

static volatile bool g_on = true;
static bool pairs() { return true; }
RBM_PROVIDE("flx4duo", "flx4duo.pairs", pairs, &g_on);  // (found only while this mod is on)

static void init() {
    if (!modEnabled("flx4")) logf("flx4duo: the flx4 mod is off: it needs that one");
}

RBM_MOD({.name = "flx4duo", .init = init, .enabled = &g_on,
         .title = "Two DDJ-FLX4s",
         .about = "One DDJ-FLX4 controls decks 1 and 2, a second one decks 3 and 4. Needs the DDJ-FLX4 mod.",
         .area = "controller", .order = 11, .untested = "win", .author = "@jipvanb", .live = true});
