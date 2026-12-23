# phrasebar <span class="pd-tag">mac</span>

Independent, beatgrid-synced repeating phrase counter overlay per deck (4, 8, 16, or 32 bars), with beat dots, a
progress bar, and an amber/pulsing-red warning as the next phrase approaches.

<ModInfo name="phrasebar" platform="mac" group="Browsing and playing" />

## How to use

When a track with a beatgrid is loaded, a compact counter (e.g. `13/16`) appears next to its overview waveform and
automatically resets every interval. Click a deck's badge to align bar 1 to the current bar; right-click (or Option-click)
to reset that deck's alignment.

## Settings

| Option | Default | What it does |
|---|---|---|
| `phrasebar` | `1` | `0` turns the mod off (applies live). |
| `phrasebar_bars` | `16` | Phrase length: `4`, `8`, `16`, or `32` bars. |
| `phrasebar_warn` | `4` | Last N bars highlighted in amber (pulsing red on the final bar). |
| `phrasebar_offset` | `0` | Global bar alignment offset (`-31` to `31`). |
| `phrasebar_idle` | `1` | Keep showing the badge while a loaded deck is paused. |
| `phrasebar_opacity` | `0.88` | Overlay opacity (`0.25`–`1.0`). |

::: details How it works
Reads each deck's live playback position (`DjEngineIF::getPlayPosition`) and beatgrid (`DjEngineIF::getBeatGrid` →
`FormattedBeatGrid`), computing the exact bar and beat on a lightweight 30 Hz native AppKit overlay anchored to each
deck's `TrackInfoView`.
:::
