# pcmastervol <span class="pd-tag">mac</span>

Keeps rekordbox's software master volume active while **PC Master OUT** is enabled, so the controller's physical
**MASTER LEVEL** knob (e.g. on a DDJ-FLX4 or DDJ-400) and the on-screen Master Level knob still control volume.

<ModInfo name="pcmastervol" platform="mac" group="Controllers" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `pcmastervol` | `1` | `0` turns the mod off (takes effect live). |

::: details How it works
For controllers with their own analog master output, `DeviceDefs::isMasterVolumeEnabled()` returns `false`, which
forces unity gain in `MasterVolume::processBlock`, greys out the on-screen Master Level knob, and makes rekordbox
ignore the controller's physical MASTER LEVEL MIDI messages — even when PC Master OUT routes master audio through the
computer's speakers. `pcmastervol` returns `true` whenever `SettingIF::isPCSpeakerSelected()` is active and falls back
to rekordbox's normal bypass as soon as PC Master OUT is turned off.
:::
