# cleanload <span class="pd-tag">mac</span>

Starts every newly loaded track clean: unmutes all stems and resets Key Shift to 0 semitones on a fresh deck load, so
the previous track's state never carries over by surprise.

<ModInfo name="cleanload" platform="mac" group="Browsing and playing" />

## How to use

Load a track onto a deck as usual: any muted stems are unmuted and Key Shift returns to `0`. Instant Doubles keep the
source deck's stem mutes and key state, because rekordbox copies them right after the load. Set `cleanload_keysync=1`
if you also want Key Sync switched off on every load.

## Settings

| Option | Default | What it does |
|---|---|---|
| `cleanload` | `1` | `0` turns the mod off (restart). |
| `cleanload_stems` | `1` | `0`: keep the previous track's stem mutes on load. |
| `cleanload_key` | `1` | `0`: keep the previous track's Key Shift semitones on load. |
| `cleanload_keysync` | `0` | `1`: also turn off Key Sync when a track loads. |

::: details How it works
Hooks the step where rekordbox clears active loops during a deck load (`UiPlayer::eventLoadFile`). For decks 1–4 it
clears every active audio-part mute on that player's control, calls `resetPlayKey` to return Key Shift to 0, and
optionally turns off Key Sync. Because Instant Doubles copy the source deck's state immediately afterwards, they are
preserved automatically.
:::
