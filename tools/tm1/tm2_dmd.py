"""TM2 DMD ("DXSP" 0x43) reading and writing for the TM1 arena converter.

Layouts: the decomp's docs/FILE_FORMATS.md section 2 (node types 0-5, 8, 9, 11, 12). A TM2 level DMD loads at
0x80019C40: header +0x0C that address, +0x10 the coordinate shift (3), +0x14 the address of the root count (+0x18),
+0x18 the root count, +0x1C the roots. Every pointer = 0x80019C40 + file offset.
"""
import struct

LEVEL_BASE = 0x80019C40


class Tm2Dmd:
    def __init__(self, data):
        if data[:4] != b'DXSP':
            raise ValueError('not a DMD')
        self.d = data
        self.base = struct.unpack_from('<I', data, 0x0C)[0]
        self.shift = struct.unpack_from('<I', data, 0x10)[0]
        self.nroot = struct.unpack_from('<I', data, 0x18)[0]
        self.roots = [self.p(0x1C + 4 * i) for i in range(self.nroot)]

    def u8(self, o): return self.d[o]
    def u16(self, o): return struct.unpack_from('<H', self.d, o)[0]
    def s16(self, o): return struct.unpack_from('<h', self.d, o)[0]
    def s32(self, o): return struct.unpack_from('<i', self.d, o)[0]
    def u32(self, o): return struct.unpack_from('<I', self.d, o)[0]

    def p(self, o):
        v = self.u32(o)
        if v == 0:
            return None
        off = v - self.base
        if not 0 <= off < len(self.d):
            raise ValueError(f'pointer {v:08X} at {o:X} outside the file')
        return off

    def op(self, o): return self.u8(o)
    def kind(self, o): return self.u16(o + 2)

    def children(self, o):
        op = self.u8(o)
        if op == 1:
            return [self.p(o + 0x18 + 4 * i) for i in range(self.u8(o + 0x14))]
        if op == 2:
            return [self.p(self.p(o + 0x14 + 4 * i) + 8) for i in range(self.s32(o + 0x10))]
        if op == 3:
            return [self.p(o + 0x20 + 4 * i) for i in range(self.u8(o + 0x0B))]
        if op == 4:
            return [self.p(o + 0x14 + 4 * i) for i in range(self.u8(o + 0x12))]
        if op == 5:
            return [self.p(o + 0x28 + 4 * i) for i in range(self.u8(o + 0x26))]
        if op == 9:
            return [self.p(o + 0x10 + 4 * i) for i in range(self.u8(o + 0x06))]
        if op == 11:
            return [self.p(o + 0x08), self.p(o + 0x0C)]
        if op == 12:
            return [self.p(o + 0x08 + 4 * i) for i in range(self.u16(o + 0x06))]
        return []

    def walk(self, o, fn, depth=0, seen=None):
        if seen is None:
            seen = set()
        if o is None or o in seen:
            return seen
        seen.add(o)
        fn(o, depth)
        for c in self.children(o):
            self.walk(c, fn, depth + 1, seen)
        return seen

    def polys(self, o):
        p, out = self.p(o + 0x0C), []
        for _ in range(self.u32(o + 0x10)):
            n = self.u8(p + 2) * 4
            out.append((p, n))
            p += n
        return out
