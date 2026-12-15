# Caches and external drives

[stemcache](/mods/stemcache) keeps the separated stems of your local tracks on disk, so a track you've had on a deck
before has its stems at once. (Spotify tracks' stems stay in memory; Spotify audio is never written to disk.)
[artcache](/mods/artcache) keeps cover art in memory.

## Where the cache is

| macOS | Windows |
|---|---|
| `~/Library/Caches/rekordbox-mods/stems` | `%LOCALAPPDATA%\rekordbox-mods\cache\stems` |

About 35 MB per 5-minute track. Above `stemcache_max_gb` (10 GB) the least recently used stems are deleted; `0` means
no limit. Nothing new is stored while the disk has less than 5 GB free (`stemcache_min_free_gb`).

The patcher's *Uninstall* leaves the cache alone: delete the folder to free the space.

## Using an external drive

Set the folder in the config:

```ini
stemcache_dir=/Volumes/MyStick/stems
```

(Windows: for example `stemcache_dir=E:\platendoos-cache\stems`.)

New stems are first kept on the internal disk (up to `stemcache_staging_gb`, 4 GB) and moved to the drive in the
background, only while nothing reads from it. Leave room for that on the internal disk.

::: tip Use an SSD in a USB case
A cheap USB stick reads fast but chokes when it reads and writes at once. platendoos works around that, but a slow
stick stays slow.
:::

**Unplugged?** Nothing new moves to it; what waits on the internal disk stays, is still used, and moves once it's
back. A stick that hangs needs a replug; rekordbox itself keeps going.

::: details How writes give way to reads
- New stems go to `stems-staging` in the mods' cache folder first and are used from there until moved.
- One writer moves them a piece (at most 1 MB) at a time, never while a deck or an analysis reads from the drive or
  a deck loads.
- A drive that once took half a second for a piece counts as slow for 30 minutes; while a deck plays nothing is
  written to it. The log says `slowdrive: ...`.
- When a long set fills the staging, stem chunks are left out and separated again next time.
:::

## Options

| Option | Default | What it does |
|---|---|---|
| `stemcache_dir` | *(cache folder)/stems* | Where the stems go. |
| `stemcache_max_gb` | `10` | Size limit (`0` = none). |
| `stemcache_staging` | `auto` | Stage on the internal disk: `auto` for an external drive, `1` always, `0` never. |
| `stemcache_staging_gb` | `4` | How much may wait on the internal disk. |
| `stemcache_min_free_gb` | `5` | Store nothing new below this much free space. |
