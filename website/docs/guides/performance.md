# Performance and dropouts

platendoos adds heavy work (neural networks, stems) and also takes work away. This page is about keeping playback
clean during a set.

## Before a set

- **macOS:** keep [audiomem](/mods/audiomem) on. If the log says `audiomem: N GB of swap in use`, close other apps.
  On a Mac that swaps a lot, set rekordbox's buffer size to 256 or 512 (*Preferences > Audio*).
- **Analyse before the set**, not during it. While a deck plays, a run takes one track at a time (`analyze_live=1`)
  or waits (`analyze_live=0`).
<!--@public perf-ahead-->
- **Separate stems ahead** for local tracks (the stems window). Analysed Spotify tracks
  ([Spotify guide](/guides/spotify#preparing-a-set)) skip the analysis at a load.
<!--@/public-->
<!--@public perf-drive-->
- **External stems drive:** an SSD in a USB case, not a cheap stick ([Caches](/guides/caches)).
<!--@/public-->
- **Windows:** see [Windows notes](/guides/windows) for the GPU and `worker_priority`.

## What the mods do during a set

- Stems wait while a track's beat grid is detected, so the grid isn't late (`betterstems_grid_first`).
- One analysis at a time while a deck plays (`analyze_live`).
- The models load one at a time at launch, about 6 s in the background.
- Nothing is written to a slow cache drive while a deck plays.
- `betterstems_live_rest` can leave the GPU free part of the time while a deck plays (off by default).

## Clicks when the Mac is short of memory

Almost every click has one cause: rekordbox's audio waits for memory that macOS had swapped out because other apps
filled it. Plain rekordbox has the same clicks. [audiomem](/mods/audiomem) keeps what the audio needs in memory: in a
test with 3 GB of other memory in use, from 32 gaps a minute down to 0–6.

It can't cover a jump far ahead in a track (a hot cue, needle search). Close other apps before a set and consider a
buffer size of 256 or 512.

::: details What the audio was waiting for
rekordbox's audio runs in blocks of 2.9 ms (128 samples); a block that isn't ready in time is a gap on every deck.
The waits were nearly always for:

- rekordbox's FX history buffers (nine in ten): 654 MB written all the time, FX on or off;
- the playing deck's own audio, decoded at the load and read minutes later;
- rarely used parts of the program.

audiomem pins the FX buffers being written, keeps the next 20 s of every loaded deck's audio in memory, and keeps
rekordbox's code in memory. None of the mods' own code on the audio thread can wait.
:::

## The window freezes briefly at a load

- **macOS:** `audiomem_lazy` cuts it to about 0.04 s (from 0.12 s).
- **Windows:** about 0.13 s, as in plain rekordbox, thanks to `worker_priority` and `quickdeck_merge`.

On Windows no dropouts were found, plain or with the mods.

## Less work while idle

[framerate](/mods/framerate) keeps the window at 30 fps unless a deck plays or you use the computer;
[fontcache](/mods/fontcache), [screeninfo](/mods/screeninfo) and [midipoll](/mods/midipoll) (macOS) remove slow calls
rekordbox makes all the time; [spotifylog](/mods/spotifylog) stops it rewriting its Spotify log several times a
second.
