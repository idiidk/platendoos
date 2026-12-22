# fastviterbi <span class="pd-tag">mac</span>

Optimizes rekordbox's madmom HMM Viterbi beat/downbeat decoder (`HiddenMarkovModel::viterbi`) and fixes a 32-bit
backpointer index overflow on multi-hour mixes.

<ModInfo name="fastviterbi" platform="mac" group="Analysis" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `fastviterbi` | `1` | `0` turns the mod off (restart). |
| `fastviterbi_check` | `0` | Debug: compares every decode against rekordbox's original and logs any mismatch. |

::: details How it works
rekordbox's stock `viterbi()` copies every transition array out of `nc::NdArray` and recomputes `log()` on every track,
copies the full Viterbi score vector on every frame instead of swapping two buffers, and computes the backpointer
matrix size (`num_states * num_frames`) in 32-bit integers (which wraps modulo 2³² on very long recordings).
`fastviterbi` caches pre-logged transition tables across tracks, uses pointer-swapping buffers and register
accumulation, and indexes the backpointer matrix in 64-bit `size_t`.
:::
