"""Twisted Metal 1's cut live-action endings as the TM1 cars' ending videos (docs/MODDING.md 6): one video of all
twelve ("Twisted Metal 1 - All Cut Live Action Endings", 1920 x 1080, 18:23) cut at the times below and made MPEG-1
with MP2 sound, 854 x 480. Each goes to its car's folder (ending.mpg: a Versus Tournament's) and to the tournament
pack's (ending_<driver>.mpg: the TM1 tournament's). Minion has none.

    python tools/tm1/endings_video.py "<the endings video .mp4>" "<OpenTM2 folder>/mods"

It needs ffmpeg on the PATH. Run it after characters.py and tournament.py; running those again keeps the videos.
"""
import argparse
import os
import subprocess
import sys

# the driver, where its ending starts and ends in the video (seconds): cut on the black frames and the sound's dips
CUTS = [('sweet-tooth', 0.0, 164.7), ('thumper', 164.7, 249.8), ('pit-viper', 249.8, 317.0),
        ('yellow-jacket', 317.0, 458.3), ('roadkill', 458.3, 543.5), ('spectre', 543.5, 627.5),
        ('mr-grimm', 627.5, 675.8), ('outlaw', 675.8, 788.5), ('warthog', 793.3, 871.6),
        ('darkside', 871.6, 951.3), ('crimson-fury', 951.3, 1034.4), ('hammerhead', 1034.4, 1102.9)]
LENGTH = 1102.92  # the video's length: another cut of it would have other times
CHARACTERS = {'crimson-fury', 'darkside', 'pit-viper', 'yellow-jacket'}  # the rest are skins
PACK = 'tm1-tournament'


def video_length(path):
    out = subprocess.run(['ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', path],
                         capture_output=True, text=True, check=True).stdout
    return float(out.strip())


def cut(src, start, end, dest):
    d = end - start
    fades = 'fade=in:st=0:d=0.25,fade=out:st=%.3f:d=0.5' % (d - 0.5)
    subprocess.run(['ffmpeg', '-v', 'error', '-ss', '%.3f' % start, '-t', '%.3f' % d, '-i', src, '-map', '0:v:0',
                    '-map', '0:a:0', '-vf', 'scale=854:480,fps=30000/1001,' + fades, '-af', 'a' + fades.replace(',', ',a'),
                    '-c:v', 'mpeg1video', '-b:v', '1500k', '-maxrate', '2500k', '-bufsize', '1835k', '-c:a', 'mp2',
                    '-b:a', '160k', '-ar', '44100', '-f', 'mpeg', '-y', dest], check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('video')
    ap.add_argument('mods')
    a = ap.parse_args()
    length = video_length(a.video)
    if abs(length - LENGTH) > 0.5:
        sys.exit('%s is %.2f seconds, not %.2f: not the video these times are for' % (a.video, length, LENGTH))
    pack = os.path.join(a.mods, 'tournaments', PACK)
    for name, start, end in CUTS:
        car = os.path.join(a.mods, 'characters' if name in CHARACTERS else 'skins', 'tm1-' + name)
        if not os.path.isdir(car):
            print('%s: not there (characters.py first), skipped' % car)
            continue
        dest = os.path.join(car, 'ending.mpg')
        cut(a.video, start, end, dest)
        if os.path.isdir(pack):
            with open(dest, 'rb') as f, open(os.path.join(pack, 'ending_%s.mpg' % name), 'wb') as g:
                g.write(f.read())
        print('%s: %.1f s' % (name, end - start))


if __name__ == '__main__':
    main()
