"""The TM1 cars' team colors: which parts of each body texture take the team's color in team games.

The game recolors palette entries of a mod car's first picture, its body (mod.ini's team_paint). A palette entry is used
all over a texture, so the paint and the parts that keep their colors (lights, glass, chrome, tires) first get entries
of their own here: the picture looks the same, and the paint is a list of entries.

The rules are this project's own: hue, saturation, and brightness windows in rectangles of the texture."""
import colorsys
import struct

ALL = (0, 0, 999, 999)
# ident: (strength %, brightness %, lift %, paint rules, keep rules); a rule: (hue from, to, saturation from, to, brightness from,
# to, rectangle x0, y0, x1, y1). A pixel is paint when a paint rule takes it and no keep rule does.
RULES = {
    # the red body; its orange and white lights, the glass, and the engine's parts keep theirs
    'crimson-fury': (60, 115, 0, [(335, 22, .50, 1, .06, 1, ALL)], []),
    # the big panels (the sides, the hood, the roof, the visor, and the sleeper's back), brightened from black; the chrome,
    # the glass, the engine, the lights, and the wheels keep theirs
    'darkside': (85, 100, 30, [(0, 360, 0, 1, 0, .30, (28, 64, 86, 113)), (0, 360, 0, 1, 0, .30, (86, 0, 128, 62)),
                              (0, 360, 0, 1, 0, .30, (41, 2, 79, 13)), (0, 360, 0, 1, 0, .62, (3, 0, 37, 11))],
                 [(335, 20, .50, 1, .10, 1, ALL), (0, 360, 0, 1, 0, 1, (54, 78, 75, 94)), (0, 360, 0, 1, 0, 1, (31, 108, 52, 128))]),
    # the sand camouflage; the snake, the frame, the shocks, and the wheels keep theirs
    'pit-viper': (60, 100, 0, [(12, 62, .07, 1, .18, 1, (32, 0, 128, 128))], [(0, 360, 0, 1, 0, 1, (32, 0, 66, 20))]),
    # the yellow paint; the checkers, the lights, and the wheels keep theirs
    'yellow-jacket': (60, 105, 0, [(30, 68, .35, 1, .08, 1, ALL)], [(0, 360, 0, 1, 0, 1, (100, 60, 128, 128))]),
    # the green paint (the bed too: characters.py gives it the body's picture); the wheel wells and the chassis keep theirs
    'hammerhead': (60, 170, 0, [(80, 165, .30, 1, .05, 1, ALL)],
                   [(0, 360, 0, 1, 0, .25, (8, 104, 33, 117)), (0, 360, 0, 1, 0, .25, (80, 104, 109, 117)),
                    (0, 360, 0, 1, 0, 1, (73, 56, 128, 68))]),
    # the armor; the red lights, the missiles' row, and the cabin window keep theirs
    'minion': (75, 190, 0, [(0, 360, 0, .55, .05, 1, (0, 12, 256, 128))], [(335, 25, .50, 1, .10, 1, ALL)]),
    # the fairings and the tank; the wheels, the chrome, the skulls, and the seat keep theirs
    'mr-grimm': (80, 180, 20, [(0, 360, 0, .60, .01, .22, (14, 0, 128, 18)), (0, 360, 0, .60, .01, .22, (37, 14, 93, 54)),
                              (0, 360, 0, .60, .01, .22, (27, 60, 128, 84))], [(5, 45, .35, 1, 0, 1, ALL)]),
    # the white panels, as TM2's Outlaw 2; the light bar and the lights keep theirs
    'outlaw': (85, 105, 0, [(0, 360, 0, .22, .30, 1, (40, 44, 100, 90)), (0, 360, 0, .22, .42, 1, (46, 92, 92, 120)),
                           (0, 360, 0, .22, .42, 1, (0, 90, 96, 102))], []),
    # the sheet metal, its rust spots, the doors, and the spoiler; the plates, the lights, the pipes, the wheels, and the
    # glass keep theirs
    'roadkill': (65, 150, 0, [(0, 360, 0, .50, .14, 1, (0, 14, 128, 34)), (0, 360, 0, .50, .14, 1, (0, 48, 64, 80)),
                              (0, 360, 0, .50, .14, 1, (64, 50, 128, 107)), (0, 360, 0, .50, .14, 1, (0, 88, 64, 128))],
                 [(0, 360, 0, 1, 0, 1, (0, 17, 8, 36)), (0, 360, 0, 1, 0, 1, (26, 16, 36, 21)), (0, 360, 0, 1, 0, 1, (115, 14, 128, 38)),
                  (0, 360, 0, 1, 0, 1, (23, 26, 37, 42)), (0, 360, 0, 1, 0, 1, (97, 26, 112, 42)), (0, 360, 0, 1, 0, 1, (80, 24, 91, 32)),
                  (0, 360, 0, 1, 0, 1, (8, 54, 56, 63)), (0, 360, 0, 1, 0, 1, (0, 74, 14, 78)), (0, 360, 0, 1, 0, 1, (49, 74, 64, 78)),
                  (0, 360, 0, 1, 0, 1, (64, 50, 79, 70)), (0, 360, 0, 1, 0, 1, (79, 53, 116, 71)), (0, 360, 0, 1, 0, 1, (75, 97, 92, 107)),
                  (0, 360, 0, 1, 0, 1, (17, 113, 24, 127)), (0, 360, 0, 1, 0, 1, (27, 116, 50, 126)), (0, 360, 0, 1, 0, 1, (0, 98, 5, 118)),
                  (0, 360, 0, 1, 0, 1, (49, 81, 63, 91))]),
    # the white body; the lights, the glass, and the wheels keep theirs
    'spectre': (75, 100, 0, [(0, 360, 0, .25, .25, 1, (0, 11, 128, 42)), (0, 360, 0, .25, .25, 1, (0, 48, 64, 74)),
                         (0, 360, 0, .25, .25, 1, (64, 50, 128, 108)), (0, 360, 0, .25, .25, 1, (0, 84, 64, 128))],
                [(0, 360, 0, 1, 0, 1, (25, 27, 39, 42)), (0, 360, 0, 1, 0, 1, (97, 27, 113, 42)),
                 (0, 360, 0, 1, 0, 1, (68, 52, 121, 71)), (0, 360, 0, 1, 0, 1, (14, 54, 52, 65))]),
    # the pink polka dots and the ice cream, as TM2's Sweet Tooth; his head keeps its colors
    'sweet-tooth': (70, 110, 0, [(325, 22, .18, 1, .30, 1, (0, 0, 128, 90))],
                    [(0, 360, 0, 1, 0, 1, (14, 4, 44, 22)), (0, 360, 0, 1, 0, 1, (10, 46, 34, 53))]),
    # the pink paint; the lights, the wood, and the chrome keep theirs
    'thumper': (60, 100, 0, [(270, 335, .20, 1, .12, 1, ALL)], []),
    # the olive paint, as TM2's Warthog; the missile, the lights, and the wheels keep theirs
    'warthog': (70, 175, 0, [(25, 115, .12, 1, .08, 1, ALL)],
                [(0, 360, 0, 1, 0, 1, (0, 97, 20, 128)), (0, 360, 0, 1, 0, 1, (64, 103, 110, 128)), (0, 360, 0, 1, 0, 1, (44, 0, 52, 64))]),
}


def _takes(rule, e, x, y):
    h0, h1, s0, s1, v0, v1, (x0, y0, x1, y1) = rule
    if not (x0 <= x < x1 and y0 <= y < y1) or not e & 0x7FFF:
        return False
    h, s, v = colorsys.rgb_to_hsv((e & 31) / 31, (e >> 5 & 31) / 31, (e >> 10 & 31) / 31)
    h *= 360
    return (h0 <= h <= h1 if h0 <= h1 else h >= h0 or h <= h1) and s0 <= s <= s1 and v0 <= v <= v1


def _distance(a, b):
    return sum((((a >> k) & 31) - ((b >> k) & 31)) ** 2 for k in (0, 5, 10)) + (9999 if (a ^ b) & 0x8000 else 0)


def apply(ident, tms):
    """(car.tms with the body's palette split into paint and the rest, mod.ini's lines); (tms, '') without rules"""
    if ident not in RULES:
        return tms, ''
    strength, bright, lift, paint, keep = RULES[ident]
    b = bytearray(tms)
    n = struct.unpack_from('<I', b, 12)[0]
    t = 4 * (4 + n + 1)
    flags, clen = struct.unpack_from('<II', b, t + 4)
    if flags & 15 != 9 or clen != 12 + 512:  # (8-bit, 256 colors)
        return tms, ''
    pal, px = t + 8 + 12, t + 8 + clen
    w, h = struct.unpack_from('<HH', b, px + 8)
    w *= 2
    px += 12
    colors = list(struct.unpack_from('<256H', b, pal))
    # each pixel as (color, paint or not), then the fewest colors merged until 255 and the see-through one are left
    count = {}
    kinds = []
    for y in range(h):
        for x in range(w):
            e = colors[b[px + y * w + x]]
            c = (e, any(_takes(r, e, x, y) for r in paint) and not any(_takes(r, e, x, y) for r in keep)) if e else None
            kinds.append(c)
            if c:
                count[c] = count.get(c, 0) + 1
    to = {}
    while len(count) > 255:
        c = min(count, key=lambda k: (count[k], k))
        near = min((k for k in count if k != c and k[1] == c[1]), key=lambda k: (_distance(k[0], c[0]), k))
        count[near] += count.pop(c)
        to[c] = near
    order = sorted(count, key=lambda k: (not k[1], k[0]))  # (the paint first: one range in mod.ini)
    index = {k: i + 1 for i, k in enumerate(order)}
    for i, c in enumerate(kinds):
        while c in to:
            c = to[c]
        b[px + i] = index[c] if c else 0
    struct.pack_into('<256H', b, pal, *([0] + [k[0] for k in order] + [0] * (255 - len(order))))
    painted = sum(k[1] for k in order)
    if not painted:
        return tms, ''
    return bytes(b), ('; the body colors that take the team\'s color in team games, how strongly, and how bright (percent)\n'
                      'team_paint = 1-%d\nteam_strength = %d\nteam_brightness = %d\nteam_lift = %d\n' % (painted, strength, bright, lift))
