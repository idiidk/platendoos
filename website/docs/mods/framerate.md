# framerate

Full frame rate while a deck plays or you're using the computer, 30 fps the rest of the time. rekordbox stays cooler
and easier on the battery, and clicks feel snappy even with empty decks.

<ModInfo name="framerate" group="Quieter in the background" />

::: warning Scratching a paused deck with a controller?
The computer doesn't count a jog wheel on a paused deck as you using it. If you scratch that way, set `framerate=0`.
:::

## Settings

| Option | Default | What it does |
|---|---|---|
| `framerate` | `1` | `0` turns the mod off (restart). |
| `framerate_idle_after` | `3` | Seconds without mouse or keyboard before the window drops to 30 fps. |
| `framerate_empty` | `1` | `0` keeps rekordbox's 30 fps while the decks are empty, also while you use the mouse. |

::: details How it works
rekordbox runs its window at the display's full rate (up to 120 fps) as soon as any deck holds a track, even a paused
one, and draws every frame whether anything changed or not. With empty decks it does the opposite: 30 fps always, so a
click shows up to 33 ms late. framerate goes by what's happening instead: full rate while a deck plays or the mouse or
keyboard was used in the last few seconds, 30 fps otherwise.
:::
