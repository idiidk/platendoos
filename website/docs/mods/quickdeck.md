# quickdeck

A Spotify track, or any track that isn't analysed yet, shows its waveforms and beat grid on the deck within a few
seconds, instead of only when the whole analysis is done.

<ModInfo name="quickdeck" group="Analysis" needs="[bettergrid] for the early Beat This! grid" />

<figure class="shot"><img src="/img/quickdeck.webp" alt="Deck 1 with a never-analysed Spotify track: waveform, beat grid and 174.00 BPM shown"><figcaption>A never-analysed Spotify track on deck 1, a few seconds after the load: waveforms and grid already there.</figcaption></figure>

There is nothing to do: load a track and watch. See [Loading a track](/guides/loading-a-track).

## Settings

| Option | Default | What it does |
|---|---|---|
| `quickdeck` | `1` | `0` turns the mod off (restart). |
| `quickdeck_stream` | `1` | macOS: `0` shows the overview only when the whole track has been read. |
| `quickdeck_gridonly` | `1` | macOS: `0` rebuilds the waveforms whenever the grid changes, as rekordbox does. |
| `quickdeck_merge` | `0.25` | Windows: seconds the waveforms wait for rekordbox's grid, so one redraw shows both. |

::: details How it works
rekordbox writes the waveforms and tells the deck only at the very end of its analysis. quickdeck reloads the deck
earlier, with the same call:

1. when the beat job starts, so the waveforms appear right after the audio pass;
2. when [bettergrid](./bettergrid)'s Beat This! grid is ready (if Beat This! is sure of it);
3. when the final grid is saved, before phrase and key analysis.

On macOS the overview waveform also grows from the left while the track is still being read, and a new grid redraws
only the grid lines instead of blanking the waveform. Loading an un-imported track onto a deck also runs the database
import inline without rekordbox's blocking "Importing…" pop-up or its artificial 500 ms wait. On Windows rekordbox's
own grid usually comes with the waveforms in one redraw. Debug logging: `quickdeck_log=1`.
:::
