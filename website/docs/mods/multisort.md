# multisort

Sort the track list by several columns at once: BPM, then key within each BPM.

<ModInfo name="multisort" group="Browsing and playing" />

<figure class="shot"><img src="/img/multisort.webp" alt="The track list sorted by Genre (1, descending), CNN Key (2, ascending) and Artist (3, ascending), the three headers in blue"><figcaption>Sorted by Genre, then CNN Key, then Artist: the sorted headers are blue, numbered and with their arrows.</figcaption></figure>

## How to use

1. **Click a column header** to cycle it through ascending, descending and off.
2. Click more headers: they sort together, in the order you turned them on. Each sorted header shows its place and
   direction ("BPM 1", "Key ▼2").
3. Click a column again until it's off; the others keep sorting.

A list sorted by track order (#) starts over at the column you click. Ties fall back on rekordbox's own order
(artist, album, ID).

## Settings

| Option | Default | What it does |
|---|---|---|
| `multisort` | `1` | `0` gives rekordbox's one-column sort back (restart). |
