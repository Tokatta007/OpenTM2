"""A small R3000 interpreter: runs a PS1 program's plain data-setup functions (no GTE, no hardware), so a converter can
read the numbers those functions write (TM1's car stats, ramps and routes) from the player's own disc."""
import struct

RAM = 0x200000


def s16(v): return v - 0x10000 if v & 0x8000 else v
def s32(v): v &= 0xFFFFFFFF; return v - 0x100000000 if v & 0x80000000 else v


class Exe:
    def __init__(self, data):
        if data[:8] != b'PS-X EXE':
            raise ValueError('not a PS-X EXE')
        self.pc0, self.gp0, self.taddr, self.tsize = struct.unpack_from('<4I', data, 0x10)
        self.code = data[0x800:0x800 + self.tsize]

    def word(self, addr):
        o = addr - self.taddr
        return struct.unpack_from('<I', self.code, o)[0] if 0 <= o <= len(self.code) - 4 else None

    def words(self):
        for o in range(0, len(self.code) - 3, 4):
            yield self.taddr + o, struct.unpack_from('<I', self.code, o)[0]


class Cpu:
    def __init__(self, exe):
        self.exe = exe
        self.mem = bytearray(RAM)
        o = exe.taddr & 0x1FFFFF
        self.mem[o:o + len(exe.code)] = exe.code
        self.scratch = bytearray(0x400)
        self.r = [0] * 32
        self.hi = self.lo = 0
        self.stores = []        # (addr, size, value) in order
        self.calls = []
        self.stubs = {}         # function address -> return value (not followed)
        self.r[29] = 0x801FFF00
        self.r[28] = exe.gp0

    def _loc(self, a):
        a &= 0xFFFFFFFF
        if 0x1F800000 <= a < 0x1F800400:
            return self.scratch, a - 0x1F800000
        return self.mem, a & 0x1FFFFF

    def rd(self, a, n):
        m, o = self._loc(a)
        return int.from_bytes(m[o:o + n], 'little')

    def wr(self, a, n, v):
        m, o = self._loc(a)
        m[o:o + n] = (v & ((1 << (8 * n)) - 1)).to_bytes(n, 'little')
        self.stores.append((a & 0xFFFFFFFF, n, v & ((1 << (8 * n)) - 1)))

    def call(self, addr, args=(), limit=200000):
        """run the function at addr with args in a0..a3; returns v0"""
        for i, a in enumerate(args):
            self.r[4 + i] = a & 0xFFFFFFFF
        self.r[31] = 0xDEAD0000
        pc, npc = addr, addr + 4
        steps = 0
        while pc != 0xDEAD0000:
            steps += 1
            if steps > limit:
                raise RuntimeError('step limit at %08X' % pc)
            pc, npc = npc, self.step(pc, npc)
        return self.r[2]

    def step(self, pc, npc):
        w = self.rd(pc, 4)
        r = self.r
        op, rs, rt, rd, sa, fn = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
        imm, uimm = s16(w & 0xFFFF), w & 0xFFFF
        nxt = npc + 4

        def setr(i, v):
            if i:
                r[i] = v & 0xFFFFFFFF
        if op == 0:
            if fn == 0: setr(rd, r[rt] << sa)
            elif fn == 2: setr(rd, r[rt] >> sa)
            elif fn == 3: setr(rd, s32(r[rt]) >> sa)
            elif fn == 4: setr(rd, r[rt] << (r[rs] & 31))
            elif fn == 6: setr(rd, r[rt] >> (r[rs] & 31))
            elif fn == 7: setr(rd, s32(r[rt]) >> (r[rs] & 31))
            elif fn == 8: nxt = r[rs]
            elif fn == 9:
                tgt = r[rs]
                setr(rd, npc + 4)
                nxt = self._jal(tgt, npc + 4, rd)
            elif fn == 16: setr(rd, self.hi)
            elif fn == 18: setr(rd, self.lo)
            elif fn == 17: self.hi = r[rs]
            elif fn == 19: self.lo = r[rs]
            elif fn in (24, 25):
                a, b = (s32(r[rs]), s32(r[rt])) if fn == 24 else (r[rs], r[rt])
                p = a * b
                self.lo, self.hi = p & 0xFFFFFFFF, (p >> 32) & 0xFFFFFFFF
            elif fn in (26, 27):
                a, b = (s32(r[rs]), s32(r[rt])) if fn == 26 else (r[rs], r[rt])
                if b:
                    q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)
                    self.lo, self.hi = q & 0xFFFFFFFF, (a - q * b) & 0xFFFFFFFF
            elif fn in (32, 33): setr(rd, r[rs] + r[rt])
            elif fn in (34, 35): setr(rd, r[rs] - r[rt])
            elif fn == 36: setr(rd, r[rs] & r[rt])
            elif fn == 37: setr(rd, r[rs] | r[rt])
            elif fn == 38: setr(rd, r[rs] ^ r[rt])
            elif fn == 39: setr(rd, ~(r[rs] | r[rt]))
            elif fn == 42: setr(rd, int(s32(r[rs]) < s32(r[rt])))
            elif fn == 43: setr(rd, int(r[rs] < r[rt]))
            elif fn in (12, 13): raise RuntimeError('syscall/break at %08X' % pc)
            else: raise RuntimeError('special %d at %08X' % (fn, pc))
        elif op == 1:
            v = s32(r[rs])
            take = v < 0 if rt in (0, 16) else v >= 0
            if rt in (16, 17): setr(31, npc + 4)
            if take: nxt = npc + (imm << 2)
        elif op in (2, 3):
            tgt = (npc & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
            if op == 3:
                setr(31, npc + 4)
                nxt = self._jal(tgt, npc + 4, 31)
            else:
                nxt = tgt
        elif op == 4:
            if r[rs] == r[rt]: nxt = npc + (imm << 2)
        elif op == 5:
            if r[rs] != r[rt]: nxt = npc + (imm << 2)
        elif op == 6:
            if s32(r[rs]) <= 0: nxt = npc + (imm << 2)
        elif op == 7:
            if s32(r[rs]) > 0: nxt = npc + (imm << 2)
        elif op in (8, 9): setr(rt, r[rs] + imm)
        elif op == 10: setr(rt, int(s32(r[rs]) < imm))
        elif op == 11: setr(rt, int(r[rs] < (imm & 0xFFFFFFFF)))
        elif op == 12: setr(rt, r[rs] & uimm)
        elif op == 13: setr(rt, r[rs] | uimm)
        elif op == 14: setr(rt, r[rs] ^ uimm)
        elif op == 15: setr(rt, uimm << 16)
        elif op in (16, 18): pass  # cop0/cop2: ignored
        elif op in (32, 33, 35, 36, 37):
            a = r[rs] + imm
            n = {32: 1, 36: 1, 33: 2, 37: 2, 35: 4}[op]
            v = self.rd(a, n)
            if op == 32 and v & 0x80: v -= 0x100
            if op == 33 and v & 0x8000: v -= 0x10000
            setr(rt, v)
        elif op in (34, 38):  # lwl/lwr: treat as aligned word pieces
            a = (r[rs] + imm) & 0xFFFFFFFF
            al = a & ~3
            v = self.rd(al, 4)
            sh = (a & 3) * 8
            if op == 34:
                setr(rt, (r[rt] & (0x00FFFFFF >> sh)) | ((v << (24 - sh)) & 0xFFFFFFFF))
            else:
                setr(rt, (r[rt] & ((0xFFFFFF00 << (24 - sh)) & 0xFFFFFFFF)) | (v >> sh))
        elif op in (40, 41, 43):
            n = {40: 1, 41: 2, 43: 4}[op]
            self.wr(r[rs] + imm, n, r[rt])
        elif op in (42, 46):
            pass  # swl/swr: ignored (unaligned copies)
        elif op in (50, 58):
            pass  # lwc2/swc2
        else:
            raise RuntimeError('op %d at %08X' % (op, pc))
        return nxt

    def _jal(self, tgt, ret, link):
        self.calls.append(tgt)
        if tgt in self.stubs:
            self.r[2] = self.stubs[tgt] & 0xFFFFFFFF
            return ret
        return tgt


def disasm_jals(exe, start, end):
    """the jal targets between start and end, in order"""
    out = []
    for a in range(start, end, 4):
        w = exe.word(a)
        if w is not None and w >> 26 == 3:
            out.append((a, ((a + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)))
    return out


def func_start(exe, addr):
    """walk back to the 'addiu sp, sp, -N' that opens the function holding addr"""
    a = addr
    while a > exe.taddr:
        w = exe.word(a)
        if w >> 16 == 0x27BD and w & 0x8000:
            return a
        a -= 4
    return None


def li_at(exe, value):
    """addresses of 'addiu rX, zero, value' / 'ori rX, zero, value'"""
    out = []
    for a, w in exe.words():
        if (w >> 26 in (9, 13)) and (w >> 21) & 31 == 0 and w & 0xFFFF == value & 0xFFFF:
            out.append(a)
    return out
