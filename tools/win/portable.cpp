// rbportable.dll: a portable platendoos (a folder made by the patcher's "portable copy", see patcher/install_win.cpp)
// keeps everything it writes in its own data\ folder, so that a rekordbox installed on the PC it runs on keeps its
// own settings and library and never sees this one's.
//
// rekordbox finds its folders through shell32 (SHGetKnownFolderPath, SHGetFolderPathW, SHGetSpecialFolderPathW),
// which go by the Windows account and ignore environment variables, so setting APPDATA alone doesn't move them. This
// DLL is loaded into rekordbox by platendoos.exe before any of rekordbox's own code runs (before rbmods.dll, so the
// mods' folders move with it), and routes those functions for the folders an app keeps state in to data\:
//   AppData\Roaming, AppData\Local, AppData\LocalLow, ProgramData (the licence library's files), Documents, Music
//   and the profile folder itself. Temp goes there too (through TEMP / TMP, which Windows does read): rekordboxAgent
//   unpacks a few files into it at every start and leaves them. Every other folder (Desktop, Downloads...) is the PC's.
// rekordbox starts helper programs of its own (rekordboxAgent, which keeps its login and cloud state in
// AppData\Roaming\Pioneer\rekordboxAgent and which rekordbox reads too): a program started from the portable folder
// gets this DLL as well, the same way, so the two keep agreeing. Programs from elsewhere (Windows', the WebView2
// runtime's) and Chromium's child processes (--type=..., which get their folders from the agent) are left alone.
// The registry is the PC's: what the portable copy's programs would write where the PC's rekordbox registers itself
// (HKEY_CURRENT_USER\Software\Classes: rekordboxAgent claims the rekordboxagent:// links at every start, with its own
// path; ...\CurrentVersion\Run: starting at login) is refused, so those keep pointing at the PC's own rekordbox.
//
// It does nothing unless portable.txt is next to it (the patcher writes it): an ordinary install never loads it
// (platendoos.exe only does when portable.txt is there), and even loaded by hand it would change nothing. Nothing
// absolute is kept anywhere: data\ is found next to this DLL at every start, wherever the folder is now.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace {

std::wstring g_root;  // the portable folder (where platendoos.exe, this DLL and portable.txt are)
std::wstring g_data;  // its data\ folder
std::wstring g_self;  // this DLL
bool g_launcher = false;  // loaded into platendoos.exe itself (which explicitly injects its suspended rekordbox child)
// What couldn't be routed although the copy's promise rests on it ("": nothing). A portable copy that can't keep
// its folders apart doesn't run at all: it would open, and change, the PC's own rekordbox library and settings.
std::string g_unrouted;

// ---- a log in data\portable.log: which functions are routed, which programs got the DLL ----------------------

void logLine(const char* fmt, ...) {
    if (g_data.empty()) return;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(msg, sizeof msg - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    n = std::min(n, (int)sizeof msg - 2);
    wchar_t exe[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* name = exe;
    for (DWORD i = 0; i < len; i++)
        if (exe[i] == L'\\') name = exe + i + 1;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1300];
    int m = snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d %ls[%lu] %.*s\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                     t.wSecond, name, GetCurrentProcessId(), n, msg);
    HANDLE f = CreateFileW((g_data + L"\\portable.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(f, line, (DWORD)std::max(0, std::min(m, (int)sizeof line - 1)), &w, nullptr);
    CloseHandle(f);
}

std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

void makeDirs(const std::wstring& dir) {  // (CreateDirectoryW one level at a time: no SHCreateDirectory, it's shell32's)
    for (size_t i = 3; i <= dir.size(); i++)
        if (i == dir.size() || dir[i] == L'\\') CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
}

// Ends this program (rekordbox, or a helper it started) before any of its own code has run: the folders can't be
// kept apart here. platendoos.exe tries the same routing on itself first and says so in a message (rbportableCheck),
// so this is only reached where a helper's process differs from the launcher's.
void refuse() {
    logLine("not started: %s could not be routed, so this program would use the PC's own folders", g_unrouted.c_str());
    TerminateProcess(GetCurrentProcess(), 0x52425031);  // ("RBP1")
}

// ---- hooking a function of a Windows DLL ----------------------------------------------------------------------
// The function's first instructions (at least 5 bytes) are moved to a trampoline that then jumps back, and replaced
// by a jump to the hook (through a relay near the function: a rel32 jump reaches only +-2 GB). The hook calls the
// trampoline for the original. Only instructions that can be moved are moved (no relative jumps or calls among
// them); a RIP-relative operand gets its displacement adjusted. A function that starts otherwise isn't hooked: the
// log says so, and that function then answers as without the portable folder.

// The length of the x64 instruction at p (0: not one this can move); *ripDisp: the offset of a RIP-relative
// displacement in it (-1: none).
int insnLength(const uint8_t* p, int* ripDisp) {
    *ripDisp = -1;
    const uint8_t* s = p;
    bool opsize = false, rexW = false;
    for (;; p++) {  // prefixes
        uint8_t b = *p;
        if (b == 0x66) opsize = true;
        else if (b == 0x67 || b == 0xF2 || b == 0xF3 || b == 0xF0 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x64 || b == 0x65) continue;
        else break;
    }
    if ((*p & 0xF0) == 0x40) rexW = (*p & 8) != 0, p++;
    uint8_t op = *p++;
    bool modrm = false;
    int imm = 0;
    int iz = opsize ? 2 : 4;
    if (op == 0x0F) {
        uint8_t op2 = *p++;
        if (op2 >= 0x80 && op2 <= 0x8F) return 0;  // jcc rel32
        if (op2 == 0x38) modrm = true, p++;
        else if (op2 == 0x3A) modrm = true, p++, imm = 1;
        else if (op2 == 0x05 || op2 == 0x06 || op2 == 0x07 || op2 == 0x08 || op2 == 0x09 || op2 == 0x0B || (op2 >= 0x30 && op2 <= 0x37) ||
                 op2 == 0x77 || op2 == 0xA0 || op2 == 0xA1 || op2 == 0xA2 || op2 == 0xA8 || op2 == 0xA9 || op2 == 0xAA || (op2 >= 0xC8 && op2 <= 0xCF))
            modrm = false;
        else {
            modrm = true;
            if ((op2 >= 0x70 && op2 <= 0x73) || op2 == 0xA4 || op2 == 0xAC || op2 == 0xBA || op2 == 0xC2 || op2 == 0xC4 || op2 == 0xC5 || op2 == 0xC6) imm = 1;
        }
    } else if (op < 0x40) {
        int lo = op & 7;
        if ((op & 0xF0) <= 0x30 && lo <= 3) modrm = true;
        else if (lo == 4) imm = 1;
        else if (lo == 5) imm = iz;
        else return 0;  // (segment pushes, daa...: not in 64-bit code)
    } else if (op >= 0x50 && op <= 0x5F) {
    } else if (op == 0x63) modrm = true;
    else if (op == 0x68) imm = iz;
    else if (op == 0x69) modrm = true, imm = iz;
    else if (op == 0x6A) imm = 1;
    else if (op == 0x6B) modrm = true, imm = 1;
    else if (op == 0x80 || op == 0x83 || op == 0xC0 || op == 0xC1 || op == 0xC6) modrm = true, imm = 1;
    else if (op == 0x81 || op == 0xC7) modrm = true, imm = iz;
    else if (op >= 0x84 && op <= 0x8F) modrm = true;
    else if (op >= 0x90 && op <= 0x9F) {
    } else if (op == 0xA8) imm = 1;
    else if (op == 0xA9) imm = iz;
    else if (op >= 0xB0 && op <= 0xB7) imm = 1;
    else if (op >= 0xB8 && op <= 0xBF) imm = rexW ? 8 : iz;
    else if (op == 0xC9) {
    } else if (op >= 0xD0 && op <= 0xD3) modrm = true;
    else if (op >= 0xD8 && op <= 0xDF) modrm = true;
    else if (op == 0xF6 || op == 0xF7) {
        modrm = true;
        int reg = (*p >> 3) & 7;
        if (reg == 0 || reg == 1) imm = op == 0xF6 ? 1 : iz;
    } else if (op == 0xFE || op == 0xFF) {
        modrm = true;
        int reg = (*p >> 3) & 7;
        if (op == 0xFF && reg >= 2 && reg <= 5) return 0;  // call / jmp: the function would leave the moved code
    } else
        return 0;  // jumps, calls, returns, int3, moffs moves, VEX...: not moved
    if (modrm) {
        uint8_t m = *p++;
        int mod = m >> 6, rm = m & 7;
        if (mod != 3 && rm == 4) {
            uint8_t sib = *p++;
            if (mod == 0 && (sib & 7) == 5) p += 4;
        } else if (mod == 0 && rm == 5) {
            *ripDisp = (int)(p - s);
            p += 4;
        }
        if (mod == 1) p += 1;
        else if (mod == 2) p += 4;
    }
    p += imm;
    return (int)(p - s);
}

// Memory for relays and trampolines within +-2 GB of addr.
uint8_t* nearPage(uintptr_t addr) {
    struct Page { uintptr_t base; size_t used; };
    static Page pages[8];
    static int count;
    for (int i = 0; i < count; i++) {
        intptr_t d = (intptr_t)(pages[i].base - addr);
        if (d > -0x70000000LL && d < 0x70000000LL && pages[i].used + 64 <= 0x10000) {
            uint8_t* p = (uint8_t*)pages[i].base + pages[i].used;
            pages[i].used += 64;
            return p;
        }
    }
    if (count == 8) return nullptr;
    uintptr_t start = addr & ~(uintptr_t)0xFFFF;
    for (uintptr_t off = 0x10000; off < 0x70000000; off += 0x10000)
        for (int dir = 0; dir < 2; dir++) {
            uintptr_t a = dir ? start + off : start - off;
            if (void* m = VirtualAlloc((void*)a, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
                pages[count] = {(uintptr_t)m, 64};
                return (uint8_t*)pages[count++].base;
            }
        }
    return nullptr;
}

void putAbsJump(uint8_t* at, const void* to) {  // jmp [rip+0]; dq to
    at[0] = 0xFF, at[1] = 0x25;
    memset(at + 2, 0, 4);
    memcpy(at + 6, &to, 8);
}

// Routes fn to hook; *orig gets the trampoline that runs the original. False (and nothing changed) if it can't be.
bool hook(void* fn, void* hookFn, void** orig, const char* name) {
    uint8_t* p = (uint8_t*)fn;
    for (int follow = 0; p && follow < 4; follow++) {  // an import stub (kernel32's, jmp [kernelbase's]): its target
        if (p[0] == 0xE9) p += 5 + *(int32_t*)(p + 1);
        else if (p[0] == 0xEB) p += 2 + (int8_t)p[1];
        else if (p[0] == 0xFF && p[1] == 0x25) p = *(uint8_t**)(p + 6 + *(int32_t*)(p + 2));
        else if (p[0] == 0x48 && p[1] == 0xFF && p[2] == 0x25) p = *(uint8_t**)(p + 7 + *(int32_t*)(p + 3));
        else break;
    }
    int len = 0, rip[8], at[8], n = 0;
    while (len < 5) {
        int r, l = insnLength(p + len, &r);
        if (!l || n == 8) {
            logLine("%s: not routed (its first instructions can't be moved: %02x %02x %02x %02x %02x %02x)", name, p[0], p[1], p[2], p[3], p[4], p[5]);
            return false;
        }
        rip[n] = r, at[n] = len, n++;
        len += l;
    }
    if (len > 32) {
        logLine("%s: not routed (moved prologue too long: %d bytes)", name, len);
        return false;
    }
    uint8_t* stub = nearPage((uintptr_t)p);
    if (!stub) return logLine("%s: not routed (no memory near it)", name), false;
    uint8_t* relay = stub;
    uint8_t* tramp = stub + 16;
    putAbsJump(relay, hookFn);
    memcpy(tramp, p, len);
    for (int i = 0; i < n; i++) {
        if (rip[i] < 0) continue;
        int32_t d;
        memcpy(&d, tramp + at[i] + rip[i], 4);
        long long nd = (long long)d + (long long)(p - tramp);
        if (nd < INT32_MIN || nd > INT32_MAX) return logLine("%s: not routed (an operand out of reach)", name), false;
        d = (int32_t)nd;
        memcpy(tramp + at[i] + rip[i], &d, 4);
    }
    putAbsJump(tramp + len, p + len);
    FlushInstructionCache(GetCurrentProcess(), stub, 64);
    *orig = tramp;
    uint8_t code[32];
    code[0] = 0xE9;
    int32_t rel = (int32_t)(relay - (p + 5));
    memcpy(code + 1, &rel, 4);
    memset(code + 5, 0x90, len - 5);  // (nops for the rest of a moved instruction)
    DWORD old;
    if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &old)) return logLine("%s: not routed (can't write it)", name), false;
    memcpy(p, code, len);
    VirtualProtect(p, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, len);
    return true;
}

// ---- the folders ----------------------------------------------------------------------------------------------

// The portable folder for a known folder or CSIDL ("" when it isn't one that moves).
std::wstring redirected(const KNOWNFOLDERID* id, int csidl) {
    auto is = [&](const KNOWNFOLDERID& k, int c) { return id ? IsEqualGUID(*id, k) : csidl == c; };
    std::wstring sub;
    if (is(FOLDERID_RoamingAppData, CSIDL_APPDATA)) sub = L"\\AppData\\Roaming";
    else if (is(FOLDERID_LocalAppData, CSIDL_LOCAL_APPDATA)) sub = L"\\AppData\\Local";
    else if (id && IsEqualGUID(*id, FOLDERID_LocalAppDataLow)) sub = L"\\AppData\\LocalLow";
    else if (is(FOLDERID_ProgramData, CSIDL_COMMON_APPDATA)) sub = L"\\ProgramData";
    else if (is(FOLDERID_Documents, CSIDL_PERSONAL)) sub = L"\\Documents";
    else if (is(FOLDERID_Music, CSIDL_MYMUSIC)) sub = L"\\Music";
    else if (is(FOLDERID_Profile, CSIDL_PROFILE)) sub = L"";
    else return L"";
    std::wstring dir = g_data + sub;
    makeDirs(dir);
    return dir;
}

// A token other than none means another user's (or the default user's) folders: those are left as they are.
using KnownFolderPathFn = HRESULT(WINAPI*)(REFKNOWNFOLDERID, DWORD, HANDLE, PWSTR*);
using FolderPathWFn = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPWSTR);
using FolderPathAFn = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPSTR);
using SpecialFolderPathWFn = BOOL(WINAPI*)(HWND, LPWSTR, int, BOOL);
using SpecialFolderPathAFn = BOOL(WINAPI*)(HWND, LPSTR, int, BOOL);
KnownFolderPathFn o_knownFolderPath;
FolderPathWFn o_folderPathW;
FolderPathAFn o_folderPathA;
SpecialFolderPathWFn o_specialPathW;
SpecialFolderPathAFn o_specialPathA;

HRESULT WINAPI knownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE token, PWSTR* out) {
    if (!token && out)
        if (std::wstring d = redirected(&id, -1); !d.empty()) {
            size_t bytes = (d.size() + 1) * sizeof(wchar_t);
            *out = (PWSTR)CoTaskMemAlloc(bytes);
            if (!*out) return E_OUTOFMEMORY;
            memcpy(*out, d.c_str(), bytes);
            return S_OK;
        }
    return o_knownFolderPath(id, flags, token, out);
}
// Converts a redirected wide path to CP_ACP for the ANSI shell APIs, falling back to an 8.3 short path when
// CP_ACP is lossy or exceeds MAX_PATH; never falls through to the host PC's folder on failure.
bool toAnsiPath(const std::wstring& d, LPSTR out) {
    auto tryConvert = [&](const std::wstring& src) {
        BOOL lossy = FALSE;
        int n = WideCharToMultiByte(CP_ACP, 0, src.c_str(), -1, out, MAX_PATH, nullptr, &lossy);
        return n > 0 && !lossy;
    };
    if (d.size() < MAX_PATH && tryConvert(d)) return true;
    wchar_t shortBuf[MAX_PATH];
    DWORD sn = GetShortPathNameW(d.c_str(), shortBuf, MAX_PATH);
    if (sn > 0 && sn < MAX_PATH && tryConvert(std::wstring(shortBuf, sn))) return true;
    return false;
}

HRESULT WINAPI folderPathW(HWND w, int csidl, HANDLE token, DWORD flags, LPWSTR out) {
    if (!token && out)
        if (std::wstring d = redirected(nullptr, csidl & 0xFF); !d.empty()) {
            if (d.size() < MAX_PATH) {
                memcpy(out, d.c_str(), (d.size() + 1) * sizeof(wchar_t));
                return S_OK;
            }
            DWORD sn = GetShortPathNameW(d.c_str(), out, MAX_PATH);
            return (sn > 0 && sn < MAX_PATH) ? S_OK : E_FAIL;
        }
    return o_folderPathW(w, csidl, token, flags, out);
}
HRESULT WINAPI folderPathA(HWND w, int csidl, HANDLE token, DWORD flags, LPSTR out) {
    if (!token && out)
        if (std::wstring d = redirected(nullptr, csidl & 0xFF); !d.empty())
            return toAnsiPath(d, out) ? S_OK : E_FAIL;
    return o_folderPathA(w, csidl, token, flags, out);
}
BOOL WINAPI specialPathW(HWND w, LPWSTR out, int csidl, BOOL create) {
    if (out)
        if (std::wstring d = redirected(nullptr, csidl & 0xFF); !d.empty()) {
            if (d.size() < MAX_PATH) {
                memcpy(out, d.c_str(), (d.size() + 1) * sizeof(wchar_t));
                return TRUE;
            }
            DWORD sn = GetShortPathNameW(d.c_str(), out, MAX_PATH);
            return (sn > 0 && sn < MAX_PATH) ? TRUE : FALSE;
        }
    return o_specialPathW(w, out, csidl, create);
}
BOOL WINAPI specialPathA(HWND w, LPSTR out, int csidl, BOOL create) {
    if (out)
        if (std::wstring d = redirected(nullptr, csidl & 0xFF); !d.empty())
            return toAnsiPath(d, out) ? TRUE : FALSE;
    return o_specialPathA(w, out, csidl, create);
}

// Once per process, when shell32 is there: rekordbox imports it, rekordboxAgent loads it later (dllLoaded below).
// (GetProcAddress follows shell32's forwards, to windows.storage.dll on Windows 10 and 11: the code itself is hooked.)
void hookShell(HMODULE shell) {
    static bool done;
    if (done || !shell) return;
    done = true;
    struct { const char* name; void* hook; void** orig; } fns[] = {
        {"SHGetKnownFolderPath", (void*)&knownFolderPath, (void**)&o_knownFolderPath},
        {"SHGetFolderPathW", (void*)&folderPathW, (void**)&o_folderPathW},
        {"SHGetFolderPathA", (void*)&folderPathA, (void**)&o_folderPathA},
        {"SHGetSpecialFolderPathW", (void*)&specialPathW, (void**)&o_specialPathW},
        {"SHGetSpecialFolderPathA", (void*)&specialPathA, (void**)&o_specialPathA},
    };
    std::string routed;
    for (auto& f : fns) {
        void* p = (void*)GetProcAddress(shell, f.name);
        if (!p) continue;  // (this Windows has no such function: nothing can call it either)
        if (hook(p, f.hook, f.orig, f.name)) routed += std::string(routed.empty() ? "" : ", ") + f.name;
        else g_unrouted += std::string(g_unrouted.empty() ? "" : ", ") + f.name;
    }
    if (routed.empty() && g_unrouted.empty()) g_unrouted = "shell32's folder functions";
    logLine("folders routed to %s: %s", utf8(g_data).c_str(), routed.empty() ? "none" : routed.c_str());
}

// ---- helper programs ------------------------------------------------------------------------------------------

using CreateProcessInternalWFn = BOOL(WINAPI*)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD,
                                               LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION, PHANDLE);
CreateProcessInternalWFn o_createProcess;

// The program a CreateProcess call starts: its application name, else the command line probed space-by-space the
// way Windows' CreateProcessW does (so unquoted paths containing spaces still resolve). A bare name ("netstat",
// as rekordbox runs some of Windows' tools) is looked for next to the program that starts it; when it isn't there
// it is Windows' own, and "" is returned.
std::wstring resolveExe(std::wstring p) {
    if (p.empty()) return L"";
    if (p.find_first_of(L"\\/:") == std::wstring::npos) {
        wchar_t exe[MAX_PATH * 4];
        DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
        std::wstring dir(exe, n < MAX_PATH * 4 ? n : 0);
        p = dir.substr(0, dir.find_last_of(L'\\') + 1) + p;
    }
    wchar_t full[MAX_PATH * 4];
    DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 4, full, nullptr);
    if (n && n < MAX_PATH * 4) p.assign(full, n);
    auto isFile = [](const std::wstring& s) {
        DWORD a = GetFileAttributesW(s.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    };
    if (isFile(p)) return p;
    if (isFile(p + L".exe")) return p + L".exe";
    return L"";
}

std::wstring programOf(LPCWSTR app, LPCWSTR cmd) {
    if (app && *app) return resolveExe(app);
    if (!cmd) return L"";
    const wchar_t* c = cmd;
    while (*c == L' ' || *c == L'\t') c++;
    if (!*c) return L"";
    if (*c == L'"') {
        const wchar_t* e = wcschr(c + 1, L'"');
        return resolveExe(std::wstring(c + 1, e ? e : c + wcslen(c)));
    }
    // Unquoted command line: probe each whitespace-delimited prefix, as CreateProcessW does.
    for (const wchar_t* e = c;;) {
        while (*e && *e != L' ' && *e != L'\t') e++;
        if (e > c) {
            std::wstring hit = resolveExe(std::wstring(c, e));
            if (!hit.empty()) return hit;
        }
        if (!*e) break;
        while (*e == L' ' || *e == L'\t') e++;
        if (!*e) break;
    }
    return L"";
}

bool insidePortable(const std::wstring& path) {
    std::wstring root = g_root + L"\\";
    return path.size() > root.size() && CompareStringOrdinal(path.c_str(), (int)root.size(), root.c_str(), (int)root.size(), TRUE) == CSTR_EQUAL;
}

// This DLL into a process that was just made (suspended): its main thread loads it before the program's own code
// runs, as platendoos.exe does with rekordbox.
bool inject(HANDLE process, HANDLE thread) {
    BOOL wow = FALSE;
    if (IsWow64Process(process, &wow) && wow) return false;  // (a 32-bit program: a 64-bit DLL can't go in)
    size_t bytes = (g_self.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    auto loadLibrary = (PAPCFUNC)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    return remote && WriteProcessMemory(process, remote, g_self.c_str(), bytes, nullptr) && QueueUserAPC(loadLibrary, thread, (ULONG_PTR)remote);
}

BOOL WINAPI createProcess(HANDLE token, LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta, BOOL inherit,
                          DWORD flags, LPVOID env, LPCWSTR dir, LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi, PHANDLE newToken) {
    std::wstring prog = programOf(app, cmd);
    // platendoos.exe creates rekordbox.exe with CREATE_SUSPENDED and injects rbportable.dll + rbmods.dll itself;
    // skip auto-injection there so rbportable.dll is not queued twice.
    bool ours = !(g_launcher && (flags & CREATE_SUSPENDED)) && insidePortable(prog) && !(cmd && wcsstr(cmd, L" --type="));
    BOOL ok = o_createProcess(token, app, cmd, pa, ta, inherit, ours ? flags | CREATE_SUSPENDED : flags, env, dir, si, pi, newToken);
    if (ok && ours && pi) {
        bool in = inject(pi->hProcess, pi->hThread);
        logLine("%s %s", in ? "started with the portable folders:" : "started WITHOUT the portable folders:", utf8(prog).c_str());
        if (!(flags & CREATE_SUSPENDED)) ResumeThread(pi->hThread);
    }
    return ok;
}

void hookCreateProcess() {
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    void* p = kb ? (void*)GetProcAddress(kb, "CreateProcessInternalW") : nullptr;
    if (!p) p = (void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateProcessInternalW");  // (Windows 7)
    // (must be: rekordboxAgent keeps rekordbox's login and cloud state, in the PC's own folders without this)
    if (!p || !hook(p, (void*)&createProcess, (void**)&o_createProcess, "CreateProcessInternalW")) {
        logLine("helper programs it starts would keep the PC's folders (CreateProcessInternalW not routed)");
        g_unrouted += std::string(g_unrouted.empty() ? "" : ", ") + "CreateProcessInternalW";
    }
}

// ---- the registry ---------------------------------------------------------------------------------------------

using RegCreateKeyExWFn = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, REGSAM, const SECURITY_ATTRIBUTES*, PHKEY, LPDWORD);
using RegOpenKeyExWFn = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
using RegCreateKeyExAFn = LSTATUS(WINAPI*)(HKEY, LPCSTR, DWORD, LPSTR, DWORD, REGSAM, const SECURITY_ATTRIBUTES*, PHKEY, LPDWORD);
using RegOpenKeyExAFn = LSTATUS(WINAPI*)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
using NtQueryKeyFn = LONG(NTAPI*)(HANDLE, int, PVOID, ULONG, PULONG);
RegCreateKeyExWFn o_regCreateKey;
RegOpenKeyExWFn o_regOpenKey;
RegCreateKeyExAFn o_regCreateKeyA;
RegOpenKeyExAFn o_regOpenKeyA;
NtQueryKeyFn g_ntQueryKey;

bool startsFold(const wchar_t* s, size_t sLen, const wchar_t* prefix) {
    size_t n = wcslen(prefix);
    return sLen >= n && CompareStringOrdinal(s, (int)n, prefix, (int)n, TRUE) == CSTR_EQUAL;
}

bool guardedUserSub(const wchar_t* sub) {
    if (!sub) return false;
    while (*sub == L'\\') sub++;
    size_t len = wcslen(sub);
    if (startsFold(sub, len, L"Software\\Classes")) {
        size_t n = wcslen(L"Software\\Classes");
        if (len == n || sub[n] == L'\\') return true;
    }
    return startsFold(sub, len, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run");
}

// A key of the user's that registers programs with Windows (the PC's rekordbox's entries are there).
// Handles both predefined roots (HKEY_CLASSES_ROOT, HKEY_CURRENT_USER) and relative open HKEY handles
// (inspected via NtQueryKey(KeyNameInformation) so opening HKCU\Software then creating Classes\... cannot bypass).
bool guardedKey(HKEY root, LPCWSTR sub) {
    if (root == HKEY_CLASSES_ROOT) return true;  // (written through, to HKEY_CURRENT_USER\Software\Classes)
    if (root == HKEY_CURRENT_USER) return guardedUserSub(sub);
    // Predefined HKEYs have the sign-extended 0x80000000 bit pattern; real handles do not.
    if (!root || (((ULONG_PTR)root & 0xFFFFFFFF80000000ULL) == 0xFFFFFFFF80000000ULL)) return false;
    if (!g_ntQueryKey) return false;
    struct KeyNameInfo { ULONG NameLength; WCHAR Name[1]; };
    alignas(4) uint8_t buf[4096];
    ULONG needed = 0;
    if (g_ntQueryKey(root, 3 /* KeyNameInformation */, buf, sizeof buf, &needed) != 0) return false;
    auto* info = (const KeyNameInfo*)buf;
    std::wstring full(info->Name, info->NameLength / sizeof(wchar_t));
    if (sub && *sub) {
        while (*sub == L'\\') sub++;
        if (*sub) {
            if (!full.empty() && full.back() != L'\\') full += L'\\';
            full += sub;
        }
    }
    const wchar_t* userPrefix = L"\\REGISTRY\\USER\\";
    size_t upLen = wcslen(userPrefix);
    if (!startsFold(full.c_str(), full.size(), userPrefix)) return false;
    size_t sidStart = upLen;
    size_t slash = full.find(L'\\', sidStart);
    size_t sidLen = (slash == std::wstring::npos ? full.size() : slash) - sidStart;
    // HKCU\Software\Classes resolves to \REGISTRY\USER\<SID>_Classes in the kernel.
    const wchar_t* clsSuffix = L"_Classes";
    size_t csLen = wcslen(clsSuffix);
    if (sidLen >= csLen && CompareStringOrdinal(full.c_str() + sidStart + sidLen - csLen, (int)csLen, clsSuffix, (int)csLen, TRUE) == CSTR_EQUAL)
        return true;
    if (slash != std::wstring::npos && guardedUserSub(full.c_str() + slash + 1)) return true;
    return false;
}
const REGSAM kWrite = KEY_SET_VALUE | KEY_CREATE_SUB_KEY | DELETE | WRITE_DAC | WRITE_OWNER;

void saidNo(LPCWSTR sub) {
    static LONG count;
    if (InterlockedIncrement(&count) <= 20) logLine("registry: not written (it is the PC's): %s", utf8(sub ? sub : L"").c_str());
}

std::wstring wideFromAnsi(LPCSTR s) {
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w((size_t)n - 1, 0);
    MultiByteToWideChar(CP_ACP, 0, s, -1, w.data(), n - 1);
    return w;
}

LSTATUS WINAPI regCreateKey(HKEY root, LPCWSTR sub, DWORD reserved, LPWSTR cls, DWORD opts, REGSAM sam, const SECURITY_ATTRIBUTES* sa,
                            PHKEY out, LPDWORD disp) {
    if (guardedKey(root, sub)) {
        // (only reading: it may be opened, as when it already exists; else it isn't made)
        if (!(sam & kWrite)) {
            LSTATUS r = o_regOpenKey(root, sub, 0, sam, out);
            if (r == ERROR_SUCCESS && disp) *disp = REG_OPENED_EXISTING_KEY;
            return r;
        }
        saidNo(sub);
        return ERROR_ACCESS_DENIED;
    }
    return o_regCreateKey(root, sub, reserved, cls, opts, sam, sa, out, disp);
}
LSTATUS WINAPI regOpenKey(HKEY root, LPCWSTR sub, DWORD opts, REGSAM sam, PHKEY out) {
    if ((sam & kWrite) && guardedKey(root, sub)) {
        saidNo(sub);
        return ERROR_ACCESS_DENIED;
    }
    return o_regOpenKey(root, sub, opts, sam, out);
}
LSTATUS WINAPI regCreateKeyA(HKEY root, LPCSTR sub, DWORD reserved, LPSTR cls, DWORD opts, REGSAM sam, const SECURITY_ATTRIBUTES* sa,
                             PHKEY out, LPDWORD disp) {
    std::wstring wsub = wideFromAnsi(sub);
    if (guardedKey(root, sub ? wsub.c_str() : nullptr)) {
        if (!(sam & kWrite)) {
            LSTATUS r = o_regOpenKeyA(root, sub, 0, sam, out);
            if (r == ERROR_SUCCESS && disp) *disp = REG_OPENED_EXISTING_KEY;
            return r;
        }
        saidNo(wsub.c_str());
        return ERROR_ACCESS_DENIED;
    }
    return o_regCreateKeyA(root, sub, reserved, cls, opts, sam, sa, out, disp);
}
LSTATUS WINAPI regOpenKeyA(HKEY root, LPCSTR sub, DWORD opts, REGSAM sam, PHKEY out) {
    if (sam & kWrite) {
        std::wstring wsub = wideFromAnsi(sub);
        if (guardedKey(root, sub ? wsub.c_str() : nullptr)) {
            saidNo(wsub.c_str());
            return ERROR_ACCESS_DENIED;
        }
    }
    return o_regOpenKeyA(root, sub, opts, sam, out);
}

void hookRegistry() {
    g_ntQueryKey = (NtQueryKeyFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryKey");
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    if (!kb) kb = GetModuleHandleW(L"advapi32.dll");
    void* createW = kb ? (void*)GetProcAddress(kb, "RegCreateKeyExW") : nullptr;
    void* openW = kb ? (void*)GetProcAddress(kb, "RegOpenKeyExW") : nullptr;
    // (both or neither: the create hook opens through the original open)
    if (!createW || !openW || !hook(openW, (void*)&regOpenKey, (void**)&o_regOpenKey, "RegOpenKeyExW") ||
        !hook(createW, (void*)&regCreateKey, (void**)&o_regCreateKey, "RegCreateKeyExW"))
        logLine("registry: writes are not held back (RegOpenKeyExW / RegCreateKeyExW not routed)");
    void* createA = kb ? (void*)GetProcAddress(kb, "RegCreateKeyExA") : nullptr;
    void* openA = kb ? (void*)GetProcAddress(kb, "RegOpenKeyExA") : nullptr;
    if (!createA || !openA || !hook(openA, (void*)&regOpenKeyA, (void**)&o_regOpenKeyA, "RegOpenKeyExA") ||
        !hook(createA, (void*)&regCreateKeyA, (void**)&o_regCreateKeyA, "RegCreateKeyExA"))
        logLine("registry: ANSI writes are not held back (RegOpenKeyExA / RegCreateKeyExA not routed)");
}

// ---- a DLL loaded later (shell32 in rekordboxAgent) -----------------------------------------------------------

struct UnicodeStr { USHORT Length, MaximumLength; PWSTR Buffer; };
struct DllNotification { ULONG Flags; const UnicodeStr* FullDllName; const UnicodeStr* BaseDllName; PVOID DllBase; ULONG SizeOfImage; };
using LdrRegisterDllNotificationFn = LONG(NTAPI*)(ULONG, void(CALLBACK*)(ULONG, const DllNotification*, PVOID), PVOID, PVOID*);

void CALLBACK dllLoaded(ULONG reason, const DllNotification* d, PVOID) {
    if (reason != 1 || !d || !d->BaseDllName) return;  // 1: loaded
    const UnicodeStr* n = d->BaseDllName;
    if (CompareStringOrdinal(n->Buffer, n->Length / 2, L"shell32.dll", -1, TRUE) == CSTR_EQUAL) {
        hookShell((HMODULE)d->DllBase);
        if (!g_unrouted.empty()) refuse();
    }
}

void setEnv() {  // for what goes by the environment (Node's os.homedir(), %APPDATA% in a path): the same folders
    SetEnvironmentVariableW(L"APPDATA", (g_data + L"\\AppData\\Roaming").c_str());
    SetEnvironmentVariableW(L"LOCALAPPDATA", (g_data + L"\\AppData\\Local").c_str());
    SetEnvironmentVariableW(L"USERPROFILE", g_data.c_str());
    SetEnvironmentVariableW(L"ProgramData", (g_data + L"\\ProgramData").c_str());
    std::wstring temp = g_data + L"\\Temp";
    makeDirs(temp);
    SetEnvironmentVariableW(L"TEMP", temp.c_str());
    SetEnvironmentVariableW(L"TMP", temp.c_str());
}

void start(HMODULE self) {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(self, buf, MAX_PATH * 4);
    if (!n || n >= MAX_PATH * 4) return;
    g_self.assign(buf, n);
    g_root = g_self.substr(0, g_self.find_last_of(L'\\'));
    if (GetFileAttributesW((g_root + L"\\portable.txt").c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_root.clear();
        return;  // not a portable folder: nothing changes
    }
    // platendoos.exe itself (it sits in the portable folder; rekordbox and its helpers are in folders below it) only
    // asks whether the routing works here (rbportableCheck) and says so in a message; any other program stops.
    wchar_t exe[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
    std::wstring dir(exe, len < MAX_PATH * 4 ? len : 0);
    dir = dir.substr(0, dir.find_last_of(L'\\'));
    g_launcher = CompareStringOrdinal(dir.c_str(), (int)dir.size(), g_root.c_str(), (int)g_root.size(), TRUE) == CSTR_EQUAL;
    g_data = g_root + L"\\data";
    makeDirs(g_data);
    setEnv();
    hookCreateProcess();
    hookRegistry();
    if (HMODULE shell = GetModuleHandleW(L"shell32.dll")) hookShell(shell);
    else if (auto reg = (LdrRegisterDllNotificationFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification")) {
        static PVOID cookie;
        if (reg(0, dllLoaded, nullptr, &cookie) != 0) g_unrouted = "shell32 (loaded later, and Windows doesn't say when)";
    } else g_unrouted = "shell32 (loaded later, and Windows doesn't say when)";
    if (!g_unrouted.empty() && !g_launcher) refuse();
}

// Asks Windows for its folders the way programs do, through shell32's own entry points, and looks at the answers:
// first a folder that stays the PC's through each function (one that Windows only connects to its code at the first
// call is connected by that, and must still be routed after it), then every folder that moves. "" if all of them
// answer with the portable folder; else what didn't.
std::string tryFolders() {
    HMODULE shell = GetModuleHandleW(L"shell32.dll");
    if (!shell) shell = LoadLibraryW(L"shell32.dll");
    if (!shell) return "shell32";
    auto known = (KnownFolderPathFn)GetProcAddress(shell, "SHGetKnownFolderPath");
    auto pathW = (FolderPathWFn)GetProcAddress(shell, "SHGetFolderPathW");
    auto pathA = (FolderPathAFn)GetProcAddress(shell, "SHGetFolderPathA");
    auto specialW = (SpecialFolderPathWFn)GetProcAddress(shell, "SHGetSpecialFolderPathW");
    auto specialA = (SpecialFolderPathAFn)GetProcAddress(shell, "SHGetSpecialFolderPathA");
    auto inData = [](const std::wstring& p) {
        auto check = [](const std::wstring& s) {
            return s.size() >= g_data.size() && CompareStringOrdinal(s.c_str(), (int)g_data.size(), g_data.c_str(), (int)g_data.size(), TRUE) == CSTR_EQUAL;
        };
        if (check(p)) return true;
        wchar_t full[MAX_PATH * 4];
        DWORD n = GetLongPathNameW(p.c_str(), full, MAX_PATH * 4);
        return n > 0 && n < MAX_PATH * 4 && check(std::wstring(full, n));
    };
    auto fromA = [](const char* a) {
        wchar_t w[MAX_PATH * 2] = L"";
        MultiByteToWideChar(CP_ACP, 0, a, -1, w, MAX_PATH * 2);
        return std::wstring(w);
    };
    // (the portable folder as a program asking in the system's code page gets it: the same, unless its path has
    // characters that code page lacks, and then no such program could use either folder)
    char dataA[MAX_PATH * 2] = "";
    BOOL lossy = FALSE;
    WideCharToMultiByte(CP_ACP, 0, g_data.c_str(), -1, dataA, sizeof dataA, nullptr, &lossy);
    wchar_t w[MAX_PATH * 2];
    char a[MAX_PATH * 2];
    for (int pass = 0; pass < 2; pass++) {
        struct { const KNOWNFOLDERID* id; int csidl; } folders[] = {
            {&FOLDERID_RoamingAppData, CSIDL_APPDATA}, {&FOLDERID_LocalAppData, CSIDL_LOCAL_APPDATA}, {&FOLDERID_LocalAppDataLow, -1},
            {&FOLDERID_ProgramData, CSIDL_COMMON_APPDATA}, {&FOLDERID_Documents, CSIDL_PERSONAL}, {&FOLDERID_Music, CSIDL_MYMUSIC},
            {&FOLDERID_Profile, CSIDL_PROFILE}};
        if (pass == 0) {  // the PC's own Desktop, through each: only so that each has been called once
            PWSTR out = nullptr;
            if (known && SUCCEEDED(known(FOLDERID_Desktop, 0, nullptr, &out))) CoTaskMemFree(out);
            if (pathW) pathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, w);
            if (pathA) pathA(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, a);
            if (specialW) specialW(nullptr, w, CSIDL_DESKTOPDIRECTORY, FALSE);
            if (specialA) specialA(nullptr, a, CSIDL_DESKTOPDIRECTORY, FALSE);
            continue;
        }
        for (auto& f : folders) {
            PWSTR out = nullptr;
            if (known) {
                bool ok = SUCCEEDED(known(*f.id, 0, nullptr, &out)) && out && inData(out);
                if (out) CoTaskMemFree(out);
                if (!ok) return "SHGetKnownFolderPath";
            }
            if (f.csidl < 0) continue;
            if (pathW && !(SUCCEEDED(pathW(nullptr, f.csidl, nullptr, 0, w)) && inData(w))) return "SHGetFolderPathW";
            if (specialW && !(specialW(nullptr, w, f.csidl, FALSE) && inData(w))) return "SHGetSpecialFolderPathW";
            // On a lossy/non-ACP path, ANSI calls either return an 8.3 short path inside g_data or fail cleanly
            // (never falling through to the host PC's folder).
            if (pathA) {
                HRESULT hr = pathA(nullptr, f.csidl, nullptr, 0, a);
                if (SUCCEEDED(hr) ? !inData(fromA(a)) : !lossy) return "SHGetFolderPathA";
            }
            if (specialA) {
                BOOL ok = specialA(nullptr, a, f.csidl, FALSE);
                if (ok ? !inData(fromA(a)) : !lossy) return "SHGetSpecialFolderPathA";
            }
        }
    }
    return "";
}

}  // namespace

// The data folder of the portable copy this process runs from, or null (an ordinary install): for rbmods.dll
// (core/plat_win.cpp portableDir()).
extern "C" __declspec(dllexport) const wchar_t* rbportableDataDir() { return g_data.empty() ? nullptr : g_data.c_str(); }

// For platendoos.exe, which loads this DLL into itself before it starts rekordbox: null when the folders are routed
// in this process (Windows' code is the same in every process, so they will be in rekordbox too), else what isn't
// (the launcher then starts nothing). Not from DllMain: it calls into shell32.
extern "C" __declspec(dllexport) const wchar_t* rbportableCheck() {
    static std::wstring why;
    if (g_data.empty()) return L"portable.txt";
    std::string bad = !g_unrouted.empty() ? g_unrouted : tryFolders();
    if (bad.empty()) return nullptr;
    logLine("check: %s isn't routed to the portable folder on this Windows", bad.c_str());
    why.assign(bad.begin(), bad.end());
    return why.c_str();
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        start(self);
    }
    return TRUE;
}
