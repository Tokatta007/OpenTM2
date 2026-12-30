# Mods: design (draft for review, 2026-10-15)

**Built so far (2026-10-25):**
- The scan and the checks of section 9 (`src/mods/mods.c`): every `mods/<kind>/<mod>/mod.ini` at start (a problem in
  tm2pc.log, the mod skipped); `tm2pc --check-mod <folder>` prints every problem of one folder.
- Skins, offline (`src/vplus/mod_cars.c`): each skin without a problem is the decomp's mod car 0x20 + m
  (`TM2_PORT_CAR_NUMBERS`, `portModCars`: its base car's stats, special, sounds and hit box); car select's carousel
  offers it right after its car (showing the base's turning car and portraits for now); a human on a skin gets its
  car.dmd / car.tms through `portCarSource`. Not yet: the skin's own car-select model and portraits, the 2-4 player
  car select, Options > Mods (every mod without a problem is on), online.
- Guides: `assets/mods/README.txt`, `assets/mods/skins/_TEMPLATE/GUIDE.txt` (complete), `assets/mods/arenas/_TEMPLATE/
  GUIDE.txt` (files and route rules; arenas are not loaded yet: what loading them needs is in `docs/ARENA_LOADING.md`).
- Tests: `TM2PC_TEST_P1_SKIN=m` (player 1 on skin m), `TM2PC_MODS_DEBUG` (the carousel's children, its steps).
- The user's decisions (2026-10-25): Select cycles a car's looks in every car select (skins out of Left/Right; mod cars
  at the end of Left/Right); a skin's own name, portraits (`portrait_1/2.bmp`) and CAR INFO (`carinfo.bmp`, 640 x 480);
  Options > Mods split by kind with On/Off (`[mods]` in tm2pc.ini by uid) and a grayed mod's reason; online: the
  server's mods downloaded on joining after a pop-up, a size limit (default 100 MB; 50 before v1.1.34) in Online Settings. (Built on branch
  mods-select-and-page: untested until the user's playtest ends.)
- Online (branch mods-select-and-page): `src/mods/mod_files.c` (each kind's allowed file names, content checks: DXSP /
  TXSP / BMP / WAV / text, size limits, FNV-1a fingerprints, the receiver's staging folder; `tm2pc --test-mod-download
  <mod> <game folder>` passes: install, a changed byte, a path in a name, a program as a model, the limit);
  `src/net/lobby_mods.c` (the host's skins that are on = the server's list, LM_LIST / ASK / FILES / PART / FAIL on the
  lobby's reliable channel, 8 KB a frame; the joiner's Server Mods page: Download or Leave; a failure leaves the server
  with the reason in the chat); a player's skin = the server list's index (LobbyPlayer.skin, LobbyStart.skin); while in
  a server only its mods are on and skins are numbered in its order (every machine the same numbers). Not yet: the
  browser's "mods" column (the LAN / master listing carries no mod list: a master protocol change), mod cars and arenas
  online. Tests: `TM2PC_NET_AUTOMODS=1` accepts the pop-up.
- Characters (2026-10-26): `mods/characters/<id>` (`[character] base = <car>`, portraits required) are mod cars like
  skins (the same table, `vplus/mod_cars.c`: `mod_car_is_character`, `mod_characters`, `mod_character`), but their
  own cars in Left / Right at the end of the portrait row (the user's: after Spectre, or after Dark Tooth with "secret
  cars last"), in the 1-player carousel (`vplus/fixes.c` `car_order`, the opening's step) and the 2-4 player car
  select (`grid_car` / `roster_n`); their own name, portraits and in-match model and textures; for now their base's
  stats, special, sounds, hit box and turning car in car select. Online they travel as skins do (the host's list, a
  player's mod as the list's index). Stats and size of their own: decomp request 70 (CAR_PROFILES.md; PER_CAR_PLAN.md E.2's
  `portCarProfile`). Guide: `assets/mods/characters/_TEMPLATE/GUIDE.txt`. Test characters:
  scratchpad `make_test_character.py` (the recolored Spectre with rotated portraits).
- Characters' sounds, computer drivers and endings (2026-10-30, the user's):
  - **Sounds:** `engine.wav` and `special.wav` (PCM, 8000 to 48000 Hz, at most 4 and 6 seconds) are read and encoded
    as the SPU's ADPCM (`src/mods/mod_wav.c`) into a bank of the port's per character, 512 KB, read at its first use
    (`src/vplus/mod_sounds.c`). PSY-Z patch 22 (`Psyz_SpuSetVoiceBank`, `Psyz_SpuSetVoicePitchScale`) lets a voice
    decode from that bank instead of SPU RAM, so the game's 512 KB are never touched and any number of characters can
    have sounds. At each key-on (`runtime/hw.c`) the decomp's tags (request 87: `portVoiceCar`, `portVoiceKind`) say
    whose engine or special the voice plays; a character's voice plays its file with the game's volume, envelope,
    reverb and pitch, the pitch scaled so the file plays at its own rate at the pitch the game starts it with. The
    engine loops; the special plays once, whole (since 2026-12-14). Not match state. Linked 2026-10-30 (decomp 3acd36c),
    checked in a match on a Spectre-based character: its engine from its file on its own voice, each of 4 specials
    fired from its file (two voices each, as Spectre's), other cars' sounds untouched (`TM2PC_SOUND_TRACE=1`). Tests: `tm2pc --test-mod-sound <folder> <out.wav>` (the files through the SPU: checked, each at its
    rate, the engine looping), `TM2PC_TEST_MOD_SOUND=<mod>,<kind>,<sample or *>`, `TM2PC_MOD_SOUND_DUMP`.
  - **The computer driver:** `[ai]` in mod.ini (not a separate ai.ini): hunt, attack and their hurt values, the three
    moods' times, retaliate, pass, patience: stats-block fields through `portCarProfile` (CAR_STATS.md 2; checked in a
    match: every value and the derived retaliation budget in the record). `fire_chance` goes to
    `portSpecialProfile[m]` byte 5 (request 87, linked: in a Challenge Match the character's driver had its 80, stock
    cars 35; the game's first computer car there always gets 100, any car). `TM2PC_AI_TRACE=N` with
    `TM2PC_MODS_DEBUG=1` prints each computer car's (`fire`).
  - **Endings:** a character's `portModCars[m].ending_movie` is a name of the port's (`\MODS\ENDING<m>`), which the
    wrapped `moviePlayEnding` (`ui_MoviePlayEnding`) shows as the port's page: `ending.bmp` or the portrait, "<NAME>
    WINS", `ending.txt`. A skin's is its car's movie. A win with a character earns its ending in the profile
    (`[mod_endings]`, by uid) and never its base's (before: the settings byte, the base's ending and its unlocks).
    Options > Movies has a Mods box while a character is on (the grid nine wide), its page the characters' endings,
    locked until earned. Tests:
    `TM2PC_ENDING_PAGE=1 --ui-shot 57,<k>,WxH,file.bmp` (the k-th character's page), `TM2PC_ENDING_SHOT`.

What players will be able to add, how a mod is laid out, what each kind must supply, how mods are turned on, and how
they travel online. Written to be reviewed with the user before anything is built; the open questions are at the end.

## 1. What can be modded

| Kind | What it adds | First version |
|---|---|---|
| **Character** | a new driver and car: stats, a special, art, sounds, an ending | yes |
| **Skin** | another look for an existing car: same stats, special, sounds and hit box | yes |
| **Arena** | a new map: geometry, textures, routes for computer cars, pickups, start points | yes |
| **Tournament pack** | a ready-made tournament: arenas in order, opponents, bosses, text between levels, endings | yes |
| **Voice pack** | lines of speech, each about a car (later: an arena, a skin): boss intros for now (section 13) | yes |
| Game type, textures of existing arenas, music packs | | later |

**Mods are data only.** A mod holds pictures, models, sounds, movies and text files the game reads; never programs or
scripts. That is what lets mods download by themselves online without being a way to spread viruses (section 8). A
new kind of special or game rule needs new code in the game itself; with demand, more special templates can be added
to the game for mods to use (section 4.3).

## 2. The mods folder

Next to the game:

```
mods/
  characters/
    _TEMPLATE/            a complete example and the guide (GUIDE.txt), copied to start a new character
    <your-character>/
  skins/
    _TEMPLATE/
    <your-skin>/
  arenas/
    _TEMPLATE/
    <your-arena>/
  tournaments/
    _TEMPLATE/
    <your-pack>/
```

Each mod is one folder with a `mod.ini` (its manifest) and its files. A download that bundles several (e.g. a
Twisted Metal 1 pack: characters, arenas and a tournament) is just several folders, each in its kind's folder; the
manifests name each other (`requires`).

**`mod.ini`, every mod:**

```
[mod]
id = tm1-mr-grimm            ; the readable name the author picks: lowercase letters, digits, '-'
uid = 3f9c2a7e5b1d4c08a6e2f0b9d7c4e1a2   ; made once by the mod tool (128 random bits), never changes
name = Mr. Grimm (Twisted Metal 1)
kind = skin                  ; character, skin, arena, tournament
version = 1.0
author = ...
game_version = 1             ; the mod format it was made for (the game refuses newer ones it cannot read)
requires =                   ; other mods' ids this one needs (a tournament pack's characters and arenas)
pack = PlayStation Mascots   ; optional: the pack it came in, as shown (since v1.1.32)
pack_id = playstation-mascots ; optional: what groups a pack's mods (lowercase letters, digits, '-')
```

**Packs (since v1.1.32):** a pack is one folder in a kind's folder, holding a `pack.ini` (and no `mod.ini`) and its
mods' folders, each a whole mod as usual:

```
mods/skins/Test Pack 1/
    pack.ini                 ; [pack]  name = Grim Colors   (shown; else the folder's name)
                             ;         id = grim-colors     (optional; else made from the folder's name)
    grim-blue/mod.ini ...
    grim-green/mod.ini ...
```

Remove the pack's folder to remove the whole pack. Mods outside a pack folder can also name a pack with the
`pack` / `pack_id` lines above (a pack folder's `pack.ini` comes first). Mods of one pack are listed together in
Options > Mods, under a row with the pack's name, how many mods it has, and one On/Off switch for them all. Each mod under it keeps its own switch, to leave
one out. The pack row reads On when every mod in it that can be used is on. Nothing else changes: each mod still loads,
is checked, and goes online on its own. A `pack_id` with other characters is ignored (the mod is listed by itself).

`name` is shown whole in the port's own screens (car select, Options > Mods). The game's own screens print it with
the game's font into a fixed number of letters, so they get its first 16 letters, as a profile name's limit (a
character's target panel name: its first 15). Keep the start of a long name meaningful: "Mr. Grimm (TM1)" over
"Twisted Metal 1's Mr. Grimm".

**Telling mods apart, with no list of every mod:** no central registry is needed.

- `uid` is 128 random bits that `OpenTM2.exe --new-mod <kind> <id>` writes when a mod is created (copying `_TEMPLATE`
  by hand leaves it empty, and the game will not turn the mod on until it has one). Two mods made anywhere never share
  one by chance.
- `version` is the author's; the game does not trust it alone. **What a mod is** = its `uid` plus a **hash of its
  files** (computed by the game). Online, a server lists uid + hash; joining players need exactly those.
- Two mods with the same `id` but different `uid`s are different mods; the menus show the author next to the name.
- Two folders with the same `uid` are one mod to the game, so only the first can be turned on; Options > Mods says
  why for the other. With the same `id` too, it is two copies ("keep one"). With a different `id`, it is usually a
  copied folder made into a new mod: a new mod needs its own `uid`, so make it with `--new-mod` and copy the files in
  (all but `mod.ini`).
- **A new version of a mod** keeps its `id` and `uid` and changes its files (and `version`, if you like). Players
  replace the old folder with it and keep their on/off choice and progress.
- Profiles, stats and tournament progress keep mods by `uid`, so a renamed or updated mod keeps its progress.
- A public mod list or website can come later (for finding mods); the game never depends on it.

## 3. Turning mods on: Options > Mods

- The page lists every mod found in `mods/`, a page per kind (characters, skins, arenas, tournaments), with an on/off
  switch each, its author and version. A page shows up to 519 mods (127 before v1.1.34); past that its last row says more did not fit.
- A mod with a problem is listed grayed with the reason ("missing car model", "stats out of range", "needs
  tm1-suburbs"), and cannot be turned on. The game checks every file when it starts (section 9).
- **On** means it shows up everywhere its kind does:
  - characters: every car select, the opponent pickers (Challenge Match, Survival, Custom Tournament), Random;
  - skins: a choice on the car's page in car select (the original look or the skins that are on);
  - arenas: every arena list (Challenge Match, Survival, Custom Tournament), Random;
  - tournament packs: Local Play's Tournament menu, Mod Tournament (section 7).
- Two skins for the same car are fine (both choosable). Two folders of the same mod (the same `uid`): the first is
  used and the other is grayed with the reason (section 2).
- The choice is kept in `tm2pc.ini` (`[mods]`), for every profile on the PC.

## 4. Characters

### 4.1 What a character folder holds

| File | What | Notes |
|---|---|---|
| `mod.ini` | manifest (section 2) and `[character]`: name, base car, special template, stats, colors | section 4.2 |
| `car.dmd`, `car.tms` | the car's model and textures, the game's own formats (as on the disc) | a converter from common 3D formats is a tool to write (section 10) |
| `hd_0123abcd.bmp` (optional, skins too, since v1.1.34) | sharper pictures of the car's textures: each named `hd_` and the key of the texture it is for, as a texture pack's (section 8.3; `mods/textures/_EXPORT` writes each car's into `cars/<id>`). BMP, 24-bit, up to 512 x 512; twice or four times the original is best. 100 at most | only the colors change: see-through places stay the original's. They travel with the mod online (each player then sees them), and count toward its size. A team car's repainted body keeps the original's colors; while a car fades (invisibility) its original shows. Before a texture pack's picture for the same texture (`vplus/hd_textures.c`) |
| `carselect.dmd`, `carselect.tms` | the turning car in car select (optional: the in-game model is used) | the port draws mod cars turning in car select, loading only the one shown, so any number of mods can be on |
| `portrait_1.bmp`, `portrait_2.bmp` | the two car-select portraits, 64 x 128 | as `ui/cars/<car>_<n>.bmp` (Dark Tooth's are the first) |
| `carinfo.bmp` | the CAR INFO screen, 640 x 480: a picture the modder draws (ratings and story) | required for a character (the user, 2026-10-27); a skin may keep its car's |
| `plate.bmp` | the car's picture in the line-up, the lobby and the opponents page, 128 x 64 or larger in that shape | required for a character; a skin may keep its car's |
| `cockpit.bmp`, `wheel.bmp` (optional, skins too) | the first person camera's cockpit (Select + Up): the whole view, 320 x 240, see-through where it is pure magenta (255, 0, 255), and the steering wheel with the driver's hands, at most 320 x 260 (even sizes), the same see-through color | the wheel turns about its picture's middle with the car's steering, up to 28 degrees; `wheel_at = x, y` in `[character]` or `[skin]` puts that middle in the cockpit (160, 230 by default). Solid at 209..314, 18..52: the rear-view mirror goes there. `hole.bmp` (optional, at most 32 x 32, even sizes, the same see-through color): the bullet holes in the windshield, 2 below 50% health, 3 below 30%, 6 below 10% (without one: the game's own hole). At 16:9 the picture fills the view; on wider screens it keeps that size and the game shows past its sides. Solid at 209..314, 18..52 also means the HUD goes in the cockpit's screens (Customize HUD > Cockpit HUD): the messages (and the target, where Customize HUD > Target is Middle) at 97..193, 19..52, the speed at 97..139, 196..219 (the wheel and hands pass over it), and lives, health, energy, turbo, and weapons at 217..306, 188..230, so keep dark screens there. Without the mirror: the speed at the same place, the rest in a box (`vplus/cockpit.c`, 2026-12-20) |
| `bio.txt` | the Car Info text: driver, car, story | |
| `bio.*` (optional, since v1.1.32) | the bio read aloud (WAV, MP3, FLAC or OGG; a label before the name too: `crash_bio.wav`), as Twisted Metal 3 and 4 | on CAR INFO the menus' song stops, then half a second of quiet (`BIO_DELAY_MS` in `ui/options.c`; leaving CAR INFO sooner: no bio), and it plays once, at the Music volume; then quiet until CAR INFO is put away, when the song starts again (`ui/options.c` `bio_begin`); each PC's own. Skins too: a skin's own bio, or none (the song plays on; never its character's) |
| `engine.wav`, `special.wav` | engine loop and the special's sound (car select plays `special.wav` too); a skin may have its own `special.wav` (2026-12-14) | played from a bank of the port's (PSY-Z patch 22), not the game's sound RAM; the special plays once, to its end, even when its shot hits sooner |
| `scream.wav` (optional) | the death scream, at most 4 seconds (2026-11-30, RoRo's) | in place of the game's scream (`vplus/fixes.c` `vp_SoundPlay`, `vplus/mod_sounds.c`) |
| `special_2.wav` to `special_5.wav`, `scream_2.wav` to `scream_5.wav` (optional, since v1.1.32; 4 and 5 since v1.1.36) | more specials and screams: one of a car's plays at random each time | skins too (all but `engine.wav`); a car's sounds share its banks and are read as the match loads; the pick is each machine's own (no match state) |
| a label before a sound's name (optional, since v1.1.32) | `crash-laugh_special.wav`, `wilhelm_scream_3.wav`: the label (lowercase letters, digits and `-`) and `_`, then the name the game reads; `special_1.wav` and `scream_1.wav` are the first sound | every mod sound, arenas' `music.*` and `intro.*` too (`mods/mod_files.c` `mod_sound_of`); two files for one sound (`special.wav` and `special_1.wav`, `intro.wav` and `blimp_intro.wav`) fail the check, naming both |
| `ending.mpg`, `ending.bmp`, `ending.txt` | the ending: its video, picture and story | section 6 |
| `[ai]` in `mod.ini` (optional) | computer-car behavior: its moods, how often it fires | defaults from the base car |

### 4.2 Stats and the base car

**Built (2026-10-27):** the keys, ranges and units are in `assets/mods/characters/_TEMPLATE/GUIDE.txt` ("Stats"),
checked in `mods/mods.c` and handed to the decomp's `portCarProfile` (request 70, CAR_PROFILES.md). Computer cars drive characters: a
Challenge Match opponent picked by name, or Random with Options > Mods "Mod Cars in Random" (Challenge Match,
Custom Tournament, Survival; offline: online Random keeps the game's drivers; the game's Tournament never).

Every character names a **base car**, one of the game's 15. The base car gives everything the mod does not set, and
the special's behavior. `[character]` sets:

- **Stats** (the game's car stats, `CAR_STATS.md`): top speed, armor (HP), acceleration, braking, turning, mass,
  ram damage (`ram_damage`, 50..200 percent), special charges and recharge time. Each within limits so a mod cannot make an unbeatable car by accident; the menu
  shows the ratings as Car Info does.
- **Size:** track width, wheelbase, ride and roof height. **This is the hit box** (the game builds it from these
  numbers, `carBuildCollisionBox`): it should match the model.
- Name, team/radar colors, whether it starts unlocked (default yes). Team colors (built 2026-10-27, skins too): `team_paint =`
  the body texture's palette entries that take the team's color, as the game's cars (`vplus/team_paint.h`); without
  it the car keeps its own colors in team games. `team_strength`, `team_brightness`, and `team_lift` (percent; built
  2026-12-13) set how the paint takes the color: gray and black cars need more than the default 35, 100, and 0.
  `team_paint_2 =` to `team_paint_8 =` (built 2026-12-20): the same entries for car.tms's second to eighth pictures.
- Car select's turntable (skins too): `carsel_far =` its distance there, in percent of the usual (50..400), for a model
  much bigger than its base car's (TM1's Darkside 112), and `carsel_up =` how much higher it stands (model units, -200..200). `carsel_middle =` how far the model's middle is from its base car's
  model's, along its length (model units, + toward the model's +y), so it spins about its own middle. 0 by default.
- Death scream (2026-11-30, RoRo's; skins too): `scream = male` or `scream = female` picks the game's scream for the
  car (else its base car's: the female one for Grasshopper's, Outlaw 2's and Twister's, the male one for the rest; the
  male one is the sample the pedestrians use too). A character's `scream.wav` plays in its place.
- Who it is (since v1.1.32): `driver = darkside` (lowercase letters, digits, and `-`) names the driver when the same one
  comes in several packs (TM1's Darkside and TM3's: `tm1-darkside` and `tm3-darkside`, both `driver = darkside`). Car
  select shows one entry for them (the first in the mods list), and Select goes between their looks, as with a skin.
  Either pack works alone. A voice line about `darkside` is about either.

### 4.3 The special

A mod picks a **special template** and sets its numbers; it cannot add new behavior (that would need code). Built
2026-10-28 (decomp request 73, `SPECIAL_TEMPLATES.md` 6; `TM2_PORT_SPECIAL_PROFILE`, `portSpecialProfile[m]` filled by
`vplus/mod_cars.c` from `[character]`, checked in `mods/mods.c`):

- `special =` the base's own (default), one of the 10 drivers' specials that work on any car (Sweet Tooth, Outlaw 2,
  Warthog, Mr. Grimm, Thumper, Spectre, Roadkill, Axel, Shadow, Minion) or a pickup weapon (fire, homing, power
  missile, remote bomb, napalm, ricochet, Mega Napalm, freeze missile). Hammerhead's, Grasshopper's, Twister's,
  Mr. Slam's and Dark Tooth's specials need their own car (a character on one keeps its own). A template whose shot
  lives in its car's file (Sweet Tooth, Mr. Grimm, Spectre, Roadkill, Axel, Shadow) loads that file with the match
  (`portCarSpecialLoad`).
- Its numbers (`special_damage`, `_life`, `_speed`, `_turn`, `_range`, `_height`, `_duration`, `_freeze_damage`,
  `_freeze_time`, `_burn_time`, `_blast_damage`, `_blast_radius`, `_turn_back`) within the decomp's limits, and the
  computer drivers' chance to fire it (`ai_special_ahead`, `ai_special_behind`), and its missile's trail color
  (`special_trail = r, g, b`), and `special_steps` (1..16, default 1): its shots move that many times a frame, each
  move with its hit tests (the game caps every shot's speed at 150 a frame; its `special_life` counts each move).
  Crimson Fury's laser ignores it: it reaches what it hits in one frame, drawn as one beam out of the car's front. The full list: the template's GUIDE.txt.
- No machine-gun burst (the game has none). More templates later, as mods ask for them.
- The port's own specials (`vplus/mod_specials.c`, 2026-12-11, for the TM1 characters), new behavior run around the
  game's code, every number kept with the machine (rollback, replays):
  - `special = overdrive`: no shot. For `special_boost_time` frames (10..200, default 50 = 2.5 s) the car drives on
    the game's turbo (4x acceleration; its flame and sound) without using turbo fuel, up to `special_boost_speed`
    percent of its turbo's top speed (100..250, default 125; the turbo's is 4/3 of its top speed, 140 to 180 mph), past
    the turbo's top speed at `special_boost_accel` percent of the turbo's acceleration (100..400, default 100), and
    weighs `special_boost_mass` percent of its mass (100..250, default 200, at most 90: 100 would double its specials'
    damage), so its rams throw cars and hit harder. `special_boost_ramp` (percent of that time, 0..100, default 0): it
    reaches that top speed in so much of its time, in place of `special_boost_accel`. `special_boost_one_ram = 1`: its
    first ram on another car uses it up; `special_boost_ram` (100..300 percent, off unless set): that ram
    counts as the game's from the side whatever the angle, times so much at twice its turbo's top speed on a light car and two
    thirds of it with no speed past the rammed car's top speed, less on a heavy car (a scrape does the game's and uses
    nothing up), and it can't ram that car again for 1.25 s; `special_boost_damage` (0..50, default 0) is added to that ram, and
    `special_push` (0..1000, default 0) knocks the car away, less its mass percent. `special_boost_fade` (0..60 frames,
    default 0): the time what is past the car's own top speed takes to go after it. The base's own special is never fired.
    Its computer driver fires it at most once in 5 s, and only with a car in front of it (20 degrees) in reach, and ends
    it once past that car (venom and molotov: once in 2 s; a laser beam: once in 3 s, with a car straight ahead).
    `flame_left_damaged` (0..200): the left turbo flame so much lower once the car looks damaged (a broken stack).
  - `special = venom`: the freeze missile without its freeze (1 tick unless `special_freeze_time` is set); its hit
    holds the car under `100 - special_slow` percent of its top speed (0..90, default 60) for `special_slow_time`
    frames (1..400, default 100 = 5 s), its turbo still working under the same share of the turbo's speed, and takes
    `special_poison` health a second meanwhile (0..20, default 3; `carApplyDamage` type 2, so an energy shield blocks
    it and the kill is the shooter's). The usual
    numbers set the shot (`special_damage` its hit, `_speed`, `_turn` its homing).
  - `special = molotov`: the napalm, with a bigger fire and a blast. Where it bursts, the game's ground fire is
    `special_fire_radius` percent as wide (100..200, default 200) and lasts `special_fire_time` frames (100..600,
    default 200 = 10 s; napalm's is 100), and every other car within about 65 distance units is pushed away
    (`special_push`, 0..1000, default 600 at the middle, half at the edge, less the car's mass percent; a 25-damage
    missile's is 280), a teammate only with friendly fire on, the thrower never. The blast does
    `special_blast_damage` to each (default 15); a car the shot hit directly takes `special_damage` instead, not both.
    `special_burn_time` is how long a car it hits burns; its turbo puts the fire out, as any fire.

### 4.4 Twisted Metal 1 characters

A TM1 driver missing from TM2 (Crimson Fury, Darkside, Yellow Jacket) is a character: base car the closest
TM2 car, its TM1 stats as numbers, its TM1 special as the nearest template. Its model and textures come from TM1's
files through a converter (to be checked: TM1 is the same engine family). A TM1 look for a driver who is in both
games (Mr. Grimm without his sidecar, TM1's Sweet Tooth...) is a skin (section 5).

## 5. Skins

- A skin replaces only the **look** of an existing car: the in-game model and textures, and optionally the car-select
  model, portraits, Car Info art and its name ("Mr. Grimm (TM1)"). Since v1.1.34 it may also carry sharper pictures of
  its textures (`hd_0123abcd.bmp`, as a character's: section 4.1).
- **Everything else stays the car's**: stats, special, sounds, and the **hit box** (built from the stats, not the
  model), so a skin never changes balance and is allowed online like any mod.
- **Looks only (since v1.1.39):** a match always runs on the car itself, and each PC draws the skins it has over it. So
  nobody needs a server's skins to play on it, and a replay plays without them: those cars look normal there.
- **Size:** a skin's model may be somewhat bigger or smaller than the original (the guide will say about 15%). The hit
  box stays the original's, as retail's hit boxes are boxes anyway. A body very different in size or shape (a car
  with no sidecar for Mr. Grimm is still fine: his box is his TM2 one) is better made as a character, with its own
  size.
- The special's look can be part of the skin (its objects live in the car's model file), its behavior not. Since
  v1.1.32 a skin's car file may also give its special's **shot** its own model, as a character's can: the third step
  of the turbo flame switch is drawn in place of the shot (`vplus/mod_specials.c` `mod_specials_shot`). Only the look
  changes (hits, speed, and trail stay the car's). The cars whose special shot has a model to swap: Warthog, Mr. Grimm,
  Spectre, Roadkill, and Sweet Tooth. Mr. Grimm's skull keeps its car's red trail: only the skull's face is replaced by
  the skin's model, so make it about the face's size (some 400 units across).
  `shot_trail = 224, 160, 32` in `[skin]` draws that kept trail in the skin's own color (red, green, blue, 0 to 255),
  and `shot_trail_sparkle = 255, 224, 96` adds a second color that takes turns with the first, sheet by sheet, so the
  trail twinkles. The trail's picture loses its own reds for this (a gray copy of its palette), so the color shows as
  given: 255, 255, 255 is the brightest the trail gets. In a team game the trail takes the team's color instead (the
  Visual Updates setting "Team-colored skull trail", always on online; with it off, the stock red). Looks only.
- Chosen in car select per player (the original or any skin that is on); computer cars use the original unless the
  match says otherwise (an option for later).

## 6. Endings

A character, a skin, or a tournament pack (per driver) may have an ending. Which one plays depends on the tournament
(the user, 2026-12-16):

| Tournament | Ending |
|---|---|
| The game's (co-op too) | the car's, whatever its skin; a character's: its own |
| Versus | the champion's skin's if it has one, else its car's; a character's: its own |
| A tournament pack | the pack's for that driver (section 7), never the car's or the skin's |


- **A movie:** `ending.mpg`, MPEG-1 video with MP2 sound in an MPEG program stream (the user's choice, 2026-10-30):
  made from any video with one ffmpeg command (the character guide's "The video"), decoded by pl_mpeg
  (`third_party/pl_mpeg`, MIT, one header; MPEG-1's patents have expired). At most 854 x 480, 3 minutes, 40 MB;
  checked before it is played (`src/mods/mod_video.c`: MPEG-2 video, other sound, too large or too long refused, the
  page shown instead). Its sound goes through the movies' XA stream at its own rate. Built 2026-10-30.
- **And a page:** `ending.bmp` (640 x 480 or 16:9; else the driver's portrait) with "<name> wins" and the text of
  `ending.txt`; after a movie only when there is an `ending.txt`. Without either file, the portrait and "<name> wins".
  A text too long for the page rolls up over the picture instead, as a tournament pack's does.
- **A skin's** is the same files, all optional. It is seen after a Versus Tournament only, so nothing unlocks it and
  Options > Movies does not list it.

**Endings unlock only inside their mod:** winning a mod tournament never unlocks the original game's endings or its
characters.

**The Movies menu gets a "Mods" box** next to the drivers' portraits, shown only while a mod that is on has endings. It opens a page of the mods that have endings
(each mod's name or picture); a mod's page shows its endings as portraits, locked until earned, as the original
endings are. A tournament pack names, for each driver it lets you play (original or mod), the ending that driver
earns by winning the pack (or one ending for every driver).

## 7. Tournaments: Custom Tournament and tournament packs

Local Play > Tournament gains two entries:

- **Custom Tournament:** the player builds one: 6 to 8 arenas (each chosen or random; mod arenas included), the number
  of enemies per arena (or random), which arenas end with a boss and who it is (mod characters included), the
  difficulty and lives. Kept per profile, several saved. No endings unlocked (it shows the winner's portrait).
  Online's versus tournament will use the same settings.
- **Mod Tournament** (tournament packs, `mods/tournaments/`): shown once a pack is on, with each pack under its name.
  Everything is set by the pack: the arenas in order, the enemies and bosses of each stage, the drivers the computer cars
  are drawn from, and an ending per driver. It runs as a Custom Tournament does (1 to 4 players, lives carried, the
  final battle between the players at the end); the player sets the difficulty. Endings earned are kept in each
  signed-in player's profile and can be watched again on the pack's page. It can be saved between stages (five slots of
  its own). Online, a Co-op Tournament's host chooses it under Tournament: MOD; everyone needs the pack and its mods.

`tournaments/<pack>/mod.ini`:

```
[mod]
...                                                 ; as every mod; requires = the arenas and bosses it needs
[tournament]
levels = 6                                          ; 1 to 8
drivers = any                                       ; who the players may pick: every driver
opponents = tm1-sweet-tooth, Twister, ...           ; the computer cars are drawn from these, each once a stage, never a
                                                    ; player's own car (none, or too few for a stage: the regular drivers)
[level1]
arena = tm1-arena                                   ; an arena mod's id, or an arena's name (Los Angeles)
enemies = 1                                         ; 1 to 15 (the arena's room caps it)
boss = tm1-minion                                   ; optional, one or two: a battle of their own once the enemies are out
boss_text = You have made it | to the final round.  ; optional: the screen before it, up to 4 lines (none: "Prepare to
                                                    ; battle" and the name)
...
[endings]
Sweet Tooth = sweet-tooth                           ; <driver> = <name>: ending_<name>.txt, .mpg, .bmp
tm1-darkside = darkside
default = everyone                                  ; optional: every driver without one (none: the game's "you won")
```

**Drivers** are written as a car mod's id, or a game car's name. A skin without an ending of its own gets its car's, so
`Sweet Tooth = ...` is for Sweet Tooth and every skin of his.

**An ending** is a video (`ending_<name>.mpg`, as section 6's), a text (`ending_<name>.txt`: its lines roll up over the
picture as written), or both, the video first. The picture is `ending_<name>.bmp`, else the pack's `ending.bmp`
(640 x 480). File names: lowercase letters, digits, `-`, and `_`, 31 letters at most. A driver without one gets the
game's "you won" video.

**The cars.** With `opponents` in the pack, its page has two rows: Player cars and Enemy cars, each Tournament Cars (the
pack's own, as it starts) or All Cars (the game's too).

**After it**, optional: `credits.txt` rolls up, each line centered, over `credits.bmp`, and `music.wav` (or `.mp3`,
`.ogg`, `.flac`; 32 MB at most) plays under the texts. The credits are on the pack's page too.

`tools/tm1/tournament.py` makes one from a player's own Twisted Metal 1 disc, after `arenas.py` and `characters.py`.
Then `tools/tm1/music.py` puts Twisted Metal 1's songs next to its arenas and in the tournament.

## 8. Arenas

### 8.1 What an arena folder holds

| File | What | Notes |
|---|---|---|
| `arena.dmd`, `arena.tms` | geometry, objects and textures, the game's formats | pickups, breakables and pedestrians are objects in the DMD (ids 401-430, 500-520...); people: `arena.ini`'s `personN`, `walkN`, and `spotN` lines and the switches of kinds 514 and 501 (`src/vplus/arena_people.c`, the arena template's GUIDE.txt). Sizes: `arena.tms` up to 737,300 bytes; `arena.dmd` up to 2,097,152 bytes since v1.1.37 (737,300 before): a bigger one loads in its own area, still built for 0x80019C40 as the disc's are (the game moves its pointers as it loads), and a smaller one loads where the disc's do, as before. More polygons than a view draws a frame are left out (about 30,000 with one view). Breakables (objects 500-510 and 519-520): up to 256 since v1.1.37 (50 before; an older version loads the first 50), and `--check-mod` counts them |
| `arena.grp`, `arena.rmp` | sections (floors, edges) and ramps/raised surfaces | the GRP holds the computer cars' route tables too |
| `arena.pts` | **route points for computer cars**: at most 512 points (140 before v1.1.38) and 35 sections. Past 140, the game works out the shortest ways between the points itself as the arena loads, so `arena.grp`'s exit tables aren't needed for the way (they only name points up to 127) | without them computer cars cannot drive it; `tools/routes/` shows how ours were made |
| how large | places up to 64,000 from the middle each way (since v1.1.38: about 23,000 before; past it, computer cars and weapons got distances wrong) | |
| `arena.ini` | name, start points (up to 15 route points), sky color and lighting, fall height, music track, cars it holds, King of the Hill's places (`hill1 = x, y, z`, up to 16), boss room | the game sets these per arena in code today: the mod's file replaces that |
| `card.bmp` (required), `wide.bmp`, `lineup.bmp`, `radar.bmp` | its level-select card (344 x 260, 4:3, its name on it, as the game's `SC-*` cards: the browser, the lobbies), a 2:1 picture in the brick frame (Survival; made from the card if missing), the line-up's background, its radar map | a mod arena without a card is listed with the reason and cannot be turned on |
| `music.*` (optional) | its music (MP3, FLAC, OGG or WAV, as Custom Music) | each mod arena that is on gets a row in Options > Custom Music (default: the "Mod arenas" row's choice, and with that on default too, its own music); saved as `arena.<its id>` in `[music]`, its own song folder is `music/<its id>` |
| `intro.*` (optional, since v1.1.32) | its intro (MP3, FLAC, OGG or WAV): words about the arena, played once as a match there starts; its music starts when it ends | each player's own Options > Audio: Arena intros (Off, Tournament, Every match; Tournament by default) and Arena intro volume; nothing sent online, nobody waits (`runtime/cd_audio.c`) |

**Random pickups** (since v1.1.29): a pickup placed as usual in `arena.dmd` (any kind, 401-430) comes back as another kind
each time it is taken, and starts each round as a random one, when `arena.ini` names its place:

```
random1 = 2552, 2008, 0, weapons      ; Random Weapon: any weapon the game type has on
random2 = 4392, -600, 8, any          ; Random Pickup: health and turbo too, where the game type has them on
random3 = 384, 4208, 8, 404, 411      ; just these kinds
```

`x, y, z` is the pickup's place (the pickup nearest to it, within 600 units); number the lines 1, 2, 3... in order, 50 at
most. Its model always shows what it gives, and it is never the same twice in a row while there is another to pick. Only
kinds with a model on one of the arena's pickups can come up, so place each kind you want at least once. Gun Game and a
roulette that replaces weapons give weapons their own way: there the pickup stays as placed. Older versions of the game
leave these lines alone, and the pickup stays as placed.

**Lightning** (since v1.1.30): the lightning weapon works in an arena whose `arena.ini` says where it strikes, up to four
places:

```
lightning1 = 0, 0, 2560, 2800         ; x, y, z, range
random4 = 1200, 300, 8, 419           ; a pickup that always gives lightning
```

Firing it strikes from every place at once: each car within `range` of one (each way by itself, so a box) is hit from the
nearest, the car that fired included, as on the game's own arenas. Put a place high up, on a tower or in the sky: the bolts
start there. Los Angeles's is -4608, -2192, 800 with a range of 2000, and Hong Kong's is 0, 0, 2560 with 2800. Without a
range it is 2000. Number the lines 1 to 4 in order.

Two optional lines a place (since v1.1.32; TM3's Hangar 18 UFO):

```
lightning1_power = 3                  ; 3 times the damage (1 to 10)
lightning1_below = 600                ; only cars lower than this strike from here (a car on a higher level is safe)
```

The pickup needs no model of its own: when the arena has none (419), the port draws the weapon's icon. Name 419 in a
`randomN` line, at any pickup placed in `arena.dmd`. The `weapons` and `any` places can give lightning too, only in an
arena with a `lightningN` line. Older versions of the game leave these lines alone.

**Super weapons** (since v1.1.32): a game type can turn them on: Homing Napalm (421), Mega Guns (422), and Dark Cone
(423). In a `randomN` line, `super` is any of the three; the numbers name one:

```
random5 = 1200, 300, 8, super         ; a super weapon, in a match that has them on
```

They need no pickup of their own in `arena.dmd`: their pictures are the port's. With super weapons on, the `weapons` and
`any` places may give one too, as likely as any other weapon. With them off, a `super` place is a Random Weapon.

**Jump pads and speed pads** (since v1.1.30): a place on the ground that throws any car driving onto it, or speeds it along
the ground, computer cars included. Up to
16, numbered 1, 2, 3... with no number left out. Each is a square `width` units across; a speed pad (since v1.1.32) is
`width` long along its way and 60% of that across. The game draws it in light: green
rings on the ground for the gentle kind, a blue tunnel of wind blowing the way it throws for the strong kind,
and for a speed pad an orange plate with arrows floating over it, pointing its way.
`jump1_look = none` leaves pad 1's look to the arena's own ground or models. There are three kinds:

```
jump1 = 2552, 1500, 16, 300, to, -1500, 1500, 16, 500   ; x, y, z, width, to, x, y, z, height
jump2 = 1500, 1500, 16, 300, push, 0, 1500, 900         ; x, y, z, width, push, x, y, z
jump3 = 0, 1500, 16, 300, speed, 0, 3000                ; x, y, z, width, speed, x, y
```

- `to` is the gentle one: it always carries the car to the place named, along an arc that tops `height` units (40 to 8000,
  300 if left out) above the higher of the two ends. A car hit on the way is knocked about and still gets there. Give
  the landing place's real ground height as its z, and leave the way there clear of walls and roofs.
- `push` is the strong one: it adds the speed given, in units a second each way (6000 at most), to what the car already
  has. Up is the third number and must be above 0; 900 is a flight of about a second and a half and some 340 units
  high. Where the car lands depends on how it drove on, so leave room for it. A wall ends the push sideways.
- `speed` keeps the car on the ground and carries it along at the speed given, in units a second each way (6000 at most;
  a car flat out does 1,000 to 1,600), whichever way it drove on. The driver can still steer and slide. It is full for
  three quarters of a second, then eases off for up to a second and three quarters, down to the car's own speed: 3000
  carries a car some 4,500 units, so leave that much room. A wall ends it.

After landing, a computer car drives on from the route point nearest to it, so put route points near the landing place.
Computer cars drive onto a pad when their route leads over it. Older versions of the game leave these lines alone.

**Fog** (since v1.1.38): the arena fades into a color with distance.

```
fog = 3000, 12000, 120, 130, 140   ; where it starts, where it's full (units from the camera), its color
```

- Everything past the second distance is that color. The sky's model fades by its own distance, and it's often built close by:
  for thick fog, paint the sky in the fog's color, and set `sky` to it. The HUD, the radar, and the pickups' signs have none.
- It's only a look: computer cars and weapons see through it. It needs Options > Video > Wobble at
  None (the default) and Hidden Surfaces at its default; with others there's none.

**Roofs and gaps** (since v1.1.38): a computer car close to its target leaves the route and drives straight at it. Where
the ground has gaps, that takes it over the edge. `roof_chase` in `arena.ini` limits it:

```
roof_chase = 2   ; 0 the game's own rule (as without the line), 1 only at a target in the car's own section, 2 never
```

- `1` suits an arena of separate roofs, each its own section with no holes in it, as Roof Tops. Only cars with a ram or
  grab special still drive straight at a target, as on New York.
- `2` suits sections that have gaps inside them: computer cars keep to the route points at all times, and still shoot.
- `--check-mod` says `roof chase: own section only` or `roof chase: none`. Older versions of the game leave the line alone.

**Floating teleporters** (since v1.1.32): a ball in the air, or on the ground, that sends any car touching it to another
place, computer cars included. Up to 8, numbered 1, 2, 3... with no number left out. The game draws each in purple light: a
ball with rings turning around it, and a faint ring on the ground where it lets out. `tele1_look = none` leaves teleporter
1's look to the arena's own models.

```
tele1 = 2552, 1700, 150, 250, -1500, -1500, 60, 90   ; x, y, z, radius, then where it lets out: x, y, z, heading
```

- A car is taken when its middle comes within `radius` units (60 to 3000) of the first place, at any height, so a ball
  high up is reached from a jump pad or a ramp.
- It comes out at the second place facing `heading` (degrees as on a compass: 0 faces north, +y; 90 east, +x; 180 south; 270
  west), stopped, a little above the ground, and drops onto it (as in Twisted Metal III and 4). Give the exit's real
  ground height as its z.
- A car has to leave every ball before one takes it again, so an exit inside a ball does not send it back and forth. Two
  teleporters can send cars to each other's places.
- After a teleport, a computer car drives on from the route point nearest to it, so put route points near the exit.
  Computer cars use a teleporter when their route leads through its ball.

Older versions of the game leave these lines alone.

**Conveyor belts** (since v1.1.32): a strip of ground that carries any car on it along its way, on top of the car's own
driving, computer cars included. A car can still steer, drive with the belt, across it, or against it. Up to 16, numbered
1, 2, 3... with no number left out. `belt1_look = none` leaves belt 1's look to the arena's own ground.

```
belt1 = 2552, 0, 16, 2000, 300, 270, 600   ; x, y, z (its middle, on the ground), length, width, heading, speed
```

- `length` runs along `heading` (compass degrees: 0 north, +y; 90 east, +x), `width` across it.
- `speed` is in units a second, up to 3000 (a car flat out does 1,000 to 1,600). A negative speed runs it backward.
- The game draws it as a belt lying on the ground, its texture moving at its speed. The texture is the arena's
  `belt.bmp` (or `belt.png`, at most 512 x 512): its top points the belt's way, its width spans the belt, and it repeats
  along it (one repeat is the belt's width times the picture's height over its width). Without one, the game's own:
  gray rubber with dark ribs. One texture serves every belt of the arena.

Older versions of the game leave these lines alone.

**Colored lights** (since v1.1.32): glows and pools of colored light, as lamps, signs, or spotlights on the ground. Up
to 64, numbered 1, 2, 3....

```
light1 = -700, -2600, 250, 255, 40, 40, 300   ; x, y, z, red, green, blue (0-255), size: a glow
light2 = 0, -2300, 8, 60, 255, 60, 600, 1     ; the same and 1 at the end: a pool lying flat at z (on the ground)
```

- A glow is a soft disc of light facing the camera, `size` from its middle to its edge. A pool lies flat at its height,
  `size` across from its middle: put its z just above the ground.
- Both are brightest in the middle and fade to nothing at the edge, added onto what's behind them (black adds nothing).
  They don't light up cars or walls, and they fade out far away.

Older versions of the game leave these lines alone.

**Sound loops** (since v1.1.32): a sound that plays over and over at a place, as ghosts in a haunted house or a
machine humming. Up to 16, numbered 1, 2, 3....

```
loop1 = 2552, 0, 100, 3000, 80   ; x, y, z, range, volume (1-100)
loop1_file = ghosts.wav          ; a WAV in the arena's folder
```

- It's heard within `range` of a player's camera: full at the place, quieter farther away, silent at `range`, and from
  the side it's on. In split screen, the nearest player's camera.
- The WAV: 8 or 16-bit PCM, mono or stereo (mixed to mono), 8,000 to 48,000 Hz, up to 30 seconds. Make it loop
  cleanly: its end runs straight into its start.
- Its volume follows the Sound effects setting. It plays only during the match (not while paused).

Older versions of the game leave these lines alone.

**Movers** (since v1.1.32): a model that runs along a path the whole match, as a train or a ride. Up to 16, numbered
1, 2, 3....

```
mover1 = 900, 0, 1                                        ; speed (units a second), damage, 1 a loop (0 back and forth)
mover1_points = -2000, -4500, 0, 2000, -4500, 0, 2000, 0, 0 ; x, y, z of each point (more mover1_points lines add more)
mover1_roof = 400, 1200, 300                              ; its roof: width, length, and height over the points
mover1_regen = 1                                          ; a player riding it regains health and weapons
```

- The model is a transform node (type 5) of `arena.dmd` with the id 4120 for mover 1, 4121 for mover 2, and so on; its
  hit boxes move with it. Give it its origin at its bottom middle: a point is where that origin goes.
- Its front is its +y. It turns toward where it's going, smoothly through corners, and tilts with the slope. A
  back-and-forth mover turns around at each end; a loop runs from the last point back to the first.
- Up to 64 points a mover.
- **Hits**, as by Hong Kong's trains: a car its hit boxes run into takes `damage` (0 to 255) head on, a third of it from
  the side, less when glancing, and is pushed away. 0 only pushes. Computer cars take it too.
- **Riding**: `moverN_roof` is a flat roof cars can drive onto and ride, as on Hong Kong's trains: `width` across,
  `length` along the path, centered on the path, its top `height` over the points. It turns and tilts with the mover.
  None: nothing rides it. `moverN_regen = 1` gives a player on the roof health and weapons back, as Hong Kong's trains
  do; without it, riding gives nothing.
- Each mover takes one of the arena's 512 surfaces, after its own (`surfaces`).

**Lifts, hatches, and things that break loose** (since v1.1.38): more lines for a mover. One without any of them runs as
above; versions before v1.1.38 leave them alone, and run the mover all match.

```
mover1 = 330, 0, 0                     ; a lift: up and back down
mover1_points = 0, 0, 0, 0, 0, 900
mover1_roof = 600, 540, 50
mover1_level = 1, 0                    ; never turned or tilted; it faces 0 degrees (+y)
mover1_trigger = 0                     ; a car on its roof starts it
mover1_wait = 2, 1.5                   ; it waits 1.5 seconds at its second point
mover1_speeds = 330, 400               ; up at 330, down at 400

mover2 = 900, 30, 2                    ; a wheel: once, from its first point to its last
mover2_event = 1                       ; when event 1 starts
mover2_roll = 300, 20                  ; it rolls; its axle is 300 over its points; 20 degrees a second until it starts
mover2_turn = 90
mover2_end = hide
```

- `mover1 = speed, damage, 2`: once, from the first point to the last. `mover1_end = stop` (it stays there, solid) or `hide`.
- When it starts (without one, as the match does):
  - `mover1_event = K`: when event K starts. An event with nothing but its `eventK =` line will do.
  - `mover1_trigger = 0`: when a car is on its roof, any car. It goes its round once, back to its first point (a loop, or there and
    back), and can be set off again once no car is on it. `mover1_trigger = M`: when mover M starts its round.
  - Until then it waits at its first point, as a wall.
- `mover1_wait = point, seconds, ...`: it stops at these points. Points count from 1; a wait at point 1 counts from its start.
- `mover1_speeds = s1, s2, ...`: a speed for each stretch in the order it goes over them. Back and forth, the way back comes after
  the way out; stretches left out take the way out's, then `mover1`'s speed. More lines add more.
- `mover1_level = 1, facing`: it never turns or tilts. Coming down on a car, it holds still until the car is out from under it, 5
  seconds at most, and the movers it started hold with it.
- `mover1_turn = degrees`: it turns to face its way this fast at most. `mover1_facing = degrees`: where the model's front points as
  you made it (0 is +y, 90 is +x).
- `mover1_roll = radius, degrees a second`: it rolls as far as it goes, about an axle `radius` over its origin; the second number is
  how fast it turns before it starts. Its hit boxes roll with it, so give a wheel or a ball square ones.
- `mover1_until = K, seconds`: it runs until that long after event K starts, and then it's gone: a car on its roof falls.
- It only hits cars while it's on its way; standing still, it's a wall.

Older versions of the game leave these lines alone.

**Cranes** (since v1.1.32): a magnet crane, as in Twisted Metal 4's Construction Yard. A player who parks in its cab
spot works it from up by its jib, and can pick up other cars, carry them, and drop them. Up to 4, numbered 1, 2, 3, 4.

```
crane1 = 0, -1800, 0, 900, 200, 1400, 90 ; its pivot (x, y, z: the tower's foot), the jib's height over it, how near and
                                          ; far the magnet runs out along the jib, where the jib points at the start
                                          ; (compass degrees: 0 = +y, 90 = +x)
crane1_spot = -600, -1800, 0, 200         ; the cab: x, y, z and how far from it a car may park (40 to 2,000)
crane1_magnet = 160, 20, 8                ; how near the magnet's middle a car must be, the damage a dropped car takes
                                          ; when it lands, and the most seconds the magnet holds a car (1 to 60)
crane1_look = beam                        ; beam (the default), rings, or cable
crane1_eye = 0, 0, 934, 1169, 2, 438      ; the driver's eye and the point it looks at (optional, see below)
```

- **Taking it**: a player's car stopped in the spot for half a second has the crane. It stays parked there (and can be
  shot); a wreck, or a car pushed off the spot, leaves it. Turbo leaves the crane; the car has to drive out of the
  spot before it can take it again. One driver at a time. Computer cars don't work cranes.
- **Working it**: steering turns the crane, accelerate (or Up) runs the magnet out along the jib, brake (or Down) brings
  it in. Fire (either fire button) lowers the magnet: it takes the first car it comes down on and lifts it. Fire again
  drops the car; the magnet also lets go after its most seconds. A dropped car that falls 300 or more takes the damage
  when it lands, as the driver's hit (a kill is theirs). The driver's camera looks down from high beside the tower, out
  along the jib, and only the driver sees a green ring with arrows on the ground where the magnet aims.
- **The driver's eye** (`crane1_eye`, optional): out, side, up of the eye, then out, side, up of the point it looks at,
  both from the pivot, turning with the jib (out: along the jib toward the magnet; side: to its right; up: over the
  pivot), each within 8,000. Put it inside the cab or tower, as TM4's own crane camera: in the driver's own view the
  jib's and magnet's models aren't drawn, so they never block it, and walls seen from inside (one-sided, facing out)
  don't show. Everyone else sees the crane as ever. Without it, the camera is the one above.
- Without `crane1_magnet`: 160, 20, and 8. The magnet goes no lower than 40 over the pivot's height: put the pivot on
  the ground. (At its lowest, a `beam` crane's beam still takes a car up to 300 lower, for a tower on a base.)
- **The model**: two transform nodes (type 5) of `arena.dmd`, both optional: the id 4140 is crane 1's jib (it turns
  about the pivot's up axis), 4141 its magnet (put where the magnet is, turned with the jib; it doesn't block cars).
  Crane 2's are 4142 and 4143, and so on. Model the jib as it points at the start heading. The game draws the cable from
  the jib's tip to the magnet, a magnet head when the model has none, and the cab spot as a big green glowing ring
  while the crane is free. The ring shows only while no breakable stands within 250 of the spot (as TM4's cab behind
  its door walls): put the cab's walls there and it shows once they're broken.
- **The look** (`crane1_look`): with `beam` (the default, TM4's) the magnet stays hanging under the jib, and a soft
  pale column of light, bright at the magnet and fading toward the ground, reaches down as it lowers. Holding a car, it
  narrows to a point at the car (a held car hangs 260 under the magnet). The game's magnet head for it is a dark bell.
  `rings` is the same beam in blue, with rings of light running down it. With `cable`, the magnet itself comes down on
  its cable and holds the car against it. The grab works the same in all three.

Older versions of the game leave these lines alone.

**Transports** (since v1.1.32): a craft no one drives, flying a path, as Twisted Metal 4's Neon City hover craft. A car
in its pickup spot as it comes over is lifted up to it in a beam, carried along, and let go over the drop-off. Up to
4, numbered 1, 2, 3, 4.

```
transport1 = 400, 1                       ; its speed (units a second) and 1 a loop, 0 back and forth
transport1_points = 2700, -6068, 650, 4100, -6068, 650 ; the path its middle flies (x, y, z each; up to 64 points)
transport1_pickup = 3652, -6068, 0, 200   ; the pickup spot: x, y, z and its radius (40 to 4,000)
transport1_dropoff = 3000, -6068, 0, 150  ; the drop-off: x, y, z and its radius
transport1_beam = 300                     ; optional: how far under the craft a carried car's roof hangs (60 to 4,000)
```

- **Pickup**: while the craft is over the pickup spot (its middle inside the spot's radius, seen from above) and carries
  no car, it takes the car nearest the spot's middle that is in the spot (within its radius, and 400 of its height).
  Any car, computer cars too. The car is drawn up into the beam and carried, turning with the craft.
- **Drop-off**: over the drop-off spot it lets go, and the car falls (no damage). It also lets go of a wrecked car, and
  after 60 seconds. A car on a crane's magnet that a transport takes is let go by the crane, and a crane can't take a
  car a transport carries. The craft takes no more cars until it has left the pickup spot.
- It can't be hurt. Make the path pass over both spots: the craft only takes and lets go while over them.
- **The model**: a transform node (type 5) of `arena.dmd` with the id 4180 is transport 1's craft (4181 transport 2's,
  and so on), with its origin at the craft's middle and its +y its front; it doesn't block cars or shots. Without one,
  the game draws a saucer. The beam is the cranes' (pale blue, with rings of light). The pickup spot shows as a blue
  ring on the ground, the drop-off as a fainter one.

Older versions of the game leave these lines alone.

**Ice** (since v1.1.32; TM3's North Pole rinks, the level editor's request): slippery ground. A section of `arena.grp`
whose ground class (its byte at +0x125E + the section's number) is **5** is ice; the game's own classes are 1 (covered),
2 (lava), 3 (water), and 4 (deep water). On ice a car keeps sliding the way it was going: it speeds up, brakes, and
turns its way slowly. A little grip stays, so a car can always drive off it. Computer cars slide on it the same.

```
ice_grip = 25      ; optional: how much the ice grips, 5 (glassy) to 100 (a little slide); 25 if not set
ice_slow = 0       ; optional: the percent of its speed a car coasting on ice loses each second, 0 (none) to 100; 0 if not set
```

- A car is on ice with two or more wheels over an ice section. Walls and hits stop it as on any ground.
- Older versions of the game treat class 5 as plain ground, so the arena still plays there, without the slide.

**Moving pictures** (since v1.1.32): screens, signs, water, or lights whose picture changes as the match runs, as in
Twisted Metal III and 4. The frames are in the arena's `anim.tms`, a texture file in the game's format (as `arena.tms`),
at most 8 MB and 1024 frames. Each frame is a TIM at the VRAM place of the `arena.tms` picture it stands in for: the
same pixel x, y, w, h and format, and its own palette at that picture's palette place. Up to 32 moving pictures:

```
anim1 = 1, 4, 8      ; frames 1 to 4 of anim.tms (counted from 1), 8 a second (1 to 60)
anim2 = 5, 16, 15    ; frames 5 to 20, 15 a second (up to 256 frames each)
```

The game copies the frame due over the picture as the match's clock runs, so every surface using that picture moves, and
it takes no room of its own in VRAM. The first frame is usually the picture as `arena.tms` has it. Older versions of the
game show the still picture.

**Picture templates:** `mods/arenas/_TEMPLATE/` holds `card_template.png` (a card's stone border, 344 x 260, the inside
transparent) and `wide_template.png` (the 2:1 pictures' brick frame, 512 x 256, its opening x 15..496, y 8..248
transparent), with `PICTURES.txt`: the scene goes under them, saved as `card.bmp` / `wide.bmp`. They are cut from the
player's own disc art, so they are made, not shipped: `python tools/art/ui_assets.py --out <any> --templates
<game folder>/mods/arenas/_TEMPLATE`.

**Set pieces** (since v1.1.30): big destruction, as Paris's tower. Up to four events, each with one start, parts of the
arena's model that move, and what changes once they have. This is Paris's tower itself, from its clone
(`tools/mods/clone_arena.py`, level 3):

```
event1 = bomb, 0, -6144, 240, 1200                       ; how it starts
event1_part1 = 4100, tip, 0, -5482, 1344, 8, 96, 3, 1    ; the top of the tower falls over
event1_smoke = 100, -6044, 400, 0, -6144, 700            ; small explosions on the way, at each place in turn
event1_blast1 = 0, -3000, 300, 600, 30                   ; the end: a big explosion that hurts
event1_ground = 13, 54, 66, 15, 54, 66                   ; and what it opens
event1_links = 90, 2, 92, 2, 93, 2
event1_show = 4110
```

- `event1 =` how it starts, once: `bomb, x, y, z, range` (a remote bomb goes off that near; 1200 if left out),
  `break, x, y, z` (the breakable within 400 of the place is destroyed), or `time, seconds` (from the arena's
  appearing, the opening shot included). It must come before its other lines.
- `event1_part1` to `part8`: a part of the model, a transform node (type 5) in `arena.dmd` whose object id is 4100 to
  4109. Its hit boxes move with it. The nodes above it may move it, not turn it.
  - `4100, tip, x, y, z, toward, degrees, seconds, delay`: it falls over the hinge at x, y, z, faster and faster. `toward`
    is the way it falls: 0 is +y, 90 is +x.
  - `4100, move, x, y, z, seconds, delay`: it slides that far, in world units (a gate, a lift, a bridge dropping). A part
    meant to vanish into the floor should end 100 or more below it: nearer, it can still show.
  - `delay` is seconds after the start, 0 if left out. Seconds can have a fraction (2.5).
  - The word `hidden` anywhere in the line (since v1.1.38): the part isn't there, to see or to hit, until its own delay is up. For
    things that fall in from nowhere, such as the wreck of a train.
- When the last part has stopped:
  - `event1_ground = section, first, last, ...`: the section's drivable ground is now surfaces first to last of
    `arena.rmp`. Put both the old and the new ground in the file, and start the section on the old.
  - `event1_links = route point, links, ...`: how many of the point's links (4 at most) computer cars now use. Put the
    links that open last, and start the point with the lower count.
  - `event1_close = section, ...`: the section is gone; cars on it fall.
  - `event1_show = 4110, ...`: a select node (type 9) with an object id 4110 to 4119 shows its second child in place of
    its first (rubble).
  - `event1_blast1` to `blast4` `= x, y, z, range, damage`: an explosion, and damage to every car within range (each
    way). A car has 100 or so health.

What has fallen stays down until the arena is loaded again, as in Paris. Older versions of the game leave these lines
alone.

**Spinners** (since v1.1.32; TM3's fans, propellers, and disco balls): a model that turns all match.

```
spinner1 = -15840, -515, 120, 0, 0, 1, 790    ; x, y, z of the point it turns about, its axis (x, y, z), degrees a second
```

- The model is a transform node (type 5) of `arena.dmd` with the id 4150 for spinner 1, 4151 for spinner 2, and so on
  (up to 16). Model it at rest; it turns from there about the line through the point along the axis (0, 0, 1 is
  straight up). A minus speed turns the other way.
- Its hit boxes turn with it, but it hurts nobody: put a death spot round a fan in a pit to make falling in deadly.
- From a TM3 turn each frame (4096 a turn, 30 frames a second): degrees a second = turn × 30 × 360 ÷ 4096 (Tokyo's fan,
  300: 791).
- **Swinging** (since v1.1.37): instead of going round, it turns from one angle to another, waits, turns back, waits, and
  starts over, for a gate, a boom, or a crane's wrecking ball. The `spinner1` line still gives the point and the axis (its
  speed isn't used):

  ```
  spinner1_swing = 0, 63, 1.4, 1.6, 1.4, 1.2    ; from, to (degrees from how it's modeled), seconds out, wait, back, wait
  ```

  It slows toward each end; a seventh number, 1, gives it an even speed instead. Tenths of a second are fine. Older
  versions of the game go round at the line's speed instead.
- **Hitting** (since v1.1.38): `spinner1_hit = 30` makes it hit as a train does: a car it runs into takes the damage (0 to
  255) once a pass, spins out, and is pushed the way the spinner moves there. Computer cars take it too. While a swinging one
  waits, it's a wall. Movers and spinners that hit can be 16 in all, and each takes one of the arena's 512 surfaces.

**Music that follows the fighting** (since v1.1.37): the arena's own `music.*` file can hold three songs, one for
fights, one for driving around, and one for quiet moments, as Twisted Metal: Black's arenas have. Give their places in
the file, in seconds, in that order:

```
music_parts = 238.596-361.872, 0-236.750, 363.940-510.940    ; fights, driving, quiet (from-to, seconds)
```

- The parts may come in any order in the file and may touch. Two parts are fights and quiet (driving plays the quiet
  part). A part written without `-to` runs to the next part's start, or to the file's end.
- Each part goes round by itself. A fight (a player hit a car or was hit in the last 12 seconds) starts the fight part
  from its start, fading in over 2 seconds; the other changes are 1.5-second crossfades and pick up where that part
  was. Driving is a player who moved in the last 10 seconds; with neither, quiet. The music doesn't hurry: a fight's song
  plays at least 20 seconds, the others at least 15 (a fight can cut in after 10). In split screen any player's fight
  counts.
- It only applies to the arena's own song: another song set in Custom Music plays as usual. Each machine hears its
  own players' music: nothing about it is sent online.
- Players can turn it off (Options › Audio › Dynamic music): the parts then play one after another, round and round, with
  a 1.5-second fade, in the order they come in the file, or in yours: `music_order = driving, fights, quiet` (with two
  parts, `fights` and `quiet`).
- `--check-mod` lists the parts and fails a part past the song's end or under a second. Older versions of the game play
  the whole file through.

**Death spots** (since v1.1.32; TM3's Tokyo pit, the level editor's request): a box where a car is destroyed at once.

```
death1 = -15840, -515, 500, 360, 360, 210     ; x, y, z of its middle, then how far it reaches each way (x, y, z)
death1_break = -15840, -515, 710              ; optional: armed only once a breakable within 400 of here is destroyed
```

- A car whose middle comes into an armed box is destroyed, as a fall past `fall_death` is: the kill is credited as a
  fall's is (to the car that last hit it).
- Without `_break`, it is armed from the start. With it, the breakable over it stays solid until it's destroyed, so cars
  drive over it and pickups can sit on it; once it breaks the spot is armed until the arena is loaded again.
- Up to 16 (`death1` to `death16`). Every machine online arms and checks them the same.
- Computer cars don't know about them: keep the route points out of the box, or close the section over it with an
  `eventN = break, x, y, z` line and `eventN_close` (or `_links`) so they stop driving there once it's armed.

**Breakables lying flat** (since v1.1.32; TM3's Tokyo grate over its fan pit): a breakable in the road that shots fly
over is still broken by what lands on it.

```
floor1 = -15840, -515, 710, 360, 360      ; x, y, z of its top's middle (the road there), how far it reaches each way (x, y)
```

- The breakable within 400 of x, y, z takes every shot that stops on the arena inside the area, from 60 under the top to
  300 over it: bullets hitting the road, a missile or napalm landing, as much as a hit on it would. Once broken, the
  death spots and events waiting for it (`deathN_break`, `eventN = break`) start as for any breakable.
- Up to 8 (`floor1` to `floor8`).

**Map weapons** (since v1.1.32; the arena's own weapon, as TM2's lightning is: TM3's Tokyo radar dish): set off by the
players, each arena its own kind.

```
weapon1 = radar, -15840, -515, 120, 6000, 30  ; kind, x, y, z of the point it turns about, its range, the most it tips (degrees, optional)
weapon1_wait = 4                              ; optional: seconds before it can fire again (default 4)
weapon1_beam = 0, 120, 380                    ; optional: where its beam starts, from x, y, z, the model at rest
weapon1_sound = laser.wav                     ; optional: a WAV in the arena's folder played when it fires
```

- The model is a transform node (type 5) of `arena.dmd` with the id 4170 for weapon 1, 4171 for weapon 2, and so on
  (up to 8). Model it at rest facing +y; it turns from there about the up line through the point, and tips up or down
  toward its car by up to the tilt (0 or none: it only turns).
- Its hit boxes go under the node with no id of their own (0): the hit test gives each box its node's id, and a shot
  that hits one (a bullet, a missile, any shot that stops on the arena) sets it off. A box with its own id keeps it,
  and isn't the weapon's. `TM2PC_HIT_LOG=1` logs each hit on the arena with its id.
- It can't be destroyed.
- **radar:** it turns to face the nearest car within its range and follows it as it drives (until it's a quarter
  farther than the range). Set off, it fires a pink laser at that car: 30 damage, the car catches fire, and it's thrown
  about 950 up and 4,000 away from the dish. The car that shot the dish gets the damage, the kill, and the burning's; a
  teammate is spared when friendly fire is off. With no car in range it doesn't fire.
- **sphinx** (TM3's Egypt): a remote bomb (the pyramid: name 406, the remote bomb's pickup, in a `randomN` line) that goes
  off within the range of x, y, z, set off by its owner or driven into, is struck by a pink laser from there (plus
  `_beam`), and the blast is bigger: the bomb's own damage, credited to its owner, with a ring of explosions and a pink
  flash. It doesn't turn; its model can be part of the ground. The pickup and the bomb look like the remote bomb's.
- `_sound` plays once from the weapon's place, as loud as the arena's loops (up to 10 seconds; mono or stereo, 8 or 16
  bits); without it, the game's explosion sound.
- Every machine online turns and fires them the same.

**Hazards:** the original arenas' own events (LA's quakes, Moscow's collapse) are code; a mod arena gets the set pieces above and the
generic ones (breakables, pedestrians, teleporters if the game's warps can be set as data: to be checked).

### 8.2 A guide and a checker

The arena guide explains each file, the route rules (points kept off edges, every section reachable, jumps with a
run-up and landing point as New York's), and `tools/routes/` as working examples. A checker (section 9) runs the
route walk our generators' validators run, so a modder sees "section 12 cannot reach section 3" before playing.

## 8.3 Texture packs

`mods/textures/<pack>/` (guide: `assets/mods/textures/_TEMPLATE/GUIDE.txt`; code: `src/vplus/hd_textures.c`): pictures for
the arenas' and (since v1.1.34) the cars' textures, each named by its key (the CRC-32 of the texture's palette and pixels: `0123abcd.bmp`), and
`hole.bmp`, the windshield's bullet holes. Only on the player's own screen: a server's mods never turn one on or off, and
none travels. See-through places stay the original's. With a folder `mods/textures/_EXPORT`, each arena that loads writes
its textures there, and each car its own into `cars/<car>` (a skin's or character's into `cars/<its id>`). A skin's own
`hd_` pictures (section 4.1) come before a pack's. `start = off` in a mod's `[mod]` keeps it off until the player turns it
on. Later: the HUD's pictures.

## 9. Checks the game makes (and a modder's tool)

At start, for every mod:

- `mod.ini` complete, the id unique, every file it names present, sizes within limits;
- pictures the right sizes, sounds a supported format, models and textures parse;
- stats and special numbers within limits;
- arenas: route tables consistent, every point reachable, start points valid;
- tournament packs: every driver and arena they name present and on.

A failed mod is listed with the reason and stays off. The same checks as a command-line tool for modders
(`tm2pc --check-mod <folder>`).

**Test in game** (the level editor's button): `OpenTM2.exe --test-arena <folder> [--car <name>] [--enemies N]`.
- The folder is an arena mod anywhere. It's checked first: with a problem, the problems are printed and the game quits
  without a window (exit code 1).
- It's read for this run only: not installed, not listed in Options > Mods, and on whatever the switches say. An
  installed arena with its id or uid is left out for the run.
- The game skips the menus and starts a one-player Deathmatch there with no kills goal: the player's own profile,
  controls, settings, and difficulty. Nothing counts in the profile's stats.
- `--enemies N`: 0 to 15 computer cars (default 3; fewer if the arena has less room), picked as a Challenge Match picks them. With 0 the match doesn't end:
  drive round with nothing to fight.
- `--car <name>`: player 1's car, a car's name (`roadkill`, `mr-grimm`; letters and digits, any case) or a skin's or
  character's id. With none, or one not found or off, car select opens first.
- The match has no kills goal and no time limit, so it goes on until the pause's Quit, which closes the game.
- `OpenTM2.exe --features` prints `features: test-arena`.

## 10. Online

- **The host's mods:** a server lists the mods it runs (ids, versions, and a hash of every file). The server browser
  shows them.
- **How many:** a server takes 256 mods (skins, vehicles, arenas, and tournaments that are on; 96 before v1.1.34, and
  the ones past it were left out without a word), and of them 128 skins and vehicles (the decomp's
  `TM2_PORT_MOD_CARS`: car select's most). Options > Mods' Online Mods row shows the count ("84/256"; "CARS 130/128"
  when only the cars are over), red past the limit. Host Server has a Mods row with the same count that opens Options >
  Mods; over the limit, Create server is gray (the user's 2026-12-25), and from there no more can be turned on past
  it. Offline any number can be on.
- **Joining:** missing or different mods are downloaded into `mods/` (only what the server lists, nothing else),
  checked, and turned on for that match. Everyone in a match runs exactly the same mods and version.
  Skins are the exception since v1.1.39: they are optional (Options > Mods > Download Skins, or Download Skins on the Server Mods page when joining).
- **Safe downloads:**
  - only data files of the allowed types (the formats in sections 4-8; no programs, scripts or libraries), checked
    by content, not just by name;
  - size limits per file and per mod;
  - names checked: nothing written outside its own folder in `mods/`;
  - every file checked against the hash the server listed; a file that fails is deleted;
  - downloaded mods are parsed by the same checks as local ones before use.
- **Game updates** are different (they are programs): the game checks at start for a newer version and offers it
  (as OpenCE does), downloaded only from our own signed releases, then restarts. Online play requires the newest
  version. This needs a public release channel first (the repositories are private today).

## 11. What has to be built (in order)

1. **Loading a car's files from a folder** instead of the disc (the decomp's `portCarSource`, `CAR_GROUPS.md` 7.7)
   and a mod car as a 16th+ car type on a base car (settings index 0x20 and up: `PER_CAR_PLAN.md` E). Car stats as
   data (`portCarProfile`, proposed in the decomp, not built).
2. Options > Mods, `mod.ini`, the checks (section 9).
3. Skins (the simplest: the model swap only).
4. Characters: stats, special templates, art in car select and Car Info, AI.
5. Arenas: levels loaded from a folder, `arena.ini` replacing the per-arena code (sky, lighting, start points, music,
   hills).
6. Custom Tournament (Local Play), then tournament packs and mod endings.
7. Sounds from mods; movies from a file.
8. Online: the mod list, downloads, the checks.
9. Tools: a model converter (common 3D formats, TM1's files), the mod checker, the template folders.

## 12. Open questions

- **Formats:** the DMD/TMS byte formats are not fully written down yet (the decomp has readers, not a spec);
  converters need them. A request for the decomp.
- **Sounds:** the game's sounds are one shared bank (`UACORE.VAB`); how to add a mod's samples (a port voice bank:
  the port already has 4 voices of its own, request 34).
- **Car select:** the turning car comes from one shared model file with exactly 14 cars and no free VRAM; mod cars
  need the port to draw them (as Dark Tooth's placeholder).
- **Arena code:** sky, lighting, start points, music track and events are set in code per arena; which become data.
- **Movies:** STR only (works today, needs a tool to make them) or a common format (a decoder in the game).
- **The roster:** the target is 128 mod drivers on top of the 15. The decomp keeps car numbers in signed bytes with
  mod cars from 0x20, which leaves room for about 96: a request to widen it.
- **Limits:** how many mod car types fit in one match (VRAM: 16 with texture banks), and memory for a mod arena's files.
  **Any number of mods can be on:** only what a match uses is loaded (its arena, its cars and their sounds); menus
  list mods by name and load a mod's pictures and car-select model only when shown.
- **TM1's files:** checking TM1's car and level formats against TM2's for a converter.

## 13. Voice packs

A voice pack (`mods/voices/<id>/`, `kind = voice`; the level editor's request, 2026-12-23) holds lines of speech, and a
`voice.ini` that names each one: the file, what it's for, and what it's about.

```
[voice]
line1 = minion_boss-intro.wav, boss intro, minion
line2 = darkside_boss-intro.ogg, boss intro, darkside
```

- **The file:** a WAV, OGG, MP3, or FLAC in the pack's folder, any name of lowercase letters, digits, `_`, and `-`.
- **What it's for:** `boss intro` for now. A kind this game version doesn't play is skipped (`--check-mod` notes it), so
  a newer pack's lines never stop an older game: the format stays open for later kinds (arena intro, bio, the
  announcer).
- **What it's about:** an id. The game's cars: `hammerhead`, `outlaw-2`, `warthog`, `mr-grimm`, `grasshopper`,
  `thumper`, `spectre`, `roadkill`, `twister`, `axel`, `mr-slam`, `shadow`, `sweet-tooth`, `minion`, `dark-tooth`
  (`mods/voice.c` `voice_car_id`); a mod character's: its id, or its `driver` (section 4).
- **Sound on this PC only:** a pack is never sent online and nobody waits for it. Its Options > Mods switch is the
  player's own, online too.

**Boss intros.** Where a Custom Tournament or a Versus Tournament sets a stage's bosses, a Boss intro row (shown once a
boss intro is installed): Auto (a line about that stage's boss, one at random when there are several), Off, or any boss
intro installed, whoever it's about (kept in the profile beside the tournament's setup, `stageN_boss_intro`). It plays in
place of the arena's intro as the boss's match starts (a Custom Tournament: the boss stage; a Versus Tournament: its boss
round; a Mod Tournament: its boss stages, always Auto), with Options > Audio's Arena intros (not Off) and Arena intro
volume. Online, a player who joins hears Auto. A mod character as a boss: Auto plays a line about its driver, else its id.

**Mod characters as bosses** (since v1.1.32): a Custom or Versus Tournament's Boss rows list the mod characters that are on,
after the game's cars. The profile keeps them by id (`stageN_boss_mods = tm1-darkside, `); one that is off or gone is
Minion. In a Versus Tournament's boss round, a player drives it.
