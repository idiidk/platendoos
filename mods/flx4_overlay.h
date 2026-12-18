// What flx4 shows over rekordbox's window: toasts for the controller's switches, the marks on rekordbox's
// on-screen mixer, and a tempo gauge per side, and a label on a deck whose input (linein) loops. They are native views, so each platform draws them (macOS: flx4_overlay_mac.mm); flx4.cpp only
// says what to show. Rectangles are in juce's screen coordinates (origin at the main screen's top left).
#pragma once
#include <string>

namespace flx4ui {

struct Rect { int x, y, w, h; };   // w == 0: not there

constexpr int kControls = 6;   // a channel's mixer controls: TRIM, HI, MID, LOW, FADER, CFX
constexpr int kFader = 4;

// The marks on the on-screen mixer. Sides are the controller's (0 left, 1 right; 2 and 3 a second FLX4's, flx4duo), indexing the channel each strip
// controls; the CFX knobs are the mod's own drawing, for all four channels.
struct MixerMarks {
    bool shown = false;                    // the mixer is on screen (else nothing is drawn)
    Rect column[4] = {};                   // outline of the channel each side's strip controls
    Rect deck[4] = {};                     // where each deck is (four-deck layout; else none): toasts go over theirs
    Rect control[4][kControls] = {};       // that channel's controls
    int phys[4][kControls];                // where the controller's knob or fader is (0-127) if its control has yet to pick up
                                           // the channel's value (marked in orange), else -1
    Rect cfxKnob[4] = {}, cfxLabel[4] = {};  // the CFX knob and the label under it, per channel
    int cfxValue[4];                       // 0-127, -1 none
    MixerMarks() {
        for (auto& s : phys) for (int& p : s) p = -1;
        for (int& v : cfxValue) v = -1;
    }
};

// A side's tempo gauge: the FLX4's tempo fader as a vertical track with two markers, where the hardware fader is (orange)
// and where the deck's tempo is on that travel (white), drawn over the deck while the fader has yet to pick it up.
// Assumed, not yet confirmed with the real controller: the fader is slower (-) away from the DJ = top, faster (+)
// towards the DJ = bottom, and it sends MIDI value 0 at its - end (rekordbox's mapping has no inversion: higher is +).
struct TempoGauge {
    bool shown = false;
    int deck = -1;           // over this deck (as the toasts: MixerMarks::deck), else the side's half
    double fader = 0;        // the FLX4's tempo fader along its travel: 0 = its - end (top), 1 = its + end (bottom)
    double target = 0;       // where the deck's tempo is on that travel, 0-1 (pinned at an end if beyond)
    bool beyond = false;     // the deck's tempo is outside the fader's range
    bool caught = false;     // just picked up (shown briefly, in blue)
    std::string title;       // "TEMPO · DECK 1"
    std::string deckText;    // by the deck's marker, up to two lines
    std::string faderText;   // by the fader's marker, up to two lines
    std::string hint;        // under the track
    bool operator==(const TempoGauge&) const = default;  // (to redraw only on a change)
};

bool windowAvailable();   // rekordbox's main window is there to draw on (main thread)
// Shows a message for a moment (main thread): over the deck if it's known (MixerMarks::deck), else over the side's half
// of rekordbox's decks.
void toast(int side, const std::string& title, const std::string& detail, int deck = -1);
// Draws the marks (main thread, every tick; cheap when unchanged).
void setMixerMarks(const MixerMarks& marks);
// The tempo gauge of a side (main thread; cheap when unchanged). shown == false hides it.
void setTempoGauge(int side, const TempoGauge& gauge);
// A small label at the top of a deck (0-3) whose input loops, or whose LOOP IN is set (main thread, every tick; cheap
// when unchanged). "" hides it. Where the deck isn't known (two decks): at the top of its side's half.
void setLoopLabel(int deck, const std::string& text);

}  // namespace flx4ui
