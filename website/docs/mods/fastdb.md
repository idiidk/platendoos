# fastdb <span class="pd-tag">mac</span>

Tunes rekordbox's encrypted SQLCipher `master.db` connection for much faster library browsing, searches and writes,
and fixes a 100% CPU spin on database lock contention.

<ModInfo name="fastdb" platform="mac" group="Browsing and playing" />

## Settings

| Option | Default | What it does |
|---|---|---|
| `fastdb` | `1` | `0` turns the mod off (restart). |
| `fastdb_cache_mb` | `64` | In-memory cache for decrypted `master.db` pages (MB; rekordbox default is 2 MB, restart). |
| `fastdb_sync_normal` | `1` | Uses `PRAGMA synchronous = NORMAL` to reduce fsync stalls while keeping rollback-journal backups safe (restart). |
| `fastdb_busy_ms` | `5000` | SQLite `busy_timeout` in milliseconds (restart). |
| `fastdb_busy_backoff` | `1` | Adds bounded millisecond backoff on `SQLITE_BUSY` in `SQLiteDB::execSql` instead of tight-spinning. |

::: details How it works
Because `master.db` is SQLCipher-encrypted (AES-256-CBC + HMAC-SHA512 per 4 KB page), SQLite's default 2 MB page cache
constantly evicts and re-decrypts pages on large collections. `fastdb` hooks `SQLiteDB::open` (`sqlite3_open`,
`sqlite3_open_v2`, `sqlite3_key`) to apply `PRAGMA cache_size`, `PRAGMA temp_store = MEMORY`, `PRAGMA synchronous =
NORMAL`, and `sqlite3_busy_timeout`, keeping `DELETE` journal mode so rekordbox's raw file backups remain consistent.
It also hooks `sqlite3_step` inside `SQLiteDB::execSql` to sleep 1–8 ms on `SQLITE_BUSY` instead of spinning at 100%
CPU while holding `SQLiteDB`'s lock.
:::
