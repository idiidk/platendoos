// linein's input loops, for the other mods: what flx4 (the LOOP buttons) and linein agree on. linein offers
//   "linein.loop"       bool (int deck 0-3, int action: a linein::LoopAction)   false: the deck plays no input now (or
//                       linein_loop=0), the button is rekordbox's. Any thread. Takes effect with the next audio block.
//   "linein.loopState"  bool (int deck 0-3, linein::LoopState* out)             false: likewise. Any thread.
#pragma once

namespace linein {

enum LoopAction : int {
    kLoopIn = 1,   // the loop starts here
    kLoopOut,      // ... and ends here: it plays from now on
    kLoop4Beats,   // a loop of 4 beats from here; while a loop plays: leaves it
    kLoopHalf,
    kLoopDouble,
    kLoopReloop,   // leaves the loop; with none playing: the last one again, while the input since hasn't replaced it
};
enum LoopPhase : int { kNoLoop = 0, kLoopInSet, kLooping };
struct LoopState {
    int phase = kNoLoop;
    double seconds = 0;   // the loop's length
    double beats = 0;     // the same in beats, 0: the input's tempo wasn't known
    bool tempo = false;   // the input's tempo is known now
    bool detector = true; // rekordbox's tempo detection can be read at all (Windows: not in a build whose table lacks it)
};

}  // namespace linein
