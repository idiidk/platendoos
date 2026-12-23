// Native overlay interface for phrasebar.cpp (macOS: phrasebar_overlay_mac.mm, Windows: phrasebar_overlay_win.cpp).
#pragma once

namespace phraseui {

struct Rect { int x = 0, y = 0, w = 0, h = 0; };

struct DeckPhrase {
    bool active = false;
    bool playing = false;
    int deck = 0;
    int barInPhrase = 1;    // 1..N
    int phraseBars = 16;    // 4, 8, 16, 32
    int beatInBar = 1;      // 1..4
    double beatFrac = 0.0;  // 0..1 within current beat
    double progress = 0.0;  // 0..1 across full phrase
    int warnLevel = 0;      // 0 normal, 1 amber, 2 urgent red (final bar)
    int rawBarIndex = 0;    // un-offset absolute bar index (for click-to-align)
    bool hasOffset = false; // non-zero per-deck alignment offset
};

// Implemented in phrasebar.cpp: called by the native overlay when the user clicks a deck badge.
void onClick(int deck, bool reset);

// Implemented per platform: render or hide the per-deck phrase badges over rekordbox's main window.
void update(const DeckPhrase states[4], const Rect deckRects[4], int deckCount, int sizeMode, bool clickAlign);
void hideAll();

}  // namespace phraseui
