"""flx4's deck move engine (mods/flx4_move.cpp) on Windows, in the emulator: the parts that differ from macOS.

Real code: the DLL's available() (every Addr and Offset the move needs resolved from the table), hookMixer (core's
msvcVtableSlot: the .rdata/RTTI scan of the real rekordbox.exe for DjMixerUnit::processBlock's slot, the slot swap),
mixProcess through the swapped slot (the two ChannelFaders' parameter written in one call, then rekordbox's
processBlock), mixerUnit (the whole DjMixerUnit from its IDjMixerState by the RTTI locator), channelFader, mxFader,
screenBounds (a juce::Rectangle through the hidden pointer, by isoKnobs on a component tree with the exe's
real RTTI), the player state's slots (mutedMask, stemsInUse), setTempoRange; from
rekordbox.exe: DjMixerUnit::setChannelFaderPosition -> InputChannelGraph::setChannelFaderPosition ->
ChannelFader::setParameter's caller (rekordbox's own fader write must reach the ChannelFader the swap writes) and
getChannelFaderPosition (rekordbox reads the field back through the IDjMixerState the mod is handed),
UiPlayer::setTempoSelectStatus (the range stored where tempoRange reads it, with no tempo call).
Python stand-ins: the DjEngineIF singleton, getDjSystem, DjSystem::getMixerState / getPlayerControl,
PlayerAccessor::getUiPlayer, processBlock itself (recorded: rekordbox's mixer can't run on a fake unit),
ChannelFader::setParameter (recorded: the emulator gets its AVX compare/min wrong; its store is checked in its
code), the juce::Component tree calls and Slider value getters, the sender's refDjPlayerState and the state's three
part getters (recorded).
Not covered: the move itself (Instant Double, timers, a real audio thread: needs Windows and an FLX4).
"""
import struct

import capstone
import msvc
from emu import F32

M = "flx4_move.cpp"
NS = "`anonymous namespace'::"
PROCESS = "__ZN11DjMixerUnit12processBlockERN4juce11AudioBufferIfEERNS0_10MidiBufferE"


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(NS + n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    O = lambda n: r.offset(n, M)
    TD = lambda name: msvc.type_descriptor(exe, name)
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    dis = lambda a, n=0x100: [f"{mn} {op}" for _, _, mn, op in md.disasm_lite(bytes(e.mem_read(a, n)), a)]
    rf32 = lambda a: struct.unpack("<f", bytes(e.mem_read(a, 4)))[0]

    # ---- the table -----------------------------------------------------------------------------------------------
    t.eq(e.call(r.sym("flx4move::available", M)) & 0xFF, 1, "available(): every address and field the move needs is in the table")
    t.eq(e.call(r.sym("flx4move::canSetTempoRange", M)) & 0xFF, 1, "canSetTempoRange(): UiPlayer::setTempoSelectStatus is there")
    for name, want in [("O_unitInternal", 0x2a8), ("O_unitGraphs", 0x2b0), ("O_graphFader", 0x450), ("O_faderParam", 0x30),
                       ("V_ctlState", 0x2a8), ("V_ctlMute", 0x290), ("V_ctlIso", 0x298), ("V_ctlFx", 0x2a0),
                       ("V_stMuted", 0x210), ("V_stIso", 0x218), ("V_stFx", 0x220), ("O_tempoRange", 0x50c),
                       ("O_stripChannel", 0x258), ("O_stripCue", 0x230), ("O_faderChannel", 0x230), ("O_faderSlider", 0x218),
                       ("O_assignA", 0x210), ("O_assignACount", 0x21c), ("O_assignB", 0x220), ("O_assignBCount", 0x22c)]:
        t.eq(O(name), (want, True), f"{name} = {want:#x} (tools/win/verify/flx4move.out.json)")
    INTERNAL, GRAPHS, GFADER, PARAM = (O(n)[0] for n in ("O_unitInternal", "O_unitGraphs", "O_graphFader", "O_faderParam"))

    # ---- the mixer: a DjMixerUnit with its real vtables, four InputChannelGraphs, their ChannelFaders ---------------
    td_unit = A("__ZTI11DjMixerUnit") if r.table_value("addr", "__ZTI11DjMixerUnit") else TD(".?AVDjMixerUnit@@")
    unit_vts = msvc.class_vtables(exe, td_unit)
    state_off = next((o for o, vt in unit_vts.items() if msvc.vtable_slots(exe, vt, A("__ZThn392_NK11DjMixerUnit23getChannelFaderPositionE19EMixerChannelLine_t"))), None)
    ctl_off = next((o for o, vt in unit_vts.items() if msvc.vtable_slots(exe, vt, A("__ZN11DjMixerUnit23setChannelFaderPositionE19EMixerChannelLine_tf"))), None)
    t.check(state_off is not None and ctl_off is not None, f"IDjMixerState at +{state_off}, the mixer control at +{ctl_off} (real vtables)")
    graph_vts = msvc.class_vtables(exe, TD(".?AVInputChannelGraph@@"))
    fader_vts = msvc.class_vtables(exe, TD(".?AVChannelFader@@"))

    def mixer():
        u = msvc.fake_instance(e, exe, None, 0x800, unit_vts)
        e.w8(u + INTERNAL, 1)
        graphs = [msvc.fake_instance(e, exe, None, 0x600, graph_vts) for _ in range(4)]
        faders = [msvc.fake_instance(e, exe, None, 0x100, fader_vts) for _ in range(4)]
        vec = e.alloc(8 * 4)
        for i, (g, f) in enumerate(zip(graphs, faders)):
            e.w64(vec + 8 * i, g)
            e.w64(g + GFADER, f)
        e.w64(u + GRAPHS, vec)
        e.w64(u + GRAPHS + 8, vec + 32)
        return u, faders

    unit, faders = mixer()
    engine, system = e.alloc(0x100), e.alloc(0x100)
    st = {"process": [], "mixer": unit, "bounds": {}, "control": 0, "state": 0, "partcalls": [], "uiplayer": 0, "tempo": []}
    hook = e.hook
    hook(A("__ZN4juce15SingletonHolderIN8djengine10DjEngineIFENS_15CriticalSectionELb0EE3getEv"), lambda e: engine)
    hook(r.sym("rbm::engine"), lambda e: engine)
    hook(r.sym("rbm::deckCount"), lambda e: 4)
    hook(A("__ZNK8djengine10DjEngineIF11getDjSystemEv"), lambda e: system)
    hook(A("__ZNK8DjSystem13getMixerStateEi"), lambda e: st["mixer"] + state_off)   # (rekordbox hands the IDjMixerState)
    hook(A(PROCESS), lambda e: st["process"].append((e.arg(0), e.arg(1), e.arg(2))) or 0)

    # rekordbox's own fader write reaches the ChannelFader the swap writes (DjMixerUnit::setChannelFaderPosition ->
    # InputChannelGraph::setChannelFaderPosition run for real; ChannelFader::setParameter recorded: the emulator gets
    # its AVX compare/min wrong) and setParameter stores parameter 0 at the field the swap writes
    set_param = A("__ZN12ChannelFader12setParameterEjf")
    params = []
    hook(set_param, lambda e: params.append((e.arg(0), e.arg(1) & 0xFFFFFFFF, round(e.farg32(2), 3))) or 0)
    e.call(A("__ZN11DjMixerUnit23setChannelFaderPositionE19EMixerChannelLine_tf"), unit + ctl_off, 2, F32(0.25))
    t.eq(params, [(faders[2], 0, 255.75)], "rekordbox's setChannelFaderPosition(2, 0.25): channel 2's ChannelFader, parameter 0, 0.25 x 1023")
    ops = dis(set_param, 0xb0)
    t.check(f"vmovss dword ptr [rcx + {PARAM:#x}], xmm0" in ops and "test edx, edx" in ops,
            f"ChannelFader::setParameter stores parameter 0 at +{PARAM:#x}", ops[-6:])
    e.wf32(faders[2] + PARAM, 255.75)
    t.eq(e.call(S("mixerUnit")), unit, "mixerUnit(): the whole DjMixerUnit from getMixerState's IDjMixerState (RTTI locator)")
    t.eq([e.call(S("channelFader"), unit, ch) for ch in range(4)], faders, "channelFader(unit, ch): each channel's ChannelFader")
    t.eq(e.call(S("channelFader"), unit, 4), 0, "...none past the last channel")

    # ---- the swap hook -----------------------------------------------------------------------------------------------
    primary = unit_vts[0]
    slots = msvc.vtable_slots(exe, primary, A(PROCESS))
    t.eq(e.call(S("hookMixer")) & 0xFF, 1, "hookMixer(): processBlock's slot found by core's msvcVtableSlot")
    t.check(len(slots) == 1 and e.r64(primary + 8 * slots[0]) == S("mixProcess"),
            f"DjMixerUnit's own vtable slot {slots[0] if slots else '?'} now holds mixProcess", [hex(e.r64(primary + 8 * s)) for s in slots])
    t.eq(e.r64(S("g_mixNext")), A(PROCESS), "...chaining to rekordbox's processBlock")
    t.eq([l for l in r.log if "no swap hook" in l or "could not be hooked" in l], [], "no hook failure logged")

    block = lambda u: e.call(e.r64(e.r64(u) + 8 * slots[0]), u, 0x1111, 0x2222)
    block(unit)
    t.eq(st["process"], [(unit, 0x1111, 0x2222)], "a block without a request: straight on to processBlock, same arguments")
    t.near(rf32(faders[2] + PARAM), 255.75, "...faders untouched")

    def request(u, a, b, va, vb):  # Pending {unit, fa, fb, va, vb}, then g_pending = &g_swap (as the main thread does)
        swap = S("g_swap")
        e.mem_write(swap, struct.pack("<QQQff", u, faders[a], faders[b], va, vb))
        e.w64(S("g_pending"), swap)

    other, other_faders = mixer()
    request(unit, 0, 1, 0.0, 1.0)
    block(other)
    t.eq((e.r64(S("g_pending")) != 0, rf32(faders[0] + PARAM), rf32(faders[1] + PARAM)), (True, 0.0, 0.0),
         "another DjMixerUnit's block leaves the request alone")
    e.wf32(faders[0] + PARAM, 1023.0)
    st["process"].clear()
    block(unit)
    t.eq((rf32(faders[0] + PARAM), rf32(faders[1] + PARAM)), (0.0, 1023.0), "its own block: both faders written in the one call")
    t.eq(e.r64(S("g_pending")), 0, "...the request taken")
    t.eq(st["process"], [(unit, 0x1111, 0x2222)], "...then rekordbox's processBlock")
    st["mixer"] = unit
    t.near(e.call(S("mxFader"), 1, ret="f32"), 1.0, "rekordbox's getChannelFaderPosition reads the swapped fader back: 1.0", 1e-6)
    t.near(e.call(S("mxFader"), 0, ret="f32"), 0.0, "...and 0.0 for the other", 1e-6)

    # ---- the player state's slots -----------------------------------------------------------------------------------------
    sender = msvc.fake_instance(e, exe, TD(".?AVDjPlayerStreamingEventSender@rbxfrm@@"), 0x200)
    state_vt = A("__ZTVN6rbxfrm17DjPlayerUnitStateE") + 0x10
    state = msvc.fake_instance(e, exe, TD(".?AVDjPlayerUnitState@rbxfrm@@"), 0x200)
    t.eq(e.r64(state), state_vt, "the state's vptr: its __ZTV symbol + 0x10 (kStatePoint)")
    hook(A("__ZNK8DjSystem16getPlayerControlEi"), lambda e: sender)
    st["state"] = state
    hook(e.r64(e.r64(sender) + O("V_ctlState")[0]), lambda e: st["state"])   # the sender's refDjPlayerState
    part = {"muted": lambda p: int(p == 3), "iso": lambda p: F32(1.0), "fx": lambda p: 1}
    for n, name in [("V_stMuted", "muted"), ("V_stIso", "iso"), ("V_stFx", "fx")]:
        hook(e.r64(state_vt + O(n)[0]),
             lambda e, name=name: st["partcalls"].append((name, e.arg(0), e.arg(1) & 0xFFFFFFFF)) or part[name](e.arg(1) & 0xFFFFFFFF))
    t.eq(e.call(S("mutedMask"), 1) & 0xFF, 8, "mutedMask(deck): part 3 muted -> 8, through the state's isPartMuted slot")
    t.eq(st["partcalls"], [("muted", state, p) for p in range(4)], "...each part asked of the DjPlayerUnitState itself (slot +0x210)")
    part["muted"] = lambda p: 0
    part["fx"] = lambda p: int(p != 2)
    st["partcalls"].clear()
    t.eq(e.call(S("stemsInUse"), 1) & 0xFF, 1, "stemsInUse(deck): the beat FX off part 2 -> in use")
    t.eq([c for c in st["partcalls"] if c[0] != "muted"], [(k, state, p) for p in range(3) for k in ("iso", "fx")],
         "...each part's isolator gain (slot +0x218) and FX flag (slot +0x220), up to part 2")
    part["fx"] = lambda p: 1
    t.eq(e.call(S("stemsInUse"), 1) & 0xFF, 0, "...nothing muted, gains 1, FX on: not in use")
    st["state"] = sender   # not a DjPlayerUnitState: no call
    st["partcalls"].clear()
    t.eq((e.call(S("playerState"), 1), e.call(S("mutedMask"), 1) & 0xFF, st["partcalls"]), (0, 0, []),
         "an object that isn't a DjPlayerUnitState: no state, nothing called")

    # ---- screenBounds (a juce::Rectangle<int> through the hidden pointer) by the stems' knobs, top down -----------------
    fake = lambda name, size=0x400: msvc.fake_instance(e, exe, TD(name), size)
    main, panel, strip, iso = e.alloc(0x100), fake(".?AVMixerControlPanel@@"), fake(".?AVMixerControlComp@@"), fake(".?AVPartIsoControlComp@@")
    knobs = [fake(".?AVCustomSlider@@") for _ in range(3)]
    e.w32(strip + O("O_stripChannel")[0], 1)
    kids = {main: [panel], panel: [strip], strip: [iso], iso: knobs}
    ys = {knobs[0]: 300, knobs[1]: 100, knobs[2]: 200}
    value = {knobs[0]: 0.1, knobs[1]: 0.2, knobs[2]: 0.3}

    def bounds(e):
        e.mem_write(e.arg(1), struct.pack("<iiii", 10, ys.get(e.arg(0), 0), 40, 40))
        return e.arg(1)
    hook(A("__ZN13MainComponent11getInstanceEv"), lambda e: main)
    hook(A("__ZNK4juce9Component21getNumChildComponentsEv"), lambda e: len(kids.get(e.arg(0), [])))
    hook(A("__ZNK4juce9Component17getChildComponentEi"), lambda e: kids.get(e.arg(0), [0])[e.arg(1) & 0xFFFFFFFF])
    hook(A("__ZNK4juce9Component9isShowingEv"), lambda e: 1)
    hook(A("__ZNK4juce9Component15getScreenBoundsEv"), bounds)
    hook(A("__ZNK4juce6Slider8getValueEv"), lambda e: value.get(e.arg(0), -5.0))
    hook(A("__ZN4juce6Slider25valueToProportionOfLengthEd"), lambda e: e.farg(1))
    out = e.alloc(24)
    e.call(S("isoKnobs"), 1, out)
    t.eq([round(x, 6) for x in struct.unpack("<3d", bytes(e.mem_read(out, 24)))], [0.2, 0.3, 0.1],
         "isoKnobs(1): channel 1's three stem knobs ordered by their screen y (getScreenBounds' hidden pointer)")

    # ---- the tempo range: rekordbox's setTempoSelectStatus stores it, nothing touches the tempo ---------------------------------
    up = e.alloc(0x1000)
    listeners, dev = e.alloc(0x20), e.alloc(0x100)
    e.w64(up + 0x590, listeners)
    dev_calls = []
    e.w64(dev, e.vtable([lambda e: 0] * 11 + [lambda e: dev_calls.append(e.arg(1)) or 0]))
    e.w64(up + 0xcb0, dev)
    e.w32(up + 0x50c, 10)
    hook(A("__ZN6browse14PlayerAccessor11getUiPlayerEN6djplay9ePlayerIDE"), lambda e: up)
    for n in ("__ZN8djengine10DjEngineIF8setTempoENS_15EnPlayerChannelEd", "__ZNK8djengine10DjEngineIF8getTempoENS_15EnPlayerChannelE"):
        if r.table_value("addr", n):
            hook(A(n), lambda e, n=n: st["tempo"].append(n) or 0)
    e.call(r.sym("flx4move::setTempoRange", M), 1, 16)
    t.eq(e.r32(up + O("O_tempoRange")[0]), 16, "setTempoRange(deck, 16): rekordbox's setTempoSelectStatus stores 16 where tempoRange reads it")
    t.eq(st["tempo"], [], "...and no tempo call (the deck keeps its tempo, as on macOS)")
