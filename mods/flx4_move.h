// flx4's deck move: a track that plays on one deck goes to another deck without the listener hearing it
// (flx4_move.cpp; macOS on Apple Silicon, and Windows, where it is off by default until tried with an FLX4). The engine
// knows nothing about the controller: mods/flx4.cpp picks the decks and does the sides' bookkeeping.
#pragma once
#include <functional>
#include <string>

namespace flx4move {

bool available();  // every address and field it needs was found in this rekordbox build (always false on an Intel Mac: untested there)
bool running();    // a move is in progress
// Moves the track playing on deck src (0-3) to deck dst: rekordbox's Instant Double onto dst, silent (its channel fader
// down), then the two channel faders swap inside one audio block and src is paused and unloaded. Asynchronous (main
// thread). done runs on the main thread, exactly once, with ok and, if not ok, a short reason for the user; a failure
// leaves src exactly as it was (and dst's channel as it was, its track unloaded if the move loaded it).
void start(int src, int dst, std::function<void(bool ok, const std::string& why)> done);

// A mixer channel's controls as the engine has them, 0-1: TRIM, HI, MID, LOW, fader, CFX (also while rekordbox's
// on-screen mixer isn't shown). Main thread.
bool channel(int ch, float v[6]);

// A deck's tempo range (6, 10, 16 or 100 %) without rekordbox's own effect on its tempo: its range button scales the tempo
// along with the range. False if this rekordbox build has no such call. Main thread; canSetTempoRange: any thread.
bool canSetTempoRange();
void setTempoRange(int deck, int range);

}  // namespace flx4move
