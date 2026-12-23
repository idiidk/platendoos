# All mods

Every mod is on by default. Switch one on or off in the Preferences window (the PLATENDOOS chip) or with `<mod>=0` in
the config — most mods apply live without restarting, while deep startup mods ask for a restart. <span class="pd-tag">mac</span>
means macOS only, <span class="pd-tag">win</span> Windows only.

## Spotify

| Mod | What it does |
|---|---|
<!--@private mods-index-spotify-first-->
| [spotifyapi](./spotifyapi) | Big Spotify playlists show up about twice as fast. |
| [spotifyfix](./spotifyfix) | Stops endless playlist reloads and a download freeze. |
| [spotifystart](./spotifystart) <span class="pd-tag">win</span> | Fixes Spotify hanging on "loading the library" (7.2.19 for Windows). |
| [autocue](./autocue) | Sets intro, drop, breakdown and outro cues on a playlist's tracks. |
| [genres](./genres) | Fills the Genre field from what the music sounds like. |
| [spotifymeta](./spotifymeta) | Fills blank BPM, Key and Genre cells on Spotify Search and un-imported playlists. |
| [spotifyaudio](./spotifyaudio) | Reads Spotify audio into memory for the auto cues and genres windows. |
<!--@private mods-index-spotify-b-->
<!--@public mods-index-artcache-->
| [artcache](./artcache) | Remembers far more cover art, so covers aren't downloaded again. |
<!--@/public-->
| [spotifylog](./spotifylog) | Stops rekordbox rewriting its Spotify log several times a second. |
| [spotifydl](./spotifydl) | Speeds up Spotify downloads and polling, and logs where load time goes. |

## Analysis

| Mod | What it does |
|---|---|
| [analyzer](./analyzer) | Analyses any playlist, Spotify ones too, several tracks at once. |
| [bettergrid](./bettergrid) | Better beat grids, with the right tempo for the genre. |
| [betterkey](./betterkey) | A neural key detector: 71.4 % right against rekordbox's 56.8 %. |
| [quickdeck](./quickdeck) | A new track's waveforms and grid show on the deck while it's analysed. |
| [parallel](./parallel) | Analyses on three cores instead of one. |
| [tfpool](./tfpool) | Keeps the beat-detection network loaded between tracks. |
| [streamio](./streamio) | Faster audio reading during analysis; phrase analysis 4× faster. |
| [fastviterbi](./fastviterbi) <span class="pd-tag">mac</span> | Faster madmom beat/downbeat decoding and 64-bit-safe long-mix handling. |
| [timing](./timing) | Logs how long each analysis step takes. |

## Browsing and playing

| Mod | What it does |
|---|---|
<!--@public mods-index-stemcache-->
| [stemcache](./stemcache) | Stems ready at once, whole playlists ahead of time, and stems for Spotify tracks. |
<!--@/public-->
| [betterstems](./betterstems) | Cleaner stems with HTDemucs v4 on the GPU. |
| [fastwave](./fastwave) | Waveforms come back in 30 ms instead of half a second. |
| [audiomem](./audiomem) <span class="pd-tag">mac</span> | No dropouts when the Mac runs short of memory. |
| [betterfx](./betterfx) | Better-sounding filter, EQ, isolator, reverb, echo and roll. |
| [zoomout](./zoomout) <span class="pd-tag">mac</span> | Zooms the deck waveforms out up to 20 times further, far enough to see a whole track. |
| [phrasebar](./phrasebar) <span class="pd-tag">mac</span> | Repeating 4/8/16/32-bar beatgrid-synced visual phrase counter per deck. |
| [skins](./skins) <span class="pd-tag">mac</span> | Live JSON UI skins, custom waveform colors, larger BPM/Key readouts, and minimalist mode. |
| [radarfeed](./radarfeed) <span class="pd-tag">mac</span> | Feed your own ranked collection suggestions into Streaming Radar (LIST) via HTTP or JSON. |
| [keepmaster](./keepmaster) | Changing the sync master never changes the tempo you hear. |
| [syncrate](./syncrate) | A synced deck stuck at half or double tempo goes back by itself. |
| [cleanload](./cleanload) <span class="pd-tag">mac</span> | Unmutes stems and resets Key Shift on fresh deck loads. |
| [tidymenu](./tidymenu) | A track menu without greyed-out items, the mods' items in one submenu. |
| [tidyui](./tidyui) <span class="pd-tag">mac</span> | Hides the Free Plus plan button, floating ad banner and trial upgrade pop-ups. |
| [multisort](./multisort) | Sort the track list by several columns at once. |
| [keycolumn](./keycolumn) | A **Key @ Master** column: each track's key at the master's tempo. |
| [bpmdelta](./bpmdelta) | A sortable **BPM Δ** column: percentage tempo distance to the master deck. |
| [xfadelock](./xfadelock) | A lock button that holds the crossfader in the middle. |
| [usbphrases](./usbphrases) | Tracks from a USB stick show their phrases on the deck. |
| [usbplayed](./usbplayed) | Tracks played from a USB stick get the played colour. |
| [outputsync](./outputsync) | Speakers and headphones in time when playing to two devices. |
| [fontcache](./fontcache) <span class="pd-tag">mac</span> | Cheaper text drawing, so scrolling feels lighter. |
| [quickframe](./quickframe) <span class="pd-tag">mac</span> | Clicks show on screen sooner and skips per-frame Metal wait stalls. |
| [fastdb](./fastdb) <span class="pd-tag">mac</span> | 64 MB decrypted `master.db` page cache, faster writes, and no `SQLITE_BUSY` spins. |
| [relayout](./relayout) | Menus and Preferences open sooner, resizing is smoother. |

## Controllers

| Mod | What it does |
|---|---|
| [flx4](./flx4) | Makes a DDJ-FLX4 a four-deck controller with stems. |
| [flx4duo](./flx4duo) | Two DDJ-FLX4s: one controls decks 1 and 2, the other decks 3 and 4. |
| [pcmastervol](./pcmastervol) <span class="pd-tag">mac</span> | Keeps the controller's MASTER LEVEL knob active while PC Master OUT is on. |
| [linein](./linein) | Play a turntable or any audio input through a deck, on any controller. |

## Quieter in the background

These trim the work rekordbox does while you're doing nothing, so it stays cooler and easier on your battery.

| Mod | What it does |
|---|---|
| [framerate](./framerate) | Full frame rate only while a deck plays or you're using the computer. |
| [badge](./badge) | The PLATENDOOS chip and the Preferences window. |
| [prefs](./prefs) | rekordbox's own preferences in the Preferences window, with one search. |
| [screeninfo](./screeninfo) <span class="pd-tag">mac</span> | Stops a screen query on every redraw. |
| [midipoll](./midipoll) <span class="pd-tag">mac</span> | Looks for new MIDI controllers every 2 s instead of every 0.3 s. |
| [idlewake](./idlewake) | MIDI, meters and silent channels rest while nothing plays. |

## Mods that work together

Each mod works alone; a window says when a feature needs another one.

| Feature | Needs |
|---|---|
<!--@public mods-index-pair-stems-->
| Stems for Spotify tracks on a deck | [stemcache](./stemcache) |
<!--@/public-->
| HTDemucs stems kept on disk | [betterstems](./betterstems) + [stemcache](./stemcache) |
| *Genre first*: the genre picks the grid's tempo | [genres](./genres) + [bettergrid](./bettergrid) (+ [analyzer](./analyzer) for the switch) |
| A Beat This! grid on the deck early | [quickdeck](./quickdeck) + [bettergrid](./bettergrid) |
<!--@private mods-index-pair-b-->
<!--@public mods-index-pair-autocue-->
| Auto cues per stem | [autocue](./autocue) + [betterstems](./betterstems) |
<!--@/public-->
| The CNN Key column and Re-analyze | [betterkey](./betterkey), [analyzer](./analyzer) |
