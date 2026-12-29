#!/usr/bin/env python3
"""OpenTM2 TV: picks the replays worth watching, draws each into a video, and plays the videos one after another
(docs/TV.md). Only Python's own library and ffmpeg.

    python opentm2_tv.py list                    every match in the replay folders: its score, or why it is not shown
    python opentm2_tv.py draw [--count N]        the best ones not drawn yet, drawn (every one there is, or N)
    python opentm2_tv.py play OUT [--count N]    the videos one after another into OUT: a file, or a stream's address
    python opentm2_tv.py run OUT                 both, forever: a picture never waits for the drawing

Settings: tv.ini beside this file, or --config FILE:

    [tv]
    game = /opt/opentm2/OpenTM2          the game (its folder is where it runs)
    replays = /var/lib/a/replays;/var/lib/b/replays
    library = /var/lib/opentm2-tv        the videos and what is known of each
    version = v1.1.38                    the replays shown: this version's only (another's may not play the same)
    keep_gb = 20                         the library's size at most: the least worth keeping goes first
    any_match = no                       yes: computer cars and every kind of match too (tests)

A match is one battle of a replay file. Shown: a Challenge Match or a stage of a Versus Tournament, two players or more,
no computer cars, no mod car, no mod arena, online, played to its end. A video, once drawn, stays good after an update: only the
drawing needs the replay's own version."""
import argparse
import configparser
import hashlib
import json
import os
import random
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

KINDS = ('challenge match', 'versus tournament')
SHORTEST, LONGEST = 45, 20 * 60  # (seconds of battle)
AGAIN = 6                        # a match is not shown again until this many others were (fewer in a small library)
STEPS = 20                       # the battle's frames a second


# ---- the replays: what each battle is, read from the file's text parts (src/vplus/replay.c) ----
def lines_of(raw):
    out = {}
    for line in raw.decode('utf-8', 'replace').splitlines():
        key, eq, value = line.partition(' = ')
        if eq:
            out.setdefault(key, value.strip())
    return out


def battles_of(path):
    """a replay file's battles: a dict each; a file still being written, or cut short, gives those it has whole"""
    head, out = {}, []
    size = path.stat().st_size
    with open(path, 'rb') as f:
        if f.read(8) != b'OTM2RPL1':
            return []
        while True:
            h = f.read(5)
            if len(h) < 5:
                break
            tag, n = chr(h[0]), struct.unpack('<I', h[1:])[0]
            if f.tell() + n > size:
                break
            if tag == 'H':
                head = lines_of(f.read(n))
            elif tag == 'B':
                out.append({'set': lines_of(f.read(n)), 'end': None})
            elif tag == 'E' and out:
                out[-1]['end'] = lines_of(f.read(n))
            elif tag == 'T' and out:
                out[-1]['type'] = f.read(n)[:32].split(b'\0')[0].decode('utf-8', 'replace')
            else:
                f.seek(n, 1)
    for k, b in enumerate(out):
        b.update(file=str(path), number=k + 1, version=head.get('version', ''), date=head.get('date', ''), online=head.get('online') == '1')
        b['cars'] = cars_of(b['end'] or {})
        frames = int((b['end'] or {}).get('frames', 0) or 0)
        b['seconds'] = int((b['end'] or {}).get('seconds', 0) or 0) or frames // STEPS
    return out


def cars_of(end):
    names = ('human', 'car', 'kills', 'deaths', 'damage', 'place', 'lives', 'points')
    out = []
    for i in range(32):
        v = end.get('car %d' % i, '').split()
        if len(v) == len(names):
            out.append(dict(zip(names, map(int, v))))
    return out


def why_not(b, version, any_match):
    """why a battle is not shown; '' when it is"""
    s, e = b['set'], b['end']
    if version and b['version'] != version:
        return 'version %s' % (b['version'] or 'unknown')
    if not b['online']:  # (two players on one screen: two views, and nobody's match but theirs)
        return 'not an online match'
    if not e or not e.get('result'):
        return 'not played to its end'
    if not b['cars']:
        return 'no tally (an older recording)'
    if 'mod arena' in s:
        return 'a mod arena'
    if int(s.get('mod cars', 0)):
        return 'a mod car'
    if not any_match:
        if s.get('kind') not in KINDS:
            return s.get('kind', 'kind unknown')
        if int(s.get('computer cars', 0)) or any(c['human'] < 0 for c in b['cars']):
            return 'computer cars'
        if sum(c['human'] >= 0 for c in b['cars']) < 2:
            return 'one player'
        if b['seconds'] < SHORTEST:
            return 'too short (%d s)' % b['seconds']
    if b['seconds'] > LONGEST:
        return 'too long (%d min)' % (b['seconds'] // 60)
    return ''


def upto(value, full):
    return min(1.0, max(0.0, value / full))


def score(b):
    """how good a match is to watch, 0 to 100, a guess from its tally: a lot going on, many players, close to the end"""
    cars, mins = b['cars'], max(b['seconds'], 30) / 60
    kills, damage = sum(c['kills'] for c in cars), sum(c['damage'] for c in cars)
    s = 25 * upto(kills / mins, 3.0)           # wrecks a minute
    s += 25 * upto(damage / mins, 500)         # damage a minute
    s += 20 * upto(len(cars) - 1, 9)           # players: ten or more, all of it
    best = sorted((max(c['kills'], c['points']) for c in cars), reverse=True)
    if len(best) > 1 and best[0] > 0:          # the second right behind the first
        s += 12 * (1 - upto(best[0] - best[1], max(3.0, best[0] * 0.6)))
    s += 10 * (1.0 if 3 <= mins <= 10 else upto(mins, 3) if mins < 3 else 1 - upto(mins - 10, 10))
    if b['set'].get('kind') == 'versus tournament':
        s += 5
    if len(cars) > 2:                          # one player far above the rest: no contest, but a show
        s += 3 * upto(best[0], 8)
    return round(s, 1)


def key_of(b):
    """a match's own name in the library: the same whatever folder its file lies in, or its new name"""
    text = '|'.join([b['date'], b['version'], str(b['number']), json.dumps(b['set'], sort_keys=True), json.dumps(b['end'], sort_keys=True)])
    return b['date'][:10].replace('-', '') + '_' + hashlib.sha256(text.encode()).hexdigest()[:10]


# ---- the library: a folder of videos, each with a .json of what it is ----
class Tv:
    def __init__(self, a):
        c = configparser.ConfigParser(interpolation=None)
        c.read(a.config, encoding='utf-8')
        s = c['tv'] if c.has_section('tv') else {}
        self.game = Path(s.get('game', 'OpenTM2')).resolve()
        self.folders = [Path(p.strip()) for p in s.get('replays', '').split(';') if p.strip()]
        self.library = Path(s.get('library', 'tv-library')).resolve()
        self.version = s.get('version', '').strip()
        self.keep = float(s.get('keep_gb', 20)) * 1e9
        self.any = s.get('any_match', 'no').lower() in ('yes', 'on', '1', 'true')
        self.library.mkdir(parents=True, exist_ok=True)
        self.shown = []        # the keys shown, the last ones
        self.lock = threading.Lock()
        self.playing = None

    def state(self, name, value=None):
        """a small file of the library: read, or written whole (a stop half way leaves the old one)"""
        p = self.library / (name + '.json')
        if value is None:
            try:
                return json.loads(p.read_text(encoding='utf-8'))
            except (OSError, ValueError):
                return {}
        t = p.with_suffix('.tmp')
        t.write_text(json.dumps(value, indent=1, ensure_ascii=False), encoding='utf-8')
        os.replace(t, p)
        return value

    def matches(self):
        seen, out = set(), []
        for d in self.folders:
            for p in sorted(d.glob('*.tm2r')):
                try:
                    found = battles_of(p)
                except OSError:
                    continue
                for b in found:
                    b['key'] = key_of(b)
                    if b['key'] in seen:  # (the same match recorded in two places: its first)
                        continue
                    seen.add(b['key'])
                    b['not'] = why_not(b, self.version, self.any)
                    b['score'] = 0 if b['not'] else score(b)
                    out.append(b)
        return sorted(out, key=lambda b: -b['score'])

    def videos(self):
        out = []
        for p in self.library.glob('2*.json'):
            v = self.state(p.stem)
            if v and (self.library / (p.stem + '.mp4')).exists():
                out.append(v)
        return out

    def draw_one(self, b):
        """one match into a video: 1 done. One that fails is noted and not tried again"""
        key, work = b['key'], self.library / 'work'
        work.mkdir(exist_ok=True)
        out = work / (key + '.mp4')
        env = dict(os.environ, SDL_AUDIO_DRIVER='dummy', TM2PC_NO_STATS_ASK='1')
        cmd = [str(self.game), '--tv', b['file'], str(out), str(b['number'])]
        extra = {}
        if os.name == 'nt':
            extra['creationflags'] = 0x40  # (IDLE_PRIORITY_CLASS)
        else:
            cmd = ['nice', '-n', '19'] + cmd
        t0 = time.time()
        limit = 600 + b['seconds'] * 60  # (a slow server: up to a minute for each second)
        with open(work / (key + '.log'), 'wb') as log:
            try:
                code = subprocess.run(cmd, cwd=self.game.parent, env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=log, timeout=limit, **extra).returncode
            except subprocess.TimeoutExpired:
                code = 'too slow'
            except OSError as e:
                sys.exit('the game did not start: %s' % e)
        if code != 0 or not out.exists():
            why = 'it stopped (%s)' % code
            for line in (work / (key + '.log')).read_text(encoding='utf-8', errors='replace').splitlines():
                if 'no video' in line or 'it needs the mod' in line:
                    why = line.strip()
            failed = self.state('failed')
            failed[key] = {'file': b['file'], 'number': b['number'], 'why': why}
            self.state('failed', failed)
            for p in work.glob(key + '.mp4*'):
                p.unlink()
            print('not drawn: %s: %s' % (title(b), why), flush=True)
            return 0
        info = {k: b[k] for k in ('key', 'date', 'version', 'number', 'score', 'seconds', 'type')}
        info.update(title=title(b), arena=b['set'].get('arena'), kind=b['set'].get('kind'), players=names_of(b), result=b['end']['result'],
                    bytes=out.stat().st_size, drawn=time.strftime('%Y-%m-%d %H:%M'), length=length_of(out))
        os.replace(out, self.library / (key + '.mp4'))
        self.state(key, info)
        print('drawn: %s: %.0f s of video in %.0f s, %.0f MB' % (title(b), info['length'], time.time() - t0, info['bytes'] / 1e6), flush=True)
        self.prune()
        return 1

    def to_draw(self):
        have, failed = {v['key'] for v in self.videos()}, self.state('failed')
        dropped = self.state('dropped')
        return [b for b in self.matches() if not b['not'] and b['key'] not in have and b['key'] not in failed and b['key'] not in dropped]

    def prune(self):
        """the library within its size: the lowest scores go, an old one a little sooner; not the one on now"""
        with self.lock:
            videos = sorted(self.videos(), key=worth)
            total = sum(v['bytes'] for v in videos)
            dropped = self.state('dropped')
            for v in videos:
                if total <= self.keep:
                    break
                if v['key'] == self.playing:
                    continue
                (self.library / (v['key'] + '.mp4')).unlink(missing_ok=True)
                (self.library / (v['key'] + '.json')).unlink(missing_ok=True)
                dropped[v['key']] = v['title']
                total -= v['bytes']
                print('removed for room: %s' % v['title'], flush=True)
            self.state('dropped', dropped)

    def next_video(self):
        """what is on next, by chance: the better a match the likelier, none of the last ones"""
        videos = self.videos()
        if not videos:
            return None
        rest = min(AGAIN, len(videos) - 1)
        late = set(self.shown[-rest:]) if rest else set()
        fresh = [v for v in videos if v['key'] not in late] or videos
        return random.choices(fresh, [max(worth(v), 1) ** 2 for v in fresh])[0]

    def play(self, out, count):
        """video after video into one stream: each passed on as it is (nothing drawn or encoded again)"""
        live = '://' in out
        cmd = ['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y'] + (['-re'] if live else []) + ['-f', 'mpegts', '-i', '-', '-c', 'copy']
        if out.startswith('rtmp'):
            cmd += ['-f', 'flv']
        elif not live:
            cmd += ['-movflags', '+faststart']
        sink = subprocess.Popen(cmd + [out], stdin=subprocess.PIPE)
        at, n = 1.0, 0  # (from 1 s: at 0 the first video's times, a little before it, were moved on, and its end met the next)
        while not count or n < count:
            with self.lock:
                v = self.next_video()
                self.playing = v['key'] if v else None
            if not v:
                if count:
                    print('no videos to play', flush=True)
                    break
                time.sleep(10)
                continue
            print('on now: %s' % v['title'], flush=True)
            # (its times go on from the last one's end: one stream, no jump)
            one = subprocess.Popen(['ffmpeg', '-hide_banner', '-loglevel', 'error', '-i', str(self.library / (v['key'] + '.mp4')), '-c', 'copy',
                                    '-output_ts_offset', '%.6f' % at, '-muxdelay', '0', '-muxpreload', '0', '-f', 'mpegts', '-'],
                                   stdin=subprocess.DEVNULL, stdout=subprocess.PIPE)
            try:
                while True:
                    part = one.stdout.read(1 << 16)
                    if not part:
                        break
                    sink.stdin.write(part)
            except OSError:
                one.kill()
                print('the stream closed', flush=True)
                return 1
            if one.wait() == 0:
                at += v['length']
                self.shown = (self.shown + [v['key']])[-50:]
                n += 1
            else:  # (a broken file: out of the library, the show goes on)
                print('not readable, removed: %s' % v['title'], flush=True)
                (self.library / (v['key'] + '.json')).unlink(missing_ok=True)
        sink.stdin.close()
        return sink.wait()


def worth(v):
    """a video's score, less a tenth of itself for each month since the match, to a half"""
    try:
        days = (time.time() - time.mktime(time.strptime(v['date'][:10], '%Y-%m-%d'))) / 86400
    except ValueError:
        days = 0
    return v['score'] * max(0.5, 1 - 0.1 * days / 30)


def length_of(path):
    r = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries', 'stream=duration', '-of', 'csv=p=0', str(path)],
                       stdin=subprocess.DEVNULL, capture_output=True, text=True)
    return float(r.stdout.strip().strip(',') or 0)


def names_of(b):
    return [b['set'].get('name %d' % h, 'PLAYER %d' % (h + 1)) for h in range(16) if 'name %d' % h in b['set']]


def title(b):
    return '%s, %s, battle %d (%s)' % (b['date'], b.get('type', ''), b['number'], (b['end'] or {}).get('result', 'no end'))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('what', choices=('list', 'draw', 'play', 'run'))
    ap.add_argument('out', nargs='?')
    ap.add_argument('--count', type=int, default=0)
    ap.add_argument('--config', default=str(Path(__file__).resolve().parent / 'tv.ini'))
    a = ap.parse_args()
    if a.what in ('play', 'run') and not a.out:
        ap.error('where to? a file, or a stream address')
    tv = Tv(a)
    if a.what == 'list':
        for b in tv.matches():
            print('%6s  %s%s' % (b['score'] if not b['not'] else '-', title(b), '  [not shown: %s]' % b['not'] if b['not'] else ''))
        return 0
    if a.what == 'draw':
        n = 0
        for b in tv.to_draw():
            if a.count and n >= a.count:
                break
            n += tv.draw_one(b)
        print('%d drawn, %d in the library' % (n, len(tv.videos())))
        return 0
    if a.what == 'run':
        def drawing():
            while True:
                todo = tv.to_draw()
                if todo:
                    tv.draw_one(todo[0])  # (the best first; a new one better than the rest goes before them)
                else:
                    time.sleep(60)
        threading.Thread(target=drawing, daemon=True).start()
    return tv.play(a.out, a.count)


if __name__ == '__main__':
    sys.exit(main())
