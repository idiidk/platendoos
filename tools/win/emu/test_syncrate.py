"""syncrate (mods/syncrate.cpp) on Windows, in the emulator.

Real code: the DLL's init and its repeating main-thread timer (core's everyOnMain on the main-thread window, fired by
WM_TIMER through its real window procedure), the mod's look/check (RTTI by rtti.h against the exe's real complete
object locators: the sender, the DjPlayerUnit found as the whole object of its IDjPlayerControl subobject, the
dispatcher, the behaviour), the "state" test command; from rekordbox.exe: the dispatcher's getSyncRate (it must read
the rate where the mod does) and the vtables, RTTI and code the field checks below read.
Python stand-ins: the DjEngineIF singleton and its isSync / getDjSystem / existMaster / getMaster, DjSystem's
getPlayerControl, SlaveDjPlayerStateReqirements::getSyncRate (rekordbox's pick: its fields are checked in its code),
reqResetToggleSyncRate (it queues a task to the audio thread: recorded), rbm::deckBpm and rbm::deckCount.
Not covered: rekordbox's audio thread taking the re-pick (needs a running engine on Windows).
"""
import struct

import capstone
import msvc

M = "syncrate.cpp"
WM_TIMER = 0x113


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    dis = lambda a, n=0x180: [f"{mn} {op}" for _, _, mn, op in md.disasm_lite(bytes(e.mem_read(a, n)), a)]
    TD = lambda name: msvc.type_descriptor(exe, name)
    PICK = "__ZNK6rbxfrm29SlaveDjPlayerStateReqirements11getSyncRateERKNS_13DjPlayerStateEPKNS_12PlayHeadInfoE"
    RESET = "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher22reqResetToggleSyncRateEv"
    TOGGLE = "__ZN6rbxfrm12DjPlayerUnit14toggleSyncRateEv"

    # ---- the table: what the DLL resolved ------------------------------------------------------------------------
    for addr, name in [("A_djSystem", "__ZNK8djengine10DjEngineIF11getDjSystemEv"),
                       ("A_playerControl", "__ZNK8DjSystem16getPlayerControlEi"),
                       ("A_isSync", "__ZNK8djengine10DjEngineIF6isSyncENS_15EnPlayerChannelE"),
                       ("A_pickRate", PICK), ("A_resetRate", RESET),
                       ("A_existMaster", "__ZNK8djengine10DjEngineIF11existMasterEv"),
                       ("A_getMaster", "__ZNK8djengine10DjEngineIF9getMasterEv")]:
        t.eq(r.addr(addr, M), A(name), f"{addr} resolved from the table")
    want = {"O_senderControl": "__ZN6rbxfrm28DjPlayerStreamingEventSender16setPartMuteStateENS_9audiopart4PARTEb|ldr x0|0",
            "O_unitDispatcher": f"{TOGGLE}|ldr x0|0",
            "O_master": "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher14updateSyncRateEv|ldr x0|0",
            "O_reqs": "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher15setMultiBpmSyncEb|add x0|0",
            "O_status": "__ZN6rbxfrm27DjSyncSlaveBehaveDispatcher22changeBehaviorIfNeededEPKNS_12PlayHeadInfoE|add x19|1",
            "O_rate": "__ZNK6rbxfrm27DjSyncSlaveBehaveDispatcher11getSyncRateEv|ldr x0|0",
            "O_hand": "__ZN6rbxfrm19DjSyncSlaveBehavior21onResetToggleSyncRateEPKNS_12PlayHeadInfoE|ldr x8|0",
            "O_lo": f"{PICK}|ldr x19|0", "O_hi": f"{PICK}|ldr x19|1", "O_multi": f"{PICK}|ldr x0|0", "O_playBpm": f"{PICK}|ldr x21|1",
            "O_behState": "__ZN6rbxfrm19DjSyncSlaveBehavior14updateSyncRateEPKNS_12PlayHeadInfoE|ldr x19|0",
            "O_behavior": f"{RESET}|win:behaviour|0"}
    v = {}
    for name, key in want.items():
        v[name] = r.table_value("off", key)
        t.eq(r.offset(name, M), (v[name], True), f"{name} = {v[name]:#x} from the table")

    # ---- independent of the table: rekordbox's own code reads the same fields -----------------------------------
    unit_vts = msvc.class_vtables(exe, TD(".?AVDjPlayerUnit@rbxfrm@@"))
    disp_vts = msvc.class_vtables(exe, TD(".?AVDjSyncSlaveBehaveDispatcher@rbxfrm@@"))
    # DjPlayerUnit::toggleSyncRate: an IDjPlayerControl method; its `this` is that subobject, the dispatcher read from it
    ctl_off = next((o for o, vt in unit_vts.items() if msvc.vtable_slots(exe, vt, A(TOGGLE))), None)
    ops = dis(A(TOGGLE), 0x20)
    t.check(ctl_off is not None and f"mov rcx, qword ptr [rcx + {v['O_unitDispatcher'] - ctl_off:#x}]" in ops,
            f"toggleSyncRate (subobject +{ctl_off}) reads the dispatcher at the unit's +{v['O_unitDispatcher']:#x}", ops[:3])
    ops = dis(A(PICK))
    t.check(f"cmp byte ptr [rcx + {v['O_multi']:#x}], 0" in ops, f"getSyncRate: half/double flag at +{v['O_multi']:#x}", ops[8:12])
    t.check(f"vmulsd xmm0, xmm7, qword ptr [rsi + {v['O_lo']:#x}]" in ops and f"vmulsd xmm0, xmm7, qword ptr [rsi + {v['O_hi']:#x}]" in ops,
            f"getSyncRate: thresholds at +{v['O_lo']:#x} / +{v['O_hi']:#x}")
    t.check(v["O_playBpm"] == 0 and "mov rbx, r8" in ops and "vmovsd xmm7, qword ptr [rbx]" in ops,
            "getSyncRate: the master's BPM at the PlayHeadInfo's +0 (its third argument)")
    ops = dis(A(RESET), 0x200)
    t.check(any(f"[rbx + {v['O_behavior']:#x}]" in o or f"[rdi + {v['O_behavior']:#x}]" in o or f"[rsi + {v['O_behavior']:#x}]" in o
                for o in ops), f"reqResetToggleSyncRate reads the behaviour pointer at +{v['O_behavior']:#x}")
    # the dispatcher's own getSyncRate, run: it must return the rate the mod reads
    get_rate = A("__ZNK6rbxfrm27DjSyncSlaveBehaveDispatcher11getSyncRateEv")
    rate_sub = next((o for o, vt in disp_vts.items() if msvc.vtable_slots(exe, vt, get_rate)), None)
    probe = msvc.fake_instance(e, exe, None, 0x400, disp_vts)
    e.wf64(probe + v["O_rate"], 2.0)
    t.check(rate_sub is not None and e.call(get_rate, probe + rate_sub, ret="f64") == 2.0,
            f"rekordbox's getSyncRate (subobject +{rate_sub}) returns the double at +{v['O_rate']:#x}")

    # ---- rekordbox's side ---------------------------------------------------------------------------------------
    st = {"ft": 133000000000000000, "sync": [False] * 4, "pick": 1.0, "bpm": [0.0] * 4, "master": -1, "resets": [],
          "picks": [], "timers": {}}
    e.set_api("GetSystemTimePreciseAsFileTime", lambda e: e.w64(e.arg(0), st["ft"]))
    e.set_api("SetTimer", lambda e: st["timers"].__setitem__(e.arg(1), e.arg(2) & 0xFFFFFFFF) or e.arg(1))
    e.set_api("KillTimer", lambda e: st["timers"].pop(e.arg(1), None) and 1)
    r.dev_files()
    engine, system = e.alloc(0x100), e.alloc(0x100)

    def deck(kind="sender"):
        """A deck's objects with their real vtables: unit, dispatcher, behaviour (BeatSyncBehavior), requirements."""
        d = {"unit": msvc.fake_instance(e, exe, None, 0x800, unit_vts), "disp": msvc.fake_instance(e, exe, None, 0x400, disp_vts)}
        d["ctl"] = d["unit"] + ctl_off
        d["sender"] = msvc.fake_instance(e, exe, TD(".?AVDjPlayerStreamingEventSender@rbxfrm@@"), 0x200)
        e.w64(d["sender"] + v["O_senderControl"], d["ctl"])
        d["beh"] = msvc.fake_instance(e, exe, TD(".?AVBeatSyncBehavior@rbxfrm@@"), 0x200)
        d["reqs"], d["status"], d["ph"] = e.alloc(0x100), e.alloc(0x40), e.alloc(0x40)
        d["state"], holder = e.alloc(0x100), e.alloc(8)
        e.w64(holder, d["state"])
        e.w64(d["beh"] + v["O_behState"], holder)
        e.w64(d["unit"] + v["O_unitDispatcher"], d["disp"])
        e.w64(d["disp"] + v["O_reqs"], d["reqs"])
        e.w64(d["disp"] + v["O_master"], d["ph"])
        e.w64(d["disp"] + v["O_behavior"], d["beh"])
        e.wf64(d["disp"] + v["O_rate"], 1.0)
        e.wf64(d["reqs"] + v["O_lo"], 2 / 3)
        e.wf64(d["reqs"] + v["O_hi"], 1.5)
        e.w8(d["reqs"] + v["O_multi"], 1)
        e.wf64(d["ph"] + v["O_playBpm"], 128.0)
        d["control"] = d["sender"] if kind == "sender" else d["ctl"]
        return d

    decks = [deck(), deck("control"), deck(), deck()]
    hand = lambda d: e.r8(decks[d]["disp"] + v["O_status"] + v["O_hand"])
    rate = lambda d, x: e.wf64(decks[d]["disp"] + v["O_rate"], x)

    def pick(e):
        st["picks"].append((e.arg(0), e.arg(1), e.arg(2)))
        return st["pick"]

    hook = e.hook
    hook(A("__ZN4juce15SingletonHolderIN8djengine10DjEngineIFENS_15CriticalSectionELb0EE3getEv"), lambda e: engine)
    hook(r.sym("rbm::engine"), lambda e: engine)
    hook(r.sym("rbm::deckCount"), lambda e: 4)
    hook(r.sym("rbm::deckBpm"), lambda e: float(st["bpm"][e.arg(0) & 3]))
    hook(A("__ZNK8djengine10DjEngineIF11getDjSystemEv"), lambda e: system)
    hook(A("__ZNK8DjSystem16getPlayerControlEi"), lambda e: decks[e.arg(1) & 3]["control"])
    hook(A("__ZNK8djengine10DjEngineIF6isSyncENS_15EnPlayerChannelE"), lambda e: int(st["sync"][e.arg(1) & 3]))
    hook(A("__ZNK8djengine10DjEngineIF11existMasterEv"), lambda e: int(st["master"] >= 0))
    hook(A("__ZNK8djengine10DjEngineIF9getMasterEv"), lambda e: st["master"] & 0xFFFFFFFF)
    hook(A(PICK), pick)
    hook(A(RESET), lambda e: st["resets"].append(e.arg(0)) or 0)

    # init: its timer waits for core's main-thread window, which starts with rekordbox (startMainThread)
    e.w8(S("g_on"), 1)
    e.call(S("init"))
    t.check(any("syncrate: a synced deck rekordbox dropped" in l for l in r.log), "init logs what the mod does", r.log[-1:])
    e.call(r.sym("rbm::plat::startMainThread"))
    main_wnd = next(h for h, w in e.windows.items() if w.get("class") == "platendoos.main")
    ids = [i for i, ms in st["timers"].items() if ms == 50]
    t.check(len(ids) == 1, "one 50 ms main-thread timer", st["timers"])
    tid = ids[0] if ids else 0

    def tick(n=1, dt=0.05):
        for _ in range(n):
            st["ft"] += int(dt * 1e7)
            e.send_message(main_wnd, WM_TIMER, tid)

    # ---- 1. a synced deck at x0.5, rekordbox now picks x1, the natural one: re-picked after 0.25 s steady ---------
    st["sync"] = [False, False, True, False]
    st["master"] = 0
    st["bpm"] = [128.0, 0.0, 126.0, 0.0]
    rate(2, 0.5)
    st["pick"] = 1.0
    tick(4)
    t.eq(st["resets"], [], "0.2 s: not yet (it waits for 0.25 s of the same pick)")
    t.check(st["picks"] and st["picks"][-1] == (decks[2]["reqs"], decks[2]["state"], decks[2]["ph"]),
            "rekordbox's pick asked with the requirements, the deck's state and the master's PlayHeadInfo",
            [tuple(hex(x) for x in p) for p in st["picks"][-1:]])
    tick(2)
    t.eq(st["resets"], [decks[2]["disp"]], "then reqResetToggleSyncRate on deck 3's dispatcher (the whole object)")
    t.eq(hand(2), 1, "...with the dispatcher's 'by hand' flag set first (as onResetToggleSyncRate wants it)")
    t.check(any("syncrate: deck 3: automatic rate x0.5, rekordbox picks x1" in l for l in r.log), "log: deck 3 re-picked", r.log[-1:])
    # rekordbox takes it: the rate is x1, the flag cleared: nothing more
    rate(2, 1.0)
    e.w8(decks[2]["disp"] + v["O_status"] + v["O_hand"], 0)
    tick(10)
    t.eq(len(st["resets"]), 1, "rate x1 = the pick: left alone")

    # ---- 2. what is left alone -------------------------------------------------------------------------------------
    def quiet(what, setup, undo, n=10):
        st["resets"].clear()
        rate(2, 0.5)
        setup()
        tick(n)
        t.eq(st["resets"], [], what)
        undo()
        rate(2, 1.0)

    quiet("a hand-set x0.5 (flag set by the user) stays", lambda: e.w8(decks[2]["disp"] + v["O_status"] + v["O_hand"], 1),
          lambda: e.w8(decks[2]["disp"] + v["O_status"] + v["O_hand"], 0), n=30)
    quiet("half/double sync off in rekordbox: left alone", lambda: e.w8(decks[2]["reqs"] + v["O_multi"], 0),
          lambda: e.w8(decks[2]["reqs"] + v["O_multi"], 1))
    dummy = msvc.fake_instance(e, exe, TD(".?AVDummyDjSlaveBehavior@rbxfrm@@"), 0x200)
    quiet("the dispatcher's behaviour a DummyDjSlaveBehavior (master / not following): left alone",
          lambda: e.w64(decks[2]["disp"] + v["O_behavior"], dummy), lambda: e.w64(decks[2]["disp"] + v["O_behavior"], decks[2]["beh"]))
    quiet("no behaviour pointer: left alone", lambda: e.w64(decks[2]["disp"] + v["O_behavior"], 0),
          lambda: e.w64(decks[2]["disp"] + v["O_behavior"], decks[2]["beh"]))
    quiet("BEAT SYNC off: left alone", lambda: st["sync"].__setitem__(2, False), lambda: st["sync"].__setitem__(2, True))
    quiet("the pick x1 is not the natural rate (master's track at 64 BPM): left alone", lambda: st["bpm"].__setitem__(0, 64.0),
          lambda: st["bpm"].__setitem__(0, 128.0))
    bpm_sync = msvc.fake_instance(e, exe, TD(".?AVBpmSyncBehavior@rbxfrm@@"), 0x200)
    e.w64(bpm_sync + v["O_behState"], e.r64(decks[2]["beh"] + v["O_behState"]))
    st["resets"].clear()
    rate(2, 0.5)
    e.w64(decks[2]["disp"] + v["O_behavior"], bpm_sync)
    tick(6)
    t.eq(st["resets"], [decks[2]["disp"]], "a BpmSyncBehavior (BPM sync) follows the master too: re-picked")
    e.w64(decks[2]["disp"] + v["O_behavior"], decks[2]["beh"])
    e.w8(decks[2]["disp"] + v["O_status"] + v["O_hand"], 0)
    rate(2, 1.0)

    # ---- 3. a player control that is the unit's own IDjPlayerControl (no sender in between) -------------------------
    st["sync"] = [False, True, False, False]
    st["bpm"] = [128.0, 252.0, 0.0, 0.0]
    st["pick"] = 2.0
    st["resets"].clear()
    tick(6)
    t.eq(st["resets"], [decks[1]["disp"]], "deck 2 (control without a sender) at x1, rekordbox picks x2 (track 252 BPM): re-picked")
    rate(1, 2.0)
    e.w8(decks[1]["disp"] + v["O_status"] + v["O_hand"], 0)

    # ---- 4. the test command -------------------------------------------------------------------------------------
    r.commands["syncrate"] = ["state"]
    tick()
    lines = [l for l in r.log if l.startswith("syncrate: deck ") and "BEAT SYNC" in l]
    t.check(any("deck 2: BEAT SYNC on, .?AVBeatSyncBehavior@rbxfrm@@, rate x2, hand flag 0, rekordbox picks x2, master 128.00 BPM, track 252.00 BPM, half/double 1" in l
                for l in lines), "'state' logs deck 2's behaviour (its MSVC RTTI name), rate, flag, pick, BPMs", lines[-4:])

    # ---- 5. offsets that make no sense switch it off for good --------------------------------------------------------
    st["sync"] = [True, False, False, False]
    e.wf64(decks[0]["reqs"] + v["O_lo"], 0.25)
    tick()
    t.check(any("syncrate: deck 1: rate 1, thresholds 0.25 / 1.5 are not what was expected" in l for l in r.log),
            "thresholds not 2/3 and 3/2: switched off", r.log[-1:])
    e.wf64(decks[0]["reqs"] + v["O_lo"], 2 / 3)
    st["sync"] = [False, False, True, False]
    rate(2, 0.5)
    st["pick"] = 1.0
    st["resets"].clear()
    tick(10)
    t.eq(st["resets"], [], "...and stays off")
