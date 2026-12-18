# zoomout

Zooms the decks' waveforms out up to **20 times further** than rekordbox allows, far enough to see a whole track.

<ModInfo name="zoomout" platform="mac" group="Browsing and playing" author="@jipvanb" authorUrl="https://github.com/jipvanb" />

## Using it

Press rekordbox's own **zoom out** button (the magnifier with a minus, left of the waveforms) past where it used to
stop. There are five more levels. Zoom in and **RST** work as always, and rekordbox remembers the level.

| Level | Time across a horizontal waveform |
|---|---|
| rekordbox's furthest | 24 seconds |
| +1 | 48 seconds |
| +2 | 1 minute 24 |
| +3 | 2 minutes |
| +4 | 4 minutes |
| +5 | 8 minutes |

Vertical waveforms go further out by the same steps.

## Good to know

- **Streaming tracks** (Spotify and others) fill in about 28 seconds ahead of the playhead, and further as they play:
  there is no file to read the rest from. The same goes for a track with a stem muted.
- **Intel Macs:** every track fills in that way for now.
- Mix Point Link has its own zoom levels, which stay as they are.

## Settings

| Option | Default | What it does |
|---|---|---|
| `zoomout` | `1` | `0` turns the mod off (restart). |

::: details How it works
- rekordbox's zoom is a level from 1 to 7 in a small table. The waveform drawing itself handles far larger values (Mix
  Point Link uses them), so the mod adds levels after 7.
- rekordbox computes a deck's waveform from the audio it has in memory, about 28 seconds past the playhead. On the new
  levels the mod computes the rest from the track's file, with rekordbox's own code, and closes the file afterwards.
- rekordbox puts one finished piece of waveform on screen per frame. The furthest level needs nearly a thousand, so
  there the mod places more per frame, for at most 3 ms.
:::
