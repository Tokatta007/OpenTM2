"""The open servers in a Discord channel: one message, edited as the servers change (the master writes tm2_servers.json
every 10 s, tools/master/master.c). Run on ONE master only (the droplet), as a service (discord_setup.sh).

The webhook's URL is a secret (anyone holding it can post in the channel): it is read from a file only the service can
read (/etc/tm2-master/discord_webhook), never from the command line or the repo.

    python3 discord_servers.py [servers.json] [webhook file]
    python3 discord_servers.py --print [servers.json]     (the message only, nothing sent: tests)

Standard library only (the droplet's python3)."""
import json
import os
import sys
import time
import urllib.error
import urllib.request

SERVERS = '/var/lib/tm2-master/tm2_servers.json'
WEBHOOK = '/etc/tm2-master/discord_webhook'
STATE = '/var/lib/tm2-master/discord_message_id'  # (the message edited: posted once, again only if it was deleted)
EVERY_S = 30
REFRESH_S = 600  # (unchanged: edited anyway now and then, so "updated" stays true)
STALE_S = 60     # (the master's file older than this: the master is down, said so)

GAMES = ['Challenge Match', 'Co-op Tournament', 'Survival', 'Versus Tournament']
MODES = ['Last Car Standing', 'Deathmatch', 'Juggernaut', 'Gun Game', 'Hunted', 'King of the Hill']
ARENAS = ['random arenas', 'Los Angeles', 'Moscow', 'Paris', 'Amazonia', 'New York', 'Antarctica', 'Holland', 'Hong Kong',
          'Suicide Swamp', 'Cyburbia', 'Roof Tops']
REGIONS = {'NA': 'North America', 'SA': 'South America', 'EU': 'Europe', 'AF': 'Africa', 'AS': 'Asia', 'OC': 'Oceania'}


def plain(text):
    """A player's text, shown as typed: Discord's markdown characters escaped (mentions are off in the payload)."""
    out = ''
    for c in str(text).strip():
        out += '\\' + c if c in '\\*_~`|>#[]()<-' else c
    return out


def arena(a, name=''):
    if a >= 100:  # (its name: hosts from v1.1.29)
        return f'Mod: {plain(name)}' if name.strip() else 'a mod arena'
    return ARENAS[a] if 0 <= a < len(ARENAS) else 'random arenas'


def what(s):
    g = s['game']
    if g == 0:
        mode = MODES[s['mode']] if 0 <= s['mode'] < len(MODES) else 'Challenge Match'
        return f"Challenge Match, {mode} on {arena(s['arena'], s.get('arena_name', ''))}"
    if g == 1:
        t = s['type'].strip().capitalize()  # ("LEVEL 3", "CUSTOM, 5 STAGES")
        return f'Co-op Tournament, {t}' if t else 'Co-op Tournament'
    return GAMES[g] if 0 <= g < len(GAMES) else 'Online'


def message(data, now):
    every = data.get('servers', [])
    free = sum(s.get('pool') == 2 for s in every)  # (a dedicated server nobody is on: counted, not listed)
    servers = sorted((s for s in every if s.get('pool') != 2), key=lambda s: (-s['players'], s['name'].lower()))
    lines = []
    # (right under the summary, before the list: always said, none free too)
    dedicated = f"**Available dedicated servers: {free}**" if free else 'No dedicated servers open right now.'
    if now - data.get('updated', 0) > STALE_S:
        lines.append('The server list is down right now. The in-game browser may still work.')
    elif not servers:
        lines.append('No servers open right now.')
        lines.append(dedicated)
    else:
        players = sum(s['players'] for s in servers)
        lines.append(f"**{len(servers)} {'server' if len(servers) == 1 else 'servers'} open, "
                     f"{players} {'player' if players == 1 else 'players'}**")
        lines.append(dedicated)
        for s in servers:
            marks = []
            if s['locked']:
                marks.append('🔒 password')
            if s['ranked'] == 1:
                marks.append('Ranked')
            if s['mods']:
                marks.append('mods')
            state = 'in a match' if s['playing'] else 'in the lobby'
            where = REGIONS.get(s['region'], '')
            head = f"{'🟢' if s['players'] < s['max'] else '🟠'} **{plain(s['name']) or 'Server'}**  {s['players']}/{s['max']}"
            if s.get('pool') == 1:  # (one of the dedicated servers, with players on it: the user's 2026-12-29)
                head += ' (Dedicated Server)'
            lines.append('')
            lines.append(head)
            detail = f"{what(s)}, {state}" + (f", {where}" if where else '') + (f" ({', '.join(marks)})" if marks else '')
            lines.append(detail)
            every = [w for w in s['who'].split(', ') if w.strip()]
            # (a spectator: "name:s", since v1.1.36; the user's 2026-12-27: a row only when someone watches)
            who = [w.rsplit(':', 1)[0] if ':' in w else w for w in every if not w.endswith(':s')]
            watching = [w[:-2] for w in every if w.endswith(':s')]
            if who:
                lines.append('Players: ' + ', '.join(plain(w) for w in who))
            elif s['host'].strip():
                lines.append('Host: ' + plain(s['host']))
            if watching:
                lines.append('Spectators: ' + ', '.join(plain(w) for w in watching))
    lines.append('')
    lines.append(f'Updated <t:{int(now)}:R>')
    text = '\n'.join(lines)
    if len(text) > 1990:  # (Discord's 2000 letters)
        tail = '\n...and more in the game\'s browser.\n' + '\n'.join(lines[-1:])
        text = text[:1980 - len(tail)].rsplit('\n', 1)[0] + tail
    return text


def send(url, method, body):
    req = urllib.request.Request(url, data=json.dumps(body).encode(), method=method, headers={
        'Content-Type': 'application/json', 'User-Agent': 'DiscordBot (https://github.com/Tokatta007/OpenTM2, 1)'})
    with urllib.request.urlopen(req, timeout=15) as r:
        return json.loads(r.read() or b'{}')


def post_or_edit(hook, text):
    body = {'content': text, 'allowed_mentions': {'parse': []}}
    mid = ''
    try:
        with open(STATE) as f:
            mid = f.read().strip()
    except OSError:
        pass
    if mid:
        try:
            send(f'{hook}/messages/{mid}', 'PATCH', body)
            return
        except urllib.error.HTTPError as e:
            if e.code != 404:  # (404: the message was deleted: a new one)
                raise
    made = send(hook + '?wait=true', 'POST', body)
    with open(STATE, 'w') as f:
        f.write(str(made['id']))
    print(f"discord: posted a new message ({made['id']})", flush=True)


def load(path):
    try:
        with open(path, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return {'updated': 0, 'servers': []}


def main():
    args = sys.argv[1:]
    if args and args[0] == '--print':
        print(message(load(args[1] if len(args) > 1 else SERVERS), time.time()))
        return
    servers_path = args[0] if args else SERVERS
    with open(args[1] if len(args) > 1 else WEBHOOK) as f:
        hook = f.read().strip().split('?')[0].rstrip('/')
    if not hook.startswith('https://discord.com/api/webhooks/') and not hook.startswith('https://discordapp.com/api/webhooks/'):
        sys.exit('discord: the webhook file does not hold a Discord webhook URL')
    shown, shown_at, wait = None, 0, EVERY_S
    while True:
        now = time.time()
        text = message(load(servers_path), now)
        body = text.rsplit('\n', 1)[0]  # (the "updated" line aside: a change is a change of the list)
        if body != shown or now - shown_at >= REFRESH_S:
            try:
                post_or_edit(hook, text)
                shown, shown_at, wait = body, now, EVERY_S
            except urllib.error.HTTPError as e:
                print(f'discord: {e.code} {e.reason}', flush=True)  # (never the URL: it is the secret)
                wait = min(wait * 2, 600) if e.code != 429 else max(EVERY_S, float(e.headers.get('Retry-After', EVERY_S)))
            except (urllib.error.URLError, OSError, ValueError) as e:
                print(f'discord: not reached ({type(e).__name__})', flush=True)
                wait = min(wait * 2, 600)
        time.sleep(wait)


if __name__ == '__main__':
    main()
