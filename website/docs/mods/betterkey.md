# betterkey

Detects musical keys with a neural network trained for it, which gets keys right more often than rekordbox:
**71.4 %** of the GiantSteps key dataset, against rekordbox's **56.8 %**.

<ModInfo name="betterkey" group="Analysis" />

<figure class="shot"><img src="/img/multisort.webp" alt="The track list sorted by Genre, CNN Key and Artist, with the CNN Key column showing keys and percentages"><figcaption>The CNN Key column (right), here also one of three sorted columns.</figcaption></figure>

## How to use

Analyse tracks as usual: they get the network's key, and rekordbox's own key detection doesn't run. The **CNN Key**
column shows the network's key and how sure it is, e.g. `8A 93%`. Tracks analysed before keep their key until
they're analysed again (*Re-analyze* in the [analysis window](./analyzer) or the track menu).

To keep rekordbox's keys and only compare, set `betterkey_mode=compare`: then both run, and where CNN Key and Key
differ you can listen.

## Settings

| Option | Default | What it does |
|---|---|---|
| `betterkey` | `1` | `0` turns the mod off (restart). |
| `betterkey_mode` | `replace` | `replace`: use the network's key; `compare`: keep rekordbox's key. |
| `betterkey_min_conf` | `0` | Replace only when the network is at least this sure (0..1). |
| `betterkey_wait` | `120` | Seconds to wait for the network before using rekordbox's key. |
| `betterkey_title` | `CNN Key` | Header name of the column. |

The model is [OpenKeyScan](https://github.com/rekordcloud/openkeyscan-analyzer) 3 (MIT). See
[Licence and credits](/internals/licence).

::: details How it works
During rekordbox's analysis, betterkey takes the track's audio (Spotify tracks too), off the analysis thread, and
runs OpenKeyScan 3 on it: the key network design of Korzeniowski & Widmer (ISMIR 2018) on a constant-Q spectrogram,
computed as OpenKeyScan's own analyzer does (its results match to a millionth). That takes about 0.3 s a track on
an Apple Silicon Mac, next to rekordbox's own beat analysis. When rekordbox's key stage asks for the key, betterkey
answers with the network's; rekordbox's own detection only runs if the network has no answer, or in `compare` mode.
In unconditional `replace` mode (`betterkey_min_conf=0`), rekordbox's unused key resampler pass is skipped too
(saving ~80–150 ms per track). Results are kept in `rekordbox-betterkey.csv` next to the log.
:::
