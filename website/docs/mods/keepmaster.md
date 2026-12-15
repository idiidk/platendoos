# keepmaster

Changing the sync master never changes the tempo of a deck you hear. No more synced decks jumping when you fade out
the master or cue the next track on it.

<ModInfo name="keepmaster" group="Browsing and playing" />

- rekordbox still moves master by itself, but only when every other playing deck already runs at the master's tempo
  (or half or double), so nothing you hear changes.
- When the master stops (pause, end, eject), master goes to a deck playing at the same tempo.
- If a move would change a playing deck's tempo, master stays put.
- The **MASTER** button works as always.

## Settings

| Option | Default | What it does |
|---|---|---|
| `keepmaster` | `1` | `0` gives rekordbox's own behaviour back. |

::: details How it works
rekordbox picks the sync master again on every audio block, by priority (a deck with its channel fader down ranks
lower), and every synced deck follows the new master's BPM at once. So fading out the master made the synced decks
jump to another deck's tempo, and a stopped master stayed master: cueing the next track on it changed the tempo of the
decks still playing. keepmaster only lets a move through when it changes nothing you hear.
:::
