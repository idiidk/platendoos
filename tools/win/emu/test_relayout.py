"""relayout (mods/relayout.cpp) on Windows, in the emulator: part 3, hidden panels that wait with their layout.

Real code: the DLL's init (each class's four slots checked against the table's functions, then swapped), the mod's
replacements in the slots (paint, visibilityChanged, resized / lookAndFeelChanged), reached through rekordbox's own
vtables of the seven classes on objects with the exe's real RTTI, and its tick (the net for a panel that shows
without being painted: the walk from the desktop through the component tree).
From rekordbox.exe: the vtables, the RTTI and the slot layout: juce::Component's own vtable gives the four slots'
functions, and the table's function addresses must be what each class's slots hold.
Python stand-ins: the classes' original methods (they record their calls: a real one needs a live component),
juce::Component::isShowing, getNumChildComponents / getChildComponent and Desktop::getInstance / getComponent (a
small component tree).
Not covered: a real layout pass, painting, rekordbox's threads.
"""
import re

import msvc

M = "relayout.cpp"
NS = "`anonymous namespace'::"
# (the mod's name for the class, its vtable symbol, RTTI name, the method's symbols: visibility, paint, deferred,
#  deferred is "resized" or "lookAndFeel")
CLASSES = [
    ("SamplerSlot", "__ZTV18SamplerControlComp", ".?AVSamplerControlComp@@", "__ZN18SamplerControlComp17visibilityChangedEv",
     "__ZN18SamplerControlComp5paintERN4juce8GraphicsE", "__ZN18SamplerControlComp18lookAndFeelChangedEv", "lookAndFeel"),
    ("SamplerPanel", "__ZTV19SamplerControlPanel", ".?AVSamplerControlPanel@@", "__ZN4juce9Component17visibilityChangedEv",
     "__ZN19SamplerControlPanel5paintERN4juce8GraphicsE", "__ZN19SamplerControlPanel7resizedEv", "resized"),
    ("Lighting", "__ZTVN6djplay20LightingControlPanelE", ".?AVLightingControlPanel@djplay@@", "__ZN6djplay20LightingControlPanel17visibilityChangedEv",
     "__ZN6djplay20LightingControlPanel5paintERN4juce8GraphicsE", "__ZN6djplay20LightingControlPanel7resizedEv", "resized"),
    ("UserPads", "__ZTVN6djplay11UserPadViewE", ".?AVUserPadView@djplay@@", "__ZN4juce9Component17visibilityChangedEv",
     "__ZN4juce9Component5paintERNS_8GraphicsE", "__ZN6djplay11UserPadView7resizedEv", "resized"),
    ("HotCue", "__ZTVN6djplay10HotCueCompE", ".?AVHotCueComp@djplay@@", "__ZN4juce9Component17visibilityChangedEv",
     "__ZN6djplay10HotCueComp5paintERN4juce8GraphicsE", "__ZN6djplay10HotCueComp18lookAndFeelChangedEv", "lookAndFeel"),
    ("GridView", "__ZTVN6djplay13GridViewPanelE", ".?AVGridViewPanel@djplay@@", "__ZN6djplay13GridViewPanel17visibilityChangedEv",
     "__ZN6djplay13GridViewPanel5paintERN4juce8GraphicsE", "__ZN6djplay13GridViewPanel18lookAndFeelChangedEv", "lookAndFeel"),
    ("PlayCue", "__ZTVN6djplay12PlayCuePanelE", ".?AVPlayCuePanel@djplay@@", "__ZN6djplay12PlayCuePanel17visibilityChangedEv",
     "__ZN6djplay12PlayCuePanel5paintERN4juce8GraphicsE", "__ZN6djplay12PlayCuePanel18lookAndFeelChangedEv", "lookAndFeel"),
]
SLOTS = ("visibilityChanged", "lookAndFeelChanged", "paint", "resized")


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    A = lambda n: exe.base + r.table_value("addr", n)

    # ---- juce::Component's own slots, and each class's: the table's recipes and functions --------------------------
    comp_vt = A("__ZTVN4juce9ComponentE") + 0x10
    comp_slot = {}
    for name in SLOTS:
        method = {"visibilityChanged": "17visibilityChangedEv", "lookAndFeelChanged": "18lookAndFeelChangedEv",
                  "paint": "5paintERNS_8GraphicsE", "resized": "7resizedEv"}[name]
        comp_slot[name] = r.table_value("off", f"__ZTVN6djplay11UserPadViewE|vt:__ZN6djplay11UserPadView{method}|0") \
            if name in ("lookAndFeelChanged", "resized") else \
            r.table_value("off", f"__ZTVN6djplay11UserPadViewE|vt:__ZN4juce9Component{method}|0")
    t.eq(comp_slot, {"visibilityChanged": 0x60, "lookAndFeelChanged": 0xc0, "paint": 0xf0, "resized": 0x138},
         "Component's slots from the table: visibilityChanged +0x60, lookAndFeelChanged +0xc0, paint +0xf0, resized +0x138")
    t.eq(e.r64(comp_vt + comp_slot["visibilityChanged"]), A("__ZN4juce9Component17visibilityChangedEv"),
         "juce::Component's own vtable holds Component::visibilityChanged there")
    t.eq(e.r64(comp_vt + comp_slot["paint"]), A("__ZN4juce9Component5paintERNS_8GraphicsE"), "...and Component::paint")
    for name in SLOTS:   # Component's empty virtuals are separate functions on Windows ("ret 0"), each in one slot
        f = e.r64(comp_vt + comp_slot[name])
        t.check(bytes(e.mem_read(f, 3)) == b"\xc2\x00\x00" and msvc.vtable_slots(exe, comp_vt, f) == [comp_slot[name] // 8],
                f"Component::{name} (+{comp_slot[name]:#x}) is its own 'ret 0', in that slot only")
    vts = {}
    for cls, vtsym, rtti, vis, paint, deferred, kind in CLASSES:
        td = msvc.type_descriptor(exe, rtti)
        vt = A(vtsym) + 0x10
        vts[cls] = vt
        t.eq(msvc.class_vtables(exe, td).get(0), vt, f"{cls}: the table's vtable is {rtti}'s primary one (its locator)")
        deferred_slot = comp_slot["resized" if kind == "resized" else "lookAndFeelChanged"]
        want = [(comp_slot["visibilityChanged"], A(vis)), (comp_slot["paint"], A(paint)), (deferred_slot, A(deferred))]
        got = [(o, e.r64(vt + o)) for o, _ in want]
        t.eq(got, want, f"{cls}: its slots hold the table's functions (visibility, paint, {kind})")
        # a class's own method is in no other slot of its vtable
        for o, f in want:
            if f not in (A("__ZN4juce9Component17visibilityChangedEv"), A("__ZN4juce9Component5paintERNS_8GraphicsE")):
                t.eq(msvc.vtable_slots(exe, vt, f), [o // 8], f"{cls}: {f:#x} is in its slot +{o:#x} only")

    # ---- init: the slots swapped ----------------------------------------------------------------------------------
    calls = []
    for cls, vtsym, rtti, vis, paint, deferred, kind in CLASSES:
        for sym, what in ((vis, "visibility"), (paint, "paint"), (deferred, kind)):
            if not e.hooks.get(A(sym)):
                e.hook(A(sym), (lambda what: lambda e: calls.append((e.arg(0), what)) or 0)(what))
    shown = set()
    e.hook(A("__ZNK4juce9Component9isShowingEv"), lambda e: 1 if e.arg(0) in shown else 0)
    before = {cls: [e.r64(vts[cls] + o) for o in comp_slot.values()] for cls in vts}
    r.log.clear()
    e.w8(S("g_on"), 1)
    e.call(S("init"))
    t.check(any(l == "relayout: hidden panels wait with their layout until they show (7 kinds)" for l in r.log), "init: all seven classes", r.log)
    dll_lo, dll_hi = r.dll.base, r.dll.base + r.dll.size
    for cls, vtsym, rtti, vis, paint, deferred, kind in CLASSES:
        after = [e.r64(vts[cls] + o) for o in comp_slot.values()]
        swapped = [n for n, a, b in zip(SLOTS, before[cls], after) if a != b]
        want = ["visibilityChanged", "paint", "resized" if kind == "resized" else "lookAndFeelChanged"]
        t.eq(sorted(swapped), sorted(want), f"{cls}: {', '.join(want)} swapped, the fourth left alone")
        t.check(all(dll_lo <= a < dll_hi for n, a in zip(SLOTS, after) if n in want), f"{cls}: ...to the mod's functions")

    # ---- a hidden panel waits; it catches up when it is painted, made visible, or by the tick -----------------------
    def obj(cls):
        td = msvc.type_descriptor(exe, next(c[2] for c in CLASSES if c[0] == cls))
        return msvc.fake_instance(e, exe, td, 0x1000)
    vslot = lambda o, name: e.r64(e.r64(o) + comp_slot[name])
    g = e.alloc(0x100)   # (a Graphics: only passed on)

    p = obj("SamplerPanel")
    calls.clear()
    e.call(vslot(p, "resized"), p)
    t.eq(calls, [], "SamplerControlPanel hidden: resized() put off")
    e.call(vslot(p, "resized"), p)
    t.eq(calls, [], "...again: still once to do")
    shown.add(p)
    e.call(vslot(p, "paint"), p, g)
    t.eq([c for _, c in calls], ["resized", "paint"], "it shows: its first paint lays it out first (resized once), then paints")
    t.check(all(o == p for o, _ in calls), "...on that panel")
    calls.clear()
    e.call(vslot(p, "resized"), p)
    t.eq([c for _, c in calls], ["resized"], "showing: resized() runs at once")

    s = obj("SamplerSlot")
    calls.clear()
    e.call(vslot(s, "lookAndFeelChanged"), s)
    t.eq(calls, [], "a hidden sampler slot: lookAndFeelChanged() put off")
    shown.add(s)
    e.call(vslot(s, "visibilityChanged"), s)
    t.eq([c for _, c in calls], ["lookAndFeel", "visibility"], "made visible: the look change runs, then visibilityChanged")

    # relayout_hidden=0 and the mod off: straight through
    h = obj("HotCue")
    e.w8(S("g_deferHidden"), 0)
    calls.clear()
    e.call(vslot(h, "lookAndFeelChanged"), h)
    t.eq([c for _, c in calls], ["lookAndFeel"], "relayout_hidden=0: a hidden hot cue pad's look change runs at once")
    e.w8(S("g_deferHidden"), 1)
    e.w8(S("g_on"), 0)
    calls.clear()
    e.call(vslot(h, "lookAndFeelChanged"), h)
    t.eq([c for _, c in calls], ["lookAndFeel"], "mod off: the same")
    e.w8(S("g_on"), 1)

    # the tick: a panel that shows without being painted or made visible (its parent was) is caught up within 0.1 s
    u = obj("UserPads")
    calls.clear()
    e.call(vslot(u, "resized"), u)
    t.eq(calls, [], "a hidden user pad view: resized() put off")
    top, mid = e.alloc(0x100), e.alloc(0x100)
    children = {top: [mid], mid: [g, u]}
    e.hook(A("__ZNK4juce9Component21getNumChildComponentsEv"), lambda e: len(children.get(e.arg(0), [])))
    e.hook(A("__ZNK4juce9Component17getChildComponentEi"),
           lambda e: children.get(e.arg(0), [])[e.arg(1) & 0xFFFFFFFF] if (e.arg(1) & 0xFFFFFFFF) < len(children.get(e.arg(0), [])) else 0)
    desk = e.alloc(0x40)
    e.hook(A("__ZN4juce7Desktop11getInstanceEv"), lambda e: desk)
    e.hook(A("__ZNK4juce7Desktop12getComponentEi"), lambda e: top if e.arg(1) & 0xFFFFFFFF == 0 else 0)
    e.call(S("tick"))
    t.eq(calls, [], "tick while it is still hidden: nothing (it is found: its way from the desktop noted)")
    shown.add(u)
    e.call(S("tick"))
    t.eq(calls, [(u, "resized")], "it shows: the next tick lays it out (once)")
    calls.clear()
    e.call(S("tick"))
    t.eq(calls, [], "...and not again")
