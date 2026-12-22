// fastdb: tunes rekordbox's SQLCipher master.db connection and fixes SQLiteDB::execSql's SQLITE_BUSY spin-loop.
//
// 1. MasterDB opens master.db via SQLiteDB::open -> sqlite3_open + sqlite3_key with zero PRAGMAs (unlike
//    DevSQLiteDB and CloudAgentAPI). Because master.db is SQLCipher-encrypted (AES-256-CBC + HMAC-SHA512 per
//    4 KB page), SQLite's default 2 MB page cache (cache_size = -2000) thrashes on large libraries and
//    re-decrypts pages from disk, temp B-trees spill to disk, synchronous = FULL issues extra F_FULLFSYNC
//    barriers, and no sqlite3_busy_timeout is configured. We keep DELETE journal mode (no -wal sidecar) so
//    rekordbox's raw-file DatabaseMediator::backupToLocal copyFileTo remains 100% consistent.
// 2. SQLiteDB::execSql (423 DAO callers) loops directly back to sqlite3_step when it returns SQLITE_BUSY (5)
//    with zero delay while holding SQLiteDB's CriticalSection: a 100% CPU spin on lock contention. We set
//    sqlite3_busy_timeout on open and add bounded millisecond backoff on SQLITE_BUSY returns in execSql.
//   config: fastdb=0 to disable; fastdb_cache_mb=64; fastdb_sync_normal=1; fastdb_busy_ms=5000;
//           fastdb_busy_backoff=1
#include "../core/rbmod.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

using namespace rbm;

namespace opt {
const Setting cacheMb{"fastdb_cache_mb", 64, {.label = "SQLite page cache for master.db", .help = "In-memory cache for decrypted master.db pages (rekordbox default: 2 MB).", .unit = "MB", .min = 2, .max = 512, .step = 8, .restart = true}};
const Setting syncNormal{"fastdb_sync_normal", true, {.label = "Faster database writes (synchronous = NORMAL)", .help = "Reduces fsync stalls while keeping rollback-journal backups safe.", .restart = true}};
const Setting busyMs{"fastdb_busy_ms", 5000, {.label = "SQLite busy timeout", .unit = "ms", .min = 0, .max = 30000, .step = 500, .restart = true, .advanced = true}};
const Setting busyBackoff{"fastdb_busy_backoff", true, {.label = "Back off on SQLITE_BUSY instead of spinning"}};
}  // namespace opt

static volatile bool g_on = true;
static volatile bool g_busyBackoff = true;
static std::atomic<int> g_tuned{0};
static std::atomic<long> g_busyHits{0};

#ifndef _WIN32
static const Addr A_sqliteExec{"stub:_sqlite3_exec"};
static const Addr A_sqliteBusyTimeout{"stub:_sqlite3_busy_timeout"};

namespace {

using SqliteExecFn = int (*)(void*, const char*, void*, void*, char**);
using SqliteBusyFn = int (*)(void*, int);

void setBusyTimeout(void* db) {
    if (!db || !g_on || !A_sqliteBusyTimeout) return;
    int ms = std::max(0, std::min(opt::busyMs.integer(), 30000));
    if (ms > 0) at<SqliteBusyFn>(A_sqliteBusyTimeout)(db, ms);
}

void tuneEncryptedDb(void* db) {
    if (!db || !g_on || !A_sqliteExec) return;
    setBusyTimeout(db);
    auto exec = at<SqliteExecFn>(A_sqliteExec);
    int cacheMb = std::max(2, std::min(opt::cacheMb.integer(), 512));
    bool syncNorm = opt::syncNormal.on();
    char sql[256];
    snprintf(sql, sizeof(sql),
             "PRAGMA cache_size = -%d; PRAGMA temp_store = MEMORY;%s",
             cacheMb * 1024,
             syncNorm ? " PRAGMA synchronous = NORMAL;" : "");
    int rc = exec(db, sql, nullptr, nullptr, nullptr);
    int n = g_tuned.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1) {
        logf("fastdb: tuned SQLCipher DB (cache=%d MB, temp_store=MEMORY%s, busy_timeout=%d ms, rc=%d)",
             cacheMb, syncNorm ? ", synchronous=NORMAL" : "",
             std::max(0, std::min(opt::busyMs.integer(), 30000)), rc);
    }
}

}  // namespace
#endif

// windows-optional: sqlite_open_v2 sqlite_open sqlite_key sqlite_step
extern "C" int rbm_hook_sqlite_open_v2(const char* filename, void** ppDb, int flags, const char* zVfs) {
    int rc = RBM_ORIG(sqlite_open_v2, int (*)(const char*, void**, int, const char*))(filename, ppDb, flags, zVfs);
#ifndef _WIN32
    if (rc == 0 && ppDb && *ppDb) setBusyTimeout(*ppDb);
#endif
    return rc;
}

extern "C" int rbm_hook_sqlite_open(const char* filename, void** ppDb) {
    int rc = RBM_ORIG(sqlite_open, int (*)(const char*, void**))(filename, ppDb);
#ifndef _WIN32
    if (rc == 0 && ppDb && *ppDb) setBusyTimeout(*ppDb);
#endif
    return rc;
}

extern "C" int rbm_hook_sqlite_key(void* db, const void* key, int nKey) {
    int rc = RBM_ORIG(sqlite_key, int (*)(void*, const void*, int))(db, key, nKey);
#ifndef _WIN32
    if (rc == 0 && db) tuneEncryptedDb(db);
#endif
    return rc;
}

extern "C" int rbm_hook_sqlite_step(void* stmt) {
    int rc = RBM_ORIG(sqlite_step, int (*)(void*))(stmt);
    static thread_local int t_busyStreak = 0;
    if (rc == 5 && g_on && g_busyBackoff) {  // SQLITE_BUSY
        int s = ++t_busyStreak;
        g_busyHits.fetch_add(1, std::memory_order_relaxed);
        int ms = 1 << std::min(3, s - 1);  // 1, 2, 4, 8 ms capped
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    } else {
        t_busyStreak = 0;
    }
    return rc;
}

static void tick() {
    g_busyBackoff = opt::busyBackoff.on();
    static long lastLogged = 0;
    long hits = g_busyHits.load(std::memory_order_relaxed);
    if (hits != lastLogged && hits > 0) {
        lastLogged = hits;
        logf("fastdb: avoided %ld SQLITE_BUSY spin iteration(s)", hits);
    }
}

RBM_MOD({.name = "fastdb", .tick = tick, .enabled = &g_on,
         .title = "Faster library database",
         .about = "Gives master.db a 64 MB decrypted page cache, memory temp tables, faster writes, and fixes SQLITE_BUSY CPU spins.",
         .area = "speed", .order = 25, .untested = "win"});
