# tidymenu

A calmer right-click menu on tracks: rekordbox's greyed-out items are gone, and the mods' windows are in one
**platendoos** submenu.

<ModInfo name="tidymenu" group="Browsing and playing" />

<figure class="shot mid"><img src="/img/trackmenu.webp" alt="The track menu on five Spotify tracks: no greyed-out items, Re-analyze 5 tracks, and the platendoos submenu open with the mods' windows"><figcaption>The track menu on five selected tracks, with the platendoos submenu open.</figcaption></figure>

- **Greyed-out items are left out** (ten of twenty-two on a Spotify track). An item comes back as soon as rekordbox
  enables it.
- **The platendoos submenu** has the mods' windows:
<!--@public tidymenu-items-->
  *Analysis window*, *Auto cues window*, *Stems window* and *Genres window*.
<!--@/public-->
  A window opened from it works on the selected tracks only.
- **Re-analyze track** analyses the selected tracks again right away, without rekordbox's Analysis Setting dialog.

## Settings

| Option | Default | What it does |
|---|---|---|
| `tidymenu` | `1` | `0` turns the mod off (restart). |
| `tidymenu_hide` | `1` | `0`: keep rekordbox's greyed-out items. |
| `tidymenu_group` | `1` | `0`: the mods' items stay in the menu itself, under their long names. |
