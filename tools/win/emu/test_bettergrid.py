"""bettergrid (mods/bettergrid.cpp) on Windows, in the emulator: the collection's BPM following the saved grid.

Real code: the DLL's tick and its "setbpm" test command (the queue a saved grid's tempo goes into), its call into
rekordbox; and from rekordbox.exe: rekordboxDBController::modTrackBpm itself (the table's address), with
getCashedDataIndex (the controller's row cache, a binary search by content id), on a fake controller.
Python stand-ins: the DatabaseIF singleton, mainDBController (the fake controller), core's collectionTrack (the
collection's BPM before and after), showTrackBpm (the lists' rows), the controller's own virtuals that modTrackBpm calls
(modifyBPM through the database base at +0x10, updateTrackInfoUpdated): recorded with their arguments.
Not covered: rekordbox's master.db write (modifyBPM's real body needs the database), a real analysis.
"""
import msvc

M = "bettergrid.cpp"
NS = "`anonymous namespace'::"
URI = "C:\\Music\\Track One.mp3"
CONFIG = "C:\\Users\\dj\\AppData\\Roaming\\rekordbox-mods"


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    MOD = "__ZN2db21rekordboxDBController11modTrackBpmEjjb"

    # ---- the table: what the DLL resolved ------------------------------------------------------------------------
    for addr, name in [("A_dbGet", "__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv"),
                       ("A_mainDBController", "__ZN2db16DatabaseMediator16mainDBControllerEv"),
                       ("A_modTrackBpm", MOD)]:
        t.eq(r.addr(NS + addr, M), A(name), f"{addr} resolved from the table")
    t.check(r.addr(NS + "A_dbHolder", M) != 0, "A_dbHolder resolved from the table")
    t.check(not any("no way to the collection's BPM" in l for l in r.log), "no 'no way to the BPM' line", r.log[-3:])

    # ---- rekordbox's modTrackBpm is the one the mod means: a virtual of rekordboxDBController -------------------------
    vts = msvc.class_vtables(exe, A("__ZTIN2db21rekordboxDBControllerE"))
    slots = msvc.vtable_slots(exe, vts[0], A(MOD))
    t.check(len(slots) == 1, f"modTrackBpm is one slot ({slots}) of rekordboxDBController's primary vtable", {k: hex(v) for k, v in vts.items()})

    # ---- a fake controller for rekordbox's code -----------------------------------------------------------------
    ROWID = r.table_value("off", "__ZNK2db12RowDataTrack5refIDEv|add x0|0")
    STATE = r.table_value("off", "__ZN2db21rekordboxDBController20clearAllPlayedStatusEv|ldr|0")
    CACHE = r.table_value("off", "__ZN2db21rekordboxDBController20clearAllPlayedStatusEv|ldr|1")
    st = {"vcalls": [], "base": [], "now": 1000.0, "track": {"id": 507, "bpm": 140.0}, "shown": []}

    def recorder(slot, sub):
        def f(e):
            (st["base"] if sub else st["vcalls"]).append((slot * 8, e.arg(0), e.arg(1) & 0xFFFFFFFF, e.arg(2) & 0xFFFFFFFF))
            return 0
        return f
    ctl = e.alloc(0x400)
    e.w64(ctl, e.vtable([e.py_func(recorder(i, False)) for i in range(0x200)]))
    e.w64(ctl + 0x10, e.vtable([e.py_func(recorder(i, True)) for i in range(0x200)]))   # its database base
    e.w32(ctl + STATE, 0)
    ids = [12, 507, 900]                                                       # the row cache, sorted by id
    rows = [e.alloc(0x500) for _ in ids]
    for row, i in zip(rows, ids):
        e.w32(row + ROWID, i)
        e.w32(row + 0x3a8, 14000)
    arr, data = e.alloc(0x20), e.alloc(8 * len(rows))
    for k, row in enumerate(rows):
        e.w64(data + 8 * k, row)
    e.w64(arr, data)
    e.w32(arr + 8, len(rows))
    e.w32(arr + 0xc, len(rows))
    e.w64(ctl + CACHE, arr)

    dbif, mediator = e.alloc(0x100), e.alloc(0x100)
    e.w64(dbif, mediator)
    e.hook(A("__ZN4juce15SingletonHolderIN2db10DatabaseIFENS_15CriticalSectionELb0EE3getEv"), lambda e: dbif)
    e.hook(A("__ZN2db16DatabaseMediator16mainDBControllerEv"), lambda e: ctl if e.arg(0) == mediator else 0)

    def collection(e):  # bool collectionTrack(const std::string& uri, CollectionTrack* out): MSVC layout of the struct:
        uri, out = msvc.read_string(e, e.arg(0)), e.arg(1)  # id +0, analysed +4, title +8, artist +40, bpm +72, key +80
        if uri != URI:
            return 0
        if out:
            e.w32(out, st["track"]["id"])
            e.wf64(out + 72, st["track"]["bpm"])
        return 1
    e.hook(r.sym("rbm::collectionTrack"), collection)
    e.hook(r.sym("rbm::showTrackBpm"), lambda e: st["shown"].append((msvc.read_string(e, e.arg(0)), e.farg(1))) or 0)
    e.hook(r.sym("rbm::now"), lambda e: float(st["now"]))
    e.hook(r.sym("rbm::browserListViewer"), lambda e: 0)
    r.dev_files(CONFIG)

    def tick(n=1):
        for _ in range(n):
            st["now"] += 1.1
            e.call(S("tick"))

    # ---- 1. a grid at 128 BPM saved for a track rekordbox called 140 ----------------------------------------------
    r.commands["bettergrid"] = ["setbpm 128 " + URI]
    tick()      # (the command is read at the start of the tick, the queue handled right after)
    t.eq(st["base"], [(0x9e8, ctl + 0x10, 507, 12800)],
         "rekordbox's modTrackBpm: modifyBPM(content id 507, 12800) through the database base (this + 0x10, vtable +0x9e8)")
    upd = [c for c in st["vcalls"]]
    t.check(len(upd) == 1 and upd[0][1:3] == (ctl, 507), "...then updateTrackInfoUpdated(507) on the controller", upd)
    t.eq(e.r8(ctl + 0x7c), 1, "...the controller's 'modified' byte +0x7c set")
    t.eq([e.r32(row + 0x3a8) for row in rows], [14000, 12800, 14000], "...and the cached row of track 507 says 128.00 (+0x3a8)")
    t.check(any("the track's BPM 140.00 -> 128.00" in l for l in r.log), "log: the track's BPM 140.00 -> 128.00", r.log[-3:])
    t.eq(st["shown"][-1:], [(URI, 128.0)], "the lists' rows shown at 128")

    # ---- 2. once the collection says 128, nothing more is written ---------------------------------------------------
    st["track"]["bpm"] = 128.0   # (rekordbox's database now has it)
    n = len(st["base"])
    tick(3)
    t.eq(len(st["base"]), n, "the collection at the grid's tempo: no more writes")

    # ---- 3. rekordbox writes its own BPM again: corrected, at most 3 times per analysis ---------------------------------
    for _ in range(5):
        st["track"]["bpm"] = 140.0
        tick()
    t.eq(len(st["base"]), 3, "rekordbox's 140 again and again: written 3 times in all, then left to rekordbox")

    # ---- 4. a track not in the collection, a controller rekordbox doesn't have -------------------------------------
    r.commands["bettergrid"] = ["setbpm 100 C:\\Music\\Elsewhere.mp3"]
    tick(3)
    t.eq(len(st["base"]), 3, "a track that isn't in the collection: nothing written")
    r.commands["bettergrid"] = ["bpm " + URI]
    tick()
    t.check(any("bettergrid: bpm: 140.00 (content id 507)" in l for l in r.log), "'bpm <track>' logs the collection's BPM", r.log[-2:])
