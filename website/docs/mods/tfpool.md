# tfpool

Keeps rekordbox's beat-detection network loaded between tracks instead of reloading it for each one, and warms it up
at launch so the first track of the night isn't slower.

<ModInfo name="tfpool" group="Analysis" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `tfpool` | `1` | `0` turns the mod off (restart). |
| `tfpool_warmup` | `1` | `0` skips the warm-up at launch. |

::: details How it works
For every track rekordbox loads its beat-detection network from disk (0.3–0.5 s, about 15 % of beat detection), runs
it once and deletes it. tfpool keeps a pool of loaded networks; each is still used by one analysis at a time and
gives the same beat grids. On Windows the warm-up starts from the second launch, after the first analysis has noted
which models rekordbox uses.
:::
