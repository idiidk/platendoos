# spotifystart <span class="pd-tag">win</span>

Fixes Spotify hanging on "loading the library" after a restart. Only does anything on **rekordbox 7.2.19 for
Windows**.

<ModInfo name="spotifystart" platform="win" group="Spotify" />

On any other build, 7.2.20 included, it changes nothing and logs "not this rekordbox build, nothing patched". Turn it
off with `spotifystart=0` (restart).

::: details How it works
rekordbox 7.2.19 for Windows runs its Spotify client's jobs on a single thread. A job that restarts the client waits
for Spotify's library to finish starting, but Spotify needs that same thread to finish: both wait for ever. With the
mod, the restart job does nothing while Spotify is still starting, since the start already under way is the one
that's wanted.
:::
