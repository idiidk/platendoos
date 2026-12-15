# keycolumn

A **Key @ Master** column: each track's key as it would sound at the master deck's tempo, e.g. `8A +1.2`. It updates
live as the tempo moves.

<ModInfo name="keycolumn" group="Browsing and playing" />

## How to use

Add the column like any other: right-click the column headers in the track list. It shows the key with key lock off
and how far it moved; with no master deck playing it's empty. Sorting by it re-sorts live as the master's tempo
moves, also within other sorted columns with [multisort](./multisort).

## Settings

| Option | Default | What it does |
|---|---|---|
| `keycolumn` | `1` | `0` turns the mod off (restart). |
| `keycol_title` | `Key @ Master` | The column's header name. |

::: details How it works
The column transposes each track's key by the pitch change it would get at the master deck's current BPM. On Windows
the column's place, width and visibility are kept in the config as `column<id>=` lines, because rekordbox's saved
layout doesn't know the column.
:::
