# spotifydl

Speeds up Spotify track downloads and browsing by removing redundant Ogg header rescans and polling delays, and logs
where each Spotify track's load time goes.

<ModInfo name="spotifydl" group="Spotify" />

It logs any Spotify request that takes over a second or fails, and per track download the time to the first byte,
the total time and the size, so you can tell whether a slow load was Spotify or your computer. See
[Loading a track](/guides/loading-a-track).

## Settings

| Option | Default | What it does |
|---|---|---|
| `spotifydl` | `1` | `0` turns the mod off (restart). |
| `spotifydl_debug` | `0` | `1` also logs every audio piece. |

::: details How it works
- **Ogg header cache (macOS):** rekordbox re-opened and rescanned the growing Ogg stream from byte 0 on each
  downloaded chunk to read its total length and format. spotifydl caches the Ogg header (`ov_pcm_total`, sample rate,
  channel layout) per track so each chunk skips the O(N²) rescan.
- **Shorter polling sleeps (macOS):** trims hardcoded sleeps in rekordbox's Spotify streaming reader and library
  loaders down to 5 ms and removes an unconditional 100 ms delay before Spotify search requests start.
- **Timing log:** Spotify's library first resolves the track (some requests hang for a 10-second timeout), then
  downloads it in 512 KB pieces over one connection: about 10 MB/s when Spotify's servers are quick, 0.3 to 1.5 s a
  piece when they aren't. Logged addresses never include the query part, which carries access tokens.
:::
