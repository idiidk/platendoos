"""usbplayed (mods/usbplayed.cpp) on Windows, in the emulator.

Real code: the DLL's tick (both slot swaps: PlayHistoryManager's timerCallback in its real vtable through the table's
"vt:" slot, ViewBrowsePlayedColorComponent's buttonClicked in its real juce::Button::Listener vtable through
core's msvcVtableSlot scan of the exe's RTTI locators), the replacement timerCallback (the deck lookup, the device
row's path, the remembered list and its file), the lists' marking (bit 3 of the rows' flags, the repaint), the
reset's witness; and from rekordbox.exe: PlayHistoryManager::timerCallback itself (the original the mod calls on: it
must still skip a device track and add a collection track to the play history), RowDataTrack's constructor and
destructor.
Python stand-ins: the DatabaseIF singleton, DatabaseIF::getRowDataTrack (the stick's rows), mainDBController (a
controller with a row cache), PlayerAccessor::getMovableItemBasicInfo (the decks' items), core's list walk
(forEachListViewer / listRows / listRow / repaintComponent) and BrowseProperty::getBrowseType, the juce::Timer stop
and DatabaseIF::addTrackToPlayHistory that timerCallback calls, and rekordbox's buttonClicked (its modal dialog: the
test answers OK by clearing bit 3 in the cache as clearAllPlayedStatus does, or Cancel).
Not covered: rekordbox drawing the colour, a real stick (both need Windows and a USB stick).
"""
import re
import struct

import capstone
import msvc
from juce import Juce

M = "usbplayed.cpp"
NS = "`anonymous namespace'::"
DEV, OTHER_DEV = 3, 4
STICK = {1: "E:\\Contents\\Artist\\Album\\One.mp3", 2: "E:\\Contents\\Artist\\Album\\Two.mp3", 7: "E:\\Contents\\Seven.mp3"}
OTHER = {1: "F:\\Contents\\Other One.mp3"}   # another stick: the same id, another track
CONFIG = "C:\\Users\\dj\\AppData\\Roaming\\rekordbox-mods"


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(NS + n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    O = lambda name: r.offset(NS + name, M)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    dis = lambda a, n=0x100: [f"{mn} {op}" for _, _, mn, op in md.disasm_lite(bytes(e.mem_read(a, n)), a)]
    TIMER = "__ZN6djplay8UiPlayer18PlayHistoryManager13timerCallbackEv"
    CLEAR = "__ZN2db21rekordboxDBController20clearAllPlayedStatusEv"
    CLICK = "__ZN30ViewBrowsePlayedColorComponent13buttonClickedEPN4juce6ButtonE"

    # ---- the table: what the DLL resolved ------------------------------------------------------------------------
    for addr, name in [("A_historyVt", "__ZTVN6djplay8UiPlayer18PlayHistoryManagerE"),
                       ("A_colourVt", "__ZTV30ViewBrowsePlayedColorComponent"),
                       ("A_colourClick", CLICK),
                       ("A_deckItem", "__ZN6browse14PlayerAccessor23getMovableItemBasicInfoEN6djplay9ePlayerIDE"),
                       ("A_getRow", "__ZN2db10DatabaseIF15getRowDataTrackEjRNS_12RowDataTrackENS_12_browse_typeEl"),
                       ("A_mainCtl", "__ZN2db16DatabaseMediator16mainDBControllerEv"),
                       ("A_browseType", "__ZNK6browse14BrowseProperty13getBrowseTypeEv")]:
        t.eq(r.addr(NS + addr, M), A(name), f"{addr} resolved from the table")
    want = {"V_historyTimer": f"__ZTVN6djplay8UiPlayer18PlayHistoryManagerE|vt:{TIMER}|0",
            "O_historyId": f"{TIMER}|ldr x19|0", "O_historyType": f"{TIMER}|ldr x19|1",
            "O_historyDeck": "__ZN6djplay8UiPlayer18PlayHistoryManagerC1Ei|str x0|1",
            "O_itemId": "__ZN6djplay8DjplayDB12createObjectEPN2db20MovableItemBasicInfoE|ldr|2",
            "O_ctlState": f"{CLEAR}|ldr|0", "O_ctlCache": f"{CLEAR}|ldr|1",
            "O_rowId": "__ZNK2db12RowDataTrack5refIDEv|add x0|0",
            "O_rowFlags": "__ZNK2db12RowDataTrack17isAnalysisEnabledEv|ldr x0|1",
            "O_lvBrowseProp": "__ZNK6browse10ListViewer14canPlayPreviewEv|add x0|0"}
    val = {}
    for name, key in want.items():
        val[name] = r.table_value("off", key)
        t.eq(O(name), (val[name], True), f"{name} = {val[name]:#x} from the table")
    ID, TYPE, DECK, STATE, CACHE, FLAGS, ROWID = (val[k] for k in ("O_historyId", "O_historyType", "O_historyDeck", "O_ctlState",
                                                                    "O_ctlCache", "O_rowFlags", "O_rowId"))
    PATH = r.table_value("off", "__ZNK2db12RowDataTrack13isSpotifyFileEv|add x0|0")  # core's trackPath

    # ---- independent of the table: rekordbox's own code reads the same fields -----------------------------------
    ops = dis(A(TIMER))
    t.check(f"cmp dword ptr [rbx + {ID:#x}], 0" in ops and f"cmp dword ptr [rbx + {TYPE:#x}], 2" in ops,
            f"timerCallback: id at +{ID:#x}, browse type at +{TYPE:#x} compared with 2 (a device)", ops[:20])
    ops = dis(A(CLEAR), 0x60)
    t.check(f"mov eax, dword ptr [rcx + {STATE:#x}]" in ops and f"mov rdx, qword ptr [rcx + {CACHE:#x}]" in ops
            and f"test byte ptr [r10 + {FLAGS:#x}], 8" in ops,
            f"clearAllPlayedStatus: state +{STATE:#x}, cache +{CACHE:#x}, bit 3 of the row flags +{FLAGS:#x}", ops)
    vts = msvc.class_vtables(exe, A("__ZTI30ViewBrowsePlayedColorComponent"))
    listener = next((off for off, vt in vts.items() if off and msvc.vtable_slots(exe, vt, A(CLICK))), None)
    t.check(listener is not None and not msvc.vtable_slots(exe, vts[0], A(CLICK)),
            f"buttonClicked sits only in the Button::Listener vtable (subobject +{listener})", {k: hex(v) for k, v in vts.items()})

    # ---- rekordbox's side ---------------------------------------------------------------------------------------
    st = {"qpc": 10 ** 9, "items": [0, 0, 0, 0], "history": [], "stopped": 0, "repaints": [], "lists": [], "answer": None,
          "dialogs": 0}
    e.set_api("QueryPerformanceCounter", lambda e: e.w64(e.arg(0), st["qpc"]) or 1)
    e.set_api("GetSystemTimePreciseAsFileTime", lambda e: e.w64(e.arg(0), 133000000000000000 + st["qpc"]))
    j = Juce(r)
    r.dev_files(CONFIG)
    files = r.files_written
    LIST = CONFIG + "/usbplayed.txt"   # (configDir() + "/...": Windows takes either separator)
    dbif, mediator = e.alloc(0x100), e.alloc(0x100)
    e.w64(dbif, mediator)

    def dev_row(e):  # DatabaseIF::getRowDataTrack(this, id, row, type, device)
        tid, row, kind, dev = e.arg(1) & 0xFFFFFFFF, e.arg(2), e.arg(3) & 0xFFFFFFFF, e.arg(4) & 0xFFFFFFFF
        tracks = STICK if dev == DEV else OTHER if dev == OTHER_DEV else {}
        if kind != 2 or tid not in tracks:
            return 0
        e.w32(row + ROWID, tid)
        e.w64(row + PATH, j.string(tracks[tid]))
        return 1

    def item(tid, kind=2, dev=DEV):
        it = e.alloc(0x40)
        e.w32(it, kind)
        e.w32(it + 4, dev)
        e.w32(it + 0x20, tid)
        return it

    # the collection controller: state 3, a row cache of 3 rows
    ctl = e.alloc(0x100)
    e.w32(ctl + STATE, 3)
    coll = [e.alloc(0x500) for _ in range(3)]
    arr = e.alloc(0x20)
    rows_ptr = e.alloc(8 * len(coll))
    for i, row in enumerate(coll):
        e.w64(rows_ptr + 8 * i, row)
        e.w32(row + ROWID, 100 + i)
    e.w64(arr, rows_ptr)
    e.w32(arr + 8, len(coll))
    e.w32(arr + 0xc, len(coll))
    e.w64(ctl + CACHE, arr)
    cbit = lambda i: bool(e.r32(coll[i] + FLAGS) & 8)
    setc = lambda i, on: e.w32(coll[i] + FLAGS, (e.r32(coll[i] + FLAGS) & ~8) | (8 if on else 0))

    # the browser's lists: (browse type, [(id, path)]) each, rows as RowDataTracks
    def make_list(kind, tracks):
        lv = e.alloc(0x200)
        rows = []
        for tid, path in tracks:
            row = e.alloc(0x500)
            e.w32(row + ROWID, tid)
            e.w64(row + PATH, j.string(path))
            rows.append(row)
        st["lists"].append((lv, kind, rows))
        return rows

    stick_all = make_list(2, [(1, STICK[1]), (2, STICK[2]), (7, STICK[7])])
    other_stick = make_list(2, [(1, OTHER[1])])
    coll_list = make_list(1, [(1, "C:\\Music\\coll.mp3")])
    marked = lambda rows: [bool(e.r32(row + FLAGS) & 8) for row in rows]

    def for_each(e):  # forEachListViewer(const std::function<void(void*, void*)>&): MSVC std::function, impl at +0x38,
        impl = e.r64(e.arg(0) + 0x38)            # its _Do_call in slot 2 takes the arguments by reference
        for lv, _, _ in st["lists"]:
            comp, lvp = e.alloc(8), e.alloc(8)
            e.w64(comp, lv + 1)
            e.w64(lvp, lv)
            e.call(e.r64(e.r64(impl) + 16), impl, comp, lvp)
        return 0

    rows_of = lambda lv: next(rows for l, _, rows in st["lists"] if l == lv)
    e.hook(A("__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv"), lambda e: dbif)
    e.hook(A("__ZN2db16DatabaseMediator16mainDBControllerEv"), lambda e: ctl)
    e.hook(A("__ZN2db10DatabaseIF15getRowDataTrackEjRNS_12RowDataTrackENS_12_browse_typeEl"), dev_row)
    e.hook(A("__ZN6browse14PlayerAccessor23getMovableItemBasicInfoEN6djplay9ePlayerIDE"), lambda e: st["items"][e.arg(0) & 3])
    e.hook(A("__ZNK6browse14BrowseProperty13getBrowseTypeEv"),
           lambda e: next(k for l, k, _ in st["lists"] if l + val["O_lvBrowseProp"] == e.arg(0)))
    e.hook(r.sym("rbm::deckCount"), lambda e: 4)
    e.hook(r.sym("rbm::forEachListViewer"), for_each)
    e.hook(r.sym("rbm::listRows"), lambda e: len(rows_of(e.arg(0))))
    e.hook(r.sym("rbm::listRow"), lambda e: rows_of(e.arg(0))[e.arg(1)])
    e.hook(r.sym("rbm::repaintComponent"), lambda e: st["repaints"].append(e.arg(0) - 1) or 0)
    # what rekordbox's timerCallback calls besides the RowDataTrack on its stack: the Timer's stop, the history
    tcalls = [int(m.group(1), 16) for o in dis(A(TIMER), 0x60) if (m := re.match(r"call (0x[0-9a-f]+)$", o))]
    e.hook(tcalls[0], lambda e: st.__setitem__("stopped", st["stopped"] + 1) or 0)
    e.hook(A("__ZN2db10DatabaseIF21addTrackToPlayHistoryEj"), lambda e: st["history"].append(e.arg(1) & 0xFFFFFFFF) or 0)

    def dialog(e):  # rekordbox's buttonClicked: the modal "reset all coloring of played tracks?"
        st["dialogs"] += 1
        if st["answer"] == "ok":
            for i in range(len(coll)):
                setc(i, False)
        return 0
    e.hook(A(CLICK), dialog)

    def tick(n=1):
        for _ in range(n):
            st["qpc"] += 3 * 10 ** 6   # 0.3 s
            e.call(S("tick"))

    def manager(tid, kind, deck_plus1):  # a PlayHistoryManager with its real vtable (as patched)
        m = e.alloc(0x38)
        e.w64(m, A("__ZTVN6djplay8UiPlayer18PlayHistoryManagerE") + 0x10)
        e.w32(m + DECK, deck_plus1)
        e.w32(m + ID, tid)
        e.w32(m + TYPE, kind)
        return m

    def countdown(m):  # its countdown ran out: juce calls timerCallback through the vtable
        e.call(e.r64(e.r64(m) + val["V_historyTimer"]), m)

    # ---- 1. the slot swaps (first tick) ---------------------------------------------------------------------------
    hvt = A("__ZTVN6djplay8UiPlayer18PlayHistoryManagerE") + 0x10
    lvt = vts[listener]
    slot = msvc.vtable_slots(exe, lvt, A(CLICK))[0]
    tick()
    t.eq(e.r64(hvt + val["V_historyTimer"]), S("onHistoryTimer"), "timerCallback's slot swapped for the mod's")
    t.eq(e.r64(S("g_origTimer")), A(TIMER), "...keeping rekordbox's timerCallback as the original")
    t.eq(e.r64(lvt + 8 * slot), S("onClickListener"), f"buttonClicked's slot {slot} in the Listener vtable swapped")
    t.eq(e.r64(S("g_origClickListener")), A(CLICK), "...keeping rekordbox's buttonClicked as the original")
    t.eq([l for l in r.log if "could not" in l], [], "no patch failed")

    # ---- 2. a collection track: rekordbox's own rule, nothing remembered --------------------------------------------
    m = manager(55, 1, 1)
    countdown(m)
    t.eq(st["history"], [55], "a collection track's countdown: rekordbox's timerCallback adds it to the history")
    t.eq(e.r32(m + ID), 0, "...and clears the manager's id")
    t.eq(LIST in files, False, "...nothing remembered")

    # ---- 3. a stick track: remembered, rekordbox still skips it ------------------------------------------------------
    st["items"] = [0, item(7), 0, 0]
    m = manager(7, 2, 2)
    countdown(m)
    t.eq(st["history"], [55], "a device track's countdown: not added to the history (rekordbox's rule)")
    t.eq(e.r32(m + ID), 7, "...its id left as rekordbox leaves it")
    t.check(any("deck 2: played E:\\Contents\\Seven.mp3 (device 3, track 7)" in l for l in r.log), "log: deck 2 played it", r.log[-3:])
    t.eq(files.get(LIST), b"7\tE:\\Contents\\Seven.mp3\n", "usbplayed.txt holds id and path")
    t.eq(st["stopped"], 2, "rekordbox's timerCallback ran both times (its Timer stop)")

    # the same id on two decks from two sticks: the manager's own deck (ePlayerID + 1) decides
    st["items"] = [item(1, dev=OTHER_DEV), 0, item(1), 0]
    countdown(manager(1, 2, 3))
    t.check(any("deck 3: played E:\\Contents\\Artist\\Album\\One.mp3" in l for l in r.log), "same id on decks 1 and 3: deck 3's (its manager says 3)", r.log[-2:])
    t.check(not any("Other One" in l for l in r.log), "...not deck 1's stick")
    st["items"] = [0, 0, 0, 0]
    countdown(manager(2, 2, 1))
    t.check(any("device track 2 played, but no deck holds it now" in l for l in r.log), "no deck holds it: nothing remembered", r.log[-1:])

    # ---- 4. the lists --------------------------------------------------------------------------------------------
    tick()
    t.eq(marked(stick_all), [True, False, True], "the stick's list: tracks 1 and 7 marked, 2 not")
    t.eq(marked(other_stick), [False], "the other stick's track 1 (another path) not marked")
    t.eq(marked(coll_list), [False], "a collection list untouched")
    t.eq(sorted(set(st["repaints"])), [st["lists"][0][0]], "only the changed list repainted")
    st["repaints"].clear()
    tick()
    t.eq(st["repaints"], [], "no change: no repaint")

    # ---- 5. the reset ------------------------------------------------------------------------------------------
    def click(answer):
        st["answer"] = answer
        sub = e.alloc(0x400) + listener   # (the subobject rekordbox's button hands its listener)
        e.call(e.r64(lvt + 8 * slot), sub, e.alloc(0x10))
        st["answer"] = None

    setc(1, True)                       # a played collection track: the witness
    click("cancel")
    t.eq((st["dialogs"], cbit(1)), (1, True), "Cancel with a played collection track: its mark stays")
    t.eq(marked(stick_all)[0], True, "...and the stick's marks stay")
    setc(1, False)
    click("cancel")                     # none played: a row's bit lent for the dialog
    t.eq([cbit(i) for i in range(3)], [False] * 3, "Cancel with no played collection track: the lent bit given back")
    t.check(not any("forgotten" in l for l in r.log), "...nothing forgotten")
    click("ok")
    t.check(any("2 played USB tracks forgotten (rekordbox's played marks were reset)" in l for l in r.log), "OK: the USB marks forgotten", r.log[-2:])
    t.eq(files.get(LIST), b"", "...usbplayed.txt emptied")
    tick()
    t.eq(marked(stick_all), [False, False, False], "...and the lists' marks cleared")

    # ---- 6. test commands ---------------------------------------------------------------------------------------
    r.commands["usbplayed"] = ["mark " + STICK[2]]
    tick(2)
    t.eq(marked(stick_all), [False, True, False], "'mark <path>' marks that row")
    r.commands["usbplayed"] = ["forget"]
    tick(2)
    t.eq(marked(stick_all), [False, False, False], "'forget' clears it")
