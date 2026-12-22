# Windows notes

platendoos runs on rekordbox for Windows (x64) with nearly the same mods as on macOS. This page is what's different.

## How it starts

`platendoos.exe` starts your installed rekordbox with the mods loaded; rekordbox's own files aren't changed. It finds
rekordbox by itself (otherwise: `platendoos.exe --rekordbox <path to rekordbox.exe>`). The patcher installs it with a
Start menu shortcut; see [Installation](/getting-started/installation#windows).

The mods' windows need **WebView2**, built into Windows 11.

## Which mods

| | Mods |
|---|---|
<!--@public windows-mods-->
| On Windows (40) | analyzer, artcache, autocue, badge, betterfx, bettergrid, betterkey, betterstems, bpmdelta, fastwave, flx4, flx4duo, framerate, genres, idlewake, keepmaster, keycolumn, linein, multisort, outputsync, parallel, prefs, quickdeck, relayout, spotifyapi, spotifyaudio, spotifydl, spotifyfix, spotifylog, spotifymeta, spotifystart, stemcache, streamio, syncrate, tfpool, tidymenu, timing, usbphrases, usbplayed, xfadelock |
<!--@/public-->
| macOS only (11) | audiomem, cleanload, fastdb, fastviterbi, fontcache, midipoll, pcmastervol, quickframe, screeninfo, tidyui, zoomout |
| Windows only | spotifystart (for rekordbox 7.2.19) |

**Off by default until tried on Windows** (switch on in the config): [syncrate](/mods/syncrate), [idlewake](/mods/idlewake),
[relayout](/mods/relayout), [outputsync](/mods/outputsync), [flx4duo](/mods/flx4duo), [betterfx](/mods/betterfx) (filter, EQ and isolator
only), and flx4's move of a playing track (`flx4_move=1`).

## The graphics card

Stems, Beat This! grids and genres run on the graphics card through **DirectML** when it's fast enough. The log says
what each uses.

- **Stems:** HTDemucs only on a GPU that's fast enough; otherwise rekordbox's own engine makes them.
  `betterstems_slow=1` forces HTDemucs.
- **Noisy stems** are detected: HTDemucs retries in safer modes, then falls back to rekordbox's engine.
- **Grids:** on a slow GPU or none, a deck shows rekordbox's grid at once instead of waiting for Beat This!. The
  analysis window still uses Beat This!. `bettergrid_slow=1` waits on a deck too.
- **Stems sound or grids look wrong?** Set `gpu=0` and restart rekordbox.

Without a usable GPU a deck load adds nothing heavy: the grid shows about as fast as with the mods off.

## Thread priority

`worker_priority` sets the priority of the mods' threads: automatic by default (below normal with four or more
cores), `0` normal, `-1` below normal, `-2` lowest.

## Paths

| What | Where |
|---|---|
| Config | `%APPDATA%\rekordbox-mods\config.txt` |
| Log | `%LOCALAPPDATA%\rekordbox-mods\rekordbox-mods.log` |
| Caches | `%LOCALAPPDATA%\rekordbox-mods\cache\` |
| Installed | `%LOCALAPPDATA%\Programs\platendoos` |

## After a rekordbox update

Run the patcher again. It carries tables for 7.2.19, 7.2.20 and 7.3.0; for another version it makes one on the spot,
and mods it can't place stay off.

## Defaults that differ

A slower PC needs longer waits: `analyze_timeout` is 180 s (macOS 90 s), `bettergrid_wait` 60 s (macOS 20 s). Stems
are stored at most at 192 kbps AAC.

::: details Measured on a PC
i5-9600K, Radeon RX 580, rekordbox 7.2.20, a never-analysed Spotify track on a deck: playable after 0.8 s, waveform
6.9 s, grid 11.2 s, HTDemucs stems ~50 s. With `gpu=0`: grid 7.9 s, stems from rekordbox's engine ~22 s. No dropout in
42 recorded deck loads next to a playing deck. More in [Windows internals](/internals/windows).
:::
