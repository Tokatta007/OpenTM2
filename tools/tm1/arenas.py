"""Twisted Metal 1's six arenas as TM2 mod arenas, converted from the player's own discs.

    python tools/tm1/arenas.py <TM1 disc> <TM2 disc track 1 .bin> <mods/arenas folder> [level ...]

Levels: arena, warehouse, freeway, park, suburbs, rooftops (all six when none is named). Each becomes
mods/arenas/tm1-<level> with arena.dmd/.tms/.pts/.grp/.rmp, arena.ini, mod.ini, card.bmp and lineup.bmp.

Nothing from either disc goes into the repository: run this on your own discs; the mods it writes stay on your PC.

How a TM1 level becomes a TM2 arena:
- The model (UADMD/<level>1.DMD): its environment (id 1), sky (id 2) and backdrop (id 3) roots, node by node into
  TM2's layouts (TM1's node layouts: the TM1 decompilation's SCENE.H, github.com/OpenTrac/tm1_Re-Arc, MIT, read as
  documentation of the data). The coordinates are the same units in both games, so they are copied as they are.
  Distance LODs keep their nearest model, drawn at every distance.
- TM2's own objects every arena carries (weapons, effects, dashboard icons, the pickups' models) come from Holland
  (DMD/DEN.DMD, TMS/DEN.TMS) on the TM2 disc. TM1's pickups become TM2's (each with TM2's model).
- Walls: TM2 cars hit only box nodes (type 8). TM1's own boxes and volumes are converted, and every upright polygon
  taller than a car's step becomes a thin box around it.
- Ground: TM2's ground is the terrain files: a flat floor (GRP sections) and surfaces (RMP: ramps and decks). Every
  upward polygon above the floor becomes surfaces (merged into rectangles where they make one).
- Textures: the polygons' images are moved into the VRAM a TM2 arena may use (the rest is the cars'), shrunk by
  half (or a quarter) where they do not fit.
- Computer cars: route points on a grid over the floor, linked where no wall is between them.
"""
import math
import os
import bisect
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'mods'))
import tm1_disc  # noqa: E402
import tm2_dmd  # noqa: E402
import clone_arena  # noqa: E402

BASE = tm2_dmd.LEVEL_BASE
MAX_FILE = 737300

# level: (TM1 file stem, mod id, name, sky color)
LEVELS = {
    'arena': ('XARENA1', 'tm1-arena', 'TM1 Arena', (40, 40, 40)),
    'warehouse': ('WH1', 'tm1-warehouse', 'TM1 Warehouse', (24, 24, 40)),
    'freeway': ('XFWY1', 'tm1-freeway', 'TM1 Freeway', (40, 48, 80)),
    'park': ('PARK1', 'tm1-park', 'TM1 City Park', (40, 48, 80)),
    'suburbs': ('SUBURB1', 'tm1-suburbs', 'TM1 Suburbs', (40, 48, 80)),
    'rooftops': ('ROOF1', 'tm1-rooftops', 'TM1 Rooftops', (24, 24, 48)),
}

# TM1 pickup -> TM2 pickup (TM2: 401 fire, 403 homing, 404 power, 406 remote bomb, 411 napalm, 413 ricochet,
# 417 full health, 418 a third of health, 430 turbo)
PICKUPS = {401: 401, 402: 403, 403: 403, 404: 404, 405: 401, 406: 413, 410: 406, 411: 411, 412: 406, 413: 413,
           414: 413, 420: 418, 421: 418, 422: 418, 423: 418, 430: 430, 431: 430, 450: 417}
KEEP_IDS = {1, 2, 3}

STEP = 40        # a wheel climbs this much; taller upright polygons are walls
WALL_HALF = 48   # a wall box's half thickness
FLAT = 0.6       # |normal z| above this: ground


# ------------------------------------------------------------------ small helpers
def u32(b, o): return struct.unpack_from('<I', b, o)[0]


def s16x(b, o, n): return struct.unpack_from('<%dh' % n, b, o)


def poly_verts(m, p):
    """a polygon record's vertex count: 3 triangle, 4 quad, 0 sprite or beam"""
    k = (m.u32(p + 12) >> 16) & 7
    return 4 if k == 4 else 3 if k == 3 else 0


def safe_p(m, o):
    """a pointer that may lead outside the file (an unused normal array): None then"""
    try:
        return m.p(o)
    except ValueError:
        return None


def normals_used(m, p):
    light = (m.u32(p + 12) >> 19) & 7
    if light == 0:
        return []
    n = 1 if light == 1 else 3 if light == 3 else 4
    off = p + 16 + 4 * ((m.u32(p + 12) >> 24) & 0xF)
    return list(s16x(m.d, off, n))


class Out:
    """the DMD being written: 4-aligned blobs at 0x80019C40 + offset"""
    def __init__(self, nroot):
        self.b = bytearray(0x1C + 4 * nroot)
        self.nroot = nroot

    def add(self, data):
        a = len(self.b)
        self.b += data
        self.b += b'\0' * (-len(self.b) & 3)
        return BASE + a

    def put32(self, addr, v): struct.pack_into('<I', self.b, addr - BASE, v)

    def finish(self, roots, stamp):
        struct.pack_into('<4sIIIIII', self.b, 0, b'DXSP', 0x43, stamp, BASE, 3, BASE + 0x18, len(roots))
        for i, r in enumerate(roots):
            struct.pack_into('<I', self.b, 0x1C + 4 * i, r)
        return bytes(self.b)


# ------------------------------------------------------------------ copying TM2 subtrees (Holland's shared objects)
class Tm2Copier:
    def __init__(self, m, out):
        self.m, self.o = m, out
        self.nodes, self.blobs, self.later = {}, {}, []
        self.vmax, self.nmax = {}, {}
        seen = set()
        for r in m.roots:
            m.walk(r, self._scan, seen=seen)

    def _scan(self, o, d):
        m = self.m
        if m.op(o) != 0:
            return
        vp, np_ = m.p(o + 4), safe_p(m, o + 8)
        for p, ln in m.polys(o):
            n = poly_verts(m, p) or 1
            for k in range(n):
                self.vmax[vp] = max(self.vmax.get(vp, 0), m.s16(p + 4 + 2 * k))
            for k in normals_used(m, p):
                if np_ is not None:
                    self.nmax[np_] = max(self.nmax.get(np_, 0), k)

    def blob(self, off, size):
        if off is None:
            return 0
        key = (off, size)
        if key not in self.blobs:
            self.blobs[key] = self.o.add(self.m.d[off:off + size])
        return self.blobs[key]

    def copy(self, o):
        if o is None:
            return 0
        if o in self.nodes:
            return self.nodes[o]
        m = self.m
        op = m.op(o)
        kids = [self.copy(c) for c in m.children(o)]
        if op == 0:
            b = bytearray(m.d[o:o + 0x2C])
            vp, np_, pp = m.p(o + 4), safe_p(m, o + 8), m.p(o + 0x0C)
            size = sum(ln for _, ln in m.polys(o))
            struct.pack_into('<II', b, 4, self.blob(vp, 8 * (self.vmax.get(vp, 0) + 1)),
                             self.blob(np_, 8 * (self.nmax.get(np_, 0) + 1)) if np_ is not None else 0)
            if struct.unpack_from('<I', b, 8)[0] == 0:
                struct.pack_into('<I', b, 8, struct.unpack_from('<I', b, 4)[0])
            # (the primitives right after the node, as the game reads them)
            struct.pack_into('<I', b, 0x0C, BASE + len(self.o.b) + 0x2C)
            b += m.d[pp:pp + size]
        elif op == 2:
            n = m.s32(o + 0x10)
            b = bytearray(m.d[o:o + 0x14])
            for i in range(n):
                r = m.p(o + 0x14 + 4 * i)
                b += struct.pack('<III', self.o.add(struct.pack('<III', m.u32(r), m.u32(r + 4), kids[i])), 0, 0)[:4]
        else:
            head = {1: 0x18, 3: 0x20, 4: 0x14, 5: 0x28, 8: 0x50, 9: 0x10, 11: 0x10, 12: 0x08}[op]
            b = bytearray(m.d[o:o + head])
            if op == 11:
                struct.pack_into('<II', b, 8, kids[0], kids[1])
                for i in range(m.u8(o + 6)):
                    r = m.p(o + 0x10 + 4 * i)
                    b += struct.pack('<I', self.o.add(m.d[r:r + 68]))
            else:
                for k in kids:
                    b += struct.pack('<I', k)
        a = self.o.add(bytes(b))
        self.nodes[o] = a
        for field, op_has in ((0x1C, 3), (0x0C, 8), (0x0C, 9)):
            if op == op_has and m.u32(o + field):
                self.later.append((a + field, m.p(o + field)))
        return a

    def fix(self):
        for addr, src in self.later:
            self.o.put32(addr, self.nodes.get(src, 0))


# ------------------------------------------------------------------ VRAM
class Vram:
    """a 1024 x 512 picture of 16-bit VRAM words, filled from a TMS's TIMs"""
    def __init__(self):
        self.w = [0] * (1024 * 512)

    def load_tms(self, data, keys):
        n = u32(data, 12)
        o = 16 + (4 * n if keys else 0)
        tims = []
        for i in range(n):
            size = u32(data, o)
            tim = data[o + 4:o + 4 + size]
            fl = u32(tim, 4)
            p, clut = 8, None
            if fl & 8:
                ln, cx, cy, cw, ch = struct.unpack_from('<I4H', tim, p)
                self.blit(cx, cy, cw, ch, tim[p + 12:p + ln])
                clut = (cx, cy, cw, ch)
                p += ln
            ln, x, y, w, h = struct.unpack_from('<I4H', tim, p)
            self.blit(x, y, w, h, tim[p + 12:p + ln])
            tims.append({'key': u32(data, 16 + 4 * i) if keys else None, 'raw': tim, 'mode': fl & 7,
                         'clut': clut, 'rect': (x, y, w, h)})
            o += 4 + size
        return tims

    def blit(self, x, y, w, h, px):
        for j in range(h):
            row = struct.unpack_from('<%dH' % w, px, 2 * w * j)
            self.w[(y + j) * 1024 + x:(y + j) * 1024 + x + w] = row

    def rect(self, x, y, w, h):
        return b''.join(struct.pack('<%dH' % w, *self.w[(y + j) * 1024 + x:(y + j) * 1024 + x + w]) for j in range(h))


def tim_bytes(mode, x, y, w, h, px):
    return struct.pack('<IIIHHHH', 0x10, mode, 12 + len(px), x, y, w, h) + px


class Space:
    """free VRAM (1024 x 512, in 16-bit units) for the arena's images and palettes"""
    def __init__(self):
        self.used = bytearray(1024 * 512)
        self.mark(0, 0, 1024, 512)
        self.mark(640, 0, 384, 256, 0)   # an arena's: x 640..1023 of rows 0..255
        self.mark(0, 256, 448, 256, 0)   # and x 0..447 of rows 256..511 (the rest is the cars')

    def mark(self, x, y, w, h, v=1):
        for j in range(y, y + h):
            self.used[j * 1024 + x:j * 1024 + x + w] = bytes([v]) * w

    def free(self, x, y, w, h):
        z = bytes(w)
        return all(self.used[j * 1024 + x:j * 1024 + x + w] == z for j in range(y, y + h))

    def find(self, w, h, xstep=1, page=True):
        """the first free place (rows first), inside one 64-wide texture page column and one 256 row half"""
        for y in range(0, 512 - h + 1, 1 if h < 8 else 4):
            if page and (y % 256) + h > 256:
                continue
            x = 0
            while x + w <= 1024:
                if page and (x % 64) + w > 64:
                    x = (x // 64 + 1) * 64
                    continue
                if self.used[y * 1024 + x] == 0 and self.free(x, y, w, h):
                    self.mark(x, y, w, h)
                    return x, y
                x += xstep
        return None


# ------------------------------------------------------------------ the TM1 level
def mat_t(r):  # rows of a 3x3 (4096 = 1) -> its transpose
    return (r[0], r[3], r[6], r[1], r[4], r[7], r[2], r[5], r[8])


def mul(r, v):  # (r . v) / 4096
    return tuple((r[3 * k] * v[0] + r[3 * k + 1] * v[1] + r[3 * k + 2] * v[2]) / 4096.0 for k in range(3))


class Level:
    def __init__(self, m):
        self.m = m
        self.roots = {m.kind(r): r for r in m.roots if m.kind(r) in KEEP_IDS}

    def nearest(self, o):
        """an LOD node's nearest record's child"""
        m = self.m
        recs = [m.p(o + 0x14 + 4 * i) for i in range(m.s32(o + 0x10))]
        r = min(recs, key=lambda r: m.u32(r + 4))
        return m.p(r + 8)

    def world_polys(self, root):
        """(the mesh's skip, [world vertices]) of every polygon reached (instances included), nearest LODs, the
        current frame of animations and selects; pickups and their models left out"""
        m, out = self.m, []

        def go(o, f, depth):
            if o is None or depth > 64:
                return
            op = m.op(o)
            if m.kind(o) in PICKUPS:
                return
            if op == 0:
                vp = m.p(o + 4)
                for p, ln in m.polys(o):
                    n = poly_verts(m, p)
                    if not n:
                        continue
                    vs = [f(s16x(m.d, vp + 8 * m.s16(p + 4 + 2 * k), 3)) for k in range(n)]
                    if n == 4:
                        vs = [vs[0], vs[1], vs[3], vs[2]]
                    out.append((m.u16(o + 0x16), vs))
                return
            if op == 4:
                t = struct.unpack_from('<3i', m.d, o + 4)
                g = (lambda v, f=f, t=t: f((v[0] + t[0], v[1] + t[1], v[2] + t[2])))
                for c in m.children(o):
                    go(c, g, depth + 1)
            elif op == 5:
                r = mat_t(s16x(m.d, o + 4, 9))
                t = struct.unpack_from('<3i', m.d, o + 0x18)
                g = (lambda v, f=f, r=r, t=t: f(tuple(a + b for a, b in zip(mul(r, v), t))))
                for c in m.children(o):
                    go(c, g, depth + 1)
            elif op == 2:
                go(self.nearest(o), f, depth + 1)
            elif op == 3:
                go(m.p(o + 0x10 + 4 * min(m.u8(o + 0x0C), m.u8(o + 0x0B) - 1)), f, depth + 1)
            elif op == 9:
                go(m.p(o + 8 + 4 * min(m.u8(o + 7), m.u8(o + 6) - 1)), f, depth + 1)
            elif op in (1, 11):
                for c in m.children(o):
                    go(c, f, depth + 1)

        go(root, lambda v: (float(v[0]), float(v[1]), float(v[2])), 0)
        return out


def plane(vs):
    """unit normal and offset of a polygon (Newell), None if degenerate"""
    nx = ny = nz = 0.0
    for i in range(len(vs)):
        a, b = vs[i], vs[(i + 1) % len(vs)]
        nx += (a[1] - b[1]) * (a[2] + b[2])
        ny += (a[2] - b[2]) * (a[0] + b[0])
        nz += (a[0] - b[0]) * (a[1] + b[1])
    ln = math.sqrt(nx * nx + ny * ny + nz * nz)
    if ln < 1e-6:
        return None
    n = (nx / ln, ny / ln, nz / ln)
    return n, sum(n[k] * vs[0][k] for k in range(3))


def box_rows(rows):
    """an 80-byte TM2 hit box from up to 6 (unit row, lim) pairs: inside when (row . p) >> 12 + lim > 0"""
    b = bytearray(0x50)
    struct.pack_into('<BBHBbBB', b, 0, 8, 0xFF, 0, len(rows), -1, 0, 0)
    for s in range(2):
        part = rows[3 * s:3 * s + 3]
        m = [0] * 9
        lims = [0, 0, 0]
        for k, (r, lim) in enumerate(part):
            m[3 * k:3 * k + 3] = [max(-32767, min(32767, int(round(c * 4096)))) for c in r]
            lims[k] = int(lim)
        struct.pack_into('<9hH3i', b, 0x10 + 0x20 * s, *m, 0, *lims)
    return bytes(b)


def merge_stacked(segs):
    """wall pieces on one plane that touch and line up (the same span along the wall and touching heights, or the
    same heights and touching spans) joined, until none do: a tall facade of stacked polygons becomes one box"""
    planes = {}
    for s in segs:
        planes.setdefault((round(s[4] * 256), round(s[5] * 256), round(s[6] / 16)), []).append(list(s))
    out = []
    for group in planes.values():
        changed = True
        while changed:
            changed = False
            group.sort(key=lambda s: (s[0], s[2]))
            i = 0
            while i < len(group):
                a = group[i]
                j = i + 1
                while j < len(group):
                    b = group[j]
                    same_t = abs(a[0] - b[0]) < 16 and abs(a[1] - b[1]) < 16
                    same_z = abs(a[2] - b[2]) < 16 and abs(a[3] - b[3]) < 16
                    touch_z = b[2] <= a[3] + 8 and a[2] <= b[3] + 8
                    touch_t = b[0] <= a[1] + 8 and a[0] <= b[1] + 8
                    if (same_t and touch_z) or (same_z and touch_t):
                        a[0], a[1] = min(a[0], b[0]), max(a[1], b[1])
                        a[2], a[3] = min(a[2], b[2]), max(a[3], b[3])
                        del group[j]
                        changed = True
                    else:
                        j += 1
                i += 1
        out += group
    return out


def wall_boxes(polys, floor):
    """thin boxes around the upright polygons taller than a step, merged along a wall where they line up"""
    walls = {}
    for skip, vs in polys:
        pl = plane(vs)
        if pl is None:
            continue
        n, _ = pl
        if abs(n[2]) > 0.35:
            continue
        zs = [v[2] for v in vs]
        if max(zs) - max(min(zs), floor) < STEP:
            continue
        h = math.hypot(n[0], n[1])
        nx, ny = n[0] / h, n[1] / h
        if nx < -1e-6 or (abs(nx) < 1e-6 and ny < 0):
            nx, ny = -nx, -ny
        c = sum(nx * v[0] + ny * v[1] for v in vs) / len(vs)
        ts = [-ny * v[0] + nx * v[1] for v in vs]
        key = (round(nx * 256), round(ny * 256), round(c / 16))
        walls.setdefault(key, []).append([min(ts), max(ts), min(zs), max(zs), nx, ny, c])
    out = []
    for key, segs in walls.items():
        segs.sort()
        cur = None
        for s in segs:
            if cur and s[0] <= cur[1] + 8 and abs(s[2] - cur[2]) < 16 and abs(s[3] - cur[3]) < 16:
                cur[1] = max(cur[1], s[1])
                cur[2], cur[3] = min(cur[2], s[2]), max(cur[3], s[3])
                continue
            if cur:
                out.append(cur)
            cur = list(s)
        if cur:
            out.append(cur)
    out = merge_stacked(out)
    boxes = []
    for t0, t1, z0, z1, nx, ny, c in out:
        n, t, z = (nx, ny, 0.0), (-ny, nx, 0.0), (0.0, 0.0, 1.0)
        rows = [(n, -(c - WALL_HALF)), (t, -(t0 - 8)), (z, -(z0 - 64)),
                ((-nx, -ny, 0.0), c + WALL_HALF), ((ny, -nx, 0.0), t1 + 8), ((0.0, 0.0, -1.0), z1 - 8)]
        corners = [(c + a * WALL_HALF) for a in (-1, 1)]
        pts = [(cn * nx - tt * ny, cn * ny + tt * nx, zz) for cn in corners for tt in (t0, t1) for zz in (z0, z1)]
        boxes.append((box_rows(rows), pts))
    return boxes


# ------------------------------------------------------------------ ground: surfaces
def surfaces(polys, floor):
    """RMP surfaces (dicts) for the upward polygons above the floor: coplanar touching ones merged into one rectangle
    where they fill it, else each polygon as triangles"""
    ups = []
    for skip, vs in polys:
        pl = plane(vs)
        if pl is None or abs(pl[0][2]) < FLAT:
            continue
        if max(v[2] for v in vs) <= floor + 6:
            continue
        ups.append((pl, vs))
    # groups of coplanar polygons sharing a vertex
    parent = list(range(len(ups)))

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i
    byvert = {}
    for i, ((n, d), vs) in enumerate(ups):
        key = (round(n[0] * 64), round(n[1] * 64), round(n[2] * 64), round(d / 4))
        for v in vs:
            byvert.setdefault((key, round(v[0]), round(v[1]), round(v[2])), []).append(i)
    for lst in byvert.values():
        for j in lst[1:]:
            parent[root(j)] = root(lst[0])
    groups = {}
    for i in range(len(ups)):
        groups.setdefault(root(i), []).append(i)
    out = []
    for members in groups.values():
        (n, d), _ = ups[members[0]]
        vs_all = [v for i in members for v in ups[i][1]]
        area = sum(poly_area_xy(ups[i][1]) for i in members)
        rect = best_rect(vs_all)
        if rect and area >= 0.9 * rect[2] * rect[3]:
            out.append(rect_surface(rect, n, d, area))
        else:
            for i in members:
                vs = ups[i][1]
                for k in range(1, len(vs) - 1):
                    out += tri_surfaces(vs[0], vs[k], vs[k + 1], n, d)
    return out


def poly_area_xy(vs):
    return abs(sum(vs[i][0] * vs[(i + 1) % len(vs)][1] - vs[(i + 1) % len(vs)][0] * vs[i][1]
                   for i in range(len(vs)))) / 2


def z_at(n, d, x, y):
    return (d - n[0] * x - n[1] * y) / n[2]


def best_rect(vs):
    """the smallest rectangle (origin x, y, w, l, angle) around the points, its sides along one of their edges"""
    best = None
    pts = [(v[0], v[1]) for v in vs]
    for i in range(len(pts)):
        for j in range(i + 1, min(len(pts), i + 6)):
            dx, dy = pts[j][0] - pts[i][0], pts[j][1] - pts[i][1]
            if math.hypot(dx, dy) < 1:
                continue
            a = math.atan2(dy, dx)
            ca, sa = math.cos(a), math.sin(a)
            us = [x * ca + y * sa for x, y in pts]
            ws = [-x * sa + y * ca for x, y in pts]
            r = (min(us), min(ws), max(us) - min(us), max(ws) - min(ws), a)
            if best is None or r[2] * r[3] < best[2] * best[3]:
                best = r
    return best


def rect_surface(rect, n, d, area):
    u0, w0, w, l, a = rect
    ca, sa = math.cos(a), math.sin(a)
    org = (u0 * ca - w0 * sa, u0 * sa + w0 * ca)
    ex, ey = (ca, sa), (-sa, ca)
    corners = [org, (org[0] + w * ex[0], org[1] + w * ex[1]), (org[0] + l * ey[0], org[1] + l * ey[1]),
               (org[0] + w * ex[0] + l * ey[0], org[1] + w * ex[1] + l * ey[1])]
    return {'type': 0, 'x': org[0], 'y': org[1], 'w': w, 'l': l, 'ang': a,
            'h': [z_at(n, d, x, y) for x, y in corners], 'area': area}


def tri_surfaces(a, b, c, n, d):
    """a triangle as two right triangles. TM2's triangle surface is the part (0,0), (w,0), (w,l) of its rectangle:
    the right angle at (w,0), one leg back along -x, the other along +y"""
    out = []
    pts = [a, b, c]
    k = max(range(3), key=lambda i: math.dist(pts[i][:2], pts[(i + 1) % 3][:2]))  # the longest side p-q
    p, q, r = pts[k], pts[(k + 1) % 3], pts[(k + 2) % 3]
    ln = math.dist(p[:2], q[:2])
    if ln < 1:
        return out
    ux, uy = (q[0] - p[0]) / ln, (q[1] - p[1]) / ln
    t = (r[0] - p[0]) * ux + (r[1] - p[1]) * uy
    f = (p[0] + ux * t, p[1] + uy * t)  # the foot of the altitude from r: the right angle of both halves
    for c_ in (p, q):
        legs = [c_[:2], r[:2]]
        if min(math.dist(f, legs[0]), math.dist(f, legs[1])) < 1:
            continue
        for o, other in ((legs[0], legs[1]), (legs[1], legs[0])):
            w, l = math.dist(f, o), math.dist(f, other)
            ex = ((f[0] - o[0]) / w, (f[1] - o[1]) / w)
            ey = ((other[0] - f[0]) / l, (other[1] - f[1]) / l)
            if ex[0] * ey[1] - ex[1] * ey[0] > 0:  # y is x turned left: TM2's frame
                ang = math.atan2(ex[1], ex[0])
                cs = [o, f, (o[0] + l * ey[0], o[1] + l * ey[1]), other]
                out.append({'type': 1, 'x': o[0], 'y': o[1], 'w': w, 'l': l, 'ang': ang,
                            'h': [z_at(n, d, x, y) for x, y in cs], 'area': w * l / 2})
                break
    return out


def rmp_bytes(surfs):
    b = bytearray(6300)
    for i, s in enumerate(surfs[:225]):
        # TM2: local v0 = (dx*cs - dy*sn) / 4096, v1 = (dy*cs + dx*sn) / 4096: a rotation by -angle; our frame's x
        # axis is at +ang, so sn = sin(-ang)
        sn, cs = int(round(math.sin(-s['ang']) * 4096)), int(round(math.cos(-s['ang']) * 4096))
        h = [max(-32768, min(32767, int(round(z)))) for z in s['h']]
        struct.pack_into('<BBhhhhh4hii', b, 28 * i, s['type'], 1, -1, int(round(s['w'])), int(round(s['l'])),
                         sn, cs, *h, int(round(s['x'])), int(round(s['y'])))
    return bytes(b)


# ------------------------------------------------------------------ the converter
class Converter:
    def __init__(self, tm1, tm2, stem):
        self.m1 = tm1_disc.Dmd(tm1.find('UADMD/' + stem + '.DMD'))
        self.tms1 = tm1.find('UADMD/' + stem + '.TMS')
        self.den = tm2_dmd.Tm2Dmd(tm2.find('DMD\\DEN.DMD'))
        self.dentms = tm2.find('TMS\\DEN.TMS')
        self.lv = Level(self.m1)

    # ---- textures
    def textures(self):
        """place the images the kept models use; returns (TMS bytes, the TM1 polygon texture remap)"""
        m1, den = self.m1, self.den
        v1, v2 = Vram(), Vram()
        tims1 = v1.load_tms(self.tms1, False)
        tims2 = v2.load_tms(self.dentms, True)
        space = Space()
        self.untextured = []
        # Holland's images that the kept objects use stay where they are (and keep their keys)
        used2 = set()
        pick = []
        den.walk(den.roots[0], lambda o, d: 401 <= den.kind(o) <= 430 and pick.append(o))
        env2 = set()
        seen = set()
        for r in den.roots[2:] + pick:
            den.walk(r, lambda o, d: self._texrefs(den, o, tims2, used2), seen=seen)
        den.walk(den.roots[0], lambda o, d: self._texrefs(den, o, tims2, env2))
        den.walk(den.roots[1], lambda o, d: self._texrefs(den, o, tims2, env2))
        keep2 = [i for i in range(len(tims2)) if i in used2 or i not in env2]
        out_tims = []
        for i in keep2:
            t = tims2[i]
            x, y, w, h = t['rect']
            space.mark(x, y, w, h)
            if t['clut']:
                space.mark(*t['clut'])
            out_tims.append((t['key'], t['raw']))
        for r in ((960, 256, 64, 32), (960, 288, 64, 128), (960, 416, 32, 96)):
            space.mark(*r)
        # TM1's: the images each polygon touches, joined into clusters (a polygon may span images)
        polys = []
        seen = set()
        for r in self.lv.roots.values():
            m1.walk(r, lambda o, d: m1.op(o) == 0 and polys.extend(m1.polys(o)), seen=seen)
        parent = {}

        def root(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]
                i = parent[i]
            return i
        tex = []
        for p, ln in polys:
            T, C = m1.u8(p) & 0x7F, m1.u8(p + 1)
            if T == 0:
                continue
            ws = [m1.u32(p + 16 + 4 * (C + k)) for k in range(T)]
            tp = ws[1] >> 16
            depth = (tp >> 7) & 3
            if depth > 2:
                continue
            div = (4, 2, 1)[depth]
            px, py = (tp & 15) * 64, ((tp >> 4) & 1) * 256
            pix = [(px * div + (w & 0xFF), py + ((w >> 8) & 0xFF)) for w in ws]
            hit = []
            for (x, y) in pix:  # the image holding the texel, inside this page (one texel past an edge: the
                for slack in (0, 1):  # polygon's far edge)
                    for i, t in enumerate(tims1):
                        ix, iy, iw, ih = t['rect']
                        if ix // 64 != px // 64 or iy // 256 != py // 256:
                            continue
                        if ix * div <= x < (ix + iw) * div + slack and iy <= y < iy + ih + slack:
                            hit.append(i)
                            break
                    else:
                        continue
                    break
            if not hit:
                self.untextured.append((p, T, C, ws))
                continue
            for i in hit:
                parent.setdefault(i, i)
            for i in hit[1:]:
                parent[root(i)] = root(hit[0])
            tex.append((p, T, C, ws, depth, div, pix, hit[0], (px, py)))
        clusters = {}
        for p, T, C, ws, depth, div, pix, i, page in tex:  # (an image wider than a page: a cluster per page)
            c = clusters.setdefault((root(i), page, depth), {'depth': depth, 'box': None, 'polys': []})
            for x, y in pix:
                b = c['box']
                c['box'] = [x, y, x, y] if b is None else [min(b[0], x), min(b[1], y), max(b[2], x), max(b[3], y)]
            c['polys'].append((p, T, C, ws, pix))
        # crop to the texels used, in VRAM units; biggest first
        cl = list(clusters.values())
        for c in cl:
            div = (4, 2, 1)[c['depth']]
            x0, y0, x1, y1 = c['box']
            c['vx'] = x0 // div
            c['vy'] = y0
            c['vw'] = (x1 // div) - c['vx'] + 1
            c['vh'] = y1 - y0 + 1
            c['scale'] = 1
        cl.sort(key=lambda c: -c['vw'] * c['vh'])
        shrunk = {}
        while True:
            trial = Space()
            trial.used[:] = space.used
            ok = True
            for c in cl:
                w, h = -(-c['vw'] // c['scale']), -(-c['vh'] // c['scale'])
                spot = trial.find(w, h)
                if spot is None:
                    ok = False
                    break
                c['nx'], c['ny'] = spot
            if ok:
                space = trial
                break
            # shrink the biggest cluster at the least shrink (half, then a quarter)
            for c in sorted(cl, key=lambda c: (c['scale'], -c['vw'] * c['vh'])):
                if c['scale'] < 4:
                    c['scale'] *= 2
                    shrunk[c['scale']] = shrunk.get(c['scale'], 0) + 1
                    break
            else:
                raise SystemExit('the textures do not fit in the arena VRAM')
        if shrunk:
            print('  textures shrunk: ' + ', '.join(f'{n} to 1/{k}' for k, n in sorted(shrunk.items())))
        # palettes: each 16 or 256 entries a polygon names, moved too
        cluts = {}
        for c in cl:
            for p, T, C, ws, pix in c['polys']:
                cw = ws[0] >> 16
                if (cw, c['depth']) not in cluts:
                    n = 16 if c['depth'] == 0 else 256
                    spot = space.find(n, 1, xstep=16, page=False)
                    if spot is None:
                        raise SystemExit('no VRAM room for the palettes')
                    cx, cy = (cw & 63) * 16, cw >> 6
                    cluts[(cw, c['depth'])] = (spot, v1.rect(cx, cy, n, 1))
        for (cw, depth), ((x, y), px) in cluts.items():
            out_tims.append((None, tim_bytes(2, x, y, len(px) // 2, 1, px)))
        # the moved images (pixels resampled where shrunk), and the polygons' new texture words
        remap = {}
        for c in cl:
            div = (4, 2, 1)[c['depth']]
            s = c['scale']
            w, h = -(-c['vw'] // s), -(-c['vh'] // s)
            if s == 1:
                px = v1.rect(c['vx'], c['vy'], w, h)
            else:
                px = shrink(v1, c['vx'], c['vy'], c['vw'], c['vh'], c['depth'], s)
            out_tims.append((None, tim_bytes(2, c['nx'], c['ny'], w, h, px)))
            pagex, pagey = c['nx'] // 64 * 64, c['ny'] // 256 * 256
            for p, T, C, ws, pix in c['polys']:
                (cx, cy), _ = cluts[(ws[0] >> 16, c['depth'])]
                new = []
                for k, (x, y) in enumerate(pix):
                    u = (c['nx'] * div + (x - c['vx'] * div) // s) - pagex * div
                    v = (c['ny'] + (y - c['vy']) // s) - pagey
                    hi = ws[k] >> 16
                    if k == 0:
                        hi = (cx // 16) | (cy << 6)
                    elif k == 1:
                        hi = (ws[1] >> 16 & 0xFFE0) | (pagex // 64) | ((pagey // 256) << 4)
                    new.append((max(0, min(255, u)) | max(0, min(255, v)) << 8) | hi << 16)
                remap[p] = new
        keys = []
        body = b''
        nk = 0
        for key, raw in out_tims:
            if key is None:
                key = 0x7E1A0000 + nk
                nk += 1
            keys.append(key)
            body += struct.pack('<I', len(raw)) + raw
        tms = struct.pack('<4sIII', b'TXSP', 0x43, u32(self.dentms, 8), len(keys)) + \
            struct.pack('<%dI' % len(keys), *keys) + body
        return tms, remap

    def _texrefs(self, m, o, tims, out):
        if m.op(o) != 0:
            return
        for p, ln in m.polys(o):
            T, C = m.u8(p) & 0x7F, m.u8(p + 1)
            if T == 0:
                continue
            ws = [m.u32(p + 16 + 4 * (C + k)) for k in range(T)]
            tp = ws[1] >> 16
            depth = (tp >> 7) & 3
            if depth > 2:
                continue
            div = (4, 2, 1)[depth]
            px, py = (tp & 15) * 64, ((tp >> 4) & 1) * 256
            cw = ws[0] >> 16
            cx, cy = (cw & 63) * 16, cw >> 6
            for w in ws:
                x, y = px + (w & 0xFF) // div, py + ((w >> 8) & 0xFF)
                for i, t in enumerate(tims):
                    ix, iy, iw, ih = t['rect']
                    if ix <= x < ix + iw and iy <= y < iy + ih:
                        out.add(i)
                    if t['clut'] and depth < 2:
                        qx, qy, qw, qh = t['clut']
                        if qx <= cx < qx + qw and qy <= cy < qy + qh:
                            out.add(i)

    # ---- the model
    def model(self, remap, add_boxes):
        """the DMD: TM1's roots converted, the wall boxes (add_boxes(out) -> their group addresses) under the
        environment root, then Holland's shared roots"""
        m1 = self.m1
        roots1 = [self.lv.roots[k] for k in (1, 2, 3) if k in self.lv.roots]
        out = Out(len(roots1) + 3)
        boxes = add_boxes(out)
        den = self.den
        cp = Tm2Copier(den, out)
        # the pickups' models (each kind's first)
        models = {}

        def find(o, d):
            k = den.kind(o)
            if 401 <= k <= 430 and k not in models:
                models[k] = den.p(o + (0x18 if den.op(o) == 1 else 0x14))
        den.walk(den.roots[0], find)
        conv = {}
        npick = [0]
        polys_done = {}
        verts_done = {}
        vmax, nmax = {}, {}
        seen = set()
        for r in roots1:
            m1.walk(r, lambda o, d: self._scan(o, vmax, nmax), seen=seen)

        # vertex and normal arrays: TM1 meshes index one shared pool from different starts, so the ranges in use
        # are merged and each merged range copied once
        spans = sorted([(vp, vp + 8 * (mx + 1)) for vp, mx in vmax.items()] +
                       [(np_, np_ + 8 * (mx + 1)) for np_, mx in nmax.items()])
        merged = []
        for a0, a1 in spans:
            if merged and a0 <= merged[-1][1]:
                merged[-1][1] = max(merged[-1][1], a1)
            else:
                merged.append([a0, a1])
        starts = [r[0] for r in merged]

        def blob(key, data):
            off = key[1]
            i = bisect.bisect_right(starts, off) - 1
            r0, r1 = merged[i] if i >= 0 else (None, None)
            if r0 is None or not r0 <= off < r1:  # (an array no polygon reads)
                if off not in verts_done:
                    verts_done[off] = out.add(data)
                return verts_done[off]
            if r0 not in verts_done:
                verts_done[r0] = out.add(m1.d[r0:r1])
            return verts_done[r0] + (off - r0)

        def node(o):
            if o is None:
                return 0
            if o in conv:
                return conv[o]
            op, kind = m1.op(o), m1.kind(o)
            if kind in PICKUPS and npick[0] < 50 and PICKUPS[kind] in models:
                npick[0] += 1
                child = cp.copy(models[PICKUPS[kind]])
                t = struct.unpack_from('<3i', m1.d, o + 4) if op == 4 else (0, 0, 0)
                a = out.add(struct.pack('<BBH3iHBB', 4, 0, PICKUPS[kind], *t, 0, 1, 0) + struct.pack('<I', child))
                conv[o] = a
                return a
            kid = kind if kind in KEEP_IDS else 0
            if op == 0:
                vp, np_, pp = m1.p(o + 4), safe_p(m1, o + 8), m1.p(o + 0x0C)
                v = blob(('v', vp), m1.d[vp:vp + 8 * (vmax.get(vp, 0) + 1)])
                n = blob(('n', np_), m1.d[np_:np_ + 8 * (nmax.get(np_, 0) + 1)]) if np_ is not None else v
                # (the game reads a mesh's primitives right after its 44-byte node, as in every retail file)
                data = bytearray()
                for p, ln in m1.polys(o):
                    rec = bytearray(m1.d[p:p + ln])
                    if p in remap:
                        C = m1.u8(p + 1)
                        for k, w in enumerate(remap[p]):
                            struct.pack_into('<I', rec, 16 + 4 * (C + k), w)
                    data += rec
                mesh_a = BASE + len(out.b)
                mesh = struct.pack('<BBHIIIII', 0, 0xFF, 0, v, n, mesh_a + 0x2C, m1.s32(o + 0x10), 0x00010000) + \
                    struct.pack('<I3ii', m1.u32(o + 0x18), *struct.unpack_from('<3i', m1.d, o + 0x1C),
                                m1.s32(o + 0x28))
                assert len(mesh) == 0x2C and out.add(mesh + bytes(data)) == mesh_a
                if m1.u16(o + 0x16) == 1:  # no hit box of its own
                    a = mesh_a
                else:  # TM1's own box: a group of the mesh and that box
                    mat = s16x(m1.d, o + 0x2C, 9)
                    lo, hi = s16x(m1.d, o + 0x4C, 3), s16x(m1.d, o + 0x54, 3)
                    box = tm1_box(mat, lo, hi)
                    ba = out.add(box)
                    a = out.add(struct.pack('<BBH3iiBBH', 1, 0, kid, *struct.unpack_from('<3i', m1.d, o + 0x1C),
                                            m1.s32(o + 0x28) + 64, 2, 0, 0) + struct.pack('<II', mesh_a, ba))
                conv[o] = a
                return a
            if op == 7:  # TM1 box: code + HdBox
                a = out.add(tm1_box(s16x(m1.d, o + 8, 9), s16x(m1.d, o + 0x28, 3), s16x(m1.d, o + 0x30, 3)))
                conv[o] = a
                return a
            if op == 8:  # TM1 volume: the same test as TM2's box
                b = bytearray(0x50)
                struct.pack_into('<BBHBbBB', b, 0, 8, 0xFF, 0, m1.u8(o + 4), m1.s8(o + 5) if m1.s8(o + 5) != -2 else -1,
                                 0, 0)
                struct.pack_into('<9hH3i', b, 0x10, *s16x(m1.d, o + 8, 9), 0, *s16x(m1.d, o + 0x48, 3))
                struct.pack_into('<9hH3i', b, 0x30, *s16x(m1.d, o + 0x28, 9), 0, *s16x(m1.d, o + 0x50, 3))
                a = out.add(bytes(b))
                conv[o] = a
                return a
            conv[o] = 0  # (a cycle guard)
            if op == 1:
                kids = [node(c) for c in m1.children(o)]
                kids = [k for k in kids if k]
                b = struct.pack('<BBH3iiBBH', 1, 0, kid, *struct.unpack_from('<3i', m1.d, o + 4), m1.s32(o + 0x10) + 64,
                                len(kids), m1.u8(o + 0x15), m1.u16(o + 0x16))
                if kind == 1:
                    b = b[:0x14] + struct.pack('<BBH', len(kids) + len(boxes), m1.u8(o + 0x15) | 4, 0)
                    kids = kids + boxes
                a = out.add(b + b''.join(struct.pack('<I', k) for k in kids))
            elif op == 2:
                child = node(self.lv.nearest(o))
                rec = out.add(struct.pack('<III', 0xFFFFFFFF, 0, child))
                a = out.add(struct.pack('<BBH3iiI', 2, 0, kid, *struct.unpack_from('<3i', m1.d, o + 4), 1, rec))
            elif op == 3:
                kids = [node(c) for c in m1.children(o)]
                b = struct.pack('<BBHBBHBBBBBBHHBB', 3, 0, kid, m1.u16(o + 4) & 0xFF, 0, m1.u16(o + 6), m1.u8(o + 8),
                                m1.u8(o + 9), m1.u8(o + 0x0A), len(kids), min(m1.u8(o + 0x0C), max(0, len(kids) - 1)),
                                m1.u8(o + 0x0D), m1.u16(o + 0x0E), 0, 0, 0)
                b += struct.pack('<HHHHI', m1.u16(o + 6), m1.u16(o + 6), m1.u16(o + 6), m1.u16(o + 6), 0)
                a = out.add(b + b''.join(struct.pack('<I', k) for k in kids))
            elif op == 4:
                kids = [k for k in (node(c) for c in m1.children(o)) if k]
                a = out.add(struct.pack('<BBH3iHBB', 4, 0, kid, *struct.unpack_from('<3i', m1.d, o + 4), m1.u16(o + 0x10),
                                        len(kids), m1.u8(o + 0x13)) + b''.join(struct.pack('<I', k) for k in kids))
            elif op == 5:
                kids = [k for k in (node(c) for c in m1.children(o)) if k]
                a = out.add(struct.pack('<BBH9hH3ihBB', 5, 0, kid, *s16x(m1.d, o + 4, 9), 0,
                                        *struct.unpack_from('<3i', m1.d, o + 0x18), m1.s16(o + 0x24), len(kids),
                                        m1.u8(o + 0x27)) + b''.join(struct.pack('<I', k) for k in kids))
            elif op == 9:
                kids = [node(c) for c in m1.children(o)]
                kids = [k if k else out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0, 0, 2, 0)) for k in kids]
                a = out.add(struct.pack('<BBHHBBBBHI', 9, 0, kid, m1.u16(o + 4), len(kids),
                                        min(m1.u8(o + 7), max(0, len(kids) - 1)), 0, 0, 0, 0) +
                            b''.join(struct.pack('<I', k) for k in kids))
            elif op == 11:
                outside, inside = node(m1.p(o + 0x0C)), node(m1.p(o + 0x10))
                regions = []
                for i in range(m1.u8(o + 0x0A)):
                    hb = m1.p(o + 0x14 + 4 * i)
                    box = tm1_box(s16x(m1.d, hb, 9), s16x(m1.d, hb + 0x20, 3), s16x(m1.d, hb + 0x28, 3))
                    # region: u8 planes, pad, +4 rows 1..3, +0x18 offsets, +0x24 rows 4..6, +0x38 offsets
                    reg = bytearray(68)
                    reg[0] = 6
                    reg[4:4 + 18] = box[0x10:0x22]
                    reg[0x18:0x24] = box[0x24:0x30]
                    reg[0x24:0x24 + 18] = box[0x30:0x42]
                    reg[0x38:0x44] = box[0x44:0x50]
                    regions.append(out.add(bytes(reg)))
                a = out.add(struct.pack('<BBHBBBBII', 11, 0, kid, m1.s32(o + 4) & 0xFF, m1.u16(o + 8) & 0xFF,
                                        len(regions), 0, outside, inside) +
                            b''.join(struct.pack('<I', r) for r in regions))
            else:
                a = 0
            conv[o] = a
            return a

        roots = [node(r) for r in roots1]
        roots += [cp.copy(den.roots[i]) for i in (2, 3, 4)]
        cp.fix()
        print(f'  pickups: {npick[0]}')
        return out.finish(roots, u32(self.dentms, 8))

    def _scan(self, o, vmax, nmax):
        m = self.m1
        if m.op(o) != 0:
            return
        vp, np_ = m.p(o + 4), safe_p(m, o + 8)
        for p, ln in m.polys(o):
            for k in range(poly_verts(m, p) or 1):
                vmax[vp] = max(vmax.get(vp, 0), m.s16(p + 4 + 2 * k))
            if np_ is not None:
                for k in normals_used(m, p):
                    nmax[np_] = max(nmax.get(np_, 0), k)


def tm1_box(mat, lo, hi):
    """TM1's box (inside: lo + M p > 0 and hi - (lo + M p) > 0) as TM2's 6 rows"""
    b = bytearray(0x50)
    struct.pack_into('<BBHBbBB', b, 0, 8, 0xFF, 0, 6, -1, 0, 0)
    neg = [max(-32767, -c) for c in mat]
    struct.pack_into('<9hH3i', b, 0x10, *mat, 0, *lo)
    struct.pack_into('<9hH3i', b, 0x30, *neg, 0, *(hi[k] - lo[k] for k in range(3)))
    return bytes(b)


def shrink(v, x, y, w, h, depth, s=2):
    """1/s size copy of a VRAM rectangle (nearest texel), in the same pixel depth"""
    w2, h2 = -(-w // s), -(-h // s)
    rows = []
    for j in range(h2):
        src = v.w[(y + s * j) * 1024 + x:(y + s * j) * 1024 + x + w]
        if depth == 2:
            row = src[0::s]
        else:  # pixels packed 4 (4-bit) or 2 (8-bit) to a word: take every other pixel
            per, bits = (4, 4) if depth == 0 else (2, 8)
            pix = [(wd >> (bits * k)) & ((1 << bits) - 1) for wd in src for k in range(per)]
            pix = pix[0::s]
            pix += [0] * (-len(pix) % per)
            row = [sum(pix[i + k] << (bits * k) for k in range(per)) for i in range(0, len(pix), per)]
        row = (row + [0] * w2)[:w2]
        rows.append(struct.pack('<%dH' % w2, *row))
    return b''.join(rows)


# ------------------------------------------------------------------ boxes into the model: a grid of groups
def box_groups(out_boxes):
    """group nodes (bytes, in world frame) of the wall boxes, by 1024 x 1024 cells: [(group bytes, box blobs)]"""
    cells = {}
    for data, pts in out_boxes:
        cx = sum(p[0] for p in pts) / len(pts)
        cy = sum(p[1] for p in pts) / len(pts)
        cells.setdefault((int(cx // 1024), int(cy // 1024)), []).append((data, pts))
    return list(cells.values())


# ------------------------------------------------------------------ routes
def routes(polys, boxes, floor, bbox):
    """route points on a grid over the floor, away from walls; links to the neighbors with no wall between"""
    x0, y0, x1, y1 = bbox
    feet = []
    for data, pts in boxes:
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        zs = [p[2] for p in pts]
        if max(zs) < floor + STEP:
            continue
        feet.append((min(xs), min(ys), max(xs), max(ys), pts))
    ground = [vs for skip, vs in polys if (plane(vs) or ((0, 0, 0), 0))[0][2] ** 2 > FLAT ** 2
              and max(v[2] for v in vs) <= floor + 6]

    def on_ground(x, y):
        for vs in ground:
            if point_in(x, y, vs):
                return True
        return False

    def blocked(x, y, r=80):
        for fx0, fy0, fx1, fy1, pts in feet:
            if fx0 - r <= x <= fx1 + r and fy0 - r <= y <= fy1 + r and near_box(x, y, pts, r):
                return True
        return False
    area = (x1 - x0) * (y1 - y0)
    step = max(256, int(math.sqrt(area / 110)))
    pts = {}
    while True:
        pts = {}
        for i in range(int((x1 - x0) // step) + 1):
            for j in range(int((y1 - y0) // step) + 1):
                x, y = x0 + step / 2 + i * step, y0 + step / 2 + j * step
                if on_ground(x, y) and not blocked(x, y):
                    pts[(i, j)] = (int(x), int(y))
        if len(pts) <= 140:
            break
        step = int(step * 1.1)
    ids = {k: n for n, k in enumerate(sorted(pts))}
    nodes = []
    for k in sorted(pts):
        x, y = pts[k]
        nxt = []
        for di, dj in ((1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (-1, -1), (1, -1), (-1, 1)):
            q = (k[0] + di, k[1] + dj)
            if q in pts and len(nxt) < 4 and clear(pts[k], pts[q], blocked):
                nxt.append(ids[q])
        nodes.append((x, y, nxt))
    return nodes


def clear(a, b, blocked):
    n = int(math.dist(a, b) // 48) + 1
    return not any(blocked(a[0] + (b[0] - a[0]) * t / n, a[1] + (b[1] - a[1]) * t / n, 40) for t in range(n + 1))


def point_in(x, y, vs):
    inside = False
    for i in range(len(vs)):
        a, b = vs[i], vs[(i + 1) % len(vs)]
        if (a[1] > y) != (b[1] > y) and x < a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]):
            inside = not inside
    return inside


def near_box(x, y, pts, r):
    """within r of a wall box's footprint (the box is a rotated rectangle: its 8 corners' xy)"""
    xy = [(p[0], p[1]) for p in pts]
    hull = sorted(set((round(a), round(b)) for a, b in xy))
    cx, cy = sum(p[0] for p in hull) / len(hull), sum(p[1] for p in hull) / len(hull)
    hull.sort(key=lambda p: math.atan2(p[1] - cy, p[0] - cx))
    if point_in(x, y, hull):
        return True
    for i in range(len(hull)):
        a, b = hull[i], hull[(i + 1) % len(hull)]
        dx, dy = b[0] - a[0], b[1] - a[1]
        ln = dx * dx + dy * dy
        t = 0 if ln == 0 else max(0, min(1, ((x - a[0]) * dx + (y - a[1]) * dy) / ln))
        if math.hypot(x - a[0] - t * dx, y - a[1] - t * dy) < r:
            return True
    return False


def pts_bytes(nodes, floor):
    b = bytearray()
    for x, y, nxt in nodes:
        ids = (nxt + [0, 0, 0, 0])[:4]
        lanes = [2 if k < len(nxt) else 0 for k in range(4)]
        b += struct.pack('<iih4h4bBB', x, y, int(floor), *ids, *lanes, len(nxt), 0)
    return bytes(b)


def grp_bytes(bbox, floor):
    """one section: everything, at the floor's height (the computer cars chase their targets directly)"""
    b = bytearray(6036)
    struct.pack_into('<iii', b, 0x0C, -32000, -32000, int(floor))
    struct.pack_into('<i', b, 0x1B0, 64000)
    struct.pack_into('<i', b, 0x23C, 64000)
    struct.pack_into('<h', b, 0x30E, 4096)
    for i in range(35 * 35):
        b[0x354 + i] = 0xFF
    b[0x354] = 0xFF
    b[0x81D] = 0
    for i in range(35):
        b[0x11AF + i] = 87
    b[0x11F5] = 1  # hasFloor
    return b


def finish_grp(b, nsurf):
    b[0x174A] = 0
    b[0x176D] = max(0, nsurf - 1) if nsurf else 0
    if not nsurf:
        b[0x174A], b[0x176D] = 1, 0
    b[0x1790] = 1
    return bytes(b)


def starts(nodes, n=15):
    """spread out: each next start the point farthest from those taken"""
    if not nodes:
        return [0]
    got = [0]
    while len(got) < min(n, len(nodes)):
        best = max(range(len(nodes)), key=lambda i: min(math.dist(nodes[i][:2], nodes[g][:2]) for g in got))
        got.append(best)
    return got


# ------------------------------------------------------------------ one level
def convert(tm1, tm2, level, mods):
    stem, mid, name, sky = LEVELS[level]
    print(f'{name} ({stem}):')
    cv = Converter(tm1, tm2, stem)
    polys = []
    for k in (1, 3):  # (3: TM1's backdrop, drawn behind everything: the ground)
        if k in cv.lv.roots:
            polys += cv.lv.world_polys(cv.lv.roots[k])
    # the floor: the height of most upward area
    heights = {}
    for skip, vs in polys:
        pl = plane(vs)
        if pl and abs(pl[0][2]) > 0.98:
            z = round(sum(v[2] for v in vs) / len(vs) / 8) * 8
            heights[z] = heights.get(z, 0) + poly_area_xy(vs)
    floor = max(heights, key=heights.get) if heights else 0
    xs = [v[0] for _, vs in polys for v in vs]
    ys = [v[1] for _, vs in polys for v in vs]
    bbox = (min(xs), min(ys), max(xs), max(ys))
    boxes = wall_boxes([p for p in polys if p[0] == 1], floor)
    surfs = sorted(surfaces(polys, floor), key=lambda s: -s['area'])
    if len(surfs) > 225:
        print(f'  surfaces: {len(surfs)}, the 225 biggest kept')
        surfs = surfs[:225]
    print(f'  floor {floor}, {len(polys)} polygons, {len(boxes)} wall boxes, {len(surfs)} surfaces')
    tms, remap = cv.textures()
    groups = box_groups(boxes)

    def add_boxes(out):
        """each cell's boxes and a group around them (its sphere holds them all)"""
        addrs = []
        for cell in groups:
            ba = [out.add(d) for d, pts in cell]
            ps = [p for d, pts in cell for p in pts]
            c = [sum(p[k] for p in ps) / len(ps) for k in range(3)]
            r = max(math.dist(c, p) for p in ps) + 64
            addrs.append(out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, *(int(v) for v in c), int(r), len(ba), 2, 0) +
                                 b''.join(struct.pack('<I', a) for a in ba)))
        return addrs
    dmd = cv.model(remap, add_boxes)
    nodes = routes(polys, boxes, floor, bbox)
    st = starts(nodes)
    print(f'  {len(dmd)} bytes model, {len(tms)} bytes textures, {len(nodes)} route points')
    if len(dmd) > MAX_FILE or len(tms) > MAX_FILE:
        print(f'  too big for a mod arena ({MAX_FILE} bytes at most)')
    d = os.path.join(mods, mid)
    os.makedirs(d, exist_ok=True)
    grp = finish_grp(grp_bytes(bbox, floor), len(surfs))
    for fn, data in (('arena.dmd', dmd), ('arena.tms', tms), ('arena.pts', pts_bytes(nodes, floor)),
                     ('arena.grp', grp), ('arena.rmp', rmp_bytes(surfs))):
        with open(os.path.join(d, fn), 'wb') as f:
            f.write(data)
    with open(os.path.join(d, 'arena.ini'), 'w', newline='\n') as f:
        f.write('[arena]\n')
        f.write(f'name = {name}\n')
        f.write(f'sky = {sky[0]}, {sky[1]}, {sky[2]}\n')
        f.write(f'points = {max(1, len(nodes))}\n')
        f.write(f'starts = {", ".join(map(str, st))}\n')
        f.write('sections = 1\n')
        f.write(f'surfaces = {len(surfs)}\n')
    if not os.path.exists(os.path.join(d, 'card.bmp')):
        clone_arena.write_bmp(os.path.join(d, 'card.bmp'), 344, 260, sky)
    if not os.path.exists(os.path.join(d, 'lineup.bmp')):
        clone_arena.write_bmp(os.path.join(d, 'lineup.bmp'), 320, 240, sky)
    ini = os.path.join(d, 'mod.ini')
    if not os.path.exists(ini):
        with open(ini, 'w', newline='\n') as f:
            f.write(f'[mod]\nid = {mid}\nname = {name}\nkind = arena\nuid = {os.urandom(16).hex()}\ngame_version = 1\n')
    print(f'  {d}: done')


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    tm1 = tm1_disc.Disc(sys.argv[1])
    tm2 = clone_arena.Disc(sys.argv[2])
    levels = sys.argv[4:] or list(LEVELS)
    for lv in levels:
        if lv not in LEVELS:
            raise SystemExit(f'{lv}: not a TM1 level ({", ".join(LEVELS)})')
        convert(tm1, tm2, lv, sys.argv[3])


if __name__ == '__main__':
    main()
