"""tfpool (mods/tfpool.cpp) on Windows, in the emulator: the warm-up and the hook that notes madmom's call.

Real code: the DLL's warmUp (the noted lines, its thread, the two madmom::analyze calls with Strings it makes in raw
storage) and rbm_hook_tf_madmom (handing the call on); from rekordbox.exe: madmom::analyze itself (the table's
address), its prologue and the dispatch on the flag, which reads the arguments where the mod put them, and its own
juce::String constructor (the mod's JStr).
Python stand-ins: the noted file (plat::openFile / fgets / fclose), madmom's two bodies (the model runs: they record
the String, L, R, the rate and the frame count they get), the result's move, juce::String's copy constructor and
destructor (recorded: each of the mod's Strings must be destroyed exactly once, by madmom::analyze, as MSVC's callee
does, and never by the mod).
Not covered: TensorFlow (a real model load and run need rekordbox's DLLs), the note file on disk.
"""
import re

import capstone
from juce import Juce

M = "tfpool.cpp"
NS = "`anonymous namespace'::"
PATHS = ["C:\\Program Files\\rekordbox\\rekordbox 7.3.0\\detect_beat\\model7",
         "C:\\Program Files\\rekordbox\\rekordbox 7.3.0\\detect_beat\\model8"]


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    MAD = "__ZN6madmom7analyzeEN4juce6StringES1_PfS2_ixb"
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    dis = lambda a, n=0x200: list(md.disasm_lite(bytes(e.mem_read(a, n)), a))

    t.eq(r.addr("A_madmom", M), A(MAD), "A_madmom resolved from the table")
    hk = [l.split() for l in open(r.table_path) if l.startswith("hook tf_madmom ")]
    t.check(len(hk) == 1 and int(hk[0][4], 16) + exe.base == A(MAD), "the table's tf_madmom site calls madmom::analyze", hk)
    site = exe.base + int(hk[0][3], 16)
    ins = dis(site, 5)[0]
    t.check(ins[2] == "call" and int(ins[3], 16) == A(MAD), f"site {site:#x}: call madmom::analyze", ins)
    j = Juce(r)

    # ---- madmom::analyze's own code: what it calls ------------------------------------------------------------------
    code = dis(A(MAD), 0x180)
    code = code[:next(i for i, c in enumerate(code) if c[2] == "ret")]
    calls = [int(op, 16) for _, _, mn, op in code if mn == "call" and re.match(r"0x[0-9a-f]+$", op)]
    # copy(a), body1, move, copy(b), body2, move, [vector free], dtor, dtor
    copy, body1, move = calls[0], calls[1], calls[2]
    body2 = next(c for c in calls[3:] if c not in (copy, move))
    dtor = calls[-1]
    t.check(calls.count(copy) == 2 and calls.count(move) == 2 and calls.count(dtor) >= 2 and body1 != body2,
            "madmom::analyze: String copy, two bodies, the result's move, the String destructor at the end", [hex(c) for c in calls])
    st = {"bodies": [], "copies": [], "dtors": [], "jdtors": 0, "moves": 0}

    def body(which):
        def f(e):   # model7's (result tmp, String copy, L, R, rate, frames), model8's without the rate
            rate, frames = (e.arg(4) & 0xFFFFFFFF, e.arg(5)) if which == 1 else (None, e.arg(4))
            st["bodies"].append((which, j.text(e.r64(e.arg(1))), e.arg(2), e.arg(3), rate, frames))
            return e.arg(0)
        return f
    e.hook(body1, body(1))
    e.hook(body2, body(2))

    def copy_ctor(e):
        st["copies"].append(e.arg(1))
        e.w64(e.arg(0), e.r64(e.arg(1)))
        return e.arg(0)
    e.hook(copy, copy_ctor)
    e.hook(dtor, lambda e: st["dtors"].append(e.arg(0)) or 0)
    e.hook(move, lambda e: st.__setitem__("moves", st["moves"] + 1) or e.arg(0))
    e.hook(r.sym("rbm::JStr::~JStr"), lambda e: st.__setitem__("jdtors", st["jdtors"] + 1) or 0)

    # ---- 1. the hook: madmom's call goes on unchanged ---------------------------------------------------------------
    e.w8(S("g_noted"), 1)   # (noted already: rbm_tf_note returns at once, no file)
    res, a, b, L, R = e.alloc(0x40), e.alloc(8), e.alloc(8), e.alloc(64), e.alloc(64)
    e.w64(a, j.string(PATHS[0]))
    e.w64(b, j.string(PATHS[1]))
    got = e.call(S("rbm_hook_tf_madmom"), res, a, b, L, R, 44100, 176400, 1)
    t.eq(got, res, "rbm_hook_tf_madmom returns madmom's result pointer")
    t.eq(st["bodies"], [(1, PATHS[0], L, R, 44100, 176400)], "...madmom::analyze got L, R, 44100 Hz, 176400 frames, the flag (model7's body, the first String)")
    t.eq(sorted(st["dtors"]), sorted([a, b]), "...and destroyed the caller's two Strings itself (the hook destroyed nothing)")
    t.eq(st["jdtors"], 0, "...no JStr destructor in the hook")

    # ---- 2. the warm-up ------------------------------------------------------------------------------------------
    for k in st:
        st[k] = [] if isinstance(st[k], list) else 0
    lines = [p + "\n" for p in PATHS] + ["44100\n", "0\n"]
    fake = e.alloc(0x40)
    r.dev_files("C:\\Users\\dj\\AppData\\Roaming\\rekordbox-mods")
    e.hook(r.sym("rbm::plat::openFile"), lambda e: fake if e.cstr(e.arg(1)) == "r" else 0)

    def fgets(e):
        if e.arg(2) != fake or not lines:
            return 0
        e.mem_write(e.arg(0), lines.pop(0).encode() + b"\0")
        return e.arg(0)
    e.hook(r.sym("fgets"), fgets)
    e.hook(r.sym("fclose"), lambda e: 0)
    e.w32(r.sym(NS + "g_loaded", M), 0)
    clock = {"t": 10 ** 9}   # (the thread's 3 s sleep: every clock read moves time on by 10 ms)

    def tick_clock(e, a):
        clock["t"] += 10 ** 5
        e.w64(a, clock["t"])
        return 1
    e.set_api("QueryPerformanceCounter", lambda e: tick_clock(e, e.arg(0)))
    e.set_api("QueryPerformanceFrequency", lambda e: e.w64(e.arg(0), 10 ** 7) or 1)
    e.set_api("GetSystemTimePreciseAsFileTime", lambda e: tick_clock(e, e.arg(0)) and None)
    e.set_api("GetSystemTimeAsFileTime", lambda e: tick_clock(e, e.arg(0)) and None)
    e.enable_threads()
    e.call(S("warmUp"))
    e.run_threads()
    t.check(any(l.startswith("tfpool: warmed up in ") for l in r.log), "log: tfpool: warmed up in ...", r.log[-3:])
    t.eq([(w, s, rate, n) for w, s, _, _, rate, n in st["bodies"]], [(2, PATHS[1], None, 176400), (1, PATHS[0], 44100, 176400)],
         "warm-up: the noted flag's model (0: model8, the second String) first, then the other, 4 s at 44100 Hz each")
    t.check(all(l and rr and l != rr for _, _, l, rr, _, _ in st["bodies"]), "...with the noise in L and R")
    t.eq(st["moves"], 2, "...the result moved into the mod's buffer twice")
    t.eq(len(st["dtors"]), 4, "...madmom::analyze destroyed four Strings (two per call)")
    t.eq(st["jdtors"], 0, "...and the mod destroyed none of them itself (MSVC: the callee does)")
