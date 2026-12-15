# Troubleshooting and FAQ

## First, look at the log

| macOS | Windows |
|---|---|
| `~/Library/Logs/rekordbox-mods.log` | `%LOCALAPPDATA%\rekordbox-mods\rekordbox-mods.log` |

The chip's window opens it (**Open log**). The first lines say which rekordbox build this is (`tested`, `checked` or
`untested`) and which mods loaded or were switched off, and why.

## Installing and starting

### The patcher won't open (macOS)

It isn't notarised: *System Settings > Privacy & Security* > **Open Anyway**, or right-click the app > *Open*.

### Windows warns about the patcher

It isn't signed: **More info > Run anyway**.

### The patcher says it can't install

It says why (rekordbox open or not found, an already changed rekordbox, too little disk space, an unknown version,
missing files). Fix that and try again; nothing was changed.

### rekordbox hangs at start, or has no sound (macOS)

macOS is asking for the microphone, and rekordbox waits for the answer (it can be behind other windows). Click
**Allow**. Clicked *Don't Allow*? Allow it in *System Settings > Privacy & Security > Microphone*.

### Apple Music tracks don't play (macOS)

Expected: Apple Music's copy protection only works in unmodified rekordbox. Use plain rekordbox for Apple Music; it
stays installed next to platendoos and shares the library.

### A mod is off after a rekordbox update

A mod whose part of rekordbox changed switches itself off; the rest keep working. Run the patcher again. If the mod
stays off, it needs a new platendoos release. See [When rekordbox updates](/internals/rekordbox-updates).

### I switched a mod off and nothing happened

On/off switches apply at the next start of rekordbox; the chip pulses orange until then. Other options apply within
seconds.

## Spotify

### Spotify tracks don't get stems

<!--@public trouble-stems-->
Turn on [stemcache](/mods/stemcache) (`stemcache_spotify=1`) and rekordbox's STEMS feature (*Preferences >
Extensions > STEMS*). Spotify tracks get stems on a deck, not in the stems window.
<!--@/public-->

### "streaming limit reached"

Spotify allows about 30 downloads a minute. platendoos waits it out and retries the track at the end.

## Sound and decks

### A beat grid is at half or double tempo

Analyse with *Genre first* on ([genres](/mods/genres)). If rekordbox's *Cloud Analysis* found the track online, it
skipped Beat This!: turn it off (*Preferences > Analysis*) and re-analyse.

### Clicks or dropouts (macOS)

Keep audiomem on, close other apps, try a buffer size of 256 or 512. See [Performance](/guides/performance).

### Scratching a paused deck feels choppy

[framerate](/mods/framerate) doesn't see a jog wheel as input. Set `framerate=0`.

### Stems or grids look wrong on Windows

Set `gpu=0` and restart rekordbox. See [Windows notes](/guides/windows).

### The cache drive was unplugged

Nothing new moves to it; what waits on the internal disk is still used. A hanging stick needs a replug. See
[Caches](/guides/caches).

## FAQ

**Does platendoos change my rekordbox?** No. On macOS it's a separate copy; on Windows it starts your installed
rekordbox with the mods. Only the DDJ-FLX4 mapping on Windows is changed, if ticked, and put back on uninstall.

**Does it change my library?** Like rekordbox does, when you ask: analyses, grids, genres, cues, playlists. Keep
backups.

**Can I run plain rekordbox and platendoos at the same time?** No: they share the library.

**Can I turn everything off?** *All off* in the patcher, or use plain rekordbox.

**Is it official?** No. It's a hobby project, not made by or affiliated with AlphaTheta / Pioneer DJ or Spotify.

**Can I use it commercially?** No: CC BY-NC-SA 4.0. See [Licence and credits](/internals/licence).

## Reporting a problem

Open an issue on [GitHub](https://github.com/idiidk/platendoos/issues) with your platform, rekordbox and platendoos
versions (the chip shows both), what happened, and the log's first lines plus the part around the problem (check it
for paths and track titles first). For an install problem, add the output of `--check`
([Installation](/getting-started/installation#from-the-command-line)).

Turning one mod off at a time (and restarting) quickly finds the one involved.
