"""Twisted Metal 1's six arenas as TM2 mod arenas, converted from the player's own discs.

    python tools/tm1/arenas.py <TM1 disc> <TM2 disc track 1 .bin> <mods/arenas folder> [level ...]

Levels: arena, warehouse, freeway, park, suburbs, rooftops (all six when none is named). Each becomes
mods/arenas/tm1-<level> with arena.dmd/.tms/.pts/.grp/.rmp, arena.ini, mod.ini, card.bmp and lineup.bmp (the
pictures: in-game shots of the converted arenas, in tools/tm1/pictures, copied as they are).

Nothing from either disc goes into the repository: run this on your own discs; the mods it writes stay on your PC.

How a TM1 level becomes a TM2 arena:
- The model (UADMD/<level>1.DMD): its environment (id 1), sky (id 2) and backdrop (id 3) roots, node by node into
  TM2's layouts (TM1's node layouts: the TM1 decompilation's SCENE.H, github.com/OpenTrac/tm1_Re-Arc, MIT, read as
  documentation of the data). The coordinates are the same units in both games, so they are copied as they are.
  Distance LODs keep TM1's models and distances (TM2 has the same kind of node, and its Draw Distance setting keeps
  the near ones farther). Their hit boxes are drawn out of them, always there, and an LOD with a pickup or a
  breakable in it keeps only its nearest model, drawn at every distance.
- TM2's own objects every arena carries (weapons, effects, dashboard icons, the pickups' models) come from Holland
  (DMD/DEN.DMD, TMS/DEN.TMS) on the TM2 disc. TM1's pickups become TM2's (each with TM2's model).
- Walls: TM2 cars hit only box nodes (type 8). TM1's own boxes and volumes are converted, and every upright polygon
  taller than a car's step becomes a thin box around it.
  Shots hit only boxes too, the ground among them: solid boxes under the floor, the decks, and the ramps.
- Ground: TM2's ground is the terrain files: a flat floor (GRP sections) and surfaces (RMP: ramps and decks). Every
  upward polygon above the floor becomes surfaces (merged into rectangles where they make one).
- Textures: the polygons' images are moved into the VRAM a TM2 arena may use (the rest is the cars'), shrunk by
  half (or a quarter) where they do not fit.
- Computer cars: route points on a grid over the floor, linked where no wall is between them.
"""
import math
import os
import shutil
import bisect
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..', 'mods'))
import tm1_disc  # noqa: E402
import tm1_exe  # noqa: E402
import tm2_dmd  # noqa: E402
import clone_arena  # noqa: E402

BASE = tm2_dmd.LEVEL_BASE
MAX_FILE = 737300

# level: (TM1 file stem, mod id, name, placeholder picture color (the sky color itself is TM1's, from its program))
# King of the Hill's places, x, y, and the ground's height (chosen with the user, map by map, 2026-12-20)
# (each moved, where a wall is on one side only, until its box's edge meets the wall: the user's, 2026-12-20; in a
# space narrower than the box, the box goes through the walls: the user's choice)
HILLS = {
    'warehouse': [(-9600, 2400, 0), (-11984, -3355, 0), (-6949, -144, 0), (-12144, 4565, 0), (-7056, 7425, 0),
                  (-9825, -7200, 0), (-14625, 2400, 0), (-4575, -4944, 0)],
    'freeway': [(0, 9104, 0), (0, -9104, 0), (-18080, -1748, 0), (16576, -1768, 0), (-16656, 4600, 0),
                (16656, 4600, 0), (-12000, -9104, 0), (12025, 8779, 0)],
    'park': [(7200, 2400, 272), (7200, -2400, 272), (2625, -4800, 8), (0, 2400, 0),
             (-2300, -144, 0), (6308, 126, -8), (5025, 7056, 0), (12230, 4656, 0)],  # (1, 2: on the bridges; 6: the ice rink's center)
    # the overlook between the top tunnels, the canyon pass, the highway's bend, the middle of the top canal, inside the
    # bottom tunnel, the burger lot, the school's lawn, a crossing between the houses
    'suburbs': [(14400, 16297, 0), (31056, 9700, 177), (-3600, 5300, 0), (16800, 7850, 0),
                (17100, -1920, 0), (10900, 12000, 8), (21800, 12200, 8), (4800, 4800, 0)],
    # the main roof's northeast corner, the hotel room's center (under the glass pyramid), the sunken corner, the low west
    # roof, the ledge above it, the U's bottom, the south strip, the southeast roof
    'rooftops': [(14400, 8800, 8000), (10800, 5200, 7400), (6890, 8600, 7200), (2700, 7400, 6960), (3360, 9600, 7440),
                 (2560, 1000, 7760), (9000, 1400, 7520), (14600, 800, 7760)],
    # the center under the tower, the west ramp, by Calypso's crate, the north gate, in front of Calypso's lookout (the
    # user's wish), the southwest corner, by the southeast ramp, the south gate
    'arena': [(2485, 2400, 0), (700, 2400, 40), (4100, 2400, 0), (2400, 4300, 0), (3700, 3700, 0), (1264, 1200, 0),
              (3200, 1700, 0), (2400, 500, 0)],
}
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
PICKUPS = {401: 401, 402: 403, 403: 403, 404: 404, 405: 401, 406: 413, 410: 413, 411: 411, 412: 413, 413: 406,
           414: 406, 420: 418, 421: 418, 422: 418, 423: 418, 430: 430, 431: 430}
# (TM1's 450 is its special-weapon pickup: TM2 has none, so it is left out.) TM1's health stands (920, run by TM1's code)
# become TM2's health pickup, a third of health, on the stand's spot (the user's playtest, 2026-12-11)
STAND_HEALTH = {920: 418}
# every arena has turbo (the user, 2026-12-11: TM1's own layouts lack it on some), and its weapon spots are shared out
# as TM2's are: the weapon pickups in TM2's nine arena models (BURB, DEN, DISH, FREEWAY, GLACIER, HKONG, ISLANDS,
# PARIS, and ROOF) are 52 fire, 57 homing, 27 power, 20 remote, 33 napalm, and 35 ricochet; each at least
# once (the user, 2026-12-12: TM1's own layouts had too many ricochets)
TURBO = 430
TM2_WEAPONS = {401: 52, 403: 57, 404: 27, 406: 20, 411: 33, 413: 35}
# pickups the converter adds (level: [(kind, world position)]): TM1 Arena's health, in the air off its +y jump ramp,
# where a car at full speed peaks (the other ramp's jump has TM1's homing; the user, 2026-12-12)
EXTRA_PICKUPS = {'XARENA1': [(418, (2080, 3184, 184))]}


def weapon_targets(n):
    """n weapon spots shared out as TM2_WEAPONS (largest remainder), each kind at least once"""
    total = sum(TM2_WEAPONS.values())
    raw = {k: n * v / total for k, v in TM2_WEAPONS.items()}
    t = {k: max(1, int(v)) for k, v in raw.items()}
    while sum(t.values()) < n:
        k = max(raw, key=lambda k: (raw[k] - t[k], -k))
        t[k] += 1
    while sum(t.values()) > n:
        k = max((k for k in t if t[k] > 1), key=lambda k: (t[k] - raw[k], k))
        t[k] -= 1
    return t


def pickup_kinds(m, roots):
    """{TM1 pickup node: its TM2 pickup}: TM1's spots and kinds (PICKUPS); a level without turbo gets one, and the
    weapon spots are shared out as TM2's (weapon_targets). A spot changes from the kind with the most over its share
    to the one most under, the spot nearest another of its old kind (the layout's spread kept)"""
    spots, seen = [], set()

    def go(o, t):
        if o is None or o in seen:
            return
        seen.add(o)
        if m.kind(o) in LEFT_OUT:
            return
        if m.op(o) == 4:
            t = tuple(a + b for a, b in zip(t, struct.unpack_from('<3i', m.d, o + 4)))
        if m.kind(o) in PICKUPS:
            spots.append([o, PICKUPS[m.kind(o)], t])
            return
        for c in m.children(o):
            go(c, t)
    for r in roots:
        go(r, (0, 0, 0))

    def counts(ks):
        c = {k: 0 for k in ks}
        for sp in spots:
            if sp[1] in c:
                c[sp[1]] += 1
        return c

    def move(donor, need):
        own = [sp for sp in spots if sp[1] == donor]

        def crowd(sp):
            return min(sum((a - b) ** 2 for a, b in zip(sp[2], q[2])) for q in own if q is not sp)
        min(own, key=crowd)[1] = need
    c = counts(TM2_WEAPONS)
    if not counts((TURBO,))[TURBO] and sum(c.values()) > len(TM2_WEAPONS):
        move(max(c, key=lambda k: (c[k], -k)), TURBO)
    c = counts(TM2_WEAPONS)
    if sum(c.values()) >= len(TM2_WEAPONS):
        want = weapon_targets(sum(c.values()))
        while True:
            c = counts(TM2_WEAPONS)
            over = max(c, key=lambda k: (c[k] - want[k], -k))
            under = min(c, key=lambda k: (c[k] - want[k], k))
            if c[over] <= want[over]:
                break
            move(over, under)
    return {sp[0]: sp[1] for sp in spots}
KEEP_IDS = {1, 2, 3}
# TM1 objects left out (kinds from the TM1 decompilation's UA.H): the static cops (753-755, standing in the streets:
# solid walls in TM2, which has no code for them) and the health stands (920, and 921 their lightning: TM1's own
# health station code is not TM2's, so they only stood in the way), the hover cops (750, 752) and the pedestrians (751,
# 756, 760, 772, 773, 775-778, 781, 782): models TM1's code copies and moves, kept at the map's middle (0, 0, 0), where
# TM2 drew them standing still and solid (Park's pedestrians; Rooftops' hover cop floated there). The user's playtest,
# 2026-12-11. Rooftops' streets (1021): boxes over the gaps between the buildings, which in TM1 only tell a car that it
# is falling; in TM2 they were walls at every roof's edge (2026-12-16).
LEFT_OUT = {753, 754, 755, 920, 921, 750, 752, 751, 756, 760, 772, 773, 775, 776, 777, 778, 781, 782, 1021}
# TM1's people (the user's 2026-12-19), made anew as the port's (src/vplus/arena_people.c). The standing guards: their
# switch (idle, two aiming, firing, two dying, nothing) as a breakable, with bullets or (a step more) missiles. The
# walkers and the guards with jetpacks: pedestrians, each kind's pictures (walking, aiming, dying), gun (1 bullets, 2
# missiles), and whether nothing hurts it (the dog)
GUARDS = {753: 1, 754: 2, 755: 2}
WALKERS = {756: (4, 1, 1, 1, 0), 778: (4, 1, 1, 0, 0), 760: (6, 0, 0, 0, 1), 773: (6, 0, 1, 0, 0), 781: (3, 2, 2, 0, 0)}
JETS = {752: (1, 2, 1, 1, 0), 750: (1, 2, 1, 2, 0)}
# TM1 keeps the up part of a polygon's slope (4096 flat, 0 upright) in the low 13 bits of its control word. TM2 reads
# bits 7..12 as a signed sort bias: flat floors (bit 12) were sorted 32 units nearer, drawn over the cars on them
# (Rooftops' roofs, the user's playtest, 2026-12-11), and ramps, house roofs, and bridges up to 31 farther, so the
# floor was drawn over the ramps and the trees over the roofs (2026-12-16). TM2's arenas have 0 there.
SLOPE_BITS = 0x1FFF
# TM1's breakable props: a switch of the standing model (with its hit box) and its wreck, as TM2's. They are written
# as TM2's breakable targets (the game registers a switch of kind 500..520, and a hit on a box under it damages it;
# destroyed, the switch shows its next child): Freeway's barricades (700) as TM2's 520, broken by a touch (Paris's
# trees), the rest (600, 601, 610, 612) as 501, two hits. Their standing models make no walls of the level's own. The
# user's playtest, 2026-12-11 (they could not be destroyed, and Freeway's barricades blocked the way).
# 2026-12-16 (the user's: Rooftops' plants, billboard, and the hotel's glass exit did not break): all of TM1's kinds that
# break. The glass exit (1001) goes at a touch, as TM2's phone booths do (500).
TARGETS = {600: 501, 601: 501, 610: 501, 612: 501, 700: 520, 770: 500, 902: 501, 1000: 501, 1001: 500, 1002: 501,
           1009: 501, 1010: 501, 1016: 501}
# TM1's props that are gone once hit (a group it empties: signs, mailboxes, lamps, antennas): a switch of the prop and
# nothing, broken by a touch
GONE = {716: 500, 720: 500, 721: 500, 730: 500, 1003: 500, 1004: 500, 1005: 500, 1008: 500, 1015: 500}
# TM1 plays these out when their prop breaks (the billboard falling, 1018, and the window breaking, 1019): here the last
# frame at once; the box the billboard carried (1017) already open, its pickups on the roof
LAST_FRAME = {1018, 1019, 1017}
# where a breakable's explosion is, when its model's middle is elsewhere: the hotel's glass pyramid (1000: the roof
# around it is in the same model)
TARGET_AT = {1000: (10800, 5200, 8400)}
TARGET_MAX = 50   # TM2's list
TARGET_THICK = 160  # a breakable's box at least this thick (Freeway's barricades are 80: a fast car went through them)

# TM1's zones (op 11) draw one model while the camera is in their boxes and another while it is out. Suburbs' one zone
# is the town's box: the highway ring around it out, the town in, so the town popped in through the off-ramp tunnels
# (the user's playtest, 2026-12-11). There both are drawn, always.
ZONES_BOTH = {'SUBURB1'}

# TM1 tests a few low points of each car against its boxes; TM2 tests the whole car, roof included. A box (a volume, a
# box, or a mesh's own) hanging lower than this over the floor or a deck under it is left out: a TM1 car drove under it
# (Park's bridges: an undrawn box 40 over the deck, the whole bridge long, stopped every car where the ramp met the deck,
# and raised, still stopped a car jumping off the ramp; the user's playtest, 2026-12-11)
CAR_ROOM = 160

ON_TOP = 24      # a TM1 ramp volume's top is lowered by this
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
        self.shared = {}

    def add(self, data):
        a = len(self.b)
        self.b += data
        self.b += b'\0' * (-len(self.b) & 3)
        return BASE + a

    def share(self, data):
        """as add, but the same bytes once (boxes, LOD records, and meshes: things the game only reads)"""
        if data not in self.shared:
            self.shared[data] = self.add(data)
        return self.shared[data]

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

    def plan(self, roots):
        """the vertex and normal arrays under these nodes, joined where they overlap (the meshes index shared pools from
        different starts: each copied alone was 100 KB more)"""
        spans, seen = [], set()

        def look(o, d):
            if self.m.op(o) == 0:
                for at, most in ((self.m.p(o + 4), self.vmax), (safe_p(self.m, o + 8), self.nmax)):
                    if at is not None:
                        spans.append((at, at + 8 * (most.get(at, 0) + 1)))
        for r in roots:
            self.m.walk(r, look, seen=seen)
        self.joined = []
        for a, b in sorted(spans):
            if self.joined and a < self.joined[-1][1]:
                self.joined[-1][1] = max(self.joined[-1][1], b)
            else:
                self.joined.append([a, b])

    def blob(self, off, size):
        if off is None:
            return 0
        a, b = next(((a, b) for a, b in self.joined if a <= off < b), (off, off + size))
        if a not in self.blobs:
            self.blobs[a] = self.o.add(self.m.d[a:b])
        return self.blobs[a] + (off - a)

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
    """a 1024 x 512 picture of 16-bit VRAM words, filled from a TMS's TIMs (or, with a size, a smaller picture)"""
    def __init__(self, width=1024, height=512):
        self.stride = width
        self.w = [0] * (width * height)

    def texel(self, x, y, depth):
        """the texel (a palette index, or a 16-bit color) at texel column x, row y"""
        if depth == 2:
            return self.w[y * self.stride + x]
        per, bits = (4, 4) if depth == 0 else (2, 8)
        return (self.w[y * self.stride + x // per] >> (bits * (x % per))) & ((1 << bits) - 1)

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
            self.w[(y + j) * self.stride + x:(y + j) * self.stride + x + w] = row

    def rect(self, x, y, w, h):
        s = self.stride
        return b''.join(struct.pack('<%dH' % w, *self.w[(y + j) * s + x:(y + j) * s + x + w]) for j in range(h))


def unwindow(cs, mask, off):
    """one axis of a texture window: the coordinates where the texels are, when the polygon's span stays within one
    repeat (one texel over at either end allowed: the far edge, which is not drawn); None when it repeats"""
    m, o = mask * 8, off * 8
    if not m:
        return list(cs)
    size = m & -m
    lo, hi = min(cs), max(cs)
    base = max(lo, hi - 1) & ~(size - 1) if hi - lo > 1 else lo & ~(size - 1)
    if lo < base - 1 or hi > base + size:
        return None
    start = (base & ~m) | (o & m)
    return [max(start, min(start + size - 1, start + c - base)) for c in cs]


def tile_of(cs, mask, off):
    """one axis of a repeating texture window: (the tile's size, its first texel in the page); (None, the lowest
    coordinate) for an axis with no mask"""
    m, o = mask * 8, off * 8
    if not m:
        return None, min(cs)
    size = m & -m
    return size, ((cs[0] & ~m) | (o & m)) & ~(size - 1)


def tim_bytes(mode, x, y, w, h, px):
    assert len(px) % 4 == 0, 'a TIM block of an odd number of words (TM2 reads the next one 2 bytes off)'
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

    def find(self, w, h, xstep=1, page=True, ystep=None, reach=64):
        """the first free place (rows first), inside one 64-wide texture page column and one 256 row half (reach: how
        far from its page's left edge an image may go: 8-bit and 16-bit images read on into the next pages)"""
        for y in range(0, 512 - h + 1, ystep or (1 if h < 8 else 4)):
            if page and (y % 256) + h > 256:
                continue
            x = 0
            while x + w <= 1024:
                if page and (x % 64) + w > reach:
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
        # TM1 may keep a thing's far models in an LOD node of their own, beside its near one's, each drawn at its own
        # distances. As only the nearest is kept here, always drawn, the far ones would be drawn over them (Park's
        # sidewalks, flat and 8 lower: the river showed at the lawn's edge; the user's playtest, 2026-12-16): left out
        self.far = set()
        seen = set()

        def least(o):
            return min(m.u32(m.p(o + 0x14 + 4 * i) + 4) for i in range(m.s32(o + 0x10)))

        def look(o, depth):
            if m.op(o) in (1, 4, 5):
                lods = [(c, least(c)) for c in m.children(o) if c and m.op(c) == 2 and m.s32(c + 0x10) > 0]
                if any(d == 0 for _, d in lods):
                    self.far.update(c for c, d in lods if d > 0)
        for r in m.roots:
            m.walk(r, look, seen=seen)
        if self.far:
            print(f'  {len(self.far)} far models beside their near ones left out')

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
        self.src = []  # (the mesh and the record of each)
        self.stands = []  # (TM1's health stands' places: a pickup is put there, the stand itself is not)

        def go(o, f, depth):
            if o is None or depth > 64:
                return
            op = m.op(o)
            if (m.kind(o) in PICKUPS or m.kind(o) in LEFT_OUT or o in self.far) and m.kind(o) not in STAND_HEALTH:
                return
            if m.kind(o) in STAND_HEALTH and m.op(o) != 0:
                n0 = len(out)
                for c in m.children(o):
                    go(c, f, depth + 1)
                at = [v for _, vs in out[n0:] for v in vs]
                if at:
                    self.stands.append(tuple(sum(v[k] for v in at) / len(at) for k in range(3)))
                del out[n0:], self.src[n0:]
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
                    self.src.append((o, p))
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
            elif op == 9 and m.kind(o) in LAST_FRAME:
                go(m.children(o)[-1], f, depth + 1)
            elif op == 9 and m.kind(o) not in TARGETS:  # (a breakable prop: its own box, gone when it breaks)
                go(m.p(o + 8 + 4 * min(m.u8(o + 7), m.u8(o + 6) - 1)), f, depth + 1)
            elif op in (1, 11) and m.kind(o) not in GONE:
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
        planes.setdefault((round(s[4] * 256), round(s[5] * 256), round(s[6] / 16), s[7]), []).append(list(s))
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


def crosses(w, links):
    """the level route links (two (x, y, z) points each; a sloped one may be a jump) that a car driving them would meet
    wall w (t0, t1, z0, z1, nx, ny, c) in: crossing its plane inside its length, a car's height over them meeting its
    height"""
    t0, t1, z0, z1, nx, ny, c = w[:7]
    out = []
    for a, b in links:
        if abs(a[2] - b[2]) > STEP:
            continue
        da, db = nx * a[0] + ny * a[1] - c, nx * b[0] + ny * b[1] - c
        if da * db > 0 or da == db:
            continue
        f = da / (da - db)
        x, y, z = (a[k] + f * (b[k] - a[k]) for k in range(3))
        if t0 <= -ny * x + nx * y <= t1 and z + 16 < z1 and z + 100 > z0:
            out.append((a, b))
    return out


def flat_start(m, vp, p):
    """a quad whose first three corners are on a line while its last three are not: the game tells which side of a polygon
    is seen by its first three, so it was never drawn (a lawn of Park's, two corners in one: the river showed through;
    the user's playtest, 2026-12-16)"""
    v = [s16x(m.d, vp + 8 * m.s16(p + 4 + 2 * k), 3) for k in range(4)]

    def area(a, b, c):
        u, w = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
        return math.hypot(u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
    return area(v[0], v[1], v[2]) < 1 <= area(v[3], v[2], v[1])


def turn_quad(rec):
    """a quad's corners from its other end (3, 2, 1, 0: the same side seen), its colors, normals, and texture words too"""
    struct.pack_into('<4h', rec, 4, *struct.unpack_from('<4h', rec, 4)[::-1])
    C, nt, light = rec[1], rec[0] & 0x7F, (struct.unpack_from('<I', rec, 12)[0] >> 19) & 7
    if C == 4:
        c = struct.unpack_from('<4I', rec, 16)
        struct.pack_into('<4I', rec, 16, *((c[3 - k] & 0xFFFFFF) | (c[k] & 0xFF000000) for k in range(4)))
    at = 16 + 4 * C
    if nt == 4 and not light:
        t = struct.unpack_from('<4I', rec, at)
        struct.pack_into('<4I', rec, at, *((t[3 - k] & 0xFFFF) | (t[k] & 0xFFFF0000) for k in range(4)))


STEP_LIP = 16  # raised ground this little over the ground beside it: a sidewalk, a lawn


def skirts(m, polys, src):
    """the open edges of raised ground: {mesh: [(record, i, j, drop)]}, i and j the edge's vertices, the drop to the ground
    beside it. TM1 gave its sidewalks sides, but not all of its lawns: Park's, at the bridges, showed the river under
    their edge (the user's playtest, 2026-12-16). Only where nothing is drawn under the edge."""
    cell, flat, side = 512, {}, {}
    for (_, vs) in polys:
        pl = plane(vs)
        if pl is None:
            continue
        at = flat if abs(pl[0][2]) > 0.95 else side if abs(pl[0][2]) < 0.2 else None
        if at is None:
            continue
        xs, ys = [v[0] for v in vs], [v[1] for v in vs]
        for i in range(int(min(xs) - 8) // cell, int(max(xs) + 8) // cell + 1):
            for j in range(int(min(ys) - 8) // cell, int(max(ys) + 8) // cell + 1):
                at.setdefault((i, j), []).append((vs, pl))

    def grounds(x, y):
        return [z_at(n, d, x, y) for vs, (n, d) in flat.get((int(x) // cell, int(y) // cell), ()) if point_in(x, y, vs)]

    def sided(x, y, z):
        for vs, (n, d) in side.get((int(x) // cell, int(y) // cell), ()):
            if abs(n[0] * x + n[1] * y + n[2] * z - d) < 3 and min(v[2] for v in vs) - 1 <= z <= max(v[2] for v in vs) + 1 and \
                    min(v[0] for v in vs) - 2 <= x <= max(v[0] for v in vs) + 2 and min(v[1] for v in vs) - 2 <= y <= max(v[1] for v in vs) + 2:
                return True
        return False
    out, count = {}, 0
    for (_, vs), (o, p) in zip(polys, src):
        if len(vs) != 4 or max(v[2] for v in vs) - min(v[2] for v in vs) > 1 or (m.u32(p + 12) >> 19) & 7:
            continue
        pl = plane(vs)
        if pl is None or abs(pl[0][2]) < 0.95:
            continue
        cx, cy = sum(v[0] for v in vs) / 4, sum(v[1] for v in vs) / 4
        for k in range(4):
            a, b = vs[k], vs[(k + 1) % 4]
            l = math.hypot(b[0] - a[0], b[1] - a[1])
            if l < 8:
                continue
            nx, ny = (b[1] - a[1]) / l, -(b[0] - a[0]) / l
            mx, my, z = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, a[2]
            if nx * (mx - cx) + ny * (my - cy) < 0:
                nx, ny = -nx, -ny
            near = grounds(mx + 3 * nx, my + 3 * ny)
            if any(abs(h - z) < 3 for h in near) or sided(mx, my, z - 2):
                continue
            low = [h for h in near if z - STEP_LIP <= h <= z - 3]
            if not low:
                continue
            order = (0, 1, 3, 2)  # (world_polys gives a quad's corners round it; the record's go in a Z)
            out.setdefault(o, []).append((p, order[k], order[(k + 1) % 4], z - max(low)))
            count += 1
    if count:
        print(f'  {count} open edges of raised ground given sides')
    return out


# ways through a drawn wall: TM1 draws the hotel's glass exit over its wall, and stops a car only with the glass
OPENINGS = {'rooftops': [((5600, 5950, 7400), (5600, 6250, 7700))]}


def opened(walls, ways):
    """the walls (wall_boxes' spans) with the ways through them cut out: what is left beside, over, and under each"""
    for a, b in ways:
        new = []
        for w in walls:
            t0, t1, z0, z1, nx, ny, c = w[:7]
            ds = [nx * p[0] + ny * p[1] - c for p in (a, b)]
            ts = sorted(-ny * p[0] + nx * p[1] for p in (a, b))
            if max(map(abs, ds)) > 16 or ts[1] <= t0 or ts[0] >= t1 or b[2] <= z0 or a[2] >= z1:
                new.append(w)
                continue
            # (a car's height over its floor: the part under the way stays under it)
            for p, q, lo, hi in ((t0, ts[0] - 8, z0, z1), (ts[1] + 8, t1, z0, z1), (ts[0] - 8, ts[1] + 8, b[2] + 72, z1),
                                 (ts[0] - 8, ts[1] + 8, z0, a[2] - 8)):
                if q - p > 24 and hi - lo > 24:
                    new.append([p, q, lo, hi, nx, ny, c, w[7]])
        walls = new
    return walls


SOLID = 400  # a route link crossing two parallel walls this close: a solid block between them, not a lone plane


def wall_boxes(polys, floor, links=(), ways=()):
    """thin boxes around the upright polygons taller than a step over the floor under them (a height, or
    floor(x, y, z)), merged along a wall where they line up. A lone wall one of TM1's route links goes through is left
    out: TM1 hits only its boxes, not its polygons, and its computer cars drive the links (Rooftops' black backdrop at
    y 7200, drawn while the camera is out of the ballroom, stood across the roof, start 29 in it; the user's playtest,
    2026-12-11; Freeway's tunnel had two undrawn walls across it). A link through two facing walls (Suburbs' statue
    on its block) keeps them."""
    walls = {}
    for skip, vs in polys:
        pl = plane(vs)
        if pl is None:
            continue
        n, _ = pl
        if abs(n[2]) > 0.35:
            continue
        zs = [v[2] for v in vs]
        cx, cy = sum(v[0] for v in vs) / len(vs), sum(v[1] for v in vs) / len(vs)
        fl = floor(cx, cy, min(zs)) if callable(floor) else floor
        if max(zs) - max(min(zs), fl) < STEP:
            continue
        h = math.hypot(n[0], n[1])
        nx, ny = n[0] / h, n[1] / h
        # (the side it is seen from: against its corners' turn, as TM1's ground, seen from above, turns downward)
        face = -1 if n[0] * nx + n[1] * ny > 0 else 1
        if nx < -1e-6 or (abs(nx) < 1e-6 and ny < 0):
            nx, ny, face = -nx, -ny, -face
        c = sum(nx * v[0] + ny * v[1] for v in vs) / len(vs)
        ts = [-ny * v[0] + nx * v[1] for v in vs]
        key = (round(nx * 256), round(ny * 256), round(c / 16), face)
        walls.setdefault(key, []).append([min(ts), max(ts), min(zs), max(zs), nx, ny, c, face])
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
    out = opened(merge_stacked(out), ways)
    hits = [crosses(w, links) for w in out]
    boxes = []
    for w, hw in zip(out, hits):
        hw = [ln for ln in hw if not any(ln in hv and v is not w and abs(v[4] * w[4] + v[5] * w[5]) > 0.99 and
                                         abs(v[6] - w[6] * (v[4] * w[4] + v[5] * w[5])) < SOLID for v, hv in zip(out, hits))]
        if hw:
            hit = hw[0]
            t0, t1, z0, z1, nx, ny, c = w[:7]
            print(f'  wall at {round(nx * c - ny * t0)},{round(ny * c + nx * t0)} to {round(nx * c - ny * t1)},'
                  f'{round(ny * c + nx * t1)} ({round(z0)}..{round(z1)}) left out: route {hit[0]} to {hit[1]} crosses it')
            continue
        t0, t1, z0, z1, nx, ny, c = w[:7]
        # behind the face it is seen from, its whole thickness: a box half in front made a way between two walls
        # narrower than drawn (Park's alleys under the buildings, 162 wide, were 66: the user's playtest, 2026-12-17)
        # (no deeper than the wall: a thin one's other face, facing the other way, behind it within the box's depth)
        deep = 2 * WALL_HALF
        for v in out:
            if v[7] != -w[7] or abs(v[4] * nx + v[5] * ny) < 0.99 or v[1] <= t0 or v[0] >= t1 or v[3] <= z0 or v[2] >= z1:
                continue
            gap = (c - v[6] * (v[4] * nx + v[5] * ny)) * w[7]
            if 0 < gap < deep:
                deep = max(gap, 16)
        lo, hi = (c - deep, c) if w[7] > 0 else (c, c + deep)
        n, t, z = (nx, ny, 0.0), (-ny, nx, 0.0), (0.0, 0.0, 1.0)
        # its ends at the wall's own: 8 past them, an end stood out in front of the next piece where a wall turns
        # (Freeway's bypass curves: a car along the wall caught on each corner, invisible walls; the user's TM1
        # playtest 4, 2026-12-17)
        rows = [(n, -lo), (t, -t0), (z, -(z0 - 64)),
                ((-nx, -ny, 0.0), hi), ((ny, -nx, 0.0), t1), ((0.0, 0.0, -1.0), z1 - 8)]
        corners = [lo, hi]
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


def first_wins(surfs):
    """TM1 takes the first of its surfaces under a wheel, TM2 the highest: a flat, square-on surface loses the parts
    an earlier, lower surface covers (Park's grass, 8 high, over the river, -80, listed first: cars drove over the
    water; the user's playtest, 2026-12-11)"""
    out = []
    for s in surfs:
        h = s['h'][0]
        if s['type'] != 0 or s['ang'] or any(z != h for z in s['h']):
            out.append(s)
            continue
        pieces = [(s['x'], s['y'], s['x'] + s['w'], s['y'] + s['l'])]
        for e in out:
            if e['type'] != 0 or e['ang'] or min(e['h']) >= h:
                continue
            ex0, ey0, ex1, ey1 = e['x'], e['y'], e['x'] + e['w'], e['y'] + e['l']
            cut = []
            for x0, y0, x1, y1 in pieces:
                if ex0 >= x1 or ex1 <= x0 or ey0 >= y1 or ey1 <= y0:
                    cut.append((x0, y0, x1, y1))
                    continue
                cut += [r for r in ((x0, y0, x1, ey0), (x0, ey1, x1, y1), (x0, max(y0, ey0), ex0, min(y1, ey1)),
                                    (ex1, max(y0, ey0), x1, min(y1, ey1))) if r[2] - r[0] >= 8 and r[3] - r[1] >= 8]
            pieces = cut
        for x0, y0, x1, y1 in pieces:
            out.append(dict(s, x=x0, y=y0, w=x1 - x0, l=y1 - y0, area=(x1 - x0) * (y1 - y0)))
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
        self.stem = stem
        self.find_people()

    # ---- people
    def find_people(self):
        """self.guards: (bullets 1 or missiles 2, its place, its switch); self.people: {TM1 kind: its switch}"""
        m, self.guards, self.people, seen = self.m1, [], {}, set()

        def switch(o):
            if o is None or m.op(o) == 9:
                return o
            return next((x for x in (switch(c) for c in m.children(o)) if x is not None), None)

        def go(o, f, depth):
            if o is None or depth > 64:
                return
            op, kind = m.op(o), m.kind(o)
            if kind in WALKERS or kind in JETS:
                self.people.setdefault(kind, switch(o))
                return
            if op == 4:
                t = struct.unpack_from('<3i', m.d, o + 4)
                f = (lambda v, f=f, t=t: f(tuple(a + b for a, b in zip(v, t))))
            elif op == 5:
                rot, t = mat_t(s16x(m.d, o + 4, 9)), struct.unpack_from('<3i', m.d, o + 0x18)
                f = (lambda v, f=f, rot=rot, t=t: f(tuple(a + b for a, b in zip(mul(rot, v), t))))
            elif kind in GUARDS and op == 9:
                if o not in seen:
                    seen.add(o)
                    self.guards.append((GUARDS[kind], tuple(int(round(v)) for v in f((0, 0, 0))), o))
                return
            for c in m.children(o):
                go(c, f, depth + 1)
        for root in m.roots:
            go(root, lambda v: v, 0)

    def person_frames(self, sw, n):
        """the meshes of a person's n pictures (None: an empty one)"""
        m, out = self.m1, []
        for c in m.children(sw)[:n]:
            found = []
            m.walk(c, lambda o, d: found.append(o) if m.op(o) == 0 else None, seen=set())
            out.append(found[0] if found else None)
        return out

    def person_mesh(self, o, out, remap):
        """a person's picture as a TM2 mesh with its own corners, the same one for each person that shows it"""
        m = self.m1
        if o is None:
            return out.share(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0, 0, 2, 0))
        vp, recs, corners = m.p(o + 4), b'', []
        for p, ln in m.polys(o):
            rec = bytearray(m.d[p:p + ln])
            words = remap.get(p, ())
            if rec[0] & 0x80 and len(words) == rec[0] & 0x7F:
                rec[0] &= 0x7F  # (a window no longer needed)
            struct.pack_into('<I', rec, 12, struct.unpack_from('<I', rec, 12)[0] & ~SLOPE_BITS)
            for k, w in enumerate(words):
                struct.pack_into('<I', rec, 16 + 4 * (rec[1] + k), w)
            n = poly_verts(m, p)
            for k in range(n or 1):  # (a picture that turns to the camera has one corner, its middle, then its size)
                v = m.d[vp + 8 * m.s16(p + 4 + 2 * k):][:8]
                if v not in corners:
                    corners.append(v)
                struct.pack_into('<h', rec, 4 + 2 * k, corners.index(v))
            recs += bytes(rec)
        v = out.share(b''.join(corners))
        key = ('person', v, recs, m.d[o + 0x1C:o + 0x2C])
        if key not in out.shared:
            a = BASE + len(out.b)
            mesh = struct.pack('<BBHIIIIIIiiii', 0, 0xFF, 0, v, v, a + 0x2C, m.s32(o + 0x10), 0x00010000, m.u32(o + 0x18),
                               *struct.unpack_from('<4i', m.d, o + 0x1C))
            assert len(mesh) == 0x2C and out.add(mesh + recs) == a
            out.shared[key] = a
        return out.shared[key]

    def person_switch(self, out, remap, sw, n, kind, num, before, after):
        kids = [self.person_mesh(o, out, remap) for o in before + self.person_frames(sw, n) + after]
        return out.add(struct.pack('<BBHHBBBBHI', 9, 0, kind, num, len(kids), 0, 0, 0, 0, 0) +
                       b''.join(struct.pack('<I', k) for k in kids))

    def person_lines(self, found, gd):
        """arena.ini's lines for the walkers and the jetpacks (found: tm1_exe people()), in self.people's order"""
        def ground(x, y):
            zs = [z for z in gd.model_heights(x, y) if z > -40]
            return int(min(zs)) if zs else 0
        # (a way's height: the lower of its two ends, the port steps a curb. TM1 put the one on the roofs' at an eighth of
        # its height, inside the building, where no one saw it: here it is on the roof)
        walks = [(*w, min(ground(*w[:2]), ground(*w[2:]))) for w in found['walks'] + found['woman']]
        lines = []
        for k, kind in enumerate(self.people):
            jet = kind in JETS
            first, count = (1, len(found['spots'])) if jet else \
                (len(found['walks']) + 1, 1) if kind == 773 and found['woman'] else (1, len(found['walks']))
            what = JETS[kind] if jet else WALKERS[kind]
            lines.append(f'person{k + 1} = {", ".join(map(str, (*what, int(jet), first, count)))}')
        if any(k in WALKERS for k in self.people):
            lines += [f'walk{i + 1} = {", ".join(map(str, w))}' for i, w in enumerate(walks)]
        if any(k in JETS for k in self.people):
            lines += [f'spot{i + 1} = {", ".join(map(str, w))}' for i, w in enumerate(found['spots'])]
        return lines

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
        for r in list(self.lv.roots.values()) + [o for _, _, o in self.guards] + list(self.people.values()):
            m1.walk(r, lambda o, d: m1.op(o) == 0 and polys.extend(m1.polys(o)), seen=seen)
        parent = {}

        def root(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]
                i = parent[i]
            return i
        tex = []
        clusters = {}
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
            win = m1.u32(p + 16 + 4 * (C + T)) & 0xFFFFF if m1.u8(p) & 0x80 else 0
            if win & 0x3FF:  # a texture window (DB_POLY_DRAW_MODE, in both games: in each 8-texel step of u and v the
                # mask's bits replaced by the offset's), which names the image's place in the page: moved with it
                us, vs = [w & 0xFF for w in ws], [(w >> 8) & 0xFF for w in ws]
                mu, mv = unwindow(us, win & 31, (win >> 10) & 31), unwindow(vs, (win >> 5) & 31, (win >> 15) & 31)
                if mu and mv:  # within one repeat: the same texels at their own place, no window
                    ws = [(w & 0xFFFF0000) | u | v << 8 for w, u, v in zip(ws, mu, mv)]
                    win = 0
            tile = None
            if win & 0x3FF:  # repeated: the tile (its size the mask's lowest bit) stays in its image, and the image
                # is placed where the tile's place keeps its alignment (a window can name it); the window made anew
                us, vs = [w & 0xFF for w in ws], [(w >> 8) & 0xFF for w in ws]
                su, tu = tile_of(us, win & 31, (win >> 10) & 31)  # (an axis with no mask: as without a window)
                sv, tv = tile_of(vs, (win >> 5) & 31, (win >> 15) & 31)
                tile = (su, px * div + tu, sv, py + tv)
                # (a 16-bit tile wider than its page reads on into the next ones, as an image placed with that reach
                # does: Suburbs' trench floor repeats a 128-wide one. Left without its window, a polygon past the
                # tile's edge read the next image: colored noise, the user's playtest, 2026-12-11)
            pix = [(px * div + (w & 0xFF), py + ((w >> 8) & 0xFF)) for w in ws]
            if tile:  # (the tile's corners, on its repeating axes, in place of the polygon's texels)
                su, x0, sv, y0 = tile
                pix = [(x0 if su else x, y0 if sv else y) for x, y in pix] +                       [(x0 + su - 1 if su else x, y0 + sv - 1 if sv else y) for x, y in pix]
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
            tex.append((p, T, C, ws, depth, div, pix, hit[0], (px, py), tile))
        for p, T, C, ws, depth, div, pix, i, page, tile in tex:  # (an image wider than a page: a cluster per page)
            c = clusters.setdefault((root(i), page, depth), {'depth': depth, 'box': None, 'polys': [], 'align': [1, 1]})
            for x, y in pix:
                b = c['box']
                c['box'] = [x, y, x, y] if b is None else [min(b[0], x), min(b[1], y), max(b[2], x), max(b[3], y)]
            if tile:
                c['align'] = [max(c['align'][0], tile[0] or 1), max(c['align'][1], tile[2] or 1)]
            c['polys'].append((p, T, C, ws, pix[:T], tile))
        # crop to the texels used, in VRAM units; biggest first
        cl = list(clusters.values())
        for c in cl:
            div = (4, 2, 1)[c['depth']]
            x0, y0, x1, y1 = c['box']
            ax, ay = c['align']  # (texels: the crop starts on it, the place keeps it)
            x0, y0 = x0 // ax * ax, y0 // ay * ay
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
                w += w * h & 1  # (an even number of words: TM2's loader reads each TIM's pixels in 4-byte steps)
                ax, ay = c['align']
                reach = 64 if w <= 64 else 256 // (4, 2, 1)[c['depth']]  # (u 0..255 from its page's edge)
                spot = trial.find(w, h, xstep=max(1, ax // (4, 2, 1)[c['depth']]), ystep=ay if ay > 1 else None,
                                  reach=reach)
                if spot is None:
                    ok = False
                    failed = c if w > reach or h > 256 else None  # (one that can never fit at this size)
                    break
                c['nx'], c['ny'] = spot
            if ok:
                space = trial
                break
            # shrink the one that can never fit as it is, else the biggest cluster at the least shrink (half, then a
            # quarter)
            for c in ([failed] if failed else []) + sorted(cl, key=lambda c: (c['scale'], -c['vw'] * c['vh'])):
                if c['scale'] < 4 and c['align'] == [1, 1]:  # (an image with a tile keeps its size: its window's)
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
            for p, T, C, ws, pix, tile in c['polys']:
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
        self.shrunk_polys = set()  # (tests: the polygons whose image was shrunk)
        for c in cl:
            div = (4, 2, 1)[c['depth']]
            s = c['scale']
            w, h = -(-c['vw'] // s), -(-c['vh'] // s)
            w += w * h & 1
            if s == 1:
                px = v1.rect(c['vx'], c['vy'], w, h)
            else:
                px = shrink(v1, c['vx'], c['vy'], c['vw'], c['vh'], c['depth'], s, w)
            out_tims.append((None, tim_bytes(2, c['nx'], c['ny'], w, h, px)))
            pagex, pagey = c['nx'] // 64 * 64, c['ny'] // 256 * 256
            for p, T, C, ws, pix, tile in c['polys']:
                (cx, cy), _ = cluts[(ws[0] >> 16, c['depth'])]
                tpage = (ws[1] >> 16 & 0xFFE0) | (pagex // 64) | ((pagey // 256) << 4)
                if tile:  # on a repeating axis the UVs as they were (the window sets the bits above the tile) and the
                    su, x0, sv, y0 = tile  # window's offset the tile's new place; on the other, moved
                    ox, oy = c['nx'] * div + (x0 - c['vx'] * div) - pagex * div, c['ny'] + (y0 - c['vy']) - pagey
                    new = []
                    for k, (x, y) in enumerate(pix):
                        u = ws[k] & 0xFF if su else c['nx'] * div + (x - c['vx'] * div) - pagex * div
                        v = ws[k] >> 8 & 0xFF if sv else c['ny'] + (y - c['vy']) - pagey
                        hi = (cx // 16) | (cy << 6) if k == 0 else tpage if k == 1 else ws[k] >> 16
                        new.append(max(0, min(255, u)) | max(0, min(255, v)) << 8 | hi << 16)
                    new.append(0xE2000000 | (((256 - su) >> 3) if su else 0) | (((256 - sv) >> 3) << 5 if sv else 0)
                               | ((ox >> 3) << 10 if su else 0) | ((oy >> 3) << 15 if sv else 0))
                    remap[p] = new
                    continue
                new = []
                for k, (x, y) in enumerate(pix):
                    u = (c['nx'] * div + (x - c['vx'] * div) // s) - pagex * div
                    v = (c['ny'] + (y - c['vy']) // s) - pagey
                    hi = ws[k] >> 16
                    if k == 0:
                        hi = (cx // 16) | (cy << 6)
                    elif k == 1:
                        hi = tpage
                    new.append((max(0, min(255, u)) | max(0, min(255, v)) << 8) | hi << 16)
                remap[p] = new
                if s > 1:
                    self.shrunk_polys.add(p)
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
    def car_room(self, box, t):
        """a TM2 box (bytes; t: its translation), or None (left out) when it hangs less than CAR_ROOM over the floor or
        deck under it"""
        n = box[4]
        rows = struct.unpack_from('<9h', box, 0x10) + struct.unpack_from('<9h', box, 0x30)
        lims = list(struct.unpack_from('<3i', box, 0x24) + struct.unpack_from('<3i', box, 0x44))
        lo, hi, bot = [-1e9] * 3, [1e9] * 3, None
        for i in range(n):  # (inside: row . (p - t) / 4096 + lim >= 0)
            r = rows[3 * i:3 * i + 3]
            if sorted(abs(c) for c in r) != [0, 0, 4096]:
                return box  # (a slanted plane: left as it is)
            k = [abs(c) for c in r].index(4096)
            if r[k] > 0:
                lo[k] = t[k] - lims[i]
                if k == 2:
                    bot = i
            else:
                hi[k] = t[k] + lims[i]
        if bot is None or max(hi) >= 1e9 or min(lo) <= -1e9:
            return box
        under = [d[4] for d in getattr(self, 'decks', []) if d[0] < hi[0] and d[2] > lo[0] and d[1] < hi[1] and d[3] > lo[1]
                 and d[4] <= lo[2]]
        if not under or not 16 < lo[2] - max(under) < CAR_ROOM:
            return box
        print(f'  box at {lo[0]:.0f}..{hi[0]:.0f}, {lo[1]:.0f}..{hi[1]:.0f} ({lo[2]:.0f}..{hi[2]:.0f}): left out '
              f'(over {max(under)})')
        return None

    def to_underside(self, box, t):
        """a TM2 box (bytes; t: its translation) whose bottom is under a drawn underside over its middle (a deck's,
        seen from under it) raised to that underside: TM1's volume under Park's bridges reached 110 below the drawn
        deck, and a car jumping out of the river hit it (the user's playtest, 2026-12-17)"""
        n = box[4]
        rows = struct.unpack_from('<9h', box, 0x10) + struct.unpack_from('<9h', box, 0x30)
        lims = list(struct.unpack_from('<3i', box, 0x24) + struct.unpack_from('<3i', box, 0x44))
        lo, hi, bot = [None] * 3, [None] * 3, None
        for i in range(n):  # (inside: row . (p - t) / 4096 + lim >= 0)
            r = rows[3 * i:3 * i + 3]
            k = max(range(3), key=lambda c: abs(r[c]))
            if abs(r[k]) < 4000:  # (nearly upright sides are fine: Park's tilt 146 in 4096)
                return box
            if r[k] > 0:
                lo[k] = t[k] - lims[i]
                bot = i if k == 2 else bot
            else:
                hi[k] = t[k] + lims[i]
        if bot is None or None in lo or None in hi:
            return box
        cx, cy = (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2
        seen = [z_at(nn, d, cx, cy) for vs, (nn, d) in getattr(self, 'ceilings', ()) if point_in(cx, cy, vs)]
        seen = [z for z in seen if lo[2] + 16 < z < hi[2] + 16]
        if not seen:
            return box
        z = min(seen)
        if z >= hi[2] - 8:  # (all of it under the underside, nothing drawn: Park's, 120..232 under its 234; the deck's
            print(f'  box at {lo[0]:.0f}..{hi[0]:.0f}, {lo[1]:.0f}..{hi[1]:.0f} ({lo[2]:.0f}..{hi[2]:.0f}): left out '
                  f'(under the drawn underside {z:.0f})')  # own box, ground_boxes, is the solid one)
            return None
        lims[bot] = int(t[2] - z)
        b = bytearray(box)
        struct.pack_into('<3i', b, 0x24, *lims[:3])
        struct.pack_into('<3i', b, 0x44, *lims[3:])
        print(f'  box at {lo[0]:.0f}..{hi[0]:.0f}, {lo[1]:.0f}..{hi[1]:.0f}: its bottom {lo[2]:.0f} up to the drawn underside {z:.0f}')
        return bytes(b)

    def model(self, remap, add_boxes):
        """the DMD: TM1's roots converted, the wall boxes (add_boxes(out) -> their group addresses) under the
        environment root, then Holland's shared roots"""
        m1 = self.m1
        roots1 = [self.lv.roots[k] for k in (1, 2) if k in self.lv.roots]
        # TM1's backdrop (the Arena's ground): in with the level, at the slot of the other levels' ground. A root of its
        # own was culled whole, by one sphere: the ground went from some spots (the user's playtest, 2026-12-16)
        back, back_meshes = self.lv.roots.get(3), set()
        if back is not None:
            m1.walk(back, lambda o, d: back_meshes.add(o) if m1.op(o) == 0 else None, seen=set())
        out = Out(len(roots1) + 3 + bool(self.people))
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
        cp.plan(list(models.values()) + [den.roots[i] for i in (2, 3, 4)])
        conv = {}
        npick = [0]
        picked = set()
        kinds = pickup_kinds(m1, roots1)
        vol_t, seen_t = {}, set()

        def place(o, t):  # (each volume's translation)
            if o is None or o in seen_t:
                return
            seen_t.add(o)
            if m1.op(o) in (0, 7, 8):
                vol_t[o] = t
                if m1.op(o) != 0:
                    return
            if m1.op(o) == 4:
                t = tuple(a + b for a, b in zip(t, struct.unpack_from('<3i', m1.d, o + 4)))
            for c in m1.children(o):
                place(c, t)
        for r in roots1 + [back] * (back is not None):
            place(r, (0, 0, 0))
        polys_done = {}
        verts_done = {}
        vmax, nmax = {}, {}
        seen = set()
        for r in roots1 + [back] * (back is not None):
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

        ntarget = {}     # (each TM2 kind's breakables so far: the game knows one by its kind and number, and TM1's own
                         # numbers start over for each of its kinds)

        def number(tk):
            ntarget[tk] = ntarget.get(tk, 0) + 1
            return ntarget[tk] - 1

        in_target = [0]  # (inside a breakable prop's switch)
        mode = ['all']   # ('draw': only what is drawn, 'hit': only the hit boxes: an LOD's two halves)
        whole_of, mesh_of = {}, {}
        aside = set()  # (a zone's plants and pickups, put beside it)

        def entire(o):
            """a pickup, a breakable, or an animation in it: one of each, so it is kept whole (no second copy for the
            far models)"""
            if o is None:
                return False
            if o not in whole_of:
                whole_of[o] = False  # (a cycle guard)
                k = m1.kind(o)
                whole_of[o] = k not in LEFT_OUT and (
                    m1.op(o) in (3, 9) or k in PICKUPS or k in STAND_HEALTH or k in TARGETS or k in GONE or
                    k in KEEP_IDS or o in kinds) or any(entire(c) for c in m1.children(o))
            return whole_of[o]

        def half(o, which):
            was, mode[0] = mode[0], which
            a = node(o)
            mode[0] = was
            return a

        def node(o):
            if o is None:
                return 0
            if mode[0] != 'all' and (o, mode[0]) in conv:
                return conv[o, mode[0]]
            if mode[0] == 'all' and o in conv:
                return conv[o]
            a = make(o)
            conv[o if mode[0] == 'all' else (o, mode[0])] = a
            return a

        def make(o):
            op, kind = m1.op(o), m1.kind(o)
            if op in (1, 4, 5) and mode[0] != 'all' and not any(node(c) for c in m1.children(o)):
                return 0
            if mode[0] == 'draw' and op in (7, 8) or mode[0] == 'hit' and op == 0 and m1.u16(o + 0x16) == 1:
                return 0
            things = []
            if op == 11 and self.stem not in ZONES_BOTH and m1.p(o + 0x10) is not None and m1.op(m1.p(o + 0x10)) == 1:
                # (the inside's plants and pickups beside the zone, always there: Rooftops' hotel lobby stood empty while
                # the camera was over it, its glass pyramid broken; the user's playtest, 2026-12-18. Before either side
                # is converted; not a group with a model of the room itself)
                things = [c for c in m1.children(m1.p(o + 0x10)) if m1.op(c) == 1 and entire(c) and
                          not any(m1.op(g) == 0 for g in m1.children(c))]
                aside.update(things)
            pick = kinds.get(o, PICKUPS.get(kind)) or STAND_HEALTH.get(kind)
            if pick and o in picked:  # (a health stand is in the drawn tree and the solid one: one pickup, the user's
                return 0              # playtest 2026-12-17, two at each of Freeway's stands)
            if pick and npick[0] < 50 and pick in models:
                picked.add(o)
                npick[0] += 1
                child = cp.copy(models[pick])
                t = struct.unpack_from('<3i', m1.d, o + 4) if op == 4 else (0, 0, 0)
                a = out.add(struct.pack('<BBH3iHBB', 4, 0, pick, *t, 0, 1, 0) + struct.pack('<I', child))
                conv[o] = a
                return a
            if kind in LEFT_OUT or o in self.drop:
                conv[o] = 0
                return 0
            kid = kind if kind in KEEP_IDS else TARGETS[kind] if op == 9 and kind in TARGETS else 0
            if op == 1 and kind in GONE and sum(ntarget.values()) < TARGET_MAX:
                tk, num = GONE[kind], number(GONE[kind])
                at = struct.unpack_from('<3i', m1.d, o + 4)
                in_target[0] += 1
                kids = [k for k in (node(c) for c in m1.children(o)) if k]
                in_target[0] -= 1
                whole = out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, *at, m1.s32(o + 0x10) + 64, len(kids), 0, 0) +
                                b''.join(struct.pack('<I', k) for k in kids))
                whole = out.add(struct.pack('<BBH3iHBB', 4, 0, 0, *(-c for c in at), 0, 1, 0) + struct.pack('<I', whole))
                gone = out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0, 0, 2, 0))
                a = out.add(struct.pack('<BBHHBBBBHIII', 9, 0, tk, num, 2, 0, 0, 0, 0, 0, whole, gone))
                a = out.add(struct.pack('<BBH3iHBB', 4, 0, 0, *at, 0, 1, 0) + struct.pack('<I', a))
                conv[o] = a
                return a
            if op == 9 and kind in LAST_FRAME:
                a = node(m1.children(o)[-1])
                conv[o] = a
                return a
            if op == 0 and mode[0] == 'hit':
                box = self.car_room(tm1_box(s16x(m1.d, o + 0x2C, 9), s16x(m1.d, o + 0x4C, 3), s16x(m1.d, o + 0x54, 3)),
                                    vol_t.get(o, (0, 0, 0)))
                return out.share(box) if box else 0
            if op == 0 and o in mesh_of and (mode[0] == 'draw' or m1.u16(o + 0x16) == 1):
                return mesh_of[o]
            if op == 0:
                vp, np_, pp = m1.p(o + 4), safe_p(m1, o + 8), m1.p(o + 0x0C)
                v = blob(('v', vp), m1.d[vp:vp + 8 * (vmax.get(vp, 0) + 1)])
                n = blob(('n', np_), m1.d[np_:np_ + 8 * (nmax.get(np_, 0) + 1)]) if np_ is not None else v
                # (the game reads a mesh's primitives right after its 44-byte node, as in every retail file)
                data, more, extra, renum = bytearray(), 0, bytearray(), {}
                if o in self.skirts:  # (its own corners, then the new ones: the arrays are shared by many meshes)
                    for k in sorted({m1.s16(p + 4 + 2 * k) for p, _ in m1.polys(o) for k in range(4)
                                     if 0 <= m1.s16(p + 4 + 2 * k) <= vmax.get(vp, 0)}):
                        renum[k] = len(renum)
                for p, i, j, drop in self.skirts.get(o, ()):  # (a lawn's missing sides: the polygon's edge, drawn down)
                    ln = next(n for q, n in m1.polys(o) if q == p)
                    rec = bytearray(m1.d[p:p + ln])
                    struct.pack_into('<I', rec, 12, struct.unpack_from('<I', rec, 12)[0] & ~SLOPE_BITS)
                    if p in remap and rec[0] & 0x80 and len(remap[p]) == rec[0] & 0x7F:
                        rec[0] &= 0x7F
                    C = rec[1]
                    words = list(struct.unpack_from('<%dI' % (len(rec) // 4), rec))
                    if p in remap:
                        words[4 + C:4 + C + len(remap[p])] = remap[p]
                    pts = [s16x(m1.d, vp + 8 * m1.s16(p + 4 + 2 * k), 3) for k in range(4)]
                    up = (pts[1][0] - pts[0][0]) * (pts[2][1] - pts[0][1]) - (pts[1][1] - pts[0][1]) * (pts[2][0] - pts[0][0])
                    a, b = pts[i], pts[j]
                    mid = [sum(q[k] for q in pts) / 4 for k in (0, 1)]
                    # (seen from outside: its front as the polygon's is its top)
                    out_x, out_y = (a[0] + b[0]) / 2 - mid[0], (a[1] + b[1]) / 2 - mid[1]
                    if ((b[1] - a[1]) * -1 * out_x + (b[0] - a[0]) * out_y) * (1 if up > 0 else -1) < 0:
                        i, j, a, b = j, i, b, a
                    if C == 4:
                        old = words[4:8]
                        words[4:8] = [(old[k] & 0xFFFFFF) | (old[n] & 0xFF000000) for n, k in enumerate((i, j, i, j))]
                    t = 4 + C
                    if rec[0] & 0x7F == 4:
                        old = words[t:t + 4]
                        words[t:t + 4] = [(old[k] & 0xFFFF) | (old[n] & 0xFFFF0000) for n, k in enumerate((i, j, i, j))]
                    rec[16:] = struct.pack('<%dI' % (len(words) - 4), *words[4:])
                    base = len(renum) + len(extra) // 8
                    for q, dz in ((a, 0), (b, 0), (a, drop), (b, drop)):
                        extra += struct.pack('<4h', q[0], q[1], int(q[2] - dz), 0)
                    struct.pack_into('<4h', rec, 4, base, base + 1, base + 2, base + 3)
                    data += rec
                    more += 1
                if more:
                    v = out.add(b''.join(m1.d[vp + 8 * k:vp + 8 * k + 8] for k in sorted(renum)) + bytes(extra))
                    n = n if np_ is not None else v
                for p, ln in m1.polys(o):
                    rec = bytearray(m1.d[p:p + ln])
                    struct.pack_into('<I', rec, 12, struct.unpack_from('<I', rec, 12)[0] & ~SLOPE_BITS)
                    if p in remap and rec[0] & 0x80 and len(remap[p]) == rec[0] & 0x7F:  # (a window no longer
                        rec[0] &= 0x7F                                                   # needed: off, its word unread)
                    if p in remap:
                        C = m1.u8(p + 1)
                        for k, w in enumerate(remap[p]):
                            struct.pack_into('<I', rec, 16 + 4 * (C + k), w)
                    if poly_verts(m1, p) == 4 and flat_start(m1, vp, p):
                        turn_quad(rec)
                        self.turned += 1
                    kind = struct.unpack_from('<I', rec, 12)[0] >> 16 & 7
                    if renum:
                        struct.pack_into('<4h', rec, 4, *(renum.get(k, k) if kind in (3, 4) or i == 0 else k
                                                          for i, k in enumerate(struct.unpack_from('<4h', rec, 4))))
                    data += rec
                mesh_a = BASE + len(out.b)
                mesh = struct.pack('<BBHIIIII', 0, 0xFF, 0, v, n, mesh_a + 0x2C, m1.s32(o + 0x10) + more, 0x00010000) + \
                    struct.pack('<I3ii', (m1.u32(o + 0x18) & 0x7FFFF | 4092 << 19) if o in back_meshes else m1.u32(o + 0x18), *struct.unpack_from('<3i', m1.d, o + 0x1C),
                                m1.s32(o + 0x28))
                assert len(mesh) == 0x2C and out.add(mesh + bytes(data)) == mesh_a
                if m1.u16(o + 0x16) == 1 or mode[0] == 'draw':  # no hit box of its own
                    a = mesh_of[o] = mesh_a
                else:  # TM1's own box: a group of the mesh and that box
                    mat = s16x(m1.d, o + 0x2C, 9)
                    lo, hi = s16x(m1.d, o + 0x4C, 3), s16x(m1.d, o + 0x54, 3)
                    box = tm1_box(mat, lo, hi)
                    box = box if in_target[0] else self.car_room(box, vol_t.get(o, (0, 0, 0)))
                    if box is None:
                        a = mesh_a
                    else:
                        ba = out.share(box)
                        a = out.add(struct.pack('<BBH3iiBBH', 1, 0, kid, *struct.unpack_from('<3i', m1.d, o + 0x1C),
                                                m1.s32(o + 0x28) + 64, 2, 0, 0) + struct.pack('<II', mesh_a, ba))
                conv[o] = a
                return a
            if op == 7:  # TM1 box: code + HdBox
                box = tm1_box(s16x(m1.d, o + 8, 9), s16x(m1.d, o + 0x28, 3), s16x(m1.d, o + 0x30, 3))
                box = box if in_target[0] else self.car_room(box, vol_t.get(o, (0, 0, 0)))
                a = out.share(box) if box else 0
                conv[o] = a
                return a
            if op == 8 and m1.s8(o + 5) == -2:  # TM1's open space (code -2: the streets, where a car hits nothing):
                conv[o] = 0                         # left out (as a TM2 volume it is solid and walls the streets off)
                return 0
            if op == 8:  # TM1 volume: the same test as TM2's box
                b = bytearray(0x50)
                rows = list(s16x(m1.d, o + 8, 9)) + list(s16x(m1.d, o + 0x28, 9))
                lims = list(s16x(m1.d, o + 0x48, 3)) + list(s16x(m1.d, o + 0x50, 3))
                if in_target[0]:  # (a breakable's: no thinner than TARGET_THICK between two opposite planes)
                    n = min(6, m1.u8(o + 4))
                    for i in range(n):
                        for j in range(i + 1, n):
                            if rows[3 * i:3 * i + 3] == [-c for c in rows[3 * j:3 * j + 3]] and any(rows[3 * i:3 * i + 3]):
                                thick = lims[i] + lims[j]
                                if 0 <= thick < TARGET_THICK:
                                    grow = (TARGET_THICK - thick + 1) // 2
                                    lims[i] += grow
                                    lims[j] += grow
                elif m1.s8(o + 5) >= 0:  # (a ramp's or a deck's, over it by 8 or so: TM1 tells a car what it is on by
                    for i in range(min(6, m1.u8(o + 4))):  # it, TM2 stops the car. Its top under the surface, 2026-12-16)
                        if rows[3 * i + 2] < -1024:
                            lims[i] -= ON_TOP
                struct.pack_into('<BBHBbBB', b, 0, 8, 0xFF, 0, m1.u8(o + 4), m1.s8(o + 5), 0, 0)
                struct.pack_into('<9hH3i', b, 0x10, *rows[:9], 0, *lims[:3])
                struct.pack_into('<9hH3i', b, 0x30, *rows[9:], 0, *lims[3:])
                if not in_target[0]:
                    b = self.to_underside(bytes(b), vol_t.get(o, (0, 0, 0)))
                    b = b and self.car_room(b, vol_t.get(o, (0, 0, 0)))
                if b is None:
                    conv[o] = 0
                    return 0
                a = out.share(bytes(b))
                conv[o] = a
                return a
            conv[o] = 0  # (a cycle guard)
            if op == 1:
                kids = [node(c) for c in m1.children(o) if c not in aside]
                kids = [k for k in kids if k]
                # TM1's flag 4: no bounds test (its children are always tested, e.g. the streets' open-space volumes,
                # code -2, that end the test with no hit); TM2 always tests the sphere, but takes any radius over
                # 0xB504 as holding every point
                r = 0xB505 if m1.u8(o + 0x15) & 4 else m1.s32(o + 0x10) + 64
                b = struct.pack('<BBH3iiBBH', 1, 0, kid, *struct.unpack_from('<3i', m1.d, o + 4), r,
                                len(kids), m1.u8(o + 0x15), m1.u16(o + 0x16))
                if kind == 1:
                    for pk, pos in EXTRA_PICKUPS.get(self.stem, []):  # (a group's +4 is its sphere: no move)
                        if pk in models:
                            npick[0] += 1
                            kids.append(out.add(struct.pack('<BBH3iHBB', 4, 0, pk, *pos, 0, 1, 0) +
                                                struct.pack('<I', cp.copy(models[pk]))))
                    for gun, at, sw in self.guards:
                        if sum(ntarget.values()) >= TARGET_MAX:
                            print('  a guard left out: the game takes 50 breakables and guards')
                            break
                        a = self.person_switch(out, remap, sw, 7, 501, number(501), [], [None] * (gun == 2))
                        kids.append(out.add(struct.pack('<BBH3iHBB', 4, 0, 0, *at, 0, 1, 0) + struct.pack('<I', a)))
                    if back is not None:
                        kids += [k for k in (node(c) for c in m1.children(back)) if k]
                    b = b[:0x14] + struct.pack('<BBH', len(kids) + len(boxes), m1.u8(o + 0x15) | 4, 0)
                    kids = kids + boxes
                a = out.add(b + b''.join(struct.pack('<I', k) for k in kids))
            elif op == 2 and mode[0] == 'hit':
                return node(self.lv.nearest(o))
            elif op == 2 and not entire(o):
                recs = []
                for i in range(m1.s32(o + 0x10)):
                    r = m1.p(o + 0x14 + 4 * i)
                    k = half(m1.p(r + 8), 'draw')
                    if k:
                        recs.append(out.share(struct.pack('<III', m1.u32(r), m1.u32(r + 4), k)))
                a = out.add(struct.pack('<BBH3ii', 2, 0, kid, *struct.unpack_from('<3i', m1.d, o + 4), len(recs)) +
                            b''.join(struct.pack('<I', r) for r in recs)) if recs else 0
                # (its boxes: the nearest model's, always there; a far model in a node of its own has none)
                h = half(self.lv.nearest(o), 'hit') if mode[0] == 'all' and o not in self.lv.far else 0
                if h:
                    a = out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0xB505, 2 if a else 1, 4, 0) +
                                (struct.pack('<I', a) if a else b'') + struct.pack('<I', h))
            elif op == 2:
                # (a nearest model with nothing left of it: an empty group. An empty address made the game's hit test
                # read memory's first bytes as a model, and could freeze it: Rooftops, the user's 2026-12-15)
                child = node(self.lv.nearest(o)) or out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0, 0, 2, 0))
                rec = out.add(struct.pack('<III', 0xFFFFFFFF, 0, child))
                a = out.add(struct.pack('<BBH3iiI', 2, 0, kid, *struct.unpack_from('<3i', m1.d, o + 4), 1, rec))
            elif op == 3:
                kids = [node(c) or out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0, 0, 2, 0)) for c in m1.children(o)]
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
                num = number(TARGETS[kind]) if kind in TARGETS else m1.u16(o + 4)
                in_target[0] += kind in TARGETS
                kids = [node(c) for c in m1.children(o)]
                in_target[0] -= kind in TARGETS
                kids = [k if k else out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0, 0, 2, 0)) for k in kids]
                # a breakable's place is where the game loads it (its explosions and sound there): its standing model's
                # middle (Freeway's barricades stand 1,100 units from their parent's offset), the switch put there and
                # its children moved back by as much
                first = m1.children(o)[0] if m1.children(o) else None
                at = TARGET_AT.get(kind) or (struct.unpack_from('<3i', m1.d, first + 4) if kind in TARGETS and
                                             first is not None and m1.op(first) in (1, 4) else (0, 0, 0))
                if at != (0, 0, 0):
                    kids = [out.add(struct.pack('<BBH3iHBB', 4, 0, 0, *(-c for c in at), 0, 1, 0) + struct.pack('<I', k))
                            for k in kids]
                a = out.add(struct.pack('<BBHHBBBBHI', 9, 0, kid, num, len(kids),
                                        0 if kid in TARGETS.values() else min(m1.u8(o + 7), max(0, len(kids) - 1)), 0, 0, 0, 0) +
                            b''.join(struct.pack('<I', k) for k in kids))
                if at != (0, 0, 0):
                    a = out.add(struct.pack('<BBH3iHBB', 4, 0, 0, *at, 0, 1, 0) + struct.pack('<I', a))
            elif op == 11 and (self.stem in ZONES_BOTH or not node(m1.p(o + 0x0C)) or not node(m1.p(o + 0x10))):
                # (both of its models, always: a group; and a zone with nothing on one side: its one model, always.
                # Rooftops' hotel lobby, its trees and its things went while the camera was over the hotel, and the
                # buildings at its edges while it was out of their boxes, the billboard over one left in the air: the
                # user's playtest, 2026-12-17)
                kids = [k for k in (node(m1.p(o + 0x0C)), node(m1.p(o + 0x10))) if k]
                a = out.add(struct.pack('<BBH3iiBBH', 1, 0, kid, 0, 0, 0, 0xB505, len(kids), 4, 0) +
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
                things = [k for k in (node(c) for c in things) if k]
                if things:
                    a = out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0xB505, 1 + len(things), 4, 0) +
                                b''.join(struct.pack('<I', k) for k in [a] + things))
            else:
                a = 0
            conv[o] = a
            return a

        self.turned = 0
        # (a far model beside a near one that is drawn at every distance: left out)
        self.drop = set()

        def look(o, d):
            if m1.op(o) in (1, 4, 5) and any(c in self.lv.far for c in m1.children(o)):
                if any(c and m1.op(c) == 2 and c not in self.lv.far and entire(c) for c in m1.children(o)):
                    self.drop.update(c for c in m1.children(o) if c in self.lv.far)
        for r in roots1:
            m1.walk(r, look)
        roots = [node(r) for r in roots1]
        if self.turned:
            print(f'  {self.turned} quads with three corners on a line turned round')
        roots += [cp.copy(den.roots[i]) for i in (2, 3, 4)]
        if self.people:  # (as the game's own: switches in a root that draws nothing itself, each put on an object of its
            kids = [self.person_switch(out, remap, sw, sum((WALKERS.get(k) or JETS[k])[:3]), 514, i, [None], [])  # own)
                    for i, (k, sw) in enumerate(self.people.items())]
            roots.append(out.add(struct.pack('<BBH3iiBBH', 1, 0, 0, 0, 0, 0, 0xB505, len(kids), 2, 0) +
                                 b''.join(struct.pack('<I', k) for k in kids)))
        cp.fix()
        print(f'  pickups: {npick[0]}, breakables and guards: {sum(ntarget.values())} ({len(self.guards)} guards), '
              f'people: {" ".join(map(str, self.people))}')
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


def shrink(v, x, y, w, h, depth, s=2, ow=None):
    """1/s size copy of a VRAM rectangle (nearest texel), in the same pixel depth (ow: the copy's width, padded)"""
    w2, h2 = -(-w // s), -(-h // s)
    rows = []
    for j in range(h2):
        src = v.w[(y + s * j) * v.stride + x:(y + s * j) * v.stride + x + w]
        if depth == 2:
            row = src[0::s]
        else:  # pixels packed 4 (4-bit) or 2 (8-bit) to a word: take every other pixel
            per, bits = (4, 4) if depth == 0 else (2, 8)
            pix = [(wd >> (bits * k)) & ((1 << bits) - 1) for wd in src for k in range(per)]
            pix = pix[0::s]
            pix += [0] * (-len(pix) % per)
            row = [sum(pix[i + k] << (bits * k) for k in range(per)) for i in range(0, len(pix), per)]
        row = (row + [0] * (ow or w2))[:ow or w2]
        rows.append(struct.pack('<%dH' % (ow or w2), *row))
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


# ------------------------------------------------------------------ solid ground
CLIMB = 120   # a car gets up a side this high (TM2's wheel step)
DECK_MIN = 32  # a deck drawn thinner than SLAB: its box no thinner than this
SLAB = 96     # a deck's, ramp's, or raised floor's thickness (a shot moves 75 at most between two of its tests)
DEEP = 2000   # the ground's


def solid(x0, y0, x1, y1, top, bottom, slope=(0.0, 0.0), thick=None):
    """a box over a rectangle: its top `top` at x0, y0, rising by slope (dz/dx, dz/dy); its bottom level, or `thick`
    under the top"""
    gx, gy = slope
    k = math.sqrt(1 + gx * gx + gy * gy)
    up = (-gx / k, -gy / k, 1 / k)  # (the top's normal)
    d = up[0] * x0 + up[1] * y0 + up[2] * top
    under = ((0.0, 0.0, 1.0), -bottom) if thick is None else (up, -(d - thick / k))
    rows = [((1.0, 0.0, 0.0), -x0), ((0.0, 1.0, 0.0), -y0), under,
            ((-1.0, 0.0, 0.0), x1), ((0.0, -1.0, 0.0), y1), (tuple(-c for c in up), d)]
    zs = [top + gx * (x - x0) + gy * (y - y0) for x in (x0, x1) for y in (y0, y1)]
    low = bottom if thick is None else min(zs) - thick
    return box_rows(rows), [(x, y, z) for x in (x0, x1) for y in (y0, y1) for z in (low, max(zs))]


def cut_out(pieces, holes):
    """the rectangles without the holes'"""
    for hx0, hy0, hx1, hy1 in holes:
        out = []
        for x0, y0, x1, y1 in pieces:
            if hx0 >= x1 or hx1 <= x0 or hy0 >= y1 or hy1 <= y0:
                out.append((x0, y0, x1, y1))
                continue
            out += [r for r in ((x0, y0, x1, hy0), (x0, hy1, x1, y1), (x0, max(y0, hy0), hx0, min(y1, hy1)),
                                (hx1, max(y0, hy0), x1, min(y1, hy1))) if r[2] - r[0] >= 8 and r[3] - r[1] >= 8]
        pieces = out
    return pieces


def ground_boxes(gd, bbox, links):
    """The ground solid for shots: TM2's projectiles and bullets hit only boxes, never the surfaces the cars drive on, and
    every TM2 arena but Roof Tops has boxes under its ground, their tops at its height. Without them a shot coming down
    went through (Park's napalm, the user's playtest, 2026-12-11). The tops are lower where a car climbs a small step
    (a side it could hit), so no new walls."""
    x0, y0, x1, y1 = bbox[0] - 1000, bbox[1] - 1000, bbox[2] + 1000, bbox[3] + 1000
    last = gd.sec[-1]['floor']
    boxes = []
    # the floor, and what is sunk into it (Park's river): 160 around it the floor's top is the sunk ground's
    low = [s for s in gd.surfs if min(s['h']) < last - 4]
    holes = [(s['x'] - 160, s['y'] - 160, s['x'] + s['w'] + 160, s['y'] + s['l'] + 160) for s in low]
    for r in cut_out([(x0, y0, x1, y1)], holes):
        boxes.append(solid(*r, last - 2, last - DEEP))
    if low:
        bot = min(min(s['h']) for s in low)
        boxes.append(solid(min(h[0] for h in holes), min(h[1] for h in holes), max(h[2] for h in holes), max(h[3] for h in holes),
                           bot - 4, last - DEEP))
    floor_n = len(boxes)
    # raised floors (Rooftops' roofs): slabs
    for i in gd.raised:
        s = gd.sec[i]
        near = [t['floor'] for t in gd.sec[:-1] if 0 < s['floor'] - t['floor'] <= CLIMB and t['x'] - 200 < s['x'] + s['w'] and
                t['x'] + t['w'] + 200 > s['x'] and t['y'] - 200 < s['y'] + s['l'] and t['y'] + t['l'] + 200 > s['y']]
        top = min([s['floor']] + near) - 4
        # (not where a ramp leads down from it: Rooftops' roof reaches over its long ramp's top)
        down = [(t['x'], t['y'], t['x'] + t['w'], t['y'] + t['l']) for t in gd.surfs
                if min(t['h']) < top and max(t['h']) > top - CAR_ROOM]
        # (nor over a lower floor that comes before it: the hotel's lobby under its glass pyramid)
        down += [(t['x'], t['y'], t['x'] + t['w'], t['y'] + t['l']) for t in gd.sec[:i] if t['floor'] < s['floor'] - CLIMB]
        for r in cut_out([(s['x'], s['y'], s['x'] + s['w'], s['y'] + s['l'])], down):
            boxes.append(solid(*r, top, top - SLAB))
    raised_n = len(boxes) - floor_n
    # decks and ramps, from the height a car no longer climbs onto them at the side; none with a route under it
    under = 0
    for s in gd.surfs:
        h, w, l, base = s['h'], s['w'], s['l'], s['base']
        if s['type'] != 0 or s['ang'] or max(h) < base + CLIMB or w < 8 or l < 8 or abs(h[0] + h[3] - h[1] - h[2]) > 2:
            continue
        gx, gy = (h[1] - h[0]) / w, (h[2] - h[0]) / l
        if gx and gy:
            continue
        a, b = [s['x'], s['y']], [s['x'] + w, s['y'] + l]
        for k, g in ((0, gx), (1, gy)):  # (a ramp: only its part over CLIMB)
            if g:
                at = a[k] + (base + CLIMB - h[0]) / g
                if g > 0:
                    a[k] = max(a[k], at)
                else:
                    b[k] = min(b[k], at)
        if b[0] - a[0] < 8 or b[1] - a[1] < 8:
            continue
        top = h[0] + gx * (a[0] - s['x']) + gy * (a[1] - s['y'])
        hit = False
        ways = {t['h'][0] != t['h'][2] for t in gd.surfs if t['h'][0] != t['h'][3] and t['x'] - 8 <= s['x'] + w and
                t['x'] + t['w'] + 8 >= s['x'] and t['y'] - 8 <= s['y'] + l and t['y'] + t['l'] + 8 >= s['y']}
        if not (gx or gy) and top - SLAB >= base + CAR_ROOM:
            pass  # (a car has room under it)
        else:
            for p, q in links:
                # (along a ramp, or along a deck its ramps lead to: over it. TM1's links run from the ground before a
                # bridge to the ground after it; one longer than 12000 is to a point off the map)
                if abs(p[2] - q[2]) > CLIMB or math.dist(p, q) > 12000 or (abs(q[0] - p[0]) < abs(q[1] - p[1])) in ways:
                    continue
                for k in range(17):
                    t = k / 16
                    x, y, z = (p[c] + (q[c] - p[c]) * t for c in range(3))
                    if a[0] < x < b[0] and a[1] < y < b[1] and z < top + gx * (x - a[0]) + gy * (y - a[1]) - SLAB:
                        hit = True
        if hit:
            under += 1
            continue
        # (a deck drawn thinner, its underside seen from under it: that thick, at least DECK_MIN; a car jumping out of
        # Park's river hit the bridge's slab 60 under its drawn underside: the user's playtest, 2026-12-17)
        thick = SLAB
        if not (gx or gy):
            cx, cy = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
            seen = [z_at(n, d, cx, cy) for vs, (n, d) in gd.ceilings if point_in(cx, cy, vs)]
            seen = [z for z in seen if top - SLAB < z < top]
            if seen:
                thick = max(DECK_MIN, top - 4 - max(seen))
        boxes.append(solid(a[0], a[1], b[0], b[1], top - (12 if gx or gy else 4), 0, (gx, gy), thick))
    print(f'  solid ground: {floor_n} floor, {raised_n} raised floors, {len(boxes) - floor_n - raised_n} decks and ramps '
          f'({under} left out: a route under them)')
    return boxes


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


# ------------------------------------------------------------------ ground: TM1's own (tm1_exe.py)
TM1_LEVEL = {'arena': 0, 'warehouse': 1, 'freeway': 2, 'park': 3, 'suburbs': 4, 'rooftops': 5}
MAX_POINTS = 140


class Tm1Ground:
    """TM1's ground as TM2's: its groups (a rectangle with one floor each) are sections, in TM1's order with the
    catch-all last, as TM2's worldSectionAt takes the first containing section whose floor is under the wheel (TM1's
    order counts: Rooftops' hotel lobby comes before the roof around its glass pyramid, so a car through the broken
    glass drops into it; highest first, it stood on the roof's level; 2026-12-16); its
    bridges (ramps and decks, heights over their group's floor) are surfaces; its route points and its tables of
    the way from group to group are the computer cars' routes."""

    def __init__(self, data, polys):
        g = data['groups']
        big = max(range(len(g)), key=lambda i: g[i]['w'] * g[i]['l'])
        order = [i for i in range(len(g)) if i != big] + [big]
        self.new = {old: k for k, old in enumerate(order)}
        self.sec = [dict(g[i]) for i in order]
        last = self.sec[-1]
        last.update(x=-32000, y=-32000, w=64000, l=64000)  # (TM1's catch-all covers the level; this, everything)
        self.ground = [(vs, plane(vs)) for _, vs in polys if abs((plane(vs) or ((0, 0, 0), 0))[0][2]) > FLAT]
        self.ceilings = [(vs, pl) for vs, pl in self.ground if pl[0][2] > FLAT]  # (seen from under: undersides)
        self.surfs = [self._bridge(b) for b in data['bridges'] if b['w'] > 0 and b['l'] > 0]
        # curbs: raised rectangles (sidewalk blocks) over the floor under them
        for c in data.get('curbs', []):
            if c['w'] > 0 and c['l'] > 0:
                base = self.floor_at(c['x'] + c['w'] / 2, c['y'] + c['l'] / 2, 0)
                self.surfs.append({'type': 0, 'x': c['x'], 'y': c['y'], 'w': c['w'], 'l': c['l'], 'ang': 0.0,
                                   'h': [base + c['h']] * 4, 'base': base, 'area': c['w'] * c['l']})
        self.curbs = len(data.get('curbs', []))
        self.surfs = first_wins(self.surfs)
        self.raised = [i for i, s in enumerate(self.sec) if s['floor'] > last['floor']]
        self._points(data)

    # -- where things are
    @staticmethod
    def contains(s, x, y):
        return s['x'] <= x <= s['x'] + s['w'] and s['y'] <= y <= s['y'] + s['l']

    def section_at(self, x, y, z):
        """worldSectionAt: the first containing section whose floor is under z + 80, else the last containing one"""
        last = None
        for i, s in enumerate(self.sec):
            if self.contains(s, x, y):
                if s['floor'] < z + 80:
                    return i
                last = i
        return last if last is not None else len(self.sec) - 1

    def model_heights(self, x, y):
        out = []
        for vs, (n, d) in self.ground:
            if min(v[0] for v in vs) <= x <= max(v[0] for v in vs) and min(v[1] for v in vs) <= y <= max(v[1] for v in vs) \
                    and point_in(x, y, vs):
                out.append(z_at(n, d, x, y))
        return out

    def floor_at(self, x, y, z):
        return self.sec[self.section_at(x, y, z)]['floor']

    def wall_floor(self, x, y, z):
        """the ground a wall stands on: the floor, or the top of a ramp or deck at (or just by) x, y: a ramp's sides
        and a deck's edges are not walls in TM1 (a car there rides up onto it)"""
        f = self.floor_at(x, y, z)
        for s in self.surfs:
            if s['x'] - 32 <= x <= s['x'] + s['w'] + 32 and s['y'] - 32 <= y <= s['y'] + s['l'] + 32:
                f = max(f, max(s['h']))
        return f

    def height_at(self, x, y, sec):
        """the ground at x, y for a car in section sec: a surface on that floor, else the floor"""
        f = self.sec[sec]['floor']
        best = None
        for s in self.surfs:
            if s['base'] == f and s['x'] <= x <= s['x'] + s['w'] and s['y'] <= y <= s['y'] + s['l']:
                u, v = (x - s['x']) / s['w'], (y - s['y']) / s['l']
                h = s['h']
                z = (h[0] * (1 - u) + h[1] * u) * (1 - v) + (h[2] * (1 - u) + h[3] * u) * v
                best = z if best is None else max(best, z)
        return f if best is None else best

    # -- bridges
    def _bridge(self, b):
        """a TM1 bridge: heights h0 at its low x (dir 2, 3) or low y (dir 0, 1) end to h1 at the other, over the
        floor of the group a car on it is in; that floor: of the groups under it, the one that puts the bridge on the
        level's drawn ground"""
        cx, cy = b['x'] + b['w'] / 2, b['y'] + b['l'] / 2
        floors = sorted(set(s['floor'] for s in self.sec if self.contains(s, cx, cy)))
        mid = (b['h0'] + b['h1']) / 2
        seen = self.model_heights(cx, cy)
        if len(floors) > 1 and seen:
            base = min(floors, key=lambda f: min(abs(z - (f + mid)) for z in seen))
        else:
            base = floors[0] if floors else 0
        lo, hi = base + b['h0'], base + b['h1']
        h = [lo, lo, hi, hi] if b['dir'] in (0, 1) else [lo, hi, lo, hi]
        return {'type': 0, 'x': b['x'], 'y': b['y'], 'w': b['w'], 'l': b['l'], 'ang': 0.0, 'h': h, 'base': base,
                'area': b['w'] * b['l']}

    # -- routes
    def _points(self, data):
        pts = [dict(p, links=[k for k in p['links'][:max(0, p['count'])] if 0 <= k < len(data['points'])])
               for p in data['points']]
        g = data['groups']
        exits = set(k for grp in g for k in grp['next_point'] if k >= 0)
        starts = [s for s, _ in data['starts'] if 0 <= s < len(pts)]
        keep = exits | set(starts)
        alive = set(range(len(pts)))
        # too many for TM2 (140): drop points in the middle of a straight two-way run, the straightest first
        while len(alive) > MAX_POINTS:
            best = None
            for i in alive - keep:
                p = pts[i]
                nb = set(p['links']) - {i}
                if len(nb) != 2:
                    continue
                u, v = nb
                if i not in pts[u]['links'] or i not in pts[v]['links'] or not (p['type'] == pts[u]['type'] == pts[v]['type']):
                    continue
                cost = seg_dist((p['x'], p['y']), (pts[u]['x'], pts[u]['y']), (pts[v]['x'], pts[v]['y']))
                if best is None or cost < best[0]:
                    best = (cost, i, u, v)
            if best is None:
                break
            _, i, u, v = best
            for a, b in ((u, v), (v, u)):
                ln = pts[a]['links']
                ln[ln.index(i)] = b if b not in ln else None
                pts[a]['links'] = [k for k in ln if k is not None]
            alive.discard(i)
        # TM2's next-node table is signed bytes: the exits first, so their ids stay under 128
        order = sorted(alive, key=lambda i: (i not in exits, i))
        idx = {old: k for k, old in enumerate(order)}
        self.dropped = len(pts) - len(order)
        self.nodes = []
        for old in order:
            p = pts[old]
            sec = self.new.get(p['type'], len(self.sec) - 1)
            links = [idx[k] for k in p['links'] if k in idx][:4]
            self.nodes.append(dict(x=p['x'], y=p['y'], z=int(round(self.height_at(p['x'], p['y'], sec))),
                                   sec=sec, links=links))
        n = len(self.sec)
        self.next_node = [[-1] * n for _ in range(n)]
        self.next_sec = [[a for _ in range(n)] for a in range(n)]
        self.speed = [[0] * n for _ in range(n)]
        for a_old, grp in enumerate(g):
            a = self.new[a_old]
            for b_old in range(len(g)):
                b = self.new[b_old]
                k, s = grp['next_point'][b_old], grp['next_group'][b_old]
                if a != b and k >= 0 and k in idx and 0 <= s < len(g):
                    self.next_node[a][b] = idx[k]
                    self.next_sec[a][b] = self.new[s]
                self.speed[a][b] = min(255, max(0, grp['speed'][b_old])) if a != b else 0
        # starts: TM1's, then the points farthest from those (off the ramps, so the computer cars start on a floor)
        st = [idx[s] for s in starts if s in idx]
        # (on the drawn ground: Suburbs has route points at -8000, -8000, off the map, where nothing leads; one was a
        # start, the user's playtest 2026-12-11)
        flat = [i for i, p in enumerate(self.nodes) if p['z'] == self.sec[p['sec']]['floor'] and self.model_heights(p['x'], p['y'])]
        while len(st) < 15 and len(st) < len(flat):
            far = max((i for i in flat if i not in st), key=lambda i: min(
                (math.dist((self.nodes[i]['x'], self.nodes[i]['y']), (self.nodes[j]['x'], self.nodes[j]['y']))
                 for j in st), default=0))
            st.append(far)
        self.starts = st or [0]

    # -- files
    def pts(self):
        b = bytearray()
        for p in self.nodes:
            ids = (p['links'] + [0, 0, 0, 0])[:4]
            lanes = [2 if k < len(p['links']) else 0 for k in range(4)]
            b += struct.pack('<iih4h4bBB', p['x'], p['y'], p['z'], *ids, *lanes, len(p['links']), p['sec'])
        return bytes(b)

    def grp(self):
        b = bytearray(6036)
        n = len(self.sec)
        for i, s in enumerate(self.sec):
            struct.pack_into('<iii', b, 0x0C + 12 * i, s['x'], s['y'], s['floor'])
            struct.pack_into('<i', b, 0x1B0 + 4 * i, s['w'])
            struct.pack_into('<i', b, 0x23C + 4 * i, s['l'])
            struct.pack_into('<h', b, 0x30E + 2 * i, 4096)
            b[0x11AF + i] = 87
            b[0x11F5 + i] = 1                               # hasFloor
            b[0x1218 + i] = 1 if i in self.raised else 0    # hasDrop: a car falls off its edges
            if self.surfs:
                b[0x174A + i], b[0x176D + i] = 0, len(self.surfs) - 1
            else:
                b[0x174A + i], b[0x176D + i] = 1, 0
        for i in range(35 * 35):
            b[0x354 + i] = 0xFF
        for a in range(n):
            for c in range(n):
                b[0x354 + 35 * a + c] = self.next_node[a][c] & 0xFF
                b[0x81D + 35 * a + c] = self.next_sec[a][c]
                b[0x1281 + 35 * a + c] = self.speed[a][c]
        b[0x1790] = n
        return bytes(b)

    def fall_limit(self):
        """a car that drops from the raised floors to a catch-all far under them is lost (as on TM2's New York)"""
        if not self.raised:
            return None
        low = min(self.sec[i]['floor'] for i in self.raised)
        return low - 960 if low - self.sec[-1]['floor'] > 2000 else None


# a second route point where one of TM1's has something solid on its other side, (that point, the new one): Suburbs' trench
# has a point on one side of each of its bridge's four pillars, and a computer car on a pillar's other side rammed it over
# and over on its way there (the user's playtest, 2026-12-18): a car goes to the nearest
POINTS_BOTH_SIDES = {'suburbs': [((19200, 1920), (19200, 1280)), ((10920, 4800), (11540, 4800)),
                                 ((22640, 4800), (22060, 4800)), ((14400, 8240), (14400, 7680))]}


def both_sides(gd, pairs):
    """the new points in the place of TM1's unused ones off the map (TM2 takes 140), linked as their twins"""
    for (x, y), (nx, ny) in pairs:
        i = next(k for k, p in enumerate(gd.nodes) if (p['x'], p['y']) == (x, y))
        j = next(k for k, p in enumerate(gd.nodes) if p['x'] == p['y'] == -8000 and
                 k not in gd.starts and not any(k in row for row in gd.next_node) and
                 not any(k in q['links'] for q in gd.nodes if q['x'] != -8000))
        gd.nodes[j] = dict(gd.nodes[i], x=nx, y=ny, links=list(gd.nodes[i]['links']))
        for k, p in enumerate(gd.nodes):
            if k != j and i in p['links']:
                if len(p['links']) < 4:
                    p['links'].append(j)
                elif math.hypot(p['x'] - nx, p['y'] - ny) < math.hypot(p['x'] - x, p['y'] - y):
                    p['links'][p['links'].index(i)] = j


def through_walls(gd, boxes):
    """the route links that run into a wall box kept (taller than a wheel climbs over the link) left out, a node's
    last link kept: TM1's computer cars drove some through solid things (Suburbs' statue block, 384 high: Spectre
    drove into it over and over, the user's TM1 playtest 4, 2026-12-17). Returns how many."""
    feet = []
    for data, pts in boxes:
        ring = sorted({(round(p[0]), round(p[1])) for p in pts})
        cx, cy = sum(q[0] for q in ring) / len(ring), sum(q[1] for q in ring) / len(ring)
        ring.sort(key=lambda q: math.atan2(q[1] - cy, q[0] - cx))
        zs = [p[2] for p in pts]
        feet.append((ring, min(zs), max(zs), min(q[0] for q in ring), min(q[1] for q in ring), max(q[0] for q in ring),
                     max(q[1] for q in ring)))

    def blocked(a, b):
        if abs(a['z'] - b['z']) > STEP:  # (a drop or a jump: a car leaves the edge, not the straight line)
            return False
        n = max(2, int(math.hypot(b['x'] - a['x'], b['y'] - a['y']) / 48))
        for i in range(1, n):
            t = i / n
            x, y, z = (a[k] + (b[k] - a[k]) * t for k in ('x', 'y', 'z'))
            for ring, z0, z1, x0, y0, x1, y1 in feet:
                if x0 <= x <= x1 and y0 <= y <= y1 and z0 < z + 100 and z1 > z + CLIMB and point_in(x, y, ring):
                    return True
        return False
    cut = 0
    for p in gd.nodes:
        if abs(p['x']) > 30000 or abs(p['y']) > 30000:
            continue
        keep = [k for k in p['links'] if not blocked(p, gd.nodes[k])]
        if keep and len(keep) < len(p['links']):
            cut += len(p['links']) - len(keep)
            for k in set(p['links']) - set(keep):
                q = gd.nodes[k]
                print(f"  route link {p['x']},{p['y']},{p['z']} to {q['x']},{q['y']},{q['z']} through a wall: left out")
            p['links'] = keep
    return cut


def seg_dist(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    ln = dx * dx + dy * dy
    t = 0 if ln == 0 else max(0, min(1, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / ln))
    return math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy)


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
def convert(tm1, tm2, level, mods, ground, sky, people):
    stem, mid, name, _ = LEVELS[level]
    print(f'{name} ({stem}):')
    cv = Converter(tm1, tm2, stem)
    polys, src, stands = [], [], []
    for k in (1, 3):  # (3: TM1's backdrop, drawn behind everything: the ground)
        if k in cv.lv.roots:
            polys += cv.lv.world_polys(cv.lv.roots[k])
            src += cv.lv.src
            stands += cv.lv.stands
    cv.skirts = skirts(cv.m1, polys, src)
    xs = [v[0] for _, vs in polys for v in vs]
    ys = [v[1] for _, vs in polys for v in vs]
    bbox = (min(xs), min(ys), max(xs), max(ys))
    gd = Tm1Ground(ground, polys)
    # a health stand's step and its little ramps go with it (an invisible bump: the user's playtest, 2026-12-16)
    step = [s for s in gd.surfs if max(s['h']) - s['base'] <= 40 and s['w'] < 200 and s['l'] < 200 and
            any(math.hypot(s['x'] + s['w'] / 2 - x, s['y'] + s['l'] / 2 - y) < 200 for x, y, _ in stands)]
    gd.surfs = [s for s in gd.surfs if not any(s is t for t in step)]
    if step:
        print(f'  {len(stands)} health stands: {len(step)} steps and ramps left out with them')
    both_sides(gd, POINTS_BOTH_SIDES.get(level, ()))
    # (the unused ones left off the map: no way out of them, or a start along a route could be on their long lines
    # across the town; the user saw them on the map, 2026-12-20)
    for k, p in enumerate(gd.nodes):
        if p['x'] == p['y'] == -8000 and not any(k in q['links'] for q in gd.nodes):
            p['links'] = []
    links = [((p['x'], p['y'], p['z']), (q['x'], q['y'], q['z'])) for p in gd.nodes for q in (gd.nodes[k] for k in p['links'])]
    boxes = wall_boxes([p for p in polys if p[0] == 1], gd.wall_floor, links, OPENINGS.get(level, ()))
    cut = through_walls(gd, boxes)
    if cut:
        print(f'  {cut} route links through a wall left out')
    floors = ', '.join(str(s['floor']) for s in gd.sec)
    print(f'  {len(gd.sec)} sections (floors {floors}), {len(gd.surfs) - gd.curbs} ramps and decks, {gd.curbs} curbs, {len(polys)} polygons, '
          f'{len(boxes)} wall boxes')
    for i, s in enumerate(gd.sec[:-1]):  # (a check: the drawn ground at each raised floor's middle)
        seen = gd.model_heights(s['x'] + s['w'] / 2, s['y'] + s['l'] / 2)
        if seen and min(abs(z - s['floor']) for z in seen) > 48:
            print(f'  section {i} floor {s["floor"]}: the model there is at {sorted(set(int(z) for z in seen))}')
    tms, remap = cv.textures()
    groups = box_groups(boxes) + [[bx] for bx in ground_boxes(gd, bbox, links)]  # (each ground box its own group)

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
    cv.ceilings = gd.ceilings
    cv.decks = [(s['x'], s['y'], s['x'] + s['w'], s['y'] + s['l'], max(s['h'])) for s in gd.surfs] + \
        [(s['x'], s['y'], s['x'] + s['w'], s['y'] + s['l'], s['floor']) for s in gd.sec]
    dmd = cv.model(remap, add_boxes)
    print(f'  {len(dmd)} bytes model, {len(tms)} bytes textures, {len(gd.nodes)} route points'
          + (f" ({gd.dropped} of TM1's left out: TM2 takes {MAX_POINTS})" if gd.dropped else ''))
    if len(dmd) > MAX_FILE or len(tms) > MAX_FILE:
        print(f'  too big for a mod arena ({MAX_FILE} bytes at most)')
    d = os.path.join(mods, mid)
    os.makedirs(d, exist_ok=True)
    for fn, data in (('arena.dmd', dmd), ('arena.tms', tms), ('arena.pts', gd.pts()),
                     ('arena.grp', gd.grp()), ('arena.rmp', rmp_bytes(gd.surfs))):
        with open(os.path.join(d, fn), 'wb') as f:
            f.write(data)
    with open(os.path.join(d, 'arena.ini'), 'w', newline='\n') as f:
        f.write('[arena]\n')
        f.write(f'name = {name}\n')
        if tuple(sky) == (60, 45, 20):  # (Freeway's: Amazonia's too, which the game knows by that color and draws in its
            sky = (60, 45, 21)          # lava's red, vplus/fixes.c vp_ViewSetBgColor; one step bluer looks the same)
        f.write(f'sky = {sky[0]}, {sky[1]}, {sky[2]}\n')
        f.write(f'points = {len(gd.nodes)}\n')
        f.write(f'starts = {", ".join(map(str, gd.starts))}\n')
        f.write(f'sections = {len(gd.sec)}\n')
        f.write(f'surfaces = {len(gd.surfs)}\n')
        if gd.fall_limit() is not None:
            f.write(f'fall_limit = {gd.fall_limit()}\n')
        f.writelines(f'hill{i + 1} = {x}, {y}, {z}\n' for i, (x, y, z) in enumerate(HILLS.get(level, [])))
        for line in cv.person_lines(people, gd):
            f.write(line + '\n')
    # the pictures: in-game shots of the converted arena (tools/tm1/pictures), copied as they are, so every player's
    # mod is the same files (online compares a mod's files, pictures included)
    for pic, pw, ph in (('card.bmp', 344, 260), ('lineup.bmp', 320, 240)):
        src = os.path.join(HERE, 'pictures', 'tm1-' + level, pic)
        if os.path.exists(src):
            shutil.copyfile(src, os.path.join(d, pic))
        elif not os.path.exists(os.path.join(d, pic)):
            clone_arena.write_bmp(os.path.join(d, pic), pw, ph, sky)
    # the same uid every time and on every PC (a remade mod is the same mod for profiles and online): its number
    uid = tm1_disc.mod_uid(mid)
    with open(os.path.join(d, 'mod.ini'), 'w', newline='\n') as f:
        f.write(f'[mod]\nid = {mid}\nname = {name}\nkind = arena\nuid = {uid}\ngame_version = 1\n')
    print(f'  {d}: done')


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    tm1 = tm1_disc.Disc(sys.argv[1])
    tm1.require_usa()
    tm2 = clone_arena.Disc(sys.argv[2])
    levels = sys.argv[4:] or list(LEVELS)
    exe = tm1_exe.Tm1Exe(tm1)
    grounds, skies, people = exe.levels(), exe.sky_colors(), exe.people()
    for lv in levels:
        if lv not in LEVELS:
            raise SystemExit(f'{lv}: not a TM1 level ({", ".join(LEVELS)})')
        convert(tm1, tm2, lv, sys.argv[3], grounds[TM1_LEVEL[lv]], skies[TM1_LEVEL[lv]], people[TM1_LEVEL[lv]])


if __name__ == '__main__':
    main()
