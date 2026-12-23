# tidyui <span class="pd-tag">mac</span>

A calmer rekordbox header: hides the **Free Plus** plan button in the top right, suppresses the floating
advertisement banner, and silences trial and upgrade pop-ups.

<ModInfo name="tidyui" platform="mac" group="Browsing and playing" />

## How to use

Nothing to do: all three are hidden as soon as the mod is on. Toggle `tidyui_plan` live in Preferences to show or
hide the header button without restarting; My Page remains accessible from the menu bar. Purely visual — no
licensing or feature checks are touched.

## Settings

| Option | Default | What it does |
|---|---|---|
| `tidyui` | `1` | `0` turns the mod off (applies live). |
| `tidyui_plan` | `1` | `0`: show the plan / Free Plus button in the header (applies live). |
| `tidyui_ads` | `1` | `0`: keep the floating advertisement banner (applies live). |
| `tidyui_nags` | `1` | `0`: keep trial and plan-upgrade pop-up dialogs. |

::: details How it works
The mod watches rekordbox's subscription header refresh and sets the plan button's visibility to hidden whenever
`tidyui_plan=1`, restoring it right away if switched off. Initialization of the floating advertisement banner and
trial expiration dialogs are skipped before they appear.
:::
