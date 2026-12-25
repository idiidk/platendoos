# Changes

What changed per release. Details of each mod are on the [documentation site](https://platendoos.idiidk.nl/mods/).

## 0.9.9 (not released yet)

- **Fixed: the window froze for seconds when a deck loaded a new track while rekordbox was analysing others**
  (analyzer, macOS). rekordbox stopped every running analysis first, one after the other, and its window waited for
  each. Now they run on, and the deck's track gets a place of its own next to them (`analyze_keep_running=0`: as before).
- An analysis that rekordbox stops while Beat This! replaces its beat detector no longer waits for the grid
  (bettergrid, macOS).

## 0.9.8 (2026-12-23)

- **Windows `skins`: OpenGL jog wheel & meter texture refresh.** Switching skins live on Windows now invalidates
  `OpenGLRenderComponentImpl` (`VirtualDeckComp`, `LevelMeter`, `CpuLoadMeter`) so jog-wheel backgrounds and rings
  rebuild immediately in the new theme palette instead of keeping the stock grey square.

## 0.9.7 (2026-12-23)

- **Windows support for `skins`, `phrasebar`, and `radarfeed`.** All three new mods now run natively on Windows 10/11
  (verified on rekordbox 7.2.19, 7.2.20, and 7.3.0):
  - `skins`: live JSON theme engine (auto-detecting the build-specific `colorThemeColourId` table and count), custom
    3-band RGB waveform colors via `WaveView::fixWaveColor`, larger bold BPM/Key deck readouts, and hideable panels.
  - `phrasebar`: DPI-scaled GDI+ layered popup phrase counters per deck with progress bar, beat dots, warning colors,
    and click-to-align bar 1 without stealing focus from rekordbox.
  - `radarfeed`: WinHTTP suggestion client (`http://` and `https://`) and hot-reloading JSON file feed (with UTF-8 BOM
    handling) populating Streaming Radar's `OwnedArray<RowDataTrack>` in exact rank order.

## 0.9.6 (2026-12-23)

- **Customizable UI skins & minimalist performance mode** (new mod `skins`, macOS). Live theme engine backed by
  editable JSON skins in `<config>/skins/` (ships with *High Contrast (djay-inspired)*, *Midnight OLED*, *Club Amber*,
  and *Neon Synthwave*; drop any `.json` file into the folder and it appears in the dropdown automatically and reloads
  on save). Rebuilds Metal jog-wheel textures and repaints every window cleanly on switch, with custom 3-band RGB
  waveform colors, larger bold BPM/Key deck readouts, and hideable FX/Mixer/Video/Lighting panels.
- **Repeating visual phrase counter** (new mod `phrasebar`, macOS). Independent beatgrid-synced phrase counter per
  deck (4, 8, 16, or 32 bars) anchored next to each deck's waveform, with live beat dots, progress bar, amber/pulsing-red
  warning before the next phrase, global bar offset, and click-to-align bar 1.
- **Custom ranked track suggestions in Streaming Radar** (new mod `radarfeed`, macOS). Lets external tools inject
  their own ranked collection tracks into rekordbox's Track Suggestion panel (Streaming Radar -> LIST) via a local HTTP
  endpoint (`radarfeed_url`) or hot-reloading JSON file (`radarfeed_file`), browsable and loadable straight from a
  controller without touching the laptop.
- **Live mod & effect switching without restarting** (core, betterfx, tidyui, xfadelock, and 36 more mods). 40 of 54
  mods — plus all five `betterfx` effect toggles and `tidyui_ads` — now switch on and off live within 0.1 s with no
  restart banner.
- **Fixed:** `relayout` now refreshes visible `TrackInfoView::TitleView` components during analysis and DB updates so
  newly analysed tracks immediately show their deck BPM, key, and artwork instead of staying at `0.00`.

## 0.9.5 (2026-12-22)

- **Smooth, spike-free Color FX Filter** (betterfx). Rebuilt the Color FX Filter around a Zero-Delay Feedback SVF
  with four live-switchable voicings (`betterfx_filter_style`): *Smooth 24 dB* (default — Xone/studio sweep without
  the +6 dB low-pass/high-pass volume spike), *Warm 24 dB* (analog OTA saturation), *Clean 12 dB* (gentle slope), and
  *DJM-900NXS2* (classic +6 dB resonance).
- **Controller MASTER LEVEL knob works with PC Master OUT** (new mod `pcmastervol`, macOS). Keeps rekordbox's
  software master volume active whenever PC Master OUT is on, restoring both the controller's physical MASTER LEVEL
  knob and the on-screen Master Level knob (and returning to normal bypass when PC Master OUT is turned off).
- **4-deck DDJ-FLX4 loop halving/doubling fix** (flx4, patcher). Added `GetLoopActive` indicators (`9F06`/`9F07`) for
  Decks 3 and 4 to the FLX4 MIDI mapping and LED router, fixing "Memory Cue Call Lock. Not available during playback."
  when shortening or doubling active loops on Decks 3 and 4.
- **Faster library database & SQLITE_BUSY spin fix** (new mod `fastdb`, macOS). Gives `master.db` a 64 MB decrypted
  page cache (`fastdb_cache_mb`), in-memory temp tables, `synchronous = NORMAL`, and a 5 s `busy_timeout`, plus
  bounded millisecond backoff in `SQLiteDB::execSql` instead of a 100% CPU spin on lock contention.
- **Faster madmom beat decoding & 32-bit overflow fix** (new mod `fastviterbi`, macOS). Optimizes
  `HiddenMarkovModel::viterbi` with cached transition log tables, pointer-swapping buffers, and 64-bit backpointer
  indexing (fixing a 32-bit allocation overflow on multi-hour mixes).
- **Lower idle CPU, fewer stalls, and cleaner Metal rendering** (idlewake, quickframe). `idlewake` now skips bypassed
  FX `RingBuffer::write` on silent channels (stopping hundreds of MB of ring buffer page dirtying), coalesces 1 ms
  Merge FX / DMX polling loops, fixes `Thread::sleep(0)` busy-spins in streaming download managers, and removes the
  per-block `sleep(2)` throttle in Master Tempo workers. `quickframe` skips `[MTLCommandBuffer waitUntilScheduled]`
  per-frame render stalls and fixes a leaked `+1` retained `MTLTextureDescriptor` on MSAA resize.
- **Fixed:** `install.sh` strips `ELECTRON_RUN_AS_NODE` and waits for macOS's `MIDIServer` idle exit before
  relaunching so DDJ-FLX4 connects reliably after an update.

## 0.9.4 (2026-12-18)

- **Reliable batch analysis of streamed Spotify tracks** (streamio, analyzer). `streamio` no longer adopts a live RAM
  buffer unless the analysis thread actually opened the live stub reader, preventing a 30-second self-deadlock during
  Playlist Analysis or manual Track Analysis. `analyzer` also now detects aborted/no-audio Spotify analyses even when a
  brief stream poll occurred (so they are retried rather than falsely marked analysed) and logs deck-playing throttling
  per run.

## 0.9.3 (2026-12-18)

- **Zoom out much further on the deck waveforms** (new mod zoomout, macOS, by `@jipvanb`). Five more levels on rekordbox's own zoom
  button, from 24 seconds across the screen to 8 minutes: a whole track at once.
- **Two DDJ-FLX4s for four decks** (new mod flx4duo, macOS; Windows untested, `flx4duo=1`, by `@jipvanb`). One controls decks 1 and 2,
  the other decks 3 and 4, each with its own beat FX; SHIFT + PLAY swaps them. `flx4duo=0` switches it off. Not tried
  with two real controllers yet.

## 0.9.2 (2026-12-17)

- **A portable platendoos that starts logged in** (patcher). *Portable copy: with my rekordbox login* puts your
  rekordbox login in the copy, so it no longer asks for it on every new computer. Whoever has the stick can then
  use your account in it. Untick the option to leave it out; making the copy again unticked takes it off a stick.
- **The portable copy goes on your rekordbox stick** (patcher). A Mac can now make and run it on exFAT and FAT32,
  the formats rekordbox's players read, next to your exported music. The Mac patcher and the Windows patcher can
  both make their copy into the same folder: one stick for both, sharing the login. Hardened for USB sticks on
  both platforms (clean SQLite shutdown, AppleDouble `._*` filtering, host temp paths, `rekordboxAgent` conflict
  warnings, and safer Windows path/registry hooks).
- **A portable copy uses each computer's own audio setup** (patcher). The audio device, its routing and buffer and
  the window's place are kept per computer. On a computer with rekordbox installed the copy starts with that
  rekordbox's audio setup, elsewhere with rekordbox's defaults; your other settings travel as before.
- **Choose which rekordbox to patch** (patcher). With more than one rekordbox on the computer the patcher took
  the newest. Now the path under the rekordbox version is a list: pick another installed version, or *Choose
  another rekordbox…* for one anywhere (for example unpacked from its installer). Install and Portable copy both
  use it; from the command line it is `--rekordbox <path>`.
- **A Mac portable copy is about 1 GB smaller** (patcher). rekordbox ships every program twice, for Intel and for
  Apple Silicon; the new option *Portable copy: for Apple Silicon Macs only* (on by default on an Apple Silicon Mac)
  leaves the other half out, 2.6 GB down to 1.5 GB. Untick it for a stick that must also run on an Intel Mac.
- **A calmer, safer patcher and tool windows** (patcher, ui). The patcher shows only the options for *Install* or
  *Portable copy*, blocks closing while busy, adds a two-step *Uninstall* confirmation, a *Defaults* reset and filter
  in the mods list, and *Copy details* on the log. Preferences gains `⌘F`/`Ctrl+F` multi-word search, a *Changed*
  filter, and keyboard navigation; Analysis, Auto Cues, Genres and Stem Separation gain filters, tooltips, live
  throughput, and fixed `.primary` hover styling. Tool windows now close with `⌘W` on macOS and remember their size
  and position on Windows.
- **Much faster, tighter beat grids, waveforms, stems, and live deck loads** (bettergrid, streamio, quickdeck,
  parallel, analyzer, betterstems, spotifydl, relayout, tfpool). `bettergrid` refines Beat This!'s tempo and beats
  with a 500 fps spectral flux transient fitter in parallel with batched Core ML inference; on fast Macs
  (`bettergrid_mode=replace`), rekordbox's own beat detector and unused key resampler no longer run. `streamio`
  stream-decodes local lossless files (`.flac`, `.wav`, `.aif`, `.aiff`) and streams audio into Beat This! as it
  reads, pushing waveforms and grids onto live decks in ~1.5–1.8 s without the 500 ms importing pop-up. `parallel`
  runs `WaveCreator`'s biquads via 8-way NEON and parallelizes its four waveform builders across cores; `betterstems`
  pipelines CPU STFT/iSTFT alongside GPU HTDemucs; `spotifydl` removes rekordbox's per-chunk Ogg rescan and trims
  hardcoded Spotify polling sleeps; `relayout` replaces `PlayerComponent::sendLookAndFeelChange()` with `repaint()`
  on track/DB updates to eliminate 50–251 ms mid-set UI stalls.
- **Better keys, and the network's key by default** (betterkey). Keys now come from OpenKeyScan 3 (71.4 % on
  GiantSteps, MIT-licensed), and `betterkey_mode` now defaults to `replace`: rekordbox's own key detection no longer
  runs alongside.
- **Calm header** (new mod `tidyui`, macOS). Hides the "Free Plus" plan button in the header, suppresses the floating
  advertisement banner, and silences trial upgrade pop-ups (purely visual, toggleable live).
- **Clean deck on load** (new mod `cleanload`, macOS). Automatically unmutes stems and resets Key Shift when loading
  a new track onto a deck, while preserving Instant Doubles.
- **BPM difference column** (new mod `bpmdelta`, macOS and Windows). Adds a sortable `BPM Δ` column showing each
  track's percentage tempo distance from the master deck (including half/double time), updating live.
- **Spotify metadata overlay** (new mod `spotifymeta`, macOS and Windows). Fills blank BPM, Key and Genre cells on
  Spotify Search and un-imported Spotify playlists from tracks platendoos already knows.
- **Lower memory pressure on 16 GB Macs** (audiomem, analysis, tfpool, spotifyaudio). Caps wired FX ring buffers to
  192 MB on ≤16 GB Macs (`audiomem_fx_mb`, reclaiming ~460 MB of wired RAM), unpins idle FX rings, caps in-memory
  analysis audio to 384 MiB / 45 s LRU, evicts idle TensorFlow sessions, and scopes the swap warning to active
  playing-deck pressure.
- **Fixed:** a portable copy made with your settings no longer carries login tokens when the login option is unticked;
  resolved data races and leaks in `stemcache`, `quickdeck`, `audiomem`, `bettergrid`, `betterkey`, `spotifyapi`, and
  `spotifyfix`.
- **Windows:** the new key model and cross-platform mods build cleanly, but haven't run on a real PC yet.

## 0.9.1 (2026-12-14)

- **Loop a turntable or other input from the DDJ-FLX4** (linein, flx4). On a deck playing an input, LOOP IN / OUT,
  4 BEAT, half, double, exit and reloop work as on a track, in whole beats of the input's tempo. `linein_loop=0`
  switches it off.
- **A portable platendoos for a USB stick** (patcher). *Portable copy…* makes a folder with rekordbox, the mods and
  the FLX4 mapping that keeps its library, settings and login to itself on any computer, installing nothing there.
  It starts with your library and settings (not the logins or the music); untick the option for a fresh one.
- **The tempo gauge no longer shows on a synced deck that isn't the master** (flx4), where the tempo fader does
  nothing anyway.
- **More mods on Windows:** linein's input tempo and loops, bettergrid's collection BPM, tfpool's warm-up, and
  betterfx (filter, EQ, isolator), outputsync, idlewake, relayout, syncrate and the FLX4's track move.
- **Fixed:** no text in the FLX4's messages and gauges on a Windows without the Segoe UI font (flx4).
- **Fixed:** on Windows a mod that doesn't know the installed rekordbox build is switched off again, as on macOS,
  instead of risking a crash.
- **Windows:** the new parts haven't run on a real PC yet, so some are off by default there: `betterfx=1`,
  `idlewake=1`, `relayout=1`, `outputsync=1`, `syncrate=1` and `flx4_move=1` switch them on.

## 0.9.0 (2026-12-04)

- **Move a playing track to the other side of the DDJ-FLX4** (flx4, Apple Silicon Macs). Hold SHIFT on its side and
  press LOAD on the other: it keeps playing there without a break, with its faders, EQ, stems, loop and sync.
- **See where to move the tempo fader** (flx4). A live gauge over the deck shows the fader and the deck's tempo until
  the fader catches up, replacing the "TEMPO HELD" message.
- **A synced deck no longer stays at half tempo** (new mod syncrate, macOS). It comes back up once the master's tempo
  does.
- **Fixed:** rekordbox could crash when a DDJ-FLX4 was unplugged while a side was on deck 3 or 4 (flx4).
- **Fixed:** rekordbox could report a crash after it was closed (macOS).
- **Fixed:** the tempo could jump after moving the tempo fader with SHIFT held, or when the deck's tempo was outside
  the fader's range (flx4).

## 0.8.1 (2026-12-03)

- **Fixed:** the chip no longer warns about memory just because old swap is left over (audiomem, macOS). It warns
  only while the Mac is short of memory right now.

## 0.8.0 (2026-12-03)

- **Played marks for tracks from a USB stick** (new mod usbplayed, macOS and Windows). Tracks played from a stick in
  Performance mode get rekordbox's played colour, by its own rules and reset. Nothing is written to the stick or
  collection; `usbplayed_keep=0` forgets them on restart. https://github.com/idiidk/platendoos/issues/2
- **rekordbox 7.3.0 supported** (macOS and Windows). 7.2.19 and 7.2.20 keep working.
- **Fixed:** platendoos no longer quits by itself a few seconds after starting with rekordbox 7.2.20 (macOS).

## 0.7.8 (2026-12-01)

- **Fixed:** the Preferences window no longer vanishes behind rekordbox's main window when you change the audio
  device in it (badge, macOS).

## 0.7.7 (2026-12-01)

- **A deck playing an input shows its tempo** (linein, macOS). Instead of INPUT THROUGH you get the detected BPM with
  AUTO and TAP, and Beat FX follow it. https://github.com/idiidk/platendoos/issues/1
- **SHIFT + LOAD unloads a deck that plays an input** (flx4), unless it's playing. `flx4_shift_load=unload` does it
  on every deck, `rekordbox` never.
- **Fixed:** the detected input tempo was about 3% low with 128-sample audio blocks (linein).

## 0.7.6 (2026-12-01)

- **The chip says when something needs attention** (badge). An orange or red edge, and its window lists each problem
  with what to do: disk nearly full, low memory, Spotify limits, a missing cache drive, mods off on an unknown
  rekordbox.
- **Bad grids from older versions are found again** (analyzer, bettergrid). "Re-analyse old grids" also picks grids
  with late bars (11–15 November) and half-tempo grids, put back at full tempo where the genre has a tempo range.
- **A held tempo fader says so** (flx4). A note over the deck shows where the fader and the deck are and which way to
  move.
- **Back to 2 decks puts a side on deck 1 or 2** (flx4), so it never works a deck that isn't on screen.
- **A USB blip keeps your decks** (flx4). On reconnect each side keeps its deck, STEMS and pad mode.
- **The chip's window shows the platendoos version** (badge) instead of a commit id.
- **Fixed:** a Spotify track refused for a while during a re-analysis was counted as analysed; it is now retried
  once the limit is over (analyzer).
- **Fixed:** after a jump a muted stem could play as the full track, or briefly go silent (stemcache, macOS).
- **Fixed:** loading a track while stems were being made at the playhead could hold up the window (stemcache, macOS).
- **Fixed:** quitting rekordbox while listening to an input could crash it (linein).
- **Windows:** the same changes are built in but weren't run on Windows for this release.

## 0.7.5 (2026-11-27)

- **Stems stay ahead of the playhead** (stemcache, macOS). The part under the playhead and the next 30 seconds are
  separated first and kept topped up while the track plays, so a slower Mac with two decks running no longer
  briefly plays the full track. After a jump, the new place goes first.

## 0.7.4 (2026-11-27)

- **Phrases for tracks from a USB stick** (new mod usbphrases, macOS and Windows). A track loaded straight from a
  rekordbox USB export shows its phrase blocks under the waveform, like your own tracks. Nothing is written to your
  collection, and phrase edits on such a deck aren't saved.
- **Stems where you are, in about a third of a second** (stemcache, betterstems, macOS). Use a stem control or jump
  to a place without stems, and the seconds around the playhead are separated first: a muted stem is gone 0.3 s
  after the press. `stemcache_quick=0` turns it off.
- **The part you're at is separated first** (stemcache). The whole track is still separated in the background, but
  the part under the playhead goes first, after every jump too and also with rekordbox's quality (Demucs) setting,
  so stems are usually there before you reach for them.
- **About 900 MB less memory** (stemcache, betterstems, macOS and Windows). rekordbox's own stem model now stays
  unloaded until it is actually needed, since betterstems makes the stems. `stemcache_lazy_model=0` loads it at
  startup as before.
- **Cleaner stems every 11 seconds** (stemcache, betterstems, macOS). Each separated part now gets extra audio on
  both sides, so the stems are no rougher where one part meets the next. Stems stored earlier are separated again
  once.
- **Stems no longer wait for the beat analysis** (betterstems) of a newly loaded track, which could take up to 8 s.
- **Livelier audio settings in the Preferences window** (prefs, outputsync). New audio devices show up after
  *Refresh* and when devices change, the output delay applies while you drag its slider, and a *Now:* line shows
  the delay in use.
- **Fixed:** after switching to or from the STEMS pads the DDJ-FLX4 could be left on PAD FX with dark pads or stuck
  stem lights, the pad mode button went out on decks 3 and 4, and the first SHIFT + PLAY after startup put the
  beat FX on no channel (flx4).
- **Fixed:** a beat grid that runs backwards in time (seen on two hardcore tracks) is never saved; only its longest
  run of beats in order is kept (bettergrid).
- **Windows:** the part under the playhead goes first there too, but this is not yet tried on a real PC.

## 0.7.3 (2026-11-27)

- **A turntable through a deck** (new mod linein, macOS and Windows). Play any audio input (a USB turntable, an
  audio interface with a turntable or CDJ) through a deck, with its mixer channel, EQ, filter, faders and FX working
  on it. Pick a device per deck in the Preferences window; it plays while no track is loaded. Not yet tried with a
  real turntable: reports are welcome.
- **rekordbox's own settings in the Preferences window** (new mod prefs, macOS and Windows). All of rekordbox's
  Preferences categories and pages are one click away in the sidebar, tidied up, and one search finds rekordbox's
  settings and the mods' together. Changes go through rekordbox's own controls, so rekordbox saves them itself.
- **A new Preferences window** (badge). Clicking the PLATENDOOS chip opens a small window with versions, the log
  and a *Preferences…* button. The Preferences window is organised by what you want to set (Decks & sound, Stems,
  Grids, keys & cues, Spotify, Track list, Hardware, Speed, General), with plain-language options and search.
- **⌘, and rekordbox's gear open the Preferences window** (prefs), at the page you used last; Plan, Keyboard and DVS
  still open rekordbox's own dialog, as does a button at the bottom of the sidebar.
- **A Restart rekordbox button** (badge, macOS and Windows). When a change needs a restart, the orange bar has a
  button that quits rekordbox properly and opens it again, asking first while a deck is playing. Options read only
  at startup now say *applies after a restart*.
- **Speakers and headphones settings moved to rekordbox's Audio page** (outputsync). The metronome for lining them up
  can be switched on there, its every fourth click is higher, and *Refresh audio devices* finds a device that was
  plugged in or stays silent, without a restart.
- **Settings apply live.** Column titles (`keycol_title`, `bettergrid_title`, `betterkey_title`) update within a
  second, and autocue's layout options now work like the same change in the Auto cues window.
- **Fixed:** some Preferences areas (Speed, Hardware and others) did nothing when clicked; a `config.txt` saved by
  Notepad no longer gets its list of options twice.
- **Windows:** linein, prefs, stems on demand and "keep only what I separate" now ran on a real PC and are on by
  default there, as on a Mac. A turntable on Windows is still untested.

## 0.7.2 (2026-11-26)

- **Grids on the kick when something else is on the beat** (bettergrid). When a percussion layer sits on the beat
  and the kick clearly comes 50 ms or more after it all through a track, the grid moves onto the kicks.
  `bettergrid_kick=0` turns this off.
- **Fixed:** grids that slid off the music when rekordbox labelled its beats with one tempo but spaced them at
  another (bettergrid). Beat This!'s grid is now used then; re-analyse a track to get it.

## 0.7.1 (2026-11-26)

- **Clearer stem saving choices** (stemcache). *Keep on disk* is now *Save stems to disk*, with *Everything*, *Only
  what I separate in this window* and *Nothing*, each explained in plain words. Your choice stays.

## 0.7.0 (2026-11-26)

- **A settings window** (badge). Clicking the PLATENDOOS chip opens every mod's settings, with switches, search and
  a reset per option. Changes are written to `config.txt` at once and apply within seconds; a mod's own switch needs
  a restart.
- **Choose which stems are kept** (stemcache). In the stems window (`stemcache_keep`): every track, only the tracks
  you separate there, or none. Other tracks still get stems on a deck, but they're forgotten when rekordbox quits.
- **Stems on demand** (stemcache, off by default). With `stemcache_ondemand=1` a loaded track is only separated
  once you use a stem control, starting where it plays: the muted stem drops out about a second later.
- **Clicks show sooner** (new mod quickframe, macOS). Buttons light up 10 to 15 ms sooner, and about 35 ms sooner
  while no deck is playing.
- **Menus and Preferences open faster, resizing is twice as smooth** (new mod relayout, macOS). rekordbox no longer
  redraws its whole window and hidden panels every time a menu, tooltip or dialog opens; options that used to
  freeze the window for 200 ms now take about 80.
- **Full frame rate with empty decks** (framerate). The window runs at full speed while you use mouse or keyboard,
  even with nothing loaded. `framerate_empty=0` brings back rekordbox's own behaviour.
- **The overview waveform streams in** (quickdeck, macOS). For a track that isn't analysed yet, it now grows from
  the left while the track is read instead of staying empty for seconds.
- **The waveform stays put when the grid comes in** (quickdeck, macOS); only the grid lines are redrawn.
- **Less work in the background** (new mod idlewake, macOS). rekordbox rests while nothing plays: about a tenth
  less processor use when idle, with the same sound.
- **Fixed:** beat grids that rekordbox put on a hi-hat or clap instead of the kick are corrected when the track is
  analysed again (bettergrid).
- **Windows:** the settings window, which stems are kept, stems on demand and the full frame rate are built but not
  yet run on a PC. The other speed-ups, the streaming overview and the grid-only redraw are macOS only for now.

## 0.6.2 (2026-11-25)

- **Fixed:** on Macs set up with the patcher, betterstems never found its model, so rekordbox's own engine made the
  stems (betterstems). HTDemucs stems now come as intended, cleaner and on the GPU, the next time a track is loaded.

## 0.6.1 (2026-11-25)

- **Fixed:** platendoos crashed at launch with an Apple Music account signed in (macOS). It now starts normally, but
  Apple Music's copy-protected tracks don't play in platendoos; they still do in plain rekordbox.

## 0.6.0 (2026-11-23)

- **Auto cues as memory cues, with your own pad layout** (autocue). A new **Layout** button picks each cue's hot cue
  pad (A–H or none) and whether it is also a memory cue, with six presets for CDJs with fewer pads. Changes apply to
  every track in the window at once.
- **Auto cue rulesets** (autocue). Choose where intro, build and outro cues go: Arrangement (default), builds 8 or 16
  bars before the drop, Mix points or Long blends, or set each rule yourself.
- **Auto cues without a language model** (autocue). Pick **No model** under ⚙ (`autocue_provider=none`): the rules
  place the cues, with nothing sent anywhere and no key or cost.
- **Replace existing cues also replaces memory cues** (autocue). A track keeps at most ten; what doesn't fit is left
  out and the status line says how many.
- **Fixed:** hovering a cue card in the Auto cues window no longer shifts its text (autocue).
- **Windows:** these auto cue changes build there but have not been run yet.

## 0.5.1 (2026-11-23)

- **HTDemucs stems work on graphics cards that gave noise** (betterstems, Windows). A DirectML fault turned the stems
  into loud noise on some cards. The model now avoids it, at the same speed. Stems made with HTDemucs on Windows
  before are separated again.
- **Two more tries before falling back** (betterstems, Windows). A card that still gives unusable stems tries
  HTDemucs in two safer modes before rekordbox's own engine takes over. `betterstems_safe=1` or `2` starts in one of
  them.

## 0.5.0 (2026-11-23)

- **Intel Macs, in beta.** The macOS patcher now installs platendoos on Intel Macs too (rekordbox 7.2.19 and 7.2.20),
  with every mod. Not yet tried on a real Intel Mac: if you try it, the log (`~/Library/Logs/rekordbox-mods.log`)
  helps a lot. Details: [docs/intel-mac.md](docs/intel-mac.md).
- **Stems that come out as noise switch HTDemucs off** (betterstems, Windows and Intel Macs). rekordbox's own engine
  separates for the rest of the session, and the log says why.
- **Fixed:** quitting rekordbox could end in a crash report (macOS).
- **Fixed:** the beat-detection warm-up at launch could use the models of another platendoos install.

## 0.4.2 (2026-11-23)

- **Fixed:** the patcher and the mods didn't start on macOS 13, 14 and 15. On macOS 13, rekordbox's own engine
  makes the stems (HTDemucs needs macOS 14).

## 0.4.1 (2026-11-23)

- **AIFF files on Windows** (autocue, genres). The auto cues and genres windows now read `.aif` / `.aiff` files on
  Windows too.
- **Fixed:** rekordbox crashed a few seconds after a track loaded when STEMS was set to three parts (stemcache,
  betterstems). Thanks to the people on r/Rekordbox who reported it and sent their logs.

## 0.4.0 (2026-11-20)

- **Spotify audio stays off the disk.** What the mods need of a Spotify track is read from the stream into memory
  and is gone when rekordbox quits. Analysis results (grids, keys, genres, cues, waveforms) are kept as before.
- **Spotify stems on a deck, in memory** (stemcache). A Spotify track gets stems from its first load. The last ones
  stay in memory (`stemcache_memory_mb=384`), so loading the track again has its stems at once.
- **Auto cues and genres on Spotify playlists** (spotifyaudio, new). The windows read Spotify tracks from the stream
  into memory, with nothing on disk (`spotifyaudio_mb=256`).
- **Crossfader lock on Windows** (xfadelock). The lock button next to the on-screen crossfader now works in
  rekordbox for Windows too.
- **Bars start where the music says** (bettergrid). When rekordbox and Beat This! disagree, the 1 goes on the beat
  where the track changes (a drop, a breakdown), else where the kick comes in. `bettergrid_bars=0` turns it off.
- **Grids on the off-beats move onto the kicks** (bettergrid). A grid that sat between the kicks is now set right
  by the kick drum's own level.
- The PLATENDOOS chip's window and the patcher say which edition runs (see [docs/editions.md](docs/editions.md)).

## 0.3.1 (2026-11-19)

- **Calmer track menu on Windows** (tidymenu). No greyed-out items and the mods' items in one *platendoos* submenu,
  now in rekordbox for Windows too.
- The README shows betterkey's accuracy: 67.5 % on the GiantSteps key dataset, against rekordbox's 56.8 %.

## 0.3.0 (2026-11-19)

- **rekordbox 7.2.20 supported** on macOS and Windows, with every mod on. 7.2.19 keeps working. On a Windows version
  it doesn't know, the patcher places what it can; mods it can't place stay off.
- **audiomem** (new, macOS): no more clicks when the Mac runs short of memory. It keeps rekordbox's FX buffers and
  the next 20 s of every loaded deck in memory.
- **xfadelock** (new, macOS): a lock button next to the on-screen crossfader holds it exactly in the middle.
- **tidymenu** (new, macOS): the track menu leaves out greyed-out items and puts the mods' items in one
  *platendoos* submenu.
- **Windows on selected tracks.** Select some tracks, right-click, and a mod's window lists only those.
- **Re-analyze** selected tracks from the track menu, right away and without rekordbox's Analysis Setting dialog.
- **Genre first** (genres). On analysis a track's genre is detected first, picks the grid's tempo (140, not 70) and
  fills an empty Genre field. Hardcore tempo ranges added, and a redesigned genres window.
- **Stems cache on an external drive** (stemcache). A USB stick, SD card or external disk works without getting in
  the way of playback; new stems are moved over only while nothing reads from the drive.
- **DDJ-FLX4: switching a side never changes a deck's tempo** (flx4). SHIFT + PLAY no longer moves a sync master's
  tempo mid-mix (`flx4_keep_tempo=0` for rekordbox's behaviour). The tempo fader takes over only once it reaches the
  deck's real tempo.
- **DDJ-FLX4 deck numbers in blue** (flx4, macOS) show which decks the two sides control; deck messages appear over
  their deck.
- **Faster deck loads.** The window freezes for less time at a load (about 0.04 s on macOS, 0.13 s on Windows).
- **Analysing during a set leaves the audio alone.** While a deck plays, analysis takes one track at a time
  (`analyze_live`).
- **The first track of the night isn't slower.** The neural networks load one after another at launch.
- **Beat grids come sooner.** Stems wait while a track is in beat detection, and a deck shows rekordbox's grid
  until the Beat This! grid is ready.
- **Lighter deck loads on Windows without a fast graphics card.** rekordbox's own engine makes the stems and a deck
  gets rekordbox's grid at once (`betterstems_slow=1`, `bettergrid_slow=1` give the old behaviour back).
- **Analysis window:** Spotify tracks wait out Spotify's streaming limit instead of failing; a Genre column with the
  genres mod.
- **multisort:** the other sorted columns are drawn blue with their arrow; *Key @ Master* re-sorts within them.
- **Collection BPM follows the grid** (bettergrid, macOS). A track listed as 140 no longer has a grid at 70.
- **autocue and genres are on by default on Windows.**
- **Fixed:** picking one of the mods' menu items also started rekordbox's *Analyse tracks*.
- **Fixed:** the playlist rekordbox reopens at launch stayed empty (Windows).
- **Fixed:** after installing, rekordbox's start could hang for two minutes on the microphone question (macOS).
  macOS now asks once after the patcher: click *Allow*.

## 0.2.0 (2026-11-16)

The first public release: the patchers for macOS and Windows, made for rekordbox 7.2.19. Licence CC BY-NC-SA 4.0.

