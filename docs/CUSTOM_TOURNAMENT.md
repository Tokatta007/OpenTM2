# Custom Tournament

Local Play > Tournament > Custom Tournament: a tournament the player sets up, played like the game's (stages in a
row, lives carried, the globe between stages, bosses arriving at the end of a stage), without unlocking any of the
game's endings or drivers.

## The setup (kept in the profile, `[custom_tournament]`)

| Row | What |
|---|---|
| Stages | 6 or 8 |
| Stage N: Arena | any arena unlocked (the 8, then the secret ones), or Random (rolled when the tournament starts) |
| Stage N: Enemies | how many computer cars (capped by the arena's room), or Random (3 to 7) |
| Stage N: Bosses | none, 1 or 2; then Boss 1 / Boss 2: any driver (a boss or a regular one): they arrive once the stage's enemies are out ("BOSS BATTLE") |
| CPU Drivers | the roster: which drivers the enemies are drawn from at random (never a player's car): the 12, then Sweet Tooth (on at first), Minion and Dark Tooth (off at first) once unlocked; the bosses as ordinary enemies: Minion, and Dark Tooth in his first phase (no second stage: `portCarOptions` bit 10, decomp request 42, CUSTOM_TOURNAMENT_ANSWERS.md; once a stage, not beside his boss fight, where his textures fit). In place of "Bosses as regular contestants" (2026-11-20): an older profile's switch becomes the two bosses' rows, Sweet Tooth on |
| Difficulty | as the tournament's; the lives too: 3 for the run (3 players 2, 4 players 1), or at every stage with Lives "per level" (it has no saves, so "per tournament" is the same as "per run") |

The roster offers only unlocked drivers. A Versus Tournament server (Network Play) has its own setup on the same page,
kept in the profile's `[versus_tournament]` section and starting from the original 8 levels (2026-11-20); the
Custom Tournament's is `[custom_tournament]`. The Versus setup also has (the user's 2026-12-05): **Player Drivers**
(the cars the players may pick in the lobby and its car select, kept for the whole tournament; one Roadkill .. Outlaw 2
driver at least; a car it has off goes to Random, as a Challenge Match's Drivers rows; `versus_players_off`) and
**Sudden death** with its start and end, as a Last Car Standing game type's, in every stage and its boss round
(`versus_sudden_death`, `_start`, `_end`; vplus/fixes.c `ui_versus_sudden`). A stage set to 2 bosses has a 2-boss
round (the user's 2026-12-05): the wheel draws two different players, one per boss, a team against the stage's
winner (one side for the round's end and sudden death, no hits on each other; +10 each when they win, both car 14 in
the stats). With only one other player, one boss. No saving: that stays the
tournament's. No scoreboard (held or on the results), as the tournament and Survival: only Challenge Matches and
online have it.

The defaults are the game's tournament: its 8 arenas in order, Minion after Amazonia, Dark Tooth last.

## How it runs (ui/options.c, vplus/fixes.c)

- Each stage is a Challenge Match (mode 3, Last Car Standing) on the stage's arena: `battle_match()` returns the
  stage's setup while a custom tournament runs (`battle_match_override`). The game's own tournament mode is not used:
  its level number is also the arena, and the game ties Minion, Dark Tooth, the next-level text, the Easy stop and the
  ending to it.
- The cars are chosen once (car select at the start); each next stage goes straight to the opponents' screen
  (`ui_AiSelect`: drawn from the roster), the globe and the line-up.
- **Lives:** each player's are carried from stage to stage (`ui_tour_lives`, read by `vp_lives_match_start`); the
  computer cars have one each. A player out in co-op comes back at the next stage with one life.
- **Between stages:** the globe with the next arena's name, then the line-up of the opponents' cards (not the players',
  as the tournament's).
- **Bosses:** loaded as the last opponents and parked out of play (`vp_boss_wave`, Survival's `ai_out_of_play`).
  When the others are out the game's "won" is held back, and 2 seconds later the bosses come in ("BOSS BATTLE"); the
  stage is won once they are out too. Dark Tooth's fight on any arena as Survival's (`portCarOptions`
  bit 6, texture banks); each boss only while the match has room for it.
- **2-4 players:** together against the computer cars, as the tournament's co-op: no teams or team colors; the
  port's 2-4 player rules count the players as one side (`ui_tour_on` in `vp_duo_frame`).
- **Between stages:** no results screen (the user's, 2026-11-13: a tournament is surviving to the next stage). A won
  stage goes straight on (the game's own end text, then the next stage's opponents); the match still counts for Stats
  (matches, wins, kills, deaths, damage). A lost stage: GAME OVER with RESTART (the setup's lives again) / QUIT. The
  last: TOURNAMENT WON! (or the final battle's winner) with FINISH, then back to the page.

## Online: custom co-op tournament

Network Play's Host Server, Co-op Tournament, Game settings: **Tournament: CUSTOM** (beside NEW and LOAD), then
**Stages** opens this page (as Local Play's: arenas, enemies, bosses, drivers, difficulty). The user's rules
(2026-11-12):

- **Lives:** as the tournament's: 2 players 3 each, 3 players 2 each, 4 players 1 each (a player out comes back at
  the next stage with one); the final battle after the last stage, one life each.
- **No joining** once it has started (as the online co-op tournament), and **no saves**.
- The host rolls the random arenas and enemy counts and sends them (`NetSettings.vt`, `vt_arena`, `vt_enemies`,
  `tour_custom`); each stage starts from the host's state (`coop_custom_begin`, `netplay_each_battle`).
- Between stages: no results; a won stage straight on, on every machine. A lost one: the host's RESTART / QUIT, the
  others "WAITING FOR <host>" with QUIT (leave the server), as the online co-op tournament (`net_tour_choose`).
- After the final battle (or EXIT / QUIT): everyone back in the server's lobby.

## To come

- Mod drivers as bosses on this page.

## Mod Tournaments (docs/MODDING.md 7)

They run on this same run: the pack's setup takes the place of the profile's (`battle_tour_override`), `trun.pack` on.

- **Local Play, 1 to 4 players:** as a Custom Tournament. Between stages CONTINUE / SAVE / EXIT. The winner's ending goes
  to every signed-in player's profile.
- **Saves:** five slots of their own (`[mod_save1]` to `[mod_save5]`: the pack's uid, the stage, whose cars, each
  player's car and mod car, who played), made in player 1's profile, loaded from the Mod Tournament page.
- **Online:** the Co-op Tournament's settings, Tournament: MOD. The host sends the pack's uid (`tour_custom` 2,
  `tour_pack`), every machine has that mod (a server's mods include its tournaments), and reads its stages, cars, texts,
  and endings itself. The computer cars' random picks start each stage from the match's seed (`pack_online_seed`). A
  stage won: its CONGRATULATIONS! screen, then the host's CONTINUE / SAVE / EXIT, the others waiting
  (`net_tour_choose`). The boss's text goes on with the host's press (`story_wait`). SAVE is an online save in the
  host's profile: a server goes on from it (Start from) with the same players, by their profiles.

Tests: `TM2PC_NET_TOUR_PACK=1` hosts the first pack that is on (2: from its first save), `TM2PC_TEST_TOUR_SAVE=1` takes
each SAVE by itself, `TM2PC_TEST_WIN_EVERY=600` wins each stage.

Tests: `tour` (6 stages won, Minion's wave on stage 4), `tour_dt` (Dark Tooth as stage 1's boss).
