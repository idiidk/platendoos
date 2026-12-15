# spotifydl

Writes to the log where a Spotify track's load time went, so you can tell whether a slow load was Spotify or your
computer. Changes nothing.

<ModInfo name="spotifydl" group="Spotify" />

It logs any Spotify request that takes over a second or fails, and per track download the time to the first byte,
the total time and the size. See [Loading a track](/guides/loading-a-track).

## Settings

| Option | Default | What it does |
|---|---|---|
| `spotifydl` | `1` | `0` turns the mod off (restart). |
| `spotifydl_debug` | `0` | `1` also logs every audio piece. |

::: details How it works
Spotify's library first resolves the track (some requests hang for a 10-second timeout), then downloads it in 512 KB
pieces over one connection: about 10 MB/s when Spotify's servers are quick, 0.3 to 1.5 s a piece when they aren't.
Logged addresses never include the query part, which carries access tokens.
:::
