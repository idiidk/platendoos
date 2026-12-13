# syncrate

A synced deck that dropped to half or double tempo goes back by itself once the master's tempo allows it.

<ModInfo name="syncrate" group="Browsing and playing" />

On Windows it is off by default until it has been tried there: `syncrate=1` switches it on.

## Why

With BEAT SYNC, rekordbox lets a deck run at half or double the master's BPM (the **x1/2** and **x2** sync rate), so a
172 BPM track can follow an 87 BPM master. It picks that rate only at a few moments: when BEAT SYNC is pressed, when
the master deck changes, when a track loads, or when the deck can no longer follow. It never looks again when the
master's tempo changes.

So push the master's tempo past twice the deck's BPM and the deck drops to x1/2. Bring the master back and the deck
stays at half speed for good: a 172 BPM track playing at 87 beside a 174 master.

## What it does

It only ever brings a deck back to the rate that fits the two tracks at their own tempos; it never moves one away from
it. A master you sweep far away still takes the deck along exactly as in rekordbox.

Every 50 ms, for each deck with BEAT SYNC on, rekordbox's own rule is asked what it would pick now (x1/2 when the
master's tempo is more than 1.5 times the track's, x2 when it is below 2/3 of it, else x1). The mod acts when that
pick differs from the deck's rate **and** is the rate that fits the two tracks at their own tempos. Once that has been
so for a quarter of a second it has rekordbox pick again, exactly as the end of a rate toggle does. The rate changes and the x1/2 / x2 label follows.

- The correction is a jump in tempo, as the drop to half was. It comes as soon as the master is back in reach, also
  while its tempo fader is still moving.
- A tempo resting near a limit never makes the rate flap: the pick has to be more than 3 % clear of both limits.
- A rate you set by hand (the sync rate toggle on a controller) that differs from rekordbox's pick is **left
  alone**. Once it is the rate that fits the two tracks again, it is automatic again.
- Needs half/double BPM sync switched on in rekordbox's Preferences; with it off rekordbox always uses x1.

## Options

| Option | Default | What it does |
|---|---|---|
| `syncrate` | `1` (Windows: `0`) | `0` gives rekordbox's own behaviour back, `1` switches it on (restart). |

## Related

[keepmaster](./keepmaster) · [flx4](./flx4)
