#!/usr/bin/env python3
"""OpenTM2 TV: picks the replays worth watching, draws each into a video, and plays the videos one after another
(docs/TV.md). Only Python's own library and ffmpeg.

    python opentm2_tv.py list                    every match in the replay folders: its score, or why it is not shown
    python opentm2_tv.py draw [--count N]        the best ones not drawn yet, drawn (every one there is, or N)
    python opentm2_tv.py play OUT [--count N]    the videos one after another into OUT: a file, or a stream's address
    python opentm2_tv.py run OUT                 both, forever: a picture never waits for the drawing
    python opentm2_tv.py stream                  as run, to every channel in the streams file (YouTube and Twitch at once)

Settings: tv.ini beside this file, or --config FILE:

    [tv]
    game = /opt/opentm2/OpenTM2          the game (its folder is where it runs)
    replays = /var/lib/a/replays;/var/lib/b/replays
    library = /var/lib/opentm2-tv        the videos and what is known of each
    version = v1.1.38                    the replays shown: this version's only (another's may not play the same)
    keep_gb = 20                         the library's size at most: the least worth keeping goes first
    any_match = no                       yes: computer cars and every kind of match too (tests)
    players = https://.../tm2_players.json   the website's players (a file or an address): only a name shown there is shown
    streams = /etc/opentm2-tv/streams.ini    the channels: a file only its owner can read (chmod 600), a part for each:
                                         [youtube]
                                         address = rtmps://a.rtmps.youtube.com/live2
                                         key = the channel's stream key
    busy = /opt/opentm2-tv/busy.sh       a command that ends with 0 while somebody plays on this computer: the drawing stands
                                         still until nobody does (Linux), and goes on where it was

The keys are never shown, logged, or on a command line. A channel that goes away is tried again (after 5 seconds, then longer, up
to a minute); the other channels never wait for it.

A player is named as on the website: whoever has not put their name there (Options > Online) is PLAYER and four letters, the
same ones in every video. Without the list everyone is. A name taken off the website: the videos with it go, and are drawn again.

Up Next is part of a video's picture, so the match it names is chosen before the drawing (one drawn already) and always follows it.

A match is one battle of a replay file. Shown: a Challenge Match or a stage of a Versus Tournament, two players or more,
no computer cars, no mod car, no mod arena, online, played to its end. A video, once drawn, stays good after an update: only the
drawing needs the replay's own version."""
import argparse
import configparser
import hashlib
import hmac
import json
import os
import queue
import random
import re
import secrets
import shutil
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

KINDS = ('challenge match', 'versus tournament')
SHORTEST, LONGEST = 45, 20 * 60  # (seconds of battle)
AGAIN = 6                        # a match is not shown again until this many others were (fewer in a small library)
PAGES = ('play', 'best', 'wins', 'score', 'awards', 'join', 'next')  # (the panel beside the best play: ui/options.c TVP_*)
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
class Channel:
    """one channel of the stream: an ffmpeg of its own fed from a queue, started again whenever it stops. The feeding never
    waits: a channel that takes nothing for a while loses its place and begins again at what is on by then"""
    ROOM = 400  # (parts of 64 KB at most: about 25 MB, half a minute)

    def __init__(self, name, address, key):
        self.name, self.address, self.key = name, address, key
        self.q = queue.Queue(self.ROOM)
        self.full = False
        self.begun = False     # (a channel begins at a whole picture)
        self.up = 0            # (since when, 0: not up)
        self.closing = False
        self.t = threading.Thread(target=self.work, daemon=True)
        self.t.start()

    @staticmethod
    def begins(part):
        """where a picture that needs none before it begins in a part (whole packets of 188 bytes), with the stream's tables before
        it; -1: none here"""
        tables = 0
        for at in range(0, len(part) - 187, 188):
            pid = (part[at + 1] & 0x1F) << 8 | part[at + 2]
            if pid == 0:
                tables = at
            elif pid == 0x100 and part[at + 1] & 0x40 and part[at + 3] & 0x20 and part[at + 4] and part[at + 5] & 0x40:
                return tables
        return -1

    def feed(self, part):
        if self.full:
            return
        if not self.begun:
            at = self.begins(part)
            if at < 0:
                return
            part, self.begun = part[at:], True
        try:
            self.q.put_nowait(part)
        except queue.Full:
            self.full = True

    def say(self, text):
        print('%s: %s' % (self.name, text.replace(self.key, '...') if self.key else text), flush=True)

    def start(self):
        cmd = ['ffmpeg', '-hide_banner', '-loglevel', 'error', '-f', 'mpegts', '-i', '-', '-c', 'copy']
        preset = None
        if self.key:  # (a command line is there for everyone on the computer to read: the key in a file, gone once it is read)
            fd, preset = tempfile.mkstemp(suffix='.ffpreset')  # (mkstemp: only its owner can read it)
            with os.fdopen(fd, 'w', encoding='utf-8') as f:
                f.write('rtmp_playpath=%s\n' % self.key)
            cmd += ['-fpre', preset]
        cmd += ['-flvflags', 'no_duration_filesize', '-f', 'flv', self.address]
        return subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE), preset

    def errors(self, p):
        for n, line in enumerate(p.stderr):
            if n < 10:  # (the first ones say why)
                self.say(line.decode('utf-8', 'replace').strip())

    def work(self):
        wait = 5
        while not self.closing:
            while True:  # (what is on now, not what was)
                try:
                    self.q.get_nowait()
                except queue.Empty:
                    break
            self.full = self.begun = False
            p, preset = self.start()
            threading.Thread(target=self.errors, args=(p,), daemon=True).start()
            t0, sent = time.time(), 0
            try:
                while not self.full:
                    part = self.q.get()
                    if part is None:
                        break
                    p.stdin.write(part)
                    p.stdin.flush()
                    sent += len(part)
                    if p.poll() is not None:
                        break
                    if preset and time.time() - t0 > 10:
                        Path(preset).unlink(missing_ok=True)
                        preset = None
                    if not self.up and time.time() - t0 > 15:
                        self.up, wait = t0, 5
                        self.say('on the air')
            except OSError:
                pass
            if self.closing:
                try:
                    p.stdin.close()
                    p.wait(10)
                except (OSError, subprocess.TimeoutExpired):
                    pass
            if p.poll() is None:
                p.kill()
            p.wait()
            try:
                p.stdin.close()
            except OSError:  # (what was still on its way to it)
                pass
            if preset:
                Path(preset).unlink(missing_ok=True)
            self.up = 0
            if not self.closing:
                self.say('%s after %d s: again in %d s' % ('too slow' if self.full else 'gone', time.time() - t0, wait))
                time.sleep(wait)
                wait = min(wait * 2, 60)

    def close(self):
        self.closing = True
        try:
            self.q.put(None, timeout=5)
        except queue.Full:
            self.full = True
        self.t.join(15)


def channels_of(path):
    """the streams file's channels. One that others can read is refused (the keys)"""
    p = Path(path)
    if not path or not p.exists():
        sys.exit('no streams file (tv.ini: streams = ...)')
    if os.name != 'nt' and p.stat().st_mode & (stat.S_IRWXG | stat.S_IRWXO):
        sys.exit('the streams file can be read by others: chmod 600 %s' % p)
    c = configparser.ConfigParser(interpolation=None)
    try:
        c.read(p, encoding='utf-8')
    except configparser.Error:
        sys.exit('the streams file could not be read: [name], address = ..., key = ...')  # (its lines are not shown: the keys)
    out = [Channel(n, c[n]['address'].strip().rstrip('/'), c[n].get('key', '').strip()) for n in c.sections()
           if c[n].get('address', '').strip() and (c[n].get('key', '').strip() or c[n].get('on', '') == 'yes')]
    if not out:
        sys.exit('no channel in the streams file has its address and key')
    return out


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
        self.players = s.get('players', '').strip()
        self.streams = s.get('streams', '').strip()
        self.busy = s.get('busy', '').strip()
        self.names, self.names_at = None, 0
        self.shown = []        # the keys shown, the last ones
        self.last = None       # the video shown last
        self.lock = threading.Lock()
        self.playing = None
        self.tell = None       # (a signal to the game drawing now)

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

    def public(self):
        """the names on the website, in capitals; read again every ten minutes. One that can't be read: the last list there was,
        and with none, nobody's"""
        if self.names is not None and time.time() - self.names_at < 600:
            return self.names
        self.names_at = time.time()
        if self.players:
            try:
                if '://' in self.players:
                    ask = urllib.request.Request(self.players, headers={'User-Agent': 'OpenTM2-TV'})
                    with urllib.request.urlopen(ask, timeout=20) as f:
                        d = json.loads(f.read().decode('utf-8'))
                else:
                    d = json.loads(Path(self.players).read_text(encoding='utf-8'))
                self.names = {str(q['label']).upper() for q in d['players'] if q.get('named')}
                self.state('names', sorted(self.names))
                return self.names
            except (OSError, ValueError, KeyError, TypeError) as e:
                print('the website\'s players not read (%s): the last list used' % type(e).__name__, flush=True)
        if self.names is None:
            self.names = set(self.state('names') or [])
        return self.names

    def shown_name(self, name):
        """a player's name as the videos show it"""
        if name.upper() in self.public() or re.fullmatch(r'PLAYER \d+', name, re.I):  # (PLAYER 2: no name of theirs)
            return name
        key = self.state('alias').get('key')
        if not key:
            key = self.state('alias', {'key': secrets.token_hex(16)})['key']
        return 'PLAYER ' + hmac.new(key.encode(), name.upper().encode(), hashlib.sha256).hexdigest()[:4].upper()

    def upkeep(self):
        """videos that may no longer be shown: a name no longer on the website, or an Up Next whose match is gone (both are
        drawn again)"""
        while True:
            videos = self.videos()
            have, public = {v['key'] for v in videos}, self.public()
            bad = [v for v in videos if v['key'] != self.playing and
                   (any(n.upper() not in public for n in v.get('named', [])) or (v.get('page') == 'next' and v.get('next') not in have))]
            for v in bad:
                (self.library / (v['key'] + '.mp4')).unlink(missing_ok=True)
                (self.library / (v['key'] + '.json')).unlink(missing_ok=True)
                print('to be drawn again: %s' % v['title'], flush=True)
            if not bad:
                return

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

    def somebody_plays(self):
        if not self.busy or os.name == 'nt':
            return False
        try:
            return subprocess.run(self.busy, shell=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=20).returncode == 0
        except subprocess.TimeoutExpired:
            return True

    def drawn(self, cmd, limit, **how):
        """the game run to its end: its exit code, or why it was stopped. While somebody plays on this computer it stands still,
        with everything it started (the video's clock is its own: nothing is lost), and that time does not count"""
        if os.name != 'nt':
            how['start_new_session'] = True
        while self.somebody_plays():
            time.sleep(10)
        p = subprocess.Popen(cmd, **how)
        used, still, t = 0.0, False, time.time()

        def tell(sig):
            try:
                os.killpg(p.pid, sig)
            except ProcessLookupError:
                pass
        self.tell = tell if os.name != 'nt' else lambda sig: p.kill()
        try:
            while True:
                try:
                    return p.wait(3)
                except subprocess.TimeoutExpired:
                    pass
                now = time.time()
                if not still:
                    used += now - t
                t = now
                if used > limit:
                    return 'too slow'
                plays = self.somebody_plays()
                if plays != still:
                    still = plays
                    tell(signal.SIGSTOP if still else signal.SIGCONT)
                    print('the drawing %s' % ('stands still: somebody plays' if still else 'goes on'), flush=True)
        finally:
            if p.poll() is None:
                self.tell(getattr(signal, 'SIGKILL', signal.SIGTERM))
                p.wait()

    def draw_one(self, b):
        """one match into a video: 1 done. One that fails is noted and not tried again"""
        key, work = b['key'], self.library / 'work'
        work.mkdir(exist_ok=True)
        out = work / (key + '.mp4')
        env = dict(os.environ, SDL_AUDIO_DRIVER='dummy', TM2PC_NO_STATS_ASK='1')
        env.setdefault('TM2PC_TEST_WINDOW', '1280x720')  # (a server has no screen to take the size from: it was 1280x960)
        real = [b['set'].get('name %d' % h, '') for h in range(16)]
        names = [self.shown_name(n) if n else '' for n in real]
        env['TM2PC_TV_NAMES'] = '\n'.join(names)
        # (a match its Up Next may name: one with another page, so no two follow each other, and none leads back to itself)
        ahead = [v for v in self.videos() if v['key'] != key and v.get('card') and v.get('page') != 'next']
        after = random.choices(ahead, [max(worth(v), 1) ** 2 for v in ahead])[0] if ahead else None
        env.pop('TM2PC_TV_NEXT', None)
        if after:
            c = after['card']
            env['TM2PC_TV_NEXT'] = '\n'.join([str(c['arena']), c['mode']] + ['%s\t%d\t%d' % tuple(q) for q in c['who']])
        cmd = [str(self.game), '--tv', b['file'], str(out), str(b['number'])]
        extra = {}
        if os.name == 'nt':
            extra['creationflags'] = 0x40  # (IDLE_PRIORITY_CLASS)
        else:
            cmd = (['chrt', '-i', '0'] if shutil.which('chrt') else ['nice', '-n', '19']) + cmd  # (only when nothing else wants the processor)
        t0 = time.time()
        limit = 600 + b['seconds'] * 60  # (a slow server: up to a minute for each second)
        with open(work / (key + '.log'), 'wb') as log:
            try:
                code = self.drawn(cmd, limit, cwd=self.game.parent, env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=log, **extra)
            except OSError as e:
                sys.exit('the game did not start: %s' % e)
        if code != 0 or not out.exists():
            why = 'it stopped (%s)' % code
            for line in (work / (key + '.log')).read_text(encoding='utf-8', errors='replace').splitlines():
                if 'it needs the mod' in line or ('no video' in line and 'it needs the mod' not in why):
                    why = line.strip()
            failed = self.state('failed')
            failed[key] = {'file': b['file'], 'number': b['number'], 'why': why}
            self.state('failed', failed)
            for p in work.glob(key + '.mp4*'):
                p.unlink()
            print('not drawn: %s: %s' % (title(b), why), flush=True)
            return 0
        page = re.findall(r'^tv: panel (\d+),', (work / (key + '.log')).read_text(encoding='utf-8', errors='replace'), re.M)
        page = PAGES[int(page[-1])] if page and int(page[-1]) < len(PAGES) else ''
        cars = {c['human']: c['car'] for c in b['cars'] if c['human'] >= 0}
        info = {k: b[k] for k in ('key', 'date', 'version', 'number', 'score', 'seconds', 'type')}
        info.update(page=page, next=after['key'] if page == 'next' else '', named=[n for n, s in zip(real, names) if n and n == s and n.upper() in self.public()],
                    card={'arena': int(b['set'].get('arena', 0)), 'mode': b['set'].get('mode') or b.get('type', ''),
                          'who': [[n, cars.get(h, -1), int(b['set'].get('pic %d' % h, -1))] for h, n in enumerate(names) if n]})
        info.update(title=title(b), arena=b['set'].get('arena'), kind=b['set'].get('kind'), players=[n for n in names if n],
                    bytes=out.stat().st_size, drawn=time.strftime('%Y-%m-%d %H:%M'), length=length_of(out))
        os.replace(out, self.library / (key + '.mp4'))
        self.state(key, info)
        print('drawn: %s: %.0f s of video in %.0f s, %.0f MB' % (title(b), info['length'], time.time() - t0, info['bytes'] / 1e6), flush=True)
        self.prune()
        self.upkeep()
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
        """what is on next: the match the last one's Up Next named, else by chance, the better a match the likelier, none of the
        last ones; never the page the last one had beside its best play, while there is another"""
        videos = self.videos()
        by = {v['key']: v for v in videos}
        last = self.last or {}
        if last.get('page') == 'next' and last.get('next') in by:
            return by[last['next']]
        videos = [v for v in videos if v.get('page') != 'next' or v.get('next') in by]
        if not videos:
            return None
        rest = min(AGAIN, len(videos) - 1)
        late = set(self.shown[-rest:]) if rest else set()
        other = [v for v in videos if not v.get('page') or v.get('page') != last.get('page')]
        fresh = ([v for v in other if v['key'] not in late and v.get('next') not in late] or [v for v in other if v['key'] not in late] or
                 [v for v in other if v['key'] != last.get('key')] or [v for v in videos if v['key'] != last.get('key')] or videos)
        return random.choices(fresh, [max(worth(v), 1) ** 2 for v in fresh])[0]

    def play(self, out, count):
        """video after video into one stream: each passed on as it is (nothing drawn or encoded again)"""
        live = isinstance(out, list) or '://' in out
        cmd = ['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y'] + (['-re'] if live else []) + ['-f', 'mpegts', '-i', '-', '-c', 'copy']
        if isinstance(out, list):  # (the channels: at the speed it is watched into this program, a copy to each)
            cmd += ['-f', 'mpegts', '-mpegts_flags', '+pat_pmt_at_frames', '-muxdelay', '0', '-muxpreload', '0', '-']
        elif out.startswith('rtmp'):
            cmd += ['-f', 'flv']
        elif not live:
            cmd += ['-movflags', '+faststart']
        copying = None
        if isinstance(out, list):
            sink = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE)

            def copies():
                rest = b''
                while True:
                    part = sink.stdout.read1(1 << 16)
                    if not part:
                        break
                    part = rest + part
                    whole = len(part) // 188 * 188  # (whole packets)
                    part, rest = part[:whole], part[whole:]
                    for c in out:
                        c.feed(part)
            copying = threading.Thread(target=copies, daemon=True)
            copying.start()
        else:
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
                self.last = v
                self.shown = (self.shown + [v['key']])[-50:]
                n += 1
            else:  # (a broken file: out of the library, the show goes on)
                print('not readable, removed: %s' % v['title'], flush=True)
                (self.library / (v['key'] + '.json')).unlink(missing_ok=True)
        sink.stdin.close()
        code = sink.wait()
        if copying:
            copying.join(10)
            for c in out:
                c.close()
        return code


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


def title(b):
    return '%s, %s, battle %d' % (b['date'], b.get('type', ''), b['number'])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('what', choices=('list', 'draw', 'play', 'run', 'stream'))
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
        tv.upkeep()
        for b in tv.to_draw():
            if a.count and n >= a.count:
                break
            n += tv.draw_one(b)
        print('%d drawn, %d in the library' % (n, len(tv.videos())))
        return 0
    if a.what == 'stream':
        a.out = channels_of(tv.streams)
    if a.what in ('run', 'stream'):
        def drawing():
            while True:
                tv.upkeep()
                todo = tv.to_draw()
                if todo:
                    tv.draw_one(todo[0])  # (the best first; a new one better than the rest goes before them)
                else:
                    time.sleep(60)
        threading.Thread(target=drawing, daemon=True).start()
    def stop(*_):  # (the service stopped: the game too)
        if tv.tell:
            tv.tell(getattr(signal, 'SIGKILL', signal.SIGTERM))
        os._exit(0)
    signal.signal(signal.SIGTERM, stop)
    while True:
        code = tv.play(a.out, a.count)
        if a.what != 'stream' or a.count:
            return code
        time.sleep(3)  # (the copying stopped: again, the channels kept)


if __name__ == '__main__':
    sys.exit(main())
