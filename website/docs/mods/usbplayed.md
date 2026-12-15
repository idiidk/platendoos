# usbplayed

A track you played from a USB stick gets rekordbox's played colour in the stick's track lists, so you can see what you
already played in a set, as with collection tracks.

<ModInfo name="usbplayed" group="Browsing and playing" />

## How to use

Play a track from one of the stick's playlists in Performance mode. Once it has played for rekordbox's *played time*
(Preferences > Browse), its row takes the played colour in every list of the stick.

- rekordbox's own options decide the colour and whether it shows (Preferences > View), and its reset clears the
  stick's marks too.
- The marks are remembered after a restart.
- Nothing is imported, and nothing is written to the stick.

## Settings

| Option | Default | What it does |
|---|---|---|
| `usbplayed` | `1` | `0` turns the mod off, `1` on (restart). |
| `usbplayed_keep` | `1` | `0`: the marks last until rekordbox quits. |

::: details How it works
rekordbox skips tracks loaded from a device when it marks a track played. The mod takes the same moment for those,
remembers the track's path on the stick, and sets rekordbox's own played flag on the stick's rows, so rekordbox draws
the colour itself. Details: `docs/usb-played.md` in the source.
:::
