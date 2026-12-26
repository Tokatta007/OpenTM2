/* The port's own specials for characters (mods/characters, [character] special = ..., docs/MODDING.md 4.2): new
 * behavior the game's specials have none of, run here around the game's own code.
 *
 * - overdrive (TM1's Darkside, the user's design 2026-12-11): no shot. For special_boost_time frames the car drives
 *   on the game's turbo (4x acceleration, flame and sound) without using turbo fuel, past it to special_boost_speed
 *   percent of the turbo's top speed, and weighs
 *   special_boost_mass percent of its mass (at most 90: 100 is Dark Tooth's double damage), so its rams throw cars
 *   as a heavy car's do (car_collision.c: the heavier car's push, car_contact_resolve.c: ram damage by mass). The
 *   user's 2026-12-15: with special_boost_ramp it reaches its top speed in that share of its time, special_boost_one_ram
 *   ends it at its first ram on another car (special_boost_damage more, and the car knocked away by special_push as a
 *   missile's hit does), and after it the speed over the car's own goes in special_boost_fade frames.
 * - venom (TM1's Pit Viper): the freeze missile (mods.c sets its freeze to 1 tick), and its hit slows the car for
 *   special_slow_time frames (its speed held under 100 - special_slow percent of its top speed; with its turbo on, of
 *   the turbo's, so the turbo still gets it away a little faster: the user's) and takes
 *   special_poison health a second meanwhile (carApplyDamage, type 2: an energy shield blocks it, the hit flashes).
 *
 * - molotov (TM1's Yellow Jacket, the user's design: twice the fire's radius, a longer fire on the ground, a blast that
 *   knocks cars back, not the most damaging): the napalm shot; where it bursts, 4 of the game's ground fires instead of
 *   one, at the corners that make the fire special_fire_radius percent as wide (its fires burn in a square: 4 at the
 *   corners of one twice as wide cover it with no gap), held at their middle age until they last special_fire_time
 *   frames; and every other car near (teammates only with friendly fire) pushed away, special_push at the middle, half
 *   of it at the edge, less its mass percent, as a missile's push (carKnockBack), and hurt by special_blast_damage (the
 *   user's 2026-12-13: 15; a car hit directly takes special_damage alone, not both).
 *
 * - a character's own shot model: a car.dmd whose turbo-flame switch (+6) has a third step (the game shows steps 0
 *   and 1 only) has its special's shot drawn as that step (tools/tm1: TM1's Sizzle splat and molotov bottle), the
 *   shot's hits unchanged; a napalm shot so drawn has no trail (TM1's bottle had none).
 *
 * Every number is per car slot and kept with the machine (killcam_keep: rollback, replays), so online plays the same
 * on every machine. Frames are game frames (20 a second). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mods/mods.h"
#include "vplus/cars.h"
#include "vplus/vplus.h"

int mod_of_slot(int slot); /* vplus/mod_cars.c */
void killcam_keep(void *p, size_t n);

enum { SLOTS = 64 }; /* (TM2_CAR_SLOT_CAP) */
static struct {
    int16_t boost;      /* overdrive: frames left */
    int16_t mass;       /* the car's own mass, while boosted (0: not changed) */
    int16_t slow;       /* venom: frames left */
    int8_t slow_pct;    /* its top speed taken */
    int8_t rate;        /* poison a second */
    int8_t acc;         /* (poison owed, twentieths) */
    int8_t boost_on;    /* overdrive: on (its last frame too) */
    int16_t from;       /* the poisoner's slot */
    int16_t id;         /* the poisoned car's object id (carApplyDamage's target) */
    int16_t from_speed; /* overdrive: the speed it started at (along its way: below 0 going the other way) */
    int8_t dir;         /* overdrive: 1 forward, -1 backward (rear fire) */
    int16_t go[2];      /* overdrive: its speed (game units) along x and y as its step began, before any collision */
    int32_t go_at[2];   /* (and where it was then: at 277 mph a step takes it past a car's middle) */
    int16_t fade;       /* (it is over) frames its extra speed still has */
    int16_t rammed;     /* the slot it rammed this frame, + 1: ended and pushed at the frame's end */
    int16_t again, again_left; /* (it is over) that slot, and the frames it can't ram it again: one special, one ram */
    uint32_t ice_was;   /* venom: its ice record's held step before the green ice went in (0: none in) */
} sp[SLOTS];

/* the record offsets: a human's (0x814) and a computer car's (0x854) */
#define O_SLOT(h) ((h) ? 0x004u : 0x006u)
#define O_DEAD(h) ((h) ? 0x09Cu : 0x06Cu)        /* state.dead */
#define O_FROZEN(h) ((h) ? 0x0A9u : 0x079u)      /* state.frozen */
#define O_SHIELD(h) ((h) ? 0x0AAu : 0x07Au)      /* state.energy_shield */
#define O_HELD(h) ((h) ? 0x0B9u : 0x089u)        /* state.f1D: held by Mr. Slam */
#define O_FLAME(h) ((h) ? 0x0B8u : 0x088u)       /* state.f1C: the turbo flame on */
#define O_TURBO_IN(h) ((h) ? 0x0D3u : 0x047u)    /* input.turbo */
#define O_MASS(h) ((h) ? 0x1C6u : 0x576u)        /* stats.mass */
#define O_CAP(h) ((h) ? 0x204u : 0x5B4u)         /* stats.speed_cap */
#define O_LAUNCH(h) ((h) ? 0x200u : 0x5B0u)      /* stats.accel_launch */
#define O_ACCEL_TOP(h) ((h) ? 0x1FCu : 0x5ACu)   /* stats.accel_top */
#define O_STATE(h) ((h) ? 0x09Cu : 0x06Cu)       /* state: +4 accelerating, +7 reversing, +0xB a wheel in the air */
#define O_SPEED(h) ((h) ? 0x6E6u : 0x726u)       /* motion.speed (s16) */
#define O_FUEL(h) ((h) ? 0x7FAu : 0x83Au)        /* weapons.turbo */

static int16_t r16(uint32_t a) { return (int16_t)mem_r16(&M.cpu, a); }
static void w16(uint32_t a, int v) { mem_w16(&M.cpu, a, (uint16_t)v); }
static int slot_of(uint32_t rec, int human)
{
    int s = r16(rec + O_SLOT(human));
    return s >= 0 && s < SLOTS ? s : -1;
}
static const ModStats *stats_of(int slot)
{
    int i = mod_of_slot(slot);
    const Mod *m = i >= 0 ? mods_get(i) : NULL;
    return m && m->kind == MOD_CHARACTER ? &m->stats : NULL;
}
int mod_specials_own(int slot) /* 1: the car's special is the port's own, not its base car's (vplus/four.c: no far camera) */
{
    const ModStats *st = stats_of(slot);
    return st && st->port_special != MOD_PS_NONE;
}
static int humans_now(void)
{
    int n = (int)mem_r32(&M.cpu, GA(0x80181014u)); /* humanCarTotal */
    return n < 0 ? 0 : n > CARS_HUMANS_MAX ? CARS_HUMANS_MAX : n;
}
static uint32_t rec_of_slot(int slot, int *human) /* a car's record by its slot, 0 none */
{
    for (int i = 0; i < humans_now(); i++)
        if (r16(HUMAN_REC(i) + 4) == slot) { *human = 1; return HUMAN_REC(i); }
    for (int i = 0; i < cars_ai_count(); i++)
        if (r16(AI_REC(i) + 6) == slot) { *human = 0; return AI_REC(i); }
    return 0;
}
static int can_drive(uint32_t rec, int human)
{
    return !mem_r8(&M.cpu, rec + O_DEAD(human)) && !mem_r8(&M.cpu, rec + O_FROZEN(human)) && !mem_r8(&M.cpu, rec + O_HELD(human));
}

/* the game's turbo top speed (carThrottleSteer): 4/3 of the car's, 140..180 mph (a game frame is 3 ticks) */
static int turbo_cap(uint32_t rec, int human)
{
    int t = (int)mem_r32(&M.cpu, rec + O_CAP(human)) * 4 / 3, lo = 3 * 2660 / 100 * 32, hi = 3 * 3420 / 100 * 32;
    return t < lo ? lo : t > hi ? hi : t;
}

static int in_ram(uint32_t a) { return a >= 0x80000000u && a < 0x81000000u; }
static uint32_t car_groups(void) /* portCarGroups (decomp include/semantic/car_groups.h), 0 none */
{
    static uint32_t cg = 1;
    if (cg == 1) cg = port_sym("portCarGroups");
    return cg;
}
static uint32_t slot_key(int s) { return car_groups() ? mem_r32(&M.cpu, car_groups() + 0x100 + 4u * (uint32_t)s) : 0; }

/* a car's turbo flame step: 0 off, 1 its flame, 2 (a character's own: Darkside's red one) by portCarTurboSetStep of its
 * key (the game sets it only as the flame turns on or off, so a step set here stays until then) */
static void turbo_step(int s, int step)
{
    static uint32_t step_fn = 1;
    if (step_fn == 1) step_fn = port_sym("portCarTurboSetStep");
    uint32_t key = slot_key(s);
    if (key && step_fn) guest_call(step_fn, key, (uint32_t)step, 0, 0);
}
/* the slot's car file's turbo flame switch's child k (the converter's own steps past the game's two: tools/tm1), 0 none */
static uint32_t turbo_child(int s, int k)
{
    uint32_t key = slot_key(s) >> 4;
    uint32_t sw = car_groups() && key && key < 48 ? mem_r32(&M.cpu, car_groups() + 0x908 + 4u * key) : 0; /* (turbo) */
    if (!in_ram(sw) || mem_r8(&M.cpu, sw) != 9 || mem_r8(&M.cpu, sw + 6) <= k) return 0;
    uint32_t m = mem_r32(&M.cpu, sw + 0x10 + 4u * (uint32_t)k);
    return in_ram(m) ? m : 0;
}
static int red_flames(int s) /* an overdrive with its own red flame (the turbo switch's third step) */
{
    const ModStats *st = stats_of(s);
    return st && st->port_special == MOD_PS_OVERDRIVE && turbo_child(s, 2);
}

/* the venom's look until 2026-12-18 (the user's 2026-12-11): the freeze's ice block, green, in the car's ice record
 * (portCarGroups .freeze: its held step, child 2); now its green palette (tint_on, below). ice_off: the record's own
 * back, should a kept state still hold one */
static int frozen_now(int v) /* (a freeze's ice on the car: the game's own, its time its own) */
{
    int human = 0;
    uint32_t rec = rec_of_slot(v, &human);
    return rec && mem_r8(&M.cpu, rec + O_FROZEN(human));
}
static void ice_off(int v)
{
    uint32_t key = slot_key(v);
    if (!sp[v].ice_was) return;
    uint32_t rec = key && (key >> 4) < 48 ? car_groups() + 0xF08 + 264u * (key >> 4) : 0;
    if (rec && mem_r32(&M.cpu, rec + 0x18) == turbo_child(sp[v].from, 3)) { /* (still ours: not a new battle's record) */
        mem_w32(&M.cpu, car_groups() + 0xF08 + 264u * (key >> 4) + 0x18, sp[v].ice_was);
        if (!frozen_now(v)) guest_call(GA(0x80124C00u), key, 0, 0, 0); /* (a freeze's ice stays, its time its own) */
    }
    sp[v].ice_was = 0;
}

/* the venom's look on a poisoned car (the user's TM1 playtest 4, 2026-12-18, in place of the green ice: on some cars it
 * covered only the front): its body palette green while poisoned. Written in the game's frame, the same on every
 * machine (the banks are the match's state); the car's own palette kept out of the rolled-back state, put back after,
 * only over our green (not over a car loaded since) */
int vp_car_body_clut(int group, int *px, int *py, int *pbank); /* vplus/fixes.c */
int vp_car_body_clut_put(const uint16_t *pal, int group);
void gpu_vram_read_bank(int bank, int x, int y, int w, int h, uint16_t *p); /* runtime/gpu.c */
int vp_round_frames(void); /* vplus/fixes.c */
static int test_on = -1, log_on; /* (tests: TM2PC_TEST_SPECIAL_FIRE, TM2PC_SPECIALS_LOG) */
static struct { uint8_t have, green; int32_t group; uint16_t own[256], tint[256]; } pal[SLOTS];
static uint16_t green_of(uint16_t c);
static int slot_group(int s) { return car_groups() ? (int)mem_r32(&M.cpu, car_groups() + 4u * (uint32_t)s) : -1; }
/* the car's other pictures' palettes (its file has several, each its own: TM1's Warthog's doors, wheels, glass), of its
 * solid polygons; its glows, flames, and shadow keep their colors. Only in the car's own bank: in the PS1's VRAM itself a
 * picture may be the arena's or another car's */
enum { PALS_MAX = 12 };
void vp_car_clut_put(const uint16_t *pal, int x, int y, int bank, int n); /* vplus/fixes.c */
static struct { int32_t n; struct { int16_t x, y, n; uint16_t own[256], tint[256]; } p[PALS_MAX]; } pals[SLOTS];
static void pals_add(int s, int bank, uint32_t clut, uint32_t tpage, int bx, int by)
{
    int x = (int)(clut & 0x3F) * 16, y = (int)(clut >> 6) & 0x1FF, n = (tpage >> 7 & 3) == 0 ? 16 : 256;
    if ((int)(tpage >> 9 & 0x7F) != bank || (tpage >> 7 & 3) > 1 || x + n > 1024 || (x == bx && y == by)) return;
    int k = pals[s].n;
    for (int i = 0; i < k; i++) if (pals[s].p[i].x == x && pals[s].p[i].y == y) return;
    if (k >= PALS_MAX) return;
    pals[s].p[k].x = (int16_t)x, pals[s].p[k].y = (int16_t)y, pals[s].p[k].n = (int16_t)n;
    gpu_vram_read_bank(bank, x, y, n, 1, pals[s].p[k].own);
    for (int i = 0; i < n; i++) pals[s].p[k].tint[i] = green_of(pals[s].p[k].own[i]);
    pals[s].n = k + 1;
}
/* the car's model tree (the game's nodes: tools/tm1/car_model.py Tm2Reader), its meshes' palettes */
static void pals_walk(int s, uint32_t node, int bank, int bx, int by, int depth)
{
    if (!in_ram(node) || (node & 3) || depth > 24) return;
    int op = mem_r8(&M.cpu, node) & 0x7F, id = mem_r16(&M.cpu, node + 2);
    if (op == 9 && id && (id & 15) == 6) return; /* (the turbo flames) */
    if (op == 0) {
        uint32_t p = mem_r32(&M.cpu, node + 0xC), count = mem_r32(&M.cpu, node + 0x10);
        for (; count && count < 4096 && in_ram(p); count--) {
            uint32_t words = mem_r8(&M.cpu, p + 2), colors = mem_r8(&M.cpu, p + 1), uv = p + 16 + 4 * colors;
            if ((mem_r8(&M.cpu, p) & 0x7F) && !(colors && (mem_r8(&M.cpu, p + 19) & 2)))
                pals_add(s, bank, mem_r32(&M.cpu, uv) >> 16, mem_r32(&M.cpu, uv + 4) >> 16, bx, by);
            if (!words) return;
            p += 4 * words;
        }
        return;
    }
    if (op == 2) {
        uint32_t n = mem_r32(&M.cpu, node + 0x10);
        for (uint32_t i = 0; i < n && n < 16; i++) {
            uint32_t r = mem_r32(&M.cpu, node + 0x14 + 4 * i);
            if (in_ram(r)) pals_walk(s, mem_r32(&M.cpu, r + 8), bank, bx, by, depth + 1);
        }
        return;
    }
    uint32_t n, at;
    switch (op) {
    case 1: n = mem_r8(&M.cpu, node + 0x14), at = 0x18; break;
    case 3: n = mem_r8(&M.cpu, node + 0x0B), at = 0x20; break;
    case 4: n = mem_r8(&M.cpu, node + 0x12), at = 0x14; break;
    case 5: n = mem_r8(&M.cpu, node + 0x26), at = 0x28; break;
    case 9: n = mem_r8(&M.cpu, node + 6), at = 0x10; break;
    case 12: n = mem_r16(&M.cpu, node + 6), at = 8; break;
    default: return;
    }
    for (uint32_t i = 0; i < n && n < 64; i++) pals_walk(s, mem_r32(&M.cpu, node + at + 4 * i), bank, bx, by, depth + 1);
}
static uint16_t green_of(uint16_t c)
{
    if (!(c & 0x7FFF)) return c; /* (see-through) */
    int r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31, l = (r * 77 + g * 150 + b * 29) >> 8;
    int nr = l * 3 / 10, ng = l * 8 / 10 + 7, nb = l * 2 / 10;
    if (ng > 31) ng = 31;
    uint16_t o = (uint16_t)(nr | ng << 5 | nb << 10);
    return (uint16_t)((o ? o : 0x0020) | (c & 0x8000));
}
static void tint_on(int s)
{
    int group = slot_group(s), x, y, bank;
    if (group < 0 || !vp_car_body_clut(group, &x, &y, &bank)) return;
    if (!pal[s].have || pal[s].group != group) {
        gpu_vram_read_bank(bank, x, y, 256, 1, pal[s].own);
        for (int i = 0; i < 256; i++) pal[s].tint[i] = green_of(pal[s].own[i]);
        pal[s].have = 1, pal[s].group = group;
        uint32_t obj = car_slot_object(s);
        pals[s].n = 0;
        if (bank && in_ram(obj)) pals_walk(s, mem_r32(&M.cpu, obj + 0x11C), bank, x, y, 0);
        if (log_on) fprintf(stderr, "specials: slot %d %d more palettes\n", s, pals[s].n);
    }
    vp_car_body_clut_put(pal[s].tint, group);
    for (int i = 0; i < pals[s].n; i++) vp_car_clut_put(pals[s].p[i].tint, pals[s].p[i].x, pals[s].p[i].y, bank, pals[s].p[i].n);
    pal[s].green = 1;
}
static void tint_off(int s)
{
    if (!pal[s].green) return;
    pal[s].green = 0;
    int x, y, bank;
    uint16_t now[256];
    if (pal[s].group != slot_group(s) || !vp_car_body_clut(pal[s].group, &x, &y, &bank)) return;
    gpu_vram_read_bank(bank, x, y, 256, 1, now);
    int back = !memcmp(now, pal[s].tint, sizeof now);
    if (back) {
        vp_car_body_clut_put(pal[s].own, pal[s].group);
        for (int i = 0; i < pals[s].n; i++) vp_car_clut_put(pals[s].p[i].own, pals[s].p[i].x, pals[s].p[i].y, bank, pals[s].p[i].n);
    }
    if (log_on) fprintf(stderr, "specials: frame %d slot %d green off (%s)\n", vp_round_frames(), s, back ? "its own colors back" : "not ours: left");
}

static void boost_end(int s, uint32_t rec, int human)
{
    const ModStats *st = stats_of(s);
    sp[s].fade = (int16_t)(sp[s].boost_on && rec && st ? st->boost_fade : 0);
    sp[s].boost_on = 0;
    if (red_flames(s)) turbo_step(s, rec && mem_r8(&M.cpu, rec + O_FLAME(human)) ? 1 : 0); /* (its own turbo, or none) */
    else if (rec && mem_r8(&M.cpu, rec + O_FLAME(human))) turbo_step(s, 1); /* (its own turbo still on: shown again) */
    if (sp[s].mass && rec) w16(rec + O_MASS(human), sp[s].mass);
    sp[s].mass = 0;
    sp[s].boost = 0;
}

/* venom shots in flight (by projectile record): their last place, for their hit's puff */
enum { SHOTS_MAX = 64 };
static struct { int32_t on, pos[3], car, human, tail; } vshot[SHOTS_MAX]; /* (tail: frames its trail is still held at the car) */
static int8_t fast[SHOTS_MAX]; /* special_steps: a shot's extra moves a frame (its type, to know it is still the same shot) */
static int16_t fast_type[SHOTS_MAX];
static uint32_t fast_obj[SHOTS_MAX]; /* (its object, its life a frame ago: the slot's next shot, of the same type and
                                      * perhaps the same object, is not sped up: its life starts over, higher) */
static int16_t fast_life[SHOTS_MAX];
static void venom_puffs(void);
static void venom_tail(int i);

/* a laser (a character's own beam, tools/tm1 car_model.py add_beam: Crimson Fury's). The shot goes straight out of the car's
 * front (or back, a rear shot) and reaches what it hits in one frame, in short moves, so it passes through no car; the
 * beam is then drawn for BEAM_SHOWN frames from the car's bumper to there, on the car: the user's 2026-12-18, "straight
 * ... very fast, with no homing ... just one laser out the front". (It was a streak of up to 3,000 behind a shot in
 * flight, left in the world: it hung in the air ahead of the car and slid aside as the car turned.) One model
 * whose points are set to its length (a matrix longer than 1 along it was not drawn at all). BEAM_MUZZLE: its start from the car's middle */
enum { BEAM_N = 10, BEAM_SHOWN = 5, BEAM_MOVE = 50, BEAM_MUZZLE = 64, BEAM_PIECES = 40, BEAM_FAR = 12000 };
/* (from: where it left the car; to: where it ended; up: how much higher than the car; obj, type: the shot it is. The game
 * gives its slot to the next shot fired, often a computer car's homing missile: not the beam's any more then) */
static struct { int32_t on, slot, left, from[3], to[3], up, rear, ended, type; uint32_t obj; } beam[SHOTS_MAX];
int mod_specials_beam(uint32_t obj) /* (vplus/interp.c) */
{
    for (int i = 0; i < SHOTS_MAX; i++)
        if (beam[i].on && mem_r32(&M.cpu, GA(0x801A5B08u) + 980u * (uint32_t)i + 0x34) == obj) return 1;
    return 0;
}
static int has_beam(int s) { return turbo_child(s, 2 + BEAM_N - 1) != 0; }

int mod_specials_no_lock(uint32_t rec) /* world_marks.c: a player's special that goes straight or is a ram: no target to show */
{
    int s = slot_of(rec, 1);
    const ModStats *st = s >= 0 ? stats_of(s) : NULL;
    return st && (has_beam(s) || st->port_special == MOD_PS_OVERDRIVE);
}

int vp_round_serial(void), vp_round_frames(void); /* vplus/fixes.c */

/* the molotov: shot i in flight is one (its thrower's slot + 1); blast: a burst this frame, pushed after the shot's own
 * hit (whose smaller push would replace it); fire_hold: frames ground fire i is still held */
enum { FIRES = 30, FIRE_SIZE = 40, FIRE_REACH = 200, BLAST_REACH = 520 };
static int8_t molotov[SHOTS_MAX];
static struct { int32_t on, push, pos[3], damage, hit; } blast[SLOTS]; /* (hit: the object id the shot hit, 0 none) */
static int16_t fire_hold[FIRES];
static uint32_t fire_rec(int i) { return GA(0x801842C4u) + (uint32_t)(FIRE_SIZE * i); } /* groundFires */

void F_8010C020_orig(CPU *c);
void vp_GroundFireSpawn(CPU *c) /* groundFireSpawn(pos), where a napalm bursts (pos: its object's place) */
{
    uint32_t pos = c->r[4];
    int i = 0, free_n = 0;
    while (i < SHOTS_MAX && !(molotov[i] && mem_r32(&M.cpu, GA(0x801A5B08u) + 980u * (uint32_t)i + 0x34) + 0xA8 == pos)) i++;
    int s = i < SHOTS_MAX ? molotov[i] - 1 : -1;
    int hit = i < SHOTS_MAX ? (int32_t)mem_r32(&M.cpu, GA(0x801A5B08u) + 980u * (uint32_t)i + 0x0C) : 0;
    const ModStats *st = s >= 0 && s < SLOTS ? stats_of(s) : NULL;
    if (i < SHOTS_MAX) molotov[i] = 0;
    uint8_t was[FIRES];
    for (int k = 0; k < FIRES; k++) was[k] = mem_r8(&M.cpu, fire_rec(k)), free_n += !was[k];
    if (!st || st->port_special != MOD_PS_MOLOTOV) {
        F_8010C020_orig(c);
        for (int k = 0; k < FIRES; k++)
            if (!was[k] && mem_r8(&M.cpu, fire_rec(k))) fire_hold[k] = 0;
        return;
    }
    const CPU regs = *c; /* (the game's registers at the call, for each spawn) */
    int32_t at[3];
    for (uint32_t a = 0; a < 3; a++) at[a] = (int32_t)mem_r32(&M.cpu, pos + 4 * a);
    int off = FIRE_REACH * (st->fire_radius - 100) / 100, made = 0;
    static uint32_t ground = 1;
    if (ground == 1) ground = GA(0x800EF340u); /* worldGroundHeightAt */
    if (off > 0 && free_n >= 8) /* (nearly every fire in use: one, as a napalm's) */
        for (int k = 0; k < 4; k++) {
            mem_w32(&M.cpu, pos, (uint32_t)(at[0] + (k & 1 ? off : -off)));
            mem_w32(&M.cpu, pos + 4, (uint32_t)(at[1] + (k & 2 ? off : -off)));
            mem_w32(&M.cpu, pos + 8, (uint32_t)(at[2] + 128));
            int g = (int)guest_call(ground, pos, 0, 0, 0);
            if (abs(g - at[2]) > 256) continue; /* (over a drop, or in a wall) */
            mem_w32(&M.cpu, pos + 8, (uint32_t)g);
            *c = regs;
            F_8010C020_orig(c);
            made++;
        }
    for (uint32_t a = 0; a < 3; a++) mem_w32(&M.cpu, pos + 4 * a, (uint32_t)at[a]);
    if (made < 4) {
        *c = regs;
        F_8010C020_orig(c);
    }
    for (int k = 0; k < FIRES; k++)
        if (!was[k] && mem_r8(&M.cpu, fire_rec(k))) fire_hold[k] = (int16_t)(st->fire_time - 100);
    blast[s].on = 1, blast[s].push = st->push, blast[s].damage = st->blast_damage, blast[s].hit = hit;
    for (uint32_t a = 0; a < 3; a++) blast[s].pos[a] = at[a];
    if (log_on) fprintf(stderr, "specials: molotov of slot %d bursts at %d %d %d, %d fires\n", s, at[0], at[1], at[2], made < 4 ? made + 1 : made);
}

int vp_team_blocks_damage(int victim_key, int attacker_slot); /* vplus/fixes.c */
static int poisoning; /* (the venom's or the molotov's damage call running: profile/feat_hooks.c counts it as the special) */
static void blast_push(int s)
{
    for (int k = 0; k < humans_now() + cars_ai_count(); k++) {
        int human = k < humans_now(), i = human ? k : k - humans_now();
        uint32_t rec = human ? HUMAN_REC(i) : AI_REC(i), p = rec + (human ? 0x6FCu : 0x73Cu);
        if (slot_of(rec, human) == s || mem_r8(&M.cpu, rec + O_DEAD(human)) || vp_team_blocks_damage(human ? i : CARS_HUMANS_MAX + i, s)) continue;
        int d[3], far_ = 0;
        for (uint32_t a = 0; a < 3; a++) {
            d[a] = (int32_t)mem_r32(&M.cpu, p + 4 * a) - blast[s].pos[a];
            if (abs(d[a]) > far_) far_ = abs(d[a]);
        }
        if (far_ >= BLAST_REACH) continue;
        double len = sqrt((double)d[0] * d[0] + (double)d[1] * d[1]);
        const uint32_t dir = 0x80DF6C40u; /* (the port's scratch) */
        mem_w32(&M.cpu, dir, len < 1 ? 0 : (uint32_t)(int32_t)(d[0] * 4096.0 / len));
        mem_w32(&M.cpu, dir + 4, len < 1 ? 4096 : (uint32_t)(int32_t)(d[1] * 4096.0 / len));
        mem_w32(&M.cpu, dir + 8, 0);
        int push = blast[s].push - blast[s].push * far_ / (2 * BLAST_REACH);
        push -= push * r16(rec + O_MASS(human)) / 100;
        if (push > 0) guest_call(GA(0x800E5F24u), rec, (uint32_t)human, dir, (uint32_t)push); /* carKnockBack */
        uint32_t id = guest_call(GA(0x8011D280u), (uint32_t)i, (uint32_t)human, 0, 0); /* carObjectId */
        int hurt = (int)id == blast[s].hit ? 0 : blast[s].damage;
        if (log_on) fprintf(stderr, "specials: frame %d blast of slot %d pushes slot %d by %d, damage %d (%d away)\n", vp_round_frames(), s, slot_of(rec, human), push, hurt, far_);
        if (!hurt) continue;
        poisoning = 1;
        guest_call5(GA(0x800E5628u), id, (uint32_t)hurt, dir, 2, (uint32_t)s); /* carApplyDamage */
        poisoning = 0;
    }
}
static void molotovs_frame(void)
{
    for (int s = 0; s < SLOTS; s++)
        if (blast[s].on) blast[s].on = 0, blast_push(s);
    for (int i = 0; i < SHOTS_MAX; i++) { /* (gone without a fire: on the water, on some objects) */
        uint32_t rec = GA(0x801A5B08u) + 980u * (uint32_t)i;
        if (molotov[i] && (r16(rec + 2) != 15 || r16(rec + 4) <= 0)) molotov[i] = 0;
    }
    for (int k = 0; k < FIRES; k++) {
        if (!fire_hold[k]) continue;
        uint32_t f = fire_rec(k);
        if (!mem_r8(&M.cpu, f)) { fire_hold[k] = 0; continue; }
        if (log_on) fprintf(stderr, "specials: frame %d fire %d age %d held %d more\n", vp_round_frames(), k, r16(f + 4), fire_hold[k]);
        if (r16(f + 4) < 60) continue;
        fire_hold[k]--;
        w16(f + 4, 59); /* (its age back: the game adds 1 a frame, and ends it at 100) */
        for (uint32_t j = 0; j < 5; j++) { /* (its flames' sprites: their time with it) */
            uint32_t o = mem_r32(&M.cpu, f + 0x14 + 4 * j);
            if (in_ram(o) && r16(o + 0x0C) > 0 && r16(o + 0x0C) < 30) w16(o + 0x0C, 30);
        }
    }
}
int mod_specials_poisoning(void) { return poisoning; }
/* a ram's damage to the car in slot v by slot s (profile/feat_hooks.c, carApplyDamage; 0 for a straight one, by the
 * game's own rule: it scales with the angle between a car's way and the hit): an overdrive's is more, and its
 * first one uses it up (both at the frame's end: the collision's own push comes after this call) */
static void overdrive_push(int s, int v)
{
    const ModStats *st = stats_of(s);
    int human = 0, vhuman = 0;
    uint32_t rec = rec_of_slot(s, &human), vrec = rec_of_slot(v, &vhuman);
    if (!st || !rec || !vrec || !st->push || mem_r8(&M.cpu, vrec + O_DEAD(vhuman))) return;
    double d[2];
    for (uint32_t a = 0; a < 2; a++)
        d[a] = (double)(int32_t)mem_r32(&M.cpu, vrec + (vhuman ? 0x6FCu : 0x73Cu) + 4 * a) - (int32_t)mem_r32(&M.cpu, rec + (human ? 0x6FCu : 0x73Cu) + 4 * a);
    double len = sqrt(d[0] * d[0] + d[1] * d[1]);
    const uint32_t dir = 0x80DF6C40u; /* (the port's scratch) */
    mem_w32(&M.cpu, dir, len < 1 ? 0 : (uint32_t)(int32_t)(d[0] * 4096.0 / len));
    mem_w32(&M.cpu, dir + 4, len < 1 ? 4096 : (uint32_t)(int32_t)(d[1] * 4096.0 / len));
    mem_w32(&M.cpu, dir + 8, 0);
    int push = st->push - st->push * r16(vrec + O_MASS(vhuman)) / 100;
    if (push > 0) guest_call(GA(0x800E5F24u), vrec, (uint32_t)vhuman, dir, (uint32_t)push); /* carKnockBack */
    if (log_on) fprintf(stderr, "specials: frame %d slot %d's overdrive rams slot %d, push %d\n", vp_round_frames(), s, v, push);
}
/* with special_boost_ram (the user's 2026-12-15: the game's own ram supercharged, not a system of its own): the first ram
 * is the game's ram as if it hit the car's side, whatever the angle (carCarCollision: twice the speed the car is given x 12
 * / the rammer's top speed; that speed the rammer's, by the two masses, at most the rammed car's top speed), and more for
 * the speed past that, which the game doesn't count: x special_boost_ram percent at twice his turbo's top speed on a car of
 * half the rammer's mass or less, two thirds of that with none of it. By the cars' own top speeds and masses: the game
 * changes a computer car's top speed as it drives (half, or more than its own), and a special would do half to one what it
 * does to another. 0: only a scrape (the rammer not driving at the other car), the game's own, nothing used up; or a car
 * that takes no rams */
static int top_speed_of(int slot, uint32_t rec, int human) /* its own, in the game's units */
{
    static const short base[16] = {119, 92, 96, 127, 101, 125, 121, 111, 131, 119, 141, 103, 92, 113, 127, 127}; /* (by type: carStats*) */
    const ModStats *st = stats_of(slot);
    int mph = base[mem_r32(&M.cpu, rec + (human ? 0x90u : 0x30u)) >> 4 & 15];
    for (int i = 0; st && i < st->n; i++)
        if (st->offset[i] == 0x52) mph = st->value[i];
    return mph * 57 / 100 * 32;
}
static int ram_hit(int s, int v, const ModStats *st)
{
    int human = 0, vhuman = 0;
    uint32_t rec = rec_of_slot(s, &human), vrec = rec_of_slot(v, &vhuman);
    if (!rec || !vrec) return 0;
    double d[2];
    for (uint32_t a = 0; a < 2; a++)
        d[a] = (double)(int32_t)mem_r32(&M.cpu, vrec + (vhuman ? 0x6FCu : 0x73Cu) + 4 * a) - sp[s].go_at[a];
    double len = sqrt(d[0] * d[0] + d[1] * d[1]), go = sqrt((double)sp[s].go[0] * sp[s].go[0] + (double)sp[s].go[1] * sp[s].go[1]);
    double at = len < 1 || go < 1 ? 0 : (d[0] * sp[s].go[0] + d[1] * sp[s].go[1]) / (len * go); /* (the cosine: 1 straight at it) */
    int cap = top_speed_of(s, rec, human), vcap = top_speed_of(v, vrec, vhuman), turbo = cap * 4 / 3;
    int mass = r16(vrec + O_MASS(vhuman)), own = sp[s].mass > 0 ? sp[s].mass : 1;
    if (sp[v].mass > 0) mass = sp[v].mass; /* (another overdrive's: its own) */
    turbo = turbo < 2528 ? 2528 : turbo > 3264 ? 3264 : turbo; /* (as turbo_cap) */
    double light = mass * 2 <= own ? 1 : own / (2.0 * mass), full = turbo * 2.0;
    double given = go * light < vcap ? go * light : vcap;
    double side = given * 24.0 / cap * (st->ram ? st->ram : 100) / 100;
    double past = go <= vcap || full <= vcap ? 0 : go >= full ? 1 : (go - vcap) / (full - vcap);
    int hit = (int)(side * st->boost_ram / 100.0 * (2 + past * light) / 3 + 0.5);
    if (hit < 1) hit = 1;
    if (log_on) fprintf(stderr, "specials: frame %d slot %d at %.0f mph, %.0f degrees off slot %d's middle (mass %d): side %.1f (top speeds %d, %d; given %.0f), past %.2f, light %.2f: %d\n", vp_round_frames(), s,
                        go * 100 / 57 / 32, acos(at > 1 ? 1 : at < -1 ? -1 : at) * 57.2958, v, mass, side, cap, vcap, given, past, light, hit);
    if (at < 0.5) return 0;
    static uint32_t rule = 1; /* (the balancing's: a Twister in her tornado or a leaping Grasshopper takes no ram at all) */
    if (rule == 1) rule = port_sym("portBalanceRam");
    return rule && guest_call(rule, vrec, (uint32_t)vhuman, (uint32_t)s, 100) == 0 ? 0 : hit;
}
int mod_specials_ram(int s, int v, int amount)
{
    if (s < 0 || s >= SLOTS || v < 0 || v >= SLOTS || s == v || amount < 0) return amount;
    const ModStats *st = stats_of(s);
    if (!st) return amount;
    int own = st->ram ? (amount * st->ram + 50) / 100 : amount; /* (ram_damage, on every ram) */
    if (sp[s].again_left && sp[s].again == v + 1) return 0;
    if (!sp[s].boost || sp[s].rammed) return own;
    int human = 0;
    if (!rec_of_slot(v, &human)) return own;
    for (int i = 0; i < (human ? humans_now() : cars_ai_count()); i++) /* (a teammate without friendly fire: nothing) */
        if (slot_of(human ? HUMAN_REC(i) : AI_REC(i), human) == v && vp_team_blocks_damage(human ? i : CARS_HUMANS_MAX + i, s)) return own;
    int hit = own;
    if (st->boost_ram) {
        int boosted = ram_hit(s, v, st);
        if (!boosted) return own;
        hit = boosted; /* (not the game's, even where it is more: 54 of a Spectre's 90, by a computer car's changed top speed) */
    }
    if (log_on) fprintf(stderr, "specials: frame %d slot %d's ram on slot %d: %d + %d damage (the game's %d)\n", vp_round_frames(), s, v, hit, st->boost_damage, amount);
    if (st->boost_one_ram || st->push) sp[s].rammed = (int16_t)(v + 1);
    return hit + st->boost_damage;
}
int mod_specials_boosting(int slot) { return slot >= 0 && slot < SLOTS && sp[slot].boost > 0; }
int mod_specials_char(int slot) { return slot >= 0 && slot < SLOTS && stats_of(slot) != NULL; }
static int32_t ai_last[SLOTS]; /* (mod_specials_ai_wait) */
static int round_seen; /* (vp_round_serial: a round started, everything over) */
void mod_specials_reset(void) /* a battle starts or ends */
{
    for (int s = 0; s < SLOTS; s++) ice_off(s), tint_off(s);
    memset(pal, 0, sizeof pal);
    memset(sp, 0, sizeof sp);
    memset(vshot, 0, sizeof vshot);
    memset(beam, 0, sizeof beam);
    memset(molotov, 0, sizeof molotov), memset(blast, 0, sizeof blast), memset(fire_hold, 0, sizeof fire_hold);
    memset(fast, 0, sizeof fast), memset(ai_last, 0, sizeof ai_last);
    round_seen = vp_round_serial();
}
static struct { int32_t left, turns, at[3], home[6]; } ram; /* (TM2PC_TEST_RAM's, below: kept too, so a step run again online
                                                             * places the cars the same) */
void mod_specials_keep_register(void)
{
    killcam_keep(&ram, sizeof ram);
    killcam_keep(sp, sizeof sp), killcam_keep(&round_seen, sizeof round_seen), killcam_keep(vshot, sizeof vshot);
    killcam_keep(beam, sizeof beam), killcam_keep(ai_last, sizeof ai_last);
    killcam_keep(molotov, sizeof molotov), killcam_keep(blast, sizeof blast), killcam_keep(fire_hold, sizeof fire_hold);
    killcam_keep(fast, sizeof fast), killcam_keep(fast_type, sizeof fast_type);
    killcam_keep(fast_obj, sizeof fast_obj), killcam_keep(fast_life, sizeof fast_life); /* (left out: a shot sped up flew on at the game's speed
                                                                                       * in a rewind, which differed from the battle) */
}

/* the overdrive's sound: its base car's special sound, tagged as the car's special (request 87: portSoundTag), so a
 * character's special.wav plays in its place (vplus/mod_sounds.c), as the game plays a special: the local player's
 * own at full volume, another car's placed in the world */
static void overdrive_sound(uint32_t car, int human, int s)
{
    int vp_special_sound_code(int car); /* vplus/fixes.c */
    int i = mod_of_slot(s);
    const Mod *m = i >= 0 ? mods_get(i) : NULL;
    int code = m ? vp_special_sound_code(m->base) : 0;
    static uint32_t tag = 1, feedback;
    if (tag == 1) tag = port_sym("portSoundTag"), feedback = port_sym("portHumanFeedback");
    if (!code || !tag) return;
    uint32_t was = mem_r32(&M.cpu, tag);
    mem_w32(&M.cpu, tag, 2u << 8 | (uint32_t)((s + 1) & 0xFF));
    if (human && feedback && guest_call(feedback, (uint32_t)r16(car), 0, 0, 0))
        guest_call(GA(0x800D3334u), (uint32_t)code, 0, 0, 99); /* soundPlay */
    else {
        uint32_t pos = car + (human ? 0x6FCu : 0x73Cu);
        if (mem_r32(&M.cpu, GA(0x801809E4u)) == 0) guest_call(GA(0x800D3550u), pos, 0, 0, 0); /* soundLocateForView0 */
        else guest_call(GA(0x800D3570u), pos, (uint32_t)-1, 0, 0);                            /* soundLocateForView */
        guest_call(GA(0x800D3334u), (uint32_t)code, 0, guest_call(GA(0x800D35A0u), 0, 0, 0, 0), 99);
    }
    mem_w32(&M.cpu, tag, was);
}

/* a computer car's own rules for the port's specials (the user's 2026-12-16: a computer Darkside used his again and again
 * and flew all over the arena): not again before AI_GAP frames (20 a second: the overdrive 5 s, the others 2 to 3), and
 * the overdrive and the laser, which go straight, only with a car in front of it in reach. Refused at no cost. The frame
 * of each slot's last one is kept with the network's states */
static double car_ahead(uint32_t rec, int human, int s, double reach) /* the cosine to the nearest enemy to its way, -1 none */
{
    double best = -1, go[2];
    for (uint32_t a = 0; a < 2; a++) go[a] = r16(rec + (human ? 0x732u : 0x772u) + 2 * a) / 4096.0; /* (as go[], its heading) */
    for (int k = 0; k < humans_now() + cars_ai_count(); k++) {
        int h = k < humans_now(), n = h ? k : k - humans_now();
        uint32_t car = h ? HUMAN_REC(n) : AI_REC(n);
        if (slot_of(car, h) == s || mem_r8(&M.cpu, car + O_DEAD(h)) || vp_team_blocks_damage(h ? n : CARS_HUMANS_MAX + n, s)) continue;
        double d[3], len = 0;
        for (uint32_t a = 0; a < 3; a++) {
            d[a] = (double)(int32_t)mem_r32(&M.cpu, car + (h ? 0x6FCu : 0x73Cu) + 4 * a) - (int32_t)mem_r32(&M.cpu, rec + (human ? 0x6FCu : 0x73Cu) + 4 * a);
            if (a < 2) len += d[a] * d[a];
        }
        len = sqrt(len);
        if (len < 1 || len > reach || fabs(d[2]) > 100 + len / 5) continue;
        double at = (d[0] * go[0] + d[1] * go[1]) / len;
        if (at > best) best = at;
    }
    return best;
}
int mod_specials_ai_wait(uint32_t car, int human)
{
    int s = slot_of(car, human);
    const ModStats *st = s >= 0 && !human ? stats_of(s) : NULL;
    if (!st) return 0;
    int laser = has_beam(s), over = st->port_special == MOD_PS_OVERDRIVE;
    if (!laser && !over && st->port_special != MOD_PS_VENOM && st->port_special != MOD_PS_MOLOTOV) return 0;
    int now = vp_round_frames(), gap = over ? 100 : laser ? 60 : 40;
    if (ai_last[s] && now - ai_last[s] < gap) return 1;
    if (over && car_ahead(car, 0, s, 2500) < 0.94) return 1;   /* (20 degrees) */
    if (laser && car_ahead(car, 0, s, 5000) < 0.993) return 1; /* (7 degrees) */
    ai_last[s] = now > 0 ? now : 1;
    if (log_on) fprintf(stderr, "specials: frame %d computer car in slot %d fires its special\n", now, s);
    return 0;
}

/* weaponFireSpecial (profile/feat_hooks.c feat_Special): 1 when the car's special is the port's and was used here (the
 * game's special left unfired; the caller still takes the charge) */
int mod_specials_fire(uint32_t car, int human)
{
    int s = slot_of(car, human);
    const ModStats *st = s >= 0 ? stats_of(s) : NULL;
    if (!st || st->port_special != MOD_PS_OVERDRIVE) return 0;
    if (!sp[s].mass) {
        int mass = r16(car + O_MASS(human)), heavy = mass * st->boost_mass / 100;
        sp[s].mass = (int16_t)(mass > 0 ? mass : 1);
        w16(car + O_MASS(human), heavy > 90 ? (mass > 90 ? mass : 90) : heavy);
    }
    sp[s].boost = st->boost_time;
    sp[s].boost_on = 1, sp[s].fade = 0, sp[s].rammed = 0;
    /* forward, backing up too; backward only with rear fire (the user's 2026-12-17: backing up, the special shot him
     * backward). The rear fire flag (weapons +5) is the launch's to clear: no launch here, so cleared here */
    uint32_t rear = car + (human ? 0x7C8u : 0x808u) + 5;
    sp[s].dir = mem_r8(&M.cpu, rear) ? -1 : 1;
    mem_w8(&M.cpu, rear, 0);
    sp[s].from_speed = (int16_t)(r16(car + O_SPEED(human)) * sp[s].dir);
    overdrive_sound(car, human, s);
    if (log_on) fprintf(stderr, "specials: frame %d slot %d overdrive (mass %d, recharge %d frames)\n", vp_round_frames(), s, r16(car + O_MASS(human)), r16(car + (human ? 0x7C8u : 0x808u) + 0x2C));
    return 1;
}

/* weaponFireSpecial's new projectile idx (profile/feat_hooks.c feat_Special): its trail's color, special_trail's (a
 * venom shot's green unless set: the freeze missile's is blue), by missileSetTrailColor as the game colors each
 * missile's; only the shots that have a trail (the missiles: types 10..14, the boomerang 51, Dark Tooth's 61) */
static uint32_t shot_model(int s) /* a character's own shot model (tools/tm1: TM1's sprite, the turbo switch's third step), else 0 */
{
    const ModStats *st = stats_of(s);
    return st && st->port_special != MOD_PS_OVERDRIVE ? turbo_child(s, 2) : 0;
}

/* A skin's shot model with its car's own trail (the user's pick, 2026-12-23, the skin editor's request): the stock shot
 * an animation (type 3: Mr. Grimm's skull) whose frames are flat meshes of see-through trail sheets (GP0 code bit 1)
 * with the solid face last. Each frame here is a group of that frame's mesh without its solid face (the same
 * primitives, a shorter count) and the skin's model, so the trail animates as the car's and the skin's model sits where
 * the face was. Built in high RAM per car slot at each launch (the same bytes each time: rollback-safe); 0 when the
 * stock shot isn't of that form (the skin's model alone, as before) */
#define SKIN_SHOT_RAM 0x80CAA000u /* free high RAM to 0x80CAF000 (fixes.c's SHIELD_RAM): 0x500 a car slot (precise.c's
                                   * emitter check knows its mesh copies) */
#define SKIN_SHOTS 16
/* A trail in other colors (the skin editor's requests, 2026-12-24): a skin's shot_trail (and shot_trail_sparkle) outside
 * team games (Crash's gold Aku Aku), and in a team game Mr. Grimm's trail in his team's color (VP_TEAM_TRAILS; online
 * always), a skin on him too. The sheets are copied with their tint bytes (+16; Mr. Grimm's red C9 00 00) set to the
 * color, and their palettes (reds and oranges) gray copies (gray_cluts), so the color reads as itself, not over red;
 * the skull's face (solid, its own colors) stays as it is. With a
 * sparkle the two colors take turns, sheet by sheet, a step further each frame, so the trail twinkles as it animates.
 * 0x800 a car slot, in free high RAM after interp.c's HI_OT (0x80C00000..0x80C14000); built at each launch, the same
 * bytes each time (the bank's palette too: the match's state, the same on every machine) */
#define SKIN_TRAIL_RAM 0x80C20000u
static const unsigned char (*trail_colors)[3];
static int trail_n;
void vp_car_clut_put(const uint16_t *pal, int x, int y, int bank, int n); /* vplus/fixes.c */
/* the sheets' pictures with their color taken out: a gray copy of each of their 16-color palettes (Mr. Grimm's eight,
 * one a sheet, darker toward the tail), on one brightness scale (the brightest of them all at full), so the fade stays.
 * In a car's texture bank (a skin's, or any car's when banks are live) at 960.., 511 up (four a row: x 960 on is the
 * fonts' in the PS1's VRAM, never a car's texture in a bank); in the PS1's VRAM itself (few cars: no banks) a run of
 * them in one row the load's VRAM-usage bitmap (80181038) leaves free, marked used there so no later load takes it; a
 * match keeps its run while its texels are still the gray copies (TRAIL_SPOT). gray_from / gray_to: each palette's
 * CLUT word and its copy's; gray_n 0: none made (the sheets keep their palettes) */
#define TRAIL_SPOT 0x80C30000u /* (free high RAM: the run's x, y, the bitmap's address, its count; guest RAM, so rollback-safe) */
#define GRAYS 12
static uint16_t gray_from[GRAYS], gray_to[GRAYS];
static int gray_n;
static int luma(uint16_t e) { return (77 * (e & 31) + 150 * (e >> 5 & 31) + 29 * (e >> 10 & 31)) >> 8; }
static void gray_cluts(uint32_t stock, uint32_t frames)
{
    CPU *c = &M.cpu;
    static int off = -1; /* (tests: TM2PC_TRAIL_NO_GRAY, the tint over the sheets' own palettes, as before) */
    if (off < 0) off = getenv("TM2PC_TRAIL_NO_GRAY") != NULL;
    gray_n = 0;
    if (off) return;
    int n = 0, bank = -1;
    for (uint32_t f = 0; f < frames; f++) { /* (every frame's see-through sheets: their palettes) */
        const uint32_t m = mem_r32(c, stock + 0x20 + 4 * f);
        uint32_t pr = mem_r32(c, m + 0x0C), cnt = mem_r32(c, m + 0x10);
        for (uint32_t i = 0; i < cnt && i < 64 && (mem_r8(c, pr + 0x13) & 2); i++, pr += 4u * mem_r8(c, pr + 2)) {
            const uint16_t cl = (uint16_t)mem_r16(c, pr + 0x16), tp = (uint16_t)mem_r16(c, pr + 0x1A);
            if ((tp >> 7 & 3) != 0) return; /* (4-bit sheets only) */
            if (bank < 0) bank = tp >> 9 & 0x7F;
            else if (bank != (tp >> 9 & 0x7F)) return; /* (all in one bank) */
            int k = 0;
            while (k < n && gray_from[k] != cl) k++;
            if (k == n) {
                if (n == GRAYS) return;
                gray_from[n++] = cl;
            }
        }
    }
    if (!n) return;
    uint16_t e[GRAYS][16], g[GRAYS][16];
    int top = 1;
    for (int k = 0; k < n; k++) {
        gpu_vram_read_bank(bank, (gray_from[k] & 0x3F) * 16, gray_from[k] >> 6 & 0x1FF, 16, 1, e[k]);
        for (int i = 0; i < 16; i++)
            if (e[k][i] & 0x7FFF && luma(e[k][i]) > top) top = luma(e[k][i]);
    }
    for (int k = 0; k < n; k++)
        for (int i = 0; i < 16; i++) {
            int v = luma(e[k][i]) * 31 / top;
            if (v < 1) v = 1; /* (never 0: black is the see-through one) */
            g[k][i] = e[k][i] & 0x7FFF ? (uint16_t)(v | v << 5 | v << 10 | (e[k][i] & 0x8000)) : e[k][i];
        }
    if (bank) {
        for (int k = 0; k < n; k++) {
            const int x = 960 + 16 * (k & 3), y = 511 - k / 4;
            vp_car_clut_put(g[k], x, y, bank, 16);
            gray_to[k] = (uint16_t)(y << 6 | x / 16);
        }
        gray_n = n;
        return;
    }
    const uint32_t words = mem_r32(c, GA(0x80181038u));
    if (!in_ram(words)) return;
    const int w = 16 * n;
    int x0 = (int)mem_r16(c, TRAIL_SPOT), y0 = (int)mem_r16(c, TRAIL_SPOT + 2);
    int kept = mem_r32(c, TRAIL_SPOT + 4) == words && (int)mem_r16(c, TRAIL_SPOT + 8) == n && x0 + w <= 1024 && y0 < 512;
    for (int k = 0; k < n && kept; k++) {
        uint16_t now[16];
        gpu_vram_read_bank(0, x0 + 16 * k, y0, 16, 1, now);
        kept = !memcmp(now, g[k], sizeof now);
    }
    if (!kept) { /* (the first free run, rows 256 on first: car textures' CLUTs fill the upper rows) */
        int found = 0;
        for (int pass = 0; pass < 2 && !found; pass++)
            for (int y = pass ? 0 : 256; y < (pass ? 256 : 512) && !found; y++)
                for (int x = 0; x + w <= 1024 && !found; x += 16) {
                    int fr = 1;
                    for (int t = 0; t < w && fr; t++) {
                        const int b = (y << 10) + x + t;
                        fr = !(mem_r32(c, words + 4u * (uint32_t)(b >> 5)) >> (b & 31) & 1);
                    }
                    if (fr) found = 1, x0 = x, y0 = y;
                }
        if (!found) return;
        for (int t = 0; t < w; t++) { /* (marked used: bitmapMarkUsed) */
            const int b = (y0 << 10) + x0 + t;
            const uint32_t a = words + 4u * (uint32_t)(b >> 5);
            mem_w32(c, a, mem_r32(c, a) | 1u << (b & 31));
        }
        mem_w16(c, TRAIL_SPOT, (uint16_t)x0), mem_w16(c, TRAIL_SPOT + 2, (uint16_t)y0), mem_w32(c, TRAIL_SPOT + 4, words);
        mem_w16(c, TRAIL_SPOT + 8, (uint16_t)n);
    }
    for (int k = 0; k < n; k++) {
        vp_car_clut_put(g[k], x0 + 16 * k, y0, 0, 16);
        gray_to[k] = (uint16_t)(y0 << 6 | (x0 + 16 * k) / 16);
    }
    gray_n = n;
}
/* the stock shot's frames, each in high RAM: with a model (a skin's), a group of the frame's sheets without the solid
 * face and the model; without one, the frame's whole mesh (its face too). The sheets in trail_colors when trail_n */
static uint32_t skin_shot_with_trail(int slot, uint32_t stock, uint32_t model)
{
    CPU *c = &M.cpu;
    if (!in_ram(stock) || mem_r8(c, stock) != 3) return 0;
    uint32_t frames = mem_r8(c, stock + 0x0B);
    if (frames < 1 || frames > 8 || mem_r8(c, stock + 0x12)) return 0; /* (one registered at load is stepped as its own) */
    uint32_t base = SKIN_SHOT_RAM + 0x500u * (uint32_t)slot, anim = base, grp = anim + 0x20 + 4 * frames, mesh = grp + 0x20 * frames;
    const uint32_t room = SKIN_TRAIL_RAM + 0x800u * (uint32_t)slot, room_end = room + 0x800u;
    uint32_t to = room;
    int fits = 1;
    if (mesh + 0x2C * frames > base + 0x500) return 0;
    gray_n = 0;
    for (uint32_t f = 0; f < frames; f++) {
        uint32_t m = mem_r32(c, stock + 0x20 + 4 * f);
        if (!in_ram(m) || mem_r8(c, m) != 0) return 0;
        uint32_t pr = mem_r32(c, m + 0x0C), n = mem_r32(c, m + 0x10), keep_n = 0;
        int solid = 0;
        for (uint32_t i = 0; i < n && i < 64; i++) { /* (the see-through ones first, then only solid ones) */
            if (!in_ram(pr)) return 0;
            int see = (mem_r8(c, pr + 0x13) & 2) != 0;
            if (see && solid) return 0;
            if (see) keep_n++; else solid = 1;
            pr += 4u * mem_r8(c, pr + 2);
        }
        if (!solid || !keep_n || n > 64) return 0;
        const uint32_t copied = model ? keep_n : n; /* (no model: the face too) */
        uint32_t me = mesh + 0x2C * f, g = grp + 0x20 * f;
        for (uint32_t k = 0; k < 0x2C; k += 4) mem_w32(c, me + k, mem_r32(c, m + k));
        mem_w32(c, me + 0x10, copied);
        if (trail_n && fits && f == 0) gray_cluts(stock, frames); /* (once the shot is known to be of that form) */
        if (trail_n && fits) { /* (the sheets in the new colors) */
            uint32_t from = mem_r32(c, m + 0x0C), start = to;
            for (uint32_t i = 0; i < copied && fits; i++) {
                uint32_t len = 4u * mem_r8(c, from + 2);
                if (len < 0x24 || to + len > room_end) { fits = 0; break; }
                for (uint32_t k = 0; k < len; k += 4) mem_w32(c, to + k, mem_r32(c, from + k));
                if (i < keep_n) {
                    const unsigned char *rgb = trail_colors[(i + f) % (uint32_t)trail_n];
                    for (int k = 0; k < 3; k++) mem_w8(c, to + 16 + (uint32_t)k, rgb[k]);
                    const uint16_t cl = (uint16_t)mem_r16(c, from + 0x16);
                    for (int k = 0; k < gray_n; k++)
                        if (gray_from[k] == cl) { mem_w16(c, to + 0x16, gray_to[k]); break; }
                }
                from += len, to += len;
            }
            if (fits) mem_w32(c, me + 0x0C, start);
        }
        if (!model) { mem_w32(c, anim + 0x20 + 4 * f, me); continue; }
        int32_t r = (int32_t)mem_r32(c, m + 0x28), rm = mem_r8(c, model) == 1 ? (int32_t)mem_r32(c, model + 0x10) : 0;
        mem_w32(c, g, 1); /* type 1, id 0 */
        for (uint32_t k = 4; k < 0x10; k += 4) mem_w32(c, g + k, 0);
        mem_w32(c, g + 0x10, (uint32_t)(r > rm ? r : rm) + 64);
        mem_w32(c, g + 0x14, 0x0402); /* (2 children; never culled) */
        mem_w32(c, g + 0x18, me);
        mem_w32(c, g + 0x1C, model);
        mem_w32(c, anim + 0x20 + 4 * f, g);
    }
    if (trail_n && !fits) { /* (no room for them all: the car's own colors on every frame) */
        if (!model) return 0;
        for (uint32_t f = 0; f < frames; f++) mem_w32(c, mesh + 0x2C * f + 0x0C, mem_r32(c, mem_r32(c, stock + 0x20 + 4 * f) + 0x0C));
    }
    for (uint32_t k = 0; k < 0x20; k += 4) mem_w32(c, anim + k, mem_r32(c, stock + k));
    mem_w32(c, anim + 0x1C, 0); /* (no chained node) */
    return anim;
}

void mod_specials_shot(uint32_t car, int human, int idx)
{
    int s = slot_of(car, human);
    const ModStats *st = s >= 0 ? stats_of(s) : NULL;
    if (log_on && idx >= 0) { /* (which specials' shots have a model: a skin's can replace it) */
        uint32_t r = GA(0x801A5B08u) + 980u * (uint32_t)idx, o = mem_r32(&M.cpu, r + 0x34);
        fprintf(stderr, "specials: shot %d type %d, its model %08X (slot %d)\n", idx, r16(r + 2), in_ram(o) ? mem_r32(&M.cpu, o + 0x11C) : 0, s);
    }
    if (!st) { /* a skin (the skin editor's request, 2026-12-23): only its shot's look, its car file's turbo switch's third
                * step in place of the shot's model; the special itself stays its car's */
        /* (its record's slot is the one whose model it shares, another car of its type's when there is one: its own,
         * the mods' slot, is its order, the humans first) */
        uint32_t base = human ? RB_humanCars : AI_REC(0), size = human ? HUMAN_REC_SIZE : AI_REC_SIZE, d = car - base;
        int own = car >= base && d % size == 0 ? (int)(d / size) + (human ? 0 : humans_now()) : s;
        int i = own >= 0 ? mod_of_slot(own) : -1;
        const Mod *m = i >= 0 ? mods_get(i) : NULL;
        uint32_t model = m && m->kind == MOD_SKIN ? turbo_child(own, 2) : 0;
        uint32_t obj = idx >= 0 && idx < SHOTS_MAX ? mem_r32(&M.cpu, GA(0x801A5B08u) + 980u * (uint32_t)idx + 0x34) : 0;
        static int keep = -1; /* (tests: TM2PC_SHOT_MODEL_OFF, the shot's own) */
        if (keep < 0) keep = getenv("TM2PC_SHOT_MODEL_OFF") != NULL;
        int vp_slot_team(int slot); /* vplus/fixes.c: a team game's team, else -1 */
        const int team = own >= 0 ? vp_slot_team(own) : -1;
        static const unsigned char team_rgb[4][3] = {{0xE4, 0x18, 0x24}, {0x32, 0x6E, 0xEB}, {0x32, 0xBE, 0x46}, {0xF5, 0xDC, 0x28}}; /* (fixes.c's team colors) */
        const int team_trail = team >= 0 && team < 4 && (vp_online_rules() || vp_on(VP_TEAM_TRAILS));
        if (!model && team_trail && !keep && own >= 0 && own < SKIN_SHOTS && in_ram(obj) && mem_r32(&M.cpu, obj + 0x11C)) {
            trail_n = 1, trail_colors = &team_rgb[team]; /* (the stock shot, its trail in the team's color) */
            uint32_t kept = skin_shot_with_trail(own, mem_r32(&M.cpu, obj + 0x11C), 0);
            trail_n = 0;
            if (kept) mem_w32(&M.cpu, obj + 0x11C, kept);
            if (log_on && kept) fprintf(stderr, "specials: shot %d's trail in team %d's color (%08X)\n", idx, team, kept);
            return;
        }
        if (model && !keep && in_ram(obj) && mem_r32(&M.cpu, obj + 0x11C)) {
            if (team_trail) trail_n = 1, trail_colors = &team_rgb[team];
            else {
                trail_n = m->stats.has_shot_trail & 1 && team < 0 ? (m->stats.has_shot_trail & 2 ? 2 : 1) : 0;
                trail_colors = m->stats.shot_trail;
            }
            uint32_t kept = own >= 0 && own < SKIN_SHOTS ? skin_shot_with_trail(own, mem_r32(&M.cpu, obj + 0x11C), model) : 0;
            trail_n = 0;
            mem_w32(&M.cpu, obj + 0x11C, kept ? kept : model);
            if (log_on && kept) fprintf(stderr, "specials: skin %s's shot %d keeps its car's trail (%08X)\n", m->id, idx, kept);
            if (log_on) fprintf(stderr, "specials: skin %s's shot %d drawn with its own model %08X (slot %d)\n", m->id, idx, model, own);
        }
        return;
    }
    uint32_t rec = GA(0x801A5B08u) + 980u * (uint32_t)idx, obj = mem_r32(&M.cpu, rec + 0x34), model = shot_model(s);
    int type = r16(rec + 2);
    if (log_on) fprintf(stderr, "specials: slot %d shot %d type %d model %08X\n", s, idx, type, model);
    /* the character's own shot model (its car file's: TM1's Sizzle and molotov), in place of the TM2 shot's */
    static int keep = -1; /* (tests: TM2PC_SHOT_MODEL_OFF, the TM2 shot's own) */
    if (keep < 0) keep = getenv("TM2PC_SHOT_MODEL_OFF") != NULL;
    if (model && !keep && in_ram(obj) && mem_r32(&M.cpu, obj + 0x11C)) {
        mem_w32(&M.cpu, obj + 0x11C, model);
        if (type == 15 && !st->has_trail) /* a thrown bottle (TM1's molotov): no napalm trail over it (black: none) */
            guest_call(GA(0x800D8A7Cu), (uint32_t)idx, 0, 0, 0);
    }
    if (idx >= 0 && idx < SHOTS_MAX) molotov[idx] = (int8_t)(st->port_special == MOD_PS_MOLOTOV && type == 15 ? s + 1 : 0);
    if (idx >= 0 && idx < SHOTS_MAX) fast[idx] = 0, fast_obj[idx] = obj, fast_life[idx] = (int16_t)r16(rec + 4);
    if (st->shot_steps > 1 && idx >= 0 && idx < SHOTS_MAX) fast[idx] = (int8_t)(st->shot_steps - 1), fast_type[idx] = (int16_t)type;
    if (idx >= 0 && idx < SHOTS_MAX) {
        beam[idx].on = model && !keep && in_ram(obj) && has_beam(s);
        if (beam[idx].on) {
            uint32_t at = car + (human ? 0x6FCu : 0x73Cu);
            beam[idx].slot = s, beam[idx].left = BEAM_SHOWN, beam[idx].ended = 0, beam[idx].obj = obj, beam[idx].type = type;
            for (uint32_t a = 0; a < 3; a++) beam[idx].from[a] = (int32_t)mem_r32(&M.cpu, obj + 0xA8 + 4 * a);
            beam[idx].up = beam[idx].from[2] - (int32_t)mem_r32(&M.cpu, at + 8);
            beam[idx].rear = ((r16(obj + 0xA4) - (int32_t)mem_r32(&M.cpu, at + 20) + 1024) & 4095) >= 2048; /* (turned half round) */
            if (log_on) {
                uint32_t p = car + (human ? 0x6FCu : 0x73Cu);
                fprintf(stderr, "specials: beam %d from %d %d %d, its car at %d %d %d\n", idx, beam[idx].from[0], beam[idx].from[1],
                        beam[idx].from[2], (int)mem_r32(&M.cpu, p), (int)mem_r32(&M.cpu, p + 4), (int)mem_r32(&M.cpu, p + 8));
            }
            fast[idx] = 0; /* (its own moves: beam_frame) */
            w16(rec + 6, BEAM_MOVE);
            mem_w32(&M.cpu, rec + 0x38, 0); /* (no target: straight) */
            mem_w32(&M.cpu, obj + 8, 0); /* (not drawn until it is there) */
            mem_w32(&M.cpu, obj + 0x11C, turbo_child(s, 2 + BEAM_N - 1));
        }
    }
    if (st->port_special == MOD_PS_VENOM && type == 14 && idx >= 0 && idx < SHOTS_MAX && in_ram(obj)) {
        vshot[idx].on = 1, vshot[idx].car = (int32_t)car, vshot[idx].human = human, vshot[idx].tail = 40;
        for (uint32_t a = 0; a < 3; a++) vshot[idx].pos[a] = (int32_t)mem_r32(&M.cpu, obj + 0xA8 + 4 * a);
    }
    if (!st->has_trail && st->port_special != MOD_PS_VENOM) return;
    if (!(type >= 10 && type <= 14) && type != 51 && type != 61) return;
    if (st->has_trail) guest_call(GA(0x800D8A7Cu), (uint32_t)idx, st->trail[0], st->trail[1], st->trail[2]);
    else guest_call(GA(0x800D8A7Cu), (uint32_t)idx, 40, 230, 40);
}

/* the game's hit test (feat_HitTest), asked for a venom shot, the freeze missile's model and flight: told as a plain
 * missile's, so it freezes nothing. (Its freeze of one tick showed the ice for a moment, thawed a car somebody had frozen,
 * and counted as a freeze for the shorter ones that follow each other, so a poisoned car could hardly be frozen: the
 * user's 2026-12-18.) */
int mod_specials_venom_test(int owner, uint32_t pos)
{
    for (uint32_t i = 0; i < SHOTS_MAX; i++) {
        uint32_t rec = GA(0x801A5B08u) + 980u * i, obj = mem_r32(&M.cpu, rec + 0x34);
        if (!vshot[i].on || r16(rec + 2) != 14 || r16(rec + 0x42) != owner || !in_ram(obj)) continue;
        int near = 1; /* (its half step: within the 150 it moves) */
        for (uint32_t a = 0; a < 3; a++) near &= abs((int32_t)mem_r32(&M.cpu, pos + 4 * a) - (int32_t)mem_r32(&M.cpu, obj + 0xA8 + 4 * a)) <= 150;
        if (near) return 1;
    }
    return 0;
}

/* a projectile's hit (feat_WeaponHit): a venom car's special on another car */
void mod_specials_hit(int shooter_slot, int victim_id, int victim_slot, int type, int special)
{
    if (log_on && type == 14) fprintf(stderr, "specials: hit type 14 by slot %d on id %d slot %d special %d\n", shooter_slot, victim_id, victim_slot, special);
    if (type != 14 || !special || shooter_slot < 0 || shooter_slot >= SLOTS) return;
    const ModStats *st = stats_of(shooter_slot);
    if (!st || st->port_special != MOD_PS_VENOM) return;
    venom_puffs(); /* (its puff green from its first frame: the hit comes right after it, the shot already freed) */
    if (victim_slot < 0 || victim_slot >= SLOTS || victim_slot == shooter_slot) return;
    int human;
    uint32_t rec = rec_of_slot(victim_slot, &human);
    if (!rec || mem_r8(&M.cpu, rec + O_SHIELD(human)) || mem_r8(&M.cpu, rec + O_DEAD(human))) return;
    sp[victim_slot].slow = st->slow_time;
    sp[victim_slot].slow_pct = (int8_t)st->slow;
    sp[victim_slot].rate = (int8_t)st->poison;
    sp[victim_slot].acc = 0;
    sp[victim_slot].from = (int16_t)shooter_slot;
    sp[victim_slot].id = (int16_t)victim_id;
    if (log_on) fprintf(stderr, "specials: frame %d slot %d venom on slot %d\n", vp_round_frames(), shooter_slot, victim_slot);
}

/* humanCarReadInput (vplus/fixes.c): an overdrive holds the turbo down. The reader sets the turbo from the pad and turns
 * the flame on or off by it; its flag is cleared for the read, so it does not turn the flame off, and set again after */
int mod_specials_input_begin(uint32_t rec)
{
    int s = slot_of(rec, 1);
    if (s < 0 || !sp[s].boost || !can_drive(rec, 1)) return 0;
    int flame = mem_r8(&M.cpu, rec + O_FLAME(1));
    mem_w8(&M.cpu, rec + O_FLAME(1), 0);
    return 1 | flame << 1;
}
void mod_specials_input_end(uint32_t rec, int token)
{
    if (!token) return;
    mem_w8(&M.cpu, rec + O_TURBO_IN(1), 1);
    if (!mem_r8(&M.cpu, rec + O_FLAME(1))) {
        mem_w8(&M.cpu, rec + O_FLAME(1), 1);
        static uint32_t key_fn = 1, step_fn;
        if (key_fn == 1) key_fn = port_sym("portCarKey"), step_fn = port_sym("portCarTurboSetStep");
        if (!(token & 2) && key_fn && step_fn) /* (on already: its object is shown) */
            guest_call(step_fn, guest_call(key_fn, (uint32_t)r16(rec + 4), mem_r32(&M.cpu, rec + 0x90), 0, 0), 1, 0, 0);
    }
}
/* aiInputFinalize: a computer car's turbo wish, before its flame and throttle read it */
void mod_specials_ai_input(uint32_t rec)
{
    int s = slot_of(rec, 0);
    if (s >= 0 && sp[s].boost && can_drive(rec, 0)) mem_w8(&M.cpu, rec + O_TURBO_IN(0), 1);
}

/* carThrottleSteer (vplus/fixes.c vp_ThrottleSteer), around the game's: the overdrive's turbo without fuel, the slow */
int mod_specials_throttle_begin(uint32_t rec, int human)
{
    int s = slot_of(rec, human);
    if (s < 0 || (!sp[s].boost && !sp[s].slow && !sp[s].fade)) return 0;
    int token = 1;
    if (mem_r8(&M.cpu, rec + O_TURBO_IN(human)) && r16(rec + O_FUEL(human)) > 0) token |= 4; /* (a slowed car's own turbo) */
    if (sp[s].boost && can_drive(rec, human)) {
        mem_w8(&M.cpu, rec + O_TURBO_IN(human), 1);
        int fuel = r16(rec + O_FUEL(human));
        token |= 2 | (fuel & 0xFFFF) << 8;
        if (fuel < 51) w16(rec + O_FUEL(human), 51); /* (the turbo needs fuel; a burning car's takes 50 a frame) */
    }
    return token;
}
void mod_specials_throttle_end(uint32_t rec, int human, int token)
{
    if (!token) return;
    int s = slot_of(rec, human);
    if (token & 2) w16(rec + O_FUEL(human), (int16_t)(token >> 8)); /* (the fuel as it was) */
    if (s < 0) return;
    uint32_t fl = rec + O_STATE(human);
    const ModStats *bst = sp[s].boost ? stats_of(s) : NULL;
    if ((token & 2) && bst && bst->boost_ramp > 0 && !mem_r8(&M.cpu, fl + 0xB)) {
        /* its own way (forward, or back with rear fire), whatever is held, the gas or not, backing up: from where it
         * started up to its top speed at one even rate, in its ramp's time from the turbo's top speed, up to twice that
         * from a standstill, more from going the other way (the user's 2026-12-17: from a standstill, or rolling back
         * off a wall, it was slow, then jumped: it waited for the car to go forward, then caught up with its time) */
        int cap = turbo_cap(rec, human), top = cap * bst->boost_speed / 100, d = sp[s].dir ? sp[s].dir : 1;
        int ramp = bst->boost_time * bst->boost_ramp / 100, from = sp[s].from_speed;
        int frames = ramp + ramp * (cap - (from < 0 ? 0 : from > cap ? cap : from)) / (cap > 0 ? cap : 1);
        int inc = (top - from) / (frames > 0 ? frames : 1), v = r16(rec + O_SPEED(human)) * d;
        if (inc < 1) inc = 1;
        if (v < top) w16(rec + O_SPEED(human), (int16_t)((v + inc < top ? v + inc : top) * d));
    } else if ((token & 2) && sp[s].boost && mem_r8(&M.cpu, fl + 4) && !mem_r8(&M.cpu, fl + 7) && !mem_r8(&M.cpu, fl + 0xB)) {
        /* past the turbo: the overdrive's own top speed, reached at the turbo's acceleration (tapered as the game's) */
        const ModStats *st = stats_of(s);
        int top = turbo_cap(rec, human) * (st ? st->boost_speed : 100) / 100, v = r16(rec + O_SPEED(human));
        int launch = (int)mem_r32(&M.cpu, rec + O_LAUNCH(human)) * 4, step = launch - (launch - (int)mem_r32(&M.cpu, rec + O_ACCEL_TOP(human))) * v / top;
        step = step * (st ? st->boost_accel : 100) / 100;
        if (v >= turbo_cap(rec, human) - 1 && v < top) w16(rec + O_SPEED(human), v + (step > 1 ? step : 1) > top ? top : v + (step > 1 ? step : 1));
    }
    if (sp[s].fade && !sp[s].boost) { /* just over: what is past the car's own top speed (its turbo's, while on) goes evenly */
        int cap = (token & 4) ? turbo_cap(rec, human) : (int)mem_r32(&M.cpu, rec + O_CAP(human)), v = r16(rec + O_SPEED(human));
        if (v > cap) w16(rec + O_SPEED(human), cap + (v - cap) * (sp[s].fade - 1) / sp[s].fade);
        else if (v < -cap) w16(rec + O_SPEED(human), -cap + (v + cap) * (sp[s].fade - 1) / sp[s].fade); /* (rear fire's) */
    }
    if (sp[s].slow) {
        int full = (token & 4) ? turbo_cap(rec, human) : (int)mem_r32(&M.cpu, rec + O_CAP(human));
        int cap = full * (100 - sp[s].slow_pct) / 100, v = r16(rec + O_SPEED(human));
        if (v > cap) w16(rec + O_SPEED(human), cap + (v - cap) / 4);
        else if (v < -cap) w16(rec + O_SPEED(human), -cap + (v + cap) / 4);
    }
    for (uint32_t a = 0; a < 2; a++) /* (forward: its rotation's second row) */
        sp[s].go[a] = (int16_t)(r16(rec + O_SPEED(human)) * r16(rec + (human ? 0x732u : 0x772u) + 2 * a) / 4096), sp[s].go_at[a] = (int32_t)mem_r32(&M.cpu, rec + (human ? 0x6FCu : 0x73Cu) + 4 * a);
}

/* tests: TM2PC_TEST_SPECIAL_FIRE=a,b,c (battle frames): player 1 asks for the special then, with one in stock;
 * TM2PC_SPECIALS_LOG=1: each car under an overdrive or venom, each frame */
static int test_at[16], test_n;
void mod_specials_test_input(uint32_t rec) /* (vplus/four.c, after player 1's read) */
{
    if (test_on <= 0 || rec != HUMAN_REC(0)) return;
    int test_frame = vp_round_frames();
    static int ring = -1; /* TM2PC_TEST_SPECIAL_RING=d: computer cars 0..3 held d units around player 1 (one ahead) */
    static int burst = -1; /* TM2PC_TEST_BURST=d: at frame a + 10 a molotov in flight has computer cars 0..3 around it, d units away, and drops */
    if (burst < 0) burst = getenv("TM2PC_TEST_BURST") ? atoi(getenv("TM2PC_TEST_BURST")) : 0;
    for (int i = 0; burst && i < SHOTS_MAX; i++) {
        if (!molotov[i] || test_frame != test_at[0] + 10) continue;
        uint32_t pr = GA(0x801A5B08u) + 980u * (uint32_t)i, o = mem_r32(&M.cpu, pr + 0x34) + 0xA8;
        for (int k = 0; k < 4 && k < cars_ai_count(); k++) {
            static const int dx[4] = {1, 0, -1, 0}, dy[4] = {0, 1, 0, -1};
            uint32_t a = AI_REC(k);
            mem_w32(&M.cpu, a + 0x73C, mem_r32(&M.cpu, o) + (uint32_t)(dx[k] * burst));
            mem_w32(&M.cpu, a + 0x740, mem_r32(&M.cpu, o + 4) + (uint32_t)(dy[k] * burst));
            mem_w32(&M.cpu, a + 0x744, mem_r32(&M.cpu, rec + 0x704));
        }
        mem_w32(&M.cpu, o + 8, mem_r32(&M.cpu, rec + 0x704)), w16(pr + 4, 1);
    }
    if (log_on && burst && test_frame >= test_at[0] + 9 && test_frame < test_at[0] + 40)
        for (int k = 0; k < 4 && k < cars_ai_count(); k++)
            fprintf(stderr, "burst: frame %d car %d at %d %d %d hp %d\n", test_frame, k, (int)mem_r32(&M.cpu, AI_REC(k) + 0x73C),
                    (int)mem_r32(&M.cpu, AI_REC(k) + 0x740), (int)mem_r32(&M.cpu, AI_REC(k) + 0x744), (int)mem_r32(&M.cpu, AI_REC(k) + 0x5A0));
    /* TM2PC_TEST_RAM=d:mph: at each fire frame computer car 0 stands d units ahead of player 1 until they touch, and (mph
     * over 0) player 1 drives at it at that speed with no special: the rams' damage and push (with TM2PC_SPECIALS_LOG) */
    static int ram_d = -1, ram_mph, ram_side, ram_turn; /* (a third number: its heading from the player's, in degrees,
                                                      * that much more each time) */
    if (ram_d < 0) {
        ram_d = 0;
        if (getenv("TM2PC_TEST_RAM")) sscanf(getenv("TM2PC_TEST_RAM"), "%d:%d:%d:%d", &ram_d, &ram_mph, &ram_turn, &ram_side); /* (a fourth: that far to the side, a scrape) */
    }
    static int ram_player = -1; /* (TM2PC_TEST_RAM_PLAYER=1: player 2 is rammed, not computer car 0) */
    if (ram_player < 0) ram_player = getenv("TM2PC_TEST_RAM_PLAYER") != NULL;
    if (ram_d && (ram_player ? humans_now() > 1 : cars_ai_count() > 0)) {
        uint32_t a = ram_player ? HUMAN_REC(1) : AI_REC(0), mo = a + (ram_player ? 0x6FCu : 0x73Cu), hp = a + (ram_player ? 0x1F0u : 0x5A0u);
        for (int i = 0; i < test_n; i++) {
            /* (home: player 1 back where the first one started, standing, a second before each) */
            if (test_frame == test_at[i] - 20) {
                for (uint32_t k = 0; k < 6; k++)
                    if (!i) ram.home[k] = (int32_t)mem_r32(&M.cpu, rec + 0x6FC + 4 * k);
                    else mem_w32(&M.cpu, rec + 0x6FC + 4 * k, (uint32_t)ram.home[k]);
                mem_w32(&M.cpu, rec + 0x71C, (uint32_t)ram.home[5]), w16(rec + O_SPEED(1), 0);
            }
            if (test_frame == test_at[i]) {
                for (uint32_t k = 0; k < 3; k++) /* (forward: its rotation's second column, the other way) */
                    ram.at[k] = (int32_t)mem_r32(&M.cpu, rec + 0x6FC + 4 * k) + (k < 2 ? (r16(rec + 0x72C + 6 + 2 * k) * ram_d + r16(rec + 0x72C + 2 * k) * ram_side) / 4096 : 0);
                ram.left = 60, ram.turns++;
                mem_w32(&M.cpu, hp, 90);
                mem_w32(&M.cpu, rec + 0x1F0, 145);
            }
        }
        double dx = (int32_t)mem_r32(&M.cpu, rec + 0x6FC) - ram.at[0], dy = (int32_t)mem_r32(&M.cpu, rec + 0x700) - ram.at[1], near_ = sqrt(dx * dx + dy * dy);
        if (ram.left > 20) {
            if (near_ < 330) ram.left = 20; /* (from here on free) */
            for (uint32_t k = 0; k < 3; k++) mem_w32(&M.cpu, mo + 4 * k, (uint32_t)ram.at[k]);
            w16(a + O_SPEED(ram_player), 0);
            int yaw = ((int)mem_r32(&M.cpu, rec + 0x710) + ram_turn * (ram.turns - 1) * 4096 / 360) & 4095;
            mem_w32(&M.cpu, mo + 0x14, (uint32_t)yaw), mem_w32(&M.cpu, mo + 0x20, (uint32_t)yaw);
            if (ram_mph) w16(rec + O_SPEED(1), ram_mph * 57 / 100 * 32);
        }
        if (ram.left) {
            ram.left--;
            fprintf(stderr, "ram: frame %d player speed %d mph, car 0 %.0f away, %.0f moved, speed %d mph, mass %d, hp %d (player %d)\n", test_frame,
                    r16(rec + O_SPEED(1)) * 100 / 57 / 32, near_, sqrt(pow((int32_t)mem_r32(&M.cpu, mo) - ram.at[0], 2) + pow((int32_t)mem_r32(&M.cpu, mo + 4) - ram.at[1], 2)),
                    r16(a + O_SPEED(ram_player)) * 100 / 57 / 32, r16(a + O_MASS(ram_player)), (int)mem_r32(&M.cpu, hp), (int)mem_r32(&M.cpu, rec + 0x1F0));
        }
        if (ram_mph) return; /* (no special) */
    }
    if (ring < 0) ring = getenv("TM2PC_TEST_SPECIAL_RING") ? atoi(getenv("TM2PC_TEST_SPECIAL_RING")) : 0;
    int hold = 0;
    for (int i = 0; i < test_n; i++) hold |= test_frame >= test_at[i] - 20 && test_frame <= test_at[i] + 6;
    for (int k = 0; ring && hold && k < 4 && k < cars_ai_count(); k++) {
        static const int dx[4] = {0, 1, 0, -1}, dy[4] = {1, 0, -1, 0};
        uint32_t a = AI_REC(k);
        mem_w32(&M.cpu, a + 0x73C, mem_r32(&M.cpu, rec + 0x6FC) + (uint32_t)(dx[k] * ring));
        mem_w32(&M.cpu, a + 0x740, mem_r32(&M.cpu, rec + 0x700) + (uint32_t)(dy[k] * ring));
        mem_w32(&M.cpu, a + 0x744, mem_r32(&M.cpu, rec + 0x704));
    }
    for (int i = 0; i < test_n; i++)
        if (test_frame == test_at[i]) {
            if (r16(rec + 0x7C8 + 0x0E) < 1) w16(rec + 0x7C8 + 0x0E, 1);
            mem_w8(&M.cpu, rec + 0x7C8 + 0x0D, 0); /* (the special selected, fire pressed) */
            mem_w8(&M.cpu, rec + 0xD0 + 0x1A, 1);
            if (getenv("TM2PC_TEST_SPECIAL_REAR")) mem_w8(&M.cpu, rec + 0x7C8 + 5, 1); /* (a rear shot) */
            fprintf(stderr, "specials: frame %d player 1 fires (VBlank %llu)\n", test_frame, (unsigned long long)M.vblanks);
        }
}

/* Dark Tooth's turbo flames (the user's 2026-12-11: "turbo flames for the secret characters"): its truck is Sweet
 * Tooth's model at about 2.5 times the size, with Sweet Tooth's flame places (+-23, -76, -29), so the two flame sprites
 * sat inside the truck and the depth buffer hid them (the PS1's painter's order drew some over it). Moved to its back
 * bumper and made 2.5 times as big, every frame they are still at the model's place (a rollback or a new load puts the model's back); every
 * machine the same. (Sweet Tooth's and Minion's show as they are; a mod car keeps its base's.) */
static void flame_grow(uint32_t anim, int num, int den) /* an animation node's frames: their point sprites num/den as big */
{
    if (!in_ram(anim) || (mem_r8(&M.cpu, anim) & 0x7F) != 3) return;
    uint32_t arrays[16];
    int na = 0;
    for (int f = 0; f < mem_r8(&M.cpu, anim + 0x0B) && f < 16; f++) {
        uint32_t mesh = mem_r32(&M.cpu, anim + 0x20 + 4u * (uint32_t)f);
        if (!in_ram(mesh) || (mem_r8(&M.cpu, mesh) & 0x7F) != 0) continue;
        uint32_t pr = mem_r32(&M.cpu, mesh + 0x0C), n = mem_r32(&M.cpu, mesh + 0x10), vx = mem_r32(&M.cpu, mesh + 0x04);
        uint8_t done[64] = {0}; /* (each vertex once, each vertex array once: the frames share one) */
        int seen = 0;
        for (int k = 0; k < na; k++) seen |= arrays[k] == vx;
        if (seen) memset(done, 1, sizeof done);
        else if (na < 16) arrays[na++] = vx;
        for (uint32_t i = 0; i < n && i < 64 && in_ram(pr); i++) {
            int kind = (int)(mem_r32(&M.cpu, pr + 0x0C) >> 16) & 7, len = mem_r8(&M.cpu, pr + 2);
            if (kind == 3 || kind == 4) { /* a triangle or a quad: its corners out from the node's middle */
                for (int k = 0; k < kind; k++) {
                    int v = r16(pr + 4 + 2u * (uint32_t)k);
                    if (v < 0 || v >= 64 || done[v] || !in_ram(vx)) continue;
                    done[v] = 1;
                    for (uint32_t c = 0; c < 3; c++) w16(vx + 8u * (uint32_t)v + 2 * c, r16(vx + 8u * (uint32_t)v + 2 * c) * num / den);
                }
            } else if (kind != 1) /* (a point sprite: +6 half width, +8 half height) */
                for (uint32_t h = 6; h <= 8; h += 2) w16(pr + h, r16(pr + h) * num / den);
            if (len <= 0) break;
            pr += 4u * (uint32_t)len;
        }
        mem_w32(&M.cpu, mesh + 0x28, mem_r32(&M.cpu, mesh + 0x28) * (uint32_t)num / (uint32_t)den); /* (its sphere) */
    }
}
static void flames_place(void)
{
    uint32_t cg = car_groups();
    static int back = -1;
    if (back < 0) back = getenv("TM2PC_FLAME_Y") ? -atoi(getenv("TM2PC_FLAME_Y")) : 190; /* (tests: another place) */
    if (!cg) return;
    for (int k = 1; k < 48; k++) {
        if (mem_r32(&M.cpu, cg + 0x300 + 4u * (uint32_t)k) != 0xF0) continue; /* (key_type) */
        uint32_t o = mem_r32(&M.cpu, cg + 0x908 + 4u * (uint32_t)k);       /* (turbo) */
        if (o < 0x80000000u || o >= 0x81000000u || mem_r8(&M.cpu, o) != 9 || mem_r8(&M.cpu, o + 6) != 2) continue;
        uint32_t q = mem_r32(&M.cpu, o + 0x14); /* step 1: an offset node, the two sprites under it */
        if (q < 0x80000000u || q >= 0x81000000u || mem_r16(&M.cpu, q) != 0xB101 || (int32_t)mem_r32(&M.cpu, q + 8) != -76) continue;
        mem_w32(&M.cpu, q + 8, (uint32_t)-back);
        uint32_t grown = 0;
        for (int ch = 0; ch < 2; ch++) {
            uint32_t r = mem_r32(&M.cpu, q + 0x18 + 4u * (uint32_t)ch);
            if (!in_ram(r) || mem_r16(&M.cpu, r) != 0xB104 || (int32_t)mem_r32(&M.cpu, r + 8) != -76) continue;
            mem_w32(&M.cpu, r + 8, (uint32_t)-back);
            /* the sprites at the truck's size too: under each place an offset node, under it the flame's animation
             * (the two places share one: grown once) */
            uint32_t off = mem_r32(&M.cpu, r + 0x14), anim = in_ram(off) ? mem_r32(&M.cpu, off + 0x18) : 0;
            if (in_ram(anim) && anim != grown) flame_grow(anim, 5, 2), grown = anim;
        }
    }
}

/* every game frame of a battle (profile/feat_hooks.c feats_frame): the times run down, the poison bites */
/* the overdrive's look (TM1's Darkside, the user's): red flames out of the truck's two stacks while it runs. The game's
 * flame sprites (fxFlameStreamParticle's: fxExplosionFrames 1..4, scale 9) with their color on, red, at the stacks'
 * places turned by the car's rotation (motion.rot_m), rising. Test: TM2PC_STACKS=across,forward,up,size (a stack's place
 * from the car's middle, and the flame's size) */
static void stack_flames(uint32_t rec, int human, int left)
{
    static int at[4] = {-1};
    if (at[0] == -1) {
        const char *e = getenv("TM2PC_STACKS");
        if (!e || sscanf(e, "%d,%d,%d,%d", &at[0], &at[1], &at[2], &at[3]) != 4) at[0] = 36, at[1] = -18, at[2] = 99, at[3] = 4;
    }
    uint32_t mo = rec + (human ? 0x6DCu : 0x71Cu), pos = mo + 0x20, m = mo + 0x50;
    for (int side = -1; side <= 1; side += 2) {
        int local[3] = {at[1], at[0] * side, at[2]}, world[3]; /* (the car's own frame: x forward, y across, z up) */
        for (int r = 0; r < 3; r++) {
            int sum = 0;
            for (int c = 0; c < 3; c++) sum += r16(m + 2u * (uint32_t)(3 * r + c)) * local[c];
            world[r] = (int)mem_r32(&M.cpu, pos + 4u * (uint32_t)r) + (sum >> 12);
        }
        int frame = (left * 2 + (side > 0)) & 3; /* (each its own of the 4 pictures, by the frames left: the same everywhere) */
        uint32_t o = guest_call7(GA(0x80110918u), pos, (uint32_t)at[3], 1, 2, GA(0x80186DE4u) + 8u + 8u * (uint32_t)frame, 0, 0);
        if (!o) return;
        for (int r = 0; r < 3; r++) mem_w32(&M.cpu, o + 20 + 4u * (uint32_t)r, (uint32_t)world[r]);
        mem_w32(&M.cpu, o + 32, 0), mem_w32(&M.cpu, o + 36, 0), mem_w32(&M.cpu, o + 40, 8);
        mem_w8(&M.cpu, o + 2, 1);
        mem_w8(&M.cpu, o + 3, 230), mem_w8(&M.cpu, o + 4, 20), mem_w8(&M.cpu, o + 5, 10); /* (r, g, b) */
    }
}

/* a venom shot's end: the freeze missile's hit puff (fxSmokePuffBlue: tint 0, 0, 100) at its last place green, as the
 * venom (the user's); the game's other blue puffs (a frozen car's) are elsewhere */
uint32_t fx_sprites_base(void), fx_sprites_n(void); /* vplus/interp.c */
/* its trail always comes out of the car (the user's 2026-12-16 pictures: it began behind him). The game starts a missile's
 * trail 200 behind the shot, which starts in the car's middle, and the car then drives on past the trail's start: each
 * of its points (21: 7 places of 3) not yet ahead of the car's nose, the way the shot went, is put at the nose */
static void venom_tail(int i)
{
    enum { NOSE = 70 };
    if (vshot[i].tail <= 0) return;
    vshot[i].tail--;
    uint32_t rec = GA(0x801A5B08u) + 980u * (uint32_t)i, at = (uint32_t)vshot[i].car + (vshot[i].human ? 0x6FCu : 0x73Cu);
    double to[3], nose[3], len = 0;
    int32_t from[3];
    for (uint32_t a = 0; a < 3; a++) {
        from[a] = (int32_t)mem_r32(&M.cpu, rec + 0x28 + 4 * a);
        to[a] = (double)vshot[i].pos[a] - (int32_t)mem_r32(&M.cpu, at + 4 * a), len += to[a] * to[a];
    }
    len = sqrt(len);
    for (uint32_t a = 0; a < 3; a++) nose[a] = vshot[i].pos[a] - (len > NOSE ? to[a] * (len - NOSE) / len : 0);
    for (uint32_t k = 0; k < 7; k++) {
        uint32_t v = rec + 0x48 + 24 * k;
        double ahead = 0, mid[3];
        for (uint32_t a = 0; a < 3; a++) {
            mid[a] = from[a] + (r16(v + 2 * a) + r16(v + 8 + 2 * a) + r16(v + 16 + 2 * a)) / 3.0;
            ahead += (mid[a] - nose[a]) * to[a];
        }
        if (len > NOSE && ahead >= 0) continue;
        for (uint32_t c = 0; c < 3; c++)
            for (uint32_t a = 0; a < 3; a++) w16(v + 8 * c + 2 * a, r16(v + 8 * c + 2 * a) + (int)lround(nose[a] - mid[a]));
    }
}
static void venom_puffs(void)
{
    for (int i = 0; i < SHOTS_MAX; i++) {
        if (!vshot[i].on) continue;
        uint32_t rec = GA(0x801A5B08u) + 980u * (uint32_t)i, obj = mem_r32(&M.cpu, rec + 0x34);
        if (r16(rec + 2) == 14 && r16(rec + 4) > 0 && in_ram(obj)) { /* (still flying) */
            for (uint32_t a = 0; a < 3; a++) vshot[i].pos[a] = (int32_t)mem_r32(&M.cpu, obj + 0xA8 + 4 * a);
            venom_tail(i);
            continue;
        }
        vshot[i].on = 0;
        uint32_t fx = fx_sprites_base();
        for (uint32_t k = 0; k < fx_sprites_n(); k++) {
            uint32_t o = fx + 48u * k;
            if (r16(o + 10) < 0 || mem_r8(&M.cpu, o + 2) != 1 || mem_r8(&M.cpu, o + 3) != 0 || mem_r8(&M.cpu, o + 4) != 0 ||
                mem_r8(&M.cpu, o + 5) != 100)
                continue;
            int near = 1;
            for (uint32_t a = 0; a < 3; a++) near &= abs((int32_t)mem_r32(&M.cpu, o + 20 + 4 * a) - vshot[i].pos[a]) < 400;
            if (near) mem_w8(&M.cpu, o + 3, 20), mem_w8(&M.cpu, o + 4, 100), mem_w8(&M.cpu, o + 5, 10); /* (r, g, b) */
        }
    }
}

/* the beam's model (tools/tm1 add_beam: 3 strips of BEAM_PIECES pieces, 2 points across each) made len long, back from
 * the shot's place along its flight line */
static void beam_length(uint32_t model, int len)
{
    uint32_t mesh = in_ram(model) && (mem_r8(&M.cpu, model) & 0x7F) == 1 ? mem_r32(&M.cpu, model + 0x18) : 0;
    uint32_t v = in_ram(mesh) && (mem_r8(&M.cpu, mesh) & 0x7F) == 0 ? mem_r32(&M.cpu, mesh + 4) : 0;
    if (!in_ram(v)) return;
    mem_w32(&M.cpu, model + 0x10, (uint32_t)(len + 100)); /* (their bounding spheres) */
    mem_w32(&M.cpu, mesh + 0x1C, (uint32_t)(-len / 2)), mem_w32(&M.cpu, mesh + 0x24, (uint32_t)(len / 2 + 100));
    for (uint32_t k = 0; k < 3 * (BEAM_PIECES + 1) * 2; k++)
        w16(v + 8 * k + 2, -len + len * (int)(k / 2 % (BEAM_PIECES + 1)) / BEAM_PIECES);
}

/* a laser's frame: its whole flight in the first one, then its beam drawn on its car */
static void beam_frame(int i)
{
    uint32_t rec = GA(0x801A5B08u) + 980u * (uint32_t)i, obj = mem_r32(&M.cpu, rec + 0x34);
    int s = beam[i].slot, human = 0;
    uint32_t car = rec_of_slot(s, &human);
    if (!in_ram(obj)) { beam[i].on = 0; return; }
    if (obj != beam[i].obj || (beam[i].ended && r16(rec + 4) > 0) || r16(rec + 2) != beam[i].type) { /* (another shot's now) */
        beam[i].on = 0;
        return;
    }
    if (!beam[i].ended) {
        int life = r16(rec + 4), moves = 0;
        for (; moves < BEAM_FAR / BEAM_MOVE && r16(rec + 4) > 0 && r16(rec + 2) == beam[i].type; moves++) {
            w16(rec + 4, life > 1 ? life : 2), w16(rec + 6, BEAM_MOVE);
            guest_call(GA(0x800DB110u), rec, 0, 0, 0); /* weaponProjectileUpdate */
        }
        if (r16(rec + 4) > 0) w16(rec + 4, 0); /* (nothing in its way) */
        beam[i].ended = 1;
        for (uint32_t a = 0; a < 3; a++) beam[i].to[a] = (int32_t)mem_r32(&M.cpu, obj + 0xA8 + 4 * a);
        if (log_on) fprintf(stderr, "specials: VBlank %d frame %d beam %d to %d %d %d in %d moves\n", (int)M.vblanks, vp_round_frames(), i, beam[i].to[0], beam[i].to[1], beam[i].to[2], moves);
    }
    if (beam[i].left-- <= 0 || !car || mem_r8(&M.cpu, car + O_DEAD(human))) {
        mem_w32(&M.cpu, obj + 8, 0);
        beam[i].on = 0;
        return;
    }
    /* from the car's bumper, along it, to as far as the shot went (the car has driven on since) */
    uint32_t at = car + (human ? 0x6FCu : 0x73Cu), turn = at + 0x30; /* (its matrix: the second row is forward) */
    double ahead[3], len = -BEAM_MUZZLE;
    for (uint32_t a = 0; a < 3; a++) {
        ahead[a] = r16(turn + 6 + 2 * a) / 4096.0 * (beam[i].rear ? -1 : 1);
        len += ((double)beam[i].to[a] - (int32_t)mem_r32(&M.cpu, at + 4 * a)) * ahead[a];
    }
    if (len < 40) len = 40;
    for (uint32_t a = 0; a < 3; a++) {
        mem_w32(&M.cpu, obj + 0xA8 + 4 * a, (uint32_t)(int32_t)lround((int32_t)mem_r32(&M.cpu, at + 4 * a) + (a == 2 ? beam[i].up - 25 : 0) + ahead[a] * (BEAM_MUZZLE + len)));
        w16(obj + 0x80 + 2 * a, beam[i].rear ? -r16(turn + 2 * a) : r16(turn + 2 * a));
        w16(obj + 0x86 + 2 * a, (int)lround(ahead[a] * 4096));
        w16(obj + 0x8C + 2 * a, r16(turn + 12 + 2 * a));
    }
    beam_length(mem_r32(&M.cpu, obj + 0x11C), (int)lround(len));
    mem_w32(&M.cpu, obj + 8, 1);
    if (log_on) fprintf(stderr, "specials: VBlank %d frame %d beam %d shown, %.0f long\n", (int)M.vblanks, vp_round_frames(), i, len);
}

/* flame_left_damaged: a damaged look whose left stack is broken off (TM1's Darkside): that side's flames (the turbo
 * switch's steps 1 and 2, two places each) down with it, as high as the right one's again once repaired */
static void flame_left_drop(int s, int drop)
{
    uint32_t key = slot_key(s) >> 4, stage = key && key < 48 ? mem_r32(&M.cpu, car_groups() + 0x548 + 4u * key) : 0; /* (damage_stage) */
    if (!in_ram(stage)) return;
    int hurt = mem_r8(&M.cpu, stage + 7) > 0;
    for (int k = 1; k <= 2; k++) {
        uint32_t g = turbo_child(s, k);
        if (!g || (mem_r8(&M.cpu, g) & 0x7F) != 1) continue;
        uint32_t a = mem_r32(&M.cpu, g + 0x18), b = mem_r32(&M.cpu, g + 0x1C);
        if (!in_ram(a) || !in_ram(b) || (mem_r8(&M.cpu, a) & 0x7F) != 4 || (mem_r8(&M.cpu, b) & 0x7F) != 4) continue;
        if ((int32_t)mem_r32(&M.cpu, a + 4) > 0) { uint32_t t = a; a = b, b = t; } /* (a: the left) */
        int32_t z = (int32_t)mem_r32(&M.cpu, b + 12) - (hurt ? drop : 0);
        if ((int32_t)mem_r32(&M.cpu, a + 12) != z) mem_w32(&M.cpu, a + 12, (uint32_t)z);
    }
}

void mod_specials_frame(void)
{
    flames_place();
    for (int s = 0; s < SLOTS; s++) {
        const ModStats *st = stats_of(s);
        if (st && st->flame_left_damaged) flame_left_drop(s, st->flame_left_damaged);
    }
    if (test_on < 0) {
        const char *t = getenv("TM2PC_TEST_SPECIAL_FIRE");
        test_on = t != NULL, log_on = getenv("TM2PC_SPECIALS_LOG") != NULL;
        for (char *e; t && *t && test_n < 16; t = *e ? e + 1 : e) test_at[test_n++] = (int)strtol(t, &e, 10);
    }
    if (vp_round_serial() != round_seen) mod_specials_reset();
    static int poison_at = -2; /* (tests: TM2PC_TEST_POISON=N: player 1's car poisoned from the round's frame N, to see its green) */
    if (poison_at == -2) poison_at = getenv("TM2PC_TEST_POISON") ? atoi(getenv("TM2PC_TEST_POISON")) : -1;
    if (poison_at >= 0 && vp_round_frames() == poison_at && slot_of(HUMAN_REC(0), 1) >= 0) sp[slot_of(HUMAN_REC(0), 1)].slow = 2000;
    /* special_steps (Crimson Fury's laser, the user's: about 3 times a missile's speed): the game's own move, its hit
     * tests with it, run again for the shot (the game caps every shot at 150 a frame) */
    for (int i = 0; i < SHOTS_MAX; i++) {
        if (!fast[i]) continue;
        uint32_t rec = GA(0x801A5B08u) + 980u * (uint32_t)i;
        int life = r16(rec + 4);
        if (mem_r32(&M.cpu, rec + 0x34) != fast_obj[i] || life > fast_life[i]) { fast[i] = 0; continue; }
        fast_life[i] = (int16_t)life;
        for (int k = 0; k < fast[i] && r16(rec + 2) == fast_type[i] && r16(rec + 4) > 0; k++) {
            guest_call(GA(0x800DB110u), rec, 0, 0, 0); /* weaponProjectileUpdate */
        }
        if (r16(rec + 2) != fast_type[i] || r16(rec + 4) <= 0) fast[i] = 0;
    }
    for (int i = 0; i < SHOTS_MAX; i++)
        if (beam[i].on) beam_frame(i);
    venom_puffs();
    molotovs_frame();
    int test_frame = vp_round_frames();
    if (log_on)
        for (uint32_t i = 0; i < 16; i++) { /* (the shots: type, life, model, drawn) */
            uint32_t rec = GA(0x801A5B08u) + 980u * i, obj = mem_r32(&M.cpu, rec + 0x34);
            int type = r16(rec + 2);
            if ((type == 14 || type == 15) && r16(rec + 4) > 0 && in_ram(obj))
                fprintf(stderr, "specials: frame %d shot %u type %d life %d model %08X visible %d pos %d %d %d\n", test_frame, i, type,
                        r16(rec + 4), mem_r32(&M.cpu, obj + 0x11C), (int)mem_r32(&M.cpu, obj + 8), (int)mem_r32(&M.cpu, obj + 0xA8),
                        (int)mem_r32(&M.cpu, obj + 0xAC), (int)mem_r32(&M.cpu, obj + 0xB0));
        }
    if (log_on)
        for (int s = 0; s < SLOTS; s++) {
            if (!sp[s].boost && !sp[s].slow && !sp[s].fade) continue;
            int human = 0;
            uint32_t rec = rec_of_slot(s, &human);
            if (rec)
                fprintf(stderr, "specials: frame %d slot %d boost %d slow %d speed %d at %d %d cap %d mass %d hp %d fuel %d turbo %d flags %02X%02X%02X\n", test_frame,
                        s, sp[s].boost, sp[s].slow, r16(rec + O_SPEED(human)), (int)mem_r32(&M.cpu, rec + (human ? 0x6FCu : 0x73Cu)),
                        (int)mem_r32(&M.cpu, rec + (human ? 0x700u : 0x740u)), (int)mem_r32(&M.cpu, rec + O_CAP(human)),
                        r16(rec + O_MASS(human)), (int)mem_r32(&M.cpu, rec + (human ? 0x1F0u : 0x5A0u)), r16(rec + O_FUEL(human)),
                        mem_r8(&M.cpu, rec + O_TURBO_IN(human)), mem_r8(&M.cpu, rec + O_STATE(human) + 4),
                        mem_r8(&M.cpu, rec + O_STATE(human) + 0xB), mem_r8(&M.cpu, rec + O_STATE(human) + 0xC));
        }
    for (int s = 0; s < SLOTS; s++) {
        if (pal[s].green && !sp[s].slow) tint_off(s); /* (its poison over: also when a rollback took it back) */
        if (!sp[s].boost && !sp[s].mass && !sp[s].slow && !sp[s].fade && !sp[s].again_left) continue;
        int human = 0;
        uint32_t rec = rec_of_slot(s, &human);
        if (!rec || mem_r8(&M.cpu, rec + O_DEAD(human))) { /* (gone or wrecked: over) */
            boost_end(s, rec, human);
            ice_off(s), tint_off(s);
            memset(&sp[s], 0, sizeof sp[s]);
            continue;
        }
        if (sp[s].boost) { /* red flames only (the user's design): its own red turbo flame, else red flame sprites */
            if (red_flames(s)) turbo_step(s, 2);
            else stack_flames(rec, human, sp[s].boost), turbo_step(s, 0);
        }
        if (sp[s].fade && !sp[s].boost) sp[s].fade--;
        if (sp[s].again_left) sp[s].again_left--;
        if (sp[s].boost && sp[s].rammed) { /* it rammed a car: knocked away, and the overdrive used up */
            const ModStats *st = stats_of(s);
            overdrive_push(s, sp[s].rammed - 1);
            sp[s].again = sp[s].rammed, sp[s].again_left = 25;
            sp[s].rammed = 0;
            if (st && st->boost_one_ram) sp[s].boost = 1;
        }
        if (sp[s].boost > 1 && !human && sp[s].boost_on && car_ahead(rec, 0, s, 4000) < 0.5) sp[s].boost = 1; /* (a computer car past its target: over) */
        if (sp[s].boost && !--sp[s].boost) boost_end(s, rec, human);
        if (sp[s].slow) {
            /* the poison and a freeze each on their own time (the user's 2026-12-17: a freeze on a poisoned car ended
             * both, and a poisoned car frozen thawed at once: they shared the ice): frozen, the freeze's own ice; the
             * green back after it, while poisoned */
            tint_on(s); /* (its green: frozen too, the freeze's own ice over it; no green smoke off it: the green and
                         * the damage flashes show it, the user's 2026-12-18) */
            if (mem_r16(&M.cpu, rec + (human ? 0x168u : 0x518u))) continue; /* (in a freeze missile's ice: the poison waits, and
                                                                             * goes on after it. Each of its hits took 6 ticks off the
                                                                             * freeze, the game's rule for any damage) */
            sp[s].acc = (int8_t)(sp[s].acc + sp[s].rate);
            for (; sp[s].acc >= 20; sp[s].acc = (int8_t)(sp[s].acc - 20)) {
                if (mem_r8(&M.cpu, rec + O_SHIELD(human))) continue; /* (a shield blocks it) */
                poisoning = 1;
                guest_call5(GA(0x800E5628u), (uint32_t)sp[s].id, 1, 0, 2, (uint32_t)(int32_t)sp[s].from); /* carApplyDamage */
                poisoning = 0;
            }
            if (!--sp[s].slow) sp[s].rate = 0, sp[s].acc = 0, ice_off(s), tint_off(s);
        }
    }
}
