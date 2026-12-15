---
layout: home
title: platendoos
titleTemplate: Mods for rekordbox 7

hero:
  name: platendoos
  text: A box of records, and a box of tweaks for rekordbox.
  tagline: Mods for rekordbox 7 on macOS and Windows. Faster and smoother, especially with Spotify, plus a few features rekordbox doesn't have. Your own rekordbox is never touched.
  image:
    src: /logo.png
    alt: PLATENDOOS
  actions:
    - theme: brand
      text: Download
      link: https://github.com/idiidk/platendoos/releases/latest
    - theme: alt
      text: Get started
      link: /getting-started/introduction
    - theme: alt
      text: Browse the mods
      link: /mods/

features:
<!--@public home-spotify-->
  - icon: 🎧
    title: Spotify, without the waiting
    details: Analyse whole Spotify playlists ahead, so tracks are ready the moment they're on a deck. Stems, auto cues and genres for Spotify tracks, and the lock-ups fixed.
    link: /guides/spotify
    linkText: The Spotify guide
<!--@/public-->
  - icon: 📈
    title: Better beat grids and keys
    details: rekordbox's grid combined with the Beat This! beat tracker. A neural key detector gets 67.5 % of a standard key test right, rekordbox 56.8 %.
    link: /mods/bettergrid
    linkText: bettergrid
  - icon: ⚡
    title: Whole playlists, analysed
    details: Analyse any playlist, Spotify ones too, several tracks at once, with progress per track.
    link: /mods/analyzer
    linkText: The analysis window
  - icon: 🎚️
    title: Stems that stay
    details: A track you've played before has its stems at once. HTDemucs v4 separates cleaner stems on the GPU.
    link: /mods/stemcache
    linkText: stemcache
  - icon: 🎛️
    title: A DDJ-FLX4 with four decks
    details: Unused SHIFT combinations switch a side to deck 3 or 4 and turn the pads and EQ knobs into stem controls.
    link: /guides/flx4-four-decks
    linkText: Four decks on an FLX4
  - icon: 🔇
    title: Quieter, cooler, fewer clicks
    details: Much less work while nothing changes, and no clicks when memory runs short. On a fanless MacBook Air in a 15-minute session, 67 % CPU instead of rekordbox's 570 %.
    link: /guides/performance
    linkText: Performance and dropouts
---

<div class="pd-home">

## See it in rekordbox

<Trailer />

## A few of the windows

<div class="pd-shots">
<figure><img src="/img/analysis.webp" alt="The Playlist Analysis window analysing a Spotify playlist, several tracks at once" loading="lazy"><figcaption>The analysis window: a whole Spotify playlist, several tracks at a time, with Beat This! grids, CNN keys and genres.</figcaption></figure>
<figure><img src="/img/autocue.webp" alt="The Auto cues window with a track's waveform, its stems' sections and eight cue cards" loading="lazy"><figcaption>Auto cues: cues placed from the track's arrangement, then fine-tuned by the bar.</figcaption></figure>
<figure><img src="/img/trackmenu.webp" alt="rekordbox's track menu without greyed-out items, with the platendoos submenu open" loading="lazy"><figcaption>tidymenu: only what can be clicked, and the mods' windows in one submenu.</figcaption></figure>
<figure><img src="/img/genres.webp" alt="The Genres window suggesting a genre for five selected tracks" loading="lazy"><figcaption>genres: a style model fills the Genre field from what the music sounds like.</figcaption></figure>
</div>

## Get going

1. [Download the patcher](https://github.com/idiidk/platendoos/releases/latest) for macOS or Windows.
2. Click **Install**: your own rekordbox stays untouched, platendoos runs next to it with the same library.
3. Look for the **PLATENDOOS** chip, bottom left, and click it for Preferences.

Made for rekordbox **7.2.19**, **7.2.20** and **7.3.0**. [Installation →](/getting-started/installation)

</div>
