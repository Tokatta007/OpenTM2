"""Twisted Metal 1's bullet holes as a texture pack (mods/textures/tm1-bullet-holes), from the player's own disc: the
windshield's holes in the first person view, in every car, in place of the port's own. Off until the player turns it on
(Options > Mods > Texture Packs), and only on their own screen.

    python tools/tm1/textures.py <TM1 disc .zip/.bin/.cue> <the game's mods folder>"""
import argparse
import os

import cockpits
import tm1_disc

IDENT = 'tm1-bullet-holes'
INI = """; Made by tools/tm1/textures.py from your own Twisted Metal 1 disc. Keep it on this computer: it is TM1's art, not
; yours or OpenTM2's to share.
[mod]
id = {id}
uid = {uid}
name = TM1 Bullet Holes
kind = textures
version = 1.0
author = SingleTrac (Twisted Metal 1), converted
game_version = 1
requires =
start = off
"""


def make(disc, mods):
    out = os.path.join(mods, 'textures', IDENT)
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, 'hole.bmp'), 'wb') as f:
        f.write(cockpits.hole(disc.find))
    with open(os.path.join(out, 'mod.ini'), 'w', encoding='utf-8', newline='') as f:
        f.write(INI.format(id=IDENT, uid=tm1_disc.mod_uid(IDENT)))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('tm1', help='the Twisted Metal 1 disc (.zip, .bin or .cue)')
    ap.add_argument('mods', help="the game's mods folder")
    a = ap.parse_args()
    disc = tm1_disc.Disc(a.tm1)
    disc.require_usa()
    print('textures', make(disc, a.mods))


if __name__ == '__main__':
    main()
