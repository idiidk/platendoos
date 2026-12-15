# badge

The **PLATENDOOS** chip next to the rekordbox logo: it tells you the mods are running and opens the Preferences
window, where every mod has its switch and options.

<ModInfo name="badge" group="Quieter in the background" off="badge=0" />

<figure class="shot mid"><img src="/img/chip.webp" alt="The PLATENDOOS chip next to the rekordbox logo"></figure>

## The chip

- **Hover**: the versions, and a warning on a rekordbox version platendoos wasn't checked on.
- **Click**: a small window with the versions, what waits for a restart (with a **Restart rekordbox** button),
  **Open log**, **Open config file** and **Preferences…**.
- **Orange pulse**: a change waits for a restart of rekordbox.
- **Orange or red edge**: something needs attention, such as a nearly full disk, low memory or Spotify's rate limit.
  The window says what to do.

## The Preferences window

<figure class="shot"><img src="/img/about.webp" alt="The Preferences window: areas such as Decks & sound, Stems and Analysis on the left; on the right the Stems area with a card per feature, each option a line with a switch, a list or a field"><figcaption>The Preferences window: an area on the left, its features as cards on the right.</figcaption></figure>

- On the left, the areas (**Decks & sound**, **Stems**, **Spotify**, …), and under **rekordbox** rekordbox's own
  preferences (see [prefs](./prefs)).
- Each card's **switch** turns a feature on or off after a restart. Each **option** applies within seconds, unless it
  says *after a restart*. A blue dot marks one you changed, with a *reset* link.
- When a restart is needed, an orange bar at the top has a **Restart rekordbox** button. It asks first while a deck
  plays.
- The **search box** finds any setting, rekordbox's own included.

Everything is written to [config.txt](/guides/settings) as you change it, so you can use the window, the file, or
both.

## Settings

| Option | Default | What it does |
|---|---|---|
| `badge` | `1` | `0` hides the chip (restart). |
