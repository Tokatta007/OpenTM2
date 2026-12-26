# Dedicated servers

A dedicated server is OpenTM2 running with no window and no sound, hosting one online server around the clock. It
plays the matches like any host (the same rollback netcode, the same state checks) but has no player of its own: it
only watches. Players join it from the server list as they join a player's server.

The server hosts, one of its players runs it as their own (its host), and it goes back to its lobby after each
match. What comes next is at the end.

## Running one

```
OpenTM2.exe --dedicated
```

It needs your PlayStation disc's `.cue` (`--game=FILE` the first time), and makes its menu pictures from it at its first
start, with no window. It signs in as its own profile, `Server` (made the first time), and hosts at once.

Its settings are in `dedicated.ini` with the game's own (next to the executable; on Linux, `~/.local/share/OpenTM2`):

```
name = My dedicated server
max_players = 16
lan = 0
pool = 0
port = 27520
```

- `name`: the server's name in the list.
- `max_players`: 2 to 16 players. The server itself is not one of them.
- `lan`: 1 for the LAN list only, 0 for the internet's.
- `pool`: 1 to offer it to players who host (the shared pool, below). 0: an ordinary server in the list.
- `port`: its UDP port. Each server on one machine needs its own.
- `mods_mb`: how many MB of mods its host may send up to it (below). 100 if not set (50 before v1.1.33); 0 turns it off.
- `lobby_minutes` (pool servers): minutes in the lobby with no match before everyone goes back to the server list.
  20 if not set; 0 turns it off.
- `claims` (pool servers): a folder the servers on one machine share, so a player hosts only one of them. On Linux
  `../claims` if not set (setup.sh's servers: `/var/lib/opentm2/claims`); none on Windows.

These, with the `Server` profile's match settings (arena, lives, rules), are its defaults: what the first player in
finds, and what it goes back to whenever nobody is left on it.

A newer version installs itself, at the start or while nobody is on the server (it looks every 15 minutes).

### On a Linux server

`tools/dedicated/setup.sh` sets up one or more on Debian or Ubuntu (22.04 or later, x86-64), kept running by systemd:

```
sudo sh setup.sh "Twisted Metal 2 (USA).cue" 2 "My servers"
```

Their UDP ports are 27531 and up, and they are in the shared pool (below). A match of 16 takes about 400 MB of memory and a
quarter of a modern CPU core; an empty server, about 100 MB and almost nothing.

## What it does

- **Hosting:** the server takes no slot and no car: up to 16 players, and the server.
- **Its host:** the first player in hosts the server from their own lobby as if it were theirs, and the lobby and
  the server list show them as its host. Select edits everything a host sets: the game and its settings, single match
  or playlist (its matches, the vote), the server's name, Public / Private and its password, voice chat, laggy
  players, the kill cam, slots, and teams. Back to server sends it to the server, which plays it for everyone. None of
  it is written to the host's own profile. On a player's page: Kick from server, Ban from server, and Make host (they
  host it from now on). When the host leaves, the player there longest takes over, with the server's game as it is.
  When nobody is left, the server goes back to its defaults.
- **The start:** only the host's Start (Start again stops it). Ready only shows who is ready; everyone is not ready
  on joining and after each match.
- **The match:** played in real time, as a player's host would. Nothing is drawn: the battle runs, its pictures are
  skipped.
- **After the match:** the results stay up for 8 seconds (nobody presses a button on a server), then it is back in
  its lobby for the next match.
- **Mods:** the host's mods that are on (skins, characters, arenas) go up to the server when they start hosting it,
  up to `mods_mb` in all (the rest left out, and the host told). Once they are in, they are the server's mods: every
  player is asked to download the ones they lack, as from a player's host. They stay while anyone is on the server
  and are deleted when nobody is left (or at the server's next start, if it stopped before).
- **Co-op Tournaments:** where a host chooses (CONTINUE / EXIT after a level, RESTART / QUIT after a lost one, the
  bosses' texts), the player hosting the server does, and the others wait for them. If they leave, the next host chooses.
  NEW and CUSTOM only: no saves, and no Mod Tournaments (a server on your own PC has both).
- **Movies:** none.
- **Texture banks:** the server keeps them in memory as the players' graphics cards do, so the game makes the same
  choices on every machine (any mix of cars, room for a boss) and the players can use its state.

## The shared pool

With `pool = 1`, Host Server shows "Hosted on: Dedicated (N available)" to every player of the same version. Choosing it
and Create server joins a free one and gives it their game (name, Public or Private, settings, playlist): they are its
host. A free one is not in the server list, only
counted ("Dedicated servers available" in the game and in Discord); one in use is listed. When nobody is left on it, it is free again. If two players
ask at once, the first one in has it and the other gets the next free one. With none free,
"Dedicated (0 available)" and Create server are gray: the player changes the row to This PC to host it themselves.

A player hosts one at a time: one whose address already hosts a pool server on that machine is told "You already host
a dedicated server." A pool server left in its lobby for `lobby_minutes` with no match started warns everyone a minute
before, then sends them back to the server list, free for others again.

The server says so itself in its listing, so the master servers need nothing new.

## Testing

`tools/test/net_lobby.py --dedicated FILE` makes machine 1 a dedicated server with that `dedicated.ini`; the other
machines join it and play, as in the other network tests. The owner's test switches: `TM2PC_NET_TEST_OWNER_ARENA=A@MS`
(the owner's arena A, MS after its game started) and `TM2PC_NET_TEST_OWNER_HAND=MS` (the owner hands the server to the
last machine in), `TM2PC_NET_TEST_OWNER_PLAY=N` (with OWNER_ARENA: the game too, 1 the Co-op Tournament), and `TM2PC_NET_TEST_OWNER_GAME=MS` (the name TEST SERVER, Private with the password `abc`, kill
cam 2 shots, a playlist of 4 with the vote), each on the machines that may be the host (`--machine-env K:...`; the
others then need `TM2PC_NET_JOIN_PASSWORD=abc`).
