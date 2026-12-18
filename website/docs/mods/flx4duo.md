# flx4duo

Two Pioneer **DDJ-FLX4**s for four decks: one controls decks 1 and 2, the other decks 3 and 4, so every deck has its
own controls.

<ModInfo name="flx4duo" group="Controllers" needs="[flx4](./flx4) and the patcher's DDJ-FLX4 mapping option; two DDJ-FLX4s" author="@jipvanb" authorUrl="https://github.com/jipvanb" />

::: warning Not tried with two controllers yet
It is tested with simulated controllers only. Try it at home before you play with it, and please report what you see.
:::

## Using it

1. In the patcher, keep **flx4duo** and **DDJ-FLX4 mapping** ticked (the default).
2. Plug in both FLX4s. "TWO FLX4s" shows which decks each has, and the 4-deck layout opens.
3. The wrong way round for your table? **SHIFT + PLAY** on either one swaps the two pairs.

Choose the sound card in rekordbox's audio preferences, as always. Headphones and master work on that one.

## Who controls what

| | First FLX4 | Second FLX4 |
|---|---|---|
| Decks, pads, jogs, mixer strips, lights | 1 and 2 | 3 and 4 |
| Beat FX | FX1, on its own decks | FX2, on its own decks |
| Crossfader | shared | shared |

- **Crossfader:** the FLX4 that moved it last has it. The other takes over once its own reaches the same position.
- **Beat FX CH SELECT** picks that FLX4's left deck, right deck or both.
- **After a swap** knobs and faders take over once they reach the deck's setting, as in [flx4](./flx4#nothing-jumps).
- **SHIFT + the other side's LOAD** moves a track to the other deck of the same FLX4, if that one isn't playing.
- The STEMS pads, EQ for stems and input loops of [flx4](./flx4#the-combinations) work on both.

With one FLX4 connected nothing changes. Unplug one of two and rekordbox lets go of both for a moment; the music plays
on, and the other one comes back by itself on the decks it had. SHIFT + PLAY then switches one side at a time again.

## Settings

| Option | Default | What it does |
|---|---|---|
| `flx4duo` | `1` | `0` turns the mod off (restart): rekordbox then handles the second FLX4 itself. Off by default on Windows until tested on a PC (`flx4duo=1` turns it on). |

`flx4_mixer=fixed` has no effect while two are connected.

::: details How it works
- rekordbox calls the second controller `DDJ-FLX4-2` and uses the same mapping for it. [flx4](./flx4) sends that one's
  messages to decks 3 and 4, and each controller only the lights of its own decks.
- A second FLX4 that has just been plugged in is ignored until the mod has found it (0.1 s), so its faders don't move
  decks 1 and 2.
:::
