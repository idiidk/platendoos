# bpmdelta

A sortable **BPM Δ** column: each track's percentage tempo distance from the master deck, e.g. `+2.4%`, `-1.8%` or
`+1.2% 2×`. It updates live as the tempo moves.

<ModInfo name="bpmdelta" group="Browsing and playing" />

## How to use

Add the column like any other: right-click the column headers in the track list. Sorting by it puts the closest-tempo
tracks at the top of any playlist or Spotify search (ordered by smallest absolute `%` change) and re-sorts live as
the master deck's tempo moves, also within other sorted columns with [multisort](./multisort). With no master deck
playing the column is empty; tracks without a BPM sort to the bottom.

## Settings

| Option | Default | What it does |
|---|---|---|
| `bpmdelta` | `1` | `0` turns the mod off (restart). |
| `bpmdelta_title` | `BPM Δ` | The column's header name. |
| `bpmdelta_halftime` | `1` | `0`: match direct BPM only instead of also considering half and double tempo (`½×` / `2×`). |

::: details How it works
For each row, the column reads the track's BPM (falling back to [bettergrid](./bettergrid)'s saved Beat This! BPM when
rekordbox has none) and computes `(master - track) / track × 100 %`. With `bpmdelta_halftime=1`, it also checks half
(`½×`) and double (`2×`) tempo and shows whichever is closest. On Windows the column's place, width and visibility are
kept in the config as `column<id>=` lines, because rekordbox's saved layout doesn't know the column.
:::
