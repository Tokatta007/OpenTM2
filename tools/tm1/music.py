"""Twisted Metal 1's songs for the TM1 arenas and the TM1 tournament, from the player's own USA disc.

    python tools/tm1/music.py "<TM1 disc .zip or .cue>" "<OpenTM2 folder>/mods" "<OpenTM2.exe>"

The songs are the disc's CD audio tracks, so a lone track 1 .bin has none: give the .cue (with every track's .bin next
to it) or the .zip. Each arena's song goes next to its map (arenas/tm1-arena/music.wav), and the menus' song plays
under the tournament's endings and credits (tournaments/tm1-tournament/music.wav). OpenTM2.exe packs them small
(about 8 MB each). They stay on the player's PC: never put them in the repository.
"""
import array
import os
import re
import subprocess
import sys
import tempfile
import zipfile

# the CD track each level plays (TM1's program, 0x80155570: level -> track). The Warehouse and Suburbs have two there:
# 4 and 6, and in a two-player game (the flag at 0x8018E828) track 7. Both get 7, the one players remember (the user's
# 2026-12-15); the Warehouse's 4 is River Park's too
TRACKS = [('arenas/tm1-arena', 3), ('arenas/tm1-warehouse', 7), ('arenas/tm1-freeway', 2), ('arenas/tm1-park', 4),
          ('arenas/tm1-suburbs', 7), ('arenas/tm1-rooftops', 8), ('tournaments/tm1-tournament', 2)]


# how loud a track plays, of its own (track 7 is the loudest of them, and 4 dB louder at its end than at its start, so it
# seemed to get louder each time around: 2 dB down, the user's playtest, 2026-12-18)
LOUDNESS = {7: 0.794}


def track_of(name):
    m = re.search(r'track\s*0*(\d+)', name, re.I)
    return int(m.group(1)) if m else 0


def track(path, number):
    """one audio track's raw samples (44.1 kHz, stereo, 16-bit), without the silence around it"""
    if path.lower().endswith('.zip'):
        with zipfile.ZipFile(path) as z:
            name = next((n for n in z.namelist() if n.lower().endswith('.bin') and track_of(os.path.basename(n)) == number), None)
            data = z.read(name) if name else None
    elif path.lower().endswith('.cue'):
        data = cue_track(path, number)
    else:
        data = None
    if not data:
        raise SystemExit(f'{path}: no audio track {number} (the songs need the .cue, or the .zip with every track)')
    data = trim(sound_of(trim(data)))
    if number in LOUDNESS:
        samples = array.array('h', data)
        data = array.array('h', [int(v * LOUDNESS[number]) for v in samples]).tobytes()
    return data


def sound_of(data):
    """the samples alone: most of the disc's songs were put on it as whole AIFF files (bytes swapped as the samples
    are), their header and footer heard as a click each time the song starts over (the user's 2026-12-16)"""
    def be(at, n):
        b = data[at:at + n + (n & 1)]
        return bytes(b[k ^ 1] for k in range(len(b)))[:n]
    if be(0, 4) != b'FORM' or be(8, 4) != b'AIFF':
        return data
    at = 12
    while at + 8 <= len(data):
        size = int.from_bytes(be(at + 4, 4), 'big')
        if be(at, 4) == b'SSND':
            skip = int.from_bytes(be(at + 8, 4), 'big')
            return data[at + 16 + skip:at + 8 + size]
        at += 8 + size + (size & 1)
    return data


def trim(data):
    """whole stereo samples, without the silence around them"""
    data = data[:len(data) // 4 * 4]
    a, b = 0, len(data)
    while a < b and not any(data[a:a + 4]):
        a += 4
    while b > a and not any(data[b - 4:b]):
        b -= 4
    return data[a:b]


def cue_track(path, number):
    """a track of a .cue: its own .bin, or its part of one .bin for the whole disc"""
    files, tracks = [], []  # tracks: (number, file, start frame)
    with open(path, errors='replace') as f:
        for line in f:
            w = line.split()
            if not w:
                continue
            if w[0].upper() == 'FILE':
                files.append(line.split('"')[1])
            elif w[0].upper() == 'TRACK':
                tracks.append([int(w[1]), len(files) - 1, 0])
            elif w[0].upper() == 'INDEX' and int(w[1]) == 1:
                m, s, fr = map(int, w[2].split(':'))
                tracks[-1][2] = (m * 60 + s) * 75 + fr
    for i, (n, file, start) in enumerate(tracks):
        if n == number:
            end = tracks[i + 1][2] if i + 1 < len(tracks) and tracks[i + 1][1] == file else None
            with open(os.path.join(os.path.dirname(path), files[file]), 'rb') as b:
                b.seek(start * 2352)
                return b.read() if end is None else b.read((end - start) * 2352)
    return None


def make(disc_path, mods, exe):
    done = {}
    for folder, number in TRACKS:
        out = os.path.join(mods, *folder.split('/'))
        if not os.path.isdir(out):
            print(folder, 'is not there: skipped')
            continue
        if number not in done:
            with tempfile.TemporaryDirectory() as t:
                raw, wav = os.path.join(t, 'track.raw'), os.path.join(t, 'track.wav')
                with open(raw, 'wb') as f:
                    f.write(track(disc_path, number))
                subprocess.run([os.path.abspath(exe), '--encode-music', raw, wav], check=True, stdout=subprocess.DEVNULL)
                with open(wav, 'rb') as f:
                    done[number] = f.read()
        with open(os.path.join(out, 'music.wav'), 'wb') as f:
            f.write(done[number])
        print('%s: track %d, %.1f MB' % (folder, number, len(done[number]) / 1e6))


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import tm1_disc
    tm1_disc.Disc(sys.argv[1]).require_usa()
    make(*sys.argv[1:])


if __name__ == '__main__':
    main()
