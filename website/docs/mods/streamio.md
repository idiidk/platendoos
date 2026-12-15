# streamio

Reads a track's audio more efficiently during analysis: about 10 % faster overall, and the phrase analysis about
4× faster.

<ModInfo name="streamio" group="Analysis" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `streamio` | `1` | `0` turns the mod off (restart). |
| `streamio_phrase` | `1` | `0` reads the audio again for phrase analysis. |

::: details How it works
- rekordbox reads 512 frames at a time and gives its core away after each, about 90,000 times per track. streamio
  skips those hand-overs, which adds up when several tracks are analysed at once.
- Phrase analysis reads and decodes the whole track twice more. streamio keeps the first pass's samples (tracks up to
  15 minutes, about 160 MB) and the phrase passes read those: same values, same analysis files.
:::
