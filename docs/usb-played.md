# Played marks for tracks from a USB stick (usbplayed)

In Performance mode rekordbox colours a track in the browser once it has been played (Preferences > View, the
"played" colour), but only for tracks played from the collection. A track played straight from a USB stick's
playlist never gets the mark, not in the stick's lists and not elsewhere. With **usbplayed** it gets the same mark in
the stick's track lists, by rekordbox's own rule, without importing it and without writing to the collection or the
stick. Asked for in [issue #2](https://github.com/idiidk/platendoos/issues/2).

## How rekordbox decides and draws "played"

- **The rule.** Each deck's `djplay::UiPlayer` has a `UiPlayer::PlayHistoryManager` (a `juce::Timer`, the UiPlayer's
  +0x5f8). `UiPlayer::eventLoadFile` gives it the loaded track's id (+0x2c) and browse type (+0x30). Playing starts the
  countdown (`startCountDown`: `SettingIF::getCurrentPlayedTime()` seconds, Preferences > Browse "played time"); a pause,
  a search or an unload stops it (`stopCountDown`). When it runs out, `timerCallback` calls
  `DatabaseIF::addTrackToPlayHistory(id)` (the history, and the collection controller's `updatePlayedStatus`) and
  clears the id — **unless the browse type is 2 (a device): then it does nothing**. That one compare is why tracks
  from a stick never count as played.
- **The mark.** `db::rekordboxDBController::updatePlayedStatus(id, dj, link)` sets bit 3 (0x8, DJ played) or bit 4
  (0x10, LINK EXPORT played) of the flags (+0x3f8) of the track's row in the controller's row cache (+0x88, a
  `juce::Array<RowDataTrack*>*`). `setInitialPlayedStatus` sets them at startup from `db::PlayedSettingFile` (the ids
  rekordbox saved when it last quit), so the marks last across restarts.
- **The drawing.** `browse::ListViewer::paintTextColumn` (and the other column painters) read bit 3 of the row they
  paint when `ApplicationMode::isMode(2)` (Performance), bit 4 in LINK EXPORT mode while PRO DJ LINK is on, and pass it
  to a virtual (vtable +0x558) that picks the text colour. The rows are the ListViewer's own `RowDataTrack`s
  (`getRowByIndex`: +0x268 the rows, +0x240 the sort order), for a device list as much as for the collection. rekordbox
  never sets bit 3 on a device row (the device controllers' `set_content_data` only sets other bits).
- **The reset.** Preferences > View's played section (`ViewBrowsePlayedColorComponent`) has a reset button: "Do you
  want to reset all coloring of played tracks?", then on OK `DatabaseIF::clearAllDjPlayedStatus` →
  `rekordboxDBController::clearAllPlayedStatus`, which clears bit 3 of every cached row.

## What the mod does

- **Played by rekordbox's rule.** The PlayHistoryManager vtable's `timerCallback` slot is swapped: before rekordbox's
  own runs, a manager holding a device track (type 2, id set) means that track has played for the played time. The
  deck holding that id on a device (`PlayerAccessor::getMovableItemBasicInfo`: +0 browse type 2, +4 device handle,
  +0x20 id; if two decks hold the same id from two sticks, the manager's own deck, +0x28 = ePlayerID + 1) gives the
  device, and `DatabaseIF::getRowDataTrack(id, row, 2, device)` its row, whose file path (+0x98) is remembered together
  with the id. Then rekordbox's `timerCallback` runs unchanged (and still does nothing for the device track).
- **Drawn by rekordbox.** Every 0.25 s the device lists (ListViewers whose `BrowseProperty` +0xf0 has browse type 2)
  get bit 3 set on the rows of remembered tracks (the id first, then the path, since ids repeat across sticks) and
  cleared on the others; a list whose rows changed is repainted. rekordbox then draws the played colour itself, in
  Performance mode, with the colour the DJ chose (and draws nothing when the played colour is switched off).
- **The reset.** `ViewBrowsePlayedColorComponent::buttonClicked` is wrapped (mac: both vtable slots, the primary one
  and the `juce::Button::Listener` thunk, `__ZThn240_`, which the button calls; Windows: the Listener vtable's slot
  only, see below). The dialog is synchronous (`AlertWindow::showOkCancelBox` with no callback runs a modal loop
  inside the click and returns the answer; the clear is called only on OK), but its answer can't be seen from
  outside it, so a cached collection row is the witness: one with bit 3 set, or, when no collection track is played,
  the first cached row with bit 3 set for the length of the dialog and taken off again if no reset happened. Bit 3
  cleared after the click: the reset happened, and the USB marks are forgotten too. (The lent bit only exists in
  memory while the dialog is open; rekordbox saves played ids only when it quits.)
- **Nothing written to the collection or the stick.** The bits live in the lists' rows in memory. The remembered
  tracks are kept in `<configDir>/usbplayed.txt` ("id\tpath" lines) while `usbplayed_keep=1` (the default), as
  rekordbox keeps its own marks across restarts; `usbplayed_keep=0` keeps them for the session only and removes the
  file.

Addresses: the symbols in `mods/usbplayed.cpp`; the fields are recipes (`tools/dev/recipes.py check`: all 13 ok on
7.2.20 and 7.3.0, arm64 and x86_64 with `--x86`; the 18 symbols are all in 7.3.0). The constant 2 (a device's browse type) is the one `timerCallback` compares
with; +0/+4 of the deck item are plain constants as in usbphrases.

## Test commands

`command-usbplayed` in the config folder:

- `state`: the remembered tracks, the decks' items, and per list its browse type, rows and rows marked played.
- `mark <path>`: remembers a device list's row (its path exactly as `state` / the log shows it) as if it had played.
- `forget`: forgets every USB mark (as rekordbox's reset does).

## Testing

With a real stick:

1. Performance mode, Preferences > View: the played colour on; Preferences > Browse: note the played time (e.g. 5 s
   to test quickly).
2. Plug in an exported stick, open one of its playlists, load a track onto a deck and play it past the played time.
   The log says `usbplayed: deck N: played /Volumes/.../Contents/... (device D, track I)` and the row turns the played
   colour within a quarter of a second. Pause before the played time: no mark (rekordbox's rule).
3. The same track in another of the stick's playlists, and in its "All tracks" list, shows the mark too.
4. A collection track played next to it is marked by rekordbox as before; `state` lists only the stick's track.
5. Preferences > View > reset, Cancel: the marks stay (and no collection track was marked by the witness). Reset, OK:
   both the collection's and the stick's marks go (`usbplayed: N played USB tracks forgotten`).
6. Quit and start again with the stick in: the marks are back (`usbplayed_keep=1`). Unplug and replug: back too (same
   volume name).
7. Export mode / LINK EXPORT: no change from rekordbox (the mod only sets the Performance-mode bit).

What has run (2026-12-03, no real stick on hand): on the Mac (7.2.20) with a FAT32 disk image registered as a USB
device and filled by rekordbox's own export (`DatabaseIF::exportCollectionTrack`), steps 2 (mark; and no mark after a
pause at 7 s of 10), 3 (Device Library and OneLibrary lists), 5 (Cancel: entry and mark kept, no lent bit left in the
collection cache; OK: forgotten, row unmarked), 6 (after a restart and after a re-attach; a disk image never leaves
rekordbox's device list, so the replug is not a real one) and nothing written (master.db, settings and the stick's
files unchanged). Not run: a playlist on the stick (rekordbox exports a playlist only from a collection playlist; the
mod treats every device list the same), a real stick, LINK EXPORT. Windows: see below.

`usbplayed_log=1` logs every countdown that runs out (deck, track id, browse type) and every list update.

## Windows

The same source (`mods/usbplayed.cpp`), through the per-build table: the addresses and fields are in
`tools/win/verify/usbplayed.out.json` (7.2.19), carried to 7.2.20 and 7.3.0 by retable. MSVC differences:

- `ViewBrowsePlayedColorComponent`'s primary vtable has no `buttonClicked` slot: the method lives only in its
  `juce::Button::Listener` vtable (subobject +0xf0, slot 1; mac's `__ZThn240_` thunk points at the same part). The mod
  finds that slot by the method's address and the vtable's RTTI complete object locator (offset 0xf0):
  `rbm::msvcVtableSlot` in core (image_win.cpp, the scan xfadelock used for its secondary base).
- The dialog is synchronous there too (`showOkCancelBox`, the answer in `al`); the first box is the LINK one
  (`clearAllLinkPlayedStatus`), the second, in Performance mode, `clearAllDjPlayedStatus` →
  `DatabaseMediator` → `clearAllPlayedStatus` (state +0x44, row cache +0x88, bit 3 of +0x3f8, as mac).
- PlayHistoryManager: the UiPlayer's +0x5c8 (mac +0x5f8); `UiPlayer::createObject` gives it deck 1..4 for the
  UiPlayer's deck 0..3 (else 0), so +0x28 is ePlayerID + 1 as on mac (analyzer's history hook subtracts 1 on both).

Tested: the emulator (`tools/win/emu/test_usbplayed.py`: table, slot swaps, collection vs device countdown, the same
id from two sticks, list marking, reset Cancel/OK, the list file; 50/50 on 7.2.19, 7.2.20 and 7.3.0) and the PC
(7.2.19, 2026-12-03): the mod loads with every address, a collection track's countdown reaches the hook (browse
type 1, rekordbox marks it as before), the list file is read at startup, and rekordbox's reset with Cancel keeps it and
with OK forgets it ("1 played USB tracks forgotten") and clears the collection's mark. With a real stick (exFAT,
the Mac's test export copied on; 7.2.19, later the same day): Demo Track 2 played on deck 1 for the played time
(60 s) → "deck 1: played E:/Contents/Loopmasters/UnknownAlbum/Demo Track 2.mp3 (device 2, track 1)", the stick's
list row marked, light green on screen once another track was on the deck; the other track, loaded but not played,
not marked; after a restart "1 played USB tracks remembered from before" and the row green again. Not run with the
stick: the reset (the same code as above), an unplug/replug (rekordbox's eject also ejects the stick from Windows on
that PC). So the mod is on by default on Windows too. Harness: ~/rbwin/t/usbplayed.sh (stick, prep, load, play,
state, shot, clean).
