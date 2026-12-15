# relayout

Menus, drop-downs and Preferences open sooner, resizing the window is about twice as smooth, and options that refresh
the whole window answer in 80 ms instead of 200. rekordbox stops laying out and redrawing what didn't change or what
you can't see.

<ModInfo name="relayout" group="Browsing and playing" />

::: warning Windows
Off by default until tested on a PC: switch it on with `relayout=1`. On Windows only the hidden-panels part applies.
:::

## Settings

| Option | Default | What it does |
|---|---|---|
| `relayout` | `1` (Windows: `0`) | `0` turns the mod off, `1` on (restart). |
| `relayout_hidden` | `1` | `0`: lay out and refresh hidden panels every time, as rekordbox does. Applies at once. |

::: details How it works
Three things rekordbox did over and over on its main thread, where every click waits its turn:
- **Whole-window layout whenever any window opened.** A pop-up menu, a drop-down, a tooltip or Preferences cost 15 to
  45 ms before it showed. Now only the main window moving to another screen lays it out (macOS).
- **Redrawing button images that hadn't changed.** Every layout pass made each hot cue pad and similar button render
  its eight images again: more than half the work while resizing. A button now keeps its images when nothing they
  are made from changed (macOS).
- **Laying out panels nobody sees.** About 400 of the window's 16,700 parts are on screen, yet the sampler slots, user
  pads, lighting panel and the editors of hidden decks were laid out and restyled every time. They now wait until
  they're about to be shown.

Screenshots with and without the mod are identical. `relayout_log` and `relayout_check` are for fault-finding.
:::
