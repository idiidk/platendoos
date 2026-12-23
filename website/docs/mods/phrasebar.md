# phrasebar

Independent, beatgrid-synced repeating phrase counter overlay per deck (4, 8, 16, or 32 bars), with beat dots, a
progress bar, and an amber/pulsing-red warning as the next phrase approaches. Works on both macOS and Windows.

<ModInfo name="phrasebar" group="Browsing and playing" />

## How to use

When a track with a beatgrid is loaded, a compact counter (e.g. `13/16`) appears next to its overview waveform and
automatically resets every interval. Click a deck's badge to align bar 1 to the current bar; right-click or Shift-click
to reset that deck's alignment.

## Settings

| Option | Default | What it does |
|---|---|---|
| `phrasebar` | `1` | `0` turns the mod off (applies live). |
| `phrasebar_bars` | `16` | Phrase length: `4`, `8`, `16`, or `32` bars. |
| `phrasebar_warn_bars` | `2` | Last N bars highlighted in amber (`0`, `1`, `2`, `4`), pulsing red on the final bar. |
| `phrasebar_offset` | `0` | Global bar alignment offset (`-31` to `31`). |
| `phrasebar_size` | `normal` | Badge size: `compact`, `normal`, or `large`. |
| `phrasebar_click_align` | `1` | Left-click a deck's badge to align bar 1; right-click or Shift-click to reset. |

::: details How it works
Reads each deck's live playback position (`DjEngineIF::getPlayingTimeFloatMs`) and beatgrid (`DjEngineIF::getBeatGrid` →
`FormattedBeatGrid`), computing the exact bar and beat on a lightweight 30 Hz native overlay (AppKit on macOS,
DPI-scaled GDI+ layered popup windows on Windows) anchored to each deck's `TrackInfoView`.
:::
