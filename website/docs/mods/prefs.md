# prefs

rekordbox's own preferences in the platendoos Preferences window, next to the mods' settings: cards and rows instead
of tabs and long pages, and one search over all of them.

<ModInfo name="prefs" group="Quieter in the background" off="prefs=0" />

<figure class="shot"><img src="/img/prefs.webp" alt="The Preferences window showing rekordbox's View > Display Type page: Language, Tooltips, Browse font size and line space, Key display format and Waveform as rows with a switch, a slider or a choice each"><figcaption>rekordbox's View > Display Type page in the Preferences window.</figcaption></figure>

## How to use

Open rekordbox's **Preferences** as usual (⌘, the menu item or the gear): you get this window, at the category you
last used. rekordbox's categories are under **rekordbox** in the sidebar.

- Radio buttons become **one choice**, checkboxes **switches**; drop-downs and sliders stay.
- rekordbox's **?** help is a small mark next to a setting: hover or click it.
- **Search** (`⌘F` on macOS, `Ctrl+F` on Windows) matches multiple words across rekordbox's settings and the mods'
  at once, and you can change them right in the results. Use the **Changed** filter to see only options that differ
  from their defaults, and navigate categories and results with the keyboard.
- **Plan**, **Keyboard** and **DVS**, and sections with lists or text fields, show an **Open in rekordbox** button
  that opens rekordbox's own dialog on that page.

Changes are saved by rekordbox itself, exactly as in its own dialog. Tool windows close with `⌘W` on macOS and
remember their size and position on Windows (on Windows the window can go behind rekordbox's; the gear brings it
back).

## Settings

| Option | Default | What it does |
|---|---|---|
| `prefs` | `1` | `0` leaves rekordbox's preferences out of the window (restart). |

::: details How it works
While the window is open, the mod keeps rekordbox's own Preferences page in the background, never shown, and reads
from it what there is to set, in rekordbox's language. A change in the window operates rekordbox's own control (a
click, a choice, a slider move), so rekordbox applies and saves it itself. A new rekordbox version's settings show up
by themselves. Without the [badge](./badge), the Preferences command opens rekordbox's own dialog.
:::
