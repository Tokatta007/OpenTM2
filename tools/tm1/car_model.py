"""Twisted Metal 1 cars as Twisted Metal 2 car models: a TM2 car's DMD / TMS pair whose look is a TM1 car's.

TM1's level files (UADMD\\WH1.DMD and the other levels) hold each car in the same tree as TM2's car files: a damage
switch (kind + 1) with three stages, each with the tires (switch kind + 2, or wheel transforms), the body LODs, the
shadow (kind + 3) and the headlights (kind + 4), in the same units as TM2's models (TM2's Sweet Tooth is TM1's,
vertex for vertex). So a converted car is the TM2 car's own file with its three damage stages and its shadow
replaced by TM1's, keeping every node the game finds by id: the root, the turbo flames (+6), the freeze model (+7),
the hit box, the special weapon's models (ids 2000 and up), the spinning parts (+2 transforms) and the wreck (+5).

TM1's texture words hold VRAM positions (its level TMS places every image); TM2's car files index the images of
their own TMS (the decomp's docs/FILE_FORMATS.md 2.7). The converter finds each polygon's image by its texture page,
CLUT and UVs, and writes a TMS of those images (with their CLUTs) plus the TM2 car's own images that the kept nodes
use. Layouts: FILE_FORMATS.md sections 2 and 3; TM1's node layouts from the TM1 decompilation's SCENE.H (read as
documentation, no code taken). Every file read here comes from the player's own discs.
"""
import copy
import math
import struct
import zlib

TM1_SHADOW = False  # TM1's own shadow picture under the car (else the TM2 car's own shadow, at the TM1 model's size)

BASE = 0x80019C40  # TM2: the address a car DMD's pointers are built for (relocated at load)
TM1_SIZE = {0: 0x5C, 1: 0x18, 2: 0x14, 3: 0x10, 4: 0x14, 5: 0x28, 9: 0x08}
TM2_SIZE = {0: 0x2C, 1: 0x18, 2: 0x14, 3: 0x20, 4: 0x14, 5: 0x28, 8: 0x50, 9: 0x10, 11: 0x10, 12: 0x08}


def u8(d, o): return d[o]
def u16(d, o): return struct.unpack_from('<H', d, o)[0]
def s16(d, o): return struct.unpack_from('<h', d, o)[0]
def u32(d, o): return struct.unpack_from('<I', d, o)[0]
def s32(d, o): return struct.unpack_from('<i', d, o)[0]


class Node:
    """A TM2 model node: op, its fixed header (pointer fields rewritten when written), children and data."""
    def __init__(self, op, hdr):
        self.op = op
        self.hdr = bytearray(hdr)
        self.kids = []      # child nodes (LOD: the record children)
        self.recs = []      # LOD: (max, min) per child
        self.chain = None   # animation +0x1C, hit box +0x0C: a node or None
        self.mesh = None    # Mesh for op 0

    @property
    def id(self): return u16(self.hdr, 2)

    @id.setter
    def id(self, v): struct.pack_into('<H', self.hdr, 2, v)

    def walk(self, fn, seen=None):
        seen = set() if seen is None else seen
        if id(self) in seen:
            return seen
        seen.add(id(self))
        fn(self)
        for k in self.kids:
            k.walk(fn, seen)
        return seen


def group(kids, ident=0, flags=0, sub=0, sphere=(0, 0, 0, 0)):
    n = Node(1, struct.pack('<BBH3iiBBH', 1, 0, ident, *sphere, len(kids), flags, sub))
    n.kids = list(kids)
    return n


def offset(kids, t):
    n = Node(4, struct.pack('<BBH3iHBB', 4, 0, 0, *t, 0, len(kids), 0))
    n.kids = list(kids)
    return n


class Mesh:
    """Vertices, normals and primitive records (each a bytearray in the TM2 layout, CLUT 0, tpage = image index)."""
    def __init__(self, verts, norms, prims):
        self.verts, self.norms, self.prims = verts, norms, prims


def prim_fields(p):
    """(vertex indices, normal index offset in bytes, normal count, texture word count, colour count, window flag)"""
    T, C = p[0] & 0x7F, p[1]
    ctl = u32(p, 12)
    kind, light, nofs = (ctl >> 16) & 7, (ctl >> 19) & 7, (ctl >> 24) & 0xF
    vi = struct.unpack_from('<4h', p, 4)
    vs = list(vi[:kind]) if kind in (3, 4) else [vi[0]]
    nn = {0: 0, 1: 1, 3: 3, 4: 4}.get(light, 0)
    return vs, 16 + 4 * nofs, nn, T, C, p[0] >> 7


# ---- reading TM2 car files ----

class Tm2Reader:
    def __init__(self, data):
        if data[:4] != b'DXSP':
            raise ValueError('not a DMD')
        self.d = data
        self.base = u32(data, 0x0C)
        self.memo = {}
        self.roots = [self.node(self.p(0x1C + 4 * i)) for i in range(u32(data, 0x18))]

    def p(self, o):
        v = u32(self.d, o)
        return None if v == 0 else v - self.base

    def node(self, o):
        if o is None:
            return None
        if o in self.memo:
            return self.memo[o]
        d = self.d
        op = d[o]
        n = Node(op, d[o:o + TM2_SIZE.get(op, 4)])
        self.memo[o] = n
        if op == 0:
            n.mesh = self.mesh(o)
        elif op == 1:
            n.kids = [self.node(self.p(o + 0x18 + 4 * i)) for i in range(d[o + 0x14])]
        elif op == 2:
            for i in range(s32(d, o + 0x10)):
                r = self.p(o + 0x14 + 4 * i)
                n.recs.append((u32(d, r), u32(d, r + 4)))
                n.kids.append(self.node(self.p(r + 8)))
        elif op == 3:
            n.kids = [self.node(self.p(o + 0x20 + 4 * i)) for i in range(d[o + 0x0B])]
            n.chain_off = self.p(o + 0x1C)
        elif op == 4:
            n.kids = [self.node(self.p(o + 0x14 + 4 * i)) for i in range(d[o + 0x12])]
        elif op == 5:
            n.kids = [self.node(self.p(o + 0x28 + 4 * i)) for i in range(d[o + 0x26])]
        elif op == 8:
            n.chain_off = self.p(o + 0x0C)
        elif op == 9:
            n.kids = [self.node(self.p(o + 0x10 + 4 * i)) for i in range(d[o + 0x06])]
        elif op == 12:
            n.kids = [self.node(self.p(o + 0x08 + 4 * i)) for i in range(u16(d, o + 0x06))]
        else:
            raise ValueError(f'TM2 node type {op} at {o:X}: not in car files')
        return n

    def resolve_chains(self):
        for o, n in self.memo.items():
            c = getattr(n, 'chain_off', None)
            n.chain = self.memo.get(c) if c is not None else None

    def mesh(self, o):
        d = self.d
        vp, np_, pp, count = self.p(o + 4), self.p(o + 8), self.p(o + 12), u32(d, o + 16)
        prims, maxv, maxn, q = [], -1, -1, pp
        for _ in range(count):
            p = bytearray(d[q:q + d[q + 2] * 4])
            vs, no, nn, *_ = prim_fields(p)
            maxv = max([maxv] + vs)
            if nn:
                maxn = max([maxn] + list(struct.unpack_from('<%dh' % nn, p, no)))
            prims.append(p)
            q += len(p)
        verts = [struct.unpack_from('<3h', d, vp + 8 * i) for i in range(maxv + 1)]
        norms = [struct.unpack_from('<3h', d, np_ + 8 * i) for i in range(maxn + 1)] if np_ is not None else []
        return Mesh(verts, norms, prims)


# ---- reading TM1 level car models ----

class Tm1Reader:
    """TM1 level DMD (header +0x0C base, +0x14 root count, +0x18 roots); nodes per SCENE.H."""
    def __init__(self, data):
        if data[:4] != b'DXSP':
            raise ValueError('not a DMD')
        self.d = data
        self.base = u32(data, 0x0C)
        self.roots = [self.p(0x18 + 4 * i) for i in range(u32(data, 0x14))]

    def p(self, o):
        v = u32(self.d, o)
        return None if v == 0 else v - self.base

    def children(self, o):
        d, op = self.d, self.d[o]
        if op == 1:
            return [self.p(o + 0x18 + 4 * i) for i in range(d[o + 0x14])]
        if op == 2:
            return [self.p(self.p(o + 0x14 + 4 * i) + 8) for i in range(s32(d, o + 0x10))]
        if op == 3:
            return [self.p(o + 0x10 + 4 * i) for i in range(d[o + 0x0B])]
        if op == 4:
            return [self.p(o + 0x14 + 4 * i) for i in range(d[o + 0x12])]
        if op == 5:
            return [self.p(o + 0x28 + 4 * i) for i in range(d[o + 0x26])]
        if op == 9:
            return [self.p(o + 0x08 + 4 * i) for i in range(d[o + 0x06])]
        return []

    def root(self, kind):
        return next((r for r in self.roots if r is not None and u16(self.d, r + 2) == kind), None)

    def find(self, o, fn, seen=None):
        """every node under o (each once) for which fn(offset) is true"""
        seen = set() if seen is None else seen
        out = []
        if o is None or o in seen:
            return out
        seen.add(o)
        if fn(o):
            out.append(o)
        for c in self.children(o):
            out += self.find(c, fn, seen)
        return out

    def mesh_raw(self, o):
        """(vertices, normals, prims) of a mesh with its own compact arrays (TM1 meshes share level pools)"""
        d = self.d
        vp, np_, pp, count = self.p(o + 4), self.p(o + 8), self.p(o + 12), s32(d, o + 16)
        prims, q = [], pp
        vmap, nmap, verts, norms = {}, {}, [], []
        for _ in range(count):
            p = bytearray(d[q:q + d[q + 2] * 4])
            q += len(p)
            vs, no, nn, *_ = prim_fields(p)
            ctl = u32(p, 12)
            kind = (ctl >> 16) & 7
            for k, v in enumerate(vs):
                if v not in vmap:
                    vmap[v] = len(verts)
                    verts.append(struct.unpack_from('<3h', d, vp + 8 * v))
                struct.pack_into('<h', p, 4 + 2 * k, vmap[v])
            for k in range(nn):
                v = s16(p, no + 2 * k)
                if v not in nmap:
                    nmap[v] = len(norms)
                    norms.append(struct.unpack_from('<3h', d, np_ + 8 * v))
                struct.pack_into('<h', p, no + 2 * k, nmap[v])
            # control word: keep the kind, lighting, stride, offsets and the double-sided bit; bits 0..15 are
            # TM1's own (TM2's are 0 but for its z bias, and the quadrant bits rewritten at load)
            struct.pack_into('<I', p, 12, ctl & 0xFFFF0000)
            if kind not in (3, 4) and kind != 1:
                pass  # point sprites: +6 / +8 are sizes in model units, the same units in both games
            prims.append(p)
        return verts, norms, prims


# ---- TM1 textures: a level TMS's images at their VRAM places ----

class Tm1Tms:
    """TM1 TMS: 'TXSP', 0x43, stamp, count, then count x {u32 size, TIM} (no key table, unlike TM2's)."""
    def __init__(self, data):
        self.images = []   # dicts: mode, x, y, w, h (VRAM units), pix, clut (cx, cy, cw, ch, colors)
        n, o = u32(data, 12), 0x10
        for _ in range(n):
            size, t = u32(data, o), o + 4
            flags, p = u32(data, t + 4), t + 8
            clut = None
            if flags & 8:
                cl, cx, cy, cw, ch = struct.unpack_from('<IHHHH', data, p)
                clut = (cx, cy, cw, ch, list(struct.unpack_from('<%dH' % (cw * ch), data, p + 12)))
                p += cl
            bl, bx, by, bw, bh = struct.unpack_from('<IHHHH', data, p)
            self.images.append(dict(mode=flags & 3, x=bx, y=by, w=bw, h=bh, pix=data[p + 12:p + 12 + bw * bh * 2],
                                    clut=clut))
            o += 4 + size

    def image_at(self, mode, x0, y0, x1, y1):
        for i, im in enumerate(self.images):
            if im['mode'] == mode and im['x'] <= x0 and x1 < im['x'] + im['w'] and im['y'] <= y0 and y1 < im['y'] + im['h']:
                return i
        return None

    def clut_at(self, cx, cy, count):
        for im in self.images:
            c = im['clut']
            if c and c[0] <= cx and cx + count <= c[0] + c[2] and c[1] <= cy < c[1] + c[3]:
                row = (cy - c[1]) * c[2] + (cx - c[0])
                return c[4][row:row + count]
        return None


def tim(mode, w, h, pix, colors):
    """a PS1 TIM: 4-bit (16 colours) or 8-bit (256) with its CLUT, or 15-bit; VRAM x / y 0 (a car's are placed)"""
    out = struct.pack('<II', 0x10, mode | (8 if mode < 2 else 0))
    if mode < 2:
        out += struct.pack('<IHHHH', 12 + 2 * len(colors), 0, 0, len(colors), 1) + struct.pack('<%dH' % len(colors), *colors)
    return out + struct.pack('<IHHHH', 12 + len(pix), 0, 0, w, h) + pix


class TexturePack:
    """The new car TMS: each entry a TIM and its key. TM1 entries are (image, CLUT) pairs."""
    def __init__(self, tm1, key_base, source):
        self.tm1 = tm1
        self.source = source
        self.key_base = key_base
        self.entries = []   # (key, tim bytes, mode, w, h)
        self.index = {}
        self.uses = {}
        self.missing = 0

    def tm1_entry(self, img, cx, cy):
        k = ('tm1', img, cx, cy)
        if k not in self.index:
            im = self.tm1.images[img]
            count = 16 if im['mode'] == 0 else 256
            colors = self.tm1.clut_at(cx, cy, count) or (im['clut'][4][:count] if im['clut'] else [0] * count)
            # a key per TM1 image and palette: the same picture gets the same key in every converted car (so two
            # of them in one match share it), and no TM2 file uses these (TM2's keys are below 0x00100000)
            key = self.key_base | zlib.crc32(repr((self.source, img, cx, cy)).encode()) & 0x00FFFFFF
            self.index[k] = len(self.entries)
            self.entries.append((key, tim(im['mode'], im['w'], im['h'], im['pix'], colors), im['mode'], im['w'], im['h']))
        self.uses[self.index[k]] = self.uses.get(self.index[k], 0) + 1
        return self.index[k]

    def tm2_entry(self, key, timbytes):
        k = ('tm2', key)
        if k not in self.index:
            flags = u32(timbytes, 4)
            self.index[k] = len(self.entries)
            self.entries.append((key, timbytes, flags & 3, 0, 0))
        return self.index[k]

    def retexture_tm1(self, p):
        """rewrite a TM1 primitive's texture words for the new pack; False if its image is not found"""
        vs, no, nn, T, C, W = prim_fields(p)
        if T == 0:
            return True
        t0 = 16 + 4 * C
        words = list(struct.unpack_from('<%dI' % T, p, t0))
        clut, tpage = words[0] >> 16, words[1] >> 16
        px, py, abr, depth = (tpage & 0xF) * 64, ((tpage >> 4) & 1) * 256, (tpage >> 5) & 3, (tpage >> 7) & 3
        per = {0: 4, 1: 2, 2: 1}.get(depth, 1)  # texels per VRAM unit
        uvs = [(w & 0xFF, (w >> 8) & 0xFF) for w in words]
        if W:
            win = u32(p, t0 + 4 * T)
            ox, oy = ((win >> 10) & 0x1F) * 8, ((win >> 15) & 0x1F) * 8
            mx, my = (win & 0x1F) * 8, ((win >> 5) & 0x1F) * 8
            u0, v0, u1, v1 = ox, oy, ox + (256 - mx if mx else 256) - 1, oy + (256 - my if my else 256) - 1
            u1, v1 = min(u1, 255), min(v1, 255)
        else:
            u0, u1 = min(u for u, v in uvs), max(u for u, v in uvs)
            v0, v1 = min(v for u, v in uvs), max(v for u, v in uvs)
        img = self.tm1.image_at(depth, px + u0 // per, py + v0, px + u1 // per, py + v1)
        if img is None and W:  # a window wider than its image: the image at the window's origin
            img = self.tm1.image_at(depth, px + u0 // per, py + v0, px + u0 // per, py + v0)
        if img is None:
            self.missing += 1
            return False
        im = self.tm1.images[img]
        n = self.tm1_entry(img, (clut & 0x3F) * 16, clut >> 6)
        du, dv = (im['x'] - px) * per, im['y'] - py
        for k in range(T):
            u, v = uvs[k]
            if not W:
                u, v = u - du, v - dv
            w = u | v << 8
            if k == 1:
                w |= (n | abr << 5 | depth << 7) << 16
            words[k] = w
        struct.pack_into('<%dI' % T, p, t0, *words)
        if W:  # the game sets the window's offset to the image's place; the window's own offset must be the image's
            if (u0, v0) != (du, dv):
                self.window_offsets = getattr(self, 'window_offsets', 0) + 1
        return True

    def tms(self, stamp):
        out = struct.pack('<4I', 0x50535854, 0x43, stamp, len(self.entries))
        out += b''.join(struct.pack('<I', e[0]) for e in self.entries)
        for e in self.entries:
            out += struct.pack('<I', len(e[1])) + e[1]
        return out


def tm2_tms_images(data):
    """a TM2 TMS's (key, TIM bytes) list"""
    n = u32(data, 12)
    keys = [u32(data, 0x10 + 4 * i) for i in range(n)]
    o, out = 0x10 + 4 * n, []
    for i in range(n):
        size = u32(data, o)
        out.append((keys[i], data[o + 4:o + 4 + size]))
        o += 4 + size
    return out


# ---- converting TM1 nodes ----

class Converter:
    def __init__(self, tm1dmd, tm1kind, pack, tm2_type, tm2_part_op, tm2_parts):
        self.r = tm1dmd
        self.kind = tm1kind
        self.pack = pack
        self.type16 = tm2_type * 16
        self.part_op = tm2_part_op    # the op of the TM2 car's +2 nodes (9 tire switch, 5 spinning parts, None)
        self.parts = tm2_parts        # the TM2 car's +2 transform nodes: [(t, secondary id)]
        self.memo = {}
        self.dropped = 0
        self.wheels = set()           # TM1's wheel nodes (its +2) the TM2 car has no place for: id()s, for wheels_only

    def convert(self, o):
        """a TM2 node for the TM1 node at o (None to leave it out)"""
        if o is None:
            return None
        if o in self.memo:
            return self.memo[o]
        d, op = self.r.d, self.r.d[o]
        kind = u16(d, o + 2)
        rel = kind - self.kind if self.kind <= kind < self.kind + 10 else None
        if rel in (3, 4):          # the shadow (TM2's is its own +3 object) and the headlights
            self.memo[o] = None
            return None
        ident = 0
        if rel == 2 and op == self.part_op:
            ident = self.type16 + 2
        wheel = rel == 2 and not ident
        if op == 0:
            n = Node(0, d[o:o + 0x2C])
            v, nm, prims = self.r.mesh_raw(o)
            kept = [p for p in prims if self.pack.retexture_tm1(p)]
            self.dropped += len(prims) - len(kept)
            n.mesh = Mesh(v, nm, kept)
            struct.pack_into('<I', n.hdr, 0x10, len(kept))
            struct.pack_into('<I', n.hdr, 0x14, 0x00010000)
            # TM1's flag word: bit 13 (no sphere test) and +0x1A bits 1..2 (dither, near pass) mean the same in TM2;
            # its other bits (31 in every TM1 mesh) are not TM2's
            struct.pack_into('<HH', n.hdr, 0x18, u16(d, o + 0x18) & 0x2000, u16(d, o + 0x1A) & 0x0006)
        elif op == 3:
            hdr = bytearray(0x20)
            hdr[0:0x10] = d[o:o + 0x10]
            hdr[0x04] = 0          # TM1 +4 u16 sub; TM2 +4 u8 hit tag, +5 trigger frame
            hdr[0x05] = 0
            hdr[0x0E:0x10] = b'\0\0'
            n = Node(3, hdr)
        elif op == 9:
            hdr = bytearray(0x10)
            hdr[0:0x08] = d[o:o + 0x08]
            n = Node(9, hdr)
        elif op in (1, 2, 4, 5):
            n = Node(op, d[o:o + TM1_SIZE[op]])
        else:
            self.memo[o] = None
            return None
        n.id = ident
        if wheel:  # (TM1's tire switch on a TM2 car with spinning parts, Hammerhead's: still wheels, kept whole)
            self.wheels.add(id(n))
        if op == 5 and ident and self.parts:  # a spinning part: the TM2 car's part number of the nearest place
            t = struct.unpack_from('<3i', d, o + 0x18)
            best = min(self.parts, key=lambda q: sum((a - b) ** 2 for a, b in zip(q[0], t)))
            struct.pack_into('<H', n.hdr, 0x24, best[1])
        elif op == 5:  # (not one: no part number. TM1's own value there made TM1 Minion's turret, and a piece in its
            # body, TM2 Minion's spinning parts 1 and 3: turned with his wheels, the turret pointed off to the side at
            # times, the user's TM1 playtest 4)
            struct.pack_into('<H', n.hdr, 0x24, 0)
        self.memo[o] = n
        kids = self.r.children(o)
        if op == 2:
            recs = [(u32(d, self.r.p(o + 0x14 + 4 * i)), u32(d, self.r.p(o + 0x14 + 4 * i) + 4)) for i in range(len(kids))]
            for rec, c in zip(recs, kids):
                cn = self.convert(c)
                n.recs.append(rec)
                n.kids.append(cn if cn is not None else group([]))
        else:
            n.kids = [k for k in (self.convert(c) for c in kids) if k is not None]
        return n


# ---- writing ----

def write_dmd(roots, stamp):
    order, pos = [], {}

    def visit(n):  # children before their parents, the root last, as the game's own files
        if id(n) in pos:
            return
        pos[id(n)] = None
        for k in n.kids:
            visit(k)
        if n.chain is not None:
            visit(n.chain)
        order.append(n)

    for r in roots:
        visit(r)
    off = 0x1C + 4 * len(roots)
    data = {}
    for n in order:  # the vertex and normal arrays first, then the nodes
        if n.op == 0:
            m = n.mesh
            data[id(n)] = off
            off += 8 * len(m.verts) + 8 * max(1, len(m.norms))
    for n in order:
        pos[id(n)] = off
        size = TM2_SIZE[n.op] + 4 * len(n.kids)
        if n.op == 2:
            size += 12 * len(n.kids)
        if n.op == 0:  # a mesh's primitives right after its node: the game expects them there (every retail file)
            size += sum(len(p) for p in n.mesh.prims)
        off += size
    out = bytearray(off)
    struct.pack_into('<7I', out, 0, 0x50535844, 0x43, stamp, BASE, 3, BASE + 0x18, len(roots))
    for i, r in enumerate(roots):
        struct.pack_into('<I', out, 0x1C + 4 * i, BASE + pos[id(r)])
    P = lambda n: BASE + pos[id(n)]  # noqa: E731
    for n in order:
        o = pos[id(n)]
        h = bytearray(n.hdr[:TM2_SIZE[n.op]])
        h[0] = n.op
        if h[1] == 0xB1:
            h[1] = 0xFF if n.op == 0 else 0x05
        out[o:o + len(h)] = h
        k = n.kids
        if n.op == 0:
            m, a = n.mesh, data[id(n)]
            vo, no = a, a + 8 * len(m.verts)
            po = o + TM2_SIZE[0]
            struct.pack_into('<4I', out, o + 4, BASE + vo, BASE + no, BASE + po, len(m.prims))
            for i, v in enumerate(m.verts):
                struct.pack_into('<3hh', out, vo + 8 * i, *v, 0)
            for i, v in enumerate(m.norms):
                struct.pack_into('<3hh', out, no + 8 * i, *v, 0)
            for p in m.prims:
                out[po:po + len(p)] = p
                po += len(p)
        elif n.op == 1:
            out[o + 0x14] = len(k)
            for i, c in enumerate(k):
                struct.pack_into('<I', out, o + 0x18 + 4 * i, P(c))
        elif n.op == 2:
            struct.pack_into('<i', out, o + 0x10, len(k))
            ro = o + 0x14 + 4 * len(k)
            for i, (c, rec) in enumerate(zip(k, n.recs)):
                struct.pack_into('<I', out, o + 0x14 + 4 * i, BASE + ro + 12 * i)
                struct.pack_into('<3I', out, ro + 12 * i, rec[0], rec[1], P(c))
        elif n.op == 3:
            out[o + 0x0B] = len(k)
            struct.pack_into('<I', out, o + 0x1C, P(n.chain) if n.chain is not None else 0)
            for i, c in enumerate(k):
                struct.pack_into('<I', out, o + 0x20 + 4 * i, P(c))
        elif n.op == 4:
            out[o + 0x12] = len(k)
            for i, c in enumerate(k):
                struct.pack_into('<I', out, o + 0x14 + 4 * i, P(c))
        elif n.op == 5:
            out[o + 0x26] = len(k)
            for i, c in enumerate(k):
                struct.pack_into('<I', out, o + 0x28 + 4 * i, P(c))
        elif n.op == 8:
            struct.pack_into('<I', out, o + 0x0C, P(n.chain) if n.chain is not None else 0)
        elif n.op == 9:
            out[o + 0x06] = len(k)
            if out[o + 0x07] >= max(1, len(k)):
                out[o + 0x07] = 0
            struct.pack_into('<I', out, o + 0x0C, 0)
            for i, c in enumerate(k):
                struct.pack_into('<I', out, o + 0x10 + 4 * i, P(c))
        elif n.op == 12:
            struct.pack_into('<H', out, o + 0x06, len(k))
            for i, c in enumerate(k):
                struct.pack_into('<I', out, o + 0x08 + 4 * i, P(c))
    return bytes(out)


# ---- the whole car ----

def meshes_under(n):
    out = []
    n.walk(lambda x: out.append(x) if x.op == 0 else None)
    return out


def bbox(nodes, t=(0, 0, 0), near=False):
    """the box of every vertex under the nodes, following offsets (rotations are left out: wheels, small); near: of
    each level of detail only the first record (the far ones can be a rough box, bigger than the car); near='closest':
    only the records starting at 0 (TM2 lists its levels far to near, TM1 near to far, and some TM1 cars, Hammerhead's,
    keep each level in its own node of one record)"""
    lo, hi = [1 << 30] * 3, [-(1 << 30)] * 3

    def go(n, t, seen):
        if id(n) in seen:
            return
        seen.add(id(n))
        if n.op == 0:
            for v in n.mesh.verts:
                for a in range(3):
                    lo[a], hi[a] = min(lo[a], v[a] + t[a]), max(hi[a], v[a] + t[a])
        if n.op in (4, 5):
            off = 4 if n.op == 4 else 0x18
            d = struct.unpack_from('<3i', n.hdr, off)
            t = tuple(a + b for a, b in zip(t, d))
        kids = n.kids
        if near == 'closest' and n.op == 2:
            kids = [k for k, r in zip(n.kids, n.recs) if r[1] == 0] if n.recs else n.kids[:1]
        elif near and n.op == 2:
            kids = n.kids[:1]
        for k in kids:
            go(k, t, seen)
    seen = set()
    for n in nodes:
        go(n, t, seen)
    return lo, hi


def scale(n, sc, seen):
    """stretch a converted model by sc (x, y, z): its vertices, offsets and bounding spheres"""
    if n is None or id(n) in seen:
        return
    seen.add(id(n))
    if n.op == 0:
        n.mesh.verts = [tuple(round(v[a] * sc[a]) for a in range(3)) for v in n.mesh.verts]
    elif n.op in (1, 4, 5):
        off = {1: 4, 4: 4, 5: 0x18}[n.op]
        t = struct.unpack_from('<3i', n.hdr, off)
        struct.pack_into('<3i', n.hdr, off, *(round(t[a] * sc[a]) for a in range(3)))
        if n.op == 1:
            struct.pack_into('<i', n.hdr, 0x10, round(s32(n.hdr, 0x10) * max(sc)))
    for k in n.kids:
        scale(k, sc, seen)


def clone(n, memo=None):
    """a copy of a node tree (its own headers, meshes and primitive records; shared nodes stay shared)"""
    memo = {} if memo is None else memo
    if n is None:
        return None
    if id(n) in memo:
        return memo[id(n)]
    c = Node(n.op, n.hdr)
    memo[id(n)] = c
    c.recs = list(n.recs)
    if n.mesh is not None:
        c.mesh = Mesh(list(n.mesh.verts), list(n.mesh.norms), [bytearray(p) for p in n.mesh.prims])
    c.kids = [clone(k, memo) for k in n.kids]
    c.chain = clone(n.chain, memo) if n.chain is not None else None
    return c


WHEELS = set()  # (TM1's own wheel nodes the TM2 car has no id for, id()s: Converter.wheels, while a car is built)


def is_wheels(node, t16):
    """a node of the car's wheels: its tire switch or spinning parts (+2), or a detail switch holding one"""
    def one(k):
        return k is not None and (k.id == t16 + 2 or id(k) in WHEELS)
    return one(node) or (node.op == 2 and any(one(k) for k in node.kids))


def wheels_only(content, t16):
    """the car's wheels, where they are, without the rest (None if none): the damaged look keeps them whole and
    turning, as TM2's cars' damaged looks do (the user's 2026-12-17: Darkside's damaged truck lost its back tires,
    and the wheels left did not turn: they were in the wreck pieces, still pictures, a shared axle's once)"""
    memo = {}

    def go(node):
        if id(node) in memo:
            return memo[id(node)]
        memo[id(node)] = None
        if is_wheels(node, t16):
            memo[id(node)] = node
            return node
        if node.op == 0 or not node.kids:
            return None
        kept = [go(k) for k in node.kids]
        if not any(k is not None for k in kept):
            return None
        m = Node(node.op, node.hdr)
        m.id = node.id if node.id != t16 + 5 else 0
        if node.op == 2:
            m.kids = [k if k is not None else group([]) for k in kept]
            m.recs = list(node.recs)
        else:
            m.kids = [k for k in kept if k is not None]
        memo[id(node)] = m
        return m
    found = [k for k in (go(c) for c in content) if k is not None]
    return group(found) if found else None


def turned(mat, v):
    """v turned by a part's matrix (4096 is 1; None: as it is)"""
    if mat is None:
        return tuple(v)
    return tuple(round(sum(mat[3 * r + k] * v[k] for k in range(3)) / 4096) for r in range(3))


def wreck_pieces(content, n=2, t16=None):
    """the wreck (+5) in n x n pieces, as TM2's in its chunks (each an offset child the game throws off at death): the
    nearest detail's polygons by where they are (front and back, left and right), each piece about its own middle (the
    user's 2026-12-14: Pit Viper flew off in one piece). Not its wheels (t16: the car's, wheels_only's)"""
    items = []  # (op 0 node, its place, its turn: a part's matrix, 4096 is 1, or None)

    def go(node, t, seen, mat=None):
        if (id(node), t, mat) in seen:  # (a part placed twice, a truck's two back axles: each place)
            return
        seen.add((id(node), t, mat))
        if t16 is not None and is_wheels(node, t16):
            return
        if node.op == 0:
            items.append((node, t, mat))
            return
        if node.op in (4, 5):
            d = struct.unpack_from('<3i', node.hdr, 4 if node.op == 4 else 0x18)
            if mat is not None:
                d = turned(mat, d)
            t = tuple(a + b for a, b in zip(t, d))
        if node.op == 5:  # (a part's own turn, TM1 Minion's turret's quarter turn: its pieces' polygons turned so)
            m = struct.unpack_from('<9h', node.hdr, 4)
            m = tuple(m[3 * c + r] for r in range(3) for c in range(3))  # (stored by columns: read by rows, the
            # turret pointed back, the user's TM1 playtest 5)
            if m != (4096, 0, 0, 0, 4096, 0, 0, 0, 4096):
                mat = m if mat is None else tuple(sum(mat[3 * r + k] * m[3 * k + c] for k in range(3)) // 4096
                                                  for r in range(3) for c in range(3))
        kids = node.kids
        if node.op == 2:
            kids = [k for k, r in zip(node.kids, node.recs) if r[1] == 0] if node.recs else node.kids[:1]
        elif node.op == 9:
            kids = node.kids[:1]
        for k in kids:
            go(k, t, seen, mat)
    seen = set()
    for c in content:
        go(c, (0, 0, 0), seen)
    polys = []  # (piece, node, prim, centroid)
    for node, t, mat in items:
        for p in node.mesh.prims:
            vs = prim_fields(p)[0]
            pts = [turned(mat, node.mesh.verts[i]) for i in vs if 0 <= i < len(node.mesh.verts)]
            if not pts:
                continue
            polys.append((node, t, p, [sum(v[a] for v in pts) / len(pts) + t[a] for a in range(3)]))
    if not polys:
        return None
    mid = [(min(q[3][a] for q in polys) + max(q[3][a] for q in polys)) / 2 for a in range(2)]
    pieces = []
    for px in range(n):
        for py in range(n):
            mine = [q for q in polys if (q[3][0] >= mid[0]) == (px == 1) and (q[3][1] >= mid[1]) == (py == 1)]
            if not mine:
                continue
            c = [round(sum(q[3][a] for q in mine) / len(mine)) for a in range(3)]
            meshes = []
            for node, t, mat in items:
                prims = [bytearray(q[2]) for q in mine if q[0] is node and q[1] == t]
                if not prims:
                    continue
                m = Node(0, node.hdr)
                sh = [t[a] - c[a] for a in range(3)]
                m.mesh = Mesh([tuple(a + b for a, b in zip(turned(mat, v), sh)) for v in node.mesh.verts],
                              [turned(mat, v) for v in node.mesh.norms], prims)
                struct.pack_into('<I', m.hdr, 0x10, len(prims))
                struct.pack_into('<3i', m.hdr, 0x1C, *[s32(m.hdr, 0x1C + 4 * a) + sh[a] for a in range(3)])
                meshes.append(m)
            pieces.append(offset([group(meshes)], tuple(c)))
    return pieces


def flames_up(root, t16):
    """the turbo flames pointing up (Darkside's, out of his stacks: the user's 2026-12-11): each flame mesh's back
    (-y) turned to up (+z)"""
    def turn(n):
        if n.op == 0:
            n.mesh.verts = [(x, z, -y) for x, y, z in n.mesh.verts]
            n.mesh.norms = [(x, z, -y) for x, y, z in n.mesh.norms]
    root.walk(lambda n: n.walk(turn) if n.op == 9 and n.id == t16 + 6 else None)


def flames_turn_out(root, t16, lean):
    """the turbo flames pointing up, leaned out to their own sides (a V, Pit Viper's along her exhaust pipes), about
    their own places: each flame place's contents its own copy (the two sides may share one mesh), its back (-y) turned
    up (+z) and then toward its side's x"""
    out, back = lean

    def turn(n, a):
        if n.op == 0:
            c, s = math.cos(a), math.sin(a)
            cb, sb = math.cos(math.radians(back)), math.sin(math.radians(back))

            def f(x, y, z):
                y, z = y * cb - z * sb, y * sb + z * cb  # (up leaned back)
                return round(x * c + z * s), round(y), round(-x * s + z * c)  # (and out)
            n.mesh.verts = [f(x, z, -y) for x, y, z in n.mesh.verts]
            n.mesh.norms = [f(x, z, -y) for x, y, z in n.mesh.norms]

    def places(n, seen):
        if n is None or id(n) in seen:
            return
        seen.add(id(n))
        if n.op == 4:
            x = struct.unpack_from('<i', n.hdr, 4)[0]
            a = math.radians(out) * (1 if x >= 0 else -1)
            n.kids = [clone(k) for k in n.kids]
            done = set()  # (a mesh under it more than once, turned once)
            for k in n.kids:
                k.walk(lambda m: (done.add(id(m)), turn(m, a)) if id(m) not in done else None)
            return
        for k in n.kids:
            places(k, seen)
    seen = set()
    root.walk(lambda n: places(n, seen) if n.op == 9 and n.id == t16 + 6 else None)


def red_tim(tim):
    """a TIM's CLUT colors as red (each color's brightness in red, a little in green), drawn solid (the flame's blending
    adds its colors to what is behind it, so red over a bright sky showed yellow); its faint colors see-through"""
    t = bytearray(tim)
    if not u32(t, 4) & 8:
        return bytes(t)
    for i in range((u32(t, 8) - 12) // 2):
        o = 20 + 2 * i
        c = u16(t, o)
        if c & 0x7FFF == 0:
            continue
        r, g, b = c & 31, (c >> 5) & 31, (c >> 10) & 31
        hi = max(r, g, b)
        struct.pack_into('<H', t, o, 0 if hi < 10 else hi | (min(g, hi // 3)) << 5 | (b // 6) << 10)
    return bytes(t)


def add_red_flames(root, t16, tm2_tms, pack, converted):
    """a red copy of the turbo flame (the +6 switch's step 1) as its third step, for the overdrive (OpenTM2's
    vplus/mod_specials.c shows it while the special runs). Its pictures: the TM2 car's, red."""
    sw = []
    root.walk(lambda n: sw.append(n) if n.op == 9 and n.id == t16 + 6 else None)
    if not sw or len(sw[0].kids) != 2:
        return None
    images = tm2_tms_images(tm2_tms)
    red = {}
    node = clone(sw[0].kids[1])

    def retex(n):
        converted.add(id(n))
        if n.op != 0:
            return
        for p in n.mesh.prims:
            if not p[0] & 0x7F:
                continue
            o = 16 + 4 * p[1] + 4
            w = u32(p, o)
            idx = (w >> 16) & 0x1F
            if idx not in red:
                key, timb = images[idx]
                red[idx] = pack.tm2_entry(key ^ 0x52000000, red_tim(timb))
            struct.pack_into('<I', p, o, (w & ~(0x1F << 16)) | red[idx] << 16)
    node.walk(retex)
    sw[0].kids.append(node)
    return node


def flames_to_back(root, t16, lo1, hi1, lo2, hi2, at=None, shift=None, by=None):
    """the TM2 car's turbo flames (the +6 switch) on a TM1 model of another size: as far in from its back bumper as
    they were from the TM2 car's (y: back is low), as far out for its width, at the same height (both on the ground);
    at = (x, y, z): at that place instead (each flame on its own side, x out from the middle; a fourth and fifth: the
    left's own x and y)"""
    sx = (hi1[0] - lo1[0]) / max(1, hi2[0] - lo2[0])
    dy = lo1[1] - lo2[1]

    def place(x, y, z):
        if at is None:
            x, y, z = round(x * sx), y + dy, z
        else:
            left = x < 0
            x, y, z = (at[3] if len(at) > 3 else -at[0]) if left else at[0], at[4] if left and len(at) > 4 else at[1], at[2]
        if shift:  # (a character's own: Pit Viper's down to her engine, Yellow Jacket's out of his bumper)
            x, y, z = x + (shift[0] if x >= 0 else -shift[0]), y + shift[1], z + shift[2]
        if by:  # (all of them by the same: a skin's)
            x, y, z = x + by[0], y + by[1], z + by[2]
        return x, y, z

    def move(n, seen):
        if n is None or id(n) in seen:
            return
        seen.add(id(n))
        if n.op == 4:  # a flame's place: its own contents stay as they are
            struct.pack_into('<3i', n.hdr, 4, *place(*struct.unpack_from('<3i', n.hdr, 4)))
            return
        if n.op == 1 and struct.unpack_from('<4i', n.hdr, 4) != (0, 0, 0, 0):  # (its sphere with it)
            struct.pack_into('<3i', n.hdr, 4, *place(*struct.unpack_from('<3i', n.hdr, 4)))
        for k in n.kids:
            move(k, seen)
    seen = set()
    root.walk(lambda n: move(n, seen) if n.op == 9 and n.id == t16 + 6 else None)


def borrow_flames(root, t16, flames_from, pack, converted):
    """another TM2 car's turbo flames (its +6 switch, with its pictures) in place of the base car's (Yellow Jacket's:
    Roadkill's point out of its sides, Spectre's straight back); its places as on that car, for flames_to_back"""
    dmd, tms = flames_from
    r3 = Tm2Reader(dmd)
    r3.resolve_chains()
    root3 = r3.roots[0]
    t3 = root3.id
    sw3 = []
    root3.walk(lambda n: sw3.append(n) if n.op == 9 and n.id == t3 + 6 else None)
    body3 = next(k for k in root3.kids if k.op == 9 and k.id == t3 + 1)
    if not sw3:
        return None
    images3 = tm2_tms_images(tms)

    def retex(n):
        if n.op != 0:
            return
        converted.add(id(n))
        for p in n.mesh.prims:
            if p[0] & 0x7F:
                o = 16 + 4 * p[1] + 4
                w = u32(p, o)
                key, timb = images3[(w >> 16) & 0x1F]
                struct.pack_into('<I', p, o, (w & ~(0x1F << 16)) | pack.tm2_entry(key, timb) << 16)
    sw3[0].walk(lambda n: (converted.add(id(n)), retex(n)))
    sw3[0].id = t16 + 6

    def swap(n):
        n.kids = [sw3[0] if k.op == 9 and k.id == t16 + 6 else k for k in n.kids]
    root.walk(swap)
    return bbox([body3.kids[0]], near=True)


def add_shot(r1, conv, root, t16, shot, size):
    """TM1's sprite for a special's shot (its node `shot` in the level file: one mesh of point sprites, one per
    picture of its animation) as a TM2 animation node, one frame a picture, sizes times `size`. It goes in as a
    third step of the car's turbo-flame switch (+6: the game sets steps 0 and 1 only), so it is loaded with the car
    and never drawn there, and the game finds it (portCarGroups.turbo of the car's key, child 2). None if the car or
    the level file has none."""
    sw = []
    root.walk(lambda n: sw.append(n) if n.op == 9 and n.id == t16 + 6 else None)
    anims = []
    if sw:
        sw[0].walk(lambda n: anims.append(n) if n.op == 3 else None)
    o = None
    for r in r1.roots:
        hit = r1.find(r, lambda x: u16(r1.d, x + 2) == shot and r1.d[x] == 0)
        if hit:
            o = hit[0]
            break
    if not sw or len(sw[0].kids) != 2 or not anims or o is None:
        return None
    m = conv.convert(o)
    if m is None or not m.mesh.prims:
        return None
    frames = []
    for p in m.mesh.prims:
        p = bytearray(p)
        if ((u32(p, 12) >> 16) & 7) not in (3, 4):  # a point sprite: +6 / +8 its half sizes
            struct.pack_into('<2h', p, 6, round(s16(p, 6) * size), round(s16(p, 8) * size))
        f = Node(0, m.hdr)
        f.mesh = Mesh(m.mesh.verts, m.mesh.norms, [p])
        struct.pack_into('<I', f.hdr, 0x10, 1)
        frames.append(f)
    anim = Node(3, anims[0].hdr)
    want = anim.hdr[11]  # (the flame's number of pictures: with fewer, nothing was drawn for the rest of its round)
    if want % len(frames) == 0:
        frames = [copy.deepcopy(frames[k % len(frames)]) for k in range(want)]
    else:
        anim.hdr[9], anim.hdr[11] = len(frames) - 1, len(frames)
    anim.kids = frames
    shot_node = group([anim], flags=4, sphere=(0, 0, 0, 300))  # (as the game's own shot models)
    sw[0].kids.append(shot_node)
    return shot_node


BEAM_LENS = (150, 300, 480, 700, 930, 1380, 1830, 2280, 2730, 3000)  # (as OpenTM2's vplus/mod_specials.c)


def add_beam(root, t16, beam, pack, converted):
    """a laser beam for a special's shot (Crimson Fury's: TM1's Crimson Blade), as add_shot's third step of the car's
    turbo-flame switch on: `beam` = its half width. Three glowing strips behind the shot along its flight line (+y), turned
    60 degrees from each other so that one faces every side, in short pieces (the PS1's polygon size limit). The picture
    is made here: a pale core in red light, added to what is behind it. One step for each of BEAM_LENS: the game draws
    the longest that does not start before the car it left. None without the switch."""
    sw, meshes = [], []
    root.walk(lambda n: sw.append(n) if n.op == 9 and n.id == t16 + 6 else None)
    if not sw or len(sw[0].kids) != 2:
        return None
    root.walk(lambda n: meshes.append(n) if n.op == 0 else None)
    half = beam
    # 16 x 8 texels, 4-bit: the same 16 across in every row, bright in the middle; bit 15: blended
    light = [0, 1, 3, 6, 10, 15, 21, 28, 28, 21, 15, 10, 6, 3, 1, 0]
    ramp = sorted(set(light))
    colors = [0] + [0x8000 | v | max(0, v - 18) << 5 | max(0, v - 18) << 10 for v in ramp[1:]]
    row = [ramp.index(v) for v in light]
    pix = bytes(row[i] | row[i + 1] << 4 for i in range(0, 16, 2)) * 8
    idx = pack.tm2_entry(0x4C415345, tim(0, 4, 8, pix, colors + [0] * (16 - len(colors))))

    def strips(y0, y1, z0):
        pieces = max(1, round((y1 - y0) / 75))
        verts, prims = [], []
        for k in range(3):
            a = math.pi * k / 3
            x, z = half * math.cos(a), half * math.sin(a)
            first = len(verts)
            for j in range(pieces + 1):
                y = round(y0 + (y1 - y0) * j / pieces)
                verts += [(round(-x), y, round(z0 - z)), (round(x), y, round(z0 + z))]
            for j in range(pieces):
                v = first + 2 * j
                prims.append(bytearray(struct.pack('<4B4hI5I', 4, 1, 9, 9, v, v + 1, v + 2, v + 3, 0x95840000, 0x2E808080,
                                                   0, 15 | (idx | 1 << 5) << 16, 7 << 8, 15 | 7 << 8)))
        mesh = Node(0, meshes[0].hdr)
        mesh.hdr[1:4] = bytes(3)
        mesh.mesh = Mesh(verts, [(0, 0, 4096)], prims)
        struct.pack_into('<I', mesh.hdr, 0x10, len(prims))
        struct.pack_into('<I3iI', mesh.hdr, 0x14, 0, 0, round((y0 + y1) / 2), round(z0), round((y1 - y0) / 2 + half))
        return mesh
    nodes = [group([strips(-n, 0, 0)], flags=4, sphere=(0, 0, 0, n + half)) for n in BEAM_LENS]
    for n in nodes:
        n.walk(lambda k: converted.add(id(k)) if k.mesh is None or k.mesh.verts and k.mesh.prims[0][12:16] == b'\0\0\x84\x95' else None)
    sw[0].kids += nodes
    return nodes[0]


def green_tim(tim):
    """a TIM's CLUT colors as green (BGR555: each color's brightness kept in green, a little in red and blue; 0, the
    see-through color, and the semi-transparency bit kept)"""
    t = bytearray(tim)
    if not u32(t, 4) & 8:
        return bytes(t)
    n = (u32(t, 8) - 12) // 2
    for i in range(n):
        o = 20 + 2 * i
        c = u16(t, o)
        if c & 0x7FFF == 0:
            continue
        r, g, b = c & 31, (c >> 5) & 31, (c >> 10) & 31
        hi = max(r, g, b)
        struct.pack_into('<H', t, o, (c & 0x8000) | (hi * 2 // 5) | hi << 5 | (hi // 4) << 10)
    return bytes(t)


def add_ice(root, t16, ice, pack, converted):
    """the freeze's ice block, green, one early frame of its forming (TM2's object 692 in an arena file, `ice` =
    (DMD, TMS, frame)), for a venom special's poisoned car (OpenTM2's vplus/mod_specials.c shows it on that car for
    the poison's time); a fourth step of the car's turbo-flame switch, after the shot (never drawn there). None if
    the switch has no shot step or the arena file has no ice."""
    dmd, tms, frame = ice
    sw = []
    root.walk(lambda n: sw.append(n) if n.op == 9 and n.id == t16 + 6 else None)
    if not sw or len(sw[0].kids) != 3:
        return None
    r = Tm2Reader.__new__(Tm2Reader)
    r.d, r.base, r.memo = dmd, u32(dmd, 0x0C), {}
    o = next((o for o in range(0x1C, len(dmd) - 8, 4) if dmd[o] == 9 and u16(dmd, o + 2) == 692 and dmd[o + 6] == 4), None)
    if o is None:
        return None
    ice_sw = r.node(o)
    forming = ice_sw.kids[1]
    anim = forming.kids[0]
    if anim.op != 3 or frame >= len(anim.kids):
        return None
    mesh = anim.kids[frame]
    # an arena file's polygons name their picture by its place in video memory (a car file's, by its number)
    images = []
    for key, timb in tm2_tms_images(tms):
        at = 8 + (u32(timb, 8) if u32(timb, 4) & 8 else 0)
        images.append((key, timb) + struct.unpack_from('<4H', timb, at + 4))
    green, prims = {}, []
    for p in mesh.mesh.prims:
        T, t0 = p[0] & 0x7F, 16 + 4 * p[1]
        if T not in (3, 4) or (u32(p, 12) >> 16) & 7 not in (3, 4):
            continue  # (its moving sparkle: one held frame of it is only a still star)
        words = [u32(p, t0 + 4 * k) for k in range(T)]
        page = words[1] >> 16
        depth = (page >> 7) & 3
        per, px, py = {0: 4, 1: 2}.get(depth, 1), (page & 15) * 64, ((page >> 4) & 1) * 256
        x, y = px + (words[0] & 255) // per, py + ((words[0] >> 8) & 255)
        hit = next((i for i, (_, _, ix, iy, w, h) in enumerate(images) if ix <= x < ix + w and iy <= y < iy + h), None)
        if hit is None:
            continue
        key, timb, ix, iy = images[hit][:4]
        if hit not in green:
            green[hit] = pack.tm2_entry(key ^ 0x47000000, green_tim(timb))
        for k in range(T):
            words[k] = ((words[k] & 255) - (ix - px) * per) | (((words[k] >> 8) & 255) - (iy - py)) << 8
        words[1] |= (green[hit] | page & 0x1E0) << 16
        struct.pack_into('<%dI' % T, p, t0, *words)
        prims.append(p)
    mesh.mesh.prims = prims
    struct.pack_into('<I', mesh.hdr, 0x10, len(prims))
    node = group([mesh], flags=forming.hdr[0x15], sphere=struct.unpack_from('<4i', forming.hdr, 4))
    node.walk(lambda n: converted.add(id(n)))
    sw[0].kids.append(node)
    return node


def texture_flat_green(root, body, u, v):
    """plain green polygons (no picture) take the body picture's green at (u, v), their corners' colors scaled so they look
    the same: the team's color then reaches them too (Hammerhead's bed)"""
    clen = u32(body, 8)
    e = u16(body, 20 + 2 * u8(body, 8 + clen + 12 + v * u16(body, 8 + clen + 8) * 2 + u))
    texel = (e >> 5 & 31) * 255 // 31  # (its green)

    def visit(n):
        if n.op != 0:
            return
        for i, p in enumerate(n.mesh.prims):
            T, C = p[0] & 0x7F, p[1]
            if T or C != 4 or p[0] >> 7 or p[19] != 0x38:
                continue
            corners = [p[16 + 4 * k:19 + 4 * k] for k in range(4)]
            if not any(c[1] > 2 * c[0] + 8 and c[1] > 2 * c[2] + 8 for c in corners):
                continue
            q = bytearray(p[:16])
            q[0], q[2], q[3] = 4, p[2] + 4, 12
            q[14] |= 0x40                 # (textured)
            q[15] = p[15] + 4             # (the normals: after the four texture words)
            for c in corners:
                q += bytes([min(255, c[1] * 128 // max(1, texel))] * 3) + b'\x3C'  # (gray: a tint would show in a team's color)
            uv = u | v << 8
            q += struct.pack('<4I', uv, uv | 0x80 << 16, uv, uv)  # (picture 0, 8-bit)
            n.mesh.prims[i] = q + p[32:]
    root.walk(visit)


def build_car(tm2_dmd, tm2_tms, tm1_dmd, tm1_tms, tm1_kind, tm2_type, key_base, log=print, fit=False, shot=None,
              shot_size=1.0, flames_from=None, flames_at=None, ice=None, flames_shift=None, flames_red_up=False,
              fit_middle=None, flames_move=None, beam=None, flat_green=None, keep_height=False, flames_v=None):
    """(car.dmd bytes, car.tms bytes, notes) for TM2 car type tm2_type (0..14) with TM1 car tm1_kind's look"""
    r2 = Tm2Reader(tm2_dmd)
    r2.resolve_chains()
    root = r2.roots[0]
    t16 = tm2_type * 16
    if root.id != t16:
        raise ValueError(f'TM2 car root id {root.id}, expected {t16}')
    r1 = Tm1Reader(tm1_dmd)
    o1 = r1.root(tm1_kind)
    if o1 is None:
        raise ValueError(f'TM1 car {tm1_kind} not in this level file')
    sw1 = r1.find(o1, lambda o: r1.d[o] == 9 and u16(r1.d, o + 2) == tm1_kind + 1)
    if not sw1:  # (Crimson Fury's damage switch has id 0: the first switch of 3 stages)
        sw1 = r1.find(o1, lambda o: r1.d[o] == 9 and r1.d[o + 6] == 3)
    if not sw1:
        raise ValueError(f'TM1 car {tm1_kind}: no damage switch')
    stages1 = r1.children(sw1[0])
    pack = TexturePack(Tm1Tms(tm1_tms), key_base, tm1_kind)
    tm2_images = tm2_tms_images(tm2_tms)

    sw2 = next(k for k in root.kids if k.op == 9 and k.id == t16 + 1)
    # the TM2 car's +2 nodes: a tire switch (op 9) or spinning parts (op 5)
    plus2 = []
    root.walk(lambda n: plus2.append(n) if n.id == t16 + 2 else None)
    part_op = plus2[0].op if plus2 else None
    parts = [(struct.unpack_from('<3i', n.hdr, 0x18), u16(n.hdr, 0x24)) for n in plus2 if n.op == 5]
    conv = Converter(r1, tm1_kind, pack, tm2_type, part_op, parts)

    # where the ground is: the lowest point of stage 0 in each game
    lo2, hi2 = bbox([sw2.kids[0]])
    sw2_stage0 = sw2.kids[0]
    tm1_stage0 = conv.convert(stages1[0])
    lo1, hi1 = bbox([tm1_stage0])
    notes = dict(tm1_size=[h - l for l, h in zip(lo1, hi1)], tm2_size=[h - l for l, h in zip(lo2, hi2)])
    dx = dy = 0
    if fit:  # a skin: the TM1 model stretched to the TM2 car's size (its hit box), axis by axis, and centered on it
        # (the closest level of detail of each: the far ones are drawn bigger than the car, Warthog TM1's 84 wide and
        # 87 high around a car 56 x 58, and fitting those made it narrow and squashed, sitting low on car select; the
        # height by the mean of the other two, so the TM1 car keeps its shape: the user's playtest 2026-12-11)
        lo1, hi1 = bbox([tm1_stage0], near='closest')
        lo2, hi2 = bbox([sw2_stage0], near='closest')
        sc = [(h2 - l2) / max(1, h1 - l1) for l1, h1, l2, h2 in zip(lo1, hi1, lo2, hi2)]
        if fit_middle is not None:  # (a TM2 car with more on one side, Mr. Grimm's skull box: the TM1 one as wide as
            sc[0] = sc[1]           # long, its middle at x fit_middle, where the TM2 car's own body is)
        sc[2] = (sc[0] + sc[1]) / 2
        seen = set()
        for st in stages1:
            scale(conv.convert(st), sc, seen)
        shadow_scale = sc
        lo1, hi1 = bbox([tm1_stage0], near='closest')
        dx = round(fit_middle - (lo1[0] + hi1[0]) / 2) if fit_middle is not None else round((lo2[0] + hi2[0] - lo1[0] - hi1[0]) / 2)
        dy = round((lo2[1] + hi2[1] - lo1[1] - hi1[1]) / 2)
        notes['scale'] = [round(v, 2) for v in sc]
    else:
        shadow_scale = (1, 1, 1)
        # car select: the TM1 car's middle (along its length) from the TM2 base car's, so the turntable spins it about
        # its own middle (Pit Viper's 19 forward: she spun about her back wheels, the user's 2026-12-14)
        c1, d1 = bbox([tm1_stage0], near='closest')
        c2, d2 = bbox([sw2_stage0], near='closest')
        notes['carsel_middle'] = round((c1[1] + d1[1] - c2[1] - d2[1]) / 2)
    dz = 0 if keep_height else lo2[2] - lo1[2]
    notes['dz'] = dz
    converted = set()
    if fit and flames_move:  # a skin's own flame places (Mr. Grimm TM1's: the middle of its back, not TM2's left side)
        flames_to_back(root, t16, (0, 0, 0), (1, 0, 0), (0, 0, 0), (1, 0, 0), by=flames_move)
    if not fit:  # a character (TM1's own size): the turbo flames at its back, spread to its width
        box2 = borrow_flames(root, t16, flames_from, pack, converted) if flames_from else None
        flames_to_back(root, t16, *bbox([tm1_stage0], near=True), *(box2 or bbox([sw2.kids[0]], near=True)), at=flames_at,
                       shift=flames_shift)
        if flames_v:  # (Pit Viper: up and out in a V along her pipes)
            flames_turn_out(root, t16, flames_v)
        if flames_red_up:  # (Darkside: up out of his stacks, and red for his overdrive)
            flames_up(root, t16)
            add_red_flames(root, t16, tm2_tms, pack, converted)

    new_stages = []
    for k in range(3):
        old = sw2.kids[k] if k < len(sw2.kids) else sw2.kids[0]
        src = conv.convert(stages1[min(k, len(stages1) - 1)])
        content = [offset([src], (dx, dy, dz)) if (dx, dy, dz) != (0, 0, 0) else src]
        ids = {}
        old.walk(lambda n: ids.setdefault(n.id, n) if n.id else None)
        # TM2's spinning parts kept (empty) when the TM1 car has none of its own
        if part_op == 5:
            mine = []
            src.walk(lambda n: mine.append(n) if n.id == t16 + 2 else None)
            if not mine:
                theirs = []
                old.walk(lambda n: theirs.append(n) if n.op == 5 and n.id == t16 + 2 else None)
                for p in theirs:
                    p.kids = [group([], flags=1)]
                if theirs:
                    content.append(group(theirs))
        # the +8 palette animation on the most detailed body mesh, as on TM2's
        if t16 + 8 in ids and ids[t16 + 8].op == 0:
            best = max(meshes_under(src), key=lambda m: len(m.mesh.prims), default=None)
            if best is not None:
                best.id = t16 + 8
                best.hdr[0x14:0x18] = ids[t16 + 8].hdr[0x14:0x18]
                tex = [p for p in best.mesh.prims if p[0] & 0x7F]
                if tex:  # its first primitive must be textured with the body's picture
                    body = max(pack.uses, key=pack.uses.get)
                    first = next((p for p in tex if (u32(p, 16 + 4 * p[1] + 4) >> 16) & 0x1F == body), tex[0])
                    best.mesh.prims.remove(first)
                    best.mesh.prims.insert(0, first)
        # groups the game finds by id: the wreck (+5: its offset children fly off as pieces at death; here the TM1
        # car in four, wreck_pieces) and a second root id (Minion's last stage)
        for ident, n in ids.items():
            if n.op == 1 and ident == t16 + 5:
                WHEELS.clear()
                WHEELS.update(conv.wheels)
                wheels = wheels_only(content, t16)
                pieces = wreck_pieces(content, t16=t16) or [offset([group(content)], (0, 0, 0))]
                content = ([wheels] if wheels is not None else []) + [group(pieces, ident=ident, sub=u16(n.hdr, 0x16))]
            elif n.op == 1 and ident == t16:
                content = [group(content, ident=ident, sub=u16(n.hdr, 0x16))]
        top = Node(1, old.hdr)
        top.kids = content
        new_stages.append(top)
    sw2.kids[:3] = new_stages

    # the shadow: the TM2 car's own, stretched to the TM1 model's size (the user's 2026-12-11: TM1's shadow picture,
    # a dark copy of the car's outline, looked like a reflection on TM2's ground)
    rot3 = next((k for k in sw2.kids if k.op == 5 and k.id == t16 + 3), None)
    shadow_groups = r1.find(stages1[0], lambda o: u16(r1.d, o + 2) == tm1_kind + 3) if TM1_SHADOW else []
    if rot3 is not None and not fit:
        lo_1, hi_1 = bbox([tm1_stage0], near=True)
        lo_2, hi_2 = bbox([sw2_stage0], near=True)
        k = [(hi_1[a] - lo_1[a]) / max(1, hi_2[a] - lo_2[a]) for a in (0, 1)]
        mid1 = [(hi_1[a] + lo_1[a]) / 2 for a in (0, 1)]
        mid2 = [(hi_2[a] + lo_2[a]) / 2 for a in (0, 1)]
        done = set()
        for om in meshes_under(rot3):
            if id(om.mesh) in done:
                continue
            done.add(id(om.mesh))
            om.mesh.verts = [(round((x - mid2[0]) * k[0] + mid1[0]), round((y - mid2[1]) * k[1] + mid1[1]), z)
                             for x, y, z in om.mesh.verts]
    if rot3 is not None and shadow_groups:
        m1 = r1.find(shadow_groups[0], lambda o: r1.d[o] == 0)
        old_meshes = meshes_under(rot3)
        if m1 and old_meshes:
            z = round(sum(v[2] for v in old_meshes[0].mesh.verts) / max(1, len(old_meshes[0].mesh.verts)))
            v, nm, prims = r1.mesh_raw(m1[0])
            prims = [p for p in prims if pack.retexture_tm1(p)]
            v = [(round(x * shadow_scale[0]) + dx, round(y * shadow_scale[1]) + dy, z) for x, y, _ in v]
            for om in old_meshes:
                om.mesh = Mesh(v, nm, prims if om is old_meshes[0] else [])
                struct.pack_into('<I', om.hdr, 0x10, len(om.mesh.prims))

    # the special's shot (a character's): TM1's sprite for it, hidden in the car's file for the game (OpenTM2's
    # vplus/mod_specials.c) to draw in place of the TM2 shot's model
    shot_node = add_shot(r1, conv, root, t16, shot, shot_size) if shot else None
    if beam:
        shot_node = add_beam(root, t16, beam, pack, converted)
    notes['shot'] = shot_node is not None if shot or beam else None
    # a venom special's poisoned look: the freeze's ice, green (after the shot: the fourth step)
    ice_node = add_ice(root, t16, ice, pack, converted) if ice and shot_node is not None else None
    if ice:
        notes['ice'] = ice_node is not None

    # everything kept from the TM2 car (turbo flames, weapon models, ...) keeps its pictures
    remap = {}
    if shot_node is not None:
        shot_node.walk(lambda n: converted.add(id(n)))
    for s in new_stages:
        s.walk(lambda n: converted.add(id(n)))
    if rot3 is not None and shadow_groups:  # (TM1's shadow, its pictures TM1's; the TM2 car's own keeps its picture, as
        rot3.walk(lambda n: converted.add(id(n)))  # below: a garbled shadow under Crimson Fury and Warthog TM1, the user's 2026-12-14)
    def fix(n):
        if n.op != 0 or id(n) in converted:
            return
        for p in n.mesh.prims:
            T, C = p[0] & 0x7F, p[1]
            if not T:
                continue
            o = 16 + 4 * C + 4
            w = u32(p, o)
            idx = (w >> 16) & 0x1F
            if idx not in remap:
                key, timb = tm2_images[idx]
                remap[idx] = pack.tm2_entry(key, timb)
            struct.pack_into('<I', p, o, (w & ~(0x1F << 16)) | remap[idx] << 16)
    root.walk(fix)

    # the body's picture first (team colours and the hit fade use the first picture)
    if pack.uses:
        body = max(pack.uses, key=pack.uses.get)
        if body != 0:
            order = [body] + [i for i in range(len(pack.entries)) if i != body]
            inv = {old: new for new, old in enumerate(order)}
            pack.entries = [pack.entries[i] for i in order]

            def reindex(n):
                if n.op != 0:
                    return
                for p in n.mesh.prims:
                    if p[0] & 0x7F:
                        o = 16 + 4 * p[1] + 4
                        w = u32(p, o)
                        struct.pack_into('<I', p, o, (w & ~(0x1F << 16)) | inv[(w >> 16) & 0x1F] << 16)
            root.walk(reindex)
        if flat_green:
            texture_flat_green(root, pack.entries[0][1], *flat_green)
    if len(pack.entries) > 32:
        raise ValueError(f'{len(pack.entries)} pictures: at most 32')
    notes.update(images=len(pack.entries), missing=pack.missing, dropped=conv.dropped,
                 windows=getattr(pack, 'window_offsets', 0))
    stamp = 0x544D3100 | tm2_type
    return write_dmd([root], stamp), pack.tms(stamp), notes
