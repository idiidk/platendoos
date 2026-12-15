# fontcache <span class="pd-tag">mac</span>

Makes drawing text a lot cheaper, so scrolling the track list feels lighter.

<ModInfo name="fontcache" platform="mac" group="Browsing and playing" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `fontcache` | `1` | `0` turns the mod off (restart). |

::: details How it works
rekordbox builds a fresh font for every run of text it draws, and macOS creates a Core Text font for each: about 17 %
of the main thread while lists repaint. Those fonts never change, so fontcache hands out one shared font per typeface
and size. Windows doesn't have this slow call.
:::
