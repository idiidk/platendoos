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

- **FX buffers:** [audiomem](/mods/audiomem) auto-caps pinned FX buffers to 192 MB on Macs with 16 GB RAM or less
  (`audiomem_fx_mb`), unpins idle FX rings after 30 s, and scopes swap alerts to active playing-deck pressure.
- **No mid-set UI stalls on track updates:** [relayout](/mods/relayout) (`relayout_deck_laf`) repaints decks directly
  instead of rebuilding their whole look-and-feel on analysis completion and database updates (avoiding 50–251 ms
  main-thread freezes), and defers layout and theme updates on hidden panels.
- **Faster analysis and stems:** [parallel](/mods/parallel) runs 8-way NEON waveform filters and parallel waveform
  builders on Apple Silicon, [streamio](/mods/streamio) stream-decodes local lossless files and feeds live audio
  chunks into Beat This!, [fastviterbi](/mods/fastviterbi) caches madmom transition logs and fixes a 32-bit overflow
  on long mixes, [betterstems](/mods/betterstems) pipelines CPU STFT/iSTFT alongside GPU HTDemucs, and
  [quickdeck](/mods/quickdeck) imports newly loaded tracks inline without the blocking 500 ms pop-up.
- **Faster library database:** [fastdb](/mods/fastdb) (macOS) gives `master.db` a 64 MB decrypted page cache, memory
  temp tables, `synchronous = NORMAL`, and backs off on `SQLITE_BUSY` instead of spinning at 100 % CPU.
- **Lower render latency:** [quickframe](/mods/quickframe) (macOS) trims the Metal drawable queue to 2 frames, skips
  the per-frame `[MTLCommandBuffer waitUntilScheduled]` driver stall, and fixes an MSAA `MTLTextureDescriptor` leak.
- **One analysis at a time** while a deck plays (`analyze_live`), and stems wait while a track's beat grid is
  detected (`betterstems_grid_first`).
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

- rekordbox's FX history buffers (nine in ten): up to ~650 MB written all the time, FX on or off;
- the playing deck's own audio, decoded at the load and read minutes later;
- rarely used parts of the program.

audiomem pins active FX buffers up to `audiomem_fx_mb` (auto-capped to 192 MB on ≤16 GB Macs, unpinning idle rings
after 30 s), keeps the next 20 s of every loaded deck's audio in memory, and keeps rekordbox's code in memory. None
of the mods' own code on the audio thread can wait.
:::

## The window freezes briefly at a load

- **macOS:** `audiomem_lazy` cuts it to about 0.04 s (from 0.12 s).
- **Windows:** about 0.13 s, as in plain rekordbox, thanks to `worker_priority` and `quickdeck_merge`.

On Windows no dropouts were found, plain or with the mods.

## Less work while idle

[framerate](/mods/framerate) keeps the window at 30 fps unless a deck plays or you use the computer;
[idlewake](/mods/idlewake) lets the MIDI thread, empty meters, silent envelope followers, bypassed FX ring buffers,
1 ms Merge FX/DMX pollers, and streaming download queues rest (and removes Master Tempo's 2 ms per-block throttle);
[fontcache](/mods/fontcache), [screeninfo](/mods/screeninfo) and [midipoll](/mods/midipoll) (macOS) remove slow calls
rekordbox makes all the time; [spotifylog](/mods/spotifylog) stops it rewriting its Spotify log several times a
second.
