"""Numbers Twisted Metal 1 keeps in its program (SCUS_943.04) rather than in data files, read from the player's own
disc by running TM1's own setup functions in a small MIPS interpreter (mips.py):

- each car's stats (the function the AI car setup calls with the car's kind: top speed, acceleration, health, ...);
- each level's ground: its groups (rectangles with one floor height each, TM2's sections), its bridges (ramps and
  decks over a group's floor, TM2's surfaces), its route points with their links, and its start points.

The functions are found by what they do, not by addresses or values written into this file: the six bridge setups
and the six route setups are the two runs of six functions that each start by writing the same counter. Field
layouts: the TM1 decompilation's headers (github.com/OpenTrac/tm1_Re-Arc, MIT; CAR.H, TRIGPTS.H, BRIDGES.c), read as
documentation; checked here against what the functions write. Nothing from the disc is kept: the numbers are used to
build the player's own mods.

    python tools/tm1/tm1_exe.py <TM1 disc>      (prints what it finds)
"""
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mips  # noqa: E402
import tm1_disc  # noqa: E402

STACK = 0x801F0000
KINDS = (10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130)

# a car's stats (CarStats, CAR.H), the fields that have a TM2 counterpart; 4-byte unless noted
STAT_FIELDS = {
    'patience': (0x1E, 2),   # how long a target may pull away before it plans again (TM2 +36)
    'health': (0x44, 4),     # max hit points (TM2 +58)
    'ride_height': (0x6C, 4),
    'track_width': (0x74, 4),
    'front_axle': (0x80, 4),
    'rear_axle': (0x84, 4),  # negative: behind the middle
    'top_speed': (0x88, 4),
    'slide_speed': (0x90, 4),
    'acceleration': (0x9C, 4),
    'brakes': (0xC4, 4),
    'steering': (0xE4, 4),   # the low-speed steering rate (TM2 +108)
    'mass': (0x104, 4),
}

# the rows of the pedestrians' ways in TM1's program: how many, (the level, whose)
PED_WAYS = ((3, (1, 'walks')), (5, (2, 'walks')), (9, (3, 'walks')), (1, (3, 'woman')), (14, (4, 'walks')), (2, (5, 'walks')))
JET_SPOTS = ((8, 1), (6, 2), (14, 3), (12, 4), (5, 5))


class Stubbed(mips.Cpu):
    """calls return 0 without running (to find functions by their own stores)"""
    def _jal(self, tgt, ret, link):
        self.calls.append(tgt)
        self.r[2] = 0
        return ret


def sval(v, n):
    return mips.s16(v) if n == 2 else mips.s32(v) if n == 4 else (v - 256 if v & 0x80 else v)


class Tm1Exe:
    def __init__(self, disc):
        self.exe = mips.Exe(disc.find('SCUS_943.04'))
        self._funcs = None

    def functions(self):
        """every function the program calls (jal targets), with the first stores each makes on its own"""
        if self._funcs is None:
            e = self.exe
            targets = sorted(set(((a + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                                 for a, w in e.words() if w >> 26 == 3))
            self._funcs = {}
            for f in targets:
                if not e.taddr <= f < e.taddr + e.tsize:
                    continue
                c = Stubbed(e)
                try:
                    c.call(f, (0, 0, 0, 0), limit=30000)
                except Exception:
                    continue
                st = [s for s in c.stores if s[0] < STACK]
                if len(st) >= 30:
                    self._funcs[f] = st
        return self._funcs

    def _sixes(self):
        """runs of six functions (in program order) whose first store is to one counter"""
        by_first = collections.defaultdict(list)
        for f, st in sorted(self.functions().items()):
            by_first[(st[0][0], st[0][1])].append(f)
        return {k: v for k, v in by_first.items() if len(v) == 6 and k[1] == 2}

    # ---------------------------------------------------------------- ground
    def levels(self):
        """[level 0..5] = dict(groups, bridges, curbs, points, starts)"""
        sixes = self._sixes()
        # bridges: the counter pair (numBridges, numCheckBridges) written first and second
        br = [k for k, fs in sixes.items() if all(self.functions()[f][1][:2] == (k[0] + 2, 2) for f in fs)]
        tp = [k for k in sixes if k not in br]
        if len(br) != 1 or len(tp) != 1:
            raise ValueError('TM1 program: the bridge and route setups not found (%d, %d)' % (len(br), len(tp)))
        # curbs: each level's setup calls its route, bridge, curb and pothole setups in that order: the curb setup is
        # the call after the bridge setup's
        curbs = []
        for f in sixes[br[0]]:
            calls = [a for a, w in self.exe.words() if w >> 26 == 3 and
                     ((a + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2) == f]
            nxt = mips.disasm_jals(self.exe, calls[0] + 4, calls[0] + 40) if calls else []
            curbs.append(self._run(nxt[0][1]) if nxt else None)
        firsts = collections.Counter(c.stores[0][0] for c in curbs if c and c.stores)
        counter = firsts.most_common(1)[0][0] if firsts else None
        out = []
        for lv in range(6):
            level = {}
            level.update(self._routes(sixes[tp[0]][lv], tp[0][0]))
            level['bridges'] = self._bridges(sixes[br[0]][lv], br[0][0])
            level['curbs'] = self._curbs(curbs[lv], counter)
            out.append(level)
        return out

    def _curbs(self, c, counter):
        """a curb (0x10): s16 w, h, t (its height), pad, s32 x, z: a raised rectangle"""
        if c is None or counter is None:
            return []
        n = sval(c.rd(counter, 2), 2)
        st = [a for a, _, _ in c.stores if a < STACK and a != counter]
        if n <= 0 or not st:
            return []
        base = min(st)
        out = []
        for i in range(n):
            w, h, t = struct.unpack_from('<3h', c.mem, (base & 0x1FFFFF) + 0x10 * i)
            x, y = struct.unpack_from('<2i', c.mem, (base & 0x1FFFFF) + 0x10 * i + 8)
            out.append(dict(x=x, y=y, w=w, l=h, h=t))
        return out

    def _run(self, f):
        c = mips.Cpu(self.exe)
        c.call(f, limit=2000000)
        return c

    def _bridges(self, f, counter):
        c = self._run(f)
        n = sval(c.rd(counter, 2), 2)
        # a bridge (0x20): s16 obj[4], 2 s16, y0, y1, extentX, extentZ, s32 minX, minZ, rampDir; the setup loop's
        # first -1 is bridges[0].obj[0]
        base = next(a for a, sz, v in c.stores if a < STACK and sz == 2 and v == 0xFFFF)
        out = []
        for i in range(n):
            b = c.mem[(base & 0x1FFFFF) + 0x20 * i:(base & 0x1FFFFF) + 0x20 * i + 0x20]
            y0, y1, ex, ez, x, y, d = struct.unpack_from('<4h3i', b, 0x0C)
            out.append(dict(dir=d, x=x, y=y, w=ex, l=ez, h0=y0, h1=y1))
        return out

    def _routes(self, f, counter):
        c = self._run(f)
        rd = lambda a, n: sval(c.rd(a, n), n)  # noqa: E731
        n = rd(counter, 2)
        stores = [s for s in c.stores if s[0] < STACK]
        # route points (TriggerPt, 0x1C: s32 x, y; s16, s16 link[4], s16 dist[4], s8 link count, s8 group): the first
        # byte store is point 0's +0x1A
        pts_base = next(a for a, sz, _ in stores if sz == 1) - 0x1A
        # start points: start[i] = i written as one run of halfwords 0, 1, 2, ...
        st_base = None
        for i in range(len(stores) - 2):
            (a0, s0, v0), (a1, s1, v1), (a2, s2, v2) = stores[i], stores[i + 1], stores[i + 2]
            if s0 == s1 == s2 == 2 and (v0, v1, v2) == (0, 1, 2) and a1 == a0 + 2 and a2 == a0 + 4:
                st_base = a0 - 0x12
                break
        if st_base is None:  # (written interleaved with grp[i]: start[i] at +0x12 + 2i, grp[i] at +2 + i)
            for i in range(len(stores) - 3):
                (a0, s0, v0), (a2, s2, v2) = stores[i], stores[i + 2]
                if s0 == s2 == 2 and (v0, v2) == (0, 1) and a2 == a0 + 2:
                    st_base = a0 - 0x12
                    break
        # groups (TriggerPtGroups): pos[] are the lowest 4-byte stores below the points
        g_base = min(a for a, sz, _ in stores if sz == 4 and a < pts_base) - 0x49C
        gn = rd(g_base, 2)
        groups = []
        for g in range(gn):
            p = g_base + 0x49C + 12 * g
            groups.append(dict(x=rd(p, 4), y=rd(p + 4, 4), floor=rd(p + 8, 4), w=rd(g_base + 0x544 + 4 * g, 4),
                               l=rd(g_base + 0x57C + 4 * g, 4),
                               next_point=[rd(g_base + 2 + 28 * g + 2 * h, 2) for h in range(gn)],
                               next_group=[rd(g_base + 0x18A + 28 * g + 2 * h, 2) for h in range(gn)],
                               speed=[rd(g_base + 0x312 + 28 * g + 2 * h, 2) & 0xFFFF for h in range(gn)]))
        points = []
        for i in range(n):
            p = pts_base + 0x1C * i
            k = [rd(p + 0x0A + 2 * j, 2) for j in range(4)]
            points.append(dict(x=rd(p, 4), y=rd(p + 4, 4), links=k, count=rd(p + 0x1A, 1), type=rd(p + 0x1B, 1), f08=rd(p + 8, 2),
                               dist=[rd(p + 0x12 + 2 * j, 2) for j in range(4)]))
        starts = []
        if st_base is not None:
            sn = rd(st_base, 1)
            starts = [(rd(st_base + 0x12 + 2 * i, 2), rd(st_base + 2 + i, 1)) for i in range(max(0, sn))]
        return dict(groups=groups, points=points, starts=starts)

    def sky_colors(self):
        """[level 0..5] = (r, g, b): the color behind everything (each level's setup, in program order, ends with
        three words to one place: the background color)"""
        e = self.exe
        targets = sorted(set(((a + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                             for a, w in e.words() if w >> 26 == 3))
        by_addr = collections.defaultdict(list)
        for f in targets:
            if not e.taddr <= f < e.taddr + e.tsize:
                continue
            c = Stubbed(e)
            try:
                c.call(f, (0, 0, 0, 0), limit=30000)
            except Exception:
                continue
            st = [s for s in c.stores if 0x80010000 <= s[0] < STACK and s[1] == 4]
            for i in range(len(st) - 2):  # (three words in a row, alone)
                a = st[i][0]
                if st[i + 1][0] == a + 4 and st[i + 2][0] == a + 8 and (i == 0 or st[i - 1][0] != a - 4) and \
                        (i + 3 == len(st) or st[i + 3][0] != a + 12):
                    by_addr[a].append((f, tuple(mips.s32(s[2]) for s in st[i:i + 3])))
        best = None
        for a, fs in by_addr.items():  # six setups next to each other in the program
            for i in range(len(fs) - 5):
                run = fs[i:i + 6]
                span = run[-1][0] - run[0][0]
                if all(0 <= v <= 255 for _, rgb in run for v in rgb) and span < 0x1000 and (best is None or span < best[0]):
                    best = (span, [rgb for _, rgb in run])
        if best is None:
            raise ValueError('TM1 program: the levels\' background colors not found')
        return best[1]

    # ---------------------------------------------------------------- people
    def people(self):
        """[level 0..5] = {'walks': [(x0, y0, x1, y1)], 'woman': the same for Park's woman alone, 'spots': [(x, y, z)]
        (where a guard with a jetpack lands)}, in world units. Found by their shape: the pedestrians' ways are the only
        long run of rows of four words of which two, the same end's and the other's x or y, are equal"""
        e = self.exe
        words = struct.unpack('<%di' % (len(e.code) // 4), e.code[:len(e.code) // 4 * 4])
        need = sum(n for n, _ in PED_WAYS)

        def way(i):
            x0, y0, x1, y1 = words[i:i + 4]
            return max(map(abs, (x0, y0, x1, y1))) < 4000 and (x0 == x1) != (y0 == y1) and 30 <= abs(x0 - x1) + abs(y0 - y1) <= 700
        found = [i for i in range(64, len(words) - 4 * need)
                 if all(way(i + 4 * k) != (k == 17) for k in range(need))]  # (17: the woman's, across both)
        if len(found) != 1:
            raise ValueError("TM1 program: the pedestrians' ways not found")
        i, out = found[0], [dict(walks=[], woman=[], spots=[]) for _ in range(6)]
        at = i
        for n, (level, who) in PED_WAYS:
            for k in range(n):
                out[level][who].append(tuple(8 * v for v in words[at:at + 4]))
                at += 4
        # (before them the jetpacks' spots, and the roofs' heights of the last level's)
        n5 = JET_SPOTS[-1][0]
        roofs = words[i - n5:i]
        at = i - n5 - 2 * sum(n for n, _ in JET_SPOTS)
        for n, level in JET_SPOTS:
            for k in range(n):
                out[level]['spots'].append((8 * words[at], 8 * words[at + 1], 8 * roofs[k] if level == 5 else 0))
                at += 2
        return out

    # ---------------------------------------------------------------- cars
    def car_stats(self):
        """{TM1 kind: {field: value}} from the per-car stats function"""
        e = self.exe
        # the AI car setup: the function that sets its four distances (0x140 .. 0x7D0) after the stats calls
        k3e8 = set(mips.li_at(e, 0x3E8))
        k258 = set(mips.li_at(e, 0x258))
        setup = None
        for a in mips.li_at(e, 0x7D0):
            if any(b in k3e8 for b in range(a - 40, a, 4)) and any(b in k258 for b in range(a - 60, a, 4)):
                setup = (mips.func_start(e, a), a)
                break
        if setup is None:
            raise ValueError('TM1 program: the AI car setup not found')
        base = 0x801C0000
        best = None
        for _, f in mips.disasm_jals(e, *setup):
            try:
                runs = []
                for kind in (10, 30):
                    c = mips.Cpu(e)
                    c.call(f, (base, kind), limit=200000)
                    runs.append({a - base: v for a, n, v in c.stores if base <= a < base + 0x120})
            except Exception:
                continue
            differ = sum(1 for k in runs[0] if runs[1].get(k) != runs[0][k])
            if best is None or differ > best[0]:
                best = (differ, f)
        f = best[1]
        out = {}
        for kind in KINDS:
            c = mips.Cpu(e)
            c.call(f, (base, kind), limit=200000)
            out[kind] = {name: sval(c.rd(base + off, n), n) for name, (off, n) in STAT_FIELDS.items()}
        return out


def main():
    t = Tm1Exe(tm1_disc.Disc(sys.argv[1]))
    for kind, s in t.car_stats().items():
        print(kind, s)
    for lv, d in enumerate(t.levels()):
        print('level %d: %d groups, %d bridges, %d points, starts %s' % (lv + 1, len(d['groups']), len(d['bridges']),
                                                                       len(d['points']), d['starts']))
        for g in d['groups']:
            print('   group x %6d y %6d w %6d l %6d floor %5d' % (g['x'], g['y'], g['w'], g['l'], g['floor']))
        for b in d['bridges']:
            print('   bridge', b)
        for b in d['curbs']:
            print('   curb', b)


if __name__ == '__main__':
    main()
