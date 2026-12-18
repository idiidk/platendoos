# bettergrid

Faster, tighter beat grids. Every analysed track goes through the **Beat This!** neural beat tracker refined with a
zero-phase 500 fps multi-band spectral flux transient fitter, placing every beat directly on the kicks and snares.

<ModInfo name="bettergrid" group="Analysis" needs="[genres] picks the tempo's octave; [quickdeck] shows its grid on the deck early" />

There is nothing to do: analyse tracks as usual (or with the [analysis window](./analyzer)) and the Beat This! grid is
saved directly. On Apple Silicon Macs (`bettergrid_mode=replace`, the default), rekordbox's own beat detector no longer
runs at all (all waveforms and phrase analysis remain intact), cutting track analysis time roughly in half and skipping
TensorFlow's startup warm-up.

## What it fixes

- **Wrong tempo** (half, double, 3:2, mixed half/full-time): Beat This! with continuous-logit autocorrelation comb
  fallback finds the right tempo and bar start, locked tightly onto the drum transients.
- **Off-grid, half-beat, or hi-hat/clap grids**: multi-band percussive spectral flux stacks transients across the
  whole track and locks the grid onto the actual beats.
- **Grids that slide off the music**: 16-beat segment slope regression keeps the tempo steady from start to finish and
  snaps near-integer BPMs to whole numbers when the hits fit.
- **The 1 in the wrong place**: continuous downbeat voting combined with music-change bar detection (drops, breakdowns,
  new bass lines) puts the 1 on the right beat.
- **The genre picks 140, not 70**: with [genres](./genres), a drum & bass track lands at 174, not 87.
- **The collection BPM follows the grid**, so a track listed at 140 no longer has a grid at 70.

On Windows, slow CPU-only Intel Macs, tracks longer than 19.5 minutes, or with `bettergrid_mode=hybrid`, both Beat This!
and rekordbox's beat detector run and are combined as before. Locked grids are never touched.

A **BT BPM** column shows Beat This!'s BPM for every track. With [quickdeck](./quickdeck), a deck shows the grid as
soon as it's ready.

## Cloud Analysis

A track that rekordbox's **Cloud Analysis** (*Preferences > Analysis*) finds online skips beat detection, so it keeps
rekordbox's grid. Turn Cloud Analysis off for Beat This! grids on every track.

## Settings

| Option | Default | What it does |
|---|---|---|
| `bettergrid` | `1` | `0` turns the mod off (restart). |
| `bettergrid_mode` | `replace` | `replace` skips rekordbox's beat detector (faster, macOS); `hybrid` runs both and combines them; `compare` keeps rekordbox's and logs both. |
| `bettergrid_apply` | `1` | `0`: compare only; log both grids and keep rekordbox's. |
| `bettergrid_min_fit` | `0.6` | Hybrid mode: Beat This!'s fit below which rekordbox's grid is kept. |
| `bettergrid_genre` | `1` | `0`: the genre doesn't pick the tempo. |
| `bettergrid_bars` | `1` | `0`: don't use music-change detection to verify the bar start. |
| `bettergrid_kick` | `1` | Hybrid mode: `0` never moves a grid onto kicks that sit off both grids. |
| `bettergrid_halfbeat` | `1` | Hybrid mode: off-beat grids (`1` moved when Beat This! and kick agree, `2` Beat This! alone, `0` never). |
| `bettergrid_offbeat` | `1` | Hybrid mode: `0` leaves grids that sit on a hi-hat or clap. |
| `bettergrid_title` | `BT BPM` | Header name of the column. |
| `gpu` | `1` | `0` keeps the models on the processor (restart). |

More options (`bettergrid_wait`, `bettergrid_rb_first`, `bettergrid_slow`, `bettergrid_warmup`, `bettergrid_debug`)
are in [Every option](/guides/settings).

::: details How it works
- During rekordbox's analysis the track's audio (decoded once, shared with [betterkey](./betterkey)) goes through
  Beat This! on the GPU/Neural Engine while a zero-phase 500 fps 6-band SuperFlux transient envelope and barphase
  novelty bands are computed concurrently on the CPU.
- Beat This!'s continuous beat probabilities, beat-folded spectral flux stacking, and 16-beat segment linear regression
  place the grid to within a couple of milliseconds of the drum transients while snapping near-integer BPMs to whole
  numbers when drift stays within 8 ms.
- In `replace` mode on macOS, `BALibWrapper::Create` uses rekordbox's built-in waveform-only mode (`bpmRangeMask = 0`)
  and `AnalyzeJobBeatDetector` receives Beat This!'s grid directly, so `madmom` / TensorFlow never loads and all
  waveforms (`PWAV`, `PWV2`–`PWV7`) and phrase analysis continue unchanged.
- The genre is mapped to the BPM range DJs count it in (drum & bass 160–185, house 115–130, hip hop 80–115 …). When
  the tempo is outside it and twice or half is inside, the grid moves there and re-runs flux refinement at the new
  octave.
- Tracks longer than 19.5 minutes, Windows builds, and slow CPU-only Intel Macs fall back to hybrid mode. Every track
  is logged to `rekordbox-bettergrid.csv` next to the log.
- macOS: Core ML, 0.5–1 s per track. Windows: rekordbox's own ONNX Runtime on the GPU through DirectML. See
  [Windows notes](/guides/windows).
:::
