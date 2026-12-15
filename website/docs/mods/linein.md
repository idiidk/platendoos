# linein

Play a turntable, a CD player or any other audio input through a deck, with the mixer's trim, EQ, filter, faders,
headphone cue and FX on it. Works with any controller, also ones without inputs like the DDJ-FLX4.

<ModInfo name="linein" group="Controllers" needs="any controller: a [flx4] too" />

The input can be any audio device your computer sees: a USB turntable, an audio interface with a turntable or CDJ on
it, even a virtual device. The deck shows the input's tempo, with **AUTO** and **TAP**, and the Beat FX follow it.

## How to use

1. Connect the device. A USB turntable shows up under a name such as `USB AUDIO CODEC`.
2. Click the PLATENDOOS chip, go to **Decks & sound**, and under *Turntables and other inputs* pick the device for
   deck 1 (and deck 2, and so on).
3. Allow **microphone** access when asked (Mac; on Windows: *Settings > Privacy & security > Microphone* must allow
   desktop apps). That covers every audio input.

Deck 1 now plays the turntable. Load a track onto it and the deck plays the track; unload it and the input is back.
On a DDJ-FLX4 with [flx4](./flx4), **SHIFT + LOAD** unloads the deck.

- **Two inputs on one interface**: give both decks the same device and different channels (`1-2` and `3-4`) in the
  *Channels* field. A mono input: `1`.
- **Two devices with the same name**: the second one is listed as `#2`.
- **The tempo**: **AUTO** (lit) follows the record within a few seconds. **TAP** taps it in (or SHIFT + headphone CUE
  on a controller); hold TAP to go back to AUTO.

## Looping the input

With a DDJ-FLX4 and [flx4](./flx4), the loop buttons loop what the input plays, as they loop a track:

| Press | What it does |
|---|---|
| **LOOP IN**, then **LOOP OUT** | Loops what was played in between. |
| **4 BEAT** | Loops the 4 beats from here. While a loop plays: leaves it. |
| **CUE/LOOP CALL <** / **>** | Halves / doubles the loop. |
| **SHIFT + 4 BEAT** (RELOOP/EXIT) | Leaves the loop; pressed again, goes back into it. |

- The record keeps playing underneath, like slip mode: leaving the loop takes you back to the live input.
- With **QUANTIZE** on, LOOP OUT makes the loop a whole number of beats, using the detected (AUTO) tempo.
- Loops can be up to about 47 seconds. Just after the record starts, 4 BEAT may say *NO TEMPO YET*.

## Settings

Everything applies within a second or two, without a restart.

| Option | Default | What it does |
|---|---|---|
| `linein` | `1` | `0` turns the mod off (restart). |
| `linein_1` … `linein_4` | | Deck 1–4's input: the device's name, `name #2`, or its UID. Empty: none. |
| `linein_1_on` … `linein_4_on` | `1` | `0`: that deck plays tracks only. |
| `linein_1_ch` … `linein_4_ch` | `1-2` | The device's channels (`3-4`; `1` for mono). |
| `linein_1_gain` … `linein_4_gain` | `0` | Extra gain in dB, -24 to 24, for a quiet input. |
| `linein_empty` | `1` | `0`: the deck plays its input even with a track loaded (the track stays silent). |
| `linein_extra_ms` | `0` | Extra latency, for an input whose audio arrives unevenly. |
| `linein_loop` | `1` | `0`: no input loops (saves 32 MB of memory per deck). |

::: warning Not yet tried with a real turntable
Tested with loopback devices and test inputs so far. Reports are welcome, with the log (`linein_log=1`).
:::

::: details How it works
- linein uses rekordbox's own **INPUT THROUGH** mode of a deck (THROUGH in the DVS deck menu), which rekordbox only
  offers on hardware with its own inputs. rekordbox keeps switching it off at many mixer and controller events; linein
  holds it on.
- The input runs on its own clock, often at another rate (48 kHz into 44.1 kHz). It's resampled continuously to follow
  the engine, so nothing is dropped or repeated; noise stays about 100 dB below the signal.
- The deck plays about 12 ms behind the input with 128-sample blocks (Windows: about 5 ms more). If the input arrives
  too unevenly, 2 ms are added for the rest of the session.
- Unplug the device and the deck goes back to tracks; plug it in again and the input returns.
- The log lists every input with its UID; a file `command-linein` with the word `list` in the config folder logs
  them at any time.
:::
