# spotifymeta

Fills in blank **BPM**, **Key** and **Genre** cells on Spotify Search and un-imported Spotify playlists whenever
platendoos already knows the track.

<ModInfo name="spotifymeta" group="Spotify" needs="[bettergrid], [betterkey] and [genres] for tracks not yet in your collection" />

## How to use

Nothing to do: open Spotify Search or any un-imported Spotify playlist and tracks platendoos has already analysed or
seen in your collection show their BPM, Key and Genre right away. Only blank cells are filled — anything rekordbox
already shows is left untouched, and nothing is written to your collection.

## Settings

| Option | Default | What it does |
|---|---|---|
| `spotifymeta` | `1` | `0` turns the mod off (restart). |
| `spotifymeta_bpm` | `1` | `0`: leave blank BPM cells empty. |
| `spotifymeta_key` | `1` | `0`: leave blank Key cells empty. |
| `spotifymeta_genre` | `1` | `0`: leave blank Genre cells empty. |

::: details How it works
When rekordbox's track list paints an empty BPM, Key or Genre cell for a `spotify:` track, spotifymeta checks your
collection database first and then falls back to platendoos's own saved notes from [bettergrid](./bettergrid),
[betterkey](./betterkey) (formatted in Camelot) and [genres](./genres). Lookups are cached briefly in memory on the
main thread so scrolling stays smooth without hitting the database per frame.
:::
