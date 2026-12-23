"""Twisted Metal 1's cockpits for OpenTM2's first person camera (Select + Up), from the player's own disc.

UADASH\\<car>.TMS holds a car's cockpit as 8 pictures: a strip along the top and one along the bottom (16-bit colors),
five pieces between them, and the steering wheel with the driver's hands. They become two pictures in the car's mod
folder: cockpit.bmp (320 x 240, the whole view) and wheel.bmp (it turns about its middle, which mod.ini's wheel_at
puts in the view). Both see-through where they are pure magenta (255, 0, 255). Mr. Grimm's motorcycle has only its
instruments, in three pieces one over the next, and an arm on a handlebar, drawn twice (the other arm mirrored).

Where the pieces go and how the wheel turns: learned from OpenTrac's tm1_Re-Arc (the layout only, none of its code).
"""
import struct

KEY = (255, 0, 255)
FILES = {10: 'ICE_DASH', 20: 'CAB_DASH', 30: 'SEMI_DAS', 40: 'MONSTERT', 50: 'COP_DASH', 60: 'LAMBO_DA', 70: 'HUMVEE_D',
         80: 'HARLEY_D', 90: 'DUNEB_DA', 100: 'LOWRIDER', 110: 'VETTE_DA', 120: 'MADMAX_D'}  # (by TM1's car kinds)
PLACES = [(0, 0), (0, 32), (64, 32), (0, 58), (0, 152), (64, 152), (0, 188)]
HARLEY_PLACES = [(117, 132), (85, 168), (85, 204)]  # (one over the next: TM1's own table)
WHEEL_AT, HARLEY_AT = (125, 230), (159, 202)


def tims(b):
    """a .TMS pack's pictures: (width, height, rows of colors or None where see-through)"""
    count = struct.unpack_from('<I', b, 12)[0]
    off, out = 16, []
    for _ in range(count):
        size = struct.unpack_from('<I', b, off)[0]
        t = b[off + 4:off + 4 + size]
        off += 4 + size
        flags, p, pal = struct.unpack_from('<I', t, 4)[0], 8, None
        if flags & 8:
            ln, _, _, w, h = struct.unpack_from('<IHHHH', t, p)
            pal = struct.unpack_from('<%dH' % (w * h), t, p + 12)
            p += ln
        _, _, _, w, h = struct.unpack_from('<IHHHH', t, p)
        if flags & 7 == 2:
            px = struct.unpack_from('<%dH' % (w * h), t, p + 12)
        else:
            w *= 2
            px = [pal[i] for i in t[p + 12:p + 12 + w * h]]
        out.append((w, h, [[color(c) for c in px[y * w:y * w + w]] for y in range(h)]))
    return out


def color(c):
    if not c:
        return None
    return tuple((v << 3 | v >> 2) for v in (c & 31, c >> 5 & 31, c >> 10 & 31))


def blank(w, h):
    return [[None] * w for _ in range(h)]


def paste(canvas, pic, x0, y0):
    for y, row in enumerate(pic[2]):
        for x, c in enumerate(row):
            if c and 0 <= y + y0 < len(canvas) and 0 <= x + x0 < len(canvas[0]):
                canvas[y + y0][x + x0] = c


ICONS = [(100, 36, 133, 51), (151, 34, 181, 51)]  # (the top screen's cars left and cars wrecked)


def paint_out(canvas, boxes):
    """each box filled from the colors round it, evened out: the HUD's messages and target go there (cockpit.c)"""
    for x0, y0, x1, y1 in boxes:
        box = [(x, y) for y in range(y0, y1) for x in range(x0, x1)]
        rim = [canvas[y][x] for y in range(y0 - 1, y1 + 1) for x in range(x0 - 1, x1 + 1) if (x, y) not in set(box)]
        rim = [c for c in rim if c]
        mean = tuple(sum(c[k] for c in rim) / len(rim) for k in range(3))
        now = {at: mean for at in box}
        for _ in range(200):
            now = {(x, y): tuple(sum((now.get(p) or canvas[p[1]][p[0]] or mean)[k] for p in
                                     ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1))) / 4 for k in range(3)) for x, y in box}
        for (x, y), c in now.items():
            canvas[y][x] = tuple(int(v + 0.5) for v in c)


def bright(canvas):
    """the wheel is drawn with TM1's brightest color, about twice its picture's"""
    return [[c and tuple(min(255, v * 255 // 128) for v in c) for c in row] for row in canvas]


def bmp(canvas):
    h, w = len(canvas), len(canvas[0])
    stride = (w * 3 + 3) & ~3
    data = bytearray()
    for row in reversed(canvas):
        line = bytearray()
        for c in row:
            r, g, b = KEY if c is None else c
            line += bytes((b, g, r))
        data += line.ljust(stride, b'\0')
    return (struct.pack('<2sIHHI', b'BM', 54 + len(data), 0, 0, 54) +
            struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(data), 2835, 2835, 0, 0) + bytes(data))


def cockpit(tm1, kind):
    """(cockpit.bmp, wheel.bmp, where the wheel's middle is in the view), None for a car with no cockpit (Minion)"""
    if kind not in FILES:
        return None
    pics = tims(tm1('UADASH/%s.TMS' % FILES[kind]))
    view = blank(320, 240)
    if kind != 80:
        for pic, (x, y) in zip(pics, PLACES):
            paste(view, pic, x, y)
        paint_out(view, ICONS)
        wheel = blank(272, 128)  # (the picture turns about its 120th column: 16 more at its left make that the middle)
        paste(wheel, pics[7], 16, 0)
        return bmp(view), bmp(bright(wheel)), WHEEL_AT
    for pic, (x, y) in zip(pics, HARLEY_PLACES):
        paste(view, pic, x, y)
    # the arm: the picture on its side, its 128 rows over 100 columns, 14 from the middle, and mirrored at the other side
    arm, bars = pics[3][2], blank(228, 260)
    for y in range(256):
        for x in range(100):
            c = arm[x * 128 // 100][255 - y]
            if c:
                bars[y][x] = c
                bars[y][227 - x] = c
    return bmp(view), bmp(bright(bars)), HARLEY_AT


def hole(tm1):
    """hole.bmp: a bullet hole in the windshield, from the dashboard's small pictures (object 1260, its eighth part; every
    arena file has them, the Warehouse's read here)"""
    import car_model
    import tm1_disc
    data = tm1('UADMD/WH1.DMD')
    dmd, pictures, icons = tm1_disc.Dmd(data), car_model.Tm1Tms(tm1('UADMD/WH1.TMS')), []
    for root in dmd.roots:
        dmd.walk(root, lambda o, _: icons.append(o) if dmd.kind(o) == 1260 else None)
    _, _, prims = car_model.Tm1Reader(data).mesh_raw(dmd.children(icons[0])[7])
    _, _, _, count, colors, _ = car_model.prim_fields(prims[0])
    words = struct.unpack_from('<%dI' % count, prims[0], 16 + 4 * colors)
    us, vs, clut, page = [w & 255 for w in words], [w >> 8 & 255 for w in words], words[0] >> 16, words[1] >> 16
    px, py = (page & 15) * 64, (page >> 4 & 1) * 256
    im = pictures.images[pictures.image_at(0, px + min(us) // 4, py + min(vs), px + max(us) // 4, py + max(vs))]
    palette = pictures.clut_at((clut & 63) * 16, clut >> 6, 16)
    rows = []
    for v in range(min(vs), max(vs) + 1):
        row = []
        for u in range(min(us), max(us) + 1):
            word = struct.unpack_from('<H', im['pix'], 2 * ((v + py - im['y']) * im['w'] + (u // 4 + px - im['x'])))[0]
            row.append(color(palette[word >> 4 * (u & 3) & 15]))
        rows.append(row)
    return bmp(rows)
