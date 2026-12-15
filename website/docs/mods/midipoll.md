# midipoll <span class="pd-tag">mac</span>

Checks for newly plugged-in MIDI controllers every 2 seconds instead of every 0.3 seconds. A controller you plug in is
still found within about 2 s.

<ModInfo name="midipoll" platform="mac" group="Quieter in the background" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `midipoll` | `1` | `0` turns the mod off (restart). |

::: details How it works
rekordbox lists all of macOS's MIDI devices on its main thread every 300 ms. midipoll does that every 2 s, and every
300 ms again for a few seconds after the number of MIDI devices changes. Windows doesn't have this slow call.
:::
