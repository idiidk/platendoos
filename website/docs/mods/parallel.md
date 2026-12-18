# parallel

Spreads the heaviest part of analysing a track across cores instead of one, and accelerates waveform building on Apple
Silicon. The results are exactly the same.

<ModInfo name="parallel" group="Analysis" />

::: details How it works
- **Parallel audio pass:** rekordbox feeds each block of audio, one after the other on one thread, to the beat
  detector (about 55 % of the pass) and the waveform builder (about 35 %). The mod gives each its own worker queue
  (batched to cut synchronization overhead), while the analysis thread goes on decoding the next block.
- **8-way NEON waveform filters (Apple Silicon):** replaces `WaveCreator::readWaveData`'s 18 sequential scalar
  double-precision biquad filters with fused 8-way NEON passes, cutting filter time roughly 4× with bit-identical
  results.
- **Parallel waveform builders (macOS):** `WaveCreator::createWave` builds its four independent waveform views
  (colour overview, colour zoom, 3-band overview, 3-band zoom) in parallel across cores instead of one after another.

Turn it off with `parallel=0` (restart).
:::
