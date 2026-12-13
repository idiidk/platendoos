# flx4

Makes a Pioneer **DDJ-FLX4** a four-deck controller with stems, using SHIFT combinations the FLX4 doesn't use
itself.

<!--@public flx4-info-->
<ModInfo name="flx4" group="Controllers" needs="The patcher's DDJ-FLX4 mapping option; rekordbox's STEMS feature for the stem controls; [stemcache] for Spotify stems" />
<!--@/public-->

<figure class="shot"><img src="/img/flx4.webp" alt="rekordbox's four decks and on-screen mixer, with a DECK 4 message: The right side and its mixer strip control deck 4"><figcaption>SHIFT + PLAY on the right side: "DECK 4", shown over that deck. (An earlier version's look.)</figcaption></figure>

## The combinations

| Press | What it does |
|---|---|
| **SHIFT + PLAY** | That side switches deck: left 1 ↔ 3, right 2 ↔ 4. Its mixer strip (TRIM, EQ, CFX filter, fader), jog wheel, pads, loop buttons and beat FX go along, and the controller's lights and level meter show the new deck. |
| **SHIFT + LOOP IN** | The pads become STEMS pads: 1–4 turn vocal, inst, bass and drums on and off (lit while playing), 5–8 pick the stems the beat FX applies to. Press it again, or any pad mode button, to go back. |
| **SHIFT + LOOP OUT** | The EQ knobs control the stems instead: HI vocal, MID inst, LOW drums. Press it again for EQ. |
| **SHIFT + SMART FADER** | Switches between rekordbox's 2 and 4 deck layouts. |
| **SHIFT + the other side's LOAD** (Apple Silicon Macs; Windows: off by default until tested) | Moves the track that plays on the SHIFT side to a free deck of the LOAD side, without a break in the sound. See [Moving a playing track](#moving-a-playing-track). |
| **SHIFT + LOAD** | On a deck that plays an input ([linein](./linein)): unloads its track, so the input plays again. A playing deck isn't unloaded: pause it first. `flx4_shift_load` makes it unload on every deck, or leaves it rekordbox's own everywhere. |
| **LOOP IN**, **LOOP OUT**, **4 BEAT**, **CUE/LOOP CALL < >**, **SHIFT + 4 BEAT** | On a deck that plays an input ([linein](./linein#looping-the-input)): loop that input. On a track they are rekordbox's own. |

Each switch shows a short message over rekordbox, over the deck it's about. The step-by-step setup and a practice
routine are in [DDJ-FLX4 with four decks](/guides/flx4-four-decks).

## Moving a playing track

Hold **SHIFT** on the side the track is playing on and press **LOAD** on the other side. The track continues on a
deck of the LOAD side, the listener hears nothing, and the deck it came from is paused and unloaded. A message over
the target says "MOVING", then "MOVED".

- **Which deck:** the LOAD side's selected deck if it is empty, else its other deck if that is empty, else one of
  them that is loaded but not playing (its track is replaced, as LOAD does). A playing deck is never replaced: if
  both are in use, "NO FREE DECK" says so and nothing happens. Nothing playing on the SHIFT side: "NOTHING TO MOVE".
- **What goes along:** the position, tempo and tempo range, key lock, key shift and key sync, quantize, slip, BEAT SYNC
  and its half/double rate, the master role, the active loop, the stems (muted parts, PART ISOLATOR on or off and its
  knobs, the beat FX parts), TRIM, EQ, CFX, the channel fader, the headphone CUE, the crossfader side, the pad mode
  and STEMS pads.
- **What you hear:** the copy is made on the target while its channel is silent, and the two channel faders swap
  inside one audio block, so there is no click or gap. rekordbox's own Instant Double does the copying and is
  sample-exact without key lock. With **key lock on and the tempo off 0 %** the copy's time stretching settles for
  about a second first, and at the handover the sound can be up to 3 dB softer for 3 ms: not a click, and hard to hear.
- **How long it takes:** about a quarter of a second; 1.3 s with key lock on and the tempo off 0 %, 2 s while stems are in
  use; a Spotify track can take a second.
- **Afterwards:** the LOAD side controls the copy; the SHIFT side goes to its other deck if that plays (else it stays
  where it was). Both sides' knobs and faders pick up again, as after SHIFT + PLAY.
- **If it can't be done** (the track stops, the copy doesn't arrive within 10 seconds, ...) "NOT MOVED" says why and
  the source keeps playing exactly as it was: the copy is unloaded again and its channel put back. (A paused track the move
  was replacing is gone from that deck.)
- **The crossfader side** belongs to the deck: the target has the source's side for as long as it holds the moved track,
  then it gets its own back.

Limits: Apple Silicon Macs and Windows (on an Intel Mac SHIFT + LOAD stays as above), and a playing deck is never replaced.
On Windows the move is off by default until it has been tried there with an FLX4: `flx4_move=1` switches it on.
`flx4_move=0` gives the gesture back to rekordbox.

## Nothing jumps

- With four decks, rekordbox's own **on-screen mixer** opens so you can see every channel's settings, and the two
  channels the FLX4's strips are on are outlined. The decks the two sides control are shown by their deck numbers in
  blue (macOS).
- A knob or fader only **takes over** a deck once it reaches that deck's setting. Until then an **orange mark** on
  the on-screen mixer shows where the FLX4's knob is: turn it to the on-screen value to take over.
- **Switching a side never changes a deck's tempo.** The tempo fader also takes over only once it reaches the deck's
  real tempo, also when sync moved the tempo meanwhile. rekordbox's own habit of setting a newly controlled deck to
  the fader position it remembers for it (which made a sync master, and every deck synced to it, jump to an old
  tempo in the middle of a mix) is switched off (`flx4_keep_tempo=0` gives it back).
- While the tempo fader waits to reach the deck's tempo, a **tempo gauge** over the deck shows the fader's travel with
  two marks: the controller's fader (orange) and the deck's tempo (white), with their values in % and which way to
  move. It follows the fader live, stays while you move it and flashes blue when the fader has taken over. It also
  shows for a moment after a side switches to a deck whose tempo is away from the fader.
- A deck whose tempo is **outside the fader's range** can't be taken over: the gauge asks for **SHIFT + BEAT SYNC**, which
  then widens the range and leaves the tempo as it is (Apple Silicon Macs and Windows; rekordbox's own button scales the tempo along).
- Switching back to 2 decks puts a side that was on deck 3 or 4 back on deck 1 or 2, and when the controller
  reconnects (a USB blip) each side keeps its deck, STEMS and pad mode.
- The on-screen mixer strips are laid out like the FLX4's (a smaller TRIM), with each channel's CFX filter knob under
  LOW, so all four filters are visible.

## Beat FX

The beat FX **CH SELECT** lever picks **sides** rather than channels: **1** is the deck the left side controls (1 or
3), **2** the right side's (2 or 4), **1&2** both. The FX select, beat, LEVEL/DEPTH, on/off and RELEASE FX buttons
work as usual on whichever decks that is, and follow a side when it switches deck.

## Stems

Stems need rekordbox's STEMS feature: *Preferences > Extensions > STEMS*. While it's off, the stems combinations
just say so and leave the pads and knobs alone.
<!--@public flx4-stems-->
Spotify tracks get stems when [stemcache](./stemcache) is on.
<!--@/public-->

## The mapping

Decks 3 and 4 use the same MIDI channels and mapping rows as the FLX4's four-deck sibling, the DDJ-FLX6. The patcher
(its *DDJ-FLX4 mapping* option, on by default) adds those to rekordbox's FLX4 mapping, plus rows for stems. Where
rekordbox's FLX4 support only knows two decks (jog wheels, pad mode lights, level meters, loop lights), the mod fills
in decks 3 and 4.

- macOS: the mapping goes into the platendoos copy; rekordbox's own isn't touched.
- Windows: rekordbox's mapping file is changed (Windows asks for permission); the original is kept as
  `DDJ-FLX4.midi.csv.original` and put back on uninstall.

Tested on a real FLX4.

## Options

| Option | Default | What it does |
|---|---|---|
| `flx4` | `1` | `0` switches the mod off (restart). |
| `flx4_mixer` | *(empty)* | `fixed` keeps the mixer strips and beat FX on channels 1 and 2. |
| `flx4_keep_tempo` | `1` | `0`: a deck a side switches to takes the tempo rekordbox remembers its fader at (rekordbox's behaviour). |
| `flx4_move` | `1` (Windows: `0`) | `0`: SHIFT + the other side's LOAD is rekordbox's own again. Windows: off until tried there, `1` switches it on. |
| `flx4_shift_load` | *(empty)* | SHIFT + LOAD: *(empty)* unloads a deck set to play an input and is rekordbox's own elsewhere; `unload` unloads on every deck; `rekordbox` leaves it rekordbox's own. |
| `flx4_device` | `DDJ-FLX4` | MIDI device to map (for testing with another device using the same mapping). |
| `flx4_log` | `0` | `1` logs every MIDI message in and out. |
| `flx4_meterlog` | `0` | `1` logs the level meters (for debugging). |

## Related

[DDJ-FLX4 with four decks](/guides/flx4-four-decks) · [stemcache](./stemcache) · [keepmaster](./keepmaster) ·
[xfadelock](./xfadelock) · [betterfx](./betterfx)
