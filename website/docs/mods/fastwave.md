# fastwave

Deck waveforms come back in 30 ms instead of half a second after you toggle a stem or load a track.

<ModInfo name="fastwave" group="Browsing and playing" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `fastwave` | `1` | `0` turns the mod off (restart). |
| `fastwave_ms` | `30` | Wait before rebuilding a waveform, in ms (rekordbox's own is 500). |

::: details How it works
When a waveform must be rebuilt, rekordbox clears it at once and then waits a fixed half second before building the
new one, which takes only about 0.1 s. fastwave waits 30 ms instead (still enough to merge a burst of changes) and
checks every 15 ms whether it's done. Resizing the window keeps rekordbox's own delay.
:::
