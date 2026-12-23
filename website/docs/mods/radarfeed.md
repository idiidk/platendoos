# radarfeed

Injects your own ranked collection tracks into rekordbox's right-hand **Track Suggestion** panel (**Streaming Radar →
LIST**), so you can browse and load external recommendations directly from a controller (e.g. XDJ-XZ) without touching
your laptop or reloading XML mid-set. Works on both macOS and Windows.

<ModInfo name="radarfeed" group="Browsing and playing" />

## How to use

Configure either a local HTTP endpoint (`radarfeed_url`) or a JSON file (`radarfeed_file`) in Preferences, then open
the Track Suggestion panel and switch **Streaming Radar** to **LIST**. When a seed track is highlighted or playing,
`radarfeed` queries your source and populates the panel in your exact ranked order.

- **HTTP (`radarfeed_url`):** receives `GET ?id=<ContentID>&title=...&artist=...&path=...` and returns a JSON array of
  collection track IDs or file paths (or `{"tracks": [...]}` / `{"suggestions": [...]}` / `{"ids": [...]}`).
- **JSON file (`radarfeed_file`):** hot-reloads on save (defaults to `<config>/radar-suggestions.json`). Maps each seed
  track ID, file path, or `"*"` wildcard to an ordered array of collection track IDs or file paths.

## Settings

| Option | Default | What it does |
|---|---|---|
| `radarfeed` | `1` | `0` turns the mod off (applies live). |
| `radarfeed_url` | *(empty)* | Local HTTP URL queried for ranked suggestions (e.g. `http://127.0.0.1:8765/suggest`). |
| `radarfeed_file` | *(empty)* | Path to a JSON suggestions map (defaults to `<config>/radar-suggestions.json`). |
| `radarfeed_target` | `streaming` | `streaming` (Streaming Radar only) or `all` (also Collection Radar). |
| `radarfeed_timeout_ms` | `800` | HTTP request timeout in milliseconds (`50`–`5000`). |
| `radarfeed_log` | `0` | Log seed queries and injected track counts. |

::: details How it works
Patches `db::TrackSuggestion::search` (vtable slot 1 of `TrackSuggestion`), intercepting Streaming Radar's LIST mode
while leaving Collection Radar untouched. Returned track IDs and file paths are resolved via
`DatabaseIF::getRowDataTrack` / `isCollectionSong` and placed into rekordbox's `OwnedArray<RowDataTrack>` in exact rank
order, giving full metadata, cues, and controller load support.
:::
