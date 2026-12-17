# betterstems

Cleaner stems: separates with **HTDemucs v4** on the GPU instead of rekordbox's own engine (about 9 dB SDR against
Spleeter's 5.8), at about 1 s per 12 s of audio.

<ModInfo name="betterstems" group="Browsing and playing" needs="[stemcache] (it is stemcache's engine)" />

Nothing to do: with the mod on, every track's stems come from HTDemucs. Stems need rekordbox's STEMS feature
(*Preferences > Extensions > STEMS*).

On Windows it runs on the GPU (DirectML). On a PC without a GPU that's fast enough, rekordbox's own engine separates,
as without the mod.

## Settings

| Option | Default | What it does |
|---|---|---|
| `betterstems` | `1` | `0` turns the mod off: rekordbox's own engine separates (restart). |
| `betterstems_grid_first` | `1` | `0`: stems of a track being analysed start at once instead of after its beat grid. |
| `betterstems_live_rest` | `0` | While a deck plays, rest this many times each segment's time (`1` = stems take twice as long, the GPU is free half the time). |
| `betterstems_warmup` | `1` | `0`: no warm-up run of the model at launch (macOS). |
| `betterstems_slow` | `0` | Windows: `1` uses HTDemucs even on the processor or a slow GPU. |
| `gpu` | `1` | Windows: `0` keeps the models off the GPU; stems then come from rekordbox's engine (restart). |

::: details How it works
- [stemcache](./stemcache) hands each chunk to HTDemucs instead of rekordbox's engine (Spleeter, or Demucs v3 as its
  quality option) and stores the result apart from rekordbox's own stems, so switching betterstems never mixes them.
- macOS: Core ML, with the model built into the app (103 MB). Windows: the ONNX model through rekordbox's own ONNX
  Runtime.
- Multi-segment separation runs a double-buffered pipeline with pooled segment buffers: the CPU computes the next
  segment's STFT and the previous segment's inverse STFT + overlap-add while the GPU runs HTDemucs on the current
  segment.
- While a track is in beat detection its stems wait a few seconds, so the beat grid isn't later because of them.
- The model loads once per launch, one model at a time, in the background. The model is MIT-licensed (Meta).
:::
