"""The Twisted Metal 1 cars' team colors, painted by hand: a zip of pictures to paint on, and reading them back.

  team_kit.py export TM1_DISC TM2_DISC OUT.zip   paint_<car>.png (the texture, 6x, its paint now in magenta) and
                                                 texture_<car>.png (the texture as it is) for each car
  team_kit.py import ZIP_OR_FOLDER               its paint_<car>.png -> tools/tm1/team_masks/<car>/mask.png
  team_kit.py preview TM1_DISC TM2_DISC FOLDER [car ...]   each car in the four team colors, FOLDER/preview_<car>.png

Magenta (255, 0, 255) where the team's color goes, any other color where the car's stays. With masks in
tools/tm1/team_masks, the converter (characters.py) uses them in place of its rules (team_paint.py). The export is
made of TM1's textures: give it to whoever paints, and never put it in the repository or post it."""
import math
import os
import struct
import sys
import tempfile
import zipfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import car_model  # noqa: E402
import characters  # noqa: E402
import team_paint  # noqa: E402

TEAMS = [('Red', 0), ('Blue', 225), ('Green', 120), ('Yellow', 55)]
CARS = {s[0]: s[1] for s in characters.SKINS + characters.CHARACTERS}
MAGENTA = (255, 0, 255)


def png_write(path, w, h, rgb):
    raw = b''.join(b'\0' + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def part(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                part(b'IDAT', zlib.compress(raw)) + part(b'IEND', b''))


def recolor(e, hue, strength, bright, lift):
    """a palette entry in a team's color, as the game does it (vplus/fixes.c, team_recolor)"""
    if not e & 0x7FFF:
        return e
    r, g, b = (e & 31) / 31, (e >> 5 & 31) / 31, (e >> 10 & 31) / 31
    mx, mn = max(r, g, b), min(r, g, b)
    s, v = (mx - mn) / mx if mx else 0, mx
    least = max(strength / 100, {0: .68, 55: .72}.get(hue, 0))
    s = least + (1 - least) * s
    v = min(1, (v * bright / 100 + lift / 100) * (1.3 if hue == 55 else 1))
    h = hue / 60
    f = h - math.floor(h)
    p, q, t = v * (1 - s), v * (1 - s * f), v * (1 - s * (1 - f))
    rgb = [(v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q)][int(h) % 6]
    out = sum(int(c * 31 + .5) << k for c, k in zip(rgb, (0, 5, 10)))
    return (out or 0x0421) | e & 0x8000


def rgb8(e):
    return tuple((e >> k & 31) * 255 // 31 for k in (0, 5, 10))


def pictures_of(tms):
    """each picture of a car.tms: (texels per VRAM unit, width, height, texel -> palette index or color, palette)"""
    out = []
    for _, t in car_model.tm2_tms_images(tms):
        flags = car_model.u32(t, 4)
        mode, at, pal = flags & 3, 8, None
        if flags & 8:
            n = car_model.u32(t, 8)
            pal = list(struct.unpack_from('<%dH' % ((n - 12) // 2), t, 20))
            at += n
        w, h = struct.unpack_from('<HH', t, at + 8)
        out.append((mode, w * {0: 4, 1: 2}.get(mode, 1), h, t[at + 12:], pal))
    return out


def texel(pic, u, v):
    mode, w, h, px, pal = pic
    u, v = u % w, v % h
    if mode == 0:
        return pal[px[v * (w // 2) + u // 2] >> 4 * (u & 1) & 15]
    if mode == 1:
        return pal[px[v * w + u]]
    return struct.unpack_from('<H', px, 2 * (v * w + u))[0]


def triangles(dmd):
    """the undamaged car's nearest model: [(three (x, y, z), three (u, v) or None, three colors, picture)]"""
    r = car_model.Tm2Reader(dmd)
    out = []

    def spun(m, v):  # (a node's own turn, stored by columns: TM1 Minion's turret's quarter turn)
        return tuple(sum(m[3 * c + r] * v[c] for c in range(3)) / 4096 for r in range(3))

    def go(n, t, turns=()):
        if n is None or (n.op in (9, 1) and n.id % 16 in (3, 4, 5, 6, 7) and n.id < 1000):
            return  # (the shadow, the headlights, the wreck, the flames, the freeze)
        if n.op in (4, 5):
            d = struct.unpack_from('<3i', n.hdr, 4 if n.op == 4 else 0x18)
            for m in turns:
                d = spun(m, d)
            t = tuple(a + b for a, b in zip(t, d))
            if n.op == 5:
                turns = (struct.unpack_from('<9h', n.hdr, 4), *turns)
        if n.op == 0:
            for p in n.mesh.prims:
                vs, _, _, T, C, _ = car_model.prim_fields(p)
                if len(vs) not in (3, 4) or not C or p[19] & 2:
                    continue
                cols = [tuple(p[16 + 4 * min(k, C - 1):19 + 4 * min(k, C - 1)]) for k in range(len(vs))]
                uv = pic = None
                if T:
                    words = struct.unpack_from('<%dI' % T, p, 16 + 4 * C)
                    uv, pic = [(w & 255, w >> 8 & 255) for w in words], words[1] >> 16 & 31
                pos = []
                for v in vs:
                    q = n.mesh.verts[v]
                    for m in turns:
                        q = spun(m, q)
                    pos.append(tuple(a + b for a, b in zip(q, t)))
                for tri in ((0, 1, 2), (1, 3, 2))[:len(vs) - 2]:
                    out.append(([pos[k] for k in tri], [uv[k] for k in tri] if uv else None, [cols[k] for k in tri], pic))
            return
        kids = n.kids
        if n.op == 9:
            kids = kids[:1]
        elif n.op == 2:
            kids = [k for k, q in zip(n.kids, n.recs) if q[1] == 0][:1]  # (one node a level in some cars: the far ones empty here)
        for k in kids:
            go(k, t, turns)
    # the car's own switch: the root's first
    body = next((k for k in r.roots[0].kids if k.op == 9), None)
    go(body, (0, 0, 0))
    return out


def draw(tris, pics, w, h, yaw, pitch=24):
    """a simple picture of the car (a depth buffer, no lights)"""
    rgb, deep = bytearray(bytes((38, 38, 42)) * (w * h)), [-1e9] * (w * h)
    cy, sy, cp, sp = (f(math.radians(a)) for a in (yaw, pitch) for f in (math.cos, math.sin))

    def turn(p):
        x, y = p[0] * cy - p[1] * sy, p[0] * sy + p[1] * cy
        return x, p[2] * cp + y * sp, y * -cp + p[2] * sp  # (right, up, toward the eye)
    pts = [([turn(p) for p in t[0]], *t[1:]) for t in tris]
    xs, ys = [p[0] for t in pts for p in t[0]], [p[1] for t in pts for p in t[0]]
    size = min((w - 16) / (max(xs) - min(xs)), (h - 16) / (max(ys) - min(ys)))
    mx, my = (max(xs) + min(xs)) / 2, (max(ys) + min(ys)) / 2
    for pos, uv, cols, pic in pts:
        a, b, c = [((p[0] - mx) * size + w / 2, h / 2 - (p[1] - my) * size, p[2]) for p in pos]
        area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])
        if abs(area) < .01:
            continue
        for y in range(max(0, int(min(a[1], b[1], c[1]))), min(h, int(max(a[1], b[1], c[1])) + 2)):
            for x in range(max(0, int(min(a[0], b[0], c[0]))), min(w, int(max(a[0], b[0], c[0])) + 2)):
                k1 = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / area
                k2 = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / area
                k0 = 1 - k1 - k2
                if min(k0, k1, k2) < -.001:
                    continue
                z, at = k0 * a[2] + k1 * b[2] + k2 * c[2], y * w + x
                if z <= deep[at]:
                    continue
                col = [k0 * cols[0][i] + k1 * cols[1][i] + k2 * cols[2][i] for i in range(3)]
                if uv:
                    e = texel(pics[pic], int(k0 * uv[0][0] + k1 * uv[1][0] + k2 * uv[2][0] + .5),
                              int(k0 * uv[0][1] + k1 * uv[1][1] + k2 * uv[2][1] + .5))
                    if not e:
                        continue
                    col = [min(255, t * max(q, 96) / 128) for t, q in zip(rgb8(e), col)]
                deep[at] = z
                rgb[3 * at:3 * at + 3] = bytes(int(q) for q in col)
    return rgb


def convert(src, ident, folder):
    """the car's model and its pictures before any team color work"""
    kept = {}
    apply = team_paint.apply
    team_paint.apply = lambda i, tms: (kept.update(tms=tms) or tms, '')
    try:
        skin = next((s for s in characters.SKINS if s[0] == ident), None)
        with tempfile.TemporaryDirectory() as tmp:
            if skin:
                characters.make_skin(src, tmp, skin)
            else:
                characters.make_character(src, tmp, next(c for c in characters.CHARACTERS if c[0] == ident))
            where = os.path.join(tmp, 'skins' if skin else 'characters', 'tm1-' + ident, 'car.dmd')
            with open(where, 'rb') as f:
                dmd = f.read()
    finally:
        team_paint.apply = apply
    os.makedirs(os.path.join(folder, 'model'), exist_ok=True)
    for name, data in (('car.dmd', dmd), ('car.tms', kept['tms'])):
        with open(os.path.join(folder, 'model', name), 'wb') as f:
            f.write(data)
    return kept['tms']


def painted_count(lines):
    return int(next(q for q in lines.splitlines() if q.startswith('team_paint')).split('-')[1])


README = """TM1 team colors: pictures to paint on

Each car has two pictures, 6 times their real size:
  paint_<car>.png     the one to paint. Magenta is where the team's color goes now.
  texture_<car>.png   the same texture as it is, to look at or copy from

Paint pure magenta (255, 0, 255) where the team's color should go. To take the color away from a part, copy that part
back from texture_<car>.png. One pixel of the game is a 6 x 6 block here: use a hard brush (the pencil), keep the
picture's size, and save as PNG with the same name.

Then zip the paint_ pictures you changed and send them back. If a car's color should be stronger, weaker, brighter, or
darker, just say which. "how they look now.png" shows every car in the four team colors.
Please keep these private: the textures are from the Twisted Metal 1 disc.
"""
SCALE = 6
# a vehicle's name in place of paint_<car> (Gibbers's, 2026-12-14); SEMI1 has only Darkside's red parts, SEMI2 the whole
# body: the user's choice, 2026-12-20: SEMI1
VEHICLES = {'CAB': 'yellow-jacket', 'COP': 'outlaw', 'DUNEB': 'pit-viper', 'HARLEY': 'mr-grimm', 'HUMVEE': 'warthog',
            'ICE': 'sweet-tooth', 'LAMBO': 'crimson-fury', 'LOWRIDER': 'thumper', 'MADMAX': 'roadkill',
            'MONSTERT': 'hammerhead', 'SEMI1': 'darkside', 'VETTE': 'spectre', 'TANK': 'minion'}
# a car's other pictures: (the car, the picture's place in car.tms)
OTHERS = {'TANK2': ('minion', 2), 'HUMVEE2': ('warthog', 3)}


def enlarged(path, w, h, at):
    rows = []
    for y in range(h):
        rows.append(b''.join(bytes(at(x, y)) * SCALE for x in range(w)) * SCALE)
    png_write(path, w * SCALE, h * SCALE, b''.join(rows))


def export(tm1, tm2, out):
    src = characters.Source(tm1, tm2)
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        top = 'TM1 Team Colors/'
        z.writestr(top + 'READ ME.txt', README.replace('\n', '\r\n'))
        looks = []
        for ident, name in CARS.items():
            tms = convert(src, ident, os.path.join(tmp, ident))
            _, w, h, px, pal = pictures_of(tms)[0]
            split, lines = team_paint.apply(ident, tms)
            px2, n = pictures_of(split)[0][3], painted_count(lines) if lines else 0
            pics = {'texture': lambda x, y: rgb8(pal[px[y * w + x]]),
                    'paint': lambda x, y: MAGENTA if 1 <= px2[y * w + x] <= n else rgb8(pal[px[y * w + x]])}
            for kind, at in pics.items():
                p = os.path.join(tmp, '%s_%s.png' % (kind, ident))
                enlarged(p, w, h, at)
                z.write(p, top + os.path.basename(p))
            looks.append(preview_rows(os.path.join(tmp, ident), ident))
            print('%-18s %d x %d' % (name, w, h))
        p = os.path.join(tmp, 'look.png')
        png_write(p, looks[0][0], sum(l[1] for l in looks), b''.join(l[2] for l in looks))
        z.write(p, top + 'how they look now.png')
    print(out)


def import_masks(src):
    if os.path.isdir(src):
        files = {f: open(os.path.join(src, f), 'rb').read() for f in os.listdir(src) if f.lower().endswith('.png')}
    else:
        with zipfile.ZipFile(src) as z:
            files = {os.path.basename(f): z.read(f) for f in z.namelist()
                     if f.lower().endswith('.png') and not f.startswith('__MACOSX')}
    for v, ident in VEHICLES.items():
        if v + '.png' in files:
            files.setdefault('paint_%s.png' % ident, files[v + '.png'])
    for ident, name in CARS.items():
        data = files.get('paint_%s.png' % ident)
        if not data:
            continue
        import_one(name, data, ident, 'mask.png')
    for v, (ident, picture) in OTHERS.items():
        if v + '.png' in files:
            import_one('%s, picture %d' % (CARS[ident], picture), files[v + '.png'], ident, 'mask_%d.png' % picture)


def import_one(name, data, ident, out):
    w, h, rows = team_paint.png_read(data)
    if w % SCALE or h % SCALE:
        print('%-18s is %d x %d: not %d times a texture (was it resized?): skipped' % (name, w, h, SCALE))
        return
    sw, mh, mid, n, mask = w // SCALE, h // SCALE, SCALE // 2, 0, b''
    mw = sw + -sw % 4  # (TANK came 254 wide and HUMVEE2 63, cut at the right: their last column again)
    for y in range(mh):
        for x in range(mw):
            r, g, b, a = rows[y * SCALE + mid][min(x, sw - 1) * SCALE + mid]
            on = a > 127 and r >= 250 and b >= 250 and g <= 5  # (Thumper's own pink is near it)
            n += on
            mask += bytes(MAGENTA if on else (0, 0, 0))
    d = os.path.join(team_paint.MASKS, ident)
    os.makedirs(d, exist_ok=True)
    png_write(os.path.join(d, out), mw, mh, mask)
    print('%-18s %d of %d pixels painted' % (name, n, mw * mh))


def preview_rows(d, ident):
    """(width, height, pixels): the car as it is, then red, blue, green, and yellow; front above back"""
    with open(os.path.join(d, 'model', 'car.dmd'), 'rb') as f:
        tris = triangles(f.read())
    with open(os.path.join(d, 'model', 'car.tms'), 'rb') as f:
        tms, lines = team_paint.apply(ident, f.read())
    look = team_paint.mask_of(ident)
    look = look[0] if look else team_paint.RULES[ident][:3]
    base = pictures_of(tms)
    counts = {int(a[11:] or 1) - 1: int(b.split('-')[1]) for a, b in (q.split(' = ') for q in lines.splitlines() if q.startswith('team_paint'))}
    W, H, sheet, columns = 300, 230, bytearray(), []
    for hue in [None] + [t[1] for t in TEAMS]:
        pics = list(base)
        if hue is not None:
            for k, n in counts.items():
                pics[k] = (*base[k][:4], [recolor(e, hue, *look) if 1 <= i <= n else e for i, e in enumerate(base[k][4])])
        columns.append([draw(tris, pics, W, H, yaw) for yaw in (215, 35)])
    for row in range(2):
        for y in range(H):
            for c in columns:
                sheet += c[row][3 * W * y:3 * W * (y + 1)]
    return W * len(columns), H * 2, bytes(sheet)


def preview(tm1, tm2, out, only):
    src = characters.Source(tm1, tm2)
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        for ident, name in CARS.items():
            if not only or ident in only:
                convert(src, ident, os.path.join(tmp, ident))
                png_write(os.path.join(out, 'preview_%s.png' % ident), *preview_rows(os.path.join(tmp, ident), ident))
                print(name)


def main():
    a = sys.argv[1:]
    if a[:1] == ['export'] and len(a) == 4:
        export(*a[1:])
    elif a[:1] == ['import'] and len(a) == 2:
        import_masks(a[1])
    elif a[:1] == ['preview'] and len(a) >= 4:
        preview(*a[1:4], set(a[4:]))
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
