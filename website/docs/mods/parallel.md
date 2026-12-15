# parallel

Spreads the heaviest part of analysing a track over three cores instead of one. The results are exactly the same.

<ModInfo name="parallel" group="Analysis" />

::: details How it works
rekordbox feeds each block of audio, one after the other on one thread, to the beat detector (about 55 % of the
pass) and the waveform builder (about 35 %). The mod gives each its own worker, while the analysis thread goes on
decoding the next block. Turn it off with `parallel=0` (restart).
:::
