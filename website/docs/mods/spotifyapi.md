# spotifyapi

Loads several Spotify track lists at once instead of one after the other, so a big playlist shows up roughly twice
as fast.

<ModInfo name="spotifyapi" group="Spotify" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `spotifyapi` | `1` | `0` turns the mod off (restart). |
| `spotifyapi_slots` | `3` | Spotify lists loaded at once (from the next launch). |

::: details How it works
rekordbox's Spotify service holds one lock around each request, including the wait for Spotify's answer, so the
library sync, every playlist and every lookup queue behind each other. The mod gives track-list and lookup requests
several slots instead of the single lock, and gives the background pool shared by the streaming services 6 threads
instead of 3.
:::
