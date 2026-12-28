/* A mod arena's people (arena.ini's person, walk, and spot lines; docs/MODDING.md): TM1's pedestrians, standing armed
 * guards, and guards with jetpacks, by TM1's rules (read in the tm1_Re-Arc decompilation's TARGETS.c, MIT; the code here
 * is the port's own).
 *
 * - walkers and jetpack guards are the game's own pedestrians (targetActors, at most 6; switches of kind 514), so every
 *   weapon finds and hits them as it does TM2's; here they are placed and moved (targetActorPlace and
 *   targetActorsUpdate go by the level number, and a mod arena's has no case there). A switch's steps: 0 nothing, then the
 *   walking pictures, the aiming ones, and the dying ones.
 * - the standing guards are breakables (targetPool, kind 501) whose switch has GUARD_STEPS steps: idle, two aiming, firing,
 *   two dying, gone (an eighth step, the same as the seventh: this one fires missiles, not bullets).
 *
 * Their shots are the game's own bullets and missiles, fired by no car (OWNER): they take a player's health, never a
 * computer car's (the game's own rule, carApplyDamage), and no one's kill. With the arena hazards off no one fires.
 * Everything that decides is in the game's memory or kept with it (killcam_keep), its random numbers vp_rand's: online
 * and replays play the same. Frames are game frames (20 a second). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mods/mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);
uint32_t vp_rand(void);
int vp_round_frames(void), vp_round_serial(void);
unsigned vp_arena_options(void);

enum { OWNER = 900, GUN_LOOP = 96 /* (the gun sound's number: past every car's) */, GUN_FRAMES = 5, GUARDS = TARGETS_MAX, GUARD_KIND = 501, GUARD_STEPS = 7, ACTORS = 6 };
enum { GUARD_REACH = 1200, GUARD_BACK = 900, WALK_FRAMES = 4, WALK_STEP = 6, SEES = 480, LOSES = 960, RUN_OVER = 80 };
enum { WALKING, THROWN, GONE }; /* the game's byte +2: what hits one looks for a state other than GONE, and throws a WALKING one */
enum { END = 1, AIMING = 2 };   /* (a walker's byte +1) */
enum { JET_AWAY, JET_DOWN, JET_LANDED, JET_FIRING, JET_UP };

#define ACTOR(i) (GA(0x80190E54u) + 60u * (uint32_t)(i))  /* targetActors */
#define POOL(i) (targets_pool() + 20u * (uint32_t)(i))   /* targetPool: type, instance, health (s16), place (the build's) */
#define SCRATCH 0x80DF6C40u                               /* (the port's) */

static struct { uint8_t state; int16_t wait; } guard[GUARDS]; /* (by its place in targetPool) */
static struct { int8_t spot, shots; int16_t wait; } jet[ACTORS];
static int gun_left; /* frames the gun sound goes on */
static int round_seen; /* (vp_round_serial) */
static int log_on = -1;

void arena_people_keep_register(void) { killcam_keep(guard, sizeof guard), killcam_keep(jet, sizeof jet), killcam_keep(&round_seen, sizeof round_seen), killcam_keep(&gun_left, sizeof gun_left); }

static int32_t r32(uint32_t a) { return (int32_t)mem_r32(&M.cpu, a); }
static int r16s(uint32_t a) { return (int16_t)mem_r16(&M.cpu, a); }
static void w32(uint32_t a, int32_t v) { mem_w32(&M.cpu, a, (uint32_t)v); }
static void w16(uint32_t a, int v) { mem_w16(&M.cpu, a, (uint16_t)v); }
static void set_step(int kind, int instance, int step) /* objRegistrySetStep */
{
    guest_call(GA(0x80124384u), (uint32_t)kind, (uint32_t)instance, (uint32_t)step, 0);
}
static void vec(uint32_t at, int32_t x, int32_t y, int32_t z) { w32(at, x), w32(at + 4, y), w32(at + 8, z); }
static void sound_place(const int32_t at[3], uint32_t *far_, uint32_t *pan)
{
    vec(SCRATCH, at[0], at[1], at[2]);
    if (r32(GA(0x801809E4u)) == 0) guest_call(GA(0x800D3550u), SCRATCH, 0, 0, 0); /* soundLocateForView0 */
    else guest_call(GA(0x800D3570u), SCRATCH, (uint32_t)-1, 0, 0);               /* soundLocateForView */
    *far_ = guest_call(GA(0x800D3590u), 0, 0, 0, 0), *pan = guest_call(GA(0x800D35A0u), 0, 0, 0, 0);
}
static void sound_at(int code, const int32_t at[3], int volume, int variant)
{
    uint32_t far_, pan;
    sound_place(at, &far_, &pan);
    if (variant) guest_call5(GA(0x800D3398u), (uint32_t)code, far_, pan, (uint32_t)volume, (uint32_t)variant); /* soundPlayVariant */
    else guest_call(GA(0x800D3334u), (uint32_t)code, far_ * 2, pan, (uint32_t)volume);                       /* soundPlay */
}
static void gun_stop(void) { gun_left = 0, guest_call(GA(0x800D3304u), 9, GUN_LOOP, 0, 0); } /* soundStopSharedLoop */
static void gun_sound(const int32_t at[3]) /* the computer cars' gun, a moment of it: a shot's */
{
    uint32_t far_, pan;
    if (gun_left) gun_stop();
    sound_place(at, &far_, &pan);
    guest_call5(GA(0x800D32BCu), 9, far_, pan, 99, GUN_LOOP); /* soundStartSharedLoop */
    gun_left = GUN_FRAMES;
}
static void scream(const int32_t at[3]) { sound_at(25, at, 50, 0); } /* (TM2's pedestrians') */

/* cars: the players first, then the computer cars */
static int cars(void)
{
    int n = r32(GA(0x80181014u)); /* humanCarTotal */
    return (n < 0 ? 0 : n > CARS_HUMANS_MAX ? CARS_HUMANS_MAX : n) + cars_ai_count();
}
static int car_at(int k, int32_t at[3], int *speed) /* 1: a player's, 2: a computer car's, 0: out */
{
    int n = cars() - cars_ai_count(), human = k < n;
    uint32_t rec = human ? HUMAN_REC(k) : AI_REC(k - n), p = rec + (human ? 0x6FCu : 0x73Cu);
    if (mem_r8(&M.cpu, rec + (human ? 0x9Cu : 0x6Cu))) return 0;
    for (uint32_t a = 0; a < 3; a++) at[a] = r32(p + 4 * a);
    if (speed) *speed = r16s(rec + (human ? 0x6E6u : 0x726u));
    return human ? 1 : 2;
}
static int box_away(const int32_t a[3], const int32_t b[3])
{
    int most = 0;
    for (int k = 0; k < 3; k++) if (abs(a[k] - b[k]) > most) most = abs(a[k] - b[k]);
    return most;
}
static double flat_away(const int32_t a[3], const int32_t b[3]) { return hypot((double)a[0] - b[0], (double)a[1] - b[1]); }
static int nearest_player(const int32_t from[3], int32_t at[3]) /* its distance along the ground, -1: none in */
{
    double best = -1;
    for (int k = 0; k < cars(); k++) {
        int32_t p[3];
        if (car_at(k, p, NULL) != 1) continue;
        double d = flat_away(p, from);
        if (best < 0 || d < best) best = d, memcpy(at, p, sizeof p);
    }
    return best < 0 ? -1 : (int)best;
}
static int car_on(const int32_t at[3], int *speed) /* the car (k + 1) over this place, 0 none */
{
    for (int k = 0; k < cars(); k++) {
        int32_t p[3];
        if (car_at(k, p, speed) && box_away(p, at) < RUN_OVER) return k + 1;
    }
    return 0;
}

/* shots */
static int spread(int by) { return (int)(vp_rand() % (uint32_t)by) - by / 2; }
static int may_fire(void) { return !(vp_arena_options() & 1); }
static void fire_bullet(const int32_t at[3], const int32_t aim[3], int by)
{
    int32_t d[3] = {aim[0] - at[0] + spread(by), aim[1] - at[1] + spread(by), aim[2] - at[2]};
    double len = hypot(d[0], d[1]);
    if (len < 1) return;
    /* (from past its own place: a shot in flight hits any person it passes) */
    int32_t from[3] = {at[0] + (int32_t)(d[0] * 72 / len), at[1] + (int32_t)(d[1] * 72 / len), at[2]};
    vec(SCRATCH + 0x10, d[0], d[1], d[2]), vec(SCRATCH + 0x20, from[0], from[1], from[2]);
    guest_call5(GA(0x800D7A4Cu), OWNER, 0, SCRATCH + 0x10, SCRATCH + 0x20, 1); /* bulletSpawn */
    guest_call(GA(0x801127E0u), SCRATCH + 0x20, 0, 0, 0);                      /* fxExplosionQuiet8: the muzzle */
    gun_sound(from);
}
static void fire_missile(const int32_t at[3], const int32_t aim[3])
{
    double yaw = atan2((double)aim[0] - at[0] + spread(200), (double)aim[1] - at[1]);
    int turn = (int)lrint(yaw * 2048 / 3.14159265358979) + spread(200);
    yaw = turn * 3.14159265358979 / 2048;
    int32_t from[3] = {at[0] + (int32_t)(sin(yaw) * 90), at[1] + (int32_t)(cos(yaw) * 90), at[2]};
    vec(SCRATCH + 0x10, 0, 0, turn & 0xFFF), vec(SCRATCH + 0x20, from[0], from[1], from[2]);
    int shot = (int16_t)guest_call5(GA(0x800D9840u), OWNER, 0, SCRATCH + 0x10, SCRATCH + 0x20, 2); /* weaponFireMissile */
    if (shot < 0) return;
    guest_call(GA(0x800D8A7Cu), (uint32_t)shot, 10, 50, 10); /* missileSetTrailColor: TM1's dark green */
    sound_at(10, from, 99, shot + 1);
    vec(SCRATCH + 0x20, from[0], from[1], from[2]);
    guest_call(GA(0x801127E0u), SCRATCH + 0x20, 0, 0, 0);
}

/* ---- the standing guards ---- */
static uint32_t guard_node(int i) /* targetPool i's switch, 0: not a guard */
{
    uint32_t r = POOL(i);
    int n = r16s(r + 2);
    if (r16s(r) != GUARD_KIND || n < 0 || n >= targets_max()) return 0;
    uint32_t sw = mem_r32(&M.cpu, targets_objects() + 4u * (uint32_t)n); /* objRegTargetObjects */
    if (sw < 0x80000000u || sw >= 0x81000000u || (sw & 3) || mem_r8(&M.cpu, sw) != 9) return 0;
    return mem_r8(&M.cpu, sw + 6) >= GUARD_STEPS ? sw : 0;
}
static void guard_down(int i)
{
    int32_t at[3] = {r32(POOL(i) + 8), r32(POOL(i) + 12), r32(POOL(i) + 16)};
    scream(at);
    guard[i].state = 4;
    w16(POOL(i) + 4, 0); /* (its health: nothing finds it while it is down) */
    set_step(GUARD_KIND, r16s(POOL(i) + 2), 4);
}
void F_80125118_orig(CPU *c);
void ap_TargetDamage(CPU *c) /* targetDamage(type, instance, amount) */
{
    if (mod_arena_on() && (int)c->r[4] == GUARD_KIND)
        for (int i = 0; i < targets_max(); i++)
            if (r16s(POOL(i) + 2) == (int)c->r[5] && guard_node(i)) {
                if (guard[i].state < 4 && r16s(POOL(i) + 4) > 0) guard_down(i);
                c->r[2] = 1;
                return;
            }
    F_80125118_orig(c);
}
static void guards_frame(void)
{
    int turn = vp_round_frames() % 6;
    for (int i = 0; i < targets_max(); i++) {
        uint32_t sw = guard_node(i);
        if (!sw) continue;
        int32_t at[3] = {r32(POOL(i) + 8), r32(POOL(i) + 12), r32(POOL(i) + 16)}, car[3];
        if (guard[i].state < 4 && car_on(at, NULL)) guard_down(i);
        if (i % 6 != turn) continue; /* (TM1's: each one every sixth frame) */
        int away, sees;
        switch (guard[i].state) {
        case 4: guard[i].state = 5; break;
        case 5: guard[i].state = 6, guard[i].wait = GUARD_BACK; break;
        case 6:
            if (--guard[i].wait <= 0 && !car_on(at, NULL)) guard[i].state = 0, w16(POOL(i) + 4, 1);
            break;
        case 2:
            if (--guard[i].wait > 0) break;
            if (nearest_player(at, car) < 0) { guard[i].state = 0; break; }
            guard[i].state = 3, guard[i].wait = 4;
            if (mem_r8(&M.cpu, sw + 6) > GUARD_STEPS) { /* (kneeling, its launcher on its shoulder) */
                int32_t hand[3] = {at[0], at[1], at[2] + 52};
                fire_missile(hand, car);
                guard[i].wait = (int16_t)((vp_rand() & 7) + 7);
            } else {
                int32_t hand[3] = {at[0], at[1], at[2] + 40};
                fire_bullet(hand, car, 128);
            }
            break;
        default:
            away = nearest_player(at, car), sees = away >= 0 && away < GUARD_REACH && may_fire();
            if (guard[i].state == 0) guard[i].state = sees;
            else if (guard[i].state == 1) guard[i].state = sees ? 2 : 0, guard[i].wait = 2;
            else if (--guard[i].wait < 3) guard[i].state = sees ? 2 : 1;
        }
        int step = guard[i].state;
        if (mem_r8(&M.cpu, sw + 7) != step) set_step(GUARD_KIND, r16s(POOL(i) + 2), step);
    }
}

/* ---- the walkers (a targetActors record: +0 its way, +1 END: it goes to the way's second end, AIMING, +2 state, +3 its picture, +6 its person's
 * number, +8 frames in its state, +10 the speed of the car that hit it, +12 frames its picture has been shown) ---- */
static const ArenaPerson *person_of(uint32_t rec)
{
    return r16s(rec + 4) == 514 ? mod_arena_person(r16s(rec + 6)) : NULL;
}
static void face(uint32_t obj, int turn)
{
    w16(obj + 160, 0), w16(obj + 162, 0), w16(obj + 164, turn & 0xFFF);
    guest_call(GA(0x801409D4u), obj + 160, obj + 128, 0, 0); /* RotMatrixYXZ */
}
static void show(uint32_t rec, int picture)
{
    mem_w8(&M.cpu, rec + 3, (uint8_t)picture);
    set_step(514, r16s(rec + 6), picture + 1);
}
static int32_t ground_under(const int32_t at[3], int32_t way_z) /* (a curb's top; not a bridge over the way) */
{
    vec(SCRATCH, at[0], at[1], way_z + 24);
    int32_t z = (int32_t)guest_call(GA(0x800EF340u), SCRATCH, 0, 0, 0); /* worldGroundHeightAt */
    return abs(z - way_z) <= 40 ? z : way_z;
}
static void walker_place(uint32_t rec, const ArenaPerson *p)
{
    int w = p->first + (int)(vp_rand() % (uint32_t)p->count), end = (int)(vp_rand() & 1);
    const int *way = mod_arena_walk(w);
    uint32_t obj = mem_r32(&M.cpu, rec + 56);
    const int *a = way + (end ? 0 : 2), *b = way + (end ? 2 : 0);
    int32_t at[3] = {a[0], a[1], way[4]};
    at[2] = ground_under(at, way[4]);
    vec(obj + 168, at[0], at[1], at[2]);
    face(obj, (int)lrint(atan2(b[0] - a[0], b[1] - a[1]) * 2048 / 3.14159265358979));
    mem_w8(&M.cpu, rec, (uint8_t)w), mem_w8(&M.cpu, rec + 1, (uint8_t)end), mem_w8(&M.cpu, rec + 2, WALKING);
    w16(rec + 8, 0), w16(rec + 10, 0), w32(rec + 12, 0);
    w32(obj + 8, 1);
}
static void walker_frame(uint32_t rec, const ArenaPerson *p)
{
    uint32_t obj = mem_r32(&M.cpu, rec + 56);
    const int *way = mod_arena_walk(mem_r8(&M.cpu, rec));
    int32_t at[3] = {r32(obj + 168), r32(obj + 172), r32(obj + 176)}, car[3];
    int state = mem_r8(&M.cpu, rec + 2), picture = mem_r8(&M.cpu, rec + 3), shown = r32(rec + 12) + 1;
    int last = p->walk + p->aim + p->die - 1, speed = 0, k;
    if (p->safe) state = WALKING; /* (TM1's dog, which nothing hurts: GONE to the game) */
    else if (state == WALKING && (k = car_on(at, &speed)) != 0) {
        scream(at);
        vec(SCRATCH, at[0], at[1], at[2] + 40);
        guest_call(GA(0x80119530u), SCRATCH, 0, 0, 0); /* fxTargetHitAt */
        void feat_person_run_over(int car); /* profile/feat_hooks.c */
        if (car_at(k - 1, car, NULL) == 1) feat_person_run_over(k - 1);
        state = THROWN, w16(rec + 8, 0);
    }
    if (state == THROWN) {
        int t = r16s(rec + 8);
        if (t == 0) { /* (thrown the way the nearest player's car faces, as TM1's) */
            picture = p->walk + p->aim, shown = 0;
            int32_t near_[3], best = -1;
            for (k = 0; k < cars(); k++)
                if (car_at(k, near_, NULL) && (best < 0 || box_away(near_, at) < best)) {
                    int n = cars() - cars_ai_count(), human = k < n;
                    best = box_away(near_, at);
                    w16(rec + 10, r16s((human ? HUMAN_REC(k) + 0x708u : AI_REC(k - n) + 0x748u) + 4));
                }
            face(obj, r16s(rec + 10));
            show(rec, p->die ? picture : last);
        }
        double yaw = r16s(rec + 10) * 3.14159265358979 / 2048;
        vec(obj + 168, at[0] + (int32_t)lrint(sin(yaw) * 24), at[1] + (int32_t)lrint(cos(yaw) * 24), at[2] + 8);
        w16(rec + 8, t + 1);
        if (shown > 2 * WALK_FRAMES && t > 0) {
            if (picture >= last) state = GONE, w16(rec + 8, 0), w32(obj + 8, 0);
            else show(rec, picture + 1);
            shown = 0;
        }
    } else if (state == GONE) {
        w16(rec + 8, r16s(rec + 8) + 1);
        if (r16s(rec + 8) > 240) { walker_place(rec, p), show(rec, 0); return; }
    } else if (shown >= WALK_FRAMES) {
        int near_ = 1 << 30;
        shown = 0;
        for (k = 0; k < cars(); k++) /* (only players: a computer car passing by scares no one, as in TM1) */
            if (car_at(k, car, NULL) == 1 && box_away(car, at) < near_) near_ = box_away(car, at);
        int way_to = mem_r8(&M.cpu, rec + 1);
        if (!(way_to & AIMING) && near_ < SEES && !p->safe) {
            mem_w8(&M.cpu, rec + 1, (uint8_t)(way_to | AIMING));
            if (p->aim) show(rec, p->walk);
        } else if (way_to & AIMING && near_ >= LOSES) {
            mem_w8(&M.cpu, rec + 1, (uint8_t)(way_to & END)), show(rec, 0);
        } else if (way_to & AIMING) {
            if (picture < p->walk + p->aim - 1) show(rec, picture + 1);
            if (p->gun && !(vp_rand() & 15) && may_fire() && nearest_player(at, car) >= 0) {
                int32_t hand[3] = {at[0], at[1], at[2] + 30};
                fire_bullet(hand, car, 2);
            }
        } else {
            int end = way_to & END;
            const int *to = way + (end ? 2 : 0);
            show(rec, picture + 1 >= p->walk ? 0 : picture + 1);
            for (int a = 0; a < 2; a++) {
                int d = to[a] - at[a];
                at[a] += d > WALK_STEP ? WALK_STEP : d < -WALK_STEP ? -WALK_STEP : d;
            }
            at[2] = ground_under(at, way[4]);
            vec(obj + 168, at[0], at[1], at[2]);
            if (at[0] == to[0] && at[1] == to[1]) mem_w8(&M.cpu, rec + 1, (uint8_t)!end), face(obj, r16s(obj + 164) + 2048);
        }
    }
    mem_w8(&M.cpu, rec + 2, (uint8_t)(p->safe ? GONE : state));
    w32(rec + 12, shown);
}

/* ---- the guards with jetpacks: down to the spot nearest a player, a few shots, up again (their record: +2 THROWN once
 * hit; +8 which part of that, JET_; pictures: flying, landed, aiming, firing) ---- */
static void jet_away(int i, uint32_t rec, int wait)
{
    uint32_t obj = mem_r32(&M.cpu, rec + 56);
    w32(obj + 8, 0), w32(obj + 176, 30000); /* (out of every shot's way) */
    w16(rec + 8, JET_AWAY), mem_w8(&M.cpu, rec + 2, GONE);
    jet[i].wait = (int16_t)wait, jet[i].spot = -1;
}
static void jet_frame(int i, uint32_t rec, const ArenaPerson *p)
{
    uint32_t obj = mem_r32(&M.cpu, rec + 56);
    int32_t at[3] = {r32(obj + 168), r32(obj + 172), r32(obj + 176)}, car[3];
    int part = r16s(rec + 8);
    /* (the game's own hit puts its frames, our part, back to 0) */
    if (mem_r8(&M.cpu, rec + 2) == THROWN || (part != JET_AWAY && car_on(at, NULL))) {
        if (mem_r8(&M.cpu, rec + 2) != THROWN) scream(at);
        vec(SCRATCH + 0x20, at[0], at[1], at[2] + 40);
        guest_call(GA(0x80111538u), SCRATCH + 0x20, 0, 0, 0); /* fxExplosion12 */
        guest_call(GA(0x8011216Cu), SCRATCH + 0x20, 0, 0, 0); /* fxSmokeA24 */
        jet_away(i, rec, 500 + (int)(vp_rand() % 250));
        return;
    }
    const int *spot = jet[i].spot >= 0 ? mod_arena_spot(jet[i].spot) : NULL;
    int floor_z = spot ? spot[2] : 0;
    if (part != JET_AWAY && !spot) { jet_away(i, rec, 100); return; }
    switch (part) {
    case JET_AWAY: {
        int32_t me[3] = {0, 0, 0}, best = -1;
        if (--jet[i].wait > 0 || !may_fire()) return;
        /* (one of the players in, each as likely: TM1 has one) */
        int in = 0, pick = -1, n = cars() - cars_ai_count();
        for (int k = 0; k < n; k++) in += car_at(k, car, NULL) == 1;
        if (!in) return;
        int which = (int)(vp_rand() % (uint32_t)in);
        for (int k = 0; k < n; k++) if (car_at(k, car, NULL) == 1 && which-- == 0) { memcpy(me, car, sizeof me); break; }
        for (int s = p->first; s < p->first + p->count; s++) {
            const int *q = mod_arena_spot(s);
            int taken = 0, d = abs(q[0] - me[0]) + abs(q[1] - me[1]);
            for (int j = 0; j < ACTORS; j++) taken |= j != i && jet[j].spot == s && r16s(ACTOR(j) + 8) != JET_AWAY;
            if (!taken && (best < 0 || d < best)) best = d, pick = s;
        }
        if (pick < 0) return;
        spot = mod_arena_spot(pick);
        jet[i].spot = (int8_t)pick, jet[i].shots = 0;
        vec(obj + 168, spot[0], spot[1], spot[2] + 400);
        w32(obj + 8, 1), w16(rec + 8, JET_DOWN), mem_w8(&M.cpu, rec + 2, WALKING), show(rec, 0);
        return;
    }
    case JET_DOWN:
        if (at[2] > floor_z) { w32(obj + 176, at[2] - 4 < floor_z ? floor_z : at[2] - 4); return; }
        w16(rec + 8, JET_LANDED), jet[i].wait = 16, show(rec, 1);
        return;
    case JET_LANDED:
        if (--jet[i].wait > 0) return;
        w16(rec + 8, JET_FIRING), jet[i].wait = (int16_t)((vp_rand() & 7) + (p->gun == 2 ? 18 : 10)), show(rec, 2);
        return;
    case JET_FIRING: {
        if (--jet[i].wait > 0) { if (jet[i].wait < 8) show(rec, 2); return; }
        int shots = p->gun == 2 ? 2 : 5;
        if (jet[i].shots >= shots || nearest_player(at, car) < 0) { w16(rec + 8, JET_UP), show(rec, 1); return; }
        int32_t hand[3] = {at[0], at[1], at[2] + (p->gun == 2 ? 62 : 48)};
        show(rec, 3);
        if (p->gun == 2) fire_missile(hand, car), jet[i].wait = (int16_t)((vp_rand() & 63) + 30);
        else fire_bullet(hand, car, 200), jet[i].wait = (int16_t)((vp_rand() & 31) + 10);
        if (++jet[i].shots >= shots) jet[i].wait += (int16_t)(40 + (vp_rand() & 31));
        return;
    }
    default:
        if (at[2] < floor_z + 400) { w32(obj + 176, at[2] + 4); return; }
        jet_away(i, rec, 125 + (int)(vp_rand() % 250));
    }
}

/* ---- the game's calls ---- */
void F_80125A18_orig(CPU *c);
void ap_TargetActorPlace(CPU *c) /* targetActorPlace(record): at the load, its picture 1 shown next by the caller */
{
    const ArenaPerson *p = mod_arena_on() ? person_of(c->r[4]) : NULL;
    if (!p) { F_80125A18_orig(c); return; }
    uint32_t rec = c->r[4], obj = mem_r32(&M.cpu, rec + 56);
    int i = (int)((rec - ACTOR(0)) / 60);
    if (p->jet) {
        vec(obj + 168, 0, 0, 0);
        jet_away(i, rec, 200);
    } else {
        walker_place(rec, p);
        mem_w8(&M.cpu, rec + 3, 0);
    }
}
void F_80126464_orig(CPU *c);
void ap_TargetActorsUpdate(CPU *c)
{
    if (!mod_arena_on()) { F_80126464_orig(c); return; }
    if (log_on < 0) log_on = getenv("TM2PC_PEOPLE_LOG") != NULL;
    int n = r32(GA(0x80180BB8u)), fresh = round_seen != vp_round_serial(); /* targetActorCount; a round begins */
    if (fresh) memset(guard, 0, sizeof guard), memset(jet, 0, sizeof jet), round_seen = vp_round_serial(), gun_left = 0;
    if (gun_left == 1) gun_stop();
    else if (gun_left) gun_left--;
    for (int i = 0; i < n && i < ACTORS; i++) {
        uint32_t rec = ACTOR(i);
        const ArenaPerson *p = person_of(rec);
        if (!p || !mem_r32(&M.cpu, rec + 56)) continue;
        if (p->jet && fresh) jet_away(i, rec, 200 + 200 * (p->gun == 1));
        if (p->jet) jet_frame(i, rec, p);
        else walker_frame(rec, p);
        if (log_on && vp_round_frames() % 20 == 0) {
            uint32_t o = mem_r32(&M.cpu, rec + 56);
            fprintf(stderr, "people: frame %d person %d at %d %d %d state %d part %d picture %d drawn %d\n", vp_round_frames(), r16s(rec + 6),
                    r32(o + 168), r32(o + 172), r32(o + 176), mem_r8(&M.cpu, rec + 2), r16s(rec + 8), mem_r8(&M.cpu, rec + 3), r32(o + 8));
        }
    }
    guards_frame();
    if (log_on && vp_round_frames() % 20 == 0)
        for (int i = 0; i < targets_max(); i++)
            if (guard_node(i) && guard[i].state)
                fprintf(stderr, "people: frame %d guard %d at %d %d %d state %d wait %d\n", vp_round_frames(), i, r32(POOL(i) + 8), r32(POOL(i) + 12),
                        r32(POOL(i) + 16), guard[i].state, guard[i].wait);
}
