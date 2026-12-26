"""Read Twisted Metal 1 (PS1, USA) files from the player's own disc image, in memory (nothing extracted to disk).

The disc image: a raw track 1 .bin (2352-byte sectors), a .cue next to one, or a .zip holding the .bin. The files
read here stay on the player's PC: never put TM1 files (or anything converted from them) in the repository.

The level and car models' layouts come from the Twisted Metal 1 decompilation (github.com/OpenTrac/tm1_Re-Arc,
MIT; its include/tm1/SCENE.H): read as documentation of the data, no code taken from it.

    python tools/tm1/tm1_disc.py <disc> [path on the disc, or a folder ending in /]
"""
import collections
import hashlib
import struct
import sys
import zipfile
from pathlib import Path

SECTOR, DATA = 2352, 24


class Disc:
    def __init__(self, path):
        p = Path(path)
        if p.suffix.lower() == '.zip':
            z = zipfile.ZipFile(p)
            names = [n for n in z.namelist() if n.lower().endswith('.bin')]
            name = next((n for n in names if 'track 1)' in n.lower() or 'track 01)' in n.lower()), names[0])
            self.b = z.open(name).read()
        elif p.suffix.lower() == '.cue':
            first = next(l.split('"')[1] for l in p.read_text(errors='replace').splitlines() if l.strip().upper().startswith('FILE'))
            self.b = (p.parent / first).read_bytes()
        else:
            self.b = p.read_bytes()
        pvd = self.sector(16)
        if pvd[1:6] != b'CD001':
            raise SystemExit(f'{path}: not a raw PS1 data track (2352-byte sectors)')

    def sector(self, lba):
        o = lba * SECTOR + DATA
        return self.b[o:o + 2048]

    def read(self, lba, size):
        out = bytearray()
        while len(out) < size:
            out += self.sector(lba)
            lba += 1
        return bytes(out[:size])

    def entries(self, lba, size):
        d = self.read(lba, size)
        i = 0
        while i < len(d):
            n = d[i]
            if n == 0:
                i = (i // 2048 + 1) * 2048
                continue
            ext, sz = struct.unpack_from('<I', d, i + 2)[0], struct.unpack_from('<I', d, i + 10)[0]
            ln = d[i + 32]
            name = d[i + 33:i + 33 + ln].decode('ascii', 'replace').split(';')[0]
            if name not in ('\x00', '\x01'):
                yield name, ext, sz, bool(d[i + 25] & 2)
            i += n

    def locate(self, path):
        pvd = self.sector(16)
        lba, size = struct.unpack_from('<I', pvd, 158)[0], struct.unpack_from('<I', pvd, 166)[0]
        for part in [p for p in path.replace('\\', '/').split('/') if p]:
            for name, e, s, _ in self.entries(lba, size):
                if name.upper() == part.upper():
                    lba, size = e, s
                    break
            else:
                return None
        return lba, size

    def find(self, path):
        r = self.locate(path)
        if r is None:
            raise SystemExit(f'{path}: not on the TM1 disc')
        return self.read(*r)

    def listdir(self, path=''):
        lba, size = self.locate(path)
        return list(self.entries(lba, size))

    def fingerprint(self):
        """SHA-256 of every file in the data track (paths and contents, in path order): the same for any good rip of
        one release, whatever the image's format or its padding"""
        h = hashlib.sha256()

        def walk(path):
            for name, lba, size, is_dir in sorted(self.listdir(path)):
                full = path + '/' + name
                if is_dir:
                    walk(full)
                elif (lba + (size + 2047) // 2048) * SECTOR <= len(self.b):  # (the music, TMTRK*.44D, lies in the
                    # audio tracks, not in this image)
                    h.update(full.upper().encode() + b'\0' + struct.pack('<I', size) + self.read(lba, size))
        walk('')
        return h.hexdigest()

    def require_usa(self):
        """stop unless this is the USA release the converters are made for (every player's mods the same files)"""
        if self.fingerprint() != USA:
            raise SystemExit('This is not the USA release of Twisted Metal (SCUS-94304), or the disc image is damaged. '
                             'The TM1 mods are made only from the USA disc, so that every player has the same files.')


# every file on Twisted Metal (USA), SCUS-94304 (Disc.fingerprint)
USA = '8623a1f7abd0a1e80075a5ea71f6d5ab5eb7ccf2b53b169c31573b9d87445272'

# the TM1 mods' uids: fixed numbers, the same on every PC (arenas 1-6, skins 7-15, characters 16-19, the tournament 20, the bullet holes 21)
MOD_NUMBERS = ['tm1-arena', 'tm1-warehouse', 'tm1-freeway', 'tm1-park', 'tm1-suburbs', 'tm1-rooftops',
               'tm1-sweet-tooth', 'tm1-outlaw', 'tm1-thumper', 'tm1-warthog', 'tm1-mr-grimm', 'tm1-spectre',
               'tm1-hammerhead', 'tm1-roadkill', 'tm1-minion',
               'tm1-yellow-jacket', 'tm1-darkside', 'tm1-crimson-fury', 'tm1-pit-viper',
               'tm1-tournament', 'tm1-bullet-holes']


def mod_uid(mod_id):
    """a TM1 mod's uid: its number (1-21) as 32 digits, e.g. tm1-arena 00000000000000000000000000000001"""
    return '%032d' % (MOD_NUMBERS.index(mod_id) + 1)


# ---- DMD (TM1's "DXSP" version 0x43 models) ----
# Header: +0 'DXSP', +4 version 0x43, +8 stamp (the TMS's), +0x0C the load address of the file (0x800188B8), +0x10 the
# address of the root count, +0x14 root count, +0x18 the roots (pointers). Pointers are absolute: offset = p - base.
# Node layouts (TM1 SCENE.H): op 0 object (0x5C: TM2's 44-byte mesh + a 0x30 hit box), 1 group (0x18 + 4n), 2 LOD
# (0x14 + 4n records of far, near, child), 3 animation (children at +0x10), 4 translation (0x14 + 4n), 5 rotation
# (0x28 + 4n), 7 box (0x38), 8 volume (0x58), 9 switch (8 + 4n), 11 control (0x14 + 4n boxes; children out +0x0C,
# in +0x10). Polygon records are TM2's (see the decomp's FILE_FORMATS.md 2.6).
OP_SIZE = {0: 0x5C, 7: 0x38, 8: 0x58}


class Dmd:
    def __init__(self, data):
        if data[:4] != b'DXSP':
            raise ValueError('not a DMD')
        self.d = data
        self.base = struct.unpack_from('<I', data, 0x0C)[0]
        self.nroot = struct.unpack_from('<I', data, 0x14)[0]
        self.roots = [self.p(0x18 + 4 * i) for i in range(self.nroot)]

    def u8(self, o): return self.d[o]
    def s8(self, o): return struct.unpack_from('<b', self.d, o)[0]
    def u16(self, o): return struct.unpack_from('<H', self.d, o)[0]
    def s16(self, o): return struct.unpack_from('<h', self.d, o)[0]
    def s32(self, o): return struct.unpack_from('<i', self.d, o)[0]
    def u32(self, o): return struct.unpack_from('<I', self.d, o)[0]

    def p(self, o):
        """the file offset a pointer at offset o names (None for 0)"""
        v = self.u32(o)
        if v == 0:
            return None
        off = v - self.base
        if not 0 <= off < len(self.d):
            raise ValueError(f'pointer {v:08X} at {o:X} outside the file')
        return off

    def op(self, o): return self.u8(o)
    def kind(self, o): return self.u16(o + 2)

    def children(self, o):
        op = self.u8(o)
        if op == 1:
            return [self.p(o + 0x18 + 4 * i) for i in range(self.u8(o + 0x14))]
        if op == 2:
            return [self.p(self.p(o + 0x14 + 4 * i) + 8) for i in range(self.s32(o + 0x10))]
        if op == 3:
            return [self.p(o + 0x10 + 4 * i) for i in range(self.u8(o + 0x0B))]
        if op == 4:
            return [self.p(o + 0x14 + 4 * i) for i in range(self.u8(o + 0x12))]
        if op == 5:
            return [self.p(o + 0x28 + 4 * i) for i in range(self.u8(o + 0x26))]
        if op == 9:
            return [self.p(o + 0x08 + 4 * i) for i in range(self.u8(o + 0x06))]
        if op == 11:
            return [self.p(o + 0x0C), self.p(o + 0x10)]
        return []

    def walk(self, o, fn, depth=0, seen=None):
        """fn(offset, depth) for every node under o, each once"""
        if seen is None:
            seen = set()
        if o is None or o in seen:
            return seen
        seen.add(o)
        fn(o, depth)
        for c in self.children(o):
            self.walk(c, fn, depth + 1, seen)
        return seen

    def polys(self, o):
        """an object's polygon records: (offset, length in bytes)"""
        p, out = self.p(o + 0x0C), []
        for _ in range(self.s32(o + 0x10)):
            n = self.u8(p + 2) * 4
            out.append((p, n))
            p += n
        return out


def census(dmd):
    count, kinds = collections.Counter(), collections.Counter()
    seen = set()
    for r in dmd.roots:
        dmd.walk(r, lambda o, d: (count.update([dmd.op(o)]), dmd.kind(o) and kinds.update([dmd.kind(o)])), seen=seen)
    return count, kinds


if __name__ == '__main__':
    disc = Disc(sys.argv[1])
    path = sys.argv[2] if len(sys.argv) > 2 else '/'
    if path.endswith('/'):
        for name, _, size, is_dir in disc.listdir(path):
            print('%-20s %9d%s' % (name, size, ' <dir>' if is_dir else ''))
    else:
        data = disc.find(path)
        print(f'{path}: {len(data)} bytes')
        if data[:4] == b'DXSP':
            m = Dmd(data)
            c, k = census(m)
            print(f'base {m.base:08X}, {m.nroot} roots; node types {dict(sorted(c.items()))}')
            print('kinds', dict(sorted(k.items())))
