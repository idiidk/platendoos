# artcache

<!--@public artcache-intro-->
Remembers far more cover art, so scrolling and loading decks don't download the same images over and over.

<ModInfo name="artcache" group="Spotify" />
<!--@/public-->

## Settings

| Option | Default | What it does |
|---|---|---|
| `artcache` | `1` | `0` turns the mod off (restart). |
| `artcache_mb` | `256` | Cover art kept in memory, in MB. |

::: details How it works
rekordbox keeps only about 26 MB of artwork (roughly 160 covers), drops the oldest when full and downloads anything
it dropped again, one image at a time; a deck even fetches its cover on the main thread. The mod keeps up to
`artcache_mb` of artwork in memory.
<!--@public artcache-b-->
Spotify covers are kept in memory only, for as long as rekordbox runs.
<!--@/public-->
:::
