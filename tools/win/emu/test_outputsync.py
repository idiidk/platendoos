"""outputsync (mods/outputsync.cpp, mods/outputsync_win.cpp) on Windows, in the emulator.

Real code: the DLL's platformInit (the DeviceWrapper vtable checked by its RTTI locator, the IO callback's slot found
by its address and swapped), the replacement callback (the class checks by RTTI, the device's own latency getter
called through its real vtable, the ring delay, the metronome), replan / makePlan and the shared delays().
rekordbox's own code is read, not run, for the fields (its DeviceWrapper callback, the combiner's
getOutputLatencyInSamples and addDevice), and run for the devices' latency getters (WASAPI +0x28c, ASIO +0xd4) on fake
devices with the real vtables.
Python stand-ins: rekordbox's original DeviceWrapper callback (it writes a click train into the device's channels, as
if the combiner's thread had queued it), the settings (outputsync_lineup / _offset / _ms), QueryPerformanceCounter.
"""
import struct

import capstone
import msvc

M = "outputsync_win.cpp"
VT = "__ZTVN2rb21AudioIODeviceCombiner13DeviceWrapperE"
IO = "__ZN2rb21AudioIODeviceCombiner13DeviceWrapper32audioDeviceIOCallbackWithContextEPKPKfiPKPfiiRKN4juce28AudioIODeviceCallbackContextE"
LAT = "__ZN2rb21AudioIODeviceCombiner25getOutputLatencyInSamplesEv"
ADD = "__ZN2rb21AudioIODeviceCombiner9addDeviceEPN4juce13AudioIODeviceEb"
RATE = 48000.0
BLOCK = 480
PERIOD = 1000   # the stand-in's click train: one 1.0 every PERIOD frames, on every channel


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    # the shared file's globals (external: the PDB lists them by their decorated names)
    GLOBALS = {"g_on": "?g_on@outputsync@@3_NC", "g_metronome": "?g_metronome@outputsync@@3_NC",
               "g_broken": "?g_broken@outputsync@@3_NC", "g_canLineUp": "?g_canLineUp@outputsync@@3_NA"}
    SC = lambda n: r.sym(GLOBALS[n.split("::")[-1]])
    A = lambda n: exe.base + r.table_value("addr", n)
    TD = lambda n: msvc.type_descriptor(exe, n)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    dis = lambda a, n=0x200: [f"{mn} {op}" for _, _, mn, op in md.disasm_lite(bytes(e.mem_read(a, n)), a)]

    # ---- the table: what the DLL resolved ------------------------------------------------------------------------
    t.eq(r.addr("A_wrapperVt", M), A(VT + "+0x10"), "A_wrapperVt (the vtable's address point) from the table")
    t.eq(r.addr("A_wrapperIO", M), A(IO), "A_wrapperIO from the table")
    offs = {"O_combiner": (IO, "win:combiner", 0x10), "O_rate": (IO, "win:combiner rate", 0x268),
            "O_device": (LAT, "win:device", 0x18), "O_latencySlot": (LAT, "win:device latency slot", 0xa0),
            "O_unit": (ADD, "win:unit", 0x30)}
    for name, (fn, kind, want) in offs.items():
        t.eq(r.table_value("off", f"{fn}|{kind}|0"), want, f"the table's {kind} is {want:#x}")
        t.eq(r.offset(name, M), (want, True), f"{name} = {want:#x} resolved")

    # ---- independent of the table: rekordbox's RTTI and code ------------------------------------------------------
    wvts = msvc.class_vtables(exe, TD(".?AUDeviceWrapper@AudioIODeviceCombiner@rb@@"))
    t.eq(wvts, {0: A(VT + "+0x10")}, "DeviceWrapper has one vtable, the table's")
    t.eq(msvc.vtable_slots(exe, wvts[0], A(IO)), [1], "the IO callback is its slot 1 (audioDeviceIOCallbackWithContext)")
    cvts = msvc.class_vtables(exe, TD(".?AVAudioIODeviceCombiner@rb@@"))
    t.eq(msvc.vtable_slots(exe, cvts[0], A(LAT)), [20], "getOutputLatencyInSamples is the combiner's slot 20 (mac 21)")
    io, lat, add = dis(A(IO), 0x80), dis(A(LAT), 0x60), dis(A(ADD), 0x80)
    t.check("mov r10, qword ptr [rcx + 0x10]" in io, "the IO callback reads its combiner at +0x10", io[:12])
    t.check(any("[r10 + 0x268]" in i for i in io), "...and the combiner's sample rate at +0x268", io[:24])
    t.check("mov rcx, qword ptr [rcx + 0x18]" in lat and "call qword ptr [rax + 0xa0]" in lat,
            "the combiner's latency: each wrapper's device +0x18, its slot 0xa0", lat)
    t.check("mov qword ptr [rsi + 0x10], rdi" in add and "mov qword ptr [rsi + 0x18], r14" in add and "mov byte ptr [rsi + 0x30], bl" in add,
            "addDevice: wrapper +0x10 the combiner, +0x18 the device, +0x30 its bool argument", add[:30])
    wasapi_vt = msvc.class_vtables(exe, TD(".?AVWASAPIAudioIODevice@WasapiClasses@rb@@"))
    asio_vt = msvc.class_vtables(exe, TD(".?AVASIOAudioIODevice@rb@@"))

    # ---- stand-ins -----------------------------------------------------------------------------------------------
    settings = {"outputsync_lineup": "1", "outputsync_offset": "0", "outputsync_ms": "auto"}

    def key(e):
        return e.cstr(e.r64(e.arg(0)))

    def number(e):
        return float(settings.get(key(e), "0"))

    def text(e):   # std::string Setting::text() const: the result through the hidden pointer after this
        msvc.write_string(e, e.arg(1), settings.get(key(e), ""))
        return e.arg(1)
    e.hook(r.sym("rbm::Setting::number", "settings.cpp"), number, "Setting::number")
    e.hook(r.sym("rbm::Setting::text", "settings.cpp"), text, "Setting::text")
    qpc = [1.0]
    e.set_api("QueryPerformanceCounter", lambda e: e.w64(e.arg(0), int(qpc[0] * 10000000)) or 1)
    e.set_api("QueryPerformanceFrequency", lambda e: e.w64(e.arg(0), 10000000) or 1)
    r.dev_files()

    frames_done = {}

    def original(e):   # rekordbox's copy of the queued block: a click train in every channel
        w, outp, n, frames = e.arg(0), e.arg(3), e.arg(4) & 0xFFFFFFFF, e.arg(5) & 0xFFFFFFFF
        start = frames_done.get(w, 0)
        for c in range(n):
            buf = e.r64(outp + 8 * c)
            e.mem_write(buf, b"".join(struct.pack("<f", 1.0 if (start + f) % PERIOD == 0 else 0.0) for f in range(frames)))
        frames_done[w] = start + frames
        return 0
    e.hook(A(IO), original, "DeviceWrapper::audioDeviceIOCallbackWithContext (stand-in)")

    # ---- init: the slot swap -------------------------------------------------------------------------------------
    e.w8(SC("outputsync::g_on"), 1)
    e.call(S("outputsync::platformInit"))
    vt = wvts[0]
    t.eq(e.r64(vt + 8), S("wrapperIO"), "init swapped slot 1 for the mod's callback")
    t.check(any("DeviceWrapper slot 1" in l for l in r.log), "init logs where it is", r.log[-2:])

    # ---- two devices in a combiner -------------------------------------------------------------------------------
    combiner = msvc.fake_instance(e, exe, None, 0x400, cvts)
    e.wf64(combiner + 0x268, RATE)
    pc = msvc.fake_instance(e, exe, None, 0x300, wasapi_vt)      # the PC's speakers: 20 ms
    e.w32(pc + 0x28c, 960)
    unit = msvc.fake_instance(e, exe, None, 0x800, asio_vt)      # the controller (here an ASIO one): 5 ms
    e.w32(unit + 0xd4, 240)

    def wrapper(device, is_unit, owner=combiner):
        w = e.alloc(0x280)
        e.w64(w, vt)
        e.w64(w + 0x10, owner)
        e.w64(w + 0x18, device)
        e.w8(w + 0x30, 1 if is_unit else 0)
        return w
    w_pc, w_unit = wrapper(pc, False), wrapper(unit, True)
    bufs = {w_pc: [e.alloc(4 * BLOCK) for _ in range(2)], w_unit: [e.alloc(4 * BLOCK) for _ in range(4)]}
    ptrs = {w: e.alloc(8 * len(b)) for w, b in bufs.items()}
    for w, b in bufs.items():
        for i, p in enumerate(b):
            e.w64(ptrs[w] + 8 * i, p)
    heard = {w_pc: [], w_unit: []}

    def block(w):
        e.call(e.r64(vt + 8), w, 0, 0, ptrs[w], len(bufs[w]), BLOCK, 0)
        chans = [struct.unpack(f"<{BLOCK}f", e.mem_read(p, 4 * BLOCK)) for p in bufs[w]]
        heard[w].append(chans)
        return chans

    def clicks(w, ch=0, since=0):   # the frames (from the start) where channel ch has its 1.0
        out = []
        for b, chans in enumerate(heard[w]):
            out += [b * BLOCK + f for f, v in enumerate(chans[ch]) if b * BLOCK + f >= since and abs(v - 1.0) < 1e-6]
        return out

    def play(n):   # both devices ask for each block at the same moment
        for _ in range(n):
            block(w_pc), block(w_unit)
            qpc[0] += BLOCK / RATE

    replan = lambda: e.call(S("outputsync::replan"))
    play(1)
    t.eq(clicks(w_pc), [0], "before a plan nothing is delayed (the PC's speakers)")
    t.eq(clicks(w_unit), [0], "before a plan nothing is delayed (the controller)")
    replan()
    t.check(any("the controller (ASIO) 5 ms, delayed 15 ms; the PC's speakers (Windows Audio) 20 ms" in l for l in r.log),
            "auto: the controller waits for the speakers by the reported difference (15 ms)", r.log[-1:])
    t.eq(e.r8(SC("outputsync::g_canLineUp")), 1, "two devices: something to line up")
    n0 = len(heard[w_pc]) * BLOCK
    play(10)
    t.eq(clicks(w_pc, 0, n0), [f for f in range(n0, n0 + 10 * BLOCK) if f % PERIOD == 0], "the speakers' channels pass unchanged")
    want = [f + 720 for f in range(n0, n0 + 10 * BLOCK) if f % PERIOD == 0 and f + 720 < n0 + 10 * BLOCK]
    for ch in range(4):
        t.eq(clicks(w_unit, ch, n0 + 720), want, f"the controller's channel {ch + 1} is 720 frames (15 ms) later")

    # outputsync_ms=50: the same devices, the delay changes in place
    settings["outputsync_ms"] = "50"
    replan()
    n1 = len(heard[w_pc]) * BLOCK
    play(12)
    got = clicks(w_unit, 0, n1)
    t.check(any("delayed 50 ms" in l for l in r.log), "outputsync_ms=50: the controller delayed 50 ms", r.log[-1:])
    t.eq([f for f in got if f >= n1 + 2400], [f + 2400 for f in range(n1, n1 + 12 * BLOCK) if f % PERIOD == 0 and n1 + 2400 <= f + 2400 < n1 + 12 * BLOCK],
         "...2400 frames later from then on (ring kept: no gap)")
    t.eq(clicks(w_pc, 0, n1), [f for f in range(n1, n1 + 12 * BLOCK) if f % PERIOD == 0], "...the speakers still unchanged")

    # fine-tune -100 ms on 50: the headphones would be early, so the speakers wait 50 ms instead
    settings["outputsync_offset"] = "-100"
    replan()
    t.check(any("the controller (ASIO) 5 ms; the PC's speakers (Windows Audio) 20 ms, delayed 50 ms (fine-tuned -100 ms)" in l for l in r.log),
            "a negative result delays the speakers instead", r.log[-1:])
    n2 = len(heard[w_pc]) * BLOCK
    play(12)
    t.eq([f for f in clicks(w_pc, 0, n2 + 2400)], [f + 2400 for f in range(n2, n2 + 12 * BLOCK) if f % PERIOD == 0 and f + 2400 < n2 + 12 * BLOCK],
         "...the speakers' clicks 2400 frames later")

    # switched off: nothing delayed
    settings["outputsync_lineup"], settings["outputsync_offset"] = "0", "0"
    replan()
    n3 = len(heard[w_pc]) * BLOCK
    play(6)
    t.eq(clicks(w_unit, 0, n3), [f for f in range(n3, n3 + 6 * BLOCK) if f % PERIOD == 0], "Line up off: the controller unchanged")

    # the metronome (lineup off, so no delay): the same instant on both devices, every half second, a 1.0 not touched
    e.w8(SC("outputsync::g_metronome"), 1)
    qpc[0] = 10.0 - 0.003   # a click due 3 ms from now
    before = len(heard[w_pc])
    play(int(RATE * 0.6) // BLOCK)
    onset = {}
    for w in (w_pc, w_unit):
        samples = [v for chans in heard[w][before:] for v in chans[0]]
        loud = [i for i, v in enumerate(samples) if abs(v) > 0.05 and abs(v - 1.0) > 1e-6]
        onset[w] = loud[0] if loud else None
        later = [i for i in loud if i > (loud[0] if loud else 0) + 4000]
        t.check(loud and later and abs((later[0] - loud[0]) - RATE / 2) < 600, "metronome: the next click half a second later", (loud[:3], later[:3]))
    t.check(onset[w_pc] is not None and onset[w_unit] is not None and abs(onset[w_pc] - onset[w_unit]) <= 48,
            "metronome: both devices click at the same instant (within 1 ms)", onset)
    t.check(all(any(abs(v) > 0.05 for chans in heard[w_unit][before:] for v in chans[c]) for c in range(4)), "the controller's four channels all get it")
    e.w8(SC("outputsync::g_metronome"), 0)

    # a wrapper whose combiner isn't rekordbox's combiner: the mod stays off from then on
    other = msvc.fake_instance(e, exe, None, 0x400, wasapi_vt)
    w_bad = wrapper(pc, False, other)
    bufs[w_bad], ptrs[w_bad], heard[w_bad] = bufs[w_pc], ptrs[w_pc], []
    block(w_bad)
    e.call(S("outputsync::platformTick"))
    t.check(any("isn't of the class expected" in l for l in r.log), "a wrapper of another class: logged", r.log[-2:])
    t.eq(e.r8(SC("outputsync::g_broken")), 1, "...and the mod stays off")
    settings["outputsync_lineup"], settings["outputsync_ms"] = "1", "50"
    n4 = len(heard[w_unit]) * BLOCK
    play(8)
    t.eq(clicks(w_unit, 0, n4), [f for f in range(n4, n4 + 8 * BLOCK) if f % PERIOD == 0], "...nothing delayed any more")
