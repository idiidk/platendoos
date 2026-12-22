# Introduction

platendoos is a set of mods for **rekordbox 7** on **macOS** and **Windows**. It makes rekordbox faster and
smoother, especially with Spotify, and adds features rekordbox doesn't have: better grids and keys, stems that
stay, auto cues, a four-deck DDJ-FLX4 and more.

A small **PLATENDOOS** chip next to the rekordbox logo tells you you're in the modded one.

<figure class="shot mid"><img src="/img/chip.webp" alt="The rekordbox logo at the bottom left with the PLATENDOOS chip next to it"><figcaption>The chip in rekordbox's bottom bar.</figcaption></figure>

## Your rekordbox stays untouched

- **macOS:** the patcher makes a separate copy, `~/Applications/platendoos.app`, that loads the mods.
- **Windows:** `platendoos.exe` starts your installed rekordbox with the mods loaded, without changing its files.

Both share your library, playlists and settings. Open rekordbox the usual way whenever you want it plain.

## What it does

<!--@public intro-count-->
There are 51 mods, in five groups. Every one is on by default and can be switched off on its own.
<!--@/public-->

| Group | In short |
|---|---|
<!--@public intro-spotify-row-->
| [Spotify](/mods/#spotify) | Track lists load faster, rekordbox's Spotify lock-ups fixed, stems, auto cues and genres for Spotify tracks |
<!--@/public-->
| [Analysis](/mods/#analysis) | Analyse whole playlists, better beat grids and keys, waveforms on the deck sooner |
| [Browsing and playing](/mods/#browsing-and-playing) | Stems kept and separated with HTDemucs, steadier sync, multi-column sorting, better FX, a calmer track menu |
| [Controllers](/mods/#controllers) | A DDJ-FLX4 with four decks and stems, a turntable through a deck |
| [Quieter in the background](/mods/#quieter-in-the-background) | Less work while you do nothing, and the Preferences window |

The [mods overview](/mods/) has a line on each. A handful are macOS-only (marked <span class="pd-tag">mac</span>).

## Requirements

| | |
|---|---|
| **macOS** | Apple Silicon, macOS 13 or later, rekordbox 7 in `/Applications/rekordbox 7/`. Intel Macs: beta. |
| **Windows** | x64, rekordbox 7 in `C:\Program Files\rekordbox`. A DirectX 12 GPU is used when it's fast enough. |
| **rekordbox** | **7.2.19**, **7.2.20** and **7.3.0** are checked with every mod on. Newer versions usually work: a mod that can't find its way is switched off, the rest keep working ([more](/internals/rekordbox-updates)). |

## Good to know

- An unofficial hobby project, not made by or affiliated with AlphaTheta / Pioneer DJ or Spotify. Use it at your
  own risk, and keep backups of your library.
- Licensed under CC BY-NC-SA 4.0: non-commercial use only ([Licence and credits](/internals/licence)).

Next: [install it](./installation).
