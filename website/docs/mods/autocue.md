# autocue

Sets cues on a playlist's tracks from their arrangement, as hot cues, memory cues or both: **intro, build, drop,
breakdown, build 2, drop 2,
<!--@public autocue-intro-->
outro, fake drop**. Spotify tracks too.

<ModInfo name="autocue" group="Spotify" needs="[spotifyaudio] for Spotify tracks; [betterstems] to analyse per stem; [stemcache] stores the stems it separates" />
<!--@/public-->

<figure class="shot"><img src="/img/autocue.webp" alt="The Auto cues window with the Four pads (A–D) + memory cues layout: the selected track's waveform with its stems' sections, the cue lane with pad letters and M for memory-only cues, and a card per cue with a square pad badge and a round M badge; the Layout button in the header"><figcaption>The Auto cues window with the layout <i>Four pads (A–D) + memory cues</i>: square badges are hot cue pads, round <b>M</b> badges memory cues.</figcaption></figure>

## How to use

1. Right-click a playlist and choose **Open auto cues window** (or select tracks and use the track menu).
2. Tick the tracks and click **Analyse**. It works out each track's arrangement on your computer, per stem with
   [betterstems](./betterstems), otherwise from three bands of the mix.
3. Check each track. Drag a cue to move it (**Snap to** bar, beat or ½ beat; ← → nudge), click the waveform to
   listen, ⌫ removes a cue, ⌘Z / Ctrl+Z undoes.
4. Click **Write cues**. Nothing reaches rekordbox before that, and **Undo write** takes the last write back.

**Replace existing cues** lets new cues take pads (and memory cues) that already hold other cues; without it those
stay and the card says *pad taken*. **Remove cues** clears every cue from the ticked tracks. Cues are only made from
the window, never when you load a deck.

<!--@public autocue-stems-->
Stems already separated are read back, and new ones are kept for the decks. A Spotify track is streamed into memory
by [spotifyaudio](./spotifyaudio); nothing of it is written to disk.
<!--@/public-->

::: tip
Try a few tracks first. "few repeats: cues are less certain" in a track's header means: check that one.
:::

## Do I need a language model?

No. Choose under **⚙** how cues are placed:

| Choice | What you need | Typed instructions |
|---|---|---|
| **No model** | Nothing; nothing is sent anywhere, free | Not used; a ruleset dropdown takes their place |
| **OpenRouter** (default) | An OpenRouter key, pasted under ⚙ (kept in the keychain); pay per request, some models free | Followed |
| **Claude Code** | The Claude Code program on this computer, logged in; counts toward your Claude plan | Followed |

<figure class="shot"><img src="/img/autocue-nomodel.webp" alt="The Auto cues window with No model chosen under the gear button: the settings panel is open, and at the top of the window a ruleset dropdown sits where the instructions box otherwise is"><figcaption><b>No model</b>: the built-in rules place the cues, and the ruleset dropdown replaces the instructions box.</figcaption></figure>

A model is only needed to follow instructions you type, like *"drop cues one bar early"* or *"no fake drop"*. It
reads a text summary of the arrangement, never the audio. Each track is one small request; answers are saved, so
only new instructions (**Apply**) ask again. Layout and ruleset changes are always free. With OpenRouter, ⚙ shows
this session's cost. If the model fails, the track gets the rules' cues.

## The layout: hot cues and memory cues

**Layout** (next to ⚙) sets, per cue, its **hot cue pad** (A–H or none) and whether it is also a **memory cue**.
Useful on older CDJs that show only three or four pads: every CDJ has ten memory cues.

<figure class="shot"><img src="/img/autocue-layout.webp" alt="The Auto cues window with the Layout panel open: a preset dropdown and a table with a hot cue pad and a memory cue tick per cue, and below it the rules dropdown with the Intro cue, Build cues and Outro cue rules"><figcaption>The <b>Layout</b> panel: a pad and a memory cue tick per cue, presets above, the ruleset below.</figcaption></figure>

Presets: **Eight pads (A–H)** (default), **Eight pads + memory cues**, **Main four on A–D, the rest on E–H + memory
cues**, **Four pads (A–D) + memory cues**, **Three pads (A–C) + memory cues**, **Memory cues only**. A track holds ten
memory cues; what doesn't fit is left out.

## Rulesets: your own rules without a model

The lower half of **Layout** sets where the intro, build and outro cues go. The rules also apply to a model's cues.

| Ruleset | Intro cue | Build cues | Outro cue |
|---|---|---|---|
| **Arrangement** (default) | first bar with sound | where the build starts | where the last loud part ends |
| **Builds 8 bars before the drop** | first bar with sound | 8 bars before the drop | where the last loud part ends |
| **Builds 16 bars before the drop** | first bar with sound | 16 bars before the drop | where the last loud part ends |
| **Mix points** | first bar with drums | 16 bars before the drop | 32 bars before the end |
| **Long blends** | first bar with drums | 32 bars before the drop | 64 bars before the end |

You can also set each of the three rules by itself. A rule that doesn't fit a track (say, a build cue that would land
before the intro) leaves that cue where it was. The rules don't move drop, breakdown or fake drop cues: type an
instruction for a model, or move them by hand. Cues you moved by hand stay put when you change layout or rules.

## Settings

Everything here is also set in the window.

| Option | Default | What it does |
|---|---|---|
| `autocue` | `1` | `0` turns the mod off (restart). |
| `autocue_provider` | `openrouter` | `openrouter`, `claude` (Claude Code) or `none` (No model). |
| `autocue_model` | `anthropic/claude-haiku-5.5` | OpenRouter model id. |
| `autocue_claude_model` | `haiku` | Claude Code's model. |
| `autocue_stems` | `1` | `0`: three bands of the mix instead of stems (faster). |
| `autocue_pads` | `ABCDEFGH` | Pad per cue (intro … fake drop), `-` for none. |
| `autocue_memory` | `00000000` | Per cue, `1` also writes a memory cue. |
| `autocue_intro` | `sound` | `sound`, `drums` or `start`. |
| `autocue_build_bars` | `0` | `4`/`8`/`16`/`32` bars before the drop; `0`: where the build starts. |
| `autocue_outro_bars` | `0` | `16`/`32`/`64` bars before the end; `0`: where the last loud part ends. |

`autocue_parallel` (3) and `autocue_claude_path` are in [Every option](/guides/settings).

::: details How it works
- **Analyse** finds which bars repeat which, per stem (drums, bass, melody, vocals from betterstems' HTDemucs) or per
  band, and writes the arrangement out as a *sheet* (the **Sheet** button shows it). The rules or the model place the
  cues on that sheet; your ruleset then adjusts intro, build and outro.
- Stems are the slow part: a 3:43 track took about 21 s on an Apple Silicon Mac, 18.5 s of it separating. Stems
  separated before are reused; unticking *Listen to stems* skips separation.
- Analyses, model answers and your edits are kept in an `autocue` folder next to the config, so the window opens
  where you left it.
- Memory cues get the cue's name as comment; two cues on one spot give one memory cue.
:::
