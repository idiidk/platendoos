# stemcache

<!--@public stemcache-intro-->
Stems without the wait: a track you've had on a deck before has its stems at once instead of separating again. You
can separate whole playlists ahead of time, and **Spotify tracks** get stems on the deck.

<ModInfo name="stemcache" group="Browsing and playing" needs="[betterstems] separates with HTDemucs" />
<!--@/public-->
<figure class="shot"><img src="/img/stems.webp" alt="The Stem Separation window separating a 12-track playlist: separated, already separated, separating and waiting tracks, with the Save stems to disk choice below"><figcaption>The stems window: right-click a playlist > <i>Open stems window</i> > <b>Separate stems</b>.</figcaption></figure>

::: warning Needs rekordbox's STEMS
Turn on *Preferences > Extensions > STEMS*.
:::

## How to use

1. Right-click a playlist and choose **Open stems window** (or select tracks and use the track menu).
2. Press **Separate stems**. The tracks are separated one at a time: about 4 s each with rekordbox's engine, 15 s
   with [betterstems](./betterstems), a few seconds if they're already on disk. **Stop** stops it.
3. Load a track: its stems are there at once.

<!--@public stemcache-window-->
Statuses: *Already separated*, *Separated*, *Separating 2/32* (chunks), *Waiting*, and *On a deck* for Spotify
tracks, which get their stems on a deck, not ahead of time.
<!--@/public-->

<!--@public stemcache-spotify-->
**Spotify tracks** get stems on a deck from the first load, separated as the audio streams in. Nothing is written to
disk: the last ones stay in memory, so loading one again in the same session is instant.
<!--@/public-->

## Which stems are kept

**Save stems to disk** at the bottom of the stems window (`stemcache_keep`):

| Choice | What is saved |
|---|---|
| **Everything** (`all`, default) | Every track that gets stems, from a deck or from **Separate stems**. |
| **Only what I separate in this window** (`chosen`) | Only tracks you separate with **Separate stems**. Other tracks still get stems, kept in memory until rekordbox quits. |
| **Nothing** (`none`) | Nothing new. Stems already on disk are still used. |

For example: put your 300 favourite tracks in a playlist, pick **Only what I separate in this window** and press
**Separate stems** once. A 5-minute track takes about 35 MB; raise `stemcache_max_gb` if you keep many.

## Stems on demand

rekordbox separates every track the moment it loads, whether you use stems or not. With **Decks: separate only when
a stem control is used** in the stems window (`stemcache_ondemand=1`), a track plays unseparated until you mute a
stem, turn a PART ISOLATOR knob or take the FX off a stem. Separation then starts where you are; with betterstems the
stem drops out about 0.3 s after the press. Stems already stored are there at once, as always.

## Settings

| Option | Default | What it does |
|---|---|---|
| `stemcache` | `1` | `0` turns the mod off (restart). |
<!--@public stemcache-opt-spotify-->
| `stemcache_spotify` | `1` | `0`: no stems for Spotify tracks. |
| `stemcache_memory_mb` | `384` | Memory for recent Spotify tracks' stems (`0` = none). |
<!--@/public-->
| `stemcache_keep` | `all` | Which stems are saved: `all`, `chosen` or `none` (see above). |
| `stemcache_ondemand` | `0` | `1`: separate only once a stem control is used. |
| `stemcache_quick` | `1` | `0`: no quick few seconds at the playhead when you use a stem control where there are no stems yet (macOS). |
| `stemcache_lazy_model` | `1` | With betterstems, load rekordbox's own stem model (up to 680 MB) only when needed (restart). |
| `stemcache_quality` | `256` | AAC kbps per stem: `256`, `192`, `128`, or `lossless` (~125 MB per track). |
| `stemcache_max_gb` | `10` | Disk space for stems; the ones used longest ago go first (`0` = no limit). |
| `stemcache_min_free_gb` | `5` | Save nothing new below this much free disk space. |
| `stemcache_dir` | *(default folder)* | Where stems are kept, e.g. an external drive. See [Caches and external drives](/guides/caches). |

::: details How it works
- rekordbox separates a track in chunks of about 11 seconds and throws them away soon after the track leaves the
  decks. stemcache stores every chunk (as AAC; Windows stores 256 as 192) and finds it again by the audio itself, so a
  track never gets another track's stems.
- The chunk under the playhead always goes first, after every jump too, with the next 30 seconds. On macOS with
  betterstems, a stem control used where there are no stems yet separates the seven seconds around the playhead on
  their own first (`stemcache_quick`).
- On macOS, HTDemucs gets about a second of extra audio on each side of a chunk, so the joins are as clean as the
  rest.
- With `stemcache_dir` on an external drive, new chunks wait on the internal disk (`stemcache_staging`,
  `stemcache_staging_gb`) and are moved over in the background, never while a deck or an analysis reads from that
  drive.
:::
