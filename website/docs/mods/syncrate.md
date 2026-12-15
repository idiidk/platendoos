# syncrate

A synced deck that dropped to half or double tempo goes back by itself once the master's tempo allows it.

<ModInfo name="syncrate" group="Browsing and playing" />

Push the master's tempo past twice a synced deck's BPM and rekordbox drops that deck to x1/2. Bring the master back
and rekordbox leaves it at half speed: a 172 BPM track playing at 87 beside a 174 master. syncrate puts it back to the
rate that fits.

- It only brings a deck back to the rate that fits both tracks at their own tempos, never away from it.
- A rate you set by hand with the sync rate toggle is left alone.
- Needs half/double BPM sync switched on in rekordbox's Preferences.
- Off by default on Windows until tested there: switch it on with `syncrate=1`.

## Settings

| Option | Default | What it does |
|---|---|---|
| `syncrate` | `1` (Windows: `0`) | `0` gives rekordbox's own behaviour back, `1` turns it on (restart). |

::: details How it works
rekordbox picks the x1/2, x1 or x2 rate only when BEAT SYNC is pressed, the master changes, a track loads or the deck
can't follow; never when the master's tempo changes. Every 50 ms syncrate asks rekordbox's own rule what it would
pick now. When that differs from the deck's rate, is the rate that fits both tracks, and has stayed so for a quarter
second, rekordbox picks again, as at the end of a rate toggle. The pick must be more than 3 % clear of the limits, so
a tempo resting near one never makes the rate flap.
:::
