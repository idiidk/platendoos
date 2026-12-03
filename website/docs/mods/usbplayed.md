# usbplayed

A track played straight from a USB stick gets rekordbox's played colour in the stick's track lists, as a collection
track does.

<ModInfo name="usbplayed" group="Browsing and playing" />

## Why

In Performance mode rekordbox colours a track in the browser once you've played it (Preferences > View), so you can
see what you already played in a set. It only does that for tracks from your collection: a track played from a USB
stick's playlist, a friend's for example, never gets the mark.

## Using it

- Plug in the stick, play a track from one of its playlists in Performance mode. Once it has played for rekordbox's
  *played time* (Preferences > Browse), its row takes the played colour, in every list of the stick that has it.
- rekordbox's own options decide the rest: the played colour on or off and which colour (Preferences > View).
- rekordbox's reset of the played colours (Preferences > View) resets the stick's marks too.
- The marks are remembered after a restart, as rekordbox remembers its own (`usbplayed_keep=0`: only until rekordbox
  quits).
- Nothing is imported: nothing is added to or changed in your collection, and nothing is written to the stick.

## Options

| Option | Default | What it does |
|---|---|---|
| `usbplayed` | `1` (Windows: `0`) | `0` switches the mod off, `1` on (restart). |
| `usbplayed_keep` | `1` | `0`: the marks last until rekordbox quits. |

## How it works

rekordbox counts a track as played when it has played for the played time, but skips tracks loaded from a device. The
mod takes the same moment for those, remembers the track's path on the stick, and sets rekordbox's own played flag on
the stick's rows in the track lists, so rekordbox draws the colour itself. Details: `docs/usb-played.md` in the source.

## Related

[usbphrases](./usbphrases) · [tidymenu](./tidymenu)
