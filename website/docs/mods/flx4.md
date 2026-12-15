# flx4

Turns a Pioneer **DDJ-FLX4** into a four-deck controller with stems, on SHIFT combinations the FLX4 doesn't use
itself.

<!--@public flx4-info-->
<ModInfo name="flx4" group="Controllers" needs="The patcher's DDJ-FLX4 mapping option; rekordbox's STEMS feature for the stem controls; [stemcache] for Spotify stems" />
<!--@/public-->

<figure class="shot"><img src="/img/flx4.webp" alt="rekordbox's four decks and on-screen mixer, with a DECK 4 message: The right side and its mixer strip control deck 4"><figcaption>SHIFT + PLAY on the right side: "DECK 4", shown over that deck. (An earlier version's look.)</figcaption></figure>

Setup and a practice routine: [DDJ-FLX4 with four decks](/guides/flx4-four-decks).

## The combinations

| Press | What it does |
|---|---|
| **SHIFT + PLAY** | That side switches deck: left 1 ↔ 3, right 2 ↔ 4. Its mixer strip, jog wheel, pads, loop buttons and beat FX go along, and the lights and level meter follow. |
| **SHIFT + LOOP IN** | The pads become STEMS pads: 1–4 turn vocal, inst, bass and drums on and off, 5–8 pick the stems the beat FX applies to. Press it again, or any pad mode button, to go back. |
| **SHIFT + LOOP OUT** | The EQ knobs control the stems: HI vocal, MID inst, LOW drums. Press it again for EQ. |
| **SHIFT + SMART FADER** | Switches between rekordbox's 2 and 4 deck layouts. |
| **SHIFT + the other side's LOAD** | Moves the playing track to a free deck on the LOAD side without a break in the sound. See [Moving a playing track](#moving-a-playing-track). |
| **SHIFT + LOAD** | On a deck that plays an input ([linein](./linein)): unloads its track so the input plays again. |
| **LOOP IN**, **LOOP OUT**, **4 BEAT**, **CUE/LOOP CALL < >**, **SHIFT + 4 BEAT** | On a deck that plays an input: loop that input ([linein](./linein#looping-the-input)). On a track they work as usual. |

Each switch shows a short message over the deck it's about.

The beat FX **CH SELECT** lever picks **sides**: **1** is whichever deck the left side controls, **2** the right
side's, **1&2** both.

## Moving a playing track

Hold **SHIFT** on the side that's playing and press **LOAD** on the other side. The track carries on there, with
nothing to hear, and the old deck is unloaded. "MOVING", then "MOVED" shows over the new deck.

- It goes to an empty deck on the LOAD side, or else one that's loaded but not playing. A playing deck is never
  replaced: "NO FREE DECK".
- Everything goes along: position, tempo, sync, key settings, loop, stems, EQ, fader, CUE and crossfader side.
- It takes about a quarter of a second (longer with key lock or stems in use). If it fails, "NOT MOVED" says why and
  the track keeps playing where it was.
- Apple Silicon Macs and Windows only. Off by default on Windows until tested there: `flx4_move=1`.

## Nothing jumps

- With four decks, rekordbox's **on-screen mixer** opens so you see every channel.
- A knob or fader **takes over** a deck only once it reaches that deck's setting. Until then an **orange mark** on the
  on-screen mixer shows where your knob is.
- **Switching a side never changes a deck's tempo.** A **tempo gauge** over the deck shows where the fader is
  (orange) and where the deck's tempo is (white); move the fader to it and it flashes blue when it takes over.
- A deck whose tempo is outside the fader's range: press **SHIFT + BEAT SYNC** to widen the range without changing
  the tempo.
- Back to 2 decks, a side on deck 3 or 4 goes back to 1 or 2. After a USB blip each side keeps its deck.

## Stems

Stems need rekordbox's STEMS feature (*Preferences > Extensions > STEMS*); while it's off, the stem combinations say
so and do nothing.
<!--@public flx4-stems-->
Spotify tracks get stems when [stemcache](./stemcache) is on.
<!--@/public-->

## Settings

| Option | Default | What it does |
|---|---|---|
| `flx4` | `1` | `0` turns the mod off (restart). |
| `flx4_mixer` | *(empty)* | `fixed` keeps the mixer strips and beat FX on channels 1 and 2. |
| `flx4_keep_tempo` | `1` | `0`: a deck you switch to jumps to the tempo rekordbox remembers for its fader. |
| `flx4_move` | `1` (Windows: `0`) | `0`: SHIFT + the other side's LOAD works as in rekordbox. |
| `flx4_shift_load` | *(empty)* | `unload`: SHIFT + LOAD unloads on every deck; `rekordbox`: rekordbox's own everywhere. |

::: details How it works
- Decks 3 and 4 use the MIDI channels and mapping rows of the FLX4's four-deck sibling, the DDJ-FLX6. The patcher's
  *DDJ-FLX4 mapping* option (on by default) adds them, plus rows for stems. On macOS it goes into the platendoos
  copy; on Windows rekordbox's mapping file is changed and the original kept as `DDJ-FLX4.midi.csv.original`, put back
  on uninstall.
- Where rekordbox's FLX4 support knows only two decks (jog wheels, pad lights, level meters, loop lights), the mod
  fills in decks 3 and 4.
- A move uses rekordbox's own Instant Double on the target while its channel is silent, then swaps the two channel
  faders inside one audio block. With key lock on and the tempo off 0 %, the handover can be up to 3 dB softer for
  3 ms.
- rekordbox normally sets a newly controlled deck to the fader position it remembers, which could make a sync master
  and every synced deck jump to an old tempo mid-mix. `flx4_keep_tempo` switches that off.
:::
