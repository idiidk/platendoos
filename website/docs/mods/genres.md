# genres

Fills the Genre field from what the music sounds like. A style model that knows 400 Discogs styles listens to each
track; it's best with electronic music.

<!--@public genres-info-->
<ModInfo name="genres" group="Spotify" needs="[spotifyaudio] for Spotify tracks; [bettergrid] uses its answer to pick the tempo; [analyzer] has the Genre first switch" />
<!--@/public-->

<figure class="shot"><img src="/img/genres.webp" alt="The Genres window on five selected tracks: each with its Genre now, a suggestion and the model's confidence"><figcaption>The Genres window on five selected tracks, suggesting broad genres with the model's confidence.</figcaption></figure>

## How to use

Right-click a local playlist and choose **Open genres window**, or select tracks and pick *Genres window* in the
track menu's *platendoos* submenu.

1. Click **Detect genres**. Each track gets a suggestion with the model's confidence; the dropdown has the next two
   guesses.
2. Choose **Suggest**: *Specific style* ("Liquid Funk") or *Broad genre* ("Drum & Bass").
3. Tick the suggestions you want. Unsure ones start unticked; ✓ means the Genre field already has it.
4. Click **Apply**. It fills empty Genre fields only, unless **Replace existing** is on. **Undo** puts the old
   genres back.

<!--@public genres-spotify-->
Spotify tracks are streamed into memory by [spotifyaudio](./spotifyaudio), never written to disk. A Spotify track
gets a Genre field once it has been analysed.
<!--@/public-->

### Fill on analysis

Tick **Fill empty genres on analysis** in the genres window, or **Genre first** in the
[analysis window](./analyzer) (same switch). Empty Genre fields are then filled whenever rekordbox analyses a track.
A filled Genre field is never changed. With [bettergrid](./bettergrid), the genre also picks the right tempo
(dubstep at 140, not 70); bettergrid does that even with this switch off.

## Settings

| Option | Default | What it does |
|---|---|---|
| `genres` | `1` | `0` turns the mod off (restart). |
| `genres_detail` | `style` | `style`: "Deep House"; `broad`: "House". |
| `genres_on_analyse` | `0` | `1`: fill empty Genre fields on analysis. |
| `genres_warmup` | `1` | `0`: load the model when first needed, not at launch. |

The style model (Discogs-EffNet, Essentia) is **CC BY-NC-SA 4.0**: non-commercial use only. See
[Licence and credits](/internals/licence).

::: details How it works
- The model runs on Core ML on macOS, and on rekordbox's own ONNX Runtime on Windows (on the GPU through DirectML when
  there is one; `gpu=0` keeps it on the processor).
- Results are kept per track, for next time and for the other mods.
- rekordbox doesn't show a Spotify track's genre in Spotify playlists; the mod puts the ones it wrote into the Genre
  column there.
- With *Fill on analysis*, only guesses the model is sure enough of are written, and with bettergrid the genre written
  is the one the tempo was picked with.
:::
