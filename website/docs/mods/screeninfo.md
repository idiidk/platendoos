# screeninfo <span class="pd-tag">mac</span>

Stops rekordbox from asking macOS about your screen on every single redraw.

<ModInfo name="screeninfo" platform="mac" group="Quieter in the background" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `screeninfo` | `1` | `0` turns the mod off (restart). |

::: details How it works
On every display refresh rekordbox asks macOS for the window's screen description, just to read the screen's number,
and macOS builds a new one each time: about 1 % of the main thread while idle. screeninfo keeps one per screen and
rebuilds it when the displays change. Windows doesn't have this slow call.
:::
