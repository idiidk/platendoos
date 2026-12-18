# Spotify

In plain rekordbox, Spotify tracks are second-class: analysed only on a deck, no stems, and a client that gets slow
or stuck. platendoos fixes most of that.

## What changes

| Plain rekordbox | With platendoos | Mod |
|---|---|---|
| No stems for Spotify tracks | Stems on the deck, separated in memory | [stemcache](/mods/stemcache) |
| Analysed only on a deck | Whole playlists analysed ahead, six at once | [analyzer](/mods/analyzer) |
| Deck empty until the analysis is done | Waveforms and grid as soon as they exist, no blocking import pop-up | [quickdeck](/mods/quickdeck) |
| Track lists load one by one | Several at once, big playlists about twice as fast | [spotifyapi](/mods/spotifyapi) |
| Slow per-chunk Ogg rescans and polling sleeps | Cached Ogg headers and trimmed polling delays | [spotifydl](/mods/spotifydl) |
| Playlists reload in a loop; downloads lock up | Fixed | [spotifyfix](/mods/spotifyfix) |
| (7.2.19 Windows) stuck "loading the library" | Fixed | [spotifystart](/mods/spotifystart) |
| Covers downloaded over and over | Kept in memory | [artcache](/mods/artcache) |
| Only rekordbox can read a Spotify track | Auto cues and genres read it too, into memory | [spotifyaudio](/mods/spotifyaudio) |
| No genre in Spotify playlists | Genres detected and shown | [genres](/mods/genres) |
| Blank BPM, Key and Genre on Search / un-imported lists | Filled in from tracks platendoos already knows | [spotifymeta](/mods/spotifymeta) |
| No cues until you set them | Hot cues and memory cues from the arrangement | [autocue](/mods/autocue) |
| Hard to spot tempo-compatible tracks in Search | Sortable **BPM Δ** column updates live against the master deck | [bpmdelta](/mods/bpmdelta) |

Spotify audio is only streamed, never written to disk. What's kept is what rekordbox keeps too: the analysis and your
cues.

## Preparing a set

1. **Analyse** the playlist: right-click it, *Open analysis window*, **Analyze**. Turn on *Genre first* for genres
   and the right tempo (140, not 70).
2. Optionally **auto cues**: *Open auto cues window*, **Analyse**, check, **Write cues**.

On a deck the track then shows its waveforms, grid and cues at once; stems are separated as it loads. Stems need
rekordbox's STEMS feature (*Preferences > Extensions > STEMS*).

## Spotify's limits

- **About 30 downloads a minute.** Past that, platendoos waits out "streaming limit reached" (up to a minute) and
  retries a failed track at the end.
- **Three Spotify tracks on the decks** at most, as in plain rekordbox.
- Spotify must be connected in rekordbox to list, load and play tracks.
