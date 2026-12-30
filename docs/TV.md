# OpenTM2 TV

Matches as video for a stream. First: replays drawn ahead of time into 60 FPS video files. Live matches later.

    OpenTM2 --tv <replay.tm2r> <video.mp4> [battle]     (its first battle, or that one: 1, 2, ...)

- `src/tv/tv.c`. The replay plays with the cinematic camera and no HUD (`replay_watch`, vplus/fixes.c), from the battle's
  first frame to its end, then the game closes: 0 when the video is ready, 1 when there is none.
- The video has its own clock (`rt_now_ns`): it stands still while a picture is drawn and goes on 1/60 s with each one
  written. The pacing, the in-between pictures, and the cameras read it, so a slow computer takes longer and loses nothing.
- The picture is what the window would show, overlays too, drawn off the screen at the window's size
  (`Psyz_VideoSetPresentCallback`, third_party/patches/psyz-43).
- The sound comes from the sound chip by the same clock, 735 samples a picture, not from the audio device. A mod arena's
  own looping sounds and the voice chat have streams of their own and are not in it.
- ffmpeg must be there (on the PATH, or `TM2PC_FFMPEG`): x264, crf 19 with 5500 kbit/s at most (Twitch's limit), AAC 160k. The picture and the sound are joined at the
  end; both working files are removed then.
- The picture settings are the video's own (Wobble None, 60 FPS, Farthest, the sharpest), whatever the computer's are, and
  the cameras come in the same order each time: the same replay gives the same video.
- The opening, as a match begins in the game: a card for 6.5 seconds (`tv_opening`, ui/options.c: the game type, the arena
  and what wins, then each player's portrait, name, and car; teams together, a border in the team's color), the globe
  turning to the arena (`vp_GlobeScreen`; the secret arenas are not on it), the line-up dealt, LOADING, and the match. The
  load itself is not in the video. The players come from the replay's settings, before its battle is loaded. A replay has
  the portraits from v1.1.38 on; an older one shows each car's own. Tests: `TM2PC_TV_TEST_INTRO=players,teams` (made up),
  `TM2PC_TV_NO_CARD=1`.
- `src/tv/director.c` picks the car: the fight, no parked cars, no old wrecks; a car wrecked while it is watched is kept
  to the end of that shot (3 seconds at least), and no new shot goes to a wreck. Each shot has a length of its own, 4 to 10
  seconds by chance (vplus/killcam.c; spectating too), and the car changes only at a shot's end. A change of shot is a clean cut, no in-between picture across it.
- The close (`tv_closing`, ui/options.c): the camera on the winner for "<NAME> WINS!" (`ui_winner_car`), the final scores
  for 8 seconds as the game's results show them, then the main menu's picture with YOU'RE WATCHING OPENTM2 TV for 6
  seconds (faded in over 3, out over 1.5), the menus' music under it: the break before the next battle's card. A replay that stops before its match was
  won has neither.
- A replay that does not play as it was recorded (another version's) gives no video.

The best play, slowly: between "<NAME> WINS!" and the final scores, 11 seconds of the match's best play (killcam.c, `slow`:
the most damage and the most kills in a short time; a double, triple, or quadruple kill counts for more and more), from
before it to a little after: at 50%, at 25%, or at 50% and then 25%. The battle is put back to a snapshot and played again
from the replay's own inputs, then put forward again; the log says whether every frame was as it was. Beside it a panel
(options.c, `tv_panel`): the play, Play of the Game, who won (a team: up to 8 portraits; a last car standing with 15 health
or less left: how much), the final score (teams: a part each, two to four; else the top three), or Match Awards. On the left
or the right third, straight or slanted, or the bottom quarter; the action is in the middle of the rest. Only the music is heard,
at its own speed. The shots are picked by chance, others in every video: never one of the last three, those shown less
likelier.

Tests: `TM2PC_TV_PANEL=kind,right,slant`, `TM2PC_TV_SLOW_STYLE=0-2`, `TM2PC_TV_SLOW_SHOT=n`, `TM2PC_TV_SEED=n`,
`TM2PC_TV_NO_SLOW=1`, `TM2PC_TV_TEST_TEAMS=n`, `TM2PC_TV_PANEL_SHEET=path` (every kind into pictures), and
`TM2PC_TEST_NAMES=a,b,...` (the players' names, then the computer cars').

The day the match was played stands in the top right corner while it runs (`tv_date`); REPLAY only over the best play.

## The channel (`tools/tv/opentm2_tv.py`)

    python opentm2_tv.py list | draw | play OUT | run OUT       (its settings: tv.ini, described in the file)

- `draw`: each good match of the replay folders into the library, the best first, at the lowest priority. One that cannot be
  drawn is noted (`failed.json`) and not tried again.
- `play`: the videos one after another into a file or a stream's address, passed on as they are: no drawing, no encoding.
  By chance, the better a match the likelier, never one of the last six.
- `run`: both at once, for a server.
- Shown: a Challenge Match or a Versus Tournament's stage, online, two players or more, no computer cars, mod cars, or mod arenas,
  45 seconds to 20 minutes, played to its end, recorded by the version in tv.ini. A replay says all this itself from v1.1.38
  on ('B' and 'E' chunks, vplus/replay.c); an older one is left out.
- The score (0 to 100): wrecks and damage a minute, how many played, how close the end was, the length (3 to 10 minutes is
  best), a little more for a tournament.
- An update does not lose the videos: only the drawing needs the replay's own version. Draw what is worth keeping before
  the game in tv.ini is updated.
- The library keeps to `keep_gb`: the lowest scores go first, an old match a little sooner.

- Names: only one the website shows (`players` in tv.ini, its tm2_players.json) is shown; everyone else is PLAYER and four
  letters, made with a key of the library's own, the same in every video and not the website's alias. A name taken off the
  website: its videos are removed and drawn again. (To the game: `TM2PC_TV_NAMES`, a line a player.)
- Pages: UP NEXT names a match drawn before (its portraits, arena, game type, and players), given to the game as
  `TM2PC_TV_NEXT`; that match always follows. DOWNLOAD OPENTM2 AND JOIN THE CONTEST has the website's address. No page twice in a
  row while the library has another.

- Skins: every car is drawn, and sounds, as the game's own (`skin_original.c`, `mod_sounds.c`). A skin that is not here is
  not needed (`replay.c` `stand_ins`): it keeps its place in the match's list, its shape is in the replay's saved memory,
  and it is drawn as its car, in TV and in the game's own Replays. Needed: a mod car (character) that was driven and a
  mod arena that was played; without one the game says which and closes with 1.
- On a server with no graphics card (2 cores, Mesa's lavapipe, `SDL_VIDEO_DRIVER=offscreen`), at idle priority: 75 s of
  720p60 video in 555 s, 7.4 times its length, 27 MB (8 cars, 2026-12-29).

## The stream

    python opentm2_tv.py stream

- As `run`, to every channel in the streams file at once (YouTube, Twitch): one copy of the show at the speed it is watched,
  handed to an ffmpeg a channel. One that goes away is tried again, and never holds the others up; it comes back at a whole
  picture.
- The keys are in the streams file alone (`chmod 600`; one that others can read is refused): never on a command line, where
  every user of the computer can read them, nor in a log. Whoever owns the channels types them in.
- `busy` in tv.ini: while that command says somebody plays on the computer the drawing stands still, and goes on where it was.
- Tested with two receivers on one computer (2026-12-29): one closed and opened again, the other did not miss a picture.
  Not tested yet: YouTube and Twitch themselves.
- On the server (`tools/tv/deploy`): `opentm2-tv.service`, `tv.ini.example`, and `busy.sh`, which reads in the dedicated
  servers' logs whether anybody is on one of them, in a match or in its lobby. Tested there 2026-12-29 with a pretend player:
  the drawing stands still within seconds, takes no processor time until the player is gone, and goes on.
- A real match from the server (v1.1.38, 5 players, 4 of them with skins that were not on the drawing computer): 8267 frames, every
  one as recorded.
