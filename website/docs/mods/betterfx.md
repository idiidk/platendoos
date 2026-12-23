# betterfx

Better-sounding mixer effects: a smoother filter, click-free EQ and isolator kills, a richer reverb, and echo and roll
without dips. Knobs feel the same as in rekordbox.

<ModInfo name="betterfx" group="Browsing and playing" />

| Effect | With betterfx |
|---|---|
| **Color FX Filter** (the FLX4's filter knob) | Zero-Delay Feedback SVF with four voicings (*Smooth 24 dB* default — sweeps smoothly to 25 kHz with no +6 dB low-pass/high-pass volume spike). |
| **EQ** (DJM-900NXS2 type, the default) | Same curves; fast cuts no longer thump. |
| **Isolator** | Same crossovers and true kill; bass kills no longer click. |
| **Beat FX Reverb** | A modern reverb without the metallic ring. Same knobs and dry/wet. |
| **Echo / Pitch Echo** | No dip when you move the tempo fader. |
| **Roll / Reverse Roll / Slip Roll** | No dip on every repeat; each starts exactly on the beat. |

::: warning Windows
Off by default on Windows until tested on a PC: switch it on with `betterfx=1`. There only the filter, EQ and
isolator are improved; reverb, echo and roll are macOS only.
:::

## Settings

Every switch applies live without restarting, so you can A/B compare each effect mid-track.

| Option | Default | What it does |
|---|---|---|
| `betterfx` | `1` (Windows: `0`) | `0` turns the mod off (applies live). |
| `betterfx_filter` | `1` | The Color FX Filter. |
| `betterfx_filter_style` | `smooth` | Filter voicing (switches live): `smooth` (Smooth 24 dB, Xone/studio), `warm` (Warm 24 dB, analog OTA saturation), `clean` (Clean 12 dB, gentle), or `djm` (DJM-900NXS2 classic +6 dB). |
| `betterfx_eq` | `1` | The EQ and the isolator. |
| `betterfx_reverb` | `1` | The Beat FX Reverb. |
| `betterfx_echo` | `1` | Echo and Pitch Echo. |
| `betterfx_roll` | `1` | Roll, Reverse Roll and Slip Roll. |

::: details How it works
- **Filter:** rebuilt around a Zero-Delay Feedback SVF (cytomic/TPT) with four live-switchable voicings
  (`betterfx_filter_style`). The default *Smooth 24 dB* sweeps cleanly across the full 20 Hz–25 kHz range without the
  +6 dB low-pass/high-pass volume spike; *Warm 24 dB* adds soft analog OTA saturation inside the feedback loop;
  *Clean 12 dB* gives a gentle studio slope; *DJM-900NXS2* keeps the classic +6 dB resonant curve. All keep the same
  knob law, dead zone, and bit-identical bypass at centre.
- **EQ / isolator:** knob moves are smoothed over a fixed 5 ms (EQ) or about 8 ms (isolator) instead of one audio
  buffer or a 3.3 ms ramp, and no knob change is dropped.
- **Reverb:** an 8-line feedback delay network with diffusion, slow modulation and frequency-dependent decay, in place
  of rekordbox's 8 combs and 2 allpasses.
- **Echo:** a new delay time is applied once the tempo has been steady for 250 ms; beat changes are immediate.
- **Roll:** a short crossfade instead of a 6.7 ms fade-out/fade-in on each repeat.

The notes behind it are in the repository's `docs/dsp/`.
:::
