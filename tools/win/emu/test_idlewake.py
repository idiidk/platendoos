"""idlewake (mods/idlewake.cpp) on Windows, in the emulator: its three parts against rekordbox's own code.

Real code: the DLL's init (the envelope slot found by its target and swapped), its replacement envProcess and its two
hooks (rbm_hook_midiout_wait, rbm_hook_meter_timer) with their originals as the table gives them (core's
fixHookOrigs); from rekordbox.exe:
  - MidiOutputHelper::run (its loop, with the call site of WaitableEvent::wait handed to the mod's hook as the patched
    site would) and sendPriorityMessage (the "wake the thread when the wait differs from its first value" test the
    mod relies on), on a helper object made of zeroed memory with the fields the table names;
  - LevelMeter's timer function (both draw paths' two startTimer calls; its tail jump handed to the mod's hook) and
    the MultiTimer subobject's timerCallback (it must clear the level the mod reads);
  - EnvelopeGeneratorArray's constructor, its EnvelopeGenerators, their createEnvelope and the array's processBlock
    (the original slot), run on real arrays: one through the mod's slot, one through the original, fed the same audio;
    getEnvelopePtr / getAverage for idlewake_check.
Python stand-ins: the few AVX / FMA instructions of the envelope code (avx.py), WaitableEvent::wait / signal, juce's millisecond counter, MultiTimer::startTimer / stopTimer,
juce::Thread::threadShouldExit (ends the run loop), the ring's and the priority list's critical sections.
Not covered: a real MIDI device and its thread's timing, a real display thread, the audio thread of a running engine.
"""
import math
import re
import struct

import avx
import capstone
import msvc
from emu import F64
from juce import Juce
from unicorn.x86_const import UC_X86_REG_RIP, UC_X86_REG_RSP

M = "idlewake.cpp"
NS = "`anonymous namespace'::"
RUN = "__ZN6djplay16MidiOutputHelper3runEv"
DRAW = "__ZN6djplay10LevelMeter17drawMetalTexturesEP12MetalContextRKN4juce9RectangleIfEE"
ENV = "__ZN22EnvelopeGeneratorArray12processBlockERN4juce11AudioBufferIfEEii"


def pdata_function(img, va):
    """(begin, end) of the .pdata function holding va (its primary entry, chained unwind info followed)."""
    pe = img.pe
    d = pe.OPTIONAL_HEADER.DATA_DIRECTORY[3]
    raw = pe.get_data(d.VirtualAddress, d.Size)
    rva = va - img.base
    for i in range(0, len(raw) - 11, 12):
        b, e, u = struct.unpack_from("<III", raw, i)
        if b <= rva < e:
            while pe.get_data(u, 1)[0] >> 3 & 4:   # UNW_FLAG_CHAININFO: the primary entry follows the codes
                cnt = pe.get_data(u + 2, 1)[0]
                b, e, u = struct.unpack("<III", pe.get_data(u + 4 + ((cnt + 1) & ~1) * 2, 12))
            return img.base + b, img.base + e
    return None


def lea_refs(img, target):
    """Addresses of `lea r64, [rip + target]` in .text."""
    lo, hi = img.section(".text")
    data = img.pe.get_data(lo - img.base, hi - lo)
    out = []
    for m in re.finditer(rb"[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]", data):
        i = m.start()
        if lo + i + 7 + struct.unpack_from("<i", data, i + 3)[0] == target:
            out.append(lo + i)
    return out


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    dis = lambda a, n=0x200: [(ad, f"{mn} {op}") for ad, _, mn, op in md.disasm_lite(bytes(e.mem_read(a, n)), a)]
    hook_line = lambda name: [l.split() for l in open(r.table_path) if l.startswith(f"hook {name} ")]

    # ---- the table: what the DLL resolved ------------------------------------------------------------------------
    v = {}
    for name, key in [("O_midiEvent", f"{RUN}|add x20|0"), ("O_midiWait", f"{RUN}|ldr x20|0"), ("O_midiKeepAlive", f"{RUN}|ldr x20|1"),
                      ("O_midiSentAt", f"{RUN}|ldr x20|2"), ("O_midiQueued", f"{RUN}|ldr x20|17"),
                      ("O_meterTimer", f"{DRAW}|add x21|0"), ("O_meterLevel", f"{DRAW}|str x21|0"),
                      ("V_envProcess", f"__ZTV22EnvelopeGeneratorArray|vt:{ENV}|0"), ("O_bufChannels", f"{ENV}|ldr x1|1"),
                      ("O_envGenerators", f"{ENV}|ldr x0|3"), ("O_envCount", f"{ENV}|ldr x0|2")]:
        v[name] = r.table_value("off", key)
        t.eq(r.offset(name, M), (v[name], True), f"{name} = {v[name]:#x} from the table")
    for name, sym in [("A_msCounter", "__ZN4juce4Time21getMillisecondCounterEv"), ("A_envVtable", "__ZTV22EnvelopeGeneratorArray"),
                      ("A_envProcess", ENV), ("A_envelopePtr", "__ZNK17EnvelopeGenerator14getEnvelopePtrEv"),
                      ("A_envelopeAverage", "__ZNK17EnvelopeGenerator10getAverageEv")]:
        t.eq(r.addr(name, M), A(sym), f"{name} resolved from the table")
    t.eq(e.r8(S("kMidiFields")), 1, "kMidiFields: every MIDI field is in the table")
    t.eq(e.r8(S("kMeterFields")), 1, "kMeterFields: the meter's two fields are in the table")

    # the hooks' originals and installed flags, as DllMain would leave them
    e.call(r.sym("rbm::fixHookOrigs"))
    names = []
    p = r.sym("rbm::" + NS + "kHookNames")
    while len(names) < 2000:   # (const char* per hooks.def line; whatever follows the array isn't a hook's name)
        try:
            name = e.cstr(e.r64(p + 8 * len(names)))
        except Exception:
            break
        if not re.match(r"\w+$", name):
            break
        names.append(name)
    hk = {n: i for i, n in enumerate(names)}
    orig = lambda name: e.r64(r.sym("?kHookOrig@rbm@@3QBUAddr@1@B") + 40 * hk[name] + 32)
    installed = e.r64(r.sym("rbm::" + NS + "g_installed"))
    for name in ("midiout_wait", "meter_timer"):
        e.w8(installed + hk[name], 1)

    # ---- 1. the MIDI output thread -----------------------------------------------------------------------------
    (site_l,) = hook_line("midiout_wait")
    site, wait_fn = exe.base + int(site_l[3], 16), exe.base + int(site_l[4], 16)
    t.eq(orig("midiout_wait"), wait_fn, "midiout_wait's original: the table's WaitableEvent::wait")
    run_fn = A(RUN)
    code = dis(run_fn, 0x200)
    at_site = [i for i, (a, _) in enumerate(code) if a == site]
    t.check(at_site and code[at_site[0]][1] == f"call {wait_fn:#x}", f"the site {site:#x} calls WaitableEvent::wait", code[at_site[0]] if at_site else None)
    before = [c for _, c in code[:at_site[0]]] if at_site else []
    after = [c for _, c in code[at_site[0]:at_site[0] + 12]] if at_site else []
    t.check(f"lea rax, [rsi + {v['O_midiEvent']:#x}]" in before and f"vcvtsi2sd xmm1, xmm1, dword ptr [rsi + {v['O_midiWait']:#x}]" in before,
            f"run(): the event is this+{v['O_midiEvent']:#x} (rcx), the wait (double, xmm1) from the int at +{v['O_midiWait']:#x}", before[-6:])
    t.check(f"cmp qword ptr [rsi + {v['O_midiKeepAlive']:#x}], 0" in after and f"sub eax, dword ptr [rsi + {v['O_midiSentAt']:#x}]" in after
            and "cmp eax, 0xc8" in after, f"run(): keep-alive +{v['O_midiKeepAlive']:#x}, its time +{v['O_midiSentAt']:#x}, due after 200 ms", after)
    t.check(any(f"cmp qword ptr [rsi + {v['O_midiQueued']:#x}], 0" == c for _, c in dis(run_fn, 0x800)),
            f"run(): the priority list's size at +{v['O_midiQueued']:#x}")

    st = {"waits": [], "signals": [], "ms": 1000, "turns": 0, "max_turns": 0, "via_site": 0}

    def wait(e):
        if e.r64(e.uc.reg_read(UC_X86_REG_RSP)) == site + 5 and not st.get("inner"):
            # the patched site: run() calls the mod's hook with the same registers
            st["via_site"] += 1
            st["inner"] = True
            try:
                return e.call(S("rbm_hook_midiout_wait"), e.arg(0), F64(e.farg(1))) & 0xFF
            finally:
                st["inner"] = False
        st["waits"].append((e.arg(0), e.farg(1)))
        return 0
    e.hook(wait_fn, wait, "WaitableEvent::wait")
    e.hook(A("__ZN4juce4Time21getMillisecondCounterEv"), lambda e: st["ms"])

    helper = e.alloc(0x400)
    ev = helper + v["O_midiEvent"]
    wait_at, first_at = helper + v["O_midiWait"], helper + v["O_midiWait"] + 4
    e.w32(wait_at, 1)
    e.w32(first_at, 1)
    on = S("g_on")
    e.w8(on, 1)
    for f in ("g_midi", "g_meters", "g_envelope"):
        e.w8(S(f), 1)
    hookf = S("rbm_hook_midiout_wait")
    e.call(hookf, ev, F64(1.0))
    t.eq(e.r32(wait_at), 21, "first turn: the wait field set off its first value (1 -> 21), so senders signal")
    t.eq(st["waits"][-1:], [(ev, 20.0)], "...and nothing queued, no keep-alive: the thread waits 20 ms")
    e.w64(helper + v["O_midiQueued"], 1)
    e.call(hookf, ev, F64(21.0))
    t.eq(st["waits"][-1], (ev, 1.0), "a priority message queued: 1 ms, rekordbox's own pace (its first value, not the field)")
    e.w64(helper + v["O_midiQueued"], 0)
    e.w64(helper + v["O_midiKeepAlive"], e.alloc(0x20))
    e.w32(helper + v["O_midiSentAt"], 1000)
    for now, want in [(1000, 20.0), (1190, 11.0), (1200, 1.0), (1300, 1.0)]:
        st["ms"] = now
        e.call(hookf, ev, F64(21.0))
        t.eq(st["waits"][-1][1], want, f"keep-alive sent at 1000 ms, now {now} ms: waits {want:g} ms (due at 1201)")
    e.w64(helper + v["O_midiKeepAlive"], 0)
    e.w8(S("g_midi"), 0)
    e.call(hookf, ev, F64(21.0))
    t.eq((e.r32(wait_at), st["waits"][-1][1]), (1, 1.0), "idlewake_midi=0: the field back at its first value, 1 ms waits")
    e.w8(S("g_midi"), 1)
    e.w8(on, 0)
    e.call(hookf, ev, F64(1.0))
    t.eq((e.r32(wait_at), st["waits"][-1][1]), (1, 1.0), "mod off: the same as rekordbox")
    e.w8(on, 1)

    # rekordbox's sendPriorityMessage on that helper: its own test of the wait field decides whether it signals
    # found by its test of the wait (MSVC: once, near run(): it is in run's file)
    pat = re.compile(re.escape(b"\x41\x8b\x85" + struct.pack("<I", v["O_midiWait"] + 4)) + rb"\x41\x39\x85" + re.escape(struct.pack("<I", v["O_midiWait"])))
    blob = exe.pe.get_data(run_fn - 0x8000 - exe.base, 0x10000)
    m = list(pat.finditer(blob))
    t.check(len(m) == 1, "sendPriorityMessage's test 'mov eax,[r13+first]; cmp [r13+wait],eax' found once near run()", len(m))
    if m:
        test_at = run_fn - 0x8000 + m[0].start()
        send = pdata_function(exe, test_at)[0]
        tail = [c for _, c in dis(test_at, 0x20)]
        t.check(tail[3] == f"lea rcx, [r13 + {v['O_midiEvent']:#x}]" and tail[4].startswith("call"),
                "...then signals the event at the same field", tail[:5])
        signal_fn = int(tail[4].split()[1], 16)
        e.hook(signal_fn, lambda e: st["signals"].append(e.arg(0)) or 0, "WaitableEvent::signal")
        # the list: MSVC std::list<PriorityMidiMessage> {head node, size}; a message: MidiMessage (3 bytes inline),
        # its String, its priority
        head = e.alloc(0x40)
        e.w64(head, head)
        e.w64(head + 8, head)
        e.w64(helper + v["O_midiQueued"] - 8, head)
        e.w64(helper + v["O_midiQueued"], 0)
        msg = e.alloc(0x40)
        e.mem_write(msg, bytes([0xb0, 0x10, 0x7f]))
        e.w32(msg + 0x10, 3)
        e.w64(msg + 0x18, Juce(r).string("note"))
        e.w32(msg + 0x20, 1)
        e.w32(wait_at, 1)
        e.call(send, helper, msg)
        t.eq(st["signals"], [], "rekordbox's sendPriorityMessage with the wait at its first value: no signal (the 1 ms poll's job)")
        t.eq(e.r64(helper + v["O_midiQueued"]), 1, f"...the message is queued: the list's size +{v['O_midiQueued']:#x} is 1")
        e.call(hookf, ev, F64(1.0))
        t.eq(st["waits"][-1][1], 1.0, "the mod's next turn sees the queued message: 1 ms")
        e.w64(helper + v["O_midiQueued"], 0)
        e.w64(head, head), e.w64(head + 8, head)
        e.call(hookf, ev, F64(1.0))
        t.eq(e.r32(wait_at), 21, "...the queue empty again: the field off its first value")
        e.call(send, helper, msg)
        t.eq(st["signals"], [ev], "rekordbox's sendPriorityMessage now signals the thread's event itself")

    # rekordbox's run(): its loop calls the site with the event and the field each turn (handed to the mod's hook)
    should_exit = A("__ZNK4juce6Thread16threadShouldExitEv")
    st["turns"], st["max_turns"] = 0, 3

    def should(e):
        st["turns"] += 1
        return 1 if st["turns"] > st["max_turns"] else 0
    e.hook(should_exit, should, "Thread::threadShouldExit")
    e.w32(wait_at, 1)
    e.w64(helper + v["O_midiQueued"], 0)
    st["waits"].clear()
    st["via_site"] = 0
    tryenter = None
    seq = dis(run_fn, 0x900)
    for i, (a, c) in enumerate(seq):
        if c.startswith("lea rcx, [rsi + 0x300]") and i + 1 < len(seq) and seq[i + 1][1].startswith("call"):
            tryenter = int(seq[i + 1][1].split()[1], 16)
    if tryenter:   # the priority list's tryEnter: "not now", so each turn ends at the wait
        e.hook(tryenter, lambda e: 0, "CriticalSection::tryEnter")
    try:
        e.call(run_fn, helper)
        t.eq(st["via_site"], 3, "rekordbox's run(): three turns through the site (then threadShouldExit)")
        t.eq([w for w in st["waits"]], [(ev, 20.0)] * 3, "...each handed to the mod: the event, 20 ms (the field 21 after the first turn)")
        t.eq(e.r32(wait_at), 21, "...the field the senders compare stays off its first value")
    except Exception as ex:   # (an unexpected call in the loop: the hook checks above still stand)
        t.check(False, "rekordbox's run() loop in the emulator", str(ex)[:200])

    # ---- 2. the level meters -------------------------------------------------------------------------------------
    (site_l,) = hook_line("meter_timer")
    msite, start_fn = exe.base + int(site_l[3], 16), exe.base + int(site_l[4], 16)
    t.eq(site_l[2], "jmp", "meter_timer's site is a tail jump")
    t.eq(orig("meter_timer"), start_fn, "meter_timer's original: the table's MultiTimer::startTimer")
    helper_fn = pdata_function(exe, msite)
    hcode = [c for _, c in dis(helper_fn[0], helper_fn[1] - helper_fn[0])]
    t.check(f"mov eax, dword ptr [rcx + {v['O_meterLevel']:#x}]" in hcode and f"lea rcx, [rbx + {v['O_meterTimer']:#x}]" in hcode
            and "mov edx, 1" in hcode and hcode[-1] == f"jmp {start_fn:#x}",
            f"the meter's timer function: level +{v['O_meterLevel']:#x}, timer +{v['O_meterTimer']:#x}, timer 1 by the tail jump", hcode)
    td = msvc.type_descriptor(exe, ".?AVLevelMeter@djplay@@")
    vts = msvc.class_vtables(exe, td)
    t.check(v["O_meterTimer"] in vts, f"LevelMeter has a subobject (the MultiTimer) at +{v['O_meterTimer']:#x}", sorted(vts))
    timer_cb = e.r64(vts[v["O_meterTimer"]] + 8)
    calls = {"start": [], "stop": []}
    stop_fn = next(int(c.split()[1], 16) for _, c in dis(timer_cb, 0x40) if re.match(r"jmp 0x[0-9a-f]+$", c))  # (clear, then jmp stopTimer)
    e.hook(stop_fn, lambda e: calls["stop"].append((e.arg(0), e.arg(1))) or 0, "MultiTimer::stopTimer")
    meter = msvc.fake_instance(e, exe, td, 0x500)
    e.w32(meter + v["O_meterLevel"], 7)
    e.call(timer_cb, meter + v["O_meterTimer"], 1)
    t.eq((e.r32(meter + v["O_meterLevel"]), calls["stop"]), (0, [(meter + v["O_meterTimer"], 1)]),
         "rekordbox's timerCallback(1) clears the level the mod reads and stops the timer")

    def start(e):
        if e.uc.reg_read(UC_X86_REG_RIP) == start_fn and e.arg(1) == 1 and not st.get("minner"):
            st["minner"] = True       # (the tail jump: the patched site hands it to the mod)
            try:
                e.call(S("rbm_hook_meter_timer"), e.arg(0), e.arg(1), e.arg(2))
            finally:
                st["minner"] = False
            return 0
        calls["start"].append((e.arg(0) - meter, e.arg(1) & 0xFFFFFFFF, e.arg(2) & 0xFFFFFFFF))
        return 0
    e.hook(start_fn, start, "MultiTimer::startTimer")
    e.w32(meter + v["O_meterLevel"] + 0x18, 1500)   # (the two intervals, as the timer function reads them)
    e.w32(meter + v["O_meterLevel"] + 0x1c, 200)
    for level, peak, want, what in [(0, 0, [], "level 0: no timer restarted (the mod leaves out timer 1)"),
                                    (12, 0, [(v["O_meterTimer"], 0, 1500), (v["O_meterTimer"], 1, 200)], "level 12, a new peak: both timers, as rekordbox"),
                                    (10, 12, [(v["O_meterTimer"], 1, 200)], "level 10 under the peak: timer 1 only"),
                                    (0, 12, [], "level back to 0: nothing")]:
        calls["start"].clear()
        e.w32(meter + v["O_meterLevel"], level)
        e.w32(meter + v["O_meterLevel"] + 4, peak)
        e.call(helper_fn[0], meter)
        t.eq(calls["start"], want, f"rekordbox's timer function, {what}")
    e.w8(S("g_meters"), 0)
    calls["start"].clear()
    e.w32(meter + v["O_meterLevel"], 0)
    e.call(helper_fn[0], meter)
    t.eq(calls["start"], [(v["O_meterTimer"], 1, 200)], "idlewake_meters=0: timer 1 restarted every frame again")
    e.w8(S("g_meters"), 1)

    # ---- 3. the envelope followers -------------------------------------------------------------------------------
    vt = A("__ZTV22EnvelopeGeneratorArray") + 0x10
    slot = vt + v["V_envProcess"]
    t.eq(e.r64(slot), A(ENV), f"EnvelopeGeneratorArray's vtable slot +{v['V_envProcess']:#x} holds processBlock (before init)")
    t.eq(msvc.vtable_slots(exe, vt, A(ENV)), [v["V_envProcess"] // 8], "...and only that slot")
    pcode = [c for _, c in dis(A(ENV), 0xa0)]
    t.check(f"mov rdx, qword ptr [rdx + {v['O_bufChannels']:#x}]" in pcode and f"mov rbx, qword ptr [rcx + {v['O_envGenerators']:#x}]" in pcode
            and f"movsxd rax, dword ptr [rcx + {v['O_envCount']:#x}]" in pcode,
            f"processBlock reads the channels +{v['O_bufChannels']:#x}, generators +{v['O_envGenerators']:#x}, count +{v['O_envCount']:#x}", pcode)
    r.log.clear()
    e.call(S("init"))
    t.check(any("the MIDI output thread's wait in; the level meters' timer in; the envelope followers in" in l for l in r.log),
            "init: all three parts are in this build", r.log)
    t.eq(e.r64(slot), S("envProcess"), "init: the slot now holds the mod's envProcess")
    orig_env = A(ENV)

    avx.install(e)   # (rekordbox's envelope code uses a few AVX / FMA instructions Unicorn lacks)
    # two real arrays (rekordbox's constructor: 48 kHz, 64-sample blocks (fewer emulated samples)), fed the same audio: one through the slot
    # (the functions storing the vtable: the deleting destructor, the destructor's body and the constructor, the one
    # that takes the sample rate in xmm1 and compares it with 0)
    fns = [pdata_function(exe, a) for a in lea_refs(exe, vt)]
    ctor = next((b for b, end in fns if any(c.startswith("vcmpltsd") for _, c in dis(b, end - b))), None)
    t.check(ctor is not None, "EnvelopeGeneratorArray's constructor found (it stores the vtable)", [hex(b) for b, _ in fns])
    arrays = []
    for _ in range(2):
        a = e.alloc(0x100)
        e.call(ctor, a, F64(48000.0), 64)
        e.w32(a + 0x14, 2)   # (the engine sets the channel count: two)
        e.call(e.r64(e.r64(a) + 0x50), a)   # onNumChannelChanged: the generators follow
        arrays.append(a)
    t.eq([e.r32(a + v["O_envCount"]) for a in arrays], [2, 2], "each array has its two envelope generators")
    n = 64
    buf = e.alloc(0x40)
    chans = e.alloc(16)
    L, R = e.alloc(4 * n), e.alloc(4 * n)
    e.w32(buf, 2), e.w32(buf + 4, n), e.w64(buf + v["O_bufChannels"], chans), e.w64(chans, L), e.w64(chans + 8, R)
    ptr_fn, avg_fn = A("__ZNK17EnvelopeGenerator14getEnvelopePtrEv"), A("__ZNK17EnvelopeGenerator10getAverageEv")

    def outputs(a):
        gens = e.r64(a + v["O_envGenerators"])
        out = []
        for g in range(e.r32(a + v["O_envCount"])):
            gen = e.r64(gens + 8 * g)
            p = e.call(ptr_fn, gen)
            out.append((e.mem_read(p, 4 * n) if p else b"", e.call(avg_fn, gen, ret="f32")))
        return out

    def block(k, silent):
        if silent:
            e.mem_write(L, bytes(4 * n)), e.mem_write(R, bytes(4 * n))
        else:
            e.mem_write(L, struct.pack(f"<{n}f", *[0.5 * math.sin(0.03 * (k * n + i)) for i in range(n)]))
            e.mem_write(R, struct.pack(f"<{n}f", *[0.3 * math.sin(0.05 * (k * n + i)) for i in range(n)]))
    same = True
    for k in range(24):
        block(k, k >= 12)
        r1 = e.call(e.r64(slot), arrays[0], buf, 0, n)
        r2 = e.call(orig_env, arrays[1], buf, 0, n)
        same = same and r1 == r2 == 0 and outputs(arrays[0]) == outputs(arrays[1])
    t.check(same, "24 blocks (12 of a tone, 12 of silence) through the mod's slot and through rekordbox's processBlock: the same envelopes and averages")
    sil = e.r64(S("g_channels") + 8)
    t.eq(sil, 12 * n, f"the mod counted 12 silent blocks of {n} samples for the array")
    # skip after 2,000,000 silent samples: count up to it with the counter, then real blocks
    e.w64(S("g_channels") + 8, 2000000 - 2 * n)
    skipped0 = e.r64(S("g_envSkipped"))
    hits = {"n": 0}
    e.hook(next(int(c.split()[1], 16) for c in pcode if c.startswith("call")), lambda e: hits.__setitem__("n", hits["n"] + 1) or 0, "createEnvelope")
    res = []
    for k in range(4):
        block(0, True)
        h0 = hits["n"]
        rr = e.call(e.r64(slot), arrays[0], buf, 0, n)
        res.append((rr, hits["n"] - h0))
    t.eq(res, [(0, 2), (0, 2), (0, 0), (0, 0)], "silence: run until 2,000,000 samples, then skipped (no createEnvelope, 0 returned as by processBlock)")
    t.eq(e.r64(S("g_envSkipped")) - skipped0, 2, "...two blocks counted as skipped")
    block(5, False)
    e.mem_write(L + 4 * 100, struct.pack("<f", 1e-30))
    rr = e.call(e.r64(slot), arrays[0], buf, 0, n)
    t.eq((rr, hits["n"] - h0, e.r64(S("g_channels") + 8)), (0, 2, 0), "the first block with a sample that isn't zero runs them again and resets the count")
    e.w32(buf, 1)
    h0 = hits["n"]
    rr = e.call(e.r64(slot), arrays[0], buf, 0, n)
    t.eq((rr, hits["n"] - h0), (1, 0), "a mono buffer goes to rekordbox's processBlock, which refuses it (1) as before")
    e.w32(buf, 2)
    e.uc.ctl_flush_tb()
    del e.hooks[next(int(c.split()[1], 16) for c in pcode if c.startswith("call"))]

    # idlewake_check=1: the skipped blocks are run anyway and what the gate reads is compared
    e.w8(S("g_check"), 1)
    e.w64(S("g_channels") + 8, 2000000)
    s0, c0 = e.r64(S("g_checkSame")), e.r64(S("g_checkChanged"))
    for k in range(4):
        block(0, True)
        e.call(e.r64(slot), arrays[0], buf, 0, n)
    t.eq((e.r64(S("g_checkSame")) - s0, e.r64(S("g_checkChanged")) - c0), (4, 0),
         "idlewake_check=1: 4 skipped blocks run anyway: rekordbox's envelopes and averages unchanged by them")
    e.w8(S("g_check"), 0)
