# quickframe <span class="pd-tag">mac</span>

Clicks show on screen sooner: about 32 ms from click to screen instead of 42 to 47, and 8 to 12 ms while no deck plays.
Waveforms scroll as smoothly as before.

<ModInfo name="quickframe" platform="mac" group="Browsing and playing" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `quickframe` | `1` | `0` turns the mod off (restart). |
| `quickframe_drawables` | `2` | Frames queued for the display: `2`, or rekordbox's own `3`. |
| `quickframe_playing` | `0` | `1`: show frames as soon as drawn while a deck plays too. Quicker clicks, but a late frame shows as a hitch in the waveform. |
| `quickframe_stopped` | `1` | `0`: keep the display's rhythm while no deck plays too. |
| `quickframe_nowait` | `1` | `0`: keep the per-frame `[MTLCommandBuffer waitUntilScheduled]` driver stall (Apple Silicon). |

::: details How it works
rekordbox's whole window is one picture, shown through a Metal layer that queues three frames, so every frame waits
behind two others. quickframe queues two, which is just as smooth (measured on a 120 Hz MacBook Pro). While no deck
plays, nothing scrolls, so each frame goes to the screen as soon as it's drawn. macOS's window server still puts the
window on screen, so nothing tears. On Apple Silicon, it also skips `MetalContext::renderMetalContext`'s synchronous
`[MTLCommandBuffer waitUntilScheduled]` stall after every commit and releases a leaked `+1` retained
`MTLTextureDescriptor` allocated on MSAA texture resize. [framerate](./framerate) decides how often a frame is drawn;
quickframe, how soon it shows.
:::
