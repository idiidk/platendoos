# analyzer

Analyses a whole playlist ahead of time, Spotify playlists too, six tracks at once, in a window that shows progress
per track. rekordbox's own analysis refuses Spotify tracks and does one track at a time.

<!--@public analyzer-info-->
<ModInfo name="analyzer" group="Analysis" needs="[genres] adds the Genre column and Genre first; [betterkey] the CNN Key column" />
<!--@/public-->

<figure class="shot"><img src="/img/analysis.webp" alt="The Playlist Analysis window: Analysing 13 of 50, a progress bar, the tracks with status, Genre, BPM, Key, CNN Key and Time"><figcaption>Analysing a 50-track Spotify playlist: three tracks at a time here, with Genre first on.</figcaption></figure>

## How to use

1. Right-click a playlist and choose **Open analysis window**.
2. Click **Analyze** for the tracks that aren't analysed yet, or **Re-analyze** to do them all again.
3. Watch the header for progress and time left. **Pause**, **Stop** and **Retry failed** do what they say; the
   filters (**To do**, **Done**, **Problems**) narrow the list.

Checkboxes:
- **Fast mode** skips phrase, vocal and similarity analysis; rekordbox adds them when you load the track to play.
<!--@private analyzer-c-->
- **Genre first** (with [genres](./genres)) fills empty Genre fields, and the genre picks the beat grid's tempo.

For a few tracks, select them and right-click: **Re-analyze track** analyses them right away, and *Analysis window*
in the *platendoos* submenu opens the window on just those.

Opening another list pauses the run until you come back. After a restart the last playlist opens again.

::: tip Before a set
<!--@public analyzer-tip-->
Analyse your Spotify playlists beforehand: every track then shows its waveforms, grid and key the moment it's on a
deck.
<!--@/public-->
:::

## Spotify and live use

- Spotify tracks not yet in the collection are imported first. At most 3 load at once, 4 s apart, and when Spotify's
  streaming limit (about 30 a minute) is hit, refused tracks wait and are queued again.
<!--@public analyzer-b-->
- Spotify tracks are analysed in memory: nothing of their audio is written to disk.
<!--@/public-->
- Loads made for analysis don't mark a track as played.
- Loading a new track on a deck doesn't stop the analyses that are running, rekordbox's own included
  (`analyze_keep_running=0`: rekordbox stops them first, and its window can freeze for seconds). macOS only.
- While a deck is playing, a run takes one track at a time so the audio keeps its cores (`analyze_live=0`: wait
  until the decks stop).
<!--@public analyzer-free-->
- A run stops when the disk has less than 5 GB free.
<!--@/public-->
- [Cloud Analysis](./bettergrid#cloud-analysis) in rekordbox's preferences makes some tracks skip Beat This!. Turn it
  off for Beat This! grids on every track.

## Settings

| Option | Default | What it does |
|---|---|---|
| `analyzer` | `1` | `0` turns the mod off (restart). |
| `analyze_parallel` | `6` | Tracks analysed at once. |
| `analyze_live` | `1` | Tracks at once while a deck plays (`0`: wait for the decks to stop). |
| `analyze_keep_running` | `1` | A deck load leaves the running analyses alone (macOS). |
| `analyze_fast` | `0` | `1`: *Fast mode*. |
<!--@private analyzer-opt-b-->
| `genres_on_analyse` | `0` | `1`: *Genre first*. |
| `analyze_streams` | `3` | Spotify tracks loaded at once. |
| `analyze_gap` | `4` | Seconds between two Spotify loads. |
| `analyze_timeout` | `90` (macOS), `180` (Windows) | Seconds before a stuck track is given up. |
<!--@public analyzer-opt-free-->
| `analyze_min_free_gb` | `5` | Stop a run below this much free disk space (GB). |
<!--@/public-->
| `analyze_window` | `1` | Open the window when a run starts. |
| `analyze_reopen` | `1` | Reopen the last playlist after a restart. |

The rest (`analyze_direct`, `analyze_decks`, `analyze_import`, the other timeouts) is listed in
[Every option](/guides/settings).

::: details How it works
By default tracks are analysed without a deck ("direct mode"); with `analyze_direct=0` it loads them onto spare decks
(`analyze_decks`, 3 and 4) instead, leaving a deck you use alone. The [timing](./timing) mod logs how long each stage
took.
:::
