# idlewake

Less work while nothing plays: the MIDI thread, the level meters and the loudness measurement of silent channels rest
until there's something to do. The sound is unchanged.

<ModInfo name="idlewake" group="Quieter in the background" />

Off by default on Windows until tested on a PC: switch it on with `idlewake=1`.

## Settings

The three parts can be switched while rekordbox runs.

| Option | Default | What it does |
|---|---|---|
| `idlewake` | `1` (Windows: `0`) | `0` turns the mod off, `1` on (restart). |
| `idlewake_midi` | `1` | `0`: the MIDI output thread wakes every millisecond again. |
| `idlewake_meters` | `1` | `0`: level meters restart their timer on every frame again. |
| `idlewake_envelope` | `1` | `0`: silent channels are measured again. |
| `idlewake_fxring` | `1` | `0`: bypassed FX layers keep writing silent blocks to their 3 MB ring buffers (macOS). |
| `idlewake_pollers` | `1` | `0`: Merge FX and DMX threads keep polling every 1 ms (macOS). |
| `idlewake_dlspin` | `1` | `0`: streaming download queues revert to `sleep(0)` busy-spinning (macOS). |
| `idlewake_stretch` | `1` | `0`: Master Tempo worker threads revert to sleeping 2 ms per block (macOS). |

::: details How it works
Idle with no track loaded, rekordbox uses about a fifth of a core and wakes some 4000 times a second.
- **MIDI:** the output thread woke every millisecond to look for a message. Now it sleeps up to 20 ms and is woken the
  moment one arrives; the controller's keep-alive still goes out on time.
- **Meters:** a level meter restarted a timer on every frame, also while showing nothing. Now an empty meter leaves
  it alone.
- **Silence:** every channel measured its loudness for the *gate / comp* Color FX all the time. A channel silent for
  about 40 s now stops measuring until the first sample that isn't zero. Only the measurement is skipped, never audio.

Measured idle on an M2 Pro MacBook Pro: the MIDI thread went from 1000 wake-ups a second to 37.
`idlewake_check=1` (testing) measures anyway and logs whether a result would have changed.
:::
