# radarfeed <span class="pd-tag">mac</span>

Injects your own ranked collection tracks into rekordbox's right-hand **Track Suggestion** panel (**Streaming Radar →
LIST**), so you can browse and load external recommendations directly from a controller (e.g. XDJ-XZ) without touching
your laptop or reloading XML mid-set.

<ModInfo name="radarfeed" platform="mac" group="Browsing and playing" />

## How to use

Configure either a local HTTP endpoint (`radarfeed_url`) or a JSON file (`radarfeed_file`) in Preferences, then open
the Track Suggestion panel and switch **Streaming Radar** to **LIST**. When a seed track is highlighted or playing,
`radarfeed` queries your source and populates the panel in your exact ranked order.

- **HTTP (`radarfeed_url`):** receives `?path=...&title=...&artist=...&bpm=...&key=...&limit=...` and returns JSON.
- **JSON file (`radarfeed_file`):** hot-reloads on save. Accepts an array of collection file paths/titles, or an object
  mapping `"<seed path or title>"` (plus `"default"` fallback) to an array of paths/titles.

## Settings

| Option | Default | What it does |
|---|---|---|
| `radarfeed` | `1` | `0` turns the mod off (applies live). |
| `radarfeed_url` | *(empty)* | Local HTTP URL queried for ranked suggestions (e.g. `http://127.0.0.1:8765/suggest`). |
| `radarfeed_file` | *(empty)* | Path to a JSON suggestions file (reloads on save when no URL is set). |
| `radarfeed_max` | `40` | Maximum suggestions returned (`5`–`200`). |
| `radarfeed_timeout_ms` | `250` | HTTP request timeout in milliseconds (`50`–`2000`). |

::: details How it works
Patches `db::TrackSuggestion::search` (vtable slot 1 of `TrackSuggestion`), intercepting Streaming Radar's LIST mode
while leaving Collection Radar untouched. Returned paths/titles are resolved against `master.db` so rekordbox displays
real collection rows with full metadata, cues, and controller load support.
:::
