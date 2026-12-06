# Dedicated servers

A dedicated server is OpenTM2 running with no window and no sound, hosting one online server around the clock. It
plays the matches like any host (the same rollback netcode, the same state checks) but has no player of its own: it
only watches. Players join it from the server list as they join a player's server.

This is the first step. The server hosts, starts a match when its players are ready, and goes back to its lobby
after each match. What comes next is at the end.

## Running one

```
OpenTM2.exe --dedicated
```

It needs the same first-time setup as the game (the `ui/` folder made from the discs). It signs in as its own
profile, `Server` (made the first time), and hosts at once.

Its settings are in `dedicated.ini` next to the executable:

```
name = My dedicated server
max_players = 8
lan = 0
```

- `name`: the server's name in the list.
- `max_players`: 2 to 16.
- `lan`: 1 for the LAN list only, 0 for the internet's.

The match settings (arena, lives, rules) are the `Server` profile's, as a player's server uses its host's profile.

## What it does

- **Hosting:** the server is in its own lobby as a spectator, so it never takes a car.
- **The start:** when two players or more are in and every one of them is ready, the countdown starts by itself.
- **The match:** played in real time, as a player's host would. Nothing is drawn: the battle runs, its pictures are
  skipped.
- **After the match:** the results stay up for 8 seconds (nobody presses a button on a server), then it is back in
  its lobby for the next match.
- **Movies:** none.
- **Texture banks:** the server keeps them in memory as the players' graphics cards do, so the game makes the same
  choices on every machine (any mix of cars, room for a boss) and the players can use its state.

## Testing

`tools/test/net_lobby.py --dedicated FILE` makes machine 1 a dedicated server with that `dedicated.ini`; the other
machines join it and play, as in the other network tests.

## Next

1. **A player in charge:** the first player in becomes its owner and runs it from their own lobby as if it were
   their server (settings, playlist, Start, kicks, Make host).
2. **A shared pool:** the master servers keep a list of free dedicated servers. Hosting offers "Dedicated (N
   available)"; a server in use is taken from the count and is free again once nobody is left on it.
3. **Linux:** a build for a Linux server, and how many servers one machine can run.
