/* Mod arenas: one level number for all of them, the mod chosen by the port (mod_arena.c) */
#ifndef TM2PC_MOD_ARENA_H
#define TM2PC_MOD_ARENA_H
#include <stdint.h>

#define MOD_ARENA_LEVEL 13   /* the session's level for a mod arena (retail's are 1..12) */
#define MOD_ARENA_RANDOMS 128 /* randomN lines, at most (the pickup slots: 128 with decomp request 144) */
#define MOD_ARENA_PLAYS_AS 7 /* gameGetLevel's answer meanwhile: Holland, which no per-level rule singles out */

struct CPU;
int mod_arena_choose(const char *id);   /* by id or uid: 1 if found and read */
/* randomN = x, y, z, weapons | any | kinds (401..430): the pickup nearest to it comes back as another each time. The i-th
 * one's place, NULL: no more; mix: bit 0 any (health and turbo too), bits 1..30 just these kinds (400 + bit), 0 weapons */
const int32_t *mod_arena_random(int i, uint32_t *mix);
/* lightningN = x, y, z, range (MOD_ARENA_LIGHTNINGS at most): the lightning weapon works here, each point striking every
 * car within its range (each way by itself, as the game measures it) */
#define MOD_ARENA_LIGHTNINGS 4
int mod_arena_lightning(void);          /* how many points, 0 none */
int ma_lightning(struct CPU *c);        /* weaponLightningScan(car, human) in such an arena: 1 done here */
/* jumpN = x, y, z, width, to, x, y, z, height | x, y, z, width, push, x, y, z | x, y, z, width, speed, x, y: jump and speed pads (jump_pads.c) */
#define MOD_ARENA_JUMPS 16
typedef struct { int at[3], width, push, to[3], height, look; } MaJump; /* push: 1 thrown, 2 a speed pad (along the ground) */ /* to: the landing place, or the push, units a second */
int mod_arena_jumps(const MaJump **out); /* how many, 0 none */
void jump_pads_keep(void);
void jump_pads_round(void);
void jump_pads_tick(uint32_t rec, int human, int key);
/* teleN = x, y, z, radius, x, y, z, heading: floating teleporters (teleporters.c): a car touching the ball of `radius` around
 * the first place comes out at the second, facing `heading` (degrees), stopped, dropping from a little above */
#define MOD_ARENA_TELES 8
typedef struct { int at[3], radius, to[3], heading, look; } MaTele;
int mod_arena_teles(const MaTele **out); /* how many, 0 none */
void teleporters_keep(void);
void teleporters_round(void);
void teleporters_tick(uint32_t rec, int human, int key);
/* beltN = x, y, z, length, width, heading, speed: conveyor belts (conveyors.c): a car on the strip (its middle at x, y z,
 * `length` along the heading, `width` across) is carried along the heading (compass degrees) at `speed` units a second */
#define MOD_ARENA_BELTS 16
typedef struct { int at[3], length, width, heading, speed, look; } MaBelt;
int mod_arena_belts(const MaBelt **out); /* how many, 0 none */
void conveyor_way(int heading, int32_t *dx, int32_t *dy); /* x 4096 */
void conveyors_keep(void);
void conveyors_round(void);
void conveyors_tick(uint32_t rec, int human, int key);
/* animN = first, count, fps: a moving picture (anims.c): frames first..first + count - 1 of the arena's anim.tms (from 1),
 * each over the picture at its own VRAM place, fps a second */
#define MOD_ARENA_ANIMS 32
typedef struct { int first, count, fps; } MaAnim;
int mod_arena_anims(const MaAnim **out); /* how many, 0 none */
void mod_anims_frame(void);
void mod_anims_round(void);
/* lightN = x, y, z, r, g, b, size, kind: a colored light (hud_styles.c wm_lights), drawn as light added onto what's
 * behind it: kind 0 a glow around the place, size its radius; 1 a pool of light lying flat at z (on the ground) */
#define MOD_ARENA_LIGHTS 64
typedef struct { int at[3], rgb[3], size, pool; } MaLight;
int mod_arena_lights(const MaLight **out); /* how many (the highest N with a line), 0 none */
/* loopN = x, y, z, range, volume and loopN_file = name.wav: a sound looping at a place (sound_loops.c), heard within
 * range of a player's camera, volume 1-100 */
#define MOD_ARENA_LOOPS 16
typedef struct { int at[3], range, volume; char file[64]; } MaLoop;
int mod_arena_loops(const MaLoop **out); /* how many (the highest N with a line), 0 none */
const char *mod_arena_dir(void);
void sound_loops_frame(void);
/* moverN = speed (units a second), damage, loop (1 a loop, 0 back and forth) and moverN_points = x, y, z, ... (more lines
 * add more): a model (arena.dmd's transform node 4120 + N - 1) running along the points (movers.c) */
enum { MOD_ARENA_FAR = 70000 }; /* the farthest a line's place may be from the middle, each way (an arena up to 128,000 across, decomp request 143) */
#define MOD_ARENA_MOVERS 16
#define MOD_ARENA_MOVER_POINTS 64
/* moverN_roof = width, length, height: a roof cars ride (centered on the path, its top that high over the points;
 * none = no riding); moverN_regen = 1: a player riding it regains health and weapons, as on Hong Kong's trains */
/* Since v1.1.38 (the Level Editor's requests 34, 35, 36, and 39), any of these (more: 1 with one; a mover without them runs
 * as before): moverN's third number 2 = once, first point to last; moverN_event = K: it waits at its first point, solid,
 * until event K starts; moverN_trigger = 0: until a car is on its roof, M: until mover M starts; then its round once, back to
 * the first point, and again the next time; moverN_until = K, seconds: gone that long after event K starts; moverN_end =
 * stop or hide (a once mover at its last point); moverN_speeds = s1, s2, ... (each stretch, in the order it goes over them:
 * back and forth, the way back after the way out); moverN_wait = point, seconds, ... (points from 1); moverN_level = 1,
 * facing: never turned or tilted; moverN_turn = degrees a second at most; moverN_facing = degrees: where the model's front
 * points as it's made (0 = +y); moverN_roll = radius, degrees a second at rest: rolls about its axle, that high over its
 * origin, by how far it goes */
enum { MA_MOVER_LOOP = 1, MA_MOVER_ONCE = 2 };
typedef struct {
    int speed, damage, loop, n, roof[3], regen;
    int32_t pt[MOD_ARENA_MOVER_POINTS][3];
    int more, event, trigger, until, until_ticks, hide, level, level_yaw, turn, facing, roll, roll_rest; /* (trigger: M + 1, 0 none, 1 a car) */
    int speeds, stretch[2 * MOD_ARENA_MOVER_POINTS], wait[MOD_ARENA_MOVER_POINTS];
} MaMover;
int mod_arena_mover_line(MaMover *mo, const char *what, const char *val); /* a moverN<what> line into mo: 1 read, 0 not */
int mod_arena_event_started(int k); /* set_pieces.c: event k (0..) has started */
int mod_arena_movers(const MaMover **out); /* how many (the highest N with a line), 0 none */
int mod_arena_mover_roofs(void); /* the movers' surfaces at the table's end (decomp request 141), 0: none */
void movers_publish(void);
void movers_keep(void);
void movers_forget(void);
void movers_reset(void);
void movers_step(void);
void movers_node(int k, uint32_t node, const int32_t place[3], int fine);
/* craneN = x, y, z, height, reach_min, reach_max[, heading]: a magnet crane (crane.c): its pivot (the tower's foot, on the
 * ground), the jib's height over it, how near and far the magnet runs out along it, where it points at the start
 * (compass degrees, 0 = +y); craneN_spot = x, y, z, radius: its cab, a player parks there to work it;
 * craneN_magnet = pull, damage, hold: how near a car's middle must be (default 160), what a dropped car takes when it
 * lands (default 20), the most seconds it holds one (default 8). Models: arena.dmd's nodes 4140 + 2 (N - 1) (the jib)
 * and 4141 + 2 (N - 1) (the magnet) */
/* spinnerN = x, y, z, axis x, axis y, axis z, degrees a second: a model (arena.dmd's transform node 4150 + N - 1) turning
 * about the point (x, y, z) and the axis the whole match (spinners.c); a fan, a propeller, a disco ball.
 * spinnerN_swing = from, to, out, wait, back, wait[, 1] (the Level Editor's request 38): instead of going round, it turns
 * about the same point and axis from one angle to the other (degrees from how the model rests), in `out` seconds, waits,
 * turns back in `back`, waits, and starts over (tenths of a second allowed); slowing toward each end, or at an even
 * speed with the 7th number 1. Its line's speed is then not used. A gate, a boom, a crane's wrecking ball */
#define MOD_ARENA_SPINNERS 16
typedef struct {
    int at[3], axis[3], speed;
    int swing, even;    /* (spinnerN_swing: 1 when it has one; its speed even) */
    int from, to;       /* (its angles, 4096 a turn) */
    int t[4];           /* (ticks, 60 a second: out, wait, back, wait) */
    int hits, damage;   /* (spinnerN_hit = damage, since v1.1.38, the Level Editor's request 42: 1 when it has one) */
} MaSpinner;
int mod_arena_spinners(const MaSpinner **out); /* how many (the highest N with a line), 0 none */
void spinners_node(int k, uint32_t node, const int32_t place[3], int fine);
void spinners_step(void);
void spinners_hit_rows(uint32_t table, int first); /* movers.c: the hitting spinners' rows of portMovers, from the row `first` */
int mod_arena_spinner_hits(void); /* how many spinners hit (a mover's row and object each) */
uint32_t movers_object(int row, uint32_t node, int fine, int id); /* movers.c: a scene object with a copy of the node, 0 none */
void spinners_reset(void);
void spinners_keep(void);
void spinners_forget(void);
/* weaponN = kind, x, y, z, range[, tilt]: a map weapon (map_weapons.c), its model arena.dmd's transform node 4170 + N - 1
 * turning about (x, y, z); a shot that hits its hit boxes sets it off. weaponN_wait = seconds before it fires again;
 * weaponN_beam = x, y, z: where its beam starts, from (x, y, z), the model at rest (it turns with it); weaponN_sound =
 * file.wav: the arena's own sound when it fires (sound_loops.c).
 * Kinds: radar (TM3's Tokyo dish), sphinx (TM3's Egypt: a remote bomb going off in range is struck by its laser from
 * x, y, z, a bigger blast) */
#define MOD_ARENA_WEAPONS 8
enum { MA_WEAPON_NONE, MA_WEAPON_RADAR, MA_WEAPON_SPHINX };
typedef struct { int kind, at[3], range, tilt, wait, beam[3]; char sound[64]; } MaWeapon; /* (tilt: the most degrees it tips up or down; wait:
                                                                         * ticks; beam: where its beam starts, from (x, y, z), at rest) */
int mod_arena_weapons(const MaWeapon **out); /* how many (the highest N with a line), 0 none */
void map_weapons_node(int k, uint32_t node, const int32_t place[3], int fine);
void map_weapons_hit(int kind, int shooter_id); /* weaponApplyHit (profile/feat_hooks.c): a hit on a hit box with that id */
void map_weapons_step(void);
void map_weapons_reset(void);
void map_weapons_keep(void);
void map_weapons_forget(void);
int map_weapons_beam(int k, int32_t from[3], int32_t to[3], int *left, int *total); /* (the drawing: a beam shown) */
int map_weapons_sphinx(void); /* 1 if the arena has one (its remote bombs' explosions are asked about: map_weapons_bomb) */
void map_weapons_bomb(const int32_t at[3]); /* a remote bomb going off there (ma_BombCheck) */
void sound_loops_once(const char *file, const int32_t at[3], int range); /* sound_loops.c: the arena's WAV, once, there */
void jump_pads_throw(int key, int px, int py, int vz); /* jump_pads.c: a car thrown (units a second), as by a push pad */
#define MOD_ARENA_CRANES 4
typedef struct { int at[3], height, reach[2], heading, spot[4], pull, damage, hold, magnet, cable, look, eye[6], has_eye; } MaCrane;
/* (look: craneN_look, 0 beam (TM4's pale column, the default), 1 rings (the blue beam with rings), 2 cable; cable: look 2;
 * eye: craneN_eye, the driver's eye and the point it looks at from the pivot, in the jib's frame: out, side, up each) */
int mod_arena_cranes(const MaCrane **out); /* how many (the highest N with a line), 0 none */
void crane_node(int k, int j, uint32_t node, const int32_t place[3], int fine);
void crane_step(void);
void crane_round(void);
void crane_forget(void);
void crane_keep(void);
void crane_input(uint32_t rec);
void crane_tick(uint32_t rec, int human, int key);
int crane_driver(uint32_t rec);
int mod_arena_fog(const int **out); /* fog = near, far, r, g, b: 1 when it has one (runtime/gpu_psyz.c) */
int mod_arena_roof_chase(void); /* roof_chase: 0 the plain rule, 1 straight only at a target in the car's own section, 2 never */
int mod_arena_ice_grip(void); /* ice_grip (percent), 0 off a mod arena */
int mod_arena_ice_slow(void); /* ice_slow (percent of speed a second), 0 off a mod arena */
void ice_keep(void), ice_reset(void); /* ice.c: ground class 5 */
int crane_let_go_of(int key);
int crane_spot_open(int k); /* crane.c: 1 while no breakable still stands over crane k's cab spot (its ring shown) */ /* a car on a magnet let go: 1 it was */
int crane_eye(uint32_t rec, int32_t eye[3], int16_t rot[3]);
void crane_hide(int k, int on); /* crane k's jib and magnet models out of (1) or back in (0) the view being drawn */
int crane_draw(int k, int32_t mag[3], int32_t tip[3], int32_t hang[3], int *yaw, int *driver, int *has_magnet); /* (has_magnet: 1 the model's, +2 holding a car; hang: the magnet drawn, mag the grab) */
/* transportN = speed, loop and its lines: a craft on a path that lifts a car from its pickup spot in a beam and lets it
 * go over its drop-off (transports.c; the level editor's request 22, TM4's Neon City hover craft) */
#define MOD_ARENA_TRANSPORTS 4
#define MOD_ARENA_TRANSPORT_POINTS 64
typedef struct { MaMover path; int pickup[4], dropoff[4], beam; } MaTransport; /* (path: speed, loop, n, pt; the rest 0) */
int mod_arena_transports(const MaTransport **out); /* how many (the highest N with a line), 0 none */
void transports_node(int k, uint32_t node, const int32_t place[3], int fine);
void transports_forget(void);
void transports_reset(void);
void transports_step(void);
void transports_keep(void);
void transports_tick(uint32_t rec, int human, int key);
void transports_after(uint32_t rec, int human, int key); /* after a computer car's drive: a carried one back under its craft */
int transports_draw(int k, int32_t craft[3], int *yaw, int32_t car_top[3], int *has_model); /* 0 none, 1 empty, 2 carrying (car_top its roof) */
int transports_carrying(int key); /* the transport carrying car key, -1 none */
/* eventN and its lines: set pieces (set_pieces.c) */
#define MOD_ARENA_EVENTS 4
enum { MA_EVENT_NONE, MA_EVENT_BREAK, MA_EVENT_BOMB, MA_EVENT_TIME };
typedef struct { int id, tip, to[3], toward, degrees, ticks, delay, hidden; } MaPart; /* to: the pivot (tip) or the way (move); hidden: not there until its delay is up */
typedef struct {
    int how, at[3], range; /* (a time: at[0], seconds) */
    int parts; MaPart part[8];
    int grounds, ground[24], links, link[48], closes, close[8], shows, show[8];
    int blasts, blast[4][5], smokes, smoke[8][3];
} MaEvent;
int mod_arena_events(const MaEvent **out);
void set_pieces_keep(void);
enum { MA_DEATHS = 16 }; /* death spots (arena.ini deathN, mod_arena.c) */
void death_spots_keep(void);
void death_spots_reset(void);
void death_spots_break(const int32_t at[3]);
int mod_arena_deaths(void);
/* floorN = x, y, z, half x, half y: a breakable lying flat in the road (TM3's Tokyo grate): the one within 400 of x, y, z
 * (its top's middle) is hurt by every shot that lands on the arena within the area, up to 300 above it (set_pieces.c) */
enum { MA_FLOORS = 8 };
int mod_arena_floors(const int (**out)[5]);
void set_pieces_floor_hit(const int32_t at[3], int amount);
void set_pieces_forget(void);
void set_pieces_reset(void);
enum { MOD_ARENA_POINTS = 512 };        /* route points a mod arena may have (decomp request 147; the game's 140) */
int mod_arena_point_limit(void);        /* route_ways.c: 512, or 140 in a build without them */
void mod_arena_ways_step(void);
void mod_arena_ways_load(void);
enum { MOD_ARENA_SURFACES = 512 };      /* ground surfaces a mod arena may have (decomp request 140; the game's 225) */
int mod_arena_surface_limit(void);      /* 512, or 225 in a build without the decomp's TM2_PORT_SURFACES */
void mod_arena_section_set(int section, int first, int last); /* a section's surfaces (16-bit ranges, else bytes) */
void set_pieces_step(void);
int mod_arena_on(void);                 /* the session's level is the chosen mod arena */
const char *mod_arena_name(void);
const char *mod_arena_id(void);         /* its mod's id, "" none */
const char *mod_arena_music(void);      /* its own music file, "" none */
/* music_parts = from-to, from-to, from-to (the Level Editor's request 40): its own music file's parts, in seconds (tenths
 * and more allowed), for fights, driving, and quiet, in that order on the line, anywhere in the file, touching or not; two
 * parts: fights and quiet (driving plays quiet). A part without "-to" goes on to the next part's start, the last to the
 * file's end. cd_audio.c plays the part that suits the moment, each going round by itself (Twisted Metal: Black's three
 * songs an arena) */
int mod_arena_music_parts(double from[3], double to[3]); /* how many (0, 2, or 3); a to of -1: up to the next start */
/* music_order = driving, fights, quiet: the parts' order one after another with Options > Audio > Dynamic music off;
 * without it, as they come in the file. Fills order[] with music_parts' numbers (0..n-1), each once; 0: not valid */
int mod_arena_parse_order(const char *val, int n, int order[3]);
int mod_arena_music_order(int n, int order[3]); /* 0: the arena gives none (or a wrong one) */
int mod_arena_parse_parts(const char *val, double from[3], double to[3]); /* (mods.c's check too) 0: not 2 or 3 parts */
const char *mod_arena_intro(void);      /* its intro file, "" none */
const char *mod_arena_dir(void);        /* its folder (a slash at the end), "" none */
const char *mod_arena_uid(void);        /* its mod's uid, "" none */
int mod_arena_test_level(void);         /* tests: TM2PC_TEST_MOD_ARENA=<id>: MOD_ARENA_LEVEL, else 0 */
int mod_arena_file(struct CPU *c, uint32_t dest, const char *name);       /* (vp_FileLoad) */
long mod_arena_file_size(const char *name);                               /* (vp_FileOpen) its size, -1 not a mod arena's */
#define MOD_ARENA_DMD_LOW 737300   /* arena.dmd at 0x80019C40, up to the EXE */
#define MOD_ARENA_BIG_DMD 0x200000 /* in the big level area (decomp request 145; the Level Editor's request 31): 2 MiB */
int mod_arena_dmd_limit(void);     /* the build's: MOD_ARENA_BIG_DMD with the area, else MOD_ARENA_DMD_LOW */
uint32_t mod_arena_level_base(void); /* where the level file is loaded (its header, its roots: the file's own words) */
void mod_arena_file_name(struct CPU *c, const char *dir, const char *ext); /* (the level's DMD / TMS names) */
/* its people (arena.ini's person, walk, and spot lines; vplus/arena_people.c) */
typedef struct {
    int walk, aim, die; /* its pictures: that many of each, in this order */
    int gun;            /* 0 none, 1 bullets, 2 missiles */
    int safe;           /* nothing hurts it */
    int jet;            /* a jetpack: first and count are spots, not walks */
    int first, count;
} ArenaPerson;
const ArenaPerson *mod_arena_person(int n); /* pedestrian number n's (0..5), NULL none */
const int *mod_arena_walk(int i);           /* x, y of its two ends, and its height */
const int *mod_arena_spot(int i);           /* x, y, z */
int mod_arena_hills(const int32_t (**xyz)[3]); /* King of the Hill's places (arena.ini's hill lines): their count, 0 none */

#endif
