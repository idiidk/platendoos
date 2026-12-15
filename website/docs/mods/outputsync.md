# outputsync

Speakers and headphones in time when rekordbox plays to two devices, e.g. Bluetooth speakers on PC MASTER OUT and your
headphones on a controller.

<ModInfo name="outputsync" group="Browsing and playing" />

Bluetooth sounds a few hundred milliseconds late, so the headphones ran ahead of the speakers. outputsync delays the
faster device to match. Your headphones then lag your hands by the same amount.

## How to use

On the Mac, open rekordbox's **Preferences > Audio**: the section **Speakers and headphones** sits under the audio
device. The same settings are in the [settings window](./badge#the-preferences-window) under **Decks & sound**.

1. Turn on **Line up speakers and headphones**.
2. Turn on the **metronome**: it clicks on every output (every fourth click higher), so you can hear whether they line
   up.
3. Move the **fine-tune slider** until the clicks meet (to the right, the headphones play later).

**Refresh audio devices** (macOS) looks for devices again without restarting rekordbox, for one you plugged in that
doesn't show up or stays silent.

::: tip Bluetooth often reports the wrong delay
If the reported delay is off, set `outputsync_ms` to a number of milliseconds and tune it by ear while both play.
:::

::: warning Windows
Off by default until tested on a PC: switch it on with `outputsync=1`. It works with PC MASTER OUT and a controller
rekordbox knows (not the XDJ-AERO). The settings are only in the settings window, and Windows doesn't count the
Bluetooth delay, so set `outputsync_ms` by ear there.
:::

## Settings

| Option | Default | What it does |
|---|---|---|
| `outputsync` | `1` (Windows: `0`) | `0` turns the mod off, `1` on (restart). |
| `outputsync_lineup` | `1` | Line up speakers and headphones. |
| `outputsync_offset` | `0` | Fine-tune in ms on top (+ = headphones later). |
| `outputsync_ms` | `auto` | `auto`: the delay the devices report; a number: that many ms. |

::: details How it works
The mod delays the faster device by the difference in latency the two devices report (the log says how much). On the
Mac, when rekordbox plays through its own aggregate device, it also turns on macOS's drift compensation, which
rekordbox leaves off; the clocks drift only slowly anyway (about 0.3 ms a minute). On Windows rekordbox combines the
two devices itself and the mod delays the quicker one's channels there. `outputsync_clocks=1` (macOS) logs how far the
clocks drift.
:::
