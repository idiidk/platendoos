<p align="center">
  <img src="docs/platendoos.png" alt="PLATENDOOS" width="360">
</p>

<p align="center"><em>A box of records, and a box of tweaks for rekordbox.</em></p>

<p align="center">
  <a href="https://github.com/idiidk/platendoos/releases/latest"><b>Download</b></a> ·
  <a href="https://platendoos.idiidk.nl"><b>Documentation</b></a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

# platendoos

Mods for **rekordbox 7** on **macOS** and **Windows**. Faster and smoother (especially with Spotify), better beat
grids and keys, stems that stay, auto cues, a four-deck DDJ-FLX4, and a few more things rekordbox doesn't do.

Your own rekordbox is never changed: platendoos runs next to it, and both share the same library. A small
**PLATENDOOS** chip next to the rekordbox logo tells you which one you're in.

<p align="center"><b><a href="https://media.idiidk.nl/platendoos-trailer.mp4">▶ Watch the trailer</a></b> (2:57, with sound), recorded in rekordbox.</p>

<p align="center">
  <img src="website/docs/public/img/analysis.webp" alt="The analysis window analysing a 50-track playlist, several tracks at once, with grids, keys and genres" width="800">
  <br><sub>Analyse a whole playlist, Spotify ones too, several tracks at once.</sub>
</p>

## Highlights

- **Better beat grids and keys.** Every track also goes through the *Beat This!* beat tracker, and a neural key
  detector gets 71.4 % of the GiantSteps dataset right (rekordbox: 56.8 %).
- **Stems that stay.** Separated stems are kept, so a track you've played before has them at once. HTDemucs v4
  separates cleaner stems on the GPU. Spotify tracks get stems on the deck too.
- **Auto cues.** Intro, build, drop, breakdown and outro cues placed from each track's arrangement, then
  fine-tuned by the bar before anything is written.
- **Spotify without the waiting.** Big playlists load about twice as fast, waveforms show while the track is still
  loading, and rekordbox's Spotify freezes are fixed.
- **Four decks on a DDJ-FLX4**, with stem pads and stem knobs, using SHIFT combinations the FLX4 doesn't use.
- **Live UI skins.** Four built-in themes (`djay`, `oled`, `club`, `neon`) plus custom JSON skins that hot-reload on
  save.
- **Quieter and cooler.** Much less work while nothing changes on screen, and no clicks when the Mac runs low on
  memory.

<table>
  <tr>
    <td width="50%"><img src="website/docs/public/img/autocue.webp" alt="The Auto cues window"><br><sub><b>autocue</b>: cues from the arrangement, fine-tuned before writing.</sub></td>
    <td width="50%"><img src="website/docs/public/img/flx4.webp" alt="Four decks with a DECK 4 message"><br><sub><b>flx4</b>: SHIFT + PLAY switches a side to deck 3 or 4.</sub></td>
  </tr>
</table>

### UI skins

<table>
  <tr>
    <td width="50%"><img src="website/docs/public/img/skins-djay.webp" alt="rekordbox with the djay skin"><br><sub><b>djay</b>: deep slate-blue with sky-blue accents.</sub></td>
    <td width="50%"><img src="website/docs/public/img/skins-oled.webp" alt="rekordbox with the oled skin"><br><sub><b>oled</b>: pitch-black surfaces with electric blue accents.</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="website/docs/public/img/skins-club.webp" alt="rekordbox with the club skin"><br><sub><b>club</b>: warm charcoal booth palette with amber accents.</sub></td>
    <td width="50%"><img src="website/docs/public/img/skins-neon.webp" alt="rekordbox with the neon skin"><br><sub><b>neon</b>: synthwave violet with hot pink accents.</sub></td>
  </tr>
</table>

## Install

1. Download the patcher from the [latest release](https://github.com/idiidk/platendoos/releases/latest):
   `platendoos-patcher-mac-<version>.zip` or `platendoos-windows-<version>.zip`.
2. Open **platendoos patcher** (Windows: `platendoos patcher.exe` in the unzipped folder). It isn't signed: on a
   Mac choose *System Settings > Privacy & Security > Open Anyway*; on Windows *More info > Run anyway*.
3. Click **Install**, then start **platendoos** (macOS: `~/Applications`; Windows: the Start menu).

<p align="center"><img src="website/docs/public/img/patcher-ready.webp" alt="The platendoos patcher, ready to install" width="420"></p>

Run the patcher again after a rekordbox update, or to uninstall. It can also make a **portable copy** for the
USB stick your music is on (exFAT or FAT32, Mac and Windows), logged in and ready to play. Step by step:
[Installation](https://platendoos.idiidk.nl/getting-started/installation.html).

**Needs:** rekordbox 7.2.19, 7.2.20 or 7.3.0 (later versions mostly work: a mod that can't find its way is
switched off). macOS 13+ on Apple Silicon (Intel Macs in beta), or Windows x64.

## Using it

- **Click the PLATENDOOS chip** for versions and *Preferences…*: every mod's switch and options, with rekordbox's
  own preferences in the same window.
- **Right-click a playlist** (or a few selected tracks) for the analysis, stems, auto cues and genres windows.
- Everything else works by itself. Every mod is on by default.

Settings live in `config.txt` (macOS: `~/Library/Application Support/rekordbox-mods/`, Windows:
`%APPDATA%\rekordbox-mods\`); the log is `~/Library/Logs/rekordbox-mods.log` (Windows:
`%LOCALAPPDATA%\rekordbox-mods\`). More: [Settings](https://platendoos.idiidk.nl/guides/settings.html).

## The mods

One line each; every mod has its own page on the [documentation site](https://platendoos.idiidk.nl/mods/).

### Spotify

| Mod | What it does |
|---|---|
| **spotifyapi** | Loads several Spotify track lists at once, so big playlists show up about twice as fast. |
| **spotifyfix** | Fixes Spotify playlists that keep reloading and a deadlock that could freeze every Spotify download. |
| **spotifystart** | Fixes Spotify hanging on "loading the library" after a restart (Windows, rekordbox 7.2.19 only). |
| **autocue** | Sets intro, build, drop, breakdown and outro cues on a playlist's tracks from their arrangement, as hot cues, memory cues or both. |
| **genres** | Fills the Genre field from what the music sounds like, with a model that knows 400 Discogs styles. |
| **spotifymeta** | Fills blank BPM, Key and Genre cells on Spotify Search and un-imported playlists from tracks platendoos already knows. |
| **artcache** | Keeps far more cover art in memory, so scrolling doesn't download the same covers again. |
| **spotifyaudio** | Reads a Spotify track from the stream into memory for the auto cues and genres windows, never to disk. |
| **spotifylog** | Stops rekordbox from rewriting its Spotify log several times a second. |
| **spotifydl** | Speeds up Spotify downloads and polling, and logs where a track's load time goes. |

### Analysis

| Mod | What it does |
|---|---|
| **analyzer** | Analyses a whole playlist, Spotify ones too, several tracks at once, in a window with progress per track. |
| **bettergrid** | Better beat grids: rekordbox's beats with the tempo and bar starts of a second beat tracker (Beat This!). |
| **betterkey** | Detects keys with a neural network that gets them right more often than rekordbox. |
| **quickdeck** | Shows a new track's waveforms and grid on the deck as soon as the analysis has them. |
| **parallel** | Spreads the heaviest part of an analysis over three cores. |
| **tfpool** | Keeps rekordbox's beat-detection network loaded between tracks. |
| **streamio** | Reads audio smarter during analysis: about 10 % faster, phrase analysis 4× faster. |
| **fastviterbi** | Speeds up madmom's beat/downbeat decoder and fixes a 32-bit overflow on long mixes (macOS). |
| **timing** | Logs how long each step of an analysis takes. |

### Decks, stems and the track list

| Mod | What it does |
|---|---|
| **stemcache** | Keeps separated stems, separates whole playlists ahead of time, and gives Spotify tracks stems on the deck. |
| **betterstems** | Separates cleaner stems with HTDemucs v4 on the GPU. |
| **fastwave** | Brings deck waveforms back in 30 ms instead of half a second after a stem toggle or a load. |
| **audiomem** | Keeps rekordbox's audio memory in RAM, so playback doesn't click when the Mac runs short of memory (macOS). |
| **betterfx** | Better-sounding Filter, EQ, isolator, Reverb, Echo and Roll. |
| **zoomout** | Zooms the deck waveforms out up to 20 times further, far enough to see a whole track (macOS). |
| **phrasebar** | Repeating 4/8/16/32-bar beatgrid-synced visual phrase counter per deck. |
| **skins** | Live JSON UI skins, custom waveform colors, larger BPM/Key readouts, and minimalist mode. |
| **radarfeed** | Injects custom ranked collection suggestions into Streaming Radar (LIST) via HTTP or JSON. |
| **keepmaster** | Changing the sync master never changes the tempo of a deck you hear. |
| **syncrate** | A synced deck stuck at half or double tempo goes back by itself. |
| **cleanload** | Unmutes stems and resets Key Shift to 0 on fresh deck loads, preserving Instant Doubles (macOS). |
| **tidymenu** | A calmer track menu: no greyed-out items, and the mods' windows in one submenu. |
| **tidyui** | Hides the Free Plus plan button, floating ad banner and trial upgrade pop-ups (macOS). |
| **multisort** | Sorts the track list by several columns at once. |
| **keycolumn** | Adds a Key @ Master column: each track's key at the master deck's tempo. |
| **bpmdelta** | Adds a sortable BPM Δ column: each track's percentage tempo distance from the master deck. |
| **xfadelock** | Adds a lock button that holds the crossfader in the middle. |
| **usbphrases** | Shows phrases for tracks loaded straight from a USB stick. |
| **usbplayed** | Marks tracks played from a USB stick as played, as rekordbox does for collection tracks. |
| **outputsync** | Lines up speakers and headphones when rekordbox plays to two devices, such as Bluetooth speakers. |
| **fontcache** | Makes drawing text much cheaper, so scrolling feels lighter (macOS). |
| **quickframe** | Makes clicks show on screen sooner and removes per-frame Metal wait stalls (macOS). |
| **fastdb** | Gives `master.db` a 64 MB decrypted page cache, faster writes, and fixes SQLITE_BUSY CPU spins (macOS). |
| **relayout** | Opens menus and Preferences sooner and makes resizing smoother. |

### Controllers and inputs

| Mod | What it does |
|---|---|
| **flx4** | Makes a Pioneer DDJ-FLX4 a four-deck controller with stems. |
| **flx4duo** | Two DDJ-FLX4s: one controls decks 1 and 2, the other decks 3 and 4. |
| **pcmastervol** | Keeps the controller's MASTER LEVEL knob working while PC Master OUT is enabled (macOS). |
| **linein** | Plays a turntable, CD player or any audio input through a deck, with the mixer and FX working on it. |

### In the background

| Mod | What it does |
|---|---|
| **framerate** | Runs the screen at full frame rate while a deck plays or you're using rekordbox, and at 30 fps otherwise. |
| **idlewake** | Lets rekordbox rest while nothing plays, instead of waking up a thousand times a second. |
| **screeninfo** | Stops rekordbox from asking macOS about the screen on every redraw (macOS). |
| **midipoll** | Checks for new MIDI controllers every 2 seconds instead of every 0.3 (macOS). |
| **badge** | The PLATENDOOS chip and its Preferences window. |
| **prefs** | Puts rekordbox's own preferences in the same window, searchable alongside the mods'. |

A few Windows ports are off there until tried on a PC (betterfx, idlewake, outputsync, syncrate); switch one on
with `<mod>=1`.

## Building from source

On a Mac with rekordbox 7 in `/Applications/rekordbox 7/` and Xcode's command line tools:

```sh
git clone https://github.com/idiidk/platendoos.git && cd platendoos
tools/build/fetch_inputs.sh     # the models and Windows tables (kept in a release, not in git)
./build.sh                      # builds the mods and makes ~/Applications/platendoos.app
```

`./install.sh` rebuilds and restarts after a change. The Windows version is cross-built on the Mac with
`tools/win/build.sh`. Details, releases and how the patching works:
[Building from source](https://platendoos.idiidk.nl/internals/building.html),
[How it works](https://platendoos.idiidk.nl/internals/how-it-works.html), and the deep dives in [docs/](docs/).

## Good to know

- An unofficial hobby project, not made by or affiliated with AlphaTheta / Pioneer DJ or Spotify. Use it at your
  own risk and keep backups of your library.
- No Spotify audio is ever kept on disk: what the mods need is read from the stream into memory and gone when
  rekordbox quits.
- Apple Music doesn't play in platendoos on macOS (its copy protection only works in AlphaTheta's own build); use
  plain rekordbox for it.

## Licence

[CC BY-NC-SA 4.0](LICENSE): share and change it, with credit, for non-commercial use, under the same licence. The
models and third-party code keep their own licences ([NOTICE.md](NOTICE.md)); the genre model is non-commercial
too.
