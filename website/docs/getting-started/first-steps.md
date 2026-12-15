# First steps

## Open platendoos

- **macOS:** **platendoos** in `~/Applications` (the icon is rekordbox's, inverted).
- **Windows:** **platendoos** in the Start menu.

It's your rekordbox, with your own library and settings. Plain rekordbox is still there whenever you want it; just
don't run both at once. On macOS, use plain rekordbox for Apple Music
([why](/guides/troubleshooting#apple-music-tracks-don-t-play-macos)).

## The chip and Preferences

The **PLATENDOOS** chip sits next to the rekordbox logo, bottom left. Hover for the versions; click it for a small
window with a **Preferences…** button.

<figure class="shot mid"><img src="/img/chip.webp" alt="The PLATENDOOS chip next to the rekordbox logo"></figure>

**Preferences** has every mod's switch and options, grouped by area, with a search box. rekordbox's own preferences
are in the same window. Changes save at once; when one needs a restart, a **Restart rekordbox** button shows up
and the chip pulses orange.

<figure class="shot"><img src="/img/about.webp" alt="The Preferences window: areas such as Decks & sound, Stems and Analysis on the left; on the right the Stems area with a card per feature, each option a line with a switch, a list or a field"><figcaption>Preferences: areas on the left, each feature a card with its options.</figcaption></figure>

Prefer a text file? Everything is also in `config.txt`: see [Settings](/guides/settings).

## Things to try

1. **Analyse a playlist.** Right-click a playlist (Spotify works too) > *Open analysis window* > **Analyze**.
   [analyzer](/mods/analyzer)
<!--@public first-steps-try2-->
2. **Load an analysed Spotify track.** Waveforms, grid and key are there the moment it's on the deck.
   [quickdeck](/mods/quickdeck)
<!--@/public-->
3. **Sort by two columns.** Click BPM, then Key. [multisort](/mods/multisort)
4. **Right-click a track.** No greyed-out items, and a *platendoos* submenu. [tidymenu](/mods/tidymenu)
5. **Turn a stem down on a Spotify track.** Plain rekordbox never gives Spotify tracks stems.
   [stemcache](/mods/stemcache)

<figure class="shot mid"><img src="/img/trackmenu.webp" alt="The track menu on five Spotify tracks: no greyed-out items, Re-analyze 5 tracks, and the platendoos submenu open with the mods' windows"><figcaption>Right-click selected tracks for the mods' windows.</figcaption></figure>

## The mods' windows

Right-click a playlist for these:

| Item | What it's for |
|---|---|
| *Open analysis window* | Analyse a whole playlist: [analyzer](/mods/analyzer) |
<!--@private first-steps-menu-a-->
| *Open stems window* | Separate stems ahead of time: [stemcache](/mods/stemcache) |
| *Open auto cues window* | Place cues from each track's arrangement: [autocue](/mods/autocue) |
| *Open genres window* (local playlists) | Fill in genres: [genres](/mods/genres) |
<!--@private first-steps-menu-b-->

To work on just a few tracks, select them and right-click: with
<!--@public first-steps-submenu-->
[tidymenu](/mods/tidymenu) the windows are in the *platendoos* submenu, with *Re-analyze track*
<!--@/public-->
next to it.

<!--@public first-steps-needs-->
When a feature needs another mod (HTDemucs stems need betterstems), its window says so.
<!--@/public-->

If something doesn't work: [Troubleshooting](/guides/troubleshooting).
