# outputsync

Lines up speakers and headphones when rekordbox plays to two devices, e.g. PC MASTER OUT to Bluetooth speakers with
the headphones on a controller.

<ModInfo name="outputsync" group="Browsing and playing" />

On Windows it is off by default until it has been tried there: `outputsync=1` switches it on (see [Windows](#windows)).

## Why

Bluetooth sounds a few hundred milliseconds late, so with the master on Bluetooth speakers and the headphone cue on a
controller, the headphones ran ahead of the speakers. macOS doesn't line the devices up by itself.

## What it does

It delays the faster device by the difference the devices report (the log says how much), so speakers and headphones
line up. The headphones then lag your hands by the same amount.

The two devices' clocks drift apart only slowly (measured: Bluetooth speakers against an FLX4, 0.3 ms a minute). When
rekordbox plays through its own aggregate device, the mod also turns on macOS's drift compensation there, which
rekordbox leaves off.

## Using it

On the Mac, rekordbox's **Preferences > Audio** has a section **Speakers and headphones** (marked *platendoos ·
outputsync*), right under the audio device:

- **Line up speakers and headphones**: the switch (`outputsync_lineup`).
- A **fine-tune slider** under it, in ms on top of the reported difference (to the right the headphones play later;
  `outputsync_offset`).
- A **metronome** switch: clicks on every output, so you can hear whether they line up and tune by ear. Every fourth
  click is higher, so you can tell which click of the speakers belongs to which of the headphones.
- A line that says what is lined up now. While rekordbox plays to one device there is nothing to line up: the
  slider and the metronome are greyed out, and the line says so.

The switch and the fine-tune are also in the [settings window](./badge#the-settings-window), under **Decks &
sound**. There the delay changes while you drag the slider (the metronome follows), and a *Now:* line says what
is lined up and by how much. A device that connects (a Bluetooth speaker) shows up in the Audio page's list by
itself.
- **Refresh audio devices** (macOS; also in the settings window): rekordbox looks for audio devices again and opens the
  device you have selected anew. For a device you plugged in or changed that doesn't show up or stays silent,
  without restarting rekordbox. The sound stops for a moment. Your choice of device stays as it is.

Bluetooth is often later than it reports. Then set `outputsync_ms=` a number of milliseconds and tune it by ear while
both play; it's picked up within seconds.

## Options

| Option | Default | What it does |
|---|---|---|
| `outputsync` | `1` (Windows: `0`) | `0` switches the mod off, `1` on (restart). |
| `outputsync_lineup` | `1` | The switch in Preferences > Audio ("Line up speakers and headphones"). |
| `outputsync_offset` | `0` | Fine-tune in ms on top (+ = headphones later): the slider under that switch. |
| `outputsync_ms` | `auto` | `auto`: as the devices report; a number: delay the faster devices by that many ms (re-read live). |
| `outputsync_clocks` | `0` | macOS: `1` logs every 30 s how fast each device's clock really runs and how far they drift apart. |

## Windows

With PC MASTER OUT and a controller rekordbox knows (the DDJ-FLX4, DDJ-400 and the other units of its list, except
the XDJ-AERO), rekordbox for Windows plays to two devices at once: the controller (for the headphones) and the PC's
speakers (Windows Audio, for the master). It combines them itself, and each device takes its share of every block
in a callback of its own. The mod delays the quicker device's channels there, and puts the metronome's clicks in.

What is different from the Mac:

- The settings (the switch, Fine-tune, Delay to use, the metronome) are in the [settings window](./badge#the-settings-window),
  on rekordbox's Audio page there. rekordbox's own Preferences dialog has no extra section on Windows.
- *auto* uses the latencies the two devices report (Windows' stream latency plus the buffer, or the ASIO driver's).
  Windows doesn't count the Bluetooth radio's delay in that, so with Bluetooth speakers set `outputsync_ms=` by ear.
- Not on Windows: Refresh audio devices, the drift compensation (there is no aggregate device to switch it on in)
  and `outputsync_clocks`.

Tested so far: the parts of rekordbox it uses were checked by disassembly in rekordbox 7.2.20 and 7.3.0, and an
emulator test runs the mod's code against them (the delay, Fine-tune, the switch, the metronome). Under Wine on Linux
rekordbox loads the mod, but it never opened the stand-in controller, so its two-device mode never ran there. The mod
has not run on a Windows PC, or with Bluetooth speakers, yet.

## Related

[audiomem](./audiomem) · [Performance and dropouts](/guides/performance)
