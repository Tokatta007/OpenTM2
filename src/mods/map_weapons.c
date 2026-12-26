/* Map weapons of a mod arena (arena.ini's weaponN lines, mod_arena.c; the user's request through the level editor, as
 * TM2's own lightning and Moscow's dish are the arena's): each arena its own kind, set off by the players.
 *
 * - radar (TM3's Tokyo dish): it turns to face the nearest car within its range and follows it as it drives. A shot that
 *   hits it (a bullet, a missile, any shot the game tests against the arena's hit boxes) sets it off: a pink laser at the
 *   car it follows, which takes RADAR_DAMAGE, catches fire, and is thrown high and far away from the dish (as a push
 *   pad throws, jump_pads.c). The car that shot the dish gets the damage, the kill, and the burning's. Then it waits
 *   weaponN_wait seconds before it can fire again. It cannot be destroyed.
 * - sphinx (TM3's Egypt): a remote bomb (the pyramid; arena.ini's randomN can give 406, the remote bomb's pickup) that
 *   goes off within its range of x, y, z, set off or driven into, is struck by a laser from there, and the blast is
 *   bigger: the bomb's own damage (areaDamage, its owner's), with a ring of explosions and a flash. It doesn't turn.
 * weaponN_sound: the arena's own WAV when it fires (sound_loops.c), else the game's explosion.
 *
 * The model is a transform node (type 5) of arena.dmd with an object id 4170 + N - 1, modeled facing +y. Its hit boxes
 * are below it: the hit test gives every box under a node with an id that id (hdpTraverse, unless a box has its own), so
 * a shot that hits one hits "4170 + N - 1" (weaponApplyHit's kind, profile/feat_hooks.c). It turns about the up line
 * through (x, y, z) and, with a tilt, tips up or down toward the car. The drawing takes a vertex v of the node to
 * transpose(R) * v + T, so a turn Q about a pivot P gives R' = R * transpose(Q), T' = Q * (T - P) + P, from the node at
 * rest each step (as spinners.c). Whole numbers and the game's own sine and arctangent on the game's step, all of it kept
 * for rollback and replays: every machine has the same. The beam is light drawn on each view (vplus/hud_styles.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);

/* the radar's numbers (ticks: 1/60 s; angles: 4096 a turn) */
enum {
    RADAR_TURN = 2048 / 60,  /* the most it turns a tick: 180 degrees a second */
    RADAR_TIP = 1024 / 60,   /* the most it tips a tick: 90 degrees a second */
    RADAR_DAMAGE = 30,       /* (a homing missile's 10, a remote bomb's at most 50) */
    RADAR_UP = 1500,         /* the throw, units a second: up (a height of about 950) */
    RADAR_AWAY = 1600,       /* and away from the dish (about 4,000 before it lands) */
    RADAR_BEAM = 40,         /* ticks the beam is shown */
    RADAR_KEEP = 125,        /* % of its range it still follows a car it follows */
};
#define F_HUMAN_OBJECT GA(0x8011CB50u)
#define F_AI_OBJECT GA(0x8011CB70u)
#define WEAPON_RAM 0x80CA93A0u /* free high RAM (after set_pieces.c's EVENT_RAM block): places handed to the game */

static struct {
    uint32_t node[MOD_ARENA_WEAPONS];   /* 0: none in arena.dmd */
    int16_t r[MOD_ARENA_WEAPONS][9];    /* the node at rest */
    int32_t at[MOD_ARENA_WEAPONS][3];   /* its place at rest (its own units) */
    int32_t from[MOD_ARENA_WEAPONS][3]; /* where the nodes above it put it */
    int8_t fine[MOD_ARENA_WEAPONS];     /* its units: 2^fine a world unit */
} mn;
static struct { /* the match state */
    int16_t yaw[MOD_ARENA_WEAPONS], tip[MOD_ARENA_WEAPONS]; /* its facing: 0, 0 at rest (+y) */
    int16_t car[MOD_ARENA_WEAPONS];                         /* the car it follows: a key (cars.h order), -1 none */
    int16_t shooter[MOD_ARENA_WEAPONS];                     /* a hit since its last step: the shooter's object id + 1 */
    int32_t wait[MOD_ARENA_WEAPONS], beam[MOD_ARENA_WEAPONS]; /* ticks */
    int32_t beam_from[MOD_ARENA_WEAPONS][3], beam_to[MOD_ARENA_WEAPONS][3];
} mw;
void map_weapons_keep(void) { killcam_keep(&mw, sizeof mw); }
void map_weapons_forget(void) { memset(&mn, 0, sizeof mn); } /* arena.dmd read anew: its nodes come after */

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}
static int32_t rsin(int a) { return (int32_t)guest_call(GA(0x8013F260u), (uint32_t)a, 0, 0, 0); }
static int32_t rcos(int a) { return (int32_t)guest_call(GA(0x8013F33Cu), (uint32_t)a, 0, 0, 0); }
static int ratan2(int32_t y, int32_t x) { return (int)(int32_t)guest_call(GA(0x80140E04u), (uint32_t)y, (uint32_t)x, 0, 0); }
static int64_t isqrt(int64_t v)
{
    if (v <= 0) return 0;
    int64_t r = 0, b = (int64_t)1 << 62;
    while (b > v) b >>= 2;
    for (; b; b >>= 2) {
        if (v >= r + b) v -= r + b, r = (r >> 1) + b;
        else r >>= 1;
    }
    return r;
}
static int32_t own_units(int k, int32_t world) { return mn.fine[k] >= 0 ? world * (1 << mn.fine[k]) : world / (1 << -mn.fine[k]); }

void map_weapons_node(int k, uint32_t node, const int32_t place[3], int fine)
{
    if (k < 0 || k >= MOD_ARENA_WEAPONS) return;
    mn.node[k] = node, mn.fine[k] = (int8_t)fine;
    for (uint32_t i = 0; i < 9; i++) mn.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) {
        mn.at[k][i] = (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
        mn.from[k][i] = own_units(k, place[i]) - mn.at[k][i];
    }
    if (debug()) fprintf(stderr, "map weapon %d: node %08X, placed at %d, %d, %d, 2^%d of its units a world unit\n", k + 1, node, place[0], place[1], place[2], fine);
}
static void facing(int k, int32_t q[9]) /* its turn: by yaw about the up line, then tipped by tip (4.12) */
{
    const int32_t s = rsin(mw.yaw[k]), c = rcos(mw.yaw[k]), st = rsin(mw.tip[k]), ct = rcos(mw.tip[k]);
#define M12(a, b) ((int32_t)(((int64_t)(a) * (b)) / 4096))
    const int32_t m[9] = {c, -M12(s, ct), M12(s, st),
                          s, M12(c, ct), -M12(c, st),
                          0, st, ct}; /* (Rz(yaw) Rx(tip): +y to -sin(yaw) cos(tip), cos(yaw) cos(tip), sin(tip)) */
#undef M12
    memcpy(q, m, sizeof m);
}
static void put(int k, const MaWeapon *p)
{
    const uint32_t node = mn.node[k];
    if (!node) return;
    int32_t q[9];
    facing(k, q);
    int32_t pivot[3], at[3];
    for (int i = 0; i < 3; i++) pivot[i] = own_units(k, p->at[i]) - mn.from[k][i];
    for (int i = 0; i < 3; i++) {
        int64_t sum = 0;
        for (int j = 0; j < 3; j++) sum += (int64_t)q[i * 3 + j] * (mn.at[k][j] - pivot[j]);
        at[i] = (int32_t)(sum / 4096) + pivot[i];
        for (int j = 0; j < 3; j++) { /* R * transpose(Q) */
            int64_t m = 0;
            for (int n = 0; n < 3; n++) m += (int64_t)mn.r[k][i * 3 + n] * q[j * 3 + n];
            mem_w16(&M.cpu, node + 4 + 2 * (uint32_t)(i * 3 + j), (uint16_t)(int16_t)(m / 4096));
        }
    }
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, node + 0x18 + 4 * i, (uint32_t)at[i]);
}
void map_weapons_reset(void) /* each loading of the arena, each round: at rest */
{
    const MaWeapon *p;
    int n = mod_arena_weapons(&p);
    memset(&mw, 0, sizeof mw);
    for (int k = 0; k < MOD_ARENA_WEAPONS; k++) mw.car[k] = -1;
    for (int k = 0; k < n; k++) put(k, &p[k]);
}

/* the cars: a key (humans 0.., computer cars CARS_HUMANS_MAX..), its record and place; 0 if none there or wrecked */
static int humans(void) { return (int)mem_r32(&M.cpu, GA(0x80181014u)); } /* humanCarTotal */
static uint32_t car_rec(int key, int *human)
{
    *human = key < CARS_HUMANS_MAX;
    if (*human ? key >= humans() : key - CARS_HUMANS_MAX >= cars_ai_count()) return 0;
    uint32_t rec = *human ? HUMAN_REC(key) : AI_REC(key - CARS_HUMANS_MAX);
    if (mem_r8(&M.cpu, rec + (*human ? 0x9Cu : 0x6Cu)) || (int32_t)mem_r32(&M.cpu, rec + (*human ? 0x1F0u : 0x5A0u)) <= 0) return 0;
    return rec;
}
static void car_place(uint32_t rec, int human, int32_t o[3])
{
    for (uint32_t i = 0; i < 3; i++) o[i] = (int32_t)mem_r32(&M.cpu, rec + (human ? 0x6FCu : 0x73Cu) + 4 * i);
}
static int64_t far_(const MaWeapon *p, const int32_t at[3]) /* the distance, squared */
{
    int64_t d = 0;
    for (int i = 0; i < 3; i++) d += (int64_t)(at[i] - p->at[i]) * (at[i] - p->at[i]);
    return d;
}
static int nearest(const MaWeapon *p)
{
    int best = -1;
    int64_t best_d = (int64_t)p->range * p->range;
    for (int key = 0; key < CARS_HUMANS_MAX + CARS_MAX; key++) {
        int human;
        uint32_t rec = car_rec(key, &human);
        if (!rec) continue;
        int32_t at[3];
        car_place(rec, human, at);
        int64_t d = far_(p, at);
        if (d <= best_d) best = key, best_d = d;
    }
    return best;
}
static int toward(int now, int want, int most) /* an angle turned toward another the short way, at most `most` */
{
    int d = ((want - now + 2048) & 4095) - 2048;
    if (d > most) d = most;
    if (d < -most) d = -most;
    return (now + d) & 4095;
}

void map_weapons_hit(int kind, int shooter_id)
{
    const MaWeapon *p;
    int n = mod_arena_weapons(&p), k = kind - 4170;
    if (k < 0 || k >= n || !p[k].kind) return;
    mw.shooter[k] = (int16_t)(shooter_id + 1);
    if (debug()) fprintf(stderr, "map weapon %d: hit by object %d, VBlank %llu\n", k + 1, shooter_id, (unsigned long long)M.vblanks);
}

static void sound(int id, const int32_t at[3])
{
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, WEAPON_RAM + 4 * i, (uint32_t)at[i]);
    if (guest_call(GA(0x800D1C18u), 0, 0, 0, 0)) guest_call(GA(0x800D3570u), WEAPON_RAM, 0xFFFFFFFFu, 0, 0); /* soundLocateForView */
    else guest_call(GA(0x800D3550u), WEAPON_RAM, 0, 0, 0);
    uint32_t dist = guest_call(GA(0x800D3590u), 0, 0, 0, 0), pan = guest_call(GA(0x800D35A0u), 0, 0, 0, 0);
    guest_call(GA(0x800D3334u), (uint32_t)id, dist, pan, 99); /* soundPlay */
}
static void fx(uint32_t fn, const int32_t at[3])
{
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, WEAPON_RAM + 4 * i, (uint32_t)at[i]);
    guest_call(GA(fn), WEAPON_RAM, 0, 0, 0);
}
static int slot_of_id(int id) /* a car's slot from its object id, -1 none */
{
    for (int k = 0; k < humans(); k++)
        if ((int32_t)guest_call(GA(0x8011D280u), (uint32_t)k, 1, 0, 0) == id) return (int16_t)mem_r16(&M.cpu, HUMAN_REC(k) + 4); /* carObjectId */
    for (int k = 0; k < cars_ai_count(); k++)
        if ((int32_t)guest_call(GA(0x8011D280u), (uint32_t)k, 0, 0, 0) == id) return (int16_t)mem_r16(&M.cpu, AI_REC(k) + 6);
    return -1;
}
void feat_set_igniter(int victim_key, int attacker_slot); /* profile/feat_hooks.c: the burning's damage is theirs */
int vp_team_blocks_damage(int victim_key, int attacker_slot); /* vplus/fixes.c: a teammate's, without friendly fire */

static void radar_fire(int k, const MaWeapon *p, int shooter_id)
{
    int human, key = mw.car[k];
    uint32_t rec = key >= 0 ? car_rec(key, &human) : 0;
    if (!rec) return;
    const int attacker = slot_of_id(shooter_id);
    int32_t at[3];
    car_place(rec, human, at);
    /* the beam: from the dish (weaponN_beam, turned with it) to the car's middle */
    int32_t q[9];
    facing(k, q);
    for (int i = 0; i < 3; i++) {
        mw.beam_from[k][i] = p->at[i] + (int32_t)(((int64_t)q[i * 3] * p->beam[0] + (int64_t)q[i * 3 + 1] * p->beam[1] + (int64_t)q[i * 3 + 2] * p->beam[2]) / 4096);
        mw.beam_to[k][i] = at[i] + (i == 2 ? 60 : 0);
    }
    mw.beam[k] = RADAR_BEAM;
    mw.wait[k] = p->wait;
    if (p->sound[0]) sound_loops_once(p->sound, p->at, p->range * 2);
    else sound(62, p->at);
    sound(62, at), sound(2, at);
    fx(0x80111888u, at); /* fxExplosion192 */
    fx(0x801121D4u, at); /* fxSmokeA48 */
    if (vp_team_blocks_damage(key, attacker)) { /* (a teammate's shot: the light only) */
        if (debug()) fprintf(stderr, "map weapon %d: fires at car %d, slot %d's teammate: no harm\n", k + 1, key, attacker);
        return;
    }
    /* the damage, by the car that shot the dish (carApplyDamage, as a blast: straight up) */
    const uint32_t up = WEAPON_RAM + 16;
    mem_w32(&M.cpu, up, 0), mem_w32(&M.cpu, up + 4, 0), mem_w32(&M.cpu, up + 8, 4095);
    uint32_t id = guest_call(GA(0x8011D280u), (uint32_t)(human ? key : key - CARS_HUMANS_MAX), (uint32_t)human, 0, 0); /* carObjectId */
    guest_call5(GA(0x800E5628u), id, RADAR_DAMAGE, up, 2, (uint32_t)attacker);
    if (!car_rec(key, &human)) { /* (destroyed: the game's own wreck) */
        if (debug()) fprintf(stderr, "map weapon %d: fires at car %d (slot %d's shot), destroyed\n", k + 1, key, attacker);
        return;
    }
    /* on fire (as napalm's ground fire sets a car burning, fx_ground_fires.c), unless shielded or burning already */
    const uint32_t burning = rec + (human ? 0xB6u : 0x86u), shield = rec + (human ? 0xAAu : 0x7Au);
    if (!mem_r8(&M.cpu, burning) && !mem_r8(&M.cpu, shield)) {
        mem_w8(&M.cpu, burning, 1);
        mem_w16(&M.cpu, rec + (human ? 0x16Eu : 0x51Eu), 0); /* stats.burn_time */
        mem_w32(&M.cpu, rec + (human ? 0x80Cu : 0x84Cu),     /* weapons.fire_effect: fxFlameBurning(its place, 1) */
                guest_call(GA(0x80111D84u), rec + (human ? 0x6FCu : 0x73Cu), 1, 0, 0));
        if (attacker >= 0) feat_set_igniter(key, attacker);
    }
    /* thrown away from the dish */
    int64_t dx = at[0] - p->at[0], dy = at[1] - p->at[1], len = isqrt(dx * dx + dy * dy);
    if (len < 1) dx = 0, dy = 1, len = 1;
    jump_pads_throw(key, (int)(dx * RADAR_AWAY / len), (int)(dy * RADAR_AWAY / len), RADAR_UP);
    if (debug()) fprintf(stderr, "map weapon %d: fires at car %d (slot %d's shot) at %d, %d, %d, VBlank %llu\n", k + 1, key, attacker, at[0], at[1], at[2], (unsigned long long)M.vblanks);
}

void map_weapons_step(void) /* each step of a battle */
{
    const MaWeapon *p;
    int n = mod_arena_weapons(&p);
    if (!n) return;
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    static long long test_at = -2; /* tests: TM2PC_TEST_WEAPON_HIT=V[,V...]: player 1 shoots weapon 1 at those VBlanks */
    static long long test_v[8];
    static int test_n;
    if (test_at == -2) {
        test_at = -1;
        const char *t = getenv("TM2PC_TEST_WEAPON_HIT");
        for (char *e; t && *t && test_n < 8; t = *e ? e + 1 : e) test_v[test_n++] = strtoll(t, &e, 10);
    }
    for (int i = 0; i < test_n; i++)
        if (test_v[i] && M.vblanks >= (uint64_t)test_v[i]) {
            test_v[i] = 0;
            map_weapons_hit(4170, (int32_t)guest_call(GA(0x8011D280u), 0, 1, 0, 0));
        }
    for (int k = 0; k < n; k++) {
        if (!p[k].kind) continue;
        if (mw.wait[k] > 0) mw.wait[k] -= ticks;
        if (mw.beam[k] > 0) mw.beam[k] -= ticks;
        if (p[k].kind != MA_WEAPON_RADAR) { mw.shooter[k] = 0; continue; }
        /* the car it follows: the same while it is in reach, else the nearest */
        int human;
        int32_t at[3];
        uint32_t rec = mw.car[k] >= 0 ? car_rec(mw.car[k], &human) : 0;
        if (rec) car_place(rec, human, at);
        if (!rec || far_(&p[k], at) > (int64_t)p[k].range * p[k].range * RADAR_KEEP / 100 * RADAR_KEEP / 100) {
            int was = mw.car[k];
            mw.car[k] = (int16_t)nearest(&p[k]);
            if (debug() && mw.car[k] != was) fprintf(stderr, "map weapon %d: follows car %d, VBlank %llu\n", k + 1, mw.car[k], (unsigned long long)M.vblanks);
            rec = mw.car[k] >= 0 ? car_rec(mw.car[k], &human) : 0;
            if (rec) car_place(rec, human, at);
        }
        if (rec) { /* turned toward it */
            int32_t dx = at[0] - p[k].at[0], dy = at[1] - p[k].at[1], dz = at[2] - p[k].at[2];
            int64_t flat = isqrt((int64_t)dx * dx + (int64_t)dy * dy);
            mw.yaw[k] = (int16_t)toward(mw.yaw[k], ratan2(-dx, dy), RADAR_TURN * ticks);
            int tip = 0, most = p[k].tilt * 4096 / 360;
            if (most) {
                tip = ratan2(dz, (int32_t)(flat > 0x7FFFFFFF ? 0x7FFFFFFF : flat));
                if (tip > 2048) tip -= 4096;
                if (tip > most) tip = most;
                if (tip < -most) tip = -most;
            }
            mw.tip[k] = (int16_t)(int16_t)toward(mw.tip[k], tip & 4095, RADAR_TIP * ticks);
        }
        put(k, &p[k]);
        if (debug() && M.vblanks / 120 != (M.vblanks - (uint64_t)ticks) / 120) {
            int32_t h[2][3] = {{0}};
            for (int i = 0; i < 2 && i < humans(); i++) car_place(HUMAN_REC(i), 1, h[i]);
            fprintf(stderr, "map weapon %d: VBlank %llu, facing %d tip %d (of 4096), follows car %d at %d, %d, %d; players at %d, %d, %d and %d, %d, %d\n",
                    k + 1, (unsigned long long)M.vblanks, mw.yaw[k], mw.tip[k] > 2048 ? mw.tip[k] - 4096 : mw.tip[k], mw.car[k], rec ? at[0] : 0, rec ? at[1] : 0,
                    rec ? at[2] : 0, h[0][0], h[0][1], h[0][2], h[1][0], h[1][1], h[1][2]);
        }
        if (mw.shooter[k]) {
            int shooter = mw.shooter[k] - 1;
            mw.shooter[k] = 0;
            if (mw.wait[k] <= 0) radar_fire(k, &p[k], shooter);
        }
    }
}

int map_weapons_sphinx(void)
{
    const MaWeapon *p;
    int n = mod_arena_weapons(&p);
    for (int k = 0; k < n; k++) if (p[k].kind == MA_WEAPON_SPHINX) return 1;
    return 0;
}
void map_weapons_bomb(const int32_t at[3])
{
    const MaWeapon *p;
    int n = mod_arena_weapons(&p), best = -1;
    int64_t best_d = 0;
    for (int k = 0; k < n; k++) {
        if (p[k].kind != MA_WEAPON_SPHINX) continue;
        int64_t d = far_(&p[k], at);
        if (d <= (int64_t)p[k].range * p[k].range && (best < 0 || d < best_d)) best = k, best_d = d;
    }
    if (best < 0) return;
    const int k = best;
    for (int i = 0; i < 3; i++) mw.beam_from[k][i] = p[k].at[i] + p[k].beam[i], mw.beam_to[k][i] = at[i] + (i == 2 ? 40 : 0);
    mw.beam[k] = RADAR_BEAM;
    if (p[k].sound[0]) sound_loops_once(p[k].sound, p[k].at, p[k].range * 2);
    else sound(62, p[k].at);
    sound(2, at);
    for (int i = 0; i < 7; i++) { /* the bigger blast: round it, and up */
        static const int8_t ring[7][3] = {{0, 0, 2}, {3, 0, 0}, {-3, 0, 0}, {0, 3, 0}, {0, -3, 0}, {0, 0, 5}, {0, 0, 8}};
        const int32_t q[3] = {at[0] + ring[i][0] * 100, at[1] + ring[i][1] * 100, at[2] + ring[i][2] * 100};
        fx(i < 5 ? 0x80111888u : 0x801116E0u, q); /* fxExplosion192, fxExplosion48 */
    }
    fx(0x801121D4u, at); /* fxSmokeA48 */
    guest_call(GA(0x800DC45Cu), 4, 255, 120, 220); /* fxSheetStart: a pink flash */
    if (debug()) fprintf(stderr, "map weapon %d: a remote bomb at %d, %d, %d: the sphinx's laser, VBlank %llu\n", k + 1, at[0], at[1], at[2], (unsigned long long)M.vblanks);
}

int map_weapons_beam(int k, int32_t from[3], int32_t to[3], int *left, int *total)
{
    if (k < 0 || k >= MOD_ARENA_WEAPONS || mw.beam[k] <= 0) return 0;
    memcpy(from, mw.beam_from[k], sizeof mw.beam_from[k]);
    memcpy(to, mw.beam_to[k], sizeof mw.beam_to[k]);
    *left = mw.beam[k], *total = RADAR_BEAM;
    return 1;
}
