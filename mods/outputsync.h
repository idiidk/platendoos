// outputsync: what its platform parts share (outputsync.cpp) and what each of them provides (outputsync_mac.mm: Core
// Audio, rekordbox's aggregate IO callbacks, its Preferences row; outputsync_win.cpp: rekordbox's own two-device
// combiner, the callback of each device in it).
#pragma once
#include "../core/rbmod.h"
#include "../core/settings.h"
#include <string>
#include <vector>

namespace outputsync {

namespace opt {
extern const rbm::Setting lineup, offset, ms;
}

// The mod's state (outputsync.cpp). The volatile ones are read on the audio thread.
extern volatile bool g_on;
extern volatile bool g_broken;     // rekordbox's code isn't what the mod expects: stay out of the way
extern volatile bool g_lineUp;     // outputsync_lineup: the switch
extern volatile int g_offsetMs;    // outputsync_offset: the fine-tune slider (+ = headphones later)
extern volatile bool g_metronome;  // the metronome switch (not saved)
extern bool g_metroWindow;         // ...switched on in the platendoos Preferences window (which stops it when it closes)
extern std::string g_planDesc;     // main thread: what replan last made of the devices ("" before the first)
extern bool g_canLineUp;           // main thread: rekordbox plays to two or more devices now

// One device rekordbox plays to (macOS: an aggregate's sub-device counts as one), for the delays.
struct Part {
    double latency = 0;      // seconds, as the device reports it
    bool headphones = false;  // known to be the headphones' device (Windows: the controller in PC MASTER OUT)
};
// Each part's delay in seconds (none negative) for the settings: lineUp, setting (outputsync_ms: "auto" or a number of
// ms) and the fine-tune offset. Without a part known as the headphones (macOS), the faster ones wait for the slowest
// (or by the number of ms) and the offset adds to that; a negative result delays the slowest instead. With one (the
// controller), it is the headphones that wait for the speakers: by the reported difference or the number of ms, plus
// the offset; a negative result delays the speakers instead.
std::vector<double> delays(const std::vector<Part>& parts, bool lineUp, const std::string& setting, int offsetMs);

// The metronome's sound at time t (seconds on a clock every device shares): a short click every half second, every
// fourth one (the "one") higher and a little longer, so it is clear which click of the speakers belongs to which of
// the headphones when they are far apart. 0 between clicks.
float clickAt(double t);

// The platform part.
void platformInit();
void platformTick();
void replan();                    // the plan for the devices running now and the settings (main thread)
void metronomeShown(bool on);     // the metronome switch changed elsewhere: the platform's own switch follows

}  // namespace outputsync
