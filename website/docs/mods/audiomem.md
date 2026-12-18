# audiomem <span class="pd-tag">mac</span>

No clicks or dropouts when your Mac runs short of memory: keeps the memory rekordbox's audio needs in RAM.

<ModInfo name="audiomem" platform="mac" group="Browsing and playing" />

Plain rekordbox drops out when macOS has swapped out what its audio needs. With 3 GB of extra memory in use, one
playing deck had 32 gaps a minute without the mods and 0 to 6 with audiomem.

::: tip If the chip warns about swap
"N GB of swap in use: this Mac is short of memory" appears only while macOS is actively under memory pressure, and
escalates to a problem when a playing deck's audio actually had to be brought back from swap. Close other apps before
a set; a larger buffer size in rekordbox's audio settings (256 or 512) also gives more margin.
:::

## Settings

| Option | Default | What it does |
|---|---|---|
| `audiomem` | `1` | `0` turns the mod off (restart). |
| `audiomem_ahead` | `20` | Seconds of audio kept ready ahead of a playing deck. |
| `audiomem_fx` | `1` | `0`: don't pin the FX buffers (restart). |
| `audiomem_fx_mb` | `0` | Max memory pinned for FX buffers in MB. `0`: automatic (192 MB on Macs with 16 GB RAM or less, unlimited on larger Macs) (restart). |
| `audiomem_decks` | `1` | `0`: don't keep deck audio ready (restart). |
| `audiomem_code` | `1` | `0`: don't keep rekordbox's program in memory (restart). |
| `audiomem_lazy` | `1` | `0`: deck loads clear memory the way rekordbox does (restart). |

::: details How it works
rekordbox's audio runs in 2.9 ms blocks; a block that waits for swapped-out memory is a gap on every deck.
- **FX buffers** (nine in ten gaps): rekordbox writes up to ~650 MB of FX ring buffers all the time, FX on or not.
  Active buffers are pinned in RAM up to `audiomem_fx_mb` (auto-capped to 192 MB on ≤16 GB Macs so wired memory
  doesn't itself trigger swap, reclaiming ~460 MB), and rings whose write position stops moving for over 30 s are
  unpinned automatically.
- **Deck audio**: four times a second, the next 20 s of every playing deck (4 s of a paused one) are brought back.
  Swap alerts track whether a playing deck's audio actually needed to be paged back in.
- **Program**: rekordbox's own code and data (90 MB) stay in memory.
- **Deck loads**: new buffers come from the system already empty instead of being cleared on the main thread, so a
  load freezes the window for about 0.04 s instead of 0.12 s.

It can't help with a jump further than 20 s ahead (a hot cue, needle search). Windows had no dropouts in testing, so
there's no Windows version.
:::
