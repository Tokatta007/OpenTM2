"""Dark Tooth's pictures (car select portraits and line-up card, by Gibbers): assets/art/dark_tooth_*.png.

Their flames, and the card's frame and background, are the game's own, so those pixels do not ship: each is (0, 255, n),
the same place in picture n of the player's own sheet (ui/portraits.bmp, ui/plates.bmp), filled in by ui/options.c
(dark_tooth_art) when the game starts.

    python tools/art/dark_tooth_art.py UI_FOLDER PORTRAIT_1.png PORTRAIT_2.png CARD.png"""
import struct
import sys
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parents[2] / 'assets' / 'art'
NEAR = 24  # (the pictures were saved a little brighter than the sheets)


def png_read(path):
    """an 8-bit RGB or RGBA PNG, not interlaced: (width, height, [(r, g, b)])"""
    d, at, idat = Path(path).read_bytes(), 8, b''
    while at < len(d):
        n, kind = struct.unpack_from('>I4s', d, at)
        if kind == b'IHDR':
            w, h, bits, color, _, _, lace = struct.unpack_from('>IIBBBBB', d, at + 8)
        elif kind == b'IDAT':
            idat += d[at + 8:at + 8 + n]
        at += 12 + n
    if bits != 8 or color not in (2, 6) or lace:
        sys.exit('%s: save it as a normal 24-bit PNG' % path)
    ch = 3 if color == 2 else 4
    raw, prev, out = zlib.decompress(idat), bytearray(w * ch), []
    for y in range(h):
        f, line = raw[y * (w * ch + 1)], bytearray(raw[y * (w * ch + 1) + 1:(y + 1) * (w * ch + 1)])
        for i in range(w * ch):
            a, b, c = line[i - ch] if i >= ch else 0, prev[i], prev[i - ch] if i >= ch else 0
            pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
            line[i] = line[i] + (0, a, b, (a + b) // 2, a if pa <= pb and pa <= pc else b if pb <= pc else c)[f] & 255
        prev = line
        out += [tuple(line[x * ch:x * ch + 3]) for x in range(w)]
    return w, h, out


def png_write(path, w, h, px):
    raw = b''.join(b'\0' + b''.join(bytes(p) for p in px[y * w:(y + 1) * w]) for y in range(h))

    def part(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    Path(path).write_bytes(b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                           part(b'IDAT', zlib.compress(raw, 9)) + part(b'IEND', b''))


def bmp_read(path):
    d = Path(path).read_bytes()
    o, (w, h) = struct.unpack_from('<I', d, 10)[0], struct.unpack_from('<ii', d, 18)
    stride, rows = w * 3 + 3 & ~3, abs(h)

    def at(x, y):
        q = o + (rows - 1 - y if h > 0 else y) * stride + x * 3
        return d[q + 2], d[q + 1], d[q]
    return w, rows, at


def solid(near, w, h, x, y):
    """nearly all of the 5 x 5 pixels around are near too"""
    k = [near[v * w + u] for v in range(max(0, y - 2), min(h, y + 3)) for u in range(max(0, x - 2), min(w, x + 3))]
    return sum(k) >= .8 * len(k)


def make(src, sheet, name, top=0):  # (top: the rows above it all Gibbers's)
    w, h, px = png_read(src)
    sw, sh, at = bmp_read(sheet)
    if sh != h or sw % w:
        sys.exit('%s is %d x %d: not the size of a picture in %s' % (src, w, h, sheet))
    near = [[max(p) > 24 and max(abs(a - b) for a, b in zip(p, at(n * w + i % w, i // w))) <= NEAR for i, p in enumerate(px)]
            for n in range(sw // w)]
    count = [sum(k) for k in near]
    out, same = list(px), 0
    for i in range(w * h):
        x, y = i % w, i // w
        if y < top:
            continue
        # a picture whose pixels are near these all around, not one by chance: the one near in the most places
        best = [n for n in range(sw // w) if near[n][i] and solid(near[n], w, h, x, y)]
        if best:
            out[i], same = (0, 255, max(best, key=lambda n: count[n])), same + 1
    png_write(OUT / name, w, h, out)
    print('%s: %d of %d pixels from the player\'s own pictures' % (name, same, w * h))


if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    ui = Path(sys.argv[1])
    make(sys.argv[2], ui / 'portraits.bmp', 'dark_tooth_1.png', 50)
    make(sys.argv[3], ui / 'portraits.bmp', 'dark_tooth_2.png', 50)
    make(sys.argv[4], ui / 'plates.bmp', 'dark_tooth_card.png')
