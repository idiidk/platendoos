# spotifylog

Stops rekordbox from rewriting its Spotify log file several times a second while it syncs.

<ModInfo name="spotifylog" group="Spotify" />

::: details How it works
rekordbox caps `Spotify.log` at 1 MB by reading and rewriting the whole file after every batch of lines: up to about
2 MB of disk writes a second during a library sync. With the mod it is trimmed at most every 10 minutes. Turn it off
with `spotifylog=0` (restart).
:::
