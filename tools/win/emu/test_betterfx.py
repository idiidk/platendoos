"""betterfx (mods/betterfx.cpp) on Windows, in the emulator: the Color FX Filter, the EQ and the isolator.

Real code: the DLL's init (the per-part table check, the vtable slot search by the methods' addresses with
msvcVtableSlot, the swaps), its replacements and its tick, the "state" test command; from rekordbox.exe: the three
classes' own constructors (rekordbox's objects, on rekordbox's heap), their setParameter, initialize (EQ, isolator),
EffectBase's setParameter, turnOn and processEffect (the CFX), the parameter getter, Filter's own code and the deleting
destructor.
What it shows: each slot the mod swaps is the method it means and nothing else in the vtables changes; the fields the
replacements read are the ones rekordbox's own setters, initialize and turnOn write; rekordbox's EQ filters are
pre-warped for the rate the mod reads and have the denominators the mod's design gives (MID Q from the knob tables);
rekordbox's virtual calls (processBlock, processEffect) reach the replacements, whose output is what the knobs ask
for; a table without a part's entries switches only that part off, not the mod.
Emulator limits: Unicorn 2.1 (QEMU 5) has no 256-bit AVX and no FMA, and runs VEX-encoded SSE as the two-operand legacy
instructions (vvvv ignored); rekordbox is built for AVX, so avx() below stands in for what its code here needs. Its
math library still isn't exact under that (pow): rekordbox's filter numerators and its own DSP output aren't
compared here; the mod's coefficient self-check against rekordbox's filters is the live run's.
"""
import math
import os
import re
import struct
import tempfile

import msvc
import rbmods
from emu import F32
from unicorn import UC_HOOK_BLOCK, UC_HOOK_CODE

M = "betterfx.cpp"
CFX = "__ZN23ColorFxFilterDjm900NXS2"
CFX_PROC = CFX + "21processEffectConcreteEPfS0_i"
NXS2_BLOCK = "__ZN13EqualizerNXS212processBlockERN4juce11AudioBufferIfEEii"
NXS2_FLOATS = "__ZN13EqualizerNXS212processBlockEPfS0_i"
ISO_BLOCK = "__ZN8Isolator12processBlockERN4juce11AudioBufferIfEEii"
ISO_FLOATS = "__ZN8Isolator12processBlockEPfS0_i"

# The classes' constructors (not used by the mod, so not in the table): found as the functions that store each
# class's vtable and set its fields as the mac constructors named here do (checked by disassembly, and below: each
# stores the vtable). ColorFxFilterDjm900NXS2(int rate, int block), EqualizerNXS2(double rate, int block),
# Isolator(double rate, int block).
CTORS = {
    "6AFC1795-66AA000": {"cfx": 0x142eb5ad0, "eq": 0x142f79340, "iso": 0x142f7ae60},   # 7.2.20
    "6B07A990-6816000": {"cfx": 0x142f98d30, "eq": 0x14305bf10, "iso": 0x14305da30},   # 7.3.0
}

FS = 44100


def avx(e):
    """Unicorn (QEMU 5) has no 256-bit AVX and no VEX VBLENDV: the few such instructions rekordbox's code runs here
    (its constructors, Filter's and the effects' own code) are emulated when the CPU reports them invalid. A ymm
    register's upper half is kept here (Unicorn's own registers are 128 bits); the lower half is Unicorn's xmm."""
    import capstone
    from capstone import x86_const as C
    from unicorn import UC_HOOK_INSN_INVALID
    from unicorn import x86_const as X
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    hi = {}
    M128 = (1 << 128) - 1
    st = {"n": 0}

    def regno(name):
        return int(name[3:]) if name[:3] in ("xmm", "ymm") else None

    def xreg(i):
        return getattr(X, f"UC_X86_REG_XMM{i}")

    def addr(uc, ins, op):
        m = op.mem
        a = m.disp
        if m.base == C.X86_REG_RIP:
            a += ins.address + ins.size
        elif m.base:
            a += uc.reg_read(getattr(X, "UC_X86_REG_" + ins.reg_name(m.base).upper()))
        if m.index:
            a += m.scale * uc.reg_read(getattr(X, "UC_X86_REG_" + ins.reg_name(m.index).upper()))
        return a & (2 ** 64 - 1)

    def get(uc, ins, op):
        if op.type == C.X86_OP_REG:
            name = ins.reg_name(op.reg)
            i = regno(name)
            v = uc.reg_read(xreg(i)) & M128
            # (the upper half is ours only while the lower one is what we left: a 128-bit VEX write since, which
            # Unicorn did, zeroed it on a real CPU)
            up = hi.get(i, (0, None))
            return v | ((up[0] if up[1] == v else 0) << 128) if name.startswith("ymm") else v
        if op.type == C.X86_OP_IMM:
            return op.imm
        return int.from_bytes(bytes(uc.mem_read(addr(uc, ins, op), op.size)), "little")

    def put(uc, ins, op, v):
        if op.type == C.X86_OP_REG:
            name = ins.reg_name(op.reg)
            i = regno(name)
            uc.reg_write(xreg(i), v & M128)
            hi[i] = ((v >> 128) & M128 if name.startswith("ymm") else 0, v & M128)
        else:
            uc.mem_write(addr(uc, ins, op), (v & ((1 << (8 * op.size)) - 1)).to_bytes(op.size, "little"))

    def lanes(v, w, n):
        return [(v >> (w * k)) & ((1 << w) - 1) for k in range(n)]

    def pack(xs, w):
        return sum((x & ((1 << w) - 1)) << (w * k) for k, x in enumerate(xs))

    fmt = {32: "<f", 64: "<d"}
    tof = lambda b, w: struct.unpack(fmt[w], b.to_bytes(w // 8, "little"))[0]
    fromf = lambda x, w: int.from_bytes(struct.pack(fmt[w], x), "little")

    def arith(fn, a, b, w, n):
        return pack([fromf(fn(tof(x, w), tof(y, w)), w) for x, y in zip(lanes(a, w, n), lanes(b, w, n))], w)

    def on_invalid(uc, _):
        rip = uc.reg_read(X.UC_X86_REG_RIP)
        ins = next(md.disasm(bytes(uc.mem_read(rip, 15)), rip), None)
        if not ins:
            return False
        mn, ops = ins.mnemonic, list(ins.operands)
        width = max((o.size for o in ops), default=0)
        bits = 8 * width
        try:
            if mn in ("vzeroupper", "vzeroall"):
                hi.clear()
            elif mn in ("vblendvpd", "vblendvps"):
                w = 64 if mn.endswith("pd") else 32
                a, b, m = (get(uc, ins, o) for o in ops[1:])
                put(uc, ins, ops[0], pack([y if (mm >> (w - 1)) & 1 else x for x, y, mm in
                                           zip(lanes(a, w, bits // w), lanes(b, w, bits // w), lanes(m, w, bits // w))], w))
            elif mn in ("vmovups", "vmovaps", "vmovupd", "vmovapd", "vmovdqu", "vmovdqa", "vmovntps", "vmovntpd", "vlddqu"):
                put(uc, ins, ops[0], get(uc, ins, ops[1]))
            elif mn in ("vxorps", "vxorpd", "vpxor", "vandps", "vandpd", "vpand", "vorps", "vorpd", "vpor", "vandnps", "vandnpd"):
                a, b = get(uc, ins, ops[1]), get(uc, ins, ops[2])
                r = a ^ b if "xor" in mn else (~a & b) if "andn" in mn else a & b if "and" in mn else a | b
                put(uc, ins, ops[0], r)
            elif mn[:4] in ("vadd", "vsub", "vmul", "vdiv", "vmin", "vmax") and mn[-2:] in ("ps", "pd") and len(mn) == 6:
                w = 64 if mn.endswith("pd") else 32
                f = {"vadd": lambda x, y: x + y, "vsub": lambda x, y: x - y, "vmul": lambda x, y: x * y,
                     "vdiv": lambda x, y: x / y, "vmin": lambda x, y: x if x < y else y, "vmax": lambda x, y: x if x > y else y}[mn[:4]]
                put(uc, ins, ops[0], arith(f, get(uc, ins, ops[1]), get(uc, ins, ops[2]), w, bits // w))
            elif mn in ("vbroadcastss", "vbroadcastsd"):
                w = 32 if mn.endswith("ss") else 64
                x = get(uc, ins, ops[1]) & ((1 << w) - 1)
                put(uc, ins, ops[0], pack([x] * (8 * ops[0].size // w), w))
            elif mn == "vcvtps2pd":
                src = get(uc, ins, ops[1])
                n4 = 8 * ops[0].size // 64
                put(uc, ins, ops[0], pack([fromf(tof(x, 32), 64) for x in lanes(src, 32, n4)], 64))
            elif mn == "vcvtpd2ps":
                src = get(uc, ins, ops[1])
                put(uc, ins, ops[0], pack([fromf(tof(x, 64), 32) for x in lanes(src, 64, 8 * ops[1].size // 64)], 32))
            elif re.fullmatch(r"vf(n?)m(add|sub)(132|213|231)(s|p)(s|d)", mn):
                neg, kind, order, sp, sd = re.fullmatch(r"vf(n?)m(add|sub)(132|213|231)(s|p)(s|d)", mn).groups()
                w = 64 if sd == "d" else 32
                d0, s2, s3 = get(uc, ins, ops[0]), get(uc, ins, ops[1]), get(uc, ins, ops[2])
                n = 1 if sp == "s" else 8 * ops[0].size // w
                A, B, Cc = {"132": (d0, s3, s2), "213": (s2, d0, s3), "231": (s2, s3, d0)}[order]
                out = []
                for k in range(n):
                    x, y, z = (tof(lanes(v, w, n)[k], w) for v in (A, B, Cc))
                    x = -x if neg else x
                    out.append(fromf(math.fma(x, y, -z if kind == "sub" else z), w))
                r = pack(out, w)
                if sp == "s":   # scalar: the rest of dst's xmm stays, its upper ymm half is cleared (VEX)
                    r |= d0 & (M128 & ~((1 << w) - 1))
                put(uc, ins, ops[0], r & M128 if sp == "s" else r)
            elif mn == "vextractf128":
                put(uc, ins, ops[0], (get(uc, ins, ops[1]) >> (128 * (ops[2].imm & 1))) & M128)
            elif mn == "vinsertf128":
                a, b, k = get(uc, ins, ops[1]), get(uc, ins, ops[2]) & M128, ops[3].imm & 1
                put(uc, ins, ops[0], (a & ~(M128 << (128 * k))) | (b << (128 * k)))
            else:
                raise NotImplementedError(f"{mn} {ins.op_str}")
        except NotImplementedError as ex:
            print(f"    [avx] not emulated at {rip:#x}: {ex}")
            return False
        st["n"] += 1
        uc.reg_write(X.UC_X86_REG_RIP, rip + ins.size)
        return True
    e.uc.hook_add(UC_HOOK_INSN_INVALID, on_invalid)

    # Unicorn runs VEX-encoded SSE instructions as the legacy two-operand ones: "vdivsd xmm1, xmm0, xmm6" computes
    # xmm1 / xmm6 (its vvvv register, xmm0, is ignored). rekordbox is built for AVX, so in its code (only there: the
    # DLL is SSE) such an instruction first gets its first source copied into the destination, which makes the legacy
    # "dst = dst op src2" (upper bits kept from dst) the VEX result. Where src2 is the destination itself the copy would
    # lose it: those are computed here instead.
    from unicorn import UC_HOOK_CODE
    plan = {}
    scalar = {"add": lambda x, y: x + y, "sub": lambda x, y: x - y, "mul": lambda x, y: x * y,
              "div": lambda x, y: x / y if y else math.copysign(math.inf, x) * math.copysign(1, y) if x else math.nan,
              "min": lambda x, y: x if x < y else y, "max": lambda x, y: x if x > y else y}

    def decide(uc, rip):
        code = bytes(uc.mem_read(rip, 15))
        if code[0] not in (0xC4, 0xC5):
            return None
        ins = next(md.disasm(code, rip), None)
        if not ins:
            return None
        ops = list(ins.operands)
        if len(ops) < 3 or ops[0].type != C.X86_OP_REG or ops[1].type != C.X86_OP_REG:
            return None
        n0, n1 = ins.reg_name(ops[0].reg), ins.reg_name(ops[1].reg)
        if not (n0.startswith("xmm") and n1.startswith("xmm")) or n0 == n1:
            return None
        if ops[2].type == C.X86_OP_REG and ins.reg_name(ops[2].reg) == n0:
            m = re.fullmatch(r"v(add|sub|mul|div|min|max|and|andn|or|xor|sqrt|cvtss2|cvtsd2)(ss|sd|ps|pd)", ins.mnemonic)
            if not m or len(ops) != 3:
                raise NotImplementedError(f"VEX {ins.mnemonic} {ins.op_str} at {rip:#x} (destination is the second source)")
            return ("py", ins, m.group(1), m.group(2))
        return ("copy", regno(n0), regno(n1))

    # Found block by block, the first time each runs: its instructions that need it get a hook of their own, and the
    # block is translated again (a hook on every instruction of rekordbox's code is far too slow).
    seen = set()

    def on_block(uc, addr, size, _):
        if addr in seen or not size:
            return
        seen.add(addr)
        added = False
        a, end = addr, addr + size
        while a < end:
            ins = next(md.disasm(bytes(uc.mem_read(a, 15)), a), None)
            if not ins:
                break
            p = decide(uc, a)
            if p:
                plan[a] = p
                uc.hook_add(UC_HOOK_CODE, on_code, begin=a, end=a)
                added = True
            a += ins.size
        if added:
            uc.ctl_remove_cache(addr, end)
            uc.reg_write(X.UC_X86_REG_RIP, addr)   # (this block again, translated with its hooks)

    def on_code(uc, rip, size, _):
        p = plan.get(rip)
        if not p:
            return
        if p[0] == "copy":
            uc.reg_write(xreg(p[1]), uc.reg_read(xreg(p[2])))
            return
        _, ins, op, kind = p
        ops = list(ins.operands)
        a, b = get(uc, ins, ops[1]), get(uc, ins, ops[2])
        if op in ("sqrt", "cvtss2", "cvtsd2"):   # scalar, of src2; the rest of the register from src1
            wi = 64 if (kind[1] == "d" if op == "sqrt" else op == "cvtsd2") else 32
            wo = 64 if kind[1] == "d" else 32
            x = tof(b & ((1 << wi) - 1), wi)
            y = math.sqrt(x) if x >= 0 else math.nan if op == "sqrt" else x
            r = fromf(y, wo) | (a & (M128 & ~((1 << wo) - 1)))
        elif op in ("and", "andn", "or", "xor"):
            r = a ^ b if op == "xor" else (~a & b) if op == "andn" else a & b if op == "and" else a | b
        else:
            w = 64 if kind[1] == "d" else 32
            n = 1 if kind[0] == "s" else 128 // w
            r = pack([fromf(scalar[op](tof(x, w), tof(y, w)), w) for x, y in zip(lanes(a, w, n), lanes(b, w, n))], w)
            if n == 1:
                r |= a & (M128 & ~((1 << w) - 1))
        uc.reg_write(xreg(regno(ins.reg_name(ops[0].reg))), r & M128)
        uc.reg_write(X.UC_X86_REG_RIP, rip + ins.size)
    return st, on_block


def run(t):
    r = t.r
    e, exe = r.emu, r.exe
    S = lambda n: r.sym(n, M)
    A = lambda n: exe.base + r.table_value("addr", n)
    TD = lambda name: msvc.type_descriptor(exe, name)
    off = lambda key: r.table_value("off", key)

    # ---- the table: what the DLL resolved ------------------------------------------------------------------------
    addrs = {"A_cfxVt": CFX[:3] + "TV23ColorFxFilterDjm900NXS2", "A_cfxProc": CFX_PROC,
             "A_nxs2Vt": "__ZTV13EqualizerNXS2", "A_nxs2Block": NXS2_BLOCK, "A_nxs2Floats": NXS2_FLOATS,
             "A_nxs2KnobTbl": "__ZN13EqualizerNXS213mp_s_vr_eqtblE", "A_nxs2QTbl": "__ZN13EqualizerNXS217mp_mid_LowQ_eqtblE",
             "A_nxs2GainTbl": "__ZN13EqualizerNXS217mp_mid_Gain_eqtblE",
             "A_isoVt": "__ZTV8Isolator", "A_isoBlock": ISO_BLOCK, "A_isoFloats": ISO_FLOATS, "A_isoCurve": "__ZN8Isolator9mpCurveAdE"}
    addrs["A_cfxVt"] = "__ZTV23ColorFxFilterDjm900NXS2"
    for a, n in addrs.items():
        t.eq(r.addr(a, M), A(n), f"{a} resolved from the table")
    fields = {"V_cfxD1": "__ZTV23ColorFxFilterDjm900NXS2|vt:__ZN23ColorFxFilterDjm900NXS2D1Ev|0",
              "O_cfxKnob": CFX_PROC + "|add x22|0", "O_cfxParam": CFX_PROC + "|add x22|1",
              "O_paramGet": CFX_PROC + "|ldr x8|0", "O_cfxOn": CFX_PROC + "|ldr x22|14",
              "O_fxRate": "__ZN10EffectBase15setSamplingRateEi|ldr x0|0",
              "O_nxs2Hi": "__ZN13EqualizerNXS212setParameterEjf|str|0", "O_nxs2Mid": "__ZN13EqualizerNXS212setParameterEjf|str|4",
              "O_nxs2Low": "__ZN13EqualizerNXS212setParameterEjf|str|2", "O_nxs2Rate": "__ZN13EqualizerNXS210initializeEv|ldr|0",
              "O_nxs2FHi": "__ZN13EqualizerNXS210initializeEv|ldr|2", "O_nxs2FMid": "__ZN13EqualizerNXS210initializeEv|ldr|7",
              "O_nxs2FLow": "__ZN13EqualizerNXS210initializeEv|ldr|16", "O_filterA2": "__ZN6Filter15make_eq_peakingEdd|str|1",
              "O_isoHi": "__ZN8Isolator12setParameterEjf|str|0", "O_isoMid": "__ZN8Isolator12setParameterEjf|str|2",
              "O_isoLow": "__ZN8Isolator12setParameterEjf|str|1", "O_isoRate": "__ZN8Isolator10initializeEv|ldr|1"}
    v = {}
    for name, key in fields.items():
        v[name] = off(key)
        t.check(v[name] is not None, f"{name}: the table has {key}")
        t.eq(r.offset(name, M), (v[name], True), f"{name} = {v[name]:#x} from the table")
    t.eq(v["V_cfxD1"], 0, "the CFX's deleting destructor is MSVC's slot 0")

    # ---- the vtables before init: the slots the mod must find ---------------------------------------------------
    vts = {"cfx": A("__ZTV23ColorFxFilterDjm900NXS2") + 0x10, "eq": A("__ZTV13EqualizerNXS2") + 0x10, "iso": A("__ZTV8Isolator") + 0x10}
    for k, td in [("cfx", ".?AVColorFxFilterDjm900NXS2@@"), ("eq", ".?AVEqualizerNXS2@@"), ("iso", ".?AVIsolator@@")]:
        t.eq(msvc.class_vtables(exe, TD(td)), {0: vts[k]}, f"{k}: the table's vtable is the class's (RTTI), its only one")
    size = {"cfx": 32, "eq": 11, "iso": 11}   # (slots: the words after them are the next vtable's)
    before = {k: [e.r64(vt + 8 * i) for i in range(size[k])] for k, vt in vts.items()}
    want_slot = {("cfx", CFX_PROC): None, ("eq", NXS2_FLOATS): None, ("eq", NXS2_BLOCK): None, ("iso", ISO_FLOATS): None, ("iso", ISO_BLOCK): None}
    for (k, fn) in want_slot:
        s = msvc.vtable_slots(exe, vts[k], A(fn))
        t.check(len(s) == 1, f"{fn} is in exactly one slot of its class's vtable", s)
        want_slot[(k, fn)] = s[0] if s else None
    t.eq([want_slot[("eq", NXS2_FLOATS)], want_slot[("eq", NXS2_BLOCK)]], [1, 2], "EqualizerNXS2: processBlock(float*,...) slot 1, (AudioBuffer&,...) slot 2 (MSVC: reverse order)")
    t.eq([want_slot[("iso", ISO_FLOATS)], want_slot[("iso", ISO_BLOCK)]], [1, 2], "Isolator: the same order")
    t.eq(want_slot[("cfx", CFX_PROC)], 25, "ColorFxFilterDjm900NXS2::processEffectConcrete is slot 25 (mac +0xd0 = 26 after two destructors)")

    # ---- init ----------------------------------------------------------------------------------------------------
    r.dev_files()
    e.call(S("init"))
    line = [l for l in r.log if l.startswith("betterfx: on:")]
    t.eq(line[-1] if line else None, "betterfx: on: filter eq isolator; not in this rekordbox build's table: reverb echo roll",
         "init: the filter, EQ and isolator on; the parts without table entries off, each by itself")
    after = {k: [e.r64(vt + 8 * i) for i in range(size[k])] for k, vt in vts.items()}
    changed = {k: [i for i in range(size[k]) if before[k][i] != after[k][i]] for k in vts}
    t.eq(changed, {"cfx": [0, 25], "eq": [1, 2], "iso": [1, 2]}, "init changed exactly these slots")
    t.eq(after["cfx"][25], S("cfxProcess"), "CFX slot 25 -> the mod's cfxProcess")
    t.eq(after["cfx"][0], S("cfxDelete"), "CFX slot 0 -> the mod's cfxDelete")
    t.eq([after["eq"][1], after["eq"][2]], [S("nxs2Floats"), S("nxs2Block")], "EQ slots 1, 2 -> nxs2Floats, nxs2Block")
    t.eq([after["iso"][1], after["iso"][2]], [S("isoFloats"), S("isoBlock")], "isolator slots 1, 2 -> isoFloats, isoBlock")
    t.eq(e.r64(S("o_cfxProcess")), A(CFX_PROC), "the CFX's original is rekordbox's processEffectConcrete")
    t.eq(e.r64(S("o_cfxDelete")), before["cfx"][0], "the CFX's original destructor is the one slot 0 held")
    t.eq([e.r64(S("o_nxs2Floats")), e.r64(S("o_nxs2Block")), e.r64(S("o_isoFloats")), e.r64(S("o_isoBlock"))],
         [A(NXS2_FLOATS), A(NXS2_BLOCK), A(ISO_FLOATS), A(ISO_BLOCK)], "the EQ's and isolator's originals are rekordbox's")

    ctors = CTORS.get(exe.build)
    if not t.check(ctors is not None, f"constructor addresses known for {exe.build}"):
        return
    for k in ("cfx", "eq", "iso"):
        code = bytes(e.mem_read(ctors[k], 0x200))
        stores = any(code[i:i + 3] == b"\x48\x8d\x05" and ctors[k] + i + 7 + struct.unpack_from("<i", code, i + 3)[0] == vts[k]
                     for i in range(len(code) - 7))
        t.check(stores, f"{k}: the constructor at {ctors[k]:#x} stores the class's vtable")

    _, on_block = avx(e)
    text = exe.section(".text")
    e.uc.hook_add(UC_HOOK_BLOCK, on_block, begin=text[0], end=text[1] - 1)
    e.uc.ctl_flush_tb()

    # ---- helpers -------------------------------------------------------------------------------------------------
    def buffers(n, sig):
        L, R = e.alloc(4 * n), e.alloc(4 * n)
        for i in range(n):
            x = sig(i)
            e.wf32(L + 4 * i, x), e.wf32(R + 4 * i, x)
        return L, R

    def floats(p, n):
        return list(struct.unpack(f"<{n}f", bytes(e.mem_read(p, 4 * n))))

    def audio_buffer(L, R, n):   # juce::AudioBuffer<float>: numChannels, size, allocatedBytes, channels (MSVC layout)
        ch = e.alloc(16)
        e.w64(ch, L), e.w64(ch + 8, R)
        b = e.alloc(0x140)
        e.w32(b, 2), e.w32(b + 4, n), e.w64(b + 0x10, ch)
        return b

    sine = lambda f, a=0.25: (lambda i: a * math.sin(2 * math.pi * f * i / FS))
    rms = lambda xs: math.sqrt(sum(x * x for x in xs) / max(1, len(xs)))
    db = lambda a, b: 20 * math.log10(max(a, 1e-12) / max(b, 1e-12))
    vcall = lambda obj, slot: e.r64(e.r64(obj) + 8 * slot)

    # ---- the EQ: rekordbox's object, setParameter, initialize, then processBlock through its vtable ---------------
    def new_eq():
        obj = e.alloc(0x200)
        e.call(ctors["eq"], obj, 44100.0, 512)
        return obj
    eq = new_eq()
    t.eq(e.r64(eq), vts["eq"], "EQ: rekordbox's constructor made the object (its vtable)")
    t.near(e.f64(eq + v["O_nxs2Rate"]), 44100.0, "EQ: the constructor's rate is at O_nxs2Rate")
    knobs = [200.0, 90.0, 40.0]   # HI, MID, LOW (0..255; whole numbers: rekordbox rounds MID for its table)
    for band, k in enumerate(knobs):
        e.call(vcall(eq, 3), eq, band, F32(k))   # setParameter(unsigned band, float): the float in xmm2
    t.eq([e.f32(eq + v[o]) for o in ("O_nxs2Hi", "O_nxs2Mid", "O_nxs2Low")], knobs, "EQ: rekordbox's setParameter(0/1/2) writes the fields the mod reads")
    e.call(vcall(eq, 8), eq)   # onSamplingrateChanged -> initialize: designs rekordbox's three filters for these knobs
    filters = [e.r64(eq + v[o]) for o in ("O_nxs2FHi", "O_nxs2FMid", "O_nxs2FLow")]
    t.check(all(filters) and len(set(filters)) == 3, "EQ: three Filter objects at O_nxs2FHi/FMid/FLow")
    t.check(all(e.f64(f + 8) == 44100.0 for f in filters), "EQ: initialize gave each Filter the rate at O_nxs2Rate (Filter +8)")
    # Unicorn has no AVX/FMA of its own (avx() above stands in for the instructions met), and rekordbox's math library
    # (pow, tan) doesn't come out exact under it: its filters' numerators differ in the 2nd decimal here, so the
    # coefficient-for-coefficient self-check is the live run's (rekordbox on a real CPU logs it). What is checked here
    # needs no pow: each filter's pre-warped frequency (Filter +0x20, from the rate the mod reads) and its denominator
    # (a1 +0x50, a2 +0x60) against the mod's own design formulas (mods/betterfx_dsp.h).
    pw = lambda f0: 2 * FS * math.tan(math.pi * f0 / FS)

    def bil(b2, b1, b0, a2, a1, a0):
        K = 2 * FS
        d0 = a2 * K * K + a1 * K + a0
        return (2 * a0 - 2 * a2 * K * K) / d0, (a2 * K * K - a1 * K + a0) / d0
    shelf_db = lambda k: -20 * (1.15 - k / 126) ** 2 + 0.45 if k < 126 else 0 if k <= 129 else (k - 129) / 21
    kt, qt, gt = (A(n) for n in ("__ZN13EqualizerNXS213mp_s_vr_eqtblE", "__ZN13EqualizerNXS217mp_mid_LowQ_eqtblE", "__ZN13EqualizerNXS217mp_mid_Gain_eqtblE"))
    idx = struct.unpack("<h", bytes(e.mem_read(kt + 2 * int(knobs[1]), 2)))[0]
    q, gdb = e.f32(qt + 4 * idx), e.f32(gt + 4 * idx)
    Ah, Am, Al = (10 ** (x / 20) for x in (shelf_db(knobs[0]), gdb, shelf_db(knobs[2])))
    w = [pw(2200), pw(1000), pw(250)]
    den = [bil(Ah, 0, 0, 1, 2.0 * math.sqrt(Ah) * w[0], Ah * w[0] ** 2) if Ah >= 1 else bil(Ah, 0, 0, 1, 2.0 * w[0], w[0] ** 2),
           bil(1, 0, 0, 1, w[1] / q, w[1] ** 2) if Am >= 1 else bil(1, 0, 0, 1, w[1] / (q * Am), w[1] ** 2),
           bil(1, 0, 0, 1, 1.5 * w[2] / math.sqrt(Al), w[2] ** 2 / Al) if Al >= 1 else bil(1, 0, 0, 1, 1.5 * w[2], w[2] ** 2)]
    for band, f, f0 in zip(("HI", "MID", "LOW"), filters, (2200, 1000, 250)):
        t.near(e.f64(f + 0x20), pw(f0), f"EQ {band}: rekordbox's filter is pre-warped at {f0} Hz for the rate at O_nxs2Rate", tol=1e-3)
    got = [(e.f64(f + v["O_filterA2"] - 0x10), e.f64(f + v["O_filterA2"])) for f in filters]
    for band, g, d in zip(("HI", "MID", "LOW"), got, den):
        t.check(abs(g[0] - d[0]) < 1e-6 and abs(g[1] - d[1]) < 1e-6,
                f"EQ {band}: rekordbox's a1, a2 (Filter +0x50, O_filterA2) equal the mod's design (MID Q {q:.4f} from the knob tables)",
                f"rekordbox {g}, mod {d}")
    n = 4096
    L, R = buffers(n, sine(60))
    e.call(vcall(eq, 2), eq, audio_buffer(L, R, n), 0, n)   # rekordbox's virtual call: the mod's nxs2Block
    e.call(S("tick"))
    t.check(any("EQ self-check at knobs 200.0/90.0/40.0, 44100 Hz" in l for l in r.log),
            "EQ: the mod's first block read the knobs and rate rekordbox set, and ran its self-check")
    t.check(e.r32(S("g_seenEq")) == 1, "EQ: the replacement ran (rekordbox's virtual call of processBlock(AudioBuffer&))")

    # the mod's EQ through rekordbox's virtual calls: knobs at the centre are flat, HI at full is +6 dB
    def eq_gain(kn, f0, slot):
        obj = new_eq()
        for band, k in enumerate(kn):
            e.call(vcall(obj, 3), obj, band, F32(k))
        e.call(vcall(obj, 8), obj)
        L, R = buffers(n, sine(f0))
        for blk in range(0, n, 512):
            if slot == 2:
                e.call(vcall(obj, 2), obj, audio_buffer(L + 4 * blk, R + 4 * blk, 512), 0, 512)
            else:
                e.call(vcall(obj, 1), obj, L + 4 * blk, R + 4 * blk, 512)
        return db(rms(floats(L, n)[n // 2:]), rms([sine(f0)(i) for i in range(n // 2, n)]))
    centre = 127.5
    for f0 in (60, 1000, 10000):
        t.near(eq_gain([centre] * 3, f0, 2), 0.0, f"EQ (AudioBuffer slot): knobs at the centre, {f0} Hz unchanged", tol=0.05)
    t.near(eq_gain([255.0, centre, centre], 10000, 1), 6.0, "EQ (float slot): HI at full gives +6 dB at 10 kHz", tol=0.6)
    t.check(eq_gain([centre, centre, 0.0], 40, 1) < -20, "EQ (float slot): LOW at zero cuts 40 Hz by over 20 dB")

    # ---- the isolator ---------------------------------------------------------------------------------------------
    def new_iso(kn):
        obj = e.alloc(0x200)
        e.call(ctors["iso"], obj, 44100.0, 512)
        for band, k in enumerate(kn):
            e.call(vcall(obj, 3), obj, band, F32(k))
        e.call(vcall(obj, 8), obj)
        return obj
    iso_knobs = [255.0, 127.0, 0.0]
    iso = new_iso(iso_knobs)
    t.eq(e.r64(iso), vts["iso"], "isolator: rekordbox's constructor made the object")
    t.eq([e.r32(iso + v[o]) for o in ("O_isoHi", "O_isoMid", "O_isoLow")], [255, 127, 0], "isolator: setParameter(0/1/2) writes the ints the mod reads")
    t.near(e.f64(iso + v["O_isoRate"]), 44100.0, "isolator: the rate at O_isoRate")
    curve = A("__ZN8Isolator9mpCurveAdE")
    t.eq([round(e.f32(curve + 4 * i), 4) for i in (0, 127, 255)], [0.0, 1.0, 1.9953], "isolator: the curve array (kill, unity, +6 dB)")
    for f0, want, what in ((40, None, "LOW killed"), (1000, 0.0, "MID unity"), (15000, 6.0, "HI +6 dB")):
        obj = new_iso(iso_knobs)
        L, R = buffers(n, sine(f0))
        for blk in range(0, n, 256):
            if blk % 512:
                e.call(vcall(obj, 1), obj, L + 4 * blk, R + 4 * blk, 256)
            else:
                e.call(vcall(obj, 2), obj, audio_buffer(L + 4 * blk, R + 4 * blk, 256), 0, 256)
        g = db(rms(floats(L, n)[n // 2:]), rms([sine(f0)(i) for i in range(n // 2, n)]))
        t.check(g < -30 if want is None else abs(g - want) < 0.7, f"isolator at {f0} Hz ({what}), both slots: {g:+.1f} dB")
    t.check(e.r32(S("g_seenIso")) > 0, "isolator: the replacement ran")

    # ---- the Color FX Filter: rekordbox's object, its knobs and on flag, processEffect -----------------------------
    cfx = e.alloc(0x800)
    e.call(ctors["cfx"], cfx, FS, 512)
    t.eq(e.r64(cfx), vts["cfx"], "CFX: rekordbox's constructor made the object")
    t.eq(e.r32(cfx + v["O_fxRate"]), FS, "CFX: the constructor's rate at O_fxRate")
    for k in ("O_cfxKnob", "O_cfxParam"):
        lp = cfx + v[k]
        t.check(e.r64(lp) and exe.contains(e.r64(lp)), f"CFX: a parameter object with a vtable in rekordbox.exe at {k}")
    seen = S("g_seenCfx")
    # EffectBase::setParameter(int, float) (slot 14: mac's 15, one destructor less), as RekordboxDjColorFxLayer does
    e.call(vcall(cfx, 14), cfx, 0, F32(0.2))
    e.call(vcall(cfx, 14), cfx, 1, F32(0.7))
    for k, want in (("O_cfxKnob", 0.2), ("O_cfxParam", 0.7)):
        out = e.alloc(8)
        e.call(e.r64(e.r64(cfx + v[k]) + v["O_paramGet"]), cfx + v[k], out)
        t.near(e.f32(out), want, f"CFX: setParameter's value read back through {k} and the getter slot O_paramGet", tol=1e-6)
    t.eq(e.r8(cfx + v["O_cfxOn"]), 0, "CFX: off before turnOn")
    e.call(vcall(cfx, 7), cfx, 0.0)   # EffectBase::turnOn(float) (slot 7: calls onCalledTurnOn, slot 29)
    t.eq(e.r8(cfx + v["O_cfxOn"]), 1, "CFX: turnOn (slot 7) sets the byte at O_cfxOn")

    # rekordbox's entry point: EffectBase::processEffect (slot 18) calls processEffectConcrete through the vtable
    def cfx_run(obj, f0, blocks=16, bs=512):
        L, R = buffers(blocks * bs, sine(f0))
        for b in range(blocks):
            e.call(vcall(obj, 18), obj, L + 4 * b * bs, R + 4 * b * bs, bs)
        out = floats(L, blocks * bs)[blocks * bs // 2:]
        ref = [sine(f0)(i) for i in range(blocks * bs // 2, blocks * bs)]
        return db(rms(out), rms(ref)), out, ref
    calls0 = e.r32(seen)
    g_lo, _, _ = cfx_run(cfx, 200)
    t.check(e.r32(seen) > calls0, "CFX: rekordbox's processEffect reached the mod's replacement", e.r32(seen) - calls0)
    t.near(e.f32(seen + 4), 0.2, "CFX: the replacement read the knob rekordbox set (0.2)", tol=1e-6)
    t.near(e.f32(seen + 8), 0.7, "CFX: and the PARAMETER (0.7)", tol=1e-6)
    t.eq((e.r32(seen + 16), e.r32(seen + 20)), (1, FS), "CFX: and the on flag and the rate")
    g_hi, _, _ = cfx_run(cfx, 10000)
    t.check(abs(g_lo) < 3 and g_hi < -30, f"CFX knob 0.2 (low-pass, about 1.8 kHz): 200 Hz {g_lo:+.1f} dB, 10 kHz {g_hi:+.1f} dB")
    e.call(vcall(cfx, 14), cfx, 0, F32(0.5))
    cfx_run(cfx, 1000, blocks=8)   # (the 10 ms ramps back to dry)
    _, out, ref = cfx_run(cfx, 1000)
    t.check(out == [struct.unpack("<f", struct.pack("<f", x))[0] for x in ref], "CFX knob at the centre: output bit-identical to the input")
    # the deleting destructor: rekordbox's, after the mod gave the object's state back
    owners = lambda: [e.r64(S("g_cfx") + 8 * i) for i in range(32)]
    t.check(cfx in owners(), "CFX: the object holds a state slot")
    e.call(vcall(cfx, 0), cfx, 0)   # scalar deleting destructor, flags 0 (destroy, don't free: our memory)
    t.check(cfx not in owners(), "CFX: its destructor (slot 0, the mod's cfxDelete) freed the slot and ran rekordbox's")

    # ---- the "state" command --------------------------------------------------------------------------------------
    r.commands["betterfx"] = ["state"]
    e.call(S("tick"))
    st = [l for l in r.log if l.startswith("betterfx: filter on") or l.startswith("betterfx: eq on") or l.startswith("betterfx: reverb off")]
    t.check(len(st) == 3, "state: logs the parts and their counts", st)

    # ---- a table without the EQ's lines: only that part is off -----------------------------------------------------
    with tempfile.TemporaryDirectory() as d:
        src = r.table_path
        keep = [l for l in open(src) if "EqualizerNXS2" not in l]
        open(os.path.join(d, os.path.basename(src)), "w").writelines(keep)
        r2 = rbmods.Rbmods(exe.path, r.dll.path, tables=d)
        r2.dev_files()
        r2.emu.call(r2.sym("init", M))
        line = [l for l in r2.log if l.startswith("betterfx: on:")]
        t.eq(line[-1] if line else None, "betterfx: on: filter; not in this rekordbox build's table: eq reverb echo roll",
             "a table without the EQ's lines: the filter stays on, the EQ (and isolator, one switch) is off")
        t.check(not any("betterfx is off" in l for l in r2.log), "and the mod itself isn't switched off by the missing entries")
