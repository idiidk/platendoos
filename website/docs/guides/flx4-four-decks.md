# DDJ-FLX4 with four decks

The DDJ-FLX4 is a two-deck controller. With the [flx4](/mods/flx4) mod it controls four decks and stems, through
SHIFT combinations it doesn't use itself.

<figure class="shot"><img src="/img/flx4.webp" alt="rekordbox's four decks and on-screen mixer, with a DECK 4 message: The right side and its mixer strip control deck 4"><figcaption>SHIFT + PLAY on the right side switches it to deck 4.</figcaption></figure>

## Setting it up

1. In the patcher, keep **DDJ-FLX4 mapping** ticked (the default) and install. On Windows, allow the change to the
   mapping file.
2. For stems, turn on *Preferences > Extensions > STEMS*.
3. Plug in the FLX4, start platendoos, and press **SHIFT + SMART FADER** for the 4-deck layout.

## The combinations

| Press | What it does |
|---|---|
| **SHIFT + PLAY** | Switch that side's deck: left 1 ↔ 3, right 2 ↔ 4. Mixer strip, jog, pads, loops and beat FX go along. |
| **SHIFT + LOOP IN** | Stem pads: 1–4 mute vocal, inst, bass, drums; 5–8 pick the beat FX's stems. Again to go back. |
| **SHIFT + LOOP OUT** | EQ knobs control stems: HI vocal, MID inst, LOW drums. Again for EQ. |
| **SHIFT + SMART FADER** | 2 or 4 deck layout. |
| **SHIFT + other side's LOAD** (macOS) | Move the playing track to a free deck on the other side, without a break. |

## Mixing on four decks

- **Nothing jumps.** After a switch, a knob or fader takes over only once you move it to the deck's value. An
  **orange mark** on the on-screen mixer shows where the FLX4's knob is meanwhile. The tempo fader works the same way.
- **Which decks?** The on-screen mixer's deck numbers for the decks you control are blue (macOS).
- **Beat FX CH SELECT**: **1** is the left side's deck, **2** the right side's, **1&2** both.

## Practice routine

1. Mix decks 1 and 2 as usual.
2. **SHIFT + PLAY** on the left, load the next track on deck 3 and bring it in. Deck 1 keeps playing.
3. **SHIFT + PLAY** on the left again to touch deck 1; the knobs pick up where its settings are.
4. **SHIFT + LOOP IN**, pad 1 drops the vocal; **SHIFT + LOOP OUT** rides stems with the EQ knobs.

## Options

| Option | Default | What it does |
|---|---|---|
| `flx4_mixer` | *(empty)* | `fixed`: mixer strips and beat FX stay on channels 1 and 2. |
| `flx4_keep_tempo` | `1` | `0`: a newly controlled deck takes the tempo fader's position, as rekordbox does. |

Two FLX4s? [flx4duo](/mods/flx4duo) gives each its own two decks. More on the [flx4](/mods/flx4) page. Related: [pcmastervol](/mods/pcmastervol), [keepmaster](/mods/keepmaster), [xfadelock](/mods/xfadelock).
