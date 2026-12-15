# bettergrid

Better beat grids. Every analysed track also goes through the **Beat This!** beat tracker, and the two grids are
combined: Beat This!'s tempo and bar starts, with each beat placed exactly on the hits in the audio.

<ModInfo name="bettergrid" group="Analysis" needs="[genres] picks the tempo's octave; [quickdeck] shows its grid on the deck early" />

There is nothing to do: analyse tracks as usual (or with the [analysis window](./analyzer)) and the combined grid is
saved in place of rekordbox's. Analysing isn't slower, because Beat This! runs next to rekordbox's own beat
detection.

## What it fixes

- **Wrong tempo** (half, double, 3:2): Beat This!'s tempo and bar start are used, with each beat on the hits.
- **The 1 in the wrong place**: when the two disagree, the 1 goes where the track changes (a drop, a new bass line),
  or else where the kick comes in.
- **Grids on the off-beats, a hi-hat or a clap**: moved onto the kick when Beat This! and the kick both say so.
- **Grids that slide off the music** because rekordbox spaces its beats at a slightly different tempo than its BPM.
- **Grids that run backwards** (rekordbox now and then saves the track twice at two tempos): only the longest run of
  beats in order is kept.
- **The genre picks 140, not 70**: with [genres](./genres), a drum & bass track lands at 174, not 87. A genre never
  brings in a tempo neither analysis found.
- **The collection BPM follows the grid**, so a track listed at 140 no longer has a grid at 70.

When both find the same tempo, rekordbox's beats stay exactly where they are, since rekordbox places single beats
more precisely. When Beat This! is unsure, rekordbox's grid stays. Locked grids are never touched.

A **BT BPM** column shows Beat This!'s BPM for every track. With [quickdeck](./quickdeck), a deck shows the first grid
within seconds and the combined grid replaces it when it's done.

## Cloud Analysis

A track that rekordbox's **Cloud Analysis** (*Preferences > Analysis*) finds online skips beat detection, so it keeps
rekordbox's grid. Turn Cloud Analysis off for Beat This! grids on every track.

## Settings

| Option | Default | What it does |
|---|---|---|
| `bettergrid` | `1` | `0` turns the mod off (restart). |
| `bettergrid_apply` | `1` | `0`: compare only; log both grids and keep rekordbox's. |
| `bettergrid_min_fit` | `0.6` | Beat This!'s fit below which rekordbox's grid is kept. |
| `bettergrid_genre` | `1` | `0`: the genre doesn't pick the tempo. |
| `bettergrid_bars` | `1` | `0`: when bar starts differ, the kick-in alone decides. |
| `bettergrid_kick` | `1` | `0`: never move a grid onto kicks that sit off both grids. |
| `bettergrid_halfbeat` | `1` | Off-beat grids: `1` moved when Beat This! and the kick agree, `2` on Beat This! alone, `0` never. |
| `bettergrid_offbeat` | `1` | `0`: leave grids that sit on a hi-hat or clap. |
| `bettergrid_title` | `BT BPM` | Header name of the column. |
| `gpu` | `1` | `0` keeps the models on the processor (restart). |

More options (`bettergrid_wait`, `bettergrid_rb_first`, `bettergrid_slow`, `bettergrid_warmup`, `bettergrid_debug`)
are in [Every option](/guides/settings).

::: details How it works
- During rekordbox's analysis the track's audio (decoded once, shared with [betterkey](./betterkey)) goes through
  Beat This! on another thread. When rekordbox's beat job is done, the combined grid is saved instead of rekordbox's,
  and the phrase and key analysis use it too.
- Beat This! is better at the tempo, its octave and the bar start; rekordbox places beats more exactly (Beat This!
  works in 20 ms steps). Hence the combination.
- The genre is mapped to the BPM range DJs count it in (drum & bass 160–185, house 115–130, hip hop 80–115 …). When
  the tempo is outside it and twice or half is inside, the grid moves there.
- A grid is moved onto the kicks only when the kick sits 50 ms or more off it over the whole track, clearly and on
  most beats. A BPM a hair off a whole number is snapped to it when the hits fit as well.
- If anything fails or takes too long, rekordbox's grid is kept; tracks longer than 20 minutes keep rekordbox's beats
  (only their bars can change). Every track is logged to `rekordbox-bettergrid.csv` next to the log.
- macOS: Core ML, 0.5–1 s per track. Windows: rekordbox's own ONNX Runtime on the GPU through DirectML. Without a
  usable GPU, a track loaded on a deck gets rekordbox's grid at once instead of waiting 15–25 s; tracks from the
  analysis window still get Beat This!. See [Windows notes](/guides/windows).
:::
