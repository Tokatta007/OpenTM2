"""Twisted Metal 1's tournament as an OpenTM2 tournament pack (docs/MODDING.md 7), from the player's own USA disc: its
six arenas in order, Minion at the end, and each driver's ending text over Calypso's picture, then the game's credits.

    python tools/tm1/tournament.py "<TM1 disc .zip, .bin or .cue>" "<OpenTM2 folder>/mods"

It needs the TM1 arenas (arenas.py) and Minion TM1 (characters.py); the other TM1 cars are its computer cars when they
are there. The texts and the picture stay on the player's PC: never put them in the repository.

An ending can have a video too: put it in the pack's folder as ending_<driver>.mpg (MPEG-1 with MP2 sound, MODDING.md
6), e.g. ending_sweet-tooth.mpg. It plays before the text. Running this again keeps it.
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import characters  # noqa: E402
import media  # noqa: E402
import tm1_disc  # noqa: E402

IDENT = 'tm1-tournament'
# the arena, how many enemies, the boss once they are out
LEVELS = [('tm1-arena', 1, None), ('tm1-warehouse', 3, None), ('tm1-freeway', 5, None), ('tm1-park', 6, None),
          ('tm1-suburbs', 8, None), ('tm1-rooftops', 3, 'tm1-minion')]


def ending_text(data):
    """UATEXT/CARENDnn.TXT: a first line with the number of lines ("56 L"; the
    credits, centered, "158 C"), then the lines as they roll up"""
    lines = [l.rstrip() for l in data.decode('ascii', 'replace').replace('\r', '').split('\n')]
    if lines and lines[0].split()[1:] in (['L'], ['C']):
        lines = lines[1:]
    while lines and not lines[0]:
        lines.pop(0)
    while lines and not lines[-1]:
        lines.pop()
    return '\n'.join(lines) + '\n'


def boss_text(disc):
    """TM1's screen before Minion: four strings in a row in its program, from "You have made it to the" on"""
    exe = disc.find('SCUS_943.04')
    at = exe.index(b'You have made it to the\0')
    return [' '.join(s.decode('ascii').split()) for s in exe[at:at + 200].split(b'\0') if s][:4]


def make(disc, mods):
    out = os.path.join(mods, 'tournaments', IDENT)
    os.makedirs(out, exist_ok=True)
    endings = []
    for s in characters.SKINS:  # (a skin's ending is its Twisted Metal 2 car's too)
        if s[6]:
            endings.append((s[2], s[0], s[6]))
    for c in characters.CHARACTERS:
        endings.append(('tm1-' + c[0], c[0], c[6]))
    for _, name, number in endings:
        text = ending_text(disc.find('UATEXT/CAREND%02d.TXT' % number))
        with open(os.path.join(out, 'ending_%s.txt' % name), 'w', encoding='ascii', errors='replace', newline='\n') as f:
            f.write(text)
    picture = media.tim_picture(disc.find('UASCREEN/SCRNCALY.TIM'))
    characters.write(out, 'ending.bmp', media.bmp(media.scale(picture, 640, 480)))
    credits = ending_text(disc.find('UATEXT/CREDITS.TXT')).replace(' <', '')
    with open(os.path.join(out, 'credits.txt'), 'w', encoding='ascii', errors='replace', newline='\n') as f:
        f.write(credits)
    road = media.tim_picture(disc.find('UASCREEN/SCRNROAD.TIM'))
    characters.write(out, 'credits.bmp', media.bmp(media.scale(road, 640, 480)))
    cars = ['tm1-' + s[0] for s in characters.SKINS if s[0] != 'minion'] + ['tm1-' + c[0] for c in characters.CHARACTERS]
    needs = [l[0] for l in LEVELS] + [l[2] for l in LEVELS if l[2]]
    ini = ['; Made by tools/tm1/tournament.py from your own Twisted Metal 1 disc. Keep it on this computer: the texts',
           "; and the picture are TM1's, not yours or OpenTM2's to share.", '[mod]', 'id = ' + IDENT,
           'uid = ' + tm1_disc.mod_uid(IDENT), 'name = Twisted Metal 1', 'kind = tournament', 'version = 1.0',
           'author = SingleTrac', 'game_version = 1', 'requires = ' + ', '.join(needs), '', '[tournament]',
           'levels = %d' % len(LEVELS), 'drivers = any', 'opponents = ' + ', '.join(cars), '']
    for k, (arena, enemies, boss) in enumerate(LEVELS, 1):
        ini += ['[level%d]' % k, 'arena = ' + arena, 'enemies = %d' % enemies]
        if boss:  # (TM1's own words before the battle with him)
            ini += ['boss = ' + boss, 'boss_text = ' + ' | '.join(boss_text(disc))]
        ini.append('')
    ini += ['[endings]'] + ['%s = %s' % (driver, name) for driver, name, _ in endings]
    with open(os.path.join(out, 'mod.ini'), 'w', encoding='ascii', newline='\n') as f:
        f.write('\n'.join(ini) + '\n')
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('tm1', help='the Twisted Metal 1 disc (.zip, .bin or .cue)')
    ap.add_argument('mods', help="the game's mods folder")
    a = ap.parse_args()
    disc = tm1_disc.Disc(a.tm1)
    disc.require_usa()
    print('tournament', make(disc, a.mods))


if __name__ == '__main__':
    main()
