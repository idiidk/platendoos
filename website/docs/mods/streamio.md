# streamio

Reads a track's audio more efficiently during analysis: faster lossless decoding, live audio streaming into Beat
This!, and phrase analysis about 4× faster.

<ModInfo name="streamio" group="Analysis" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `streamio` | `1` | `0` turns the mod off (restart). |
| `streamio_phrase` | `1` | `0` reads the audio again for phrase analysis. |

::: details How it works
- **No per-block yields:** rekordbox reads 512 frames at a time and gives its core away after each, about 90,000
  times per track. streamio skips those hand-overs, which adds up when several tracks are analysed at once.
- **Direct lossless streaming:** on macOS, local lossless files (WAV, AIFF and other lossless audio formats) are
  stream-decoded on a background thread through AudioToolbox (and 16-bit WAV is streamed directly on both macOS and
  Windows), avoiding rekordbox's reader-thread sleep waits and sharing the decoded PCM with the phrase passes with no
  extra copy.
- **Live streaming into Beat This!:** as audio arrives during the analysis pass, streamio pushes 30-second mono
  chunks directly into [bettergrid](./bettergrid)'s Beat This! detector and hands the audio early to
  [betterkey](./betterkey), so beat and key networks overlap with waveform building instead of waiting for the audio
  pass to finish.
- **Phrase reuse:** phrase analysis reads and decodes the whole track twice more. streamio keeps the first pass's
  samples (tracks up to 15 minutes, about 160 MB) and the phrase passes read those: same values, same analysis files.
:::
