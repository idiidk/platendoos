# skins

Live UI themes, larger high-contrast deck BPM/Key readouts, custom 3-band waveform colors, and a minimalist
performance mode that hides clutter panels. Works on both macOS and Windows.

<ModInfo name="skins" group="Browsing and playing" />

## How to use

Pick a skin from **Preferences → UI skins & performance mode**. Four starter JSON skins (`djay.json`, `oled.json`,
`club.json`, `neon.json`) are placed in `<config>/skins/` automatically — click **Open skins folder** to inspect or
edit them live (changes reload on save), or drop any new `.json` file into that folder to make it appear in the
dropdown. Use **Export all colour IDs** to dump rekordbox's full JUCE colour table for fine-grained `"colours"`
overrides.

## Settings

| Option | Default | What it does |
|---|---|---|
| `skins` | `1` | `0` turns the mod off (applies live). |
| `skins_preset` | *(empty)* | Stock rekordbox when empty, or the name of any `<name>.json` in `<config>/skins/`. |
| `skins_big_readouts` | `1` | Scales and bolds deck BPM and Key readouts when a skin is active. |
| `skins_wave_colors` | `1` | Applies the active skin's 3-band RGB waveform palette. |
| `skins_minimal` | `0` | Hides FX, Video, and Lighting panels for a clean performance layout. |
| `skins_hide_mixer` | `0` | Hides the on-screen mixer panel. |
| `skins_hide_fx` | `0` | Hides the Beat FX / CFX panel. |

::: details How it works
`skins` snapshots rekordbox's `colorThemeColourId` palette on `juce::LookAndFeel::getDefaultLookAndFeel()`,
broadcasts `sendLookAndFeelChange()`, forces every showing window and cached GPU layer to repaint cleanly
(re-attaching `MetalLayer` on macOS and invalidating `OpenGLRenderComponentImpl` textures on Windows), and hooks `WaveView::fixWaveColor`
for custom 3-band RGB waveform colors.
:::
