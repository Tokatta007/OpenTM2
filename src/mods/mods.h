/* Mods (docs/MODDING.md): the folders under mods/, each with its mod.ini, checked when the game starts. */
#ifndef TM2PC_MODS_H
#define TM2PC_MODS_H

enum { MOD_CHARACTER, MOD_SKIN, MOD_ARENA, MOD_TOURNAMENT, MOD_TEXTURES, MOD_VOICE, MOD_KINDS }; /* (new kinds last: a server names a mod's by number; MOD_VOICE: a voice pack, mods/voice.c) */
enum { MODS_MAX = 512, MODS_FORMAT = 1 }; /* (MODS_FORMAT: the newest mod.ini format this game reads) */
enum { MOD_NAME_MAX = 16 }; /* a mod's name: letters at most (as a profile's, PROFILE_NAME_MAX: the game's fixed letter sprites) */

/* A character's own numbers ([character] in its mod.ini, MODDING.md 4.2), as the decomp's per-car profile takes them
 * (car_numbers.h TM2PortCarProfile, request 70, CAR_PROFILES.md): stats-block fields over the base car's, and the special's numbers */
enum { MOD_STATS = 24, MOD_STAT_STEP = 1, MOD_STAT_SPECIAL = 2, MOD_STAT_RADAR = 4 };
enum { MOD_PS_NONE, MOD_PS_OVERDRIVE, MOD_PS_VENOM, MOD_PS_MOLOTOV }; /* the port's own specials (ModStats.port_special) */
typedef struct {
    int n;                                  /* stat entries */
    unsigned char offset[MOD_STATS], width[MOD_STATS];
    short value[MOD_STATS];
    int flags;                              /* MOD_STAT_*: step, recharge / max_specials, radar replace the base's */
    short step, recharge;
    signed char max_specials;
    unsigned char radar[3];
    short special;                          /* the special's template (decomp request 73, SPECIAL_TEMPLATES.md): 0 the base's own, a car type
                                             * (0x10..0xE0) or a pickup (0x101..0x164) */
    int sp_n;                               /* its numbers: field ids (TM2_SPN_*) and values */
    unsigned char sp_field[16];
    short sp_value[16];
    unsigned char port_special;             /* MOD_PS_*: one of the port's own specials (vplus/mod_specials.c), fired in
                                             * place of the template's or through it */
    short boost_time, boost_mass, boost_speed; /* overdrive: frames of free turbo, the car's mass meanwhile (percent), its top
                                               * speed meanwhile (percent of its turbo's) */
    short boost_accel;
    short ram;       /* ram_damage: its rams' damage (percent, 0: 100) */
    short boost_ram; /* overdrive: its first ram's damage, as a hit from the side, at its full speed on a light car (percent; 0: the game's ram) */
    short boost_ramp, boost_fade, boost_damage; /* overdrive: the share of its time it takes to reach its top speed (percent, 0: by
                                             * its acceleration), the frames its speed takes back to the car's own after it,
                                             * damage added to a ram */
    short flame_left_damaged;               /* its left turbo flame this much lower once it looks damaged (Darkside's broken stack) */
    unsigned char boost_one_ram;            /* overdrive: its first ram on another car uses it up */
    unsigned char shot_steps;               /* special_steps: its shots move this many times a frame (1..16; past the game's speed cap) */                      /* overdrive: its acceleration past the turbo's top speed (percent of the turbo's) */
    short slow, slow_time, poison;          /* venom: the hit car's top speed taken (percent), for how long (frames),
                                             * its damage over that time (per second) */
    short fire_radius, fire_time, push, blast_damage;     /* molotov: its ground fire's radius (percent of napalm's), how long it burns
                                             * (frames), its blast's push at the middle and its damage */
    unsigned char trail[3], has_trail;      /* special_trail: its missile's trail color (venom's green unless set) */
    unsigned char shot_trail[2][3], has_shot_trail; /* a skin's shot_trail and shot_trail_sparkle: its kept special trail's
                                             * colors outside team games (bit 0 the first, bit 1 the sparkle) */
    unsigned char ai_ahead, ai_behind;      /* computer drivers' chance to fire it (percent, 0: the template's own) */
    unsigned char ai_fire;                  /* [ai] fire_chance: how often its computer driver fires (1..100, 0: its
                                             * special template's, decomp request 87) */
    int has_team;                           /* team_paint set (a skin's too): else its own colors in team games */
    unsigned char team_paint[32];           /* car.tms image 0's palette entries that take the team's color, a bit each */
    unsigned char team_more;                /* team_paint_2 .. team_paint_8: the pictures after the first with paint (bit 0: the second) */
    unsigned char team_paint_more[7][32];
    short team_strength, team_brightness, team_lift; /* percent: the least color a painted entry gets (35), its brightness
                                                      * times this (100), plus this (0: black paint can show a color) */
    short carsel_far;                       /* car select: its distance there (percent of the usual; 0: its base car's) */
    short carsel_up;                        /* car select: how much higher it stands there (model units) */
    short carsel_middle;                    /* car select: how far the model's middle is from its base car's, along its
                                             * length (model units, its +y): the turntable spins it about its own middle */
} ModStats;

enum { MOD_WHEEL_W = 320, MOD_WHEEL_H = 260, MOD_HOLE = 32 }; /* (wheel.bmp, hole.bmp, at most) */
typedef struct {
    char dir[600];       /* its folder, with a slash at the end */
    int kind;             /* MOD_* (its kind's folder) */
    char id[48], uid[40], name[64], version[16], author[48], requires[200];
    char pack[64], pack_id[48]; /* [mod] pack / pack_id: the pack it came in (the editor's skin packs, its request 18):
                                 * Options > Mods lists a pack's mods together with one switch; "" none. Menus only */
    int format;           /* game_version */
    int base;             /* a character's or a skin's car (car-select number 0..14), else -1 */
    char driver[32];      /* [character] driver: who it is, the same in several packs (tm1-darkside and tm3-darkside:
                           * darkside): one car-select entry, Select going between them; a voice line's "about" may name
                           * it. "" none: its id alone */
    ModStats stats;       /* a character's own numbers (a skin: none, its car's; both: team_paint) */
    int scream;           /* a skin's or character's death scream: 0 its car's, 1 the male one, 2 the female one ([skin] or
                           * [character] scream = male / female; a character's scream.wav plays in its place) */
    int cockpit;          /* a car's first person view (vplus/cockpit.c): 0 plain, 1 its cockpit.bmp, 2 its wheel.bmp too */
    short wheel_at[2];    /* where the wheel's middle is in it */
    int ok;               /* passed every check */
    unsigned long long fingerprint; /* its allowed files' (mod_files.c): the same mod on every machine has the same */
    long bytes;           /* those files' size */
    char why[120];        /* else the first problem, for the menus ("missing car.dmd") */
    int start_off;        /* [mod] start = off: off until the player turns it on (Twisted Metal 1's bullet holes) */
    int alt;              /* another version of a mod here (the same id and uid, other files: a server's, downloaded):
                           * used only online, with a server that has exactly it; offline the player's own is (mod_on) */
    int test;             /* the --test-arena folder (the level editor's Test in game): this run only, always on, not in
                           * Options > Mods; an installed arena with its id or uid is left out */
    int stand_in;         /* a replay's mod car whose files are not here (mods_stand_in): its place in the list only, no
                           * folder; drawn as its base car */
} Mod;

extern const char *const mod_kind_folders[MOD_KINDS]; /* "characters", "skins", "arenas", "tournaments", "textures", "voices" */

int mods_scan(const char *game_folder); /* reads <game folder>/mods: the count found */
int mods_rescan(void);              /* again (a download added one) */
void mods_set_test_arena(const char *folder); /* --test-arena: an arena mod folder anywhere, read with the others */
const char *mods_test_arena_id(void); /* its id once read and passed its checks, else NULL */
int mods_checked_kind(void);        /* the kind of the folder mods_check_one checked last (-1 none) */
void mods_make_folders(void); /* mods/ and each kind's folder, made if missing */
const char *mods_game_folder(void);
int mods_count(void);
const Mod *mods_get(int i);
/* One mod folder, checked alone (tm2pc --check-mod <folder>): 1 if it passes; every problem printed. */
int mods_check_one(const char *folder);
/* tm2pc --new-mod <kind> <id>: mods/<kind>s/<id>/mod.ini from the template, with a fresh uid; 1 if made */
int mods_new(const char *kind, const char *id);

/* Options > Mods: each mod's switch, kept in tm2pc.ini's [mods] by its uid (a new mod is on). A mod is used when it
 * has no problem and is on. mods_generation changes with every switch (the users rebuild their lists). */
int mod_on(const Mod *m);
int mod_on_here(const Mod *m); /* the player's own switch, a server's set or not (a voice pack: sound on this PC only) */

/* A tournament pack's setup ([tournament], [level1].., [endings] in its mod.ini, MODDING.md 7), as written: drivers are a
 * game car's name ("Sweet Tooth") or a car mod's id, arenas an arena's name ("Los Angeles") or an arena mod's id (who
 * plays it finds them: ui/options.c) */
enum { TOUR_PACK_LEVELS = 8, TOUR_PACK_CARS = 32, TOUR_PACK_NAME = 48 };
typedef struct {
    int levels;
    struct { char arena[TOUR_PACK_NAME]; int enemies; char boss[2][TOUR_PACK_NAME]; int bosses;
             char boss_text[4][TOUR_PACK_NAME]; int boss_lines; /* the screen before the boss battle */ } level[TOUR_PACK_LEVELS];
    char opponents[TOUR_PACK_CARS][TOUR_PACK_NAME]; /* the computer cars are drawn from these (none: the regular drivers) */
    int opponents_n;
    struct { char driver[32], file[24]; } ending[TOUR_PACK_CARS]; /* a driver's ending: ending_<file>.txt / .bmp / .mpg */
    int endings_n;
} TourPack;
int mods_tour_pack(int i, TourPack *out); /* mod i's: 1 if it is a tournament pack and could be read */
void mod_set_on(int i, int on); /* (saves [mods]) */
int mods_generation(void);
/* Texture packs (textures/<pack>, docs/MODDING.md 8.3): only this PC's screen, so a server's set never turns them on or off,
 * and none travels. The first pack that is on and has the file: its path in out (1), else 0 */
int mods_texture_file(const char *name, char *out, int size);
int mod_texture_name(const char *name, unsigned *key); /* "0123abcd.bmp": a picture's key (1), else 0 */
enum { MOD_TEXTURE_SIZE = 512 }; /* (a side, at most: a place in the renderer's atlas) */
/* Options > Mods: Random computer drivers include the characters that are on (Challenge Match, Custom Tournament and
 * Survival; the game's Tournament never), [mods] random_characters */
int mods_cpu_characters(void);
void mods_set_cpu_characters(int on);
int mods_used(void); /* Use mods: off, only a server's are on */
void mods_set_used(int on);
int mods_cpu_skins(void);
void mods_set_cpu_skins(int on);
int mods_skin_portraits(void); /* car select shows a skin's own driver portrait */
void mods_set_skin_portraits(int on);
int mods_colors_hidden(void); /* other players' car colors not shown on this PC (vplus/car_paint.h) */
void mods_set_colors_hidden(int on);
int mods_skins_original(void); /* other players' skins drawn as their original cars, on this PC only (vplus/skin_original.c) */
void mods_set_skins_original(int on);
int mods_download_skins(void); /* joining a server, the skins this PC lacks are downloaded (net/lobby_mods.c); off: not, their cars look normal */
void mods_set_download_skins(int on);
int mods_replay_skins(void); /* replays show the skins of the match (the ones here); off: every car its normal look */
void mods_set_replay_skins(int on);
int mods_replay_colors(void); /* replays show the players' own car colors (vplus/car_paint.h) */
void mods_set_replay_colors(int on);
/* Online: a server's mods are on and every other mod is off while it is set (uids: 32 hex digits each, and each one's
 * fingerprint: exactly that version; count of them); NULL clears it (back to Options > Mods). */
void mods_online_set(const char (*uids)[40], const unsigned long long *fingerprints, int count);
/* A replay's mod car that is not here (vplus/replay.c): in the list until the replay's set goes (mods_online_set NULL). 1 if it fits */
int mods_stand_in(const char *uid, unsigned long long fingerprint, const char *name, int base, int character);
int mods_online_mod(int i); /* the server's i-th mod: its index here (that uid and those files), -1 */
int mods_online(void); /* the server's set is in force */
const char *mods_online_uid(int i); /* its i-th mod's uid, in the server's order; NULL past the end */
int mods_find(const char *uid, unsigned long long fingerprint); /* the mod with that uid and those files: its index, -1 */
/* A character's sound (mod_wav.c): its samples mixed to mono, at their own rate */
typedef struct { short *pcm; int frames, rate; } ModWav;
enum { MOD_ENGINE_SECONDS = 4, MOD_SPECIAL_SECONDS = 6, MOD_SCREAM_SECONDS = 4 }; /* (both fit one bank of the port's: vplus/mod_sounds.c) */
int mod_wav_read(const char *path, ModWav *w, int max_seconds, char *why, int why_size); /* 1 if read */
void mod_wav_free(ModWav *w);
int mod_adpcm_size(int frames); /* the SPU ADPCM's bytes for that many samples */
void mod_adpcm_encode(const short *pcm, int frames, int loop, unsigned char *out);
/* A character's ending video (mod_video.c): checked (1 if it may be played; else why), played (skip: 1 to stop) */
int mod_video_check(const char *path, char *why, int why_size);
int mod_video_play(const char *path, int (*skip)(void));

#include <stdio.h>
void mods_ini_key(const char *key, const char *val);
void mods_ini_write(FILE *f);

/* Dark Tooth's second phase as a look of his (decomp request 118, DARK_TOOTH_PLAYER.md): Select on Dark Tooth (14) cycles his own look, this,
 * then his skins. A port-side car number only (below the mods' 0x20 + m): the game is given 14 and the player's bit in
 * portDtPlayer.phase2 (vplus/mod_cars.c mod_dt2_*); online its lobby skin index is LOBBY_SKIN_DT2. */
#define LOOK_DT2 0x1F
#define LOBBY_SKIN_DT2 (-2)
int mod_is_look(int number);               /* a look Select gives a car (a skin, or LOOK_DT2) */
void mod_dt2_human(int h, int number);     /* human h's car number as handed to the game: LOOK_DT2 sets h's bit */
unsigned mod_dt2_mask(void);               /* the humans playing Dark Tooth's second phase (bit h) */

#endif
