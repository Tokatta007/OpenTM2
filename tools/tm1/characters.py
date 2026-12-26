"""Twisted Metal 1's cars as OpenTM2 mods, made from the player's own discs.

    python -I tools/tm1/characters.py <TM1 disc> <mods folder> [--tm2 <TM2 disc>] [--only ID,ID...]

<TM1 disc>: .zip, .bin or .cue. <mods folder>: the game's mods folder (it gets skins\\tm1-* and characters\\tm1-*).
--tm2: the TM2 disc image (.cue or .bin); by default the disc named in the game's OpenTM2.ini next to the mods folder.
The TM2 disc is needed because each TM1 model goes into the TM2 car's own file (its turbo flames, special weapon
models, hit box and freeze model kept: car_model.py).

Made:
- 9 skins (a new look for a TM2 car): Sweet Tooth, Outlaw 2, Thumper, Warthog, Mr. Grimm, Spectre, Hammerhead,
  Roadkill and Minion, with TM1's model and textures and, but for Minion (TM1 has no picture of him), its car
  picture (plate.bmp), driver (portrait_1/2.bmp) and story screen (carinfo.bmp). A skin has no sound of its own
  but the scream.
- 4 characters (a new driver on a TM2 car): Yellow Jacket, Darkside, Crimson Fury and Pit Viper, with the same
  pictures and TM1's special-weapon sound (special.wav), and TM1's own stats for them (read from the TM1 program by
  tm1_exe.py). Their special is a PLACEHOLDER (marked in each mod.ini): TM1's own specials are not in TM2.

What is converted stays on this computer: never share it (it is the TM1 disc's art and sound).
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import car_model  # noqa: E402
import cockpits  # noqa: E402
import media  # noqa: E402
import team_paint  # noqa: E402
import tm1_disc  # noqa: E402
import tm1_exe  # noqa: E402

TM2_CODE = {'Hammerhead': 'HH', 'Outlaw 2': 'OT', 'Warthog': 'WH', 'Mr. Grimm': 'MG', 'Thumper': 'TH',
            'Spectre': 'SP', 'Roadkill': 'RK', 'Sweet Tooth': 'ST', 'Minion': 'MN', 'Grasshopper': 'PV'}

# TM1 car kinds (UADMD level files) and pictures: UATIM\<card> (128 x 64, the car), UABIOS\SCNDB<nn> (the story
# screen), UADMD\CARS.TMS picture <portrait> (the driver), UACORE.VAB program <sound> (its special's launch)
SKINS = [
    # id, name, TM2 car, TM1 kind, level, card, bio, portrait
    ('sweet-tooth', 'Sweet Tooth TM1', 'Sweet Tooth', 10, 'WH1', 'ICE_CARD', 1, 0),
    ('outlaw', 'Outlaw TM1', 'Outlaw 2', 50, 'WH1', 'COP_CARD', 4, 2),
    ('thumper', 'Thumper TM1', 'Thumper', 100, 'WH1', 'LOWRIDER', 5, 7),
    ('warthog', 'Warthog TM1', 'Warthog', 70, 'WH1', 'HUMVEE_C', 8, 5),
    ('mr-grimm', 'Mr. Grimm TM1', 'Mr. Grimm', 80, 'WH1', 'HARLEY_C', 9, 4),
    ('spectre', 'Spectre TM1', 'Spectre', 110, 'WH1', 'VETTE_CA', 10, 11),
    ('hammerhead', 'Hammerhead TM1', 'Hammerhead', 40, 'WH1', 'MONSTERT', 11, 9),
    ('roadkill', 'Roadkill TM1', 'Roadkill', 120, 'WH1', 'MADMAX_C', 12, 8),
    ('minion', 'Minion TM1', 'Minion', 130, 'ROOF1', None, None, None),
]
CHARACTERS = [
    # id, name, base (PLACEHOLDER), TM1 kind, level, card, bio, portrait, sound, scream, special (PLACEHOLDER), TM1's
    ('yellow-jacket', 'Yellow Jacket', 'Roadkill', 20, 'WH1', 'CAB_CARD', 2, 1, 43, 'male', 'molotov',
     'Molotov Cocktails'),
    ('darkside', 'Darkside', 'Sweet Tooth', 30, 'WH1', 'SEMI_CAR', 3, 10, 40, 'male', 'overdrive', 'Death Blast (a fire beam)'),
    ('crimson-fury', 'Crimson Fury', 'Spectre', 60, 'WH1', 'LAMBO_CA', 6, 6, 42, 'male', 'fire_missile',
     'Crimson Blade (a laser)'),
    ('pit-viper', 'Pit Viper', 'Grasshopper', 90, 'WH1', 'DUNEB_CA', 7, 3, 46, 'female', 'venom',
     'Sizzle (green acid)'),
]
# the specials (drafts, the user's designs 2026-12-11): Darkside's overdrive (the port's: a second at twice his turbo's
# top speed, reached in a quarter of it, with twice his mass; his first ram uses it up, counts as a side hit from any angle, up to 1.2 times by his speed and the car's weight, and knocks the car away; 35 s to recharge), Pit Viper's venom (the port's: a lightly homing shot of 3, then 5 s at 60% of top speed
# and 3 damage a second), Crimson Fury's laser a straight, very fast shot of 18 (1800 a frame; 21 and 900 until the user's 2026-12-18)
# drawn as a beam (BEAMS), Yellow Jacket's molotov (the port's: a napalm whose
# fire reaches 1.5 times as far (it looks twice as wide) and burns on the ground twice as long, with a blast of 15 that
# pushes cars away; its homing between a napalm's, 7 at speed 30, and the Mega Napalm's, 50 at 75: the user's 2026-12-16;
# toned down 2026-12-17, below)
SPECIAL_NUMBERS = {'crimson-fury': {'special_damage': 18, 'special_speed': 150, 'special_life': 240, 'special_turn': 1,
                                    'special_steps': 12,  # (twice again, "laser fast": the user's 2026-12-18)
                                    'special_trail': '0, 0, 0'},
                   # (the user's 2026-12-17, too strong: its fire's spread 150 -> 130, its blast 15 -> 10 and push 600 -> 450;
                   # its homing a quarter of the way from a napalm's to the Mega Napalm's, not half: 20 -> 18, 50 -> 41; its turning 18 -> 14: 2026-12-19)
                   'yellow-jacket': {'special_damage': 15, 'special_blast_damage': 10, 'special_fire_radius': 130, 'special_fire_time': 200,
                                     'special_push': 450, 'special_turn': 14, 'special_speed': 41},
                   'pit-viper': {'special_damage': 3, 'special_speed': 100, 'special_turn': 4, 'special_slow': 40,
                                 'special_slow_time': 100, 'special_poison': 3},
                   'darkside': {'special_boost_time': 20, 'special_boost_ramp': 25, 'special_boost_fade': 25,
                                'special_boost_one_ram': 1, 'special_boost_mass': 200, 'special_boost_speed': 180,
                                'special_boost_ram': 120, 'special_push': 900, 'special_recharge': 700,
                                'flame_left_damaged': 22}}  # (his damaged truck's left stack is broken off)

# TM1's own shots for the specials (the level file's sprite nodes, one picture a frame: Pit Viper's Sizzle, a green
# splat, and Yellow Jacket's molotov, a burning bottle), drawn in place of the TM2 shot's model; their size there
SHOTS = {'pit-viper': (309, 2.0), 'yellow-jacket': (302, 2.0)}
# Crimson Fury's laser (the user's design: one long straight beam): half its width
BEAMS = {'crimson-fury': 9}
# their dots on the radar (the user's 2026-12-11): Darkside black (a dark gray, seen on the map), Crimson Fury red,
# Yellow Jacket yellow, Pit Viper green
RADAR = {'darkside': (40, 40, 40), 'crimson-fury': (255, 30, 30), 'yellow-jacket': (255, 230, 0), 'pit-viper': (40, 255, 40)}
# the venom's poisoned look (the user's 2026-12-11): the freeze's ice block, green, held at an early frame of its forming
ICE = {'pit-viper': 6}  # (frame 4 too small, 9 a big cube: between, the user's 2026-12-17)
# the turbo flames' places moved (x out, y forward, z up; the user's 2026-12-11 photos): Pit Viper's down to her engine,
# Yellow Jacket's back out of his bumper; Darkside's point up out of his stacks, with a red copy for his overdrive
FLAMES_SHIFT = {'pit-viper': (3, -4, -9), 'yellow-jacket': (0, -16, 0)}  # (Pit Viper's at the middle of her pipes' tips: the user's 2026-12-18)
FLAMES_RED_UP = {'darkside'}
# turbo flames pointing up, leaned (out to each its own side, back) by these degrees (a V: Pit Viper's up and out along
# her two rows of exhaust pipes, from (+-5, -19, 14) to their tips at (+-10, -23, 23), in one line with them; the user's
# 2026-12-18)
FLAMES_V = {'pit-viper': (29, 20)}
# turbo flames (the user's 2026-12-11): Yellow Jacket's straight back as Crimson Fury's (Spectre's, not his base
# Roadkill's, which point out of its sides); Darkside's out of the tops of his two stacks (x out, y forward, z up)
FLAMES_FROM = {'yellow-jacket': 'Spectre'}
# (Darkside's stacks' tops: x +-36, y -18, z 99, but the pipe's picture is off to one side of its polygons, mirrored
# left to right, and the flame's a little right of its own: each flame measured onto its own pipe, the user's 2026-12-18)
FLAMES_AT = {'darkside': (33, -21, 100, -38, -16)}
# skins (the user's 2026-12-11): Mr. Grimm TM1 as wide as it is long (TM2 Mr. Grimm is wider for his skull box, x 13..31)
# and on the car's middle, so its two gun pods (x +-20) are at the machine gun's muzzles (x +-13, mirrored each shot);
# his two flames (TM2's x -15 and -5, left of TM2's bike) moved to either side of its rear wheel
SKIN_MIDDLE = {'mr-grimm': 0}
# each skin's special sound: the UACORE.VAB program TM1 plays as the car fires its special (its sound id's program, in
# TM1's id-to-program table in its program, 6 bytes an id; the ids from the TM1 decompilation's UA_SOUND.c, Minion's
# the boss car's)
SKIN_SOUNDS = {'sweet-tooth': 41, 'outlaw': 39, 'thumper': 49, 'warthog': 48, 'mr-grimm': 47, 'spectre': 50,
               'hammerhead': 45, 'roadkill': 44, 'minion': 56}
# dB louder: quiet beside the others in car select (the user's 2026-12-17)
SKIN_SOUNDS_LOUDER = {'warthog': 4.0, 'thumper': 4.0, 'spectre': 6.0}
SKIN_FLAMES_MOVE = {'mr-grimm': (10, 0, 0)}
# Minion TM1 not raised to TM2 Minion's lowest point: its own lowest is 9 under its wheels, and raised it stood 9 over
# the floor, high and big on car select (the user's 2026-12-14)
SKIN_KEEP_HEIGHT = {'minion'}

# the base cars' track width, front and rear axle, and roof height (the decomp's docs/CAR_STATS.md)
BASE_SIZE = {'Hammerhead': (86, 64, 76, 33), 'Outlaw 2': (52, 58, 62, 32), 'Thumper': (52, 59, 75, 32), 'Spectre': (52, 48, 62, 32),
             'Roadkill': (52, 52, 64, 32), 'Grasshopper': (73, 41, 54, 32), 'Sweet Tooth': (66, 56, 33, 44)}
# the base cars, the TM2 car nearest each in TM1's stats (it gives the turning and roll-over TM1 has no number for):
# Yellow Jacket ~ Roadkill, Darkside ~ Sweet Tooth (Hammerhead's base would let him drive over cars), Crimson Fury ~
# Spectre, Pit Viper ~ Grasshopper
# stats set by hand after a side-by-side with the base cars (the rest are TM1's own): Crimson Fury's health between
# Twister (75) and Spectre (90); Pit Viper with Grasshopper's mass and steering; Yellow Jacket closer to Roadkill;
# Darkside lighter and less nimble than TM1 makes him; Pit Viper's slide speed Grasshopper's and 100 health (she slid
# too much: the user's TM1 playtest 4, 2026-12-18)
SET = {'crimson-fury': {'hp': 85},
       'pit-viper': {'ms': 15, 'sr': 5, 'sl': 90, 'hp': 100, 'br': 4},
       'yellow-jacket': {'hp': 100, 'ac': 6, 'ms': 28, 'sl': 75},
       'darkside': {'hp': 125, 'ms': 40, 'br': 3, 'sr': 4}}


def uid(ident):
    """the same uid every time and on every PC (a remade mod is the same mod for profiles and online): its number"""
    return tm1_disc.mod_uid('tm1-' + ident)


def tm2_disc_of(mods):
    ini = os.path.join(os.path.dirname(os.path.abspath(mods)), 'OpenTM2.ini')
    if os.path.exists(ini):
        for line in open(ini, encoding='utf-8', errors='replace'):
            if line.split('=')[0].strip() == 'disc':
                return line.split('=', 1)[1].strip()
    return None


class Source:
    def __init__(self, tm1, tm2):
        self.t1, self.t2 = tm1_disc.Disc(tm1), tm1_disc.Disc(tm2)
        self.t1.require_usa()
        self.cache = {}

    def tm1(self, path):
        if path not in self.cache:
            self.cache[path] = self.t1.find(path)
        return self.cache[path]

    def stats(self):
        if 'stats' not in self.cache:
            self.cache['stats'] = tm1_exe.Tm1Exe(self.t1).car_stats()
        return self.cache['stats']

    def portraits(self):
        """CARS.TMS's first 12 pictures: the drivers, 64 x 90"""
        if 'portraits' not in self.cache:
            d = self.tm1('UADMD/CARS.TMS')
            pics = [media.tim_picture(d[off:]) for off, _ in media.tim.scan(d)][:12]
            self.cache['portraits'] = pics
        return self.cache['portraits']


def pictures(src, out, card, bio, portrait):
    plate = media.tim_picture(src.tm1('UATIM/%s.TIM' % card))
    write(out, 'plate.bmp', media.bmp(media.scale(media.cover(plate, 128, 64), 256, 128)))
    face = media.cover(src.portraits()[portrait], 64, 128, inset=2)  # (the edges hold stray pixels)
    face = media.bmp(media.scale(face, 128, 256))
    write(out, 'portrait_1.bmp', face)
    write(out, 'portrait_2.bmp', face)
    story = media.tim_picture(src.tm1('UABIOS/SCNDB%02d.TIM' % bio))
    write(out, 'carinfo.bmp', media.bmp(media.scale(story, 640, 480)))
    # its ending, TM1's text over Calypso's picture: after a Versus Tournament (a character's, after the game's
    # tournament too). TM1's own tournament has its copy (tournament.py).
    write(out, 'ending.txt', media.ending_text(src.tm1('UATEXT/CAREND%02d.TXT' % bio)).encode('ascii', 'replace'))
    write(out, 'ending.bmp', media.bmp(media.scale(media.tim_picture(src.tm1('UASCREEN/SCRNCALY.TIM')), 320, 240)))


def cockpit(src, out, kind):
    """its first person view's cockpit and wheel; its line for mod.ini"""
    c = cockpits.cockpit(src.tm1, kind)
    if not c:
        return ''
    write(out, 'cockpit.bmp', c[0])
    write(out, 'wheel.bmp', c[1])
    old = os.path.join(out, 'hole.bmp')  # (TM1's bullet holes are a texture pack now: textures.py)
    if os.path.exists(old):
        os.remove(old)
    return 'wheel_at = %d, %d\n' % c[2]


def model(src, out, car, kind, level, key_base, fit=False, shot=None, flames_from=None, flames_at=None, ice=None,
          flames_shift=None, flames_red_up=False, fit_middle=None, flames_move=None, beam=None, flat_green=None,
          keep_height=False, flames_v=None):
    code = TM2_CODE[car]
    if flames_from:
        f = TM2_CODE[flames_from]
        flames_from = (src.t2.find('DMD/%s.DMD' % f), src.t2.find('TMS/%s.TMS' % f))
    tm2_dmd, tm2_tms = src.t2.find('DMD/%s.DMD' % code), src.t2.find('TMS/%s.TMS' % code)
    if ice is not None:  # (the freeze's ice: Holland's arena file, as every arena's)
        ice = (src.t2.find('DMD/DEN.DMD'), src.t2.find('TMS/DEN.TMS'), ice)
    r = car_model.Tm2Reader(tm2_dmd)
    dmd, tms, notes = car_model.build_car(tm2_dmd, tm2_tms, src.tm1('UADMD/%s.DMD' % level),
                                          src.tm1('UADMD/%s.TMS' % level), kind, r.roots[0].id // 16, key_base,
                                          fit=fit, shot=shot and shot[0], shot_size=shot[1] if shot else 1.0,
                                          flames_from=flames_from, flames_at=flames_at, ice=ice,
                                          flames_shift=flames_shift, flames_red_up=flames_red_up, fit_middle=fit_middle,
                                          flames_move=flames_move, beam=beam, flat_green=flat_green, keep_height=keep_height,
                                          flames_v=flames_v)
    write(out, 'car.dmd', dmd)
    tms, notes['team_paint'] = team_paint.apply(os.path.basename(out)[4:], tms)  # (tm1-...)
    write(out, 'car.tms', tms)
    return notes


def write(folder, name, data):
    with open(os.path.join(folder, name), 'wb') as f:
        f.write(data)


def ini(path, text):
    with open(path, 'w', encoding='utf-8', newline='') as f:
        f.write(text)


HEAD = """; Made by tools/tm1/characters.py from your own Twisted Metal 1 disc. Keep it on this computer: it is TM1's
; art{sound}, not yours or OpenTM2's to share.
[mod]
id = {id}
uid = {uid}
name = {name}
kind = {kind}
version = 1.0
author = SingleTrac (Twisted Metal 1), converted
game_version = 1
requires =
"""

# the plain green polygons that take the body picture's green, at this place in it (the team's color reaches them)
SKIN_FLAT_GREEN = {'hammerhead': (20, 50)}


def make_skin(src, mods, s):
    ident, name, car, kind, level, card, bio, portrait = s
    out = os.path.join(mods, 'skins', 'tm1-' + ident)
    os.makedirs(out, exist_ok=True)
    notes = model(src, out, car, kind, level, 0x54000000 | (kind << 16), fit=True, fit_middle=SKIN_MIDDLE.get(ident),
                  flames_move=SKIN_FLAMES_MOVE.get(ident), flat_green=SKIN_FLAT_GREEN.get(ident),
                  keep_height=ident in SKIN_KEEP_HEIGHT)
    if card:
        pictures(src, out, card, bio, portrait)
    if ident in SKIN_SOUNDS:  # its own special sound, TM1's (the user's 2026-12-14: Warthog TM1 played TM2's)
        write(out, 'special.wav', media.vab_program(src.tm1('SND/UACORE.VAB'), SKIN_SOUNDS[ident],
                                                    louder=SKIN_SOUNDS_LOUDER.get(ident, 0.0)))
    text = HEAD.format(id='tm1-' + ident, uid=uid(ident), name=name, kind='skin', sound=' and sound' if ident in SKIN_SOUNDS else '')
    text += '\n[skin]\ncar = %s\n' % car
    if ident != 'minion':
        text += 'scream = male\n'
    text += cockpit(src, out, kind)
    text += notes.pop('team_paint')
    ini(os.path.join(out, 'mod.ini'), text)
    return out, notes


def make_character(src, mods, c):
    ident, name, base, kind, level, card, bio, portrait, sound, scream, special, tm1_special = c
    out = os.path.join(mods, 'characters', 'tm1-' + ident)
    os.makedirs(out, exist_ok=True)
    notes = model(src, out, base, kind, level, 0x54000000 | (kind << 16), shot=SHOTS.get(ident),
                  flames_from=FLAMES_FROM.get(ident), flames_at=FLAMES_AT.get(ident), ice=ICE.get(ident),
                  flames_shift=FLAMES_SHIFT.get(ident), flames_red_up=ident in FLAMES_RED_UP,
                  beam=BEAMS.get(ident), flames_v=FLAMES_V.get(ident))
    pictures(src, out, card, bio, portrait)
    write(out, 'special.wav', media.vab_program(src.tm1('SND/UACORE.VAB'), sound))
    text = HEAD.format(id='tm1-' + ident, uid=uid(ident), name=name, kind='character', sound=' and sound')
    text += """
[character]
; the base car: its handling where TM1 has no number (turning, roll-over) and its AI.
base = {base}
; {note}
special = {special}
scream = {scream}
""".format(base=base, special=special, scream=scream,
           note=("TM1's special, %s, is not in TM2: OpenTM2's own special in its place (a draft; special.wav is TM1's "
                 "own sound)." if special in ('overdrive', 'venom', 'molotov') or ident in BEAMS else
                 "PLACEHOLDER: TM1's special, %s, is not in TM2; this one stands in for it (special.wav is TM1's own "
                 "sound).") % tm1_special)
    text += ''.join('%s = %s\n' % kv for kv in SPECIAL_NUMBERS.get(ident, {}).items())
    if ident in RADAR:
        text += 'radar_color = %d, %d, %d\n' % RADAR[ident]
    text += cockpit(src, out, kind)
    text += notes.pop('team_paint')
    if ident == 'darkside':
        # (a long truck: near his own size, a little higher so his front stays off the portraits; at 155, small, the
        # user's 2026-12-18)
        text += 'carsel_far = 112\ncarsel_up = 14\n'
        # (one Darkside from two packs: a TM3 Darkside names the same driver, so car select shows one Darkside and
        # Select switches between the looks; the game ignores this line until drivers are built)
        text += 'driver = darkside\n'
    if notes.get('carsel_middle'):
        text += ('; car select: how far its middle is from its base car\'s, along its length (it spins about its own)\n'
                 'carsel_middle = %d\n' % notes['carsel_middle'])
    # TM1's own numbers for this car (its program, tm1_exe.py). Most have the same scale in both games (the 9 cars
    # in both have nearly the same top speed, acceleration, slide speed, steering, size and ride height); health,
    # mass and brakes are scaled as TM2 changed them on those 9 cars.
    st = src.stats()[kind]
    clamp = lambda v, lo, hi: max(lo, min(hi, int(round(v))))  # noqa: E731
    _, _, h1, = notes['tm1_size']
    roof = clamp(BASE_SIZE[base][3] * h1 / notes['tm2_size'][2], 24, 110)
    text += """; TM1's own stats for this car (scaled to TM2 where the two games differ).
top_speed = {ts}
acceleration = {ac}
slide_speed = {sl}
steering = {sr}
brakes = {br}
armor = {hp}
mass = {ms}
track_width = {tw}
front_axle = {fa}
rear_axle = {ra}
ride_height = {rh}
; the roof: the base car's, scaled to the TM1 model
roof_height = {rf}

[ai]
patience = {pt}
""".format(**dict(dict(
        ts=clamp(st['top_speed'], 80, 150), ac=clamp(st['acceleration'], 3, 12),
        sl=clamp(st['slide_speed'], 20, 150), sr=clamp(st['steering'], 2, 9),
        br=clamp(st['brakes'] * 0.78, 1, 5), hp=clamp(st['health'] * 0.9, 50, 300),
        ms=clamp(st['mass'] * 0.64, 5, 90), tw=clamp(st['track_width'], 40, 180),
        fa=clamp(st['front_axle'], 30, 230), ra=clamp(-st['rear_axle'], 30, 280),
        rh=clamp(st['ride_height'], 8, 120), rf=roof, pt=clamp(st['patience'], 10, 200)), **SET.get(ident, {})))
    ini(os.path.join(out, 'mod.ini'), text)
    return out, notes


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('tm1', help='the Twisted Metal 1 disc (.zip, .bin or .cue)')
    ap.add_argument('mods', help="the game's mods folder")
    ap.add_argument('--tm2', help='the Twisted Metal 2 disc (default: the one in OpenTM2.ini next to the mods folder)')
    ap.add_argument('--only', help='only these ids, comma-separated (e.g. sweet-tooth,darkside)')
    a = ap.parse_args()
    tm2 = a.tm2 or tm2_disc_of(a.mods)
    if not tm2:
        sys.exit('No TM2 disc: give --tm2 (no OpenTM2.ini with a disc line next to the mods folder)')
    only = set(a.only.split(',')) if a.only else None
    src = Source(a.tm1, tm2)
    failed = 0
    for s in SKINS:
        if only is None or s[0] in only:
            try:
                out, notes = make_skin(src, a.mods, s)
                print('skin %-16s %s' % (s[0], notes))
            except (ValueError, KeyError, struct.error) as e:
                failed += 1
                print('skin %-16s FAILED: %s' % (s[0], e))
    for c in CHARACTERS:
        if only is None or c[0] in only:
            try:
                out, notes = make_character(src, a.mods, c)
                print('character %-11s %s' % (c[0], notes))
            except (ValueError, KeyError, struct.error) as e:
                failed += 1
                print('character %-11s FAILED: %s' % (c[0], e))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
