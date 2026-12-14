"""The team color kit for the Twisted Metal 1 cars: choose by painting which parts of a car take its team's color.

  team_kit.py make      each car's texture, its mask, and its settings, from your own discs, into cars/<car>/
  team_kit.py preview   each changed car in the four team colors (cars/<car>/preview.png)
  team_kit.py send      your masks and settings in one zip (nothing from a disc goes in it)

make asks for the two discs the first time (Twisted Metal 1 and 2, USA). A mask is a picture the size of the texture:
magenta where the paint is, anything else where the car keeps its own colors. With masks in tools/tm1/team_masks, the
converter (characters.py) uses them in place of its rules (team_paint.py)."""
import math
import os
import shutil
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

    def go(n, t):
        if n is None or (n.op in (9, 1) and n.id % 16 in (3, 4, 5, 6, 7) and n.id < 1000):
            return  # (the shadow, the headlights, the wreck, the flames, the freeze)
        if n.op in (4, 5):
            t = tuple(a + b for a, b in zip(t, struct.unpack_from('<3i', n.hdr, 4 if n.op == 4 else 0x18)))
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
                pos = [tuple(a + b for a, b in zip(n.mesh.verts[v], t)) for v in vs]
                for tri in ((0, 1, 2), (1, 3, 2))[:len(vs) - 2]:
                    out.append(([pos[k] for k in tri], [uv[k] for k in tri] if uv else None, [cols[k] for k in tri], pic))
            return
        kids = n.kids
        if n.op == 9:
            kids = kids[:1]
        elif n.op == 2:
            kids = [k for k, q in zip(n.kids, n.recs) if q[1] == 0][:1]  # (one node a level in some cars: the far ones empty here)
        for k in kids:
            go(k, t)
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


def make(root, discs):
    src = characters.Source(*discs)
    for ident, name in CARS.items():
        out = os.path.join(root, 'cars', ident)
        tms = convert(src, ident, out)
        _, w, h, px, pal = pictures_of(tms)[0]
        png_write(os.path.join(out, 'texture.png'), w, h, b''.join(bytes(rgb8(pal[i])) for i in px[:w * h]))
        if os.path.exists(os.path.join(out, 'mask.png')):
            print('%-18s its mask is there already: kept' % name)
            continue
        split, lines = team_paint.apply(ident, tms)
        _, _, _, px2, _ = pictures_of(split)[0]
        n = painted_count(lines) if lines else 0
        png_write(os.path.join(out, 'mask.png'), w, h, b''.join(bytes(MAGENTA if 1 <= i <= n else (0, 0, 0)) for i in px2[:w * h]))
        look = team_paint.mask_of(ident)
        look = look[0] if look else team_paint.RULES[ident][:3]
        with open(os.path.join(out, 'colors.txt'), 'w', newline='\r\n') as f:
            f.write('strength = %d\nbrightness = %d\nlift = %d\n' % look)
        print('%-18s ready' % name)
    print('\nThe pictures are in the "cars" folder. Next: paint a mask.png, then run Preview.')


def preview(root, only):
    done = 0
    for ident, name in CARS.items():
        d = os.path.join(root, 'cars', ident)
        if (only and ident not in only) or not os.path.exists(os.path.join(d, 'model', 'car.tms')):
            continue
        out = os.path.join(d, 'preview.png')
        inputs = [os.path.join(d, n) for n in ('mask.png', 'colors.txt')]
        if not only and os.path.exists(out) and all(os.path.getmtime(i) <= os.path.getmtime(out) for i in inputs if os.path.exists(i)):
            continue
        with open(os.path.join(d, 'model', 'car.dmd'), 'rb') as f:
            tris = triangles(f.read())
        with open(os.path.join(d, 'model', 'car.tms'), 'rb') as f:
            tms = f.read()
        try:
            tms, lines = team_paint.apply(ident, tms, os.path.join(root, 'cars'))
            look = team_paint.mask_of(ident, os.path.join(root, 'cars'))
        except (ValueError, zlib.error, KeyError, UnboundLocalError) as e:
            print('%-18s its mask.png could not be read: %s' % (name, e))
            continue
        if not look:
            print('%-18s has no mask.png' % name)
            continue
        base, n = pictures_of(tms), painted_count(lines) if lines else 0
        W, H, sheet = 300, 230, bytearray()
        columns = []
        for hue in [None] + [t[1] for t in TEAMS]:
            pics = list(base)
            if hue is not None:
                pal = [recolor(e, hue, *look[0]) if 1 <= i <= n else e for i, e in enumerate(base[0][4])]
                pics[0] = (*base[0][:4], pal)
            columns.append([draw(tris, pics, W, H, yaw) for yaw in (215, 35)])
        for row in range(2):
            for y in range(H):
                for c in columns:
                    sheet += c[row][3 * W * y:3 * W * (y + 1)]
        png_write(out, W * len(columns), H * 2, sheet)
        print('%-18s preview.png ready' % name)
        done += 1
    print('\n%d preview%s made (cars/<car>/preview.png: the original, red, blue, green, and yellow).' % (done, '' if done == 1 else 's'))


def send(root):
    out = os.path.join(root, 'team-colors.zip')
    n = 0
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for ident in CARS:
            d = os.path.join(root, 'cars', ident)
            if not os.path.exists(os.path.join(d, 'mask.png')):
                continue
            with open(os.path.join(d, 'mask.png'), 'rb') as f:  # (written again as magenta and black: never a texture)
                w, h, rows = team_paint.png_read(f.read())
            with tempfile.TemporaryDirectory() as tmp:
                p = os.path.join(tmp, 'm.png')
                png_write(p, w, h, b''.join(bytes(MAGENTA if a > 127 and r > 127 and b > 127 and g < 128 else (0, 0, 0))
                                            for row in rows for r, g, b, a in row))
                z.write(p, ident + '/mask.png')
            if os.path.exists(os.path.join(d, 'colors.txt')):
                z.write(os.path.join(d, 'colors.txt'), ident + '/colors.txt')
            n += 1
    print('%d cars in %s\nSend that file back.' % (n, out))


def discs_of(root):
    """the two discs: asked once, kept in discs.txt"""
    path = os.path.join(root, 'discs.txt')
    have = open(path, encoding='utf-8').read().splitlines() if os.path.exists(path) else []
    if len(have) == 2 and all(os.path.exists(p) for p in have):
        return have
    have = []
    for game in ('Twisted Metal 1', 'Twisted Metal 2'):
        while True:
            p = input('Drag your %s (USA) disc file here (.cue, .bin, or .zip), then press Enter: ' % game).strip().strip('"')
            if os.path.isfile(p):
                have.append(p)
                break
            print('There is no file there. Try again.')
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(have))
    return have


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('make', 'preview', 'send'):
        sys.exit(__doc__)
    root = os.environ.get('TEAM_KIT') or os.getcwd()
    if sys.argv[1] == 'make':
        make(root, discs_of(root))
    elif sys.argv[1] == 'preview':
        preview(root, set(sys.argv[2:]))
    else:
        send(root)


if __name__ == '__main__':
    main()
