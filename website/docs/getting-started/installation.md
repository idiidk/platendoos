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
3. Wait for **Ready to install** and click **Install**. It takes seconds. (To leave mods out first: **Choose…** next to
   **Mods**.)
4. Click **Start platendoos** (later: **platendoos** in `~/Applications`, your home folder's Applications).
5. On the first start macOS asks about the microphone: click **Allow**. Until you do, rekordbox waits at its start.

<figure class="shot mid"><img src="/img/patcher-ready.webp" alt="The platendoos patcher on macOS: rekordbox 7.3.0 found, all checks passed, Install on this Mac chosen, Ready to install"><figcaption>All checks passed: ready to install.</figcaption></figure>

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
4. Wait for **Ready to install** and click **Install** (**Choose…** next to **Mods** to leave some out).
5. Start **platendoos** from the Start menu.

<figure class="shot mid"><img src="/img/patcher-win.webp" alt="The patcher on Windows: rekordbox 7.3.0 found, Install on this PC chosen, with a desktop shortcut option"><figcaption>On Windows: the same, with a desktop shortcut.</figcaption></figure>

platendoos goes to `%LOCALAPPDATA%\Programs\platendoos` with a Start menu entry. rekordbox's own files aren't
changed, except its DDJ-FLX4 mapping when that option is ticked (Windows asks for permission; the original is put
back on uninstall). The mods' windows need WebView2, which Windows 11 has built in.

You can also skip installing: start `platendoos.exe` straight from the unzipped folder.

## The options

| Option | What it does |
|---|---|
| DDJ-FLX4 mapping | Adds decks 3 and 4 and stem controls to rekordbox's FLX4 mapping. Needs the [flx4](/mods/flx4) mod. |
| Desktop shortcut | Windows only. |
| With my library and settings (portable copy) | See [A portable copy](#a-portable-copy-usb-stick). |
| With my rekordbox login (portable copy) | The copy starts logged in. See [A portable copy](#a-portable-copy-usb-stick). |
| For Apple Silicon Macs only (portable copy) | Mac: about 1 GB smaller. See [A portable copy](#a-portable-copy-usb-stick). |
<!--@private install-options-->

Your mod choices are saved in the [config file](/guides/settings), so you can change them later in the
Preferences window too. In the **Mods** chooser you can filter by name and reset everything with **Defaults**; while
the patcher is working it blocks closing the window, and **Copy details** copies the step log if you need to report
a problem.

## After a rekordbox update

Run the patcher again: the button then says **Update**.

- **7.2.19, 7.2.20, 7.3.0:** every mod on.
- **A newer version:** the patcher warns, and any mod that doesn't fit switches itself off. The rest work. The
  PLATENDOOS chip then says *untested rekordbox build*.
- **Too different:** the patcher says so and changes nothing. Use plain rekordbox until a new patcher is out.

## Choosing the rekordbox version

The patcher uses the newest rekordbox 7 installed. To make platendoos from another one, click the path under the
rekordbox version at the top: the list has every installed rekordbox, and **Choose another rekordbox…** takes one
from anywhere, for example a version unpacked from its installer. **Install** and **Portable copy** both use the
one chosen.

On Windows, a platendoos installed from another rekordbox than the newest keeps starting that one (until it is
removed; then it starts the newest).

## Uninstalling

Run the patcher, click **Uninstall**, and click again to confirm. Your library and settings stay. To remove
everything the mods kept too, delete these folders afterwards:

| | macOS | Windows |
|---|---|---|
| Config | `~/Library/Application Support/rekordbox-mods/` | `%APPDATA%\rekordbox-mods\` |
| Caches | `~/Library/Caches/rekordbox-mods/` | `%LOCALAPPDATA%\rekordbox-mods\cache\` |
| Log | `~/Library/Logs/rekordbox-mods.log` | `%LOCALAPPDATA%\rekordbox-mods\rekordbox-mods.log` |
<!--@private install-folders-->

## A portable copy (USB stick)

**Portable copy** makes a `platendoos` folder you can take to another computer: its own rekordbox, the mods and
everything they write, all inside the folder. Nothing is installed on the other computer, and a rekordbox there
never sees the copy.

1. Close rekordbox, open the patcher, choose **Portable copy** and click **Make portable copy…**. Choose the stick
   or any folder.
2. On the other computer, start **platendoos.app** (Mac) or **platendoos.exe** (Windows) in that folder.

It goes on the stick you already use for rekordbox's players: exFAT and FAT32 work, on a Mac too, next to your
exported music. For a stick that runs on both systems, make the copy with the Mac patcher on a Mac and with the
Windows patcher on a PC, into the same folder.

| Option | Ticked (the default) | Unticked |
|---|---|---|
| With my library and settings | Starts with your library, analysis, settings, mappings and the mods' settings. | A fresh rekordbox. |
| With my rekordbox login | Starts logged in to your rekordbox account, on any computer. | No login in the copy: rekordbox asks you to log in. |
| For Apple Silicon Macs only (Mac) | About 1 GB smaller: rekordbox's Intel half is left out, so the copy doesn't open on an Intel Mac. | Runs on any Mac. |

::: warning The login is on the stick
With the login option, whoever has the stick can use your rekordbox account in it. Make the copy again with the
option unticked (that takes the login off the stick and keeps the copy's library), or delete
its `data` folder, before you give the stick away.
:::

**Audio stays with the computer.** The audio device, its routing and buffer size, and the window's place are kept
for each computer the copy runs on. On a computer that has rekordbox installed, the copy starts with that
rekordbox's audio setup; elsewhere with rekordbox's defaults. What you change in the copy is remembered for that
computer.

::: details Good to know about portable copies
- **Not copied:** the streaming services' logins (Spotify, Tidal, …), the mods' caches (made again when needed)
  and your music files. Tracks keep their paths, so on another computer a track plays only if it's at the same
  place (or on the stick under the same drive letter or volume name). Music exported to the stick for rekordbox's
  players shows up under Devices as always.
- **From there on it's separate:** changes in the copy stay in the copy. Making the copy again keeps its library
  and login (unticked, the login option takes the login out); delete its `data` folder to take yours anew.
- **Mac and Windows on one stick** each keep their own library and settings (track paths differ between the two),
  and share the login: the one that isn't logged in takes it from the other.
- **FAT32** holds no file of 4 GB or more; a library that big needs exFAT.
- **Size on a Mac:** about 1.5 GB with *for Apple Silicon Macs only*, 2.6 GB for any Mac, plus your library.
- **macOS:** on a Mac that never ran rekordbox, the first start asks for an administrator password (rekordbox's
  own first-start step).
- **Status:** tested on a Mac with exFAT and FAT32 disk images standing in for a stick (made, started logged
  in, a track played from the same "stick" under Devices) and with rekordbox for Windows under Wine (the
  Windows copy took the Mac copy's login and started without the login window). Not yet tried on a second
  computer or a real stick.
:::

## From the command line

The patcher works without its window too:

```sh
"platendoos patcher.app/Contents/MacOS/platendoos patcher" --check      # or --install, --uninstall
"platendoos patcher.app/Contents/MacOS/platendoos patcher" --portable /Volumes/STICK
```

On Windows: `"platendoos patcher.exe" --check > check.txt` (it's a window program, so redirect the output).
`--portable-fresh <folder>` makes a fresh portable copy; with `PLATENDOOS_LOGIN=0` in the environment neither takes
the login along, and on a Mac `PLATENDOOS_SLIM=0` makes a copy for any Mac. `--rekordbox <rekordbox.app or
rekordbox.exe>` with any of them uses that rekordbox instead of the newest installed. `--check` exits with 0 when
it can install.

Next: [first steps](./first-steps).
