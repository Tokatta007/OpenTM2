"""Pictures and sounds from the TM1 disc for OpenTM2 mods: TIM pictures to BMP files (scaled and cropped) and a VAB
program to a WAV file. Standard library only; the TIM reading is tools/disc/tim.py's."""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'disc'))
import tim  # noqa: E402


# ---- pictures: (width, height, rows of (r, g, b)) ----

def tim_picture(data, palette=0):
    t, _ = tim.parse(data)
    px = t.rgba(palette)
    w, h = t.width, t.height
    rows = [[tuple(px[4 * (y * w + x):4 * (y * w + x) + 3]) for x in range(w)] for y in range(h)]
    # a lone see-through pixel (color 0) inside a picture: its neighbors' color, not a black speck
    for y in range(h):
        for x in range(w):
            if px[4 * (y * w + x) + 3]:
                continue
            near = [rows[j][i] for j in range(max(0, y - 1), min(h, y + 2)) for i in range(max(0, x - 1), min(w, x + 2))
                    if px[4 * (j * w + i) + 3]]
            if len(near) >= 5:
                rows[y][x] = tuple(sum(c[k] for c in near) // len(near) for k in range(3))
    return w, h, rows


def crop(pic, x, y, w, h):
    return w, h, [row[x:x + w] for row in pic[2][y:y + h]]


def cover(pic, w, h, inset=0):
    """the middle of the picture in the shape w x h (the sides or the top and bottom cut), after `inset` pixels off
    each edge"""
    pw, ph = pic[0] - 2 * inset, pic[1] - 2 * inset
    if pw * h > ph * w:  # wider than wanted: cut the sides
        cw, ch = ph * w // h, ph
    else:
        cw, ch = pw, pw * h // w
    return crop(pic, inset + (pw - cw) // 2, inset + (ph - ch) // 2, cw, ch)


def scale(pic, w, h):
    """bilinear"""
    sw, sh, src = pic
    out = []
    for y in range(h):
        fy = max(0.0, min(sh - 1.0, (y + 0.5) * sh / h - 0.5))
        y0 = int(fy)
        y1, ty = min(y0 + 1, sh - 1), fy - y0
        row = []
        for x in range(w):
            fx = max(0.0, min(sw - 1.0, (x + 0.5) * sw / w - 0.5))
            x0 = int(fx)
            x1, tx = min(x0 + 1, sw - 1), fx - x0
            a, b, c, d = src[y0][x0], src[y0][x1], src[y1][x0], src[y1][x1]
            row.append(tuple(int(round((a[i] * (1 - tx) + b[i] * tx) * (1 - ty) + (c[i] * (1 - tx) + d[i] * tx) * ty))
                             for i in range(3)))
        out.append(row)
    return w, h, out


def bmp(pic):
    """a 24-bit bottom-up BMP"""
    w, h, rows = pic
    stride = (w * 3 + 3) & ~3
    body = bytearray()
    for row in reversed(rows):
        line = bytearray()
        for r, g, b in row:
            line += bytes((b, g, r))
        body += line + bytes(stride - len(line))
    head = struct.pack('<2sIHHI', b'BM', 54 + len(body), 0, 0, 54)
    info = struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(body), 2835, 2835, 0, 0)
    return head + info + bytes(body)


# ---- text ----

def ending_text(data):
    """UATEXT/CARENDnn.TXT: a first line with the number of lines ("56 L"; the
    credits, centered, "158 C"), then the lines as they roll up"""
    lines = [l.rstrip() for l in data.decode('ascii', 'replace').replace('\r', '').split('\n')]
    if lines and lines[0].split()[1:] in (['L'], ['C']):
        lines = lines[1:]
    # TM1's marks: "@S" alone, where its scene changes to the car driving off (a blank line here); in the credits, its
    # font's (R) and (C) as "<." and "@"
    lines = ['' if l.strip() == '@S' else l.replace('<.', '').replace(' @', ' (c) ') for l in lines]
    while lines and not lines[0]:
        lines.pop(0)
    while lines and not lines[-1]:
        lines.pop()
    return '\n'.join(lines) + '\n'


# ---- sound: a VAB program ("pBAV") to a WAV ----

FILTERS = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))


def adpcm(data):
    """PS-X ADPCM to 16-bit samples; stops at the end flag, a loop is played once"""
    out, s1, s2 = [], 0, 0
    for o in range(0, len(data) - 15, 16):
        shift, f = data[o] & 15, min(data[o] >> 4, 4)
        f0, f1 = FILTERS[f]
        for b in data[o + 2:o + 16]:
            for nib in (b & 15, b >> 4):
                v = (nib << 12) & 0xFFFF
                v = (v - 0x10000 if v & 0x8000 else v) >> shift
                v += (s1 * f0 + s2 * f1 + 32) // 64
                v = max(-32768, min(32767, v))
                out.append(v)
                s2, s1 = s1, v
        if data[o + 1] & 1:
            break
    return out


def vab_program(vab, program, note=60, rate=22050, seconds=6.0, louder=0.0):
    """the program's tones for `note` mixed into one mono 16-bit WAV (the tones' pitch, volume and the program's
    volume), at most `seconds` long; `louder`: dB more, its peaks rounded off rather than clipped"""
    if vab[:4] != b'pBAV':
        raise ValueError('not a VAB')
    ps, _ts, vs = struct.unpack_from('<HHH', vab, 0x12)
    progs = [i for i in range(128) if vab[0x20 + 16 * i]]
    if program not in progs:
        raise ValueError(f'VAB program {program} is empty')
    tone_base = 0x20 + 128 * 16
    sizes = struct.unpack_from('<256H', vab, tone_base + ps * 512)
    body = tone_base + ps * 512 + 512
    starts, at = {}, body
    for v in range(vs + 1):
        starts[v] = at
        at += sizes[v] * 8
    pvol = vab[0x20 + 16 * program + 1]
    k = progs.index(program)
    tones = []
    for t in range(vab[0x20 + 16 * program]):
        o = tone_base + 512 * k + 32 * t
        _pr, _mode, vol, _pan, center, shift, lo, hi = vab[o:o + 8]
        vag = struct.unpack_from('<h', vab, o + 22)[0]
        if 0 < vag <= vs:
            tones.append((lo <= note <= hi, vol, center, shift, vag))
    if any(t[0] for t in tones):
        tones = [t for t in tones if t[0]]
    n = int(rate * seconds)
    mix = [0.0] * n
    longest = 0
    for _, vol, center, shift, vag in tones:
        src = adpcm(vab[starts[vag]:starts[vag] + sizes[vag] * 8])
        step = 44100 * 2 ** ((note - center - shift / 128) / 12) / rate
        gain = vol / 127 * pvol / 127
        i, pos = 0, 0.0
        while i < n and pos < len(src) - 1:
            j = int(pos)
            mix[i] += (src[j] + (src[j + 1] - src[j]) * (pos - j)) * gain
            i += 1
            pos += step
        longest = max(longest, i)
    if louder:
        g, knee = 10 ** (louder / 20), 24000.0
        top = 32767.0 - knee
        for i in range(longest):
            v = mix[i] * g
            a = abs(v)
            if a > knee:
                v = math.copysign(knee + top * math.tanh((a - knee) / top), v)
            mix[i] = v
    pcm = struct.pack('<%dh' % longest, *(max(-32768, min(32767, int(v))) for v in mix[:longest]))
    return wav(pcm, rate)


def wav(pcm, rate):
    return (struct.pack('<4sI4s', b'RIFF', 36 + len(pcm), b'WAVE') +
            struct.pack('<4sIHHIIHH', b'fmt ', 16, 1, 1, rate, rate * 2, 2, 16) +
            struct.pack('<4sI', b'data', len(pcm)) + pcm)
