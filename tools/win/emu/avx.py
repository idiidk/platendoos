"""Python stand-ins for the AVX / FMA instructions Unicorn doesn't run, so rekordbox's DSP code can (its VEX.128
forms: vblendvps / vblendvpd, and the scalar vfmadd / vfmsub / vfnmadd ss / sd; anything else stays an invalid
instruction). The scalar FMAs are computed in Python doubles (not fused): code compared with itself is unaffected.
    avx.install(emu)
"""
import struct

import capstone
from capstone import x86_const as CX
from unicorn import UC_HOOK_INSN_INVALID
from unicorn import x86_const as UX


def install(e):
    """Runs the instructions above in Python when Unicorn finds them invalid."""
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail = True
    def xreg(name):
        return getattr(UX, 'UC_X86_REG_' + name.upper())
    def rd(op, ins, size=16):
        if op.type == CX.X86_OP_REG:
            v = e.uc.reg_read(xreg(ins.reg_name(op.reg)))
            return v.to_bytes(16, 'little')[:size] if isinstance(v, int) else bytes(v)[:size]
        m = op.mem
        a = m.disp
        if m.base: a += ins.address + ins.size if m.base == CX.X86_REG_RIP else e.uc.reg_read(xreg(ins.reg_name(m.base)))
        if m.index: a += e.uc.reg_read(xreg(ins.reg_name(m.index))) * m.scale
        return e.mem_read(a & (2**64 - 1), size)
    def wr(op, ins, b):
        e.uc.reg_write(xreg(ins.reg_name(op.reg)), int.from_bytes(b.ljust(16, b'\0'), 'little'))
    def hook(uc, _):   # (True: done, go on after it)
        rip = uc.reg_read(UX.UC_X86_REG_RIP)
        ins = next(md.disasm(e.mem_read(rip, 16), rip))
        ops = ins.operands
        mn = ins.mnemonic
        if mn in ('vblendvpd', 'vblendvps'):
            w = 8 if mn.endswith('pd') else 4
            a, b, m = rd(ops[1], ins), rd(ops[2], ins), rd(ops[3], ins)
            out = b''.join((b if m[i + w - 1] & 0x80 else a)[i:i + w] for i in range(0, 16, w))
            wr(ops[0], ins, out)
        elif mn.startswith('vfmadd') or mn.startswith('vfmsub') or mn.startswith('vfnmadd'):
            sd = mn.endswith('sd'); f = 'd' if sd else 'f'; w = 8 if sd else 4
            order = mn[len(mn) - 5:len(mn) - 2] if mn[-2:] in ('sd', 'ss') else None
            d0 = rd(ops[0], ins); x1 = rd(ops[1], ins); x2 = rd(ops[2], ins, 16 if ops[2].type == CX.X86_OP_REG else w)
            v = {'1': struct.unpack_from('<' + f, d0)[0], '2': struct.unpack_from('<' + f, x1)[0], '3': struct.unpack_from('<' + f, x2)[0]}
            a, b, c = v[order[0]], v[order[1]], v[order[2]]
            r = a * b + c if mn.startswith('vfmadd') else a * b - c if mn.startswith('vfmsub') else -(a * b) + c
            if not sd: r = struct.unpack('<f', struct.pack('<f', r))[0]
            wr(ops[0], ins, struct.pack('<' + f, r) + d0[w:16])
        else:
            return False
        uc.reg_write(UX.UC_X86_REG_RIP, rip + ins.size)
        return True
    e.uc.hook_add(UC_HOOK_INSN_INVALID, hook)
