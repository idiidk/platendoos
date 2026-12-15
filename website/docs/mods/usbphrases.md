# usbphrases

A track loaded straight from a USB stick shows its phrases under the waveform, as a collection track does.

<ModInfo name="usbphrases" group="Browsing and playing" />

## How to use

Plug in the stick and load a track from it in Performance mode. Its phrases show within a second.

- rekordbox's own phrase display options decide whether phrases show.
- Nothing is imported or changed in your collection. Editing a phrase on such a deck isn't saved.
- A stick exported without phrase analysis has no phrases to show.

## Settings

| Option | Default | What it does |
|---|---|---|
| `usbphrases` | `1` | `0` turns the mod off (restart). |

::: details How it works
rekordbox shows phrases only for tracks in your own collection, though an exported stick keeps each track's phrase
analysis next to its waveforms. The mod reads the phrases from the stick's analysis file, unmasks them the way
rekordbox's export masked them, and hands them to rekordbox's own phrase loading under a made-up track id. Details:
`docs/usb-phrases.md` in the source.
:::
