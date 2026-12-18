// platendoos.exe: starts rekordbox with the mods. rekordbox's own files are never changed: rekordbox.exe is
// started suspended and loads rbmods.dll (next to this launcher) on its main thread before any of its own code
// runs (an APC, which runs once the loader has set the process up). Arguments are passed on to rekordbox.
//   platendoos.exe [--rekordbox <path to rekordbox.exe>] [rekordbox's arguments]
// Without --rekordbox: the one named in rekordbox.txt next to platendoos.exe (written by the patcher when the install
// was made from another rekordbox than the newest), else the newest C:\Program Files\rekordbox\rekordbox *\rekordbox.exe.
// A portable copy (the patcher's "portable copy": portable.txt next to this launcher) starts its own rekordbox\
// instead, and loads rbportable.dll first, which keeps everything rekordbox, its helpers and the mods write in the
// copy's data\ folder (tools/win/portable.cpp). Without portable.txt neither happens.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include "../../core/portable_paths.h"
#include <filesystem>
#include <string>
#include <vector>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

namespace fs = std::filesystem;

static void fail(const std::wstring& what) {
    MessageBoxW(nullptr, what.c_str(), L"platendoos", MB_ICONERROR);
    ExitProcess(1);
}

// Whether folder name a is a newer version than b: runs of digits compare as numbers ("rekordbox 7.2.19" is newer
// than "rekordbox 7.2.9", which as text it is not).
static bool newerName(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (iswdigit(a[i]) && iswdigit(b[j])) {
            unsigned long long x = 0, y = 0;
            while (i < a.size() && iswdigit(a[i])) x = x * 10 + (a[i++] - L'0');
            while (j < b.size() && iswdigit(b[j])) y = y * 10 + (b[j++] - L'0');
            if (x != y) return x > y;
        } else {
            if (a[i] != b[j]) return a[i] > b[j];
            i++, j++;
        }
    }
    return a.size() - i > b.size() - j;
}

static fs::path findRekordbox() {
    fs::path best;
    std::error_code ec;
    for (const wchar_t* root : {L"C:\\Program Files\\rekordbox", L"C:\\Program Files\\Pioneer\\rekordbox"}) {
        for (auto& d : fs::directory_iterator(root, ec)) {
            fs::path exe = d.path() / L"rekordbox.exe";
            if (fs::exists(exe, ec) && (best.empty() || newerName(d.path().filename().wstring(), best.parent_path().filename().wstring()))) best = exe;
        }
    }
    return best;
}

// One argument in the form CommandLineToArgvW (and the C runtime) takes apart again: backslashes in front of a quote,
// and at the end, are doubled ("C:\My Music\" would otherwise swallow its closing quote).
static std::wstring quote(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    for (size_t i = 0;; i++) {
        size_t slashes = 0;
        while (i < a.size() && a[i] == L'\\') i++, slashes++;
        if (i == a.size()) { q.append(slashes * 2, L'\\'); break; }
        if (a[i] == L'"') q.append(slashes * 2 + 1, L'\\');
        else q.append(slashes, L'\\');
        q += a[i];
    }
    return q + L"\"";
}

// Checks whether another rekordbox.exe or rekordboxAgent.exe outside portableRoot is currently running.
// Returns the process name if found, else "".
static std::wstring otherRekordboxRunning(const fs::path& portableRoot) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return L"";
    std::wstring root = portableRoot.wstring();
    if (!root.empty() && root.back() != L'\\') root += L'\\';
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    std::wstring found;
    if (Process32FirstW(snap, &pe)) {
        do {
            bool isRb = _wcsicmp(pe.szExeFile, L"rekordbox.exe") == 0;
            bool isAgent = _wcsicmp(pe.szExeFile, L"rekordboxAgent.exe") == 0;
            if (!isRb && !isAgent) continue;
            HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            bool outside = true;
            if (proc) {
                wchar_t path[MAX_PATH * 4];
                DWORD len = (DWORD)std::size(path);
                if (QueryFullProcessImageNameW(proc, 0, path, &len)) {
                    if (len > root.size() && CompareStringOrdinal(path, (int)root.size(), root.c_str(), (int)root.size(), TRUE) == CSTR_EQUAL)
                        outside = false;
                }
                CloseHandle(proc);
            }
            if (outside) {
                found = pe.szExeFile;
                if (isRb) break;  // prefer reporting rekordbox.exe if both are running
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    wchar_t self[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, self, MAX_PATH * 4);
    fs::path here = fs::path(self).parent_path();
    fs::path dll = here / L"rbmods.dll";
    fs::path exe;
    std::wstring args;
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--rekordbox") && i + 1 < argc) exe = argv[++i];
        else args += L" " + quote(argv[i]);
    }
    std::error_code ec;
    bool portable = fs::exists(here / L"portable.txt", ec);
    std::vector<fs::path> dlls{dll};
    if (portable) {
        // (its own copy of rekordbox, never the PC's: that one's version may not match the copy's table, or be missing)
        if (exe.empty()) exe = here / L"rekordbox" / L"rekordbox.exe";
        if (!fs::exists(exe, ec)) fail(L"This portable platendoos has no rekordbox in it (rekordbox\\rekordbox.exe). Make the portable copy again with the patcher.");
        if (!fs::exists(here / L"rbportable.dll", ec)) fail(L"rbportable.dll is missing next to platendoos.exe. Make the portable copy again with the patcher.");
        dlls.insert(dlls.begin(), here / L"rbportable.dll");  // first: rbmods.dll's own folders move with it
        // This PC's own settings folder, for the settings of the rekordbox installed here (computerSettings below).
        // Queried via SHGetKnownFolderPath BEFORE loading rbportable.dll (which hooks shell32): unlike APPDATA,
        // SHGetKnownFolderPath ignores inherited environment variables from plat::restartApp().
        fs::path ownSettings;
        {
            PWSTR roaming = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) && roaming)
                ownSettings = fs::path(roaming) / L"Pioneer";
            if (roaming) CoTaskMemFree(roaming);
        }
        // Tried here first, in this process: rbportable.dll routes Windows' folder functions by changing their first
        // instructions, and a Windows whose functions start in a way it can't change would leave rekordbox in the
        // PC's own folders, with the PC's own library. Then nothing is started. (Windows' code is the same in every
        // process, so what works here works in rekordbox.)
        HMODULE rbp = LoadLibraryW((here / L"rbportable.dll").c_str());
        auto check = rbp ? (const wchar_t* (*)())GetProcAddress(rbp, "rbportableCheck") : nullptr;
        const wchar_t* why = check ? check() : L"rbportable.dll";
        if (why)
            fail(L"This portable platendoos can't keep its settings apart from this PC's on this Windows (" + std::wstring(why) +
                 L" couldn't be routed to its own folder), so it didn't start rekordbox: it would have used this PC's own "
                 L"rekordbox library and settings.\n\nNothing on this PC was changed. data\\portable.log in the portable folder has the details.");
        // (rbportable.dll sets these too, for its helpers; here for anything in rekordbox that reads them before it is loaded)
        fs::path data = here / L"data";
        SetEnvironmentVariableW(L"APPDATA", (data / L"AppData" / L"Roaming").c_str());
        SetEnvironmentVariableW(L"LOCALAPPDATA", (data / L"AppData" / L"Local").c_str());
        SetEnvironmentVariableW(L"USERPROFILE", data.c_str());
        SetEnvironmentVariableW(L"ProgramData", (data / L"ProgramData").c_str());
        fs::create_directories(data / L"Temp", ec);
        SetEnvironmentVariableW(L"TEMP", (data / L"Temp").c_str());
        SetEnvironmentVariableW(L"TMP", (data / L"Temp").c_str());
        // (rekordbox's settings name where the copy was at its first start: changed if it has moved since)
        rbm::portable::followMove(data, rbm::portable::kWindows);
        // (a stick with a Mac copy too, logged in there and not here: one login for the stick)
        rbm::portable::shareLogin(data, rbm::portable::kWindows, rbm::portable::kMac);
        // (rekordbox's first start would ask for an administrator to set up the PC's licence store, which a copy
        // doesn't use: it has its own in data\ProgramData, made by rekordbox itself; docs/windows.md "A portable copy")
        rbm::portable::firstStartDone(data, rbm::portable::kWindows);
        // (the audio device and the window's place are this PC's: its own set, or the one of the rekordbox installed
        // here, whose settings are in the PC's own AppData: ownSettings, read at the top)
        rbm::portable::computerSettings(rbm::portable::ownSettings(ownSettings), data, rbm::portable::kWindows, rbm::portable::thisComputer());
        if (std::wstring other = otherRekordboxRunning(here); !other.empty()) {
            int ans = MessageBoxW(
                nullptr,
                (L"Another " + other + L" outside this portable folder is already running on this PC.\n\n"
                 L"Running two copies at once can cause login, cloud or rekordboxAgent communication errors. "
                 L"Quit the other rekordbox (and rekordboxAgent in Task Manager) first, then try again.\n\n"
                 L"Click OK to start anyway, or Cancel to stop.").c_str(),
                L"platendoos", MB_ICONWARNING | MB_OKCANCEL | MB_DEFBUTTON2);
            if (ans != IDOK) return 0;
        }
    }
    // (an install made from another rekordbox than the newest one names it in rekordbox.txt: the patcher's choice)
    if (exe.empty()) {
        std::ifstream named(here / L"rekordbox.txt", std::ios::binary);
        std::string line;
        if (named && std::getline(named, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            int n = MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)line.size(), nullptr, 0);
            std::wstring w(n, 0);
            MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)line.size(), w.data(), n);
            if (n && fs::exists(w, ec)) exe = w;  // (gone since, e.g. rekordbox updated: the newest one)
        }
    }
    if (exe.empty()) exe = findRekordbox();
    if (exe.empty()) fail(L"rekordbox wasn't found in C:\\Program Files\\rekordbox. Start platendoos.exe with --rekordbox <path to rekordbox.exe>.");
    if (!fs::exists(dll)) fail(L"rbmods.dll is missing next to platendoos.exe.");

    std::wstring cmd = quote(exe.wstring()) + args;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    std::wstring dir = exe.parent_path().wstring();
    // rbportable.dll skips auto-injecting CREATE_SUSPENDED children spawned by platendoos.exe, so the loop below
    // queues rbportable.dll (when portable) and rbmods.dll once each, in order.
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, dir.c_str(), &si, &pi))
        fail(L"rekordbox couldn't be started (error " + std::to_wstring(GetLastError()) + L").");

    auto loadLibrary = (PAPCFUNC)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    for (const fs::path& d : dlls) {  // (APCs run in the order they were queued)
        std::wstring path = d.wstring();
        size_t bytes = (path.size() + 1) * sizeof(wchar_t);
        void* remote = VirtualAllocEx(pi.hProcess, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!remote || !WriteProcessMemory(pi.hProcess, remote, path.c_str(), bytes, nullptr) ||
            !QueueUserAPC(loadLibrary, pi.hThread, (ULONG_PTR)remote)) {
            TerminateProcess(pi.hProcess, 1);
            fail(L"The mods couldn't be loaded into rekordbox (error " + std::to_wstring(GetLastError()) + L").");
        }
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
