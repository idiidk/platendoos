// spotifylog: rekordbox's Spotify log (Pioneer/rekordbox6/Spotify.log in rekordbox's log folder) is capped at 1 MB, and
// after every batch of lines StreamingLog trims it by reading the whole file and writing it out again: up to
// ~2 MB of disk writes a second while the library syncs. This trims it at most every 10 minutes instead (the file
// can grow a little past the cap in between).
// It also reads what the log gains (every 2 s, on a worker thread) for what the DJ should know (rbmod.h "needs
// attention"): Spotify's streaming limit (DOWNLOAD_ERROR_RATE_LIMITED: no new Spotify track for a while) and
// "Play token lost" (the account plays on another device, Spotify stops playback here).
//   config: spotifylog=0 to disable
#include "../core/rbmod.h"
#include <atomic>
#include <stdio.h>
#include <string.h>
#include <time.h>

using namespace rbm;

static volatile bool g_on = true;

// StreamingLog's own thread.
extern "C" void rbm_hook_log_trim(const void* file, int64_t maxSize) {
    static double trimmedAt = -1e9;
    if (g_on && now() - trimmedAt < 600) return;
    trimmedAt = now();
    RBM_ORIG(log_trim, void (*)(const void*, int64_t))(file, maxSize);
}

// ---- what the DJ should know ----------------------------------------------------------------------

namespace {  // file-local

std::string logPath() {
#ifdef _WIN32
    return plat::utf8(plat::fsPath(plat::configDir()).parent_path() / "Pioneer" / "rekordbox6" / "Spotify.log");
#else
    return plat::homeDir() + "/Library/Logs/Pioneer/rekordbox6/Spotify.log";
#endif
}

// "17 Nov 2026 5:21:20pm" (local time), 0 if the line doesn't start like that.
time_t lineTime(const char* s) {
    int d, y, h, m, sec;
    char mon[4] = "", ap[3] = "";
    if (sscanf(s, "%d %3s %d %d:%d:%d%2s", &d, mon, &y, &h, &m, &sec, ap) != 7) return 0;
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* p = strstr(months, mon);
    if (!p || strlen(mon) != 3) return 0;
    struct tm tm = {};
    tm.tm_mday = d, tm.tm_mon = (int)(p - months) / 3, tm.tm_year = y - 1900;
    tm.tm_hour = h % 12 + (ap[0] == 'p' || ap[0] == 'P' ? 12 : 0), tm.tm_min = m, tm.tm_sec = sec, tm.tm_isdst = -1;
    return mktime(&tm);
}

// An item raised from a log line lasts from the line's time on (lines are read again after rekordbox trims the file:
// an old one then counts for what is left of its time, or not at all).
void raiseFrom(time_t at, const char* key, attention::Level level, const char* text, const std::string& todo, double seconds) {
    double left = (at ? (double)(at - time(nullptr)) : 0) + seconds;
    if (left > 1) attention::raise(key, level, text, todo, left);
}

void readLine(const std::string& line) {
    time_t at = lineTime(line.c_str());
    size_t r = line.find("remainingSec=");
    if (line.find("DOWNLOAD_ERROR_RATE_LIMITED") != std::string::npos && r != std::string::npos) {
        int sec = atoi(line.c_str() + r + 13);
        // remainingSec=0 again and again is also what a Spotify client that never connected answers (a restart helps)
        raiseFrom(at, "spotify.limit", attention::Warn, "Spotify refuses new tracks for now (its streaming limit)",
                  sec > 0 ? "They load again in about " + std::to_string(sec) + " s. Tracks already loaded keep playing."
                          : "Wait a minute. If it lasts, restart rekordbox.",
                  sec > 0 ? sec + 5 : 60);
    } else if (line.find("Play token lost") != std::string::npos) {
        raiseFrom(at, "spotify.token", attention::Problem, "Spotify stopped playback here: the account plays on another device",
                  "Stop Spotify on the other device (one at a time per account), then load the track again.", 300);
    }
}

std::atomic<bool> g_reading{false};
long g_pos = -1;  // (the reader's: one at a time)

// What the log gained since the last read. The first read starts at its end: what was before is old news.
void readLog() {
    FILE* f = plat::openFile(logPath(), "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (g_pos < 0) g_pos = size;
    if (size < g_pos) g_pos = size > 16384 ? size - 16384 : 0;  // trimmed: rekordbox wrote its end out again
    if (size - g_pos > (1 << 20)) g_pos = size - (1 << 20);
    std::string text;
    if (size > g_pos) {
        text.resize(size - g_pos);
        fseek(f, g_pos, SEEK_SET);
        text.resize(fread(&text[0], 1, text.size(), f));
    }
    fclose(f);
    size_t end = text.rfind('\n');
    if (end == std::string::npos) return;  // no whole line yet
    g_pos += (long)end + 1;
    for (size_t at = 0; at < end;) {
        size_t nl = text.find('\n', at);
        if (nl - at > 40) readLine(text.substr(at, nl - at));
        at = nl + 1;
    }
}

void tick() {
    static double readAt;
    if (now() - readAt < 2 || g_reading.exchange(true)) return;
    readAt = now();
    plat::background([] {
        readLog();
        g_reading = false;
    });
}

}  // namespace

RBM_MOD({.name = "spotifylog", .tick = tick, .enabled = &g_on,
         .title = "Spotify log",
         .about = "Stops rekordbox from rewriting its Spotify log file several times a second, and reads it for what needs attention (Spotify's streaming limit, playback taken over by another device).",
         .area = "spotify", .order = 80, .live = true});
