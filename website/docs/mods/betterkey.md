# betterkey

Detects musical keys with a neural network trained for it, which gets keys right more often than rekordbox:
**67.5 %** of the GiantSteps key dataset, against rekordbox's **56.8 %**.

<ModInfo name="betterkey" group="Analysis" />

<figure class="shot"><img src="/img/multisort.webp" alt="The track list sorted by Genre, CNN Key and Artist, with the CNN Key column showing keys and percentages"><figcaption>The CNN Key column (right), here also one of three sorted columns.</figcaption></figure>

## How to use

By default it only compares: your keys stay as they are, and the **CNN Key** column shows the network's key and how
sure it is, e.g. `8A 93%`.

- Where CNN Key and Key differ, listen. A high percentage means the network is sure.
- To use the network's keys in rekordbox, set `betterkey_mode=replace` (maybe with `betterkey_min_conf=0.5`), then
  re-analyse the tracks (*Re-analyze* in the [analysis window](./analyzer) or the track menu).

## Settings

| Option | Default | What it does |
|---|---|---|
| `betterkey` | `1` | `0` turns the mod off (restart). |
| `betterkey_mode` | `compare` | `compare`: keep rekordbox's key; `replace`: use the network's key. |
| `betterkey_min_conf` | `0` | Replace only when the network is at least this sure (0..1). |
| `betterkey_wait` | `120` | Seconds to wait for the network before keeping rekordbox's key. |
| `betterkey_title` | `CNN Key` | Header name of the column. |

The model (madmom's key CNN) is **CC BY-NC-SA 4.0**: non-commercial use. See [Licence and credits](/internals/licence).

::: details How it works
During rekordbox's analysis, betterkey decodes the track again at full quality with rekordbox's own reader (so
Spotify tracks work too), off the analysis thread, and runs the key CNN of Korzeniowski & Widmer (ISMIR 2018). When
rekordbox's key stage asks for the key, it answers with rekordbox's or the network's, per `betterkey_mode`. Results
are kept in `rekordbox-betterkey.csv` next to the log. On Windows the network runs on the processor.
:::
