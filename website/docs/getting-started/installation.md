# Installation

The **platendoos patcher** installs platendoos for the rekordbox already on your computer. Nothing to build.

[Download the latest release](https://github.com/idiidk/platendoos/releases/latest) and pick your file:

| | File |
|---|---|
| **macOS** | `platendoos-patcher-mac-<version>.zip` |
| **Windows** | `platendoos-windows-<version>.zip` |

## macOS

1. Unzip it and open **platendoos patcher**.
2. macOS refuses the first time (the patcher isn't notarised): open *System Settings > Privacy & Security* and
   click **Open Anyway**.
3. Wait for **Ready to install**, untick any mods you don't want, and click **Install**. It takes seconds.
4. Click **Start platendoos** (later: **platendoos** in `~/Applications`, your home folder's Applications).
5. On the first start macOS asks about the microphone: click **Allow**. Until you do, rekordbox waits at its start.

<figure class="shot mid"><img src="/img/patcher-ready.webp" alt="The platendoos patcher on macOS: rekordbox 7.3.0 found, every check green, Ready to install, the mods list and options"><figcaption>Every check green: ready to install.</figcaption></figure>

::: details What the patcher makes
`~/Applications/platendoos.app`: a copy of rekordbox whose program is patched to load the mods, with the mods'
models and windows, the DDJ-FLX4 mapping and an inverted icon, signed for your Mac. On APFS the copy takes no
extra disk space. rekordbox itself isn't changed.

<figure class="shot mid"><img src="/img/patcher-done.webp" alt="The patcher after installing: platendoos is installed, with the steps it took"><figcaption>Done, with every step listed.</figcaption></figure>
:::

::: warning Intel Macs are beta
The patcher works there too, but platendoos has only been tested under Rosetta so far. [Details](/internals/intel-mac).
:::

## Windows

1. Unzip it anywhere and keep the `platendoos` folder whole.
2. Close rekordbox.
3. Run **platendoos patcher.exe**. If SmartScreen warns: **More info > Run anyway**.
4. Wait for **Ready to install**, choose your mods (and a desktop shortcut if you like), and click **Install**.
5. Start **platendoos** from the Start menu.

<figure class="shot mid"><img src="/img/patcher-win.webp" alt="The patcher on Windows: rekordbox 7.3.0 found, a table for this build, the macOS-only mods greyed out"><figcaption>On Windows the macOS-only mods are greyed out.</figcaption></figure>

platendoos goes to `%LOCALAPPDATA%\Programs\platendoos` with a Start menu entry. rekordbox's own files aren't
changed, except its DDJ-FLX4 mapping when that option is ticked (Windows asks for permission; the original is put
back on uninstall). The mods' windows need WebView2, which Windows 11 has built in.

You can also skip installing: start `platendoos.exe` straight from the unzipped folder.

## The options

| Option | What it does |
|---|---|
| DDJ-FLX4 mapping | Adds decks 3 and 4 and stem controls to rekordbox's FLX4 mapping. Needs the [flx4](/mods/flx4) mod. |
| Desktop shortcut | Windows only. |
| Portable copy: with my library and settings | See [A portable copy](#a-portable-copy-usb-stick). |
<!--@private install-options-->

Your mod choices are saved in the [config file](/guides/settings), so you can change them later in the
Preferences window too.

## After a rekordbox update

Run the patcher again: the button then says **Update**.

- **7.2.19, 7.2.20, 7.3.0:** every mod on.
- **A newer version:** the patcher warns, and any mod that doesn't fit switches itself off. The rest work. The
  PLATENDOOS chip then says *untested rekordbox build*.
- **Too different:** the patcher says so and changes nothing. Use plain rekordbox until a new patcher is out.

## Uninstalling

Run the patcher and click **Uninstall**. Your library and settings stay. To remove everything the mods kept too,
delete these folders afterwards:

| | macOS | Windows |
|---|---|---|
| Config | `~/Library/Application Support/rekordbox-mods/` | `%APPDATA%\rekordbox-mods\` |
| Caches | `~/Library/Caches/rekordbox-mods/` | `%LOCALAPPDATA%\rekordbox-mods\cache\` |
| Log | `~/Library/Logs/rekordbox-mods.log` | `%LOCALAPPDATA%\rekordbox-mods\rekordbox-mods.log` |
<!--@private install-folders-->

## A portable copy (USB stick)

**Portable copy…** makes a `platendoos` folder you can take to another computer: its own rekordbox, the mods and
everything they write, all inside the folder. Nothing is installed on the other computer, and a rekordbox there
never sees the copy.

1. Close rekordbox, open the patcher and click **Portable copy…**. Choose the stick or any folder.
2. On the other computer, start **platendoos.exe** or **platendoos.app** in that folder.
3. Log in to rekordbox: logins are never copied.

With **Portable copy: with my library and settings** ticked (the default), the copy starts with your library,
analysis, settings, mappings and the mods' settings. Untick it for a fresh rekordbox.

::: details Good to know about portable copies
- **Not copied:** logins, the mods' caches (made again when needed) and your music files. Tracks keep their paths,
  so on another computer a track plays only if it's at the same place (or on the stick under the same drive
  letter or volume name).
- **From there on it's separate:** changes in the copy stay in the copy. Making the copy again keeps its library;
  delete its `data` folder to take yours anew.
- **macOS:** the stick must be APFS or Mac OS Extended. For an exFAT stick, make an APFS disk image on it (Disk
  Utility: *File > New Image > Blank Image*) and put the copy in there. On a Mac that never ran rekordbox, the first
  start asks for an administrator password (rekordbox's own first-start step).
- **Status:** tested on a Mac's own disk and under Wine; not yet from a stick on a second Mac or on a real PC.
:::

## From the command line

The patcher works without its window too:

```sh
"platendoos patcher.app/Contents/MacOS/platendoos patcher" --check      # or --install, --uninstall
"platendoos patcher.app/Contents/MacOS/platendoos patcher" --portable /Volumes/STICK
```

On Windows: `"platendoos patcher.exe" --check > check.txt` (it's a window program, so redirect the output).
`--portable-fresh <folder>` makes a fresh portable copy. `--check` exits with 0 when it can install.

Next: [first steps](./first-steps).
