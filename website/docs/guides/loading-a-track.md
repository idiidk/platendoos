# Loading a track

What happens when a track goes on a deck, and what platendoos adds. The example is the heaviest case: a Spotify track
<!--@public load-intro-->
that was never loaded before (not analysed).
<!--@/public-->

## Plain rekordbox

1. It downloads the track from Spotify in pieces. The deck can play after a first small buffer.
2. A track that was never analysed is analysed. The deck gets its waveforms and grid only when that's finished.
<!--@public load-plain3-->
3. Only the analysis is kept: the next load streams again. Spotify tracks get no stems.
<!--@/public-->

## With platendoos

| When | Mod | What it does |
|---|---|---|
<!--@private load-row-a-->
<!--@public load-row-stems-->
| The download starts | [stemcache](/mods/stemcache), [betterstems](/mods/betterstems) | Separates stems (rekordbox never does for Spotify). A Spotify track's stems stay in memory for this session; a local track's are stored. |
<!--@/public-->
| The analysis | [tfpool](/mods/tfpool), [parallel](/mods/parallel), [streamio](/mods/streamio) | Make rekordbox's own analysis faster. |
| Beat detection | [bettergrid](/mods/bettergrid) | Runs Beat This! next to rekordbox and combines the grids; the genre picks the tempo (140, not 70). |
| The analysis | [betterkey](/mods/betterkey) | Detects the key with its own network. |
| During the analysis | [quickdeck](/mods/quickdeck) | Shows waveforms, then a first grid, then the final grid, as each is ready. |
| After the analysis | [bettergrid](/mods/bettergrid), [genres](/mods/genres) | The BPM follows the saved grid; with *Genre first*, an empty Genre is filled. |
<!--@public load-row-throughout-->
| Throughout | [spotifyfix](/mods/spotifyfix), [artcache](/mods/artcache) | Guard against rekordbox's Spotify lock-up; keep the cover in memory. |
<!--@/public-->

Auto cues are never set on a load (only from their window). For a track that is already analysed,
<!--@public load-already-->
a load is the download and the stems.
<!--@/public-->

## What you see, and when

On an M2 Pro, a 3.5-minute track: the deck plays after 0.1 s, waveforms show after about 2.5 s, a first grid after
4.7 s, the final grid after 6.3 s. Stems follow once the grid is done (about 20 s for a 4-minute track). Without
[quickdeck](/mods/quickdeck) the deck shows nothing until the whole analysis is finished (about 7.7 s).

On Windows without a fast graphics card, the deck shows rekordbox's own grid first and the combined grid replaces it
when it's ready. See [Windows notes](/guides/windows).

::: details How the work is ordered
Three neural networks (Beat This!, HTDemucs, the genre model) run next to rekordbox's own beat detection. To keep them
out of each other's way:

- **One model at a time at launch.** They load one after another in the background (about 6 s); a track loaded in
  those seconds waits for the model it needs. On macOS each model also does one run on silence, so the first track
  of the night isn't slow.
- **The grid before the stems.** While a track is in beat detection, stems wait, so the grid isn't late.
- **One analysis at a time while a deck plays** (`analyze_live`), so a run started during a set leaves the audio
  its cores.

Switches, all on by default: `betterstems_grid_first`, `betterstems_warmup`, `bettergrid_warmup`, `genres_warmup`,
`tfpool_warmup`, `bettergrid_rb_first` (show rekordbox's grid while Beat This! isn't done).
:::

## A load feels slow?

Every step is logged: [spotifydl](/mods/spotifydl) says how long Spotify took, [timing](/mods/timing) how long each
analysis stage took, and the stems and grid mods when they waited for each other. A slow cache drive says
`slowdrive: ...`. See [Caches](/guides/caches) and [Performance](/guides/performance).
