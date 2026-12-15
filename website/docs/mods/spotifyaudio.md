# spotifyaudio

Lets the [auto cues](./autocue) and [genres](./genres) windows listen to Spotify tracks. The audio is streamed into
memory; nothing is written to disk.

<ModInfo name="spotifyaudio" group="Spotify" needs="Used by [autocue] and [genres] for Spotify tracks" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `spotifyaudio` | `1` | `0` turns the mod off (restart); the windows then skip Spotify tracks. |
| `spotifyaudio_mb` | `256` | Memory for the last tracks read, in MB (about 50 MB per 5-minute track; `0`: none). |
| `spotifyaudio_wait` | `90` | Seconds to keep trying to open a track's stream. |

::: details How it works
rekordbox only reads a Spotify track's audio while it analyses or plays it. When a window asks for one, the mod opens
it with rekordbox's own Spotify reader and decodes it in memory. Recent tracks stay in memory, so *Analyse again*
doesn't stream them again; everything is gone when rekordbox quits. Spotify's limit of about 30 track downloads a
minute still applies.
<!--@private spotifyaudio-b-->

The analysis window, beat grids, keys and *Genre first* don't need it: they read the track during rekordbox's own
analysis.
:::
