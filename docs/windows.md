# platendoos on Windows

The same mods run in rekordbox for Windows. This explains what's different and how to keep both working.

## One codebase

- Shared code is plain C++20: `core/*.cpp`, `mods/*.cpp`, `engines/*.cpp`. It talks to the operating system only
  through `core/plat.h` (threads, timers, paths, files, memory patching) and a few small backend headers.
- Platform code sits next to it, by file name: `*_mac.mm` is built only on macOS (`compile.sh`), `*_win.cpp` only
  for Windows (`tools/win/build.sh`). The rest of the `.mm` files are mac-only mods (midipoll, screeninfo,
  fontcache, quickframe).
- Backends behind headers: `engines/dsp.h` (Accelerate / portable C++), `engines/beatthis_backend.h` and
  `mods/betterstems_backend.h` (Core ML / ONNX Runtime), `mods/audiofile.h` (AudioToolbox / Media Foundation,
  and `mods/aiff.h` for AIFF, which Windows doesn't read),
  `mods/stemcodec.h` (AudioConverter AAC + LZFSE / Media Foundation), `mods/flx4_overlay.h` (AppKit / Win32),
  `core/webui.h` (the tool windows: WKWebView / WebView2, pages in `ui/`).
- rekordbox's own C++ ABI differs: Itanium on mac, MSVC on Windows. Shared code avoids assuming either:
  `rbm::deleteObject` (virtual destructor), `rbm::dynCast` (dynamic_cast by typeinfo Addrs), vtable slots as
  `Offset` "vt:" recipes, never literal slot numbers. rekordbox's `std::` members (deque, map, string, function)
  have different layouts; code that reads them needs both.

## Finding things in rekordbox.exe

rekordbox for Windows is stripped (no symbols, no PDB), but the mac build of the same version names everything,
and its universal binary has an x86-64 slice. The mods keep naming rekordbox's functions by their **mac
symbols** (`Addr`, `Offset`, `hooks.def` stay as they are); for each Windows build a table maps those names
to that build:

    rbmods/rekordbox-<TimeDateStamp>-<SizeOfImage>.tbl      (next to rbmods.dll; format in core/image_win.cpp)

The table is made by matching the two builds (tools in `tools/win/match/`):

1. `feat.py` extracts per function: calls, imports, strings, constants, data references (mac from symbols,
   Windows from `.pdata` plus leaf functions).
2. `vtables.py` pairs classes by RTTI name (MSVC RTTI is in the exe): vtables slot by slot, and typeinfos.
3. `match2.py` anchors on unique strings, constants, data refs and Windows-only `__FUNCTION__` names, then
   propagates through the call graph; `verify/pins.json` (verified pairs) goes first. `HOLDOUT=1` +
   `fnnames.py` measures precision against the `__FUNCTION__` ground truth (~90%: not good enough alone).
4. Every address the mods use is then **verified** by comparing disassembly side by side (`show.py`,
   `xref.py`; sub-agents did this for 7.2.19): results in `verify/*.out.json`, field offsets included.
5. `tools/win/maketable.py <rekordbox.exe>` writes the table from verified entries only (plus RTTI vtables,
   typeinfos, vtable slots and singleton holders derived from them). A missing entry switches its mod off
   (the log says which); a wrong one would crash, which is why nothing unverified goes in.

**A rekordbox update without a table**: the patcher makes one itself (`patcher/retable.h`) from signatures of
the verified build, so the mods carry over as far as the new build's code is unchanged:
- `build/makesigs <rekordbox.exe> <its .tbl> > tools/win/sigs/rekordbox-<build>.sig` (about 3 seconds; the line
  kinds are listed at the top of `tools/win/makesigs.cpp`; build it with `clang++ -std=c++17 -O2 -I/opt/homebrew/include
  -L/opt/homebrew/lib -lcapstone -o build/makesigs tools/win/makesigs.cpp`, capstone from Homebrew). It reads
  `~/rbwin/win_chunks.txt`: `python3 -I tools/win/winchunks.py` writes it from win.pkl. The Python original
  (about 14 minutes; capstone, pefile, numpy) stays as the reference; the line format is at its top. Regenerate
  the signatures whenever the table changes. Patterns are whole instructions; they mask rip-relative and call targets, and field/stack
  displacements, immediates and short jumps are "loose" (a `*` before the byte): compared first, ignored when the
  exact pattern isn't found, the match unique either way.
  - Register-insensitive pass: the compiler may pick other registers in another build for the same code
    (`mov [r14+0x148],rsi` against `mov [rbp+0x138],rsi`). The signatures therefore mark the bytes that carry
    registers (`%` before a ModRM or SIB byte, `^` before a REX prefix). Exact and loose passes compare them
    exactly; only when both find nothing does a third pass ignore the loose bytes and compare ModRM/SIB under
    0xC0 and REX under 0xF8 (the addressing mode, scale and the W bit stay). It still needs a unique match.
    Hooks that read a caller's register (`hookreg`) never use this pass.
    For fields, makesigs adds one more `offin` line per read: a window that starts at the read and is unique in
    its function at that level (what comes before the read may differ between builds).
  - Names: RTTI (vtables, typeinfos), unique patterns, references in unique windows, and fallbacks: windows around
    calls in up to 3 callers (grown both ways, and backwards only), vtable slots by bytes (or rank among
    look-alikes; a moved subobject's vtable is searched among the class's). A name's lines vote; a name inside
    another .pdata function is rejected.
  - Fields: the instructions reading them (several lines must agree), unchanged when the function's code is, else
    `offseq` (the reads through the same register around it, as differences) or `offrel` (its distance to a found
    field read through the same register). `tools/win/sigfields.txt` pins a field to one instruction by regex.
    A field whose Mac function Windows inlined or split up (flx4's `O_tempoRange`, `O_tempoFader`) is looked for in
    the functions its verification entry names by address (`0x14...` in "win_fn" and "why"): name only functions
    that read it there, and write other addresses as rvas.
  - Hooks: only when all their sites are found and call the found target; else the k-th call of the target in a
    found caller (`hookcall`; for a hook that reads a caller's register, only where its own pattern matches).
    A `lea` site (a function's address taken for a callback table: spotifydl's `sp_https_get`) is found by its
    bytes like a call; the function whose address it takes gets a signature of its own (an `@<rva>` anchor), and a
    site that takes another function's address is left out.
  - A field read in a function the table has no address for (the three `ListViewSorter::compareElements` fields
    of multisort) is found when its verification entry names that function as `"win_fn"` and
    `tools/win/sigfields.txt` pins the instruction: small displacements like 8 and 0x10 are otherwise also stack
    slots in the same function.
- Constants MSVC compiles differently from the Mac go in the table as `win:` fields (verified in
  `tools/win/verify/*.out.json`), so a generated table finds them in the new build. `tools/win/sigguards.txt` is for
  constants still hard-coded in `#ifdef _WIN32` code: one not found unchanged leaves the hooks listed there out.
  **A mod that needs a raw Windows offset should make it a `win:` field, or add a guard line.**
- `tools/win/build.sh` ships the .sig files in `rbmods\sigs`. The patcher's `find()` scans rekordbox.exe when
  `rbmods\` has no table for its build (a few seconds), says how many parts it found, and the install writes the
  table into the installed `rbmods\`; mods missing a hook show as off, missing addresses and fields switch their
  mod off at run time (`checkBuild()`). `tools/dev/retable.cpp` runs the same scanner on the Mac:
  `clang++ -std=c++17 -O2 -o build/retable tools/dev/retable.cpp && build/retable <exe> <sig> > <tbl>`.
- On the verified build itself the scanner reproduces the table exactly, apart from 5 `TrackListSorter::compare*`
  functions nothing calls (checked again on 2026-11-19: 14062 of 14067 parts, no other difference). On 7.2.18 (fields moved ±0x10/0x20, vtables shrank) it finds everything the mods use
  except spotifyfix's token hook (7.2.18's Spotify client doesn't call that setter): 20 of 21 mods on, tested on
  the PC (track loading, analysis with key/phrase/similarity, bettergrid, betterkey).
- Limits: small updates carry over; a compiler change or a big refactor won't (then do the full matching above,
  from the previous Windows build). Hand-coded offsets are only safe when listed in sigguards.txt (flx4's
  `+568` is checked at run time). makesigs writes no `orig` lines (the 7.2.19 table has none).

**A build whose code changed where a mod hooks it** (7.2.20: see its status below) gets a shipped table: what the
scanner finds, plus the few lines checked by hand for the changed code, kept with their reasons in
`tools/win/verify/rekordbox-<build>.add`:

    build/retable <rekordbox.exe> tools/win/sigs/rekordbox-<verified build>.sig \
      | python3 -I tools/win/addtable.py - tools/win/verify/rekordbox-<build>.add > tools/win/tables/rekordbox-<build>.tbl

(The `.add` file is a source file, kept with the verification files; `tools/win/tables/` and `tools/win/sigs/`
aren't in git: they go into the build-inputs release.) `addtable.py` only fills gaps (a line the scanner finds itself must agree, anything else is an error). Run it
again whenever the signatures change (a new Addr, Offset or hook): a shipped table is used as it is, the patcher
doesn't scan a build that has one, so a stale one leaves the new mod off on that build. `tools/win/regen.sh` does all of it
for both editions (the Offset recipes, the verified build's table, its signatures, each newer build's scan plus its
`.add` lines); `tools/win/regen.sh --check` only says what would change. The 7.2.19 table and its
signatures stay the reference; verification entries in `tools/win/verify/*.out.json` are 7.2.19 addresses only
(`maketable.py` reads them all), which is why another build's hand-checked lines live in its `.add` file.

To try the patcher on a rekordbox that isn't installed (a new version unpacked from its installer with 7-Zip, next
to the installed one): `--rekordbox <its rekordbox.exe>` (or `PLATENDOOS_SOURCE=<its rekordbox.exe>`, which
replaces the installed list) with `PLATENDOOS_DEST=<a test folder>` and
`PLATENDOOS_FLX4=0`, then `"platendoos patcher.exe" --check` / `--install` (redirect the output to a file: it is a
window program), and start `platendoos.exe` in the test folder.

**Which rekordbox platendoos.exe starts.** The patcher's window lists the installed rekordboxes (the path under
the version; "Choose another rekordbox…" opens a file dialog for a `rekordbox.exe` elsewhere), and `--rekordbox
<exe>` does the same from the command line; Install and Portable copy use the one chosen. `platendoos.exe` starts
the newest installed rekordbox, so an install made from another one writes `rekordbox.txt` next to
`platendoos.exe` (the exe's path, UTF-8, one line); the launcher starts that one while it exists, else the newest
again. An install from the newest removes the file, `platendoos.exe --rekordbox <exe>` goes before it, and
uninstall puts the FLX4 mapping back in that rekordbox's folder too. A portable copy has its own rekordbox and no
such file. Run under Wine (2026-12-16): the check with the 7.3.0 exe chosen, an install from a rekordbox in
another folder (file written, the launcher started that one, mods loaded), an install from the newest (file
gone). The file dialog itself and a real PC: not run.

Corrections found later (a verdict that turned out wrong) go into `verify/overrides.json` ("drop": item -> why),
so a regenerated table never brings them back. `tools/win/coverage.py <table> [-v]` shows per mod what the table
still lacks; `tools/win/match/missing.py` turns that into new verification batches.

Table details that differ from mac:
- A vtable's mac symbol (`__ZTV...`) maps to the Windows vtable minus 0x10, so `symbol + 0x10` (mac's address
  point) is the Windows vptr. Slots come from "vt:" recipes, computed by maketable: MSVC has one deleting
  destructor where mac has two, puts a group of overloaded virtuals in reverse order, and has no virtual-base
  offset words before the slots (SyncManager on mac has one, so its address point is +0x18 there).
- `SingletonHolder<T>::get()` takes no argument on Windows (its holder is a global it uses itself); the holder
  Addr becomes that global, and the mods' `get(holder)` calls simply pass an ignored argument.
- `hook ... icall` sites call through the import table (juce's CriticalSection::enter/exit are inlined into
  EnterCriticalSection/LeaveCriticalSection calls); their original is whatever the import slot holds.

Safety rules in core/image_win.cpp: a field the table lacks switches its mod off (never the mac value); a mod
whose hooks aren't all in place gets the installed ones taken out again and is off (which mod a hook belongs to
is generated by `tools/win/hookmods.py` at build time); every hook site is checked against the expected call
before it is patched.

An address the table lacks switches its mod off too (core/symbols.cpp `checkBuild`), unless the mod declared it
optional. Which mod an address belongs to is read from its source file's name (`modOf`), and the release build maps
the checkout's path away, so on Windows that name is `mods\flx4.cpp`: from 0.4.1 (2026-11-20) until 0.9.1 `modOf` looked
for `/` only, took the mod to be `mods\flx4`, and the mod stayed on with the address missing (the log said
"mods\flx4 is off"). Since 0.9.1 it reads either separator: run in 7.3.0 under Wine on Linux with a table that
lacked flx4's and syncrate's newest addresses (both logged by their names, shown "(off)", their hooks taken out
again; no other mod off). Not yet run on the PC with the fix in. A release needs the tables regenerated first: with
an address missing the whole mod is off now (0.9.1's were regenerated on 2026-12-14: see the 7.3.0 status below).

After a rekordbox update: download the new Windows installer (its URL is in winget-pkgs:
`manifests/a/AlphaTheta/rekordbox/<version>`), install the same mac version, re-run 1-5. Most pins and
verified pairs carry over by name; only the changed functions need a new look.

## Hooks and loading

- No file of rekordbox is changed. `platendoos.exe` starts rekordbox suspended and has its main thread load
  `rbmods.dll` (an APC, which runs once the loader has initialised the process, before rekordbox's own code).
- `rbmods.dll` loads the table, patches each `hooks.def` call site (`call rel32` / `jmp rel32` / `call [rip]`,
  checked against the expected target first) to a thunk next to rekordbox's code that jumps to
  `rbm_hook_<name>`, and hooks rekordbox's entry point once to create its main-thread window (outside the
  loader lock) before rekordbox's own startup.
- A hook whose mod isn't built for Windows (the mac-only mods) links to `rbm_hook_missing`, and its site is left
  alone. hooks_win.cpp compares the two addresses at run time: the compiler folds `&rbm_hook_x == &rbm_hook_missing`
  to false (they're different functions to it), which once patched those sites to an empty function.
- Hooks that need a register of rekordbox's caller (mac: the arm64 trampolines moving x19/x20 into an extra
  argument) get a `hookreg <name> <register> <argument>` table line; the thunk then moves that register.
- C++ hooks have the same signature on both: MSVC's x64 convention is what clang-cl compiles them to.
  Careful with hooks on member functions returning a class by value: the hidden return pointer comes after
  `this` on Windows.

### A portable copy

The patcher's *Portable copy* (`--portable <folder>`) makes a folder that runs from a USB stick on any PC without
touching the rekordbox installed there: `platendoos.exe`, `rbmods.dll`, `rbportable.dll`, `rbmods\`, a copy of the
PC's rekordbox folder in `rekordbox\` (its controller driver installers, the runtime installer and the uninstaller
left out; the Visual C++ runtime DLLs added from System32, since a PC without rekordbox may not have them; the
extended FLX4 mapping written into its `MidiMappings`), `portable.txt` and `data\`.

- `portable.txt` next to `platendoos.exe` is what makes it portable. Without it nothing below happens: the launcher
  loads only `rbmods.dll`, as always, and `rbportable.dll` (installed too, so the installed patcher can make a copy)
  is never loaded.
- With it, the launcher starts `rekordbox\rekordbox.exe` (never Program Files'), sets APPDATA, LOCALAPPDATA,
  USERPROFILE, ProgramData, TEMP and TMP to folders in `data\`, and queues `rbportable.dll` before `rbmods.dll`.
- rekordbox (JUCE) asks shell32 for its folders, which goes by the account and ignores the environment.
  `rbportable.dll` hooks `SHGetKnownFolderPath`, `SHGetFolderPathW/A` and `SHGetSpecialFolderPathW/A` where their code
  is (shell32's exports forward to windows.storage.dll on Windows 10 and 11; a 5-byte jump to a relay, the moved
  first instructions in a trampoline) and answers `data\...` for Roaming, Local and LocalLow AppData, ProgramData
  (the Sentinel licence library writes there), Documents, Music and the profile folder. The mods' own folders
  (`plat_win.cpp`) go through the same functions, so they move along; `plat::portableDir()` says it's a copy.
- It hooks `CreateProcessInternalW` too: a program started from the portable folder (rekordboxAgent, which keeps
  its login and cloud state in `AppData\Roaming\Pioneer\rekordboxAgent` and gets the library's path from rekordbox;
  rbinit, the update manager) starts suspended and gets `rbportable.dll` the same way. Chromium's child processes
  (`--type=`) and programs from elsewhere (Windows', WebView2's) don't.
- And `RegCreateKeyExW` / `RegOpenKeyExW` for writing: keys under `HKCU\Software\Classes` (rekordboxAgent claims the
  `rekordboxagent://` links at every start, with its own path) and `...\CurrentVersion\Run` are refused.
- rekordbox keeps full paths in `rekordbox3.settings` (`masterDbDirectory` and the recordings', sampler's and
  others), written at its first start. When the copy has moved (another drive letter, a renamed folder) the
  launcher changes them, and those in the other text files under `data\AppData\Roaming\Pioneer` and the mods'
  config, to where it is now before rekordbox starts (`core/portable_paths.h`; where it was is read from
  `masterDbDirectory` itself). A path is changed in each way it is written (`/`, `\`, JSON's `\\`, and JUCE's XML,
  which writes a character outside its plain set as `&#<code>;`), whole folder names only and only at the start of
  a path. On macOS the settings are in `Library/Application Support/Pioneer` and the library in `Library/Pioneer`
  (`portable::kMac` / `kWindows`).
- With the patcher's *Portable copy: with my library and settings* (on unless unticked; `--portable-fresh` for
  without) the copy starts with this computer's (`takeData`, `patcher/patcher.cpp`, shared with macOS): copied into
  `data\` are `Pioneer\rekordbox` (from where `masterDbDirectory` says it is: the database and the analysis
  files), `Pioneer\rekordbox6` (the settings) without the streaming services' logins (`*Setting.txt` and their
  folders) and temporary folders, `Music\rekordbox\Sampler` and `%APPDATA%\rekordbox-mods`; rekordbox's own
  login goes by the point after this one. The same path change then makes this computer's folders the copy's
  (`AppData\Roaming`, `AppData\Local`, `Music\rekordbox`, and the library's folder wherever it was), and a mod's
  `<mod>_dir` setting that still names a folder outside the copy is removed (its default is inside). It is made
  in `data\.taking` and moved in when complete, the library last: a copy that fails halfway leaves `data\` as it
  was, and a `master.db` in `data\` means all of it is there, so making the copy again never copies over a library
  the copy has. rekordbox must be closed (the database is SQLite files, copied as they are; they are compared with
  the originals' size and time afterwards and copied again if rekordboxAgent wrote meanwhile). The mods' caches
  (`%LOCALAPPDATA%\rekordbox-mods`) and the music stay. Run under Wine (2026-12-14, rekordbox 7.2.20 with a
  stand-in library in the prefix): the copy made in 15 s, the library byte for byte, no login file in it, paths
  in both of rekordbox's own spellings changed (`C:/users/...` and `C:\users\...`, any case), another drive's
  left; refused while rekordbox is open; a copy with a library kept it when made again; moved and renamed (a
  space and an accent in the path) it followed at its next start. Not on a PC.
- The login (*Portable copy: with my rekordbox login*, on unless unticked; `PLATENDOOS_LOGIN=0` for the command
  line; with the library or with a fresh copy). rekordbox's account login is five files of `Pioneer\rekordbox6`
  (`activations.xml`: the account, wrapped; `rb_guser`, `rb_rtkn`, `rbtkn`: its tokens; `djprofile.nxs`: the file
  whose presence and checksum decide whether rekordbox opens its login window, `KuvoService::isValid`) and some
  values of `rekordbox3.settings` (`RekordboxToken…`, and the cloud storage services' for Cloud Library Sync).
  None of it is tied to the computer: the files are wrapped with keys that are in rekordbox's code
  (`Kenri::wrap_himitsu_info`, `RekordboxCloudService::encrypt`), so a copy that has them starts logged in
  anywhere, and for the same reason whoever has the copy has the login (the patcher and `portable.txt` say so).
  `portable::copyLogin` (`core/portable_paths.h`) copies the files without `activations.xml`'s `<init_done>`
  element, which is each computer's own (see rekordbox's first start below). Without the option none of the files
  go along, the values are taken out of the copy's settings file (`dropLoginValues`), and a login the copy had
  is taken out, for both systems (`dropLogin`: how a login comes off a stick). With the option a copy that has a
  login keeps it when the copy is made again, and the part of the login in the settings file goes into a settings
  file the copy has. A copy never takes a login from the computer it is started on. Both sides
  stay logged in: after a copy had refreshed the tokens, the Mac's own rekordbox signed in as before
  (rekordboxAgent's log, 2026-12-16).
- One stick for both systems: the Mac patcher and the Windows patcher make their copies into the same `platendoos`
  folder (`platendoos.app` next to `platendoos.exe`, one `portable.txt`, one `data`), each with its own settings
  and library in `data` (`Library/...` and `AppData\...`: track paths differ between the two). The login is
  shared: at its start a copy without one takes the other system's (`portable::shareLogin`). A copy that had a
  login at its last start (`login.txt` in its mods' folder) and has none now was logged out in rekordbox: the
  other system's is taken out instead of coming back. What rekordbox's own log-out removes was not tried (it has
  a server call, `ClearToken`, that may log the account's other computers out too), so the patcher's way is the
  one the texts name. The sampler's folder (`data/Music/rekordbox/Sampler`) is the one folder both use: the
  second copy made with a library adds its sounds there and replaces none. Under Wine (2026-12-16, rekordbox
  7.2.20): the Windows patcher made its copy next to the Mac's on an exFAT image with the Mac copy untouched, the
  Windows copy took the Mac's login at its start (the four token files byte for byte, `activations.xml` plus its
  own first-start element) and started without the login window (the same build without a login shows it); with
  the Windows copy's `djprofile.nxs` removed the next start took the Mac copy's login out and showed the login
  window. Under Wine rekordbox then stops at a "Communication with rekordboxAgent failed" dialog (the agent
  doesn't stay up there), so nothing behind it was reached. Not on a PC.
- Settings that are the computer's (`portable::computerSettings`, before each start): the values of
  `rekordbox3.settings` that name the audio device and its routing (`audioDeviceManager`, and the one per mode and
  connected controller, `audioDeviceManager_<mode>_<hash>`), `AudioBufferSize`, `MixAsioDisable` and the window's
  place. The settings file holds the set of the computer the copy ran on last (`computers\last.txt` in the mods'
  folder; a computer is its MachineGuid, on a Mac its hardware UUID, hashed). On another computer that set is put
  aside (`computers\<id>.txt`) and this computer's is put in: the one kept for it, or on a first visit the one of
  the rekordbox installed there (read from the PC's own `%APPDATA%\Pioneer` before the launcher changes the
  variable), or none, and then rekordbox takes the default device as at a first start. When the installed
  rekordbox's audio set has changed since the copy last saw it (its `Date` stamps and the window's place aside),
  it is taken again. A settings file without its end (cut off while written) is left alone, and when the set that
  is put aside can't be written nothing is changed. A copy made
  with this computer's settings notes them as this computer's (`settingsAreOf`). `PLATENDOOS_COMPUTER=<text>`
  pretends another computer for tests (without a rekordbox, unless `PLATENDOOS_COMPUTER_REKORDBOX` names a
  Pioneer settings folder). Offline test: `tools/dev/portable_test.cpp`. Under Wine (2026-12-16): a first start
  took the prefix's own window values, a pretend second PC got none and the first one's came back afterwards, a
  pretend PC with a rekordbox gave its audio values and nothing else.
- A stick formatted for rekordbox's players (exFAT, FAT32): nothing special on Windows. On a Mac the app runs from
  both (macOS keeps the links and attributes those formats lack in `._` side files), but `codesign` refuses to
  sign there, so the Mac patcher makes the app on the Mac's own disk and copies it over, contents only
  (`copyApp`, `patcher/install_mac.mm`); FAT32's 4 GB file limit is checked first. Run from exFAT and FAT32 disk
  images on a Mac (2026-12-16): made, started logged in, library and SQLite's write-ahead log on the stick,
  nothing written in the Mac's own folders; with rekordbox's exported music on the same FAT32 image, the image
  listed under Devices (registered by hand: rekordbox doesn't list disk images) and a track from it loaded and
  played. The space check counts in the drive's blocks there, with one more for each file and folder (macOS's
  `._` side files). Not on a real stick.
- rekordbox's first start: without an `<init_done>` element in `rekordbox6\activations.xml` (the file its login
  is in too; a login that goes along comes without the element) rekordbox runs `rbinit.exe`, which sets up the Sentinel licence store
  in `ProgramData\SafeNet Sentinel`, and then writes that element. `rbinit.exe` asks for an administrator (its
  manifest says `requireAdministrator`), so on a PC that would be a UAC question at a copy's first start, and an
  rbinit that runs elevated, outside the copy, on the PC's own `ProgramData`. A copy doesn't need it: its
  `ProgramData` is `data\ProgramData`, the copy's own folder, and there rekordbox makes the store by itself. So
  the launcher writes the element into the copy's `activations.xml` before every start that finds none
  (`portable::firstStartDone`, `core/portable_paths.h`): rbinit is never started, nothing asks for an
  administrator and nothing is written on the PC. Run under Wine (below; rekordbox 7.2.20, 2026-12-14): with the
  element and no store, rekordbox made `data\ProgramData\SafeNet Sentinel\...` itself and went on to its login
  window, and `portable.log` shows no rbinit. Not run on a PC. On macOS the store is the Mac's (rbinit runs as
  root, through an administrator's password in the middle of rekordbox's start), so there the copy takes the
  element alone from the Mac's own `activations.xml` before each start when it has none, and drops its own on a
  Mac that has neither the element nor an earlier start of this copy behind it (`portable::firstStart`; the Macs
  a copy has started on are kept, hashed, in `first-start.txt` in the copy's mods folder).
- It doesn't start half isolated. Before rekordbox starts, the launcher loads `rbportable.dll` itself and asks it
  (`rbportableCheck`) to hook the folder functions in its own process and ask each of them for every folder above:
  one that isn't answered from `data\` means a message saying which ("can't keep its settings apart from this PC's
  on this Windows") and no rekordbox. In rekordbox and its helpers the same hooks are essential: when one of the
  folder functions or `CreateProcessInternalW` can't be hooked there, the process ends at once, before rekordbox's
  own code has run.
- `data\portable.log` says, per process, which functions were routed and which programs got the DLL.

Not covered: Windows' own web cache and cookies for rekordbox's requests (WinINet keeps them in Windows' store),
the paths of tracks in rekordbox's database (a track or sampler sound on the stick is stored with its drive
letter), and an OpenRouter key, which a copy keeps for the run only (`secretSet`).

## Building

    brew install llvm lld xwin
    xwin --accept-license splat --output ~/rbwin/xwin
    tools/win/build.sh          # -> build/win/platendoos/{platendoos.exe, rbmods.dll, rbmods/}

Cross-compiled with clang-cl in the MSVC ABI, static CRT. SQLite comes from rekordbox's own `sqlite3.dll`.
`RBM_JOBS=<n> tools/win/build.sh` compiles at most n files at a time (the default starts them all at once, which
fails with "fork failed" when the Mac is close to its process limit).

The build scripts are bash, and macOS's own bash 3.2 is enough. `tools/win/build.sh` also runs on Linux, with the
distribution's `clang-cl`, `lld-link`, `llvm-rc` and `llvm-dlltool` on the PATH and `XWIN=<xwin's output>`
(`tools/win/toolchain.sh`). The chip and the icon are drawn by macOS code, so on Linux they come from a Mac's build:
`RBM_CHIP_H=<badge_chip_png.h> RBM_ICO=<platendoos.ico>`, both in a Mac build's `build/win/obj-<edition>/`.

## Testing without Windows

`tools/win/emu/` runs the DLL's compiled code on the Mac: a small x86-64 emulator (Python + Unicorn) maps the real
rekordbox.exe and rbmods.dll, runs the DLL's C runtime and static initialisers (the real table loads, every `Addr`
and `Offset` resolves), and a per-mod test calls the mod's functions against rekordbox's real code and RTTI, with
Python stand-ins for what needs a live app (JUCE components, the engine, windows). xfadelock's test checks its
vtable slot search, the fields it reads and the lock and pickup behaviour on 7.2.19 and 7.2.20:

    python3 tools/win/emu/run.py            # every test against each rekordbox.exe under $RBWIN with a table

See [tools/win/emu/README.md](../tools/win/emu/README.md) for writing a test and what runs for real.

rekordbox for Windows itself runs under Wine on an Apple Silicon Mac as far as its login window (2026-12-14, Wine
11.23 from github.com/Gcenx/macOS_Wine_builds under Rosetta, rekordbox 7.2.20's installed folder copied into the
prefix's `C:\Program Files\rekordbox\rekordbox 7.2.20`). Enough to run the patcher (`platendoos patcher.exe
--check | --install | --portable <folder>`: its command line prints to the terminal), the launcher, a portable
copy and the mods' start (the table loads, the models load through DirectML on vkd3d). Two things it needs:

- `ROSETTA_ADVERTISE_AVX=1` in the environment: rekordbox's TensorFlow library exits at start without AVX, which
  Rosetta has but doesn't announce by itself.
- Wine's `IDXGIOutput::WaitForVBlank` is a stub there that fails, and the JUCE display-sync thread in rekordbox
  never ends when it does (its failure path doesn't look at the exit flag): the first window's destructor waits
  for it forever, before any window shows. Patched in the Wine copy's `dxgi.dll`: the stub's body replaced with
  `WaitForSingleObject(current thread, 16)` and `S_OK`.

It stops at the login window: closing that without an account quits rekordbox (and under Wine the quit ends in
"Unexpected application error", plain rekordbox too), so nothing behind the login is reached this way. Windows of
the prefix are listed and closed from inside Wine with a few lines of `EnumWindows` / `PostMessage`.

## Paths on Windows

| | |
|---|---|
| Config | `%APPDATA%\rekordbox-mods\config.txt` |
| Log | `%LOCALAPPDATA%\rekordbox-mods\rekordbox-mods.log` |
| Caches | `%LOCALAPPDATA%\rekordbox-mods\cache\` |

In a portable copy the same, inside its `data\` folder (`data\AppData\Roaming\rekordbox-mods\config.txt` and so on).

## Writing mod code that works on both

rekordbox for Windows is MSVC-compiled; the mods' calls into it and hooks must follow MSVC's x64 ABI there:

- A member function returning a class by value (juce::String, Rectangle...) takes the hidden result pointer
  after `this` (Itanium: first). Use `rbm::memberString(addr, self, args...)` for String results; hooks that
  replace such a call take `(this, result*, args...)` on Windows (see columns.cpp's paint_getString).
- A class passed by value (juce::String, std::function) is passed by address of a temporary that the CALLEE
  destroys on Windows (Itanium: the caller). Build it in raw storage and don't destroy it after the call
  (core.cpp's menuAddItem, flx4's StrArg).
- `long` is 4 bytes on Windows: rekordbox's `long`/`unsigned long` parameters (mangled l/m) are 32-bit there.
- A member function overriding a virtual of a non-primary base takes that base's subobject as `this` on
  Windows; mac's __ZThn<N> thunks become such functions. Call through `rbm::thisDelta(addr)` (from the table's
  `adj` lines; 0 on mac). Offsets from verification are relative to the primary object.
- A method that MSVC puts only in a secondary base's vtable (no slot in the primary one) is swapped there:
  `rbm::msvcVtableSlot(vt, fn, delta)` (core/image_win.cpp) finds the slot holding `fn` in the vtable whose RTTI
  locator names the class of `vt` and subobject offset `delta` (xfadelock, usbplayed).
- RTTI: `rbm::dynCast` works on both; code that reads typeinfo names must read MSVC's complete object locator
  on Windows (core.cpp's isA, flx4's className).
- rekordbox's std:: members have MSVC layout on Windows; we compile with MSVC's STL there, so std:: casts match
  (libc++ static_asserts must be guarded).
- Objects rekordbox allocates and frees: sizes (`S_x`) are per build; make them Offsets (betterkey's S_pcmReader).
- Code with no Windows equivalent yet goes behind `#ifdef _WIN32` with a log line saying the feature is off.
- A hook that has no site on Windows switches its whole mod off (half-hooked mods are unsafe): keep a mod's
  hooks together, and keep a hook whose Windows site is missing but optional out of the mod's Windows build.

## Windows (tool windows) and the badge

The mods' windows (analyzer, stemcache, autocue, genres, the about window) are one HTML page each in
ui/, shown by core/webui.h (WKWebView on macOS, WebView2 on Windows; WebView2 needs no install on Windows 11).
The mod builds the page's state as JSON (`web::post`) and handles its commands (`onMessage`); the page's look
and anything purely visual (filters, dates, dialogs) are the page's. On Windows a window is owned by rekordbox's
main window (the largest of its top-level windows; not the foreground one, which can be a short-lived popup that
takes its owned windows with it).

The badge's chip is drawn by mods/badge_chip.h's AppKit code on both: on Windows from PNGs that build.sh renders
with it at the display scales (100-300 %) and embeds (tools/win/embed_pngs.py).

For scripted tests, `rbm::devCommand(mod)` reads a line from `<configDir>/command-<mod>`: `about` (badge),
`open [playlist id]` (stemcache, autocue, genres), as analyzer's `command` file.
- The command files are in `%APPDATA%` (Roaming), the log in `%LOCALAPPDATA%`.
- analyzer's `load <row> [deck]` counts rows from 0 (`rows [n]` logs them).
- From cmd, put a space before `>`: in `echo load 3 2> file` the `2>` is a redirect, so the deck number is lost.
  The trailing space this leaves is trimmed.

A slower PC needs longer waits, so on Windows the analyzer's per-track timeout is 180 s (macOS: 90) and
bettergrid waits 60 s for its result (macOS: 20). The analyzer's start and analysis clocks of a queued row only
start when rekordbox starts analysing it.

## Speed: what the models cost on Windows

Measured on the x64 PC (i5-9600K, 6 cores; Radeon RX 580; 16 GB) on 2026-11-19 with the unpacked rekordbox 7.2.20,
a never-loaded, never-analysed Spotify track loaded on deck 2. Times are seconds from the test's load command, which
the analyzer reads once a second (rekordbox itself calls the deck playable 0.0-0.1 s after it starts loading).
"All cores" is the whole PC's CPU use.

| Case | Track | Playable | Waveform | Beat grid | Key | Stems done | CPU | Audio, UI |
|---|---|---|---|---|---|---|---|---|
| GPU (the defaults), nothing playing | 4:56 | 0.8 | 6.9 | 11.2 | 12.3 | ~50 (HTDemucs) | 40-73% for 6 s, then 16-25% | UI answers within 0.2 s |
| GPU, first load after a launch | 7:00 | 1.0 | 8.1 | 14.4 | 15.8 | ~55 (HTDemucs) | the same | the same |
| `gpu=0`, HTDemucs and Beat This! on the CPU (the defaults until 2026-11-19; now `betterstems_slow=1` `bettergrid_slow=1`), deck 1 playing | 4:05 | 0.6 | 7.4 | 17.9 | 19.0 | 117 (HTDemucs) | 94-100% for 6 s, 62% for 7 s, then 70-89% until the stems are done | one audio glitch 1.9 s after the load; UI within 0.3 s |
| `gpu=0` `betterstems=0`, Beat This! on the CPU, deck 1 playing | 6:35 | 0.7 | 9.2 | 31.4 | 32.6 | ~30 (rekordbox's) | 97-100% for 23 s, 62% for 7 s | no glitch; UI within 0.25 s |
| `gpu=0` `betterstems=0` `bettergrid=0`, deck 1 playing | 6:07 | 0.8 | 7.8 | 8.4 | 9.2 | ~20 (rekordbox's) | 97-99% for 8 s, 75-80% for 6 s | no glitch; UI within 0.15 s |
| `gpu=0`, the defaults since 2026-11-19, deck 1 playing | 6:45 | 0.6 | 7.7 | 7.9 | 9.6 | ~22 (rekordbox's) | 91-99% for 9 s, 75-80% for 8 s | no glitch; UI within 0.35 s |

What the numbers say:

- **The models loading at launch** (core's `startupTask`, one after another): Beat This! 0.7-1.2 s, HTDemucs 1.1-1.7 s,
  the style model 0.1-0.2 s on the GPU; 0.4 s, 0.8 s and 0.1 s on the CPU. All three are loaded before rekordbox's
  window shows (the launch takes 13-14 s to the reopened playlist on 7.2.20, 14-20 s on 7.2.19).
- **No first-run cost on DirectML.** The same track took Beat This! 3.0 s as the first run after a launch and 2.9 s
  after; HTDemucs's first segment 0.52 s against 0.43-0.45 s. So the macOS launch warm-ups (seconds there) aren't
  needed for speed on Windows. One segment and one chunk are still run at launch on a GPU, to measure it (below).
- **Beat This! holds the beat grid back.** rekordbox's own grid is there about half a second after the waveforms on this PC; the
  analysis then waits for Beat This! (`bettergrid_wait`, 60 s on Windows). On the RX 580 that is 0.41 s per chunk
  (30 s of audio), about 0.9 s per minute of track: the final grid of a 5-minute track is saved 3-5 s later than without
  bettergrid. A deck doesn't wait for it: while the analysis waits, quickdeck shows rekordbox's own grid
  (`bettergrid_rb_first`), and the combined one replaces it. Measured on 7.2.19 with a 4-minute track: "deck 2
  shows with the waveforms 4.3 s after the analysis started", "with rekordbox's grid 4.4 s", "with the beat grid
  8.5 s" (Beat This! 4.1 s). On the CPU (hw/2 threads) it took 12.7 s for a 4-minute track and 22.9 s for a 6.5-minute one while
  rekordbox's stems engine had the other cores: the grid 18-31 s after the load, against 8 s.
- **HTDemucs on the CPU** needs 2.6-5 s per segment (7.8 s of audio) and kept the six cores at 70-89% for two
  minutes for one 4-minute track, next to the playing deck. On the RX 580 a segment takes 0.44-0.49 s (a track in
  about 50 s, the beat grid first: `betterstems_grid_first`). rekordbox's own engine separates a track in 15-30 s
  on the CPU, at 75-100% of all cores.
- **Even without the heavy mods** a load on a PC like this one fills every core for 8-9 s (rekordbox's analysis and
  its stems engine together) and 75-80% for another 6-8 s. That is rekordbox's own; the mods no longer add to it
  when there is no GPU.

What the mods do about it (Windows only):

- **betterstems uses HTDemucs only where it is fast**: on a GPU (DirectML) that separates a segment within 1.0 s.
  The segment is timed when the model is loaded at launch (one of silence, a second one if the first is over the
  limit; the log says "a segment takes 0.47 s on the GPU (DirectML)"). With `gpu=0`, without a DirectX 12 GPU, or
  on a slower GPU, the model isn't kept and rekordbox's own engine separates (the log says so).
  `betterstems_slow=1` uses HTDemucs anyway, on half the cores (2-8 threads; it was all but two).
- **bettergrid doesn't make a deck wait for a slow Beat This!**: where it runs on the CPU, or on a GPU that needed
  over 1.0 s for one chunk at launch ("model loaded (1.1s, GPU (DirectML), 0.41 s a chunk)"), a track that is on
  a deck when its analysis reaches the beat stage keeps rekordbox's grid, which shows at once; the log says
  "Beat This! is slow on this PC (...)". Tracks analysed from the Analysis window or the collection still wait for
  Beat This!. `bettergrid_slow=1` waits on a deck too. (An analyzer run with `analyze_direct=0` analyses on decks
  3/4: those count as deck loads.)
- **The style model** (genres) uses half the cores at most on the CPU (1-4 threads; it was all but two, up to 8).
  A run takes 0.4-0.5 s there.
- No chunk or segment is run at launch on the CPU: the answer is known, and it would keep the cores busy for
  seconds while rekordbox starts.

- **A GPU that computes wrong stems** (0.5.1). One PC's stems from HTDemucs were noise ~100 dB over the mix, with
  no error from DirectML. The cause, found with `tools/win/dmltest` (rekordbox's own onnxruntime.dll and
  DirectML.dll under Wine, where the same happens): DirectML's fused graph gives the first output of a `Split` the
  data of its second on some GPUs. The model no longer has a Split (`tools/models/htdemucs_onnx.py` writes them as
  Slices: the same numbers, the same speed). For anything else of the kind every segment's stems are checked
  (`usable()` in `betterstems.cpp`; one segment of a test signal at launch too), and unusable ones make the model
  load again, first without DirectML's graph fusion ("GPU (DirectML, no graph fusion)", ~10% slower), then in
  DirectML's safe mode (also without the GPU maker's own kernels and with ONNX Runtime's basic optimisations only),
  each still within the 1.0 s limit; then rekordbox's own engine separates. `betterstems_safe=1` or `2` starts in
  one of these modes. The log names the GPU and its driver version.

Both "slow GPU" rules ran on the PC with the limits lowered to 0.1 s in a test build (the RX 580 then counts as
slow: HTDemucs released, rekordbox's engine separated, the grid at once). They have not run on a real integrated
GPU.

How it was measured: `C:\rb\mon.ps1` (task `rbmon`) writes the mods' log lines with a clock time and the CPU use
once a second to `C:\rb\tlog.txt`; `C:\rb\uiprobe.ps1` (task `rbuiprobe`, in the desktop session) sends rekordbox's
main window an empty message every 50 ms and logs answers slower than 100 ms to `C:\rb\ui.txt`; both stop when
`C:\rb\mon.stop` exists. Audio: Windows' event log `Microsoft-Windows-Audio/GlitchDetection`
(`wevtutil sl Microsoft-Windows-Audio/GlitchDetection /e:true`, off again afterwards). A deck is started with a
click on its play button (`C:\rb\click.txt`, task `rbclick`); the analyzer's `load <uri> <deck>` loads the track.
`C:\rb\launchload.ps1 <task> <seconds> "<command>"` starts rekordbox and writes an analyzer command once the
playlist is open.
(The event log alone proves little, and the "one audio glitch" in the table above was never heard or recorded:
see the next section for a recording-based check.)

### A deck load while another deck plays

Does loading a track on deck 2 make deck 1's sound drop out, and is it worse with the mods? Measured on the same
PC on 2026-11-19 with rekordbox 7.2.19: **no dropout, plain or with the mods**, in 42 recorded loads. What the mods did
add was a longer freeze of rekordbox's window at the moment a new track's waveforms appear; that is now
as short as plain rekordbox's.

How rekordbox plays there: JUCE "Windows Audio" (WASAPI, shared mode), the PC's digital output, 44.1 kHz, a
buffer of 256 samples (5.8 ms); Windows mixes in periods of 10.16 ms (448 frames). rekordbox's audio thread runs
at priority 24 (Windows' "Pro Audio" class); everything else in the process at 8.

How a dropout is found: `rbglitch.exe` (tools/win/glitch) records the output device through WASAPI loopback while
deck 1 plays a local file (rekordbox's Demo Track 1: a Spotify track is taken off the deck when another device
of the account starts playing). `analyze.py` then looks for packets Windows marked silent, runs of zeros, and
places where the recording stops matching the file or jumps in time. The recording equals the file to -80 dB,
so anything wrong stands out. The check itself was checked: stopping rekordbox's threads for 50 ms gives 38.6 ms
of zeros, three silent packets and the track 38.6 ms late; 20 ms gives 15.1 ms; 5 ms gives nothing (the buffers
cover it). Windows' own glitch log (`Microsoft-Windows-Audio/GlitchDetection`) was on as well. The same tool
sends rekordbox's window an empty message every 20 ms (the freeze of the window is the longest answer), samples
the CPU time of every thread every 50 ms, and presses the keys: the track is found with the list's search box
and loaded with Shift+Right, in plain rekordbox and with the mods alike.

Each run: deck 1 playing, 6 s of recording, the load on deck 2, 39 s more. Tracks of 6-7 minutes.

| Case | Runs | Dropouts | Glitch log | Longest freeze of the window | CPU, first 10 s (busiest second) | Waveforms and grid on the deck |
|---|---|---|---|---|---|---|
| plain rekordbox, analysed track | 6 | 0 | 0 | 61-143 ms | 12-21% (24-37%) | 0.6-1.0 s |
| plain rekordbox, never-analysed track | 6 | 0 | 0 | 112-152 ms, once, when the analysis is shown | 25-30% (34-38%) | 8.3-10.3 s (21 s for one of 18 minutes) |
| mods, GPU, new track, before | 8 | 0 | 0 | 280-690 ms (started below normal), 348-392 ms (started normally) | 40-52% (63-85%) | 6.9-9.1 s, the combined grid 12.6-16.1 s |
| mods, GPU, new track, `worker_priority` only | 6 | 0 | 0 | 246-294 ms | 37-52% (64-79%) | 5.5-8.8 s |
| mods, GPU, new track, now | 4 | 0 | 0 | 119-157 ms | 37-44% (68-71%) | 5.4-8.7 s, the combined grid 9.6-14.5 s |
| mods, `gpu=0`, new track, now | 2 | 0 | 0 | 197-223 ms | 89-91% (100%) | 8.1-8.8 s |

("Started below normal": Windows' Task Scheduler starts a program one priority class down unless the task says
otherwise, which the test tasks `platendoos` and `rbplain` do; the first 20 runs were made that way, nine of
plain rekordbox's too (its two started normally: 112 and 118 ms). The tasks `platendoosT` and `rbplainN` start it as a double click does.)

Where the freeze came from. With **quickdeck** a deck is redrawn when the waveforms are ready and again when
rekordbox's own grid is, 0.15 s later on this PC; each redraw is rekordbox's own "analysis completed" reload
and keeps its window busy for 0.13-0.15 s. Plain rekordbox does it once, at the end. And at that same moment
Beat This! prepares the track (resampling and the mel spectrogram, `plat::parallelFor`: six threads, every
core at 100% for half a second) at the same priority as the thread that draws: the thread sampler shows the
mods' threads taking 2.1-2.4 core-seconds of that 0.6 s, and each redraw took 0.18-0.22 s (0.23-0.56 s when
started below normal).

What was changed (Windows only):

- **The mods' threads run one step below normal priority** (core/plat_win.cpp): every thread the mods start
  (found as it starts, by its start address inside rbmods.dll), their thread-pool jobs, and ONNX Runtime's
  workers for the mods' models (engines/ort.cpp starts those itself for that). rekordbox's own threads, the
  drawing one first of all, get a core before the mods' work does; the mods still use every core nothing else
  wants, and the analysis is not slower for it. `worker_priority=0` in config.txt puts them back at normal
  priority, `-2` two steps down; the default is `-1` on a PC with four or more logical cores and `0` on a
  smaller one. The log says which: "rbmods: the mods' threads run at one step below normal priority".
- **quickdeck shows the waveforms and rekordbox's grid in one redraw** (mods/quickdeck.cpp): the waveforms
  wait up to 0.25 s for the grid (`quickdeck_merge`, seconds; `0`: no wait). The log line then reads "deck 2
  shows with the waveforms and rekordbox's grid".

With `gpu=0` the cores are full for ten seconds (rekordbox's own stems engine on three TensorFlow threads, which
stemcache starts for a Spotify track, next to the analysis) and the sound still does not drop: the audio thread
outranks all of it. The window's 0.2 s there is that engine against the redraw; it is rekordbox's own and was
left alone.

To repeat it: `tools/win/glitch/build.sh`, copy `build/win/rbglitch.exe` and `grun.ps1` to `C:\rb`, a desktop
task `rbglitch` running `conhost --headless C:\rb\rbglitch.exe` (with its own console window the tool takes the
keys meant for rekordbox), then from the Mac `setup.sh <task>` (starts rekordbox, plays the demo track on deck
1, opens the playlist), `case.sh <name> <title>` per load, `thr.py <run> <from s> <to s>` for the threads.
Results land in `~/rbwin/glitch`. Row numbers of a Spotify playlist are no use for picking a track: the list
loads in pieces and re-sorts.

## Status (rekordbox 7.2.19, table 6A97B2E4-6573000)

| Mod | Windows |
|---|---|
| analyzer, artcache, betterkey, fastwave, flx4, framerate, keepmaster, parallel, spotifylog, streamio, tfpool | on, tested on an x64 PC. streamio's phrase passes read the kept samples there too: the reader is rewound through its pcm interface (+0x250, slot 0x28: `win:` fields), byte-identical ANLZ files, phrase stage 0.2-0.3 s against 0.7-0.9 s. (7.2.18/7.2.17 have the interface at +0x270: the generated table finds it.) analyzer's fast mode and forced key re-detection use Windows table fields read from CBeatAnalyzeThread::analyze() (tested on the PC). Since 2026-11-17 also: "Re-analyze track(s)" in the track list's menu (list_showMenu/list_popupShow, getSelectedRowDataTracks 0x1414af380), rekordbox's Analysis Setting dialog skipped during runs (both AnalysisSettingWindow::show calls in analyzeCollectionLoad; tested on the PC), and Spotify's streaming limit from the SP_LOG call (MSVC moved both mac call sites into one helper, 0x14118e780, whose SP_LOG copy takes (?, ?, String*, ?, int): its own hook signature; Spotify.log is read only without the hook). flx4's tempo pickup (DjEngineIF::getTempo 0x14253bd50; the tempo range, UiPlayer +0x50c, inlined getter) and rekordbox's own deck numbers in blue (Label's Font +0x210, Font copy/getHeight; optional: a build without them leaves the numbers alone) since 2026-11-17: built, not yet tried with an FLX4 on the PC. Since 2026-11-19 a deck a side switches to keeps its tempo there too (`flx4_keep_tempo`, `keepTempo` after `UiPlayer::initializeDevice`): the tempo fader position rekordbox remembers for a deck is UiPlayer +0x5d4 on Windows (mac +0x604; tools/win/verify/flx4ui.out.json, the same in 7.2.19 and 7.2.20), a required field. Run on the PC without a controller (it has no MIDI device, so `flx4_inject` can't reach `switchDeck`): a test-only build ran the same two calls for a loaded deck that had followed BEAT SYNC to -6.25 % and was the master, its remembered position at +2.50 %: without the fix rekordbox set +2.50 % a message later, with it the deck stayed at -6.25 % ("flx4: deck 1 keeps its tempo"). Not yet tried with an FLX4 on the PC. Since 2026-12-05 (0.9.1) also on Windows: no tempo gauge on a synced deck that isn't the master (`DjEngineIF::isSync` / `existMaster` / `getMaster`, verified), SHIFT + BEAT SYNC widening the tempo range without moving the tempo (`UiPlayer::setTempoSelectStatus` 0x142560370 stores the range at +0x50c, tells its listeners and SmartFader and has no tempo math, as on mac: its callers scale the tempo), and the deck move (SHIFT + the other side's LOAD, mods/flx4_move.cpp), which is **off by default** (`flx4_move=1`) until it has run with an FLX4 on a PC. The move's addresses and fields are in tools/win/verify/flx4move.out.json (7.2.19, carried to 7.2.20 and 7.3.0 by retable): the DjEngineIF calls, the IDjMixerState getters (subobject +352, which `getMixerState` hands over: the whole DjMixerUnit is found by its RTTI locator), `setChannelFaderPosition` (+344) with the unit's graphs flag +0x2a8 and vector +0x2b0, the InputChannelGraph's ChannelFader +0x450 (its subobject +0x418, +0x38), the fader's parameter +0x30, processBlock (0x142da8b00: DjMixerUnit's own vtable slot 10, found at run time by `rbm::msvcVtableSlot`), the player control's slots 0x2a8/0x290/0x298/0x2a0 and the DjPlayerUnitState's 0x210/0x218/0x220 from its address point (the __ZTV symbol + 0x10), the on-screen mixer's fields (MixerControlComp, CrossFaderComp, ChannelFaderComp), `setCfxKnobValue`, `loadTrackDouble`, `Slider::proportionOfLengthToValue`; juce::Component::getScreenBounds returns its Rectangle through a hidden pointer. The Sonnet batch's `setQuantizing` was wrong (0x14253e3c0 is a setSync-like function; 0x14253de50 is right, slot 0x48). Emulator test tools/win/emu/test_flx4move.py (50 checks on all three builds): the slot search and swap, a request applied in one block by the right mixer only, rekordbox's own setChannelFaderPosition reaching the ChannelFader the swap writes and its getter reading the swapped value back, the state's slots, the hidden-pointer Rectangle (the stem knobs' order on a fake component tree with the exe's RTTI), the tempo range. The playlist the analyzer reopens at launch: rekordbox's own first selection (the collection tree's) comes after it and left the Spotify playlist as a name over an empty list on a spinner (every launch on the PC, both rekordbox versions); the analyzer opens it again while the list is empty and nothing else was selected (4 tries, 6 s apart; tested on 7.2.20 and 7.2.19) |
| betterstems, beat/key engines | on, tested: ONNX Runtime (rekordbox's own onnxruntime.dll). betterstems and bettergrid run on the GPU through DirectML, which that dll is built with (it exports `OrtSessionOptionsAppendExecutionProvider_DML`; rekordbox ships DirectML.dll); CPU if that fails or with `gpu=0`; a GPU run that fails later (driver reset, out of memory) moves that session to the CPU and is retried (tested with a faked failure). On the PC (RX 580): an HTDemucs segment 0.44 s against 2.4 s, Beat This! 4.5-5 s a track against 14-16 s, same grids. betterkey's CNN is our own C++ (CPU). Since 2026-11-19 HTDemucs is used only on a GPU that is fast enough, and a slow Beat This! isn't waited for on a deck (see "Speed" above; `betterstems_slow`, `bettergrid_slow`) |
| stemcache | on, tested: GetProcAddress import-call hooks; lossless chunks (LZFSE); AAC chunks through Media Foundation (max 192 kbps, encoder delay measured at run time): tested on the PC both ways with Mac chunks (tools/dev/codectest.cpp) |
| bettergrid | on, tested: hooks AnalyzeJobController::GetResult (the grid copy after it is inlined). The collection's BPM following the saved grid (macOS 2026-11-18, Windows 2026-12-13, optional): `rekordboxDBController::modTrackBpm` is a virtual there too (7.2.20 0x142216ff0 slot 140, 7.3.0 0x1422810c0 slot 148: modifyBPM through the database base at +0x10, the cached row's +0x3a8, as mac), called directly with scalar arguments on the controller `mainDBController` returns; verified in 7.2.19 on 2026-12-14 (bettergrid.out.json: 0x14217e870, slot 139), and the scanner finds it in 7.2.20 and 7.3.0 from 7.2.19's signatures (until then a line of their .add files). Emulator test test_bettergrid.py (rekordbox's own modTrackBpm on a fake controller, 16 checks on 7.2.19, 7.2.20 and 7.3.0); `setbpm <BPM> <track>` / `bpm <track>` in command-bettergrid. Run in 7.3.0 under Wine on Linux (2026-12-13): a collection track's BPM 86.03 -> 172.02 through `setbpm`, read back as 172.02, and rekordbox's list showed 172.02; not yet with a real analysis, not yet on a PC |
| tfpool's warm-up | on since 2026-12-13 (optional): the `tf_madmom` hook (madmom::analyze's one call, in its json overload; 7.2.20 0x141318f7c, 7.3.0 0x1413420ac) notes the model paths, and the warm-up calls madmom::analyze with its Strings by address in raw storage, never destroyed by the mod (madmom::analyze destroys them, MSVC), the result through rcx. Verified in 7.2.19 on 2026-12-14 (tfpool.out.json: the call at 0x14129470c), and the scanner finds the hook in 7.2.20 and 7.3.0 from 7.2.19's signatures (until then a line of their .add files). Emulator test test_tfpool.py (the hook and the warm-up against rekordbox's own madmom::analyze, 14 checks on all three builds). Run in 7.3.0 under Wine on Linux: "tfpool: warmed up in 4.19s (2 models loaded)" at startup (the note file written by hand with the models' paths: the hook's own note was not seen, no analysis was run); not yet on a PC |
| keycolumn (columns) | on: the 4 inlined getColumnIndexByID copies skip unknown ids, so they need no hook, and our column isn't in rekordbox's saved layout: its place (left neighbour, width, shown) is kept in the config as `column<id>=` instead. Sorting passes MSVC's single-inheritance member function pointer (just the address). Tested on the PC (values, sorting both ways, place kept) |
| timing | on, tested (the analyzer's row lines show the stages): the seek-table marker sits on the inlined createSeekTable's builder call |
| spotifyapi | on, tested (a 50-track playlist fills in seconds; plain rekordbox shows a spinner for over 20 s): no hooks for the exception-unwind exits (see spotifyapi.cpp) |
| spotifyfix | on, tested: hooks the token request and runs rekordbox's (inlined) callback on another thread |
| spotifystart | on, 7.2.19 x64 only (build and code bytes checked; raw patch, not in hooks.def). The Client's 1-thread job pool could deadlock: a restart job (body 0x2fa5840: shutdownClient, createClient, clear queue) waits for `Client+0x81` (SDK starting) to clear while the SDK needs websocket jobs on that pool. The job is skipped while the flag is set. On the PC: 8 of 8 restarts ready in ~2 s, plain 7.2.19 stalled 2 of 4. A second pool thread also cured the stall but crashed in the SDK: don't. |
| badge | on, tested: the chip is a child window on rekordbox's main window (GDI+), the about window HTML |
| spotifydl | on (2026-11-13), not yet run: its hook is the address of `HttpsHalHelper::getCallback` taken in the Client constructor (`lea rax,[rip+fn]`, table hook kind `lea`: the patcher changes the displacement) |
| spotifyfix's logout guard | on (2026-11-13), not yet run: `spotify::Service::requestLogOut` (vtable slot 0xb0) and `spotify::DownloadConnectionJob::run` (slot 0x8), with spotifydl's hook as the gate |
| quickdeck | ported 2026-11-13 (tools/win/verify/quickdeck.out.json): MSVC inlined notifyColorZoom/notify3BandsZoom into analyze(), so the mod calls the listener's slots itself (`win:` fields 0x50/0x70); getWaveNormalizeCoef returns its 6-byte struct through a pointer; the callee destroys the by-value BigInteger of handleDBMessageTrackStatusWhenAnalyzeCompleted. Tested on the PC: the deck shows the waveforms early. Not seen there yet: the Beat This! early grid (Beat This! finished after rekordbox's beat job) and the reload at the phrase stage (Windows deck loads show no stage timing) |
| multisort | ported 2026-11-13 (tools/win/verify/multisort.out.json): ListViewSorter's chain holds plain 8-byte code addresses from +0x10 (mac: 16-byte Itanium member pointers), direction at +0x60; the table's O_sorterChain is the chain start on Windows. The ordinary columns' setSortColumnId call is the 3rd by address on Windows (2nd on mac). Tested on the PC (Key then BPM). The other sorted columns drawn blue with their arrow (2026-11-17): MSVC has no thunk, `drawTableHeaderColumn` (0x1416047d0) is itself slot 2 of the LookAndFeelMethods vtable at +152 in both browse look-and-feels, found by scanning from the primary vtable; tested on the PC (Key then BPM) |
| betterfx | ported 2026-12-13 for the Color FX Filter, the EQ (EqualizerNXS2) and the isolator, **off by default** (`.untested = "win"`: `betterfx=1`); built and checked offline, not yet run on a PC. Verified in 7.2.19 on 2026-12-14 (tools/win/verify/betterfx.out.json, each function compared instruction by instruction with 7.2.20's) and checked by disassembly in 7.2.20 and 7.3.0 against the macOS 7.3.0 x86_64 code; the scanner finds them in 7.2.20 and 7.3.0 from 7.2.19's signatures, all but EqualizerNXS2::setParameter's three band fields (a small leaf without unwind info that the table has no address for) and the three MID tables (reached relative to the image base, not rip-relative), which stay in the `.add` files: the slots are found at run time by the methods' addresses with `rbm::msvcVtableSlot` (processEffectConcrete slot 25, mac +0xd0; EqualizerNXS2's and Isolator's processBlock(float*, float*, int) slot 1 and (AudioBuffer&, int, int) slot 2: MSVC put the overloads in reverse order); the deleting destructor is MSVC's slot 0 (vt:D1). CFX fields: knob +0x260 / +0x260 / +0x480, PARAMETER +0x2e0 / +0x2e8 / +0x508, on flag +0x3b4 / +0x3c4 / +0x5e4 (7.2.19 / 7.2.20 / 7.3.0; 7.2.19's PARAMETER and on flag as on the Mac's 7.2.19, mac 7.3.0 0x480 / 0x508 / 0x5e4), getter slot +0x40, EffectBase rate +0xa0. EQ and isolator: the same offsets as mac. MSVC folded the MID tables' and the isolator curve's pointer variables away: the table names the arrays themselves (byte for byte mac's), and the mod reads them directly on Windows. Every entry is optional on Windows: a part whose entries a build lacks is off by itself ("betterfx: on: filter eq isolator; not in this rekordbox build's table: reverb echo roll"). The reverb, echo and roll are macOS only for now: MSVC inlined `DelayModule::setDelayTime` into its callers (and the other call sites were not looked at); their hooks are `windows-optional`. Emulator test tools/win/emu/test_betterfx.py (118 checks on 7.2.19, 7.2.20 and 7.3.0; it has 7.2.19's constructors): the slot search and swaps, the fields against rekordbox's own constructors, setParameter, initialize and turnOn, rekordbox's EQ filters' pre-warp and denominators against the mod's design, the replacements through rekordbox's virtual calls. The DSP (mods/betterfx_dsp.h) gives bit-identical output built with clang-cl (run under Wine) and clang++ on Linux. Note: Unicorn has no AVX-256 or FMA and runs VEX SSE as two-operand legacy SSE; the test stands in for those (test_betterfx.py avx()). Other tests that run rekordbox's arithmetic get wrong numbers there. Run 2026-12-13 in rekordbox 7.3.0 under Wine on Linux (private PipeWire null sink; white noise into deck 1 through linein; the master recorded from the sink's monitor, levels in 1/6-octave bands): "betterfx: on: filter eq isolator; not in this rekordbox build's table: reverb echo roll", "EQ self-check at knobs 127.0/127.0/127.0, 44100 Hz: largest coefficient difference from rekordbox's 2.2e-16 (same filters)"; `state` while it played: filter 8423 -> 12815 -> 76333 blocks, EQ 5620 -> 8548 -> 50894, the audio thread's MXCSR 0x9fa0 (FTZ on, DAZ off: no denormal guard needed, as on mac). Against rekordbox's own DSP (the same session with betterfx_filter=0 betterfx_eq=0), 300 Hz-17 kHz: knobs at the centre, EQ HI 0 / HI 1 / LOW 0 / MID 0 and CFX 0.2 (low-pass) and 0.8 (high-pass) within 0.3 dB (100 Hz: within 0.6 dB, the measurement's spread; CFX 0.8 in its stop band 48 dB down: -61 against -70 dB at 100 Hz); CFX 0.4 (low-pass, designed cutoff 13.4 kHz): rekordbox +6.1 dB at 10.5 kHz and -8.7 dB at 15 kHz, betterfx +5.6 dB at 12-13.5 kHz, as designed (rekordbox doesn't pre-warp). The knobs were turned by the test commands through rekordbox's own `setCfxKnobValue` / `DjEngineIF::setEqualizer` (tables made with the current signatures: the 0.9.0 ones lack those two). Not run live: the isolator (another EQ type in the preferences), a track deck (the input route only), a deck stop / unload / load (the destructor wrapper: in the emulator only) |
| autocue, genres | on, tested on the PC: autocue wrote 220 cues there (2026-11-13), genres' style model runs on the GPU through DirectML (a demo track in 1.0 s, `detect <file>` in command-genres; 2026-11-17). autocue's Claude Code option (`plat::run` in plat_win.cpp, finding claude.exe / claude.cmd) and its No model / ruleset path ran in rekordbox 7.3.0 under Wine on Linux on 2026-12-13, not yet on a PC: a stand-in `%APPDATA%\npm\claude.cmd` with canned answers was found by `findClaude`, started through `cmd.exe /d /s /c`, its model list read ("autocue: Claude Code ...claude.cmd 0.0.0-standin") and its answers used (cues A and C on the read tracks); No model with a ruleset wrote 7 cues (one memory cue) to Demo Track 1 and Undo write removed them |
| tidymenu | on (2026-11-19), tested on the PC in 7.2.19 and 7.2.20 (tools/win/verify/tidymenu.out.json): the same juce functions as on mac (`PopupMenu::addItem(Item)` 0x142bb0700, `addSubMenu(String, PopupMenu, bool)` 0x142baef90, `Item`'s copy constructor 0x142bb0810 and destructor 0x140fba300, `~PopupMenu` 0x142bb0be0). MSVC's `PopupMenu::Item` is 0x90 bytes (its `std::function` is 0x40), `isEnabled` +0x84, `isSeparator` +0x86 (mac 0x70 / +0x64 / +0x66); a by-value Item, String or PopupMenu is destroyed by the function called, so the mod doesn't destroy them after `addItem` / `addSubMenu` there. The scanner finds all of it in 7.2.20 (unchanged code). Run with `tidymenu_log=1` on a Spotify track: 13 of 23 items shown, the *platendoos* submenu with the six window items; its *Genres window* (7.2.19) and *Stems window* (7.2.20) opened on the one track, *Re-analyze track* re-analysed it, rekordbox's own items from the copy work (*Laden* > *Deck1* loaded the track); `tidymenu_group=0` gives the flat long items again |
| prefs | on (2026-11-27, run on the PC: 7.2.19). Addresses, field offsets and RTTI names verified in tools/win/verify/prefs.out.json (MSVC: Button text +0x198, radio group +0x1ec, Slider pimpl +0x240, ComboBox label +0x1d8; `selectCategory` and the page tabs' `buttonClicked` sit in a secondary base, `adj` 240; `ComboBox::getText` is inlined: the text is read from the box's Label; the slider's drag start and end exist only inside `Slider::ScopedDragNotification`). On the PC: all 10 categories / 22 pages read in ~220 ms; a toggle, a radio choice, a drop-down and a slider set from the window changed rekordbox's setting and were saved (rekordbox3.settings, and rekordbox's own dialog showed them); "Open in rekordbox" opens the dialog at that page (Tonen, Controller > Mixer, Keyboard); the gear and File > Preferences open the window, at the category the component opens at; the window is unowned with WS_EX_APPWINDOW (grouped with rekordbox on the taskbar; rekordbox's window covers it; the gear brings it back), the chip's small window stays owned (above rekordbox). Quitting with the window open crashed rekordbox (found on the PC): Windows makes Controller > Recordings' `NoiseLevelMeterComponent` with the category, tab shown or not, its `RenderThread` asks for the engine, and rekordbox deletes the engine before its windows (File > Exit sends no WM_CLOSE). The mod now stops that thread (juce's threadShouldExit flag, offset read from `threadShouldExit`'s own `movzx eax, byte [rcx+0x1ed]`; the thread found by its RTTI on the stacks of rekordbox's threads) whenever the component or its page changes; quit by File > Exit, the close button and WM_CLOSE all clean, and the Recordings page is now shown on Windows too. Emulator test tools/win/emu/test_prefs.py (229 / 208 checks on 7.2.19 / 7.2.20) |
| linein | on (2026-11-27, run on the PC; does nothing until a deck is given an input). rekordbox's side verified in tools/win/verify/linein.out.json (`RekordboxDjPlayerUnit` vtable slot 0x50 for processBlock, thru flag +0x208, graph units +0x510 / count +0x51c, DjSystem graph +0x58, MainComponent holder +0x4c0; the same in 7.2.20); inputs opened with WASAPI (mods/linein_win.cpp: shared mode, event-driven, a thread per device). The PC has no capture device, so it was run with `RBM_LINEIN_LOOPBACK=1` (a test switch: active outputs listed as "<name> (loopback)" and read as WASAPI loopback) and a 1 kHz -12 dBFS tone played to the idle Realtek output (`rbglitch tone`, tools/win/glitch): 48 kHz into the engine's 44.1 kHz, peak -12.0 dBFS exact, about 19 ms behind, 0 underruns over minutes, the loop wandering ±250 ppm; INPUT THROUGH on the deck, its channel and master meters moving; a device lost (Windows' audio service restarted: AUDCLNT_E_DEVICE_INVALIDATED) gave the deck back to tracks and the input was opened again, no crash; an input that delivers nothing gives silence and no restarts. Heard through rekordbox's output: a chime (`rbglitch tone <s> <device> 0 -20`) on an output nobody can hear, deck 1's input switched off/on/off/on/off live, and the listener heard it exactly in the "on" parts. Emulator test tools/win/emu/test_linein.py (224 / 219 checks). Not run: a real capture endpoint (the raw-stream open, Windows' microphone privacy switch), a turntable, unplugging a USB device, a device rekordbox holds in ASIO or exclusive mode. Since 2026-12-12 the input's tempo for its loops (0.9.1) as on mac, optional: `DjSystem::getInputThruBPMManager`, the BPMManager's detector +0x180, `AutoBPMDetectorUnit::getBPM` (a leaf nothing calls: MSVC inlined it) and the unit's own buffer +0x220 (cut to the block around processBlock); checked by disassembly in 7.2.20 and 7.3.0, and verified in 7.2.19 on 2026-12-14 (linein.out.json); the scanner finds them in 7.2.20 and 7.3.0 from 7.2.19's signatures (until then lines of their .add files). A detector whose vtable isn't AutoBPMDetectorUnit's isn't read. Run in 7.3.0 under Wine (a drum loop on a virtual input, test commands): 120.24 / 133.33 BPM from rekordbox, loops of 4.000 beats and whole beats with LOOP IN / OUT; emulator checks in test_linein.py (252 on 7.2.19, 247 on 7.2.20 and 7.3.0). Since 2026-12-13 the deck's TAP / BPM display for an input, as on mac (optional): VirtualDeckPanel::setExternalInput / isExternalInput, the deck array +0x448, the TapComp +0x358 (label +0x140, AUTO +0x148, TAP +0x150, manager +0x158, listener +0x130), the manager's listener array +0x198, INPUT THROUGH +0x670, setVisible slot +0x58, setJustificationType, onBPMChanged and onAutoBpmCalculated through their secondary bases (adj 304 / 352), the width from getScreenBounds' inlined getLocalBounds (+0x40, `win:width`). The two load checks that let a track load over the display are plain calls on Windows (MSVC kept PlayerComponent::isExternalInput: 7.2.20 0x14197f960, called from loadSongFile at 0x14263565a and handleMessageDragAndDrop at 0x1425ffed5; 7.3.0 0x1419c9160 from 0x14271a5da / 0x1426e4e55), and the display is only used where both are hooked. Verified in 7.2.19 too (2026-12-14, linein.out.json); the scanner finds them in 7.2.20 and 7.3.0. Run in 7.3.0 under Wine: a 126 BPM drum loop on deck 1's input showed 126 with AUTO / TAP inside the jog, no INPUT THROUGH; a track load over it was not tried (tracks don't load onto decks in the Wine prefix copies) |
| xfadelock | on (2026-11-20), built and checked offline; ran in rekordbox 7.3.0 under Wine on Linux on 2026-12-13, not yet on a PC (the button right of the on-screen crossfader, the lock holding the crossfader in the middle against a mouse drag, a lock with the crossfader off centre putting it back, unlocked it follows the drag; the pickup of a controller's crossfader not run: no controller) (tools/win/verify/xfadelock.out.json); its emulator test (`tools/win/emu`: the slot search, the fields, lock and pickup) passes on 7.2.19 and 7.2.20. MSVC gives the three methods the mod swaps no slot in the primary vtable: each overrides a virtual of a secondary base and sits only in that base's vtable, taking that subobject as `this` (mac's `__ZThn<N>_` thunks). `DjMixerUnit::setCrossFaderPosition` 0x142da6770 is slot 13 of the mixer control interface's vtable (subobject 344; mac 384), `CrossFaderComp::eventAbsoluteValueChanged` 0x14186bd40 slot 3 of the device listener's (256), `sliderValueChanged` 0x14186b580 slot 1 of the Slider::Listener's (240); `handleAsyncUpdate` 0x14186bf30 (504; mac 552) names the field recipes, `DjEngineIF::setCrossFader` 0x14253ec50. The mod finds each slot at run time: the method's address in rekordbox's `.rdata`, taken only in the vtable whose RTTI locator (the word before the vtable) names that class and the subobject offset the table's `adj` line gives (each address is in exactly one slot in 7.2.19 and 7.2.20). Fields of the whole object: the crossfader's DeviceComponent +0x298 (mac 0x2c8), its Slider +0x230 (0x260), the position it last set +0x2d8 (0x308). The button is a child window of rekordbox's main window drawn with GDI+ (mods/xfadelock_win.cpp). The scanner finds all of it in 7.2.20 (the same code and offsets) |
| usbplayed | on (2026-12-03): verified offline (tools/win/verify/usbplayed.out.json, 7.2.19; retable carries it to 7.2.20 and 7.3.0). `ViewBrowsePlayedColorComponent::buttonClicked` 0x141d8c5e0 is only in its `juce::Button::Listener` vtable (subobject +0xf0, slot 1), found with `rbm::msvcVtableSlot`; `clearAllPlayedStatus` 0x1421847b0 (state +0x44, row cache +0x88, bit 3 of +0x3f8); PlayHistoryManager at UiPlayer+0x5c8, +0x28 = ePlayerID + 1 as on mac. Emulator test tools/win/emu/test_usbplayed.py (50/50 on 7.2.19, 7.2.20, 7.3.0). On the PC (7.2.19): loads, a collection track's countdown reaches the hook, the list file is read at startup, rekordbox's played reset with Cancel keeps it and with OK forgets it. With a real stick (same day): a stick track played on deck 1 was marked in the stick's list and kept after a restart (docs/usb-played.md) |
| usbphrases | on (2026-11-27, run on the PC with a real stick on 7.2.19 and 7.2.20): verified offline (tools/win/verify/usbphrases.out.json) and its emulator test (`tools/win/emu/test_usbphrases.py`: fields against rekordbox's code, rekordbox's own `ConvUSB_ScrambleSongStruct` against the mod's unmasking, the slot swap, a stick track fed through rekordbox's own `loadSongStructInfoFromDb`, `setSongStructInfo` and the `edit` command's `setPhraseId` writing nothing) passes on 7.2.19 and 7.2.20. Run on the PC with a real USB stick on 7.2.19: both test tracks' phrases on deck 3, a real analysis' `PSSI` (30 phrases), a collection track left alone, `edit 3` refused, master.db/-wal/-shm and all 632 collection ANLZ files unchanged, eject clears. 7.2.20 the same with the stick after a replug (rekordbox's eject also ejects the stick from Windows): 7 and 30 phrases on deck 3, a collection track on deck 4 left alone, `edit 3` refused, master.db/-wal/-shm and the 632 ANLZ files identical from after startup to before quitting. The bar under a deck's overview needs rekordbox's *Phrase (full waveform)* (`showPhraseFull`); `showPhrase` alone draws only the enlarged waveform's. MSVC: the controller's `getRowDataTrack` is slot 0x40 (7.2.20: 0x48; mac 0x48 / 0x50), the "analysed here" flag is dword +0x400 mask 0x10000 (mac byte +0x402 bit 0; a `win:` constant), `SongStructInformation` song id +0x38, count +0x54, dirty +0x58 (mac +0x48 / +0x64 / +0x68); the row type and the flag word are anchored on `DatabaseMediator::overwrite_export` 0x141fbfc10. Devices: `RemovableDeviceDetector` (0x141e6b9a0) lists removable drives, fixed drives on a DN_REMOVABLE parent and mapped network drives, yet a FAT32 VHD and a mapped share were not listed: test with a real stick |
| stemcache's stems on demand and kept stems | on (2026-11-26), built and checked offline, then run on the test PC the same day (stems on demand: the mute resets logged for the right deck, the first chunk, the wait, an on-screen mute starting the rest; keep=chosen: a deck's track in memory only) (tools/win/verify/stems.out.json: `DjSystem::getPlayerControl` 0x142d76680, `DjPlayerStreamingEventSender`'s three forwarders in slots 82-84 and its player field +0x50). `stemcache_keep` is platform-neutral code. `stemcache_ondemand` swaps three slots of the player's control vtable, on Windows only once the option is switched on; its emulator test (`tools/win/emu/test_stemcache.py`: the swap, the replacements through rekordbox's own forwarders, the deck a control belongs to, the wait with rekordbox's `threadShouldExit`) passes on 7.2.19 and 7.2.20, where the scanner finds every address by itself |
| stemcache's playhead-first and lazy model | on (2026-11-27): the playhead's chunk first (`requestSeparateAt` 0x142d07160, `DjEngineIF::getPlayingTime` 0x14253bb80, in tools/win/verify/stems.out.json; the scanner finds both in 7.2.20; `test_stemcache.py`), not yet run on a Windows machine, and only with `stemcache_ondemand` on, since only then are the stem controls followed there. `stemcache_lazy_model` (rekordbox's own stem model held back until needed, `AudioPartLibrary::s_library` stand-ins) ran on the test PC: 5.4 → 4.5 GB idle with the speed setting, and the Preferences engine switch was tested. `stemcache_quick` (a window at the playhead) is macOS only (docs/stems.md): it needs the separator's internals on Windows, about 30 entries none of which the table has (AudioPartSeparator's vtable, getStreamAt, the two managers' update, SparseSet::addRange x2, the separator's handle / uri / model / stem count / streams / length / sample and byte sets / priority lists / lock, the output stream's setPosition and write slots, DjPlayerUnitState::refAudioSource, the StretchableAudioSource slots, AudioPartReader's fileRead slot and its source / data / uri fields), and it runs inside the separator's engine calls: not a small port. stemcache's status-bar message (`stem_banner`, windows-optional) is only shown where core/spotifyread.cpp can't read Spotify tracks, which Windows can; it needs the StatusBarComponent::showMessage call in UiPlayer::showTrackSeparationCautionIfNeeded as a hook site, not looked for |
| badge's settings window | on (2026-11-26), shared code and page (WebView2), not yet opened in WebView2 on a Windows machine. Its data paths ran in rekordbox 7.3.0 under Wine on Linux on 2026-12-13 through the browser hook (`PLATENDOOS_UI_OPEN`, a stand-in that only records the URL; the page fetched and driven with curl): the about and settings pages served, their state sent as events, a `set` from the page written to config.txt, a rekordbox toggle from the page (Controller > Deck, *Allow BEAT/BPM SYNC with double/half BPM.*) set in rekordbox (syncrate's `state` read the engine's flag as 1 afterwards), `command-badge state` and `command-prefs scan` writing badge-state.json and prefs-state.json |
| fontcache, midipoll, screeninfo | mac-only: fixes for macOS APIs (Core Text, CoreMIDI, NSScreen) |
| relayout | ported 2026-12-13, **off by default** (`.untested = "win"`: `relayout=1`), part 3 only: hidden panels wait with `resized()` / `lookAndFeelChanged()` until they show. Part 1 is AppKit's (mods/relayout_mac.mm); part 2 (button images kept) stays macOS only: its measured cost was CoreGraphics' list of bitmap contexts, and rekordbox for Windows (JUCE 8.0.8) makes those images as Direct2D images; not measured there. MSVC's slots: juce::Component's vtable (one destructor slot, no virtual-base word) has visibilityChanged +0x60, lookAndFeelChanged +0xc0, paint +0xf0, resized +0x138 (separate `ret 0` functions), the same in all seven classes (the table's `vt:` lines, which the scanner already had). Each class's slots are swapped only where they hold the table's addresses of the methods (19 functions per build, compared with the Mac's by strings, fields and calls, and between 7.2.19, 7.2.20 and 7.3.0 instruction by instruction: tools/win/verify/relayout.out.json; the scanner finds them in 7.2.20 and 7.3.0 from 7.2.19's signatures, all but `juce::Component::visibilityChanged`, a lone `ret 0` that stays in the `.add` files). Emulator test tools/win/emu/test_relayout.py (66 checks on 7.2.19, 7.2.20 and 7.3.0): the slots against Component's own vtable and the RTTI, init's swap, a hidden panel's resized() / lookAndFeelChanged() put off and run at its next paint or when made visible, the tick catching up a panel that shows unpainted, `relayout_hidden=0` and the mod off passing through. Run in 7.3.0 under Wine (2026-12-13): "hidden panels wait with their layout until they show (7 kinds)", at launch 64 sampler slots, 960 user pad views, 256 hot cue pads and others put off. The same 19 steps with relayout=0 and relayout=1, a screenshot after each (xdotool on the test's own display): sampler panel opened and closed (twice, before and after the layout changes), the mix point link panel opened and closed, deck 1's pads switched to BEAT JUMP (PlayCuePanel) and back to HOT CUE, 2-deck horizontal, 2-deck vertical, 4-deck vertical, 4-deck horizontal: the deck, mixer and panel area pixel for pixel the same in every step (ImageMagick compare, 3 % fuzz: 0 pixels; only the browser's list differed, another playlist being selected). Not driven: the lighting panel (greyed out in this account's plan), the grid editor, a window resize (no window manager: xdotool's resize clips the window, rekordbox doesn't lay it out), Export / Performance (switching to EXPORT crashed rekordbox under Wine in WININET.dll with relayout=0, the same crash as in a dump of this prefix from before these mods; EXPORT -> PERFORMANCE with relayout=1 was fine). No crash with relayout on. Not yet on a PC |
| idlewake | ported 2026-12-13, **off by default** (`.untested = "win"`: `idlewake=1`); each part's table entries are optional, so a build without them runs without that part. 1, the MIDI thread: MidiOutputHelper::run's call of WaitableEvent::wait(double) (hook `midiout_wait`), fields event +0x248, wait +0x224 / first value +0x228, keep-alive +0x230, its time +0x240, the priority list's size +0x2f8 (mac 0x208/0x1e4/0x1f0/0x200/0x298); sendPriorityMessage tests +0x224 against +0x228 and signals +0x248 as on mac. 2, the meters: MSVC moved LevelMeter's two startTimer calls into one function both draw paths (OpenGL drawTextures and the software draw) call; its tail jump to startTimer(1) is the hook (`hook meter_timer jmp`), the level +0x340 (timerCallback clears it), the timer +0xf0. 3, the envelope followers: EnvelopeGeneratorArray's processBlock is slot 2 (+0x10, after the overload processBlock(float*, float*, int)), swapped only when it holds the table's address; fields as on mac (0x10, 0x20, 0x2c); getEnvelopePtr / getAverage are uncalled leaves (idlewake_check only). All checked by disassembly in 7.2.20 and 7.3.0, and in 7.2.19 on 2026-12-14 (the same code; tools/win/verify/idlewake.out.json); the scanner finds them in 7.2.20 and 7.3.0 from 7.2.19's signatures, all but getEnvelopePtr, an 8-byte leaf nothing calls, which stays in the `.add` files (without it only idlewake_check is missing). Emulator test tools/win/emu/test_idlewake.py (66 checks on 7.2.19, 7.2.20 and 7.3.0; tools/win/emu/avx.py runs the few AVX / FMA instructions Unicorn lacks): rekordbox's run() loop through the hooked site, its sendPriorityMessage signalling only once the mod moved the wait field, the meter's timer function and timerCallback, two real arrays (rekordbox's constructor and createEnvelope) fed the same audio through the mod and the original with identical envelopes, the skip after 2,000,000 silent samples, idlewake_check. Run in 7.3.0 under Wine (2026-12-13, about 15 minutes over two launches): idle "1788 meter timer restarts left out; envelope blocks 0 run, 5166 skipped" per 10 s; with white noise into deck 1 through linein the channel's meter moved ("891 meter timer restarts left out; envelope blocks 1740 run, 0 skipped") and fell back to zero when the input stopped; idlewake_check: "146398 left the envelopes as they were, 0 changed them"; no MIDI device there (0 MIDI wake-ups); no crash. CPU of the idle rekordbox process over 60 s: 172 % of a core and about 5700 context switches a second with idlewake on and off alike: Wine's own drawing dominates, so this says nothing about Windows. Not yet on a PC |
| syncrate | ported 2026-12-05, **off by default** (`.untested = "win"`: `syncrate=1` until it has run on a PC; the test PC was off, and the move below needs the FLX4, which is at the Mac). Built and checked offline only. Addresses and fields verified in tools/win/verify/syncrate.out.json (7.2.19; retable carries all of them to 7.2.20 and 7.3.0): `getSyncRate` (the pick) 0x142e1b760, `reqResetToggleSyncRate` 0x142e1d0b0, `DjEngineIF::isSync` 0x14253e2c0; the DjPlayerUnit's dispatcher at +0x2b8 (mac +0x2d0), in the dispatcher the master's PlayHeadInfo +0x248, the requirements +0x270, the status +0x280 (its "by hand" byte +0xf), the rate +0x290; in the requirements the thresholds +0x38/+0x40 and the half/double flag +0x4c; the master BPM at the PlayHeadInfo's +0 (mac +8); the behaviour's state +0x58. MSVC inlined `BehaveDispatcher::refBehavior()`: the active behaviour is the dispatcher's pointer at +0xc8 (`win:behaviour`, its own dummy at +0xd0 otherwise). Classes are told by MSVC's RTTI (mods/rtti.h: the complete object locator before the vtable; the whole DjPlayerUnit is its IDjPlayerControl subobject less the locator's offset, 344). Emulator test tools/win/emu/test_syncrate.py (45 checks on 7.2.19, 7.2.20, 7.3.0): the fields against rekordbox's code (toggleSyncRate, the pick, reqResetToggleSyncRate; the dispatcher's own getSyncRate run on a fake dispatcher), the 50 ms main-thread timer, a re-pick after 0.25 s, what is left alone (hand-set rate, half/double off, a dummy or no behaviour, BEAT SYNC off, an unnatural pick), BPM sync, a control without the sender, the `state` command, the switch-off on thresholds that make no sense. 2026-12-13: every syncrate and flx4-move name checked by disassembly in 7.2.20 and 7.3.0 (the same code in both, the 7.2.19 field values; vtable methods by their RTTI vtable and slot, the others by neighbours, strings and callers), put into test tables by hand (the regenerated tables get them from the signatures): emulator tests syncrate 45 and flx4move 50 checks on both. In rekordbox 7.3.0 under Wine on Linux both mods load with them, `state` reads the four decks' DjPlayerUnit, dispatcher, behaviour (UnsyncableBehavior on empty decks), rate x1 and the half/double flag (0, then 1 once rekordbox's setting was switched on); a re-pick and the move itself were not run: tracks didn't load onto decks in that Wine prefix (with the released 0.9.0 DLL too) |
| quickframe | mac-only: settings of rekordbox's CAMetalLayer; the Windows build draws through OpenGL (its frame pacing was not looked at) |
| outputsync | ported 2026-12-13, **off by default** (`.untested = "win"`: `outputsync=1`). PC MASTER OUT with a controller of rekordbox's mix-device list goes through rekordbox's own two-device combiner, a Windows-only class (RTTI `.?AVAudioIODeviceCombiner@rb@@`, a juce::Thread that runs the engine and queues each device's share of a block). `DeviceDefs::isCombinerTarget` (7.3.0 0x142537f40, 7.2.20 0x142452e20) is false for "PIONEER XDJ-AERO" and otherwise `getMixDeviceTargetIndex(name) >= 0` (a 34-name list, DDJ-FLX4 at 27); `SettingIF::setMixDeviceSetup` (0x141ea2a10) stores it in the setup's +0x90 (the unit +0x80, the PC speakers +0x88, +0x91 `isPioneerWASAPIExclusiveDevice`); `rb::AudioDeviceManager::setAudioDeviceSetup` (0x142e1cd70; 7.2.20 0x142d37dd0, the same 789 instructions) then, for the name "Pioneer MIX ASIO" (rekordbox's own name for the combined device, the Windows twin of the Mac's "rekordbox Aggregate Device") with +0x90 set, opens the unit through "Windows Audio (Exclusive Mode)" (+0x91) or "ASIO" and the speakers through "Windows Audio" (`createCombineDevice`, slot 7: device 0 the speakers, device 1 the unit). (A first look on 2026-12-13 read isCombinerTarget's result the wrong way round and took "Pioneer MIX ASIO" for a Pioneer driver; both were wrong.) Each device's thread copies its block out in `DeviceWrapper::audioDeviceIOCallbackWithContext`: slot 1 of the wrapper's vtable (7.3.0 0x141092e30, 7.2.20 0x141069d80; the mod finds the slot by the function's address in the vtable whose RTTI locator names `.?AUDeviceWrapper@AudioIODeviceCombiner@rb@@`, and swaps it). After rekordbox's copy the mod delays the quicker device's channels in a ring and adds the metronome. `win:` fields (tools/win/verify/outputsync.out.json: 7.2.19, checked 2026-12-14, the same instructions as 7.2.20 and 7.3.0): wrapper +0x10 the combiner (its sample rate +0x268), +0x18 the device, +0x30 set for the unit (addDevice 0x14108ea50); the device's `getOutputLatencyInSamples` is slot 0xa0 (rb WASAPI device: +0x28c, ASIO: +0xd4), read through the device's own vtable on the audio thread. The combiner and the device are checked by RTTI on every callback (another class: the mod logs it and stays off). Emulator test tools/win/emu/test_outputsync.py (43 checks on 7.2.19, 7.2.20 and 7.3.0): the table, the slot and fields against rekordbox's RTTI and code, the swap, auto (15 ms from the latencies), `outputsync_ms=50` changed in place without a gap, a negative Fine-tune delaying the speakers, the switch off, the metronome on both devices at the same frame, the class check. Under Wine (a pulse null sink named DDJ-FLX4) rekordbox lists "DDJ-FLX4 WASAPI" and probes it in exclusive mode but never opens it, so the combiner did not run there; not run on a PC. Not on Windows: the Preferences row, Refresh audio devices, drift compensation, the clocks log |

## Status (rekordbox 7.2.20, table 6AFC1795-66AA000)

Tested on the x64 PC on 2026-11-19 from the unpacked installer in `C:\rb\rb720` (not installed), next to the
installed 7.2.19, with a test install in `C:\rb\platendoos720`.

- With only what the scanner finds (an unknown build, 14049 of 14067 parts): 24 of the 27 mods on, 85 of 135
  hooks. Off: spotifyapi, spotifyfix, stemcache, because 7.2.20's code changed at their hooks.
- With the shipped table (`tools/win/tables/rekordbox-6AFC1795-66AA000.tbl` = the scan + 11 hand-checked lines
  from `tools/win/verify/rekordbox-6AFC1795-66AA000.add`): all 27 mods on, 104 of 135 hooks, 360 addresses, 109 fields, the same as 7.2.19.
  Run there: a Spotify playlist re-analysed (bettergrid, betterkey, genres, streamio), deck loads of Spotify tracks with HTDemucs stems (stemcache's `stem_sep4` hit), multisort (Key
  then BPM, blue header), a download through spotifydl's hook, the client token handed over by spotifyfix, and
  34 playlist requests through spotifyapi's lock hooks on six threads (counted with cdb breakpoints on the sites).
- Not seen executing on 7.2.20 (checked by disassembly only): spotifyapi's lookup pair (`sp_lookup_enter/exit`:
  nothing tried made rekordbox ask for tracks by id), spotifyfix's second token site and its logout guard (no
  logout was made; unlike 7.2.19, 7.2.20 doesn't call `requestLogOut` at start).
- What changed in 7.2.20: `Service::getPlaylistTracks` / `getLookupTracks` rewritten (the 401 handling logs now),
  `AudioPartSeparator::start` split up, `requestLogOut` logs, the Client's fields moved by 0x40-0x60 (its callback
  table from +0x88 to +0xc8), and a newer Spotify library (1.37.0, was 1.26.1) with new `[SpotifyLifecycle]`
  log lines.
- The build of 2026-11-19 afternoon (core's `startupTask`, the beat-stage hold-back of the stems, "Genre first", the
  rules under "Speed") ran there and on the installed 7.2.19: 27 mods, 104 of 135 hooks; a track analysed from the
  Analysis window (18.9 s for a new 7.8-minute track: stream wait 3.4 s, audio pass 8.7 s, beat job 7.2 s,
  all of it Beat This!); "Genre first" filled the empty Genre field 8-12 s after the analysis for 12 of 13 tracks (the
  model was unsure about one); "betterstems: waited 4.2 s for an analysis' beat stage" when a deck load and its
  analysis overlap.
- 2026-11-19 evening: the table has one field more (110; flx4's remembered tempo fader position, UiPlayer +0x5d4,
  which the scanner finds in 7.2.20 by itself: 14050 of 14068 parts). The 7.2.20 copy was not started with it: the
  field was checked by disassembly there (the same code as 7.2.19, where it ran).
- 2026-11-19 night: a Spotify track read on one of the mods' own threads crashed 7.2.20 on the first track it had to download
  (reproduced on the PC: access violation reading 0x1ed at rekordbox.exe+0x2fee7a1). 7.2.20's
  `DownloadManager::syncDownload` (0x142fee380; 7.2.19's 0x142f34570 has no such loop) waits up to 30 s
  (300 x `Sleep(100)`) calling `getCurrentThread()` and reading its stop flag (`Thread+0x1ed` on Windows, mac
  +0x1ad) without a null check: null on the mods' own threads. Fixed as on the Mac by core/jucethread.cpp's
  `JuceThreadScope` (pseudo-mod "jucethread"; 4 lines in the .add file: `getCurrentThread` 0x142b30a50,
  `getCurrentThreadHolder` 0x142b30e40 with its result through rcx, the name String at `Thread+0x8`, the flag at
  +0x1ed). Windows inlines `getCurrentThreadId`: the code calls `GetCurrentThreadId()` (zero-extended, as
  `ThreadLocalValue::get` 0x140f162e0 does). Run on the PC: 19 new Spotify tracks of a 50-track playlist read on the mods' threads, 2-5 s
  each, no crash, "rbmods: the mods' threads stand in for juce threads where rekordbox needs one"; 374 addresses,
  112 fields, the same 27 mods. Its four names are verified in 7.2.19 too since the same night (tools/win/verify/tidymenu.out.json: the same code), so jucethread is on there as well and the scanner finds them in 7.2.20 (the .add lines went); all mods load.
- 2026-11-19 late: tidymenu ported (see its row above). Both builds then: 28 mods (the 27 + tidymenu), 104 hooks in
  place, 378 addresses, 115 fields; the 7.2.20 table is the scan (14064 of 14082 parts) + 11 hand-checked lines.
- 2026-11-20: xfadelock ported (see its row above): 5 addresses, 3 fields and 4 `adj` lines more in both editions' 7.2.19 tables; the scanner finds all 12 in 7.2.20 (14072 of 14090 parts, full edition), no hand-checked lines needed.
- spotifystart (the 7.2.19 start-up stall) does nothing on 7.2.20 ("not this rekordbox build, nothing patched"),
  and isn't needed: 4 plain and 9 modded starts of 7.2.20 all had "SDK Initialization successful" about 0.3 s
  after `createClient`, no "timed out waiting for client initialization" (plain 7.2.19 stalled 2 of 4).

## Status (rekordbox 7.3.0, table 6B07A990-6816000)

7.3.0 (7.3.0.0379, installer of 2026-11-27) tested on the x64 PC on 2026-12-03 from the unpacked installer in
`C:\rb\rb730` (not installed), with a test install in `C:\rb\platendoos730` made by the patcher
(`PLATENDOOS_SOURCE` / `PLATENDOOS_DEST`); the Pioneer data was backed up first (`C:\rb\backup-pioneer-before-7.3.0`).

- The scanner on its own (7.2.19's signatures): 14180 of 14205 parts, but two names **wrong**, not missing:
  `DatabaseMediator::analyzeCollectionLoad` (its one loose prologue line matched 0x1424fdb30 as well as the real
  0x142063fb0) and `iTunesBridge::isReadingMusinApp` (the fallback line picked the `CAnalyzerIF` singleton getter:
  7.3.0 made a jne short). patcher/retable.h now lets a hook site found by its own bytes vote for the function it
  sits in (the caller its `hookcall` line names): `analyzeCollectionLoad` becomes a tie and is left out instead of
  wrong (7.2.19 and 7.2.20 scans unchanged). A `.add` file can now drop a wrong scanned line with `wrong <line>`
  (tools/win/addtable.py).
- The shipped table (`tools/win/tables/rekordbox-6B07A990-6816000.tbl` = the scan + the lines of
  `tools/win/verify/rekordbox-6B07A990-6816000.add`, each checked against 7.2.20 by disassembly): analyzer's
  `analyzeCollectionLoad` + its row-id field and both Analysis Setting calls, `coll_cancel` (MSVC duplicated the
  call into four sites), `itunes_reading`; spotifyapi's four lock sites and two functions, spotifyfix's two token
  sites and `requestLogOut` (vtable slot 0xb0), stemcache's `stem_sep4` (the same lines 7.2.20 needed).
- One field moved: usbphrases' row type / flag word, read in `DatabaseMediator::overwrite_export` (7.3.0 moved its
  locals); the signatures now find them in `getSongStructInfo` (tools/win/sigfields.txt pins).
- Result: "rekordbox build 6B07A990-6816000 (checked)", all 33 mods loaded, 104 of 159 hooks in place, 472
  addresses, 153 fields: the same as 7.2.20. Emulator tests pass on 7.2.19, 7.2.20 and 7.3.0 (linein 221, prefs 208,
  stemcache 89, usbphrases 65, xfadelock 87 checks).
- Run there: the reopened Spotify playlist and a switch to another one (spotifyapi's lock), a Spotify playlist
  analysed through the direct load path ("not asking for the analysis settings", "the Music library answered", the
  import-cancel guard), the same BPM and keys as before for re-analysed tracks, the client token handed over
  (spotifyfix), Spotify deck loads playable in 0.1 s with HTDemucs stems on DirectML and the stem cache filling,
  a clean quit (7-8 s, no crash dump). With cdb breakpoints on the patched sites rekordbox died of an illegal
  instruction right after the first `sp_tracks_enter` hit (the debugger's breakpoint on a byte the mod had
  rewritten); without the debugger the same playlist requests ran fine. So per-site hit counts were not taken:
  `sp_lookup_*`, the second token site, `requestLogOut` and the four `coll_cancel` sites are checked by
  disassembly only.
- Integrity: 7.3.0 imports exactly what 7.2.20 does and adds no new signature or tamper check (the "Program
  Tampering" strings grew 161 → 166, all header static-init copies).
- New in 7.3.0 and worth knowing for usbphrases (and a played mark for USB tracks): rekordbox updates a connected
  USB device's library by itself (OneLibrary / Device Library sync, `DeviceMasterDBController`). Not tried with a
  stick yet.
- 2026-12-05: syncrate and flx4's move ported (see their rows above): 78 parts more in the 7.2.19 signatures (both editions), and
  retable finds every one of them in 7.2.20 and 7.3.0 by itself, with the same field values (public 7.3.0: 14246 of 14272 parts; no new
  .add lines). Emulator tests on all three builds: flx4move 50, syncrate 45 checks, the others unchanged.
- 2026-12-14 (0.9.1, on the Mac): 7.2.19 verified for every new port (betterfx's Color FX Filter, EQ and isolator,
  idlewake, relayout, outputsync, linein's input tempo and its two load checks, bettergrid's collection BPM, tfpool's
  warm-up): 99 table lines (100 in the full edition), each found in 7.2.19 by disassembly and compared instruction by
  instruction with 7.2.20's (tools/win/verify/{betterfx,idlewake,relayout,linein,outputsync,bettergrid,tfpool}.out.json;
  idlewake's and relayout's are new files).
  7.2.19 differs only in values the table carries: the Color FX filter's PARAMETER knob +0x2e0 (7.2.20: 0x2e8) and
  its on flag +0x3b4 (0x3c4), as on the Mac's 7.2.19; `rekordboxDBController::modTrackBpm` is vtable slot 139
  (7.2.20: 140). No code change.
  Tables and signatures regenerated on the Mac (the alpha's were 0.9.0's plus hand-added lines): 7.2.19's table from
  the verification (public edition 14013 addresses, 264 fields, 110 hooks; full 14014 / 287 / 112), its signatures
  (18211 lines; full 18282), and the 7.2.20 and 7.3.0 tables = what the scanner finds from those signatures (public
  14386 and 14377 lines; full 14407 and 14398) plus the hand-checked lines of the .add files (19 for 7.2.20, 29 for
  7.3.0). Against 0.9.0's shipped tables: no line gone, none changed, 99 more per build (100 in the full edition).
  The scanner now finds 91 of the 99 new lines in 7.2.20 and 7.3.0 by itself, each agreeing with the hand-checked
  value; those lines (92 per .add file in the full edition) were taken out of the .add files. 8 new-port lines stay
  hand-checked in both, because the signatures can't carry them: EqualizerNXS2::setParameter's three band fields (a
  small leaf without unwind info that the table has no address for), the three EQ tables `mp_s_vr_eqtbl` /
  `mp_mid_LowQ_eqtbl` / `mp_mid_Gain_eqtbl` (the code reaches them relative to the image base, not rip-relative),
  `EnvelopeGenerator::getEnvelopePtr` (an 8-byte leaf nothing calls; idlewake_check only) and
  `juce::Component::visibilityChanged` (a lone `ret 0`). A rekordbox build newer than 7.3.0 needs those eight
  checked by hand again; until then betterfx's EQ, idlewake's check and relayout stay off on it.
  Emulator tests pass on all three builds with the regenerated tables (checks on 7.2.19 / 7.2.20 / 7.3.0, one number
  where they are the same): betterfx 118, bettergrid 16, flx4move 50, idlewake 66, linein 252 / 247 / 247,
  outputsync 43, prefs 229 / 208 / 208, relayout 66, stemcache 89, syncrate 45, tfpool 14, usbphrases 65,
  usbplayed 50, xfadelock 87. The Windows build (both editions) cross-compiles on the Mac.
  Tool fixes: tools/win/match/offsets_src.py skipped `Offset` declarations that end in a macro (`0 PART_OPT}`,
  `0 BFX_FIELD}`), which left betterfx's and idlewake's `vt:` lines out of 7.2.19's table; maketable.py writes a
  field that two declarations name once; tools/win/emu/test_betterfx.py has 7.2.19's constructors and runs on a
  Python older than 3.13 (no math.fma).
  Nothing new ran on a Windows PC (the test PC wasn't reachable): betterfx, idlewake, relayout, outputsync, syncrate
  and flx4's move stay off by default on Windows until they have.

Where Windows inlined a mac hook's target, the Windows site is a different call with its own hook signature
(`#ifdef _WIN32` in the mod), recorded in tools/win/verify/win2.out.json ("why"). A table may list several
`hook` lines for one name (the same call in each inlined copy). A hook a mod can do without on Windows is named
in a `// windows-optional: ...` comment in its source (tools/win/hookmods.py), so the mod stays on.
