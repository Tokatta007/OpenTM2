/* Spinners of a mod arena (arena.ini's spinnerN lines, mod_arena.c; the level editor's request, TM3's Tokyo fan): a
 * model that turns about a point and an axis at a set speed the whole match, as a fan, a propeller, or a disco ball.
 *
 * The model is a transform node (type 5) of arena.dmd with an object id 4150 + N - 1 (its hit boxes turn with it, as a
 * set piece's part; it hurts nobody). The drawing takes a vertex v of the node to transpose(R) * v + T, so a turn Q
 * about a pivot P gives R' = R * transpose(Q), T' = Q * (T - P) + P, from the node at rest each step. Whole numbers and
 * the game's sine table on the game's step, its clock kept for rollback and replays: every machine has the same. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);

static struct {
    uint32_t node[MOD_ARENA_SPINNERS];   /* 0: none in arena.dmd */
    int16_t r[MOD_ARENA_SPINNERS][9];    /* the node at rest */
    int32_t at[MOD_ARENA_SPINNERS][3];   /* its place at rest (its own units) */
    int32_t from[MOD_ARENA_SPINNERS][3]; /* where the nodes above it put it */
    int8_t fine[MOD_ARENA_SPINNERS];     /* its units: 2^fine a world unit */
    int32_t ticks;                       /* ticks of battle since the arena's loading (the match state) */
    /* spinnerN_hit (the Level Editor's request 42): its own scene object, and whom it hit when */
    uint32_t cs[MOD_ARENA_SPINNERS];
    struct {
        int8_t way[MOD_ARENA_SPINNERS];  /* which way it turned this step: 1, -1, 0 waiting (a wall) */
        int32_t clock;                   /* ticks, never wrapped */
        int32_t hit[MOD_ARENA_SPINNERS][CARS_HUMANS_MAX + CARS_MAX]; /* the clock + 1 at its last hit on a car, 0 none */
    } h;
} sn;
void spinners_keep(void) { killcam_keep(&sn.ticks, sizeof sn.ticks), killcam_keep(&sn.h, sizeof sn.h); }
void spinners_forget(void) { memset(&sn, 0, sizeof sn); } /* arena.dmd read anew: its nodes come after */

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}
static int32_t rsin(int a) { return (int32_t)guest_call(GA(0x8013F260u), (uint32_t)a, 0, 0, 0); }
static int32_t rcos(int a) { return (int32_t)guest_call(GA(0x8013F33Cu), (uint32_t)a, 0, 0, 0); }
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
static int32_t own_units(int k, int32_t world) { return sn.fine[k] >= 0 ? world * (1 << sn.fine[k]) : world / (1 << -sn.fine[k]); }

void spinners_node(int k, uint32_t node, const int32_t place[3], int fine)
{
    if (k < 0 || k >= MOD_ARENA_SPINNERS) return;
    sn.node[k] = node, sn.fine[k] = (int8_t)fine;
    for (uint32_t i = 0; i < 9; i++) sn.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) {
        sn.at[k][i] = (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
        sn.from[k][i] = own_units(k, place[i]) - sn.at[k][i];
    }
    const MaSpinner *p;
    int n = mod_arena_spinners(&p), row = 0;
    if (k < n && p[k].hits) {
        const MaMover *m;
        for (int i = 0; i < k; i++) row += p[i].hits;
        if (row < mod_arena_spinner_hits()) sn.cs[k] = movers_object(mod_arena_movers(&m) + row, node, fine, 4150 + k);
    }
    if (debug()) fprintf(stderr, "spinner %d: node %08X, placed at %d, %d, %d, 2^%d of its units a world unit\n", k + 1, node, place[0], place[1], place[2], fine);
}
/* a swinging one's angle (4096 a turn) at the battle's tick: out, wait, back, wait (whole numbers: every machine the same) */
static int swing_angle(const MaSpinner *p)
{
    const int64_t round = (int64_t)p->t[0] + p->t[1] + p->t[2] + p->t[3];
    int64_t at = sn.ticks % round, f; /* f: how far from `from` to `to`, 0 .. 4096 */
    if (at < p->t[0]) f = at * 4096 / p->t[0];
    else if ((at -= p->t[0]) < p->t[1]) f = 4096;
    else if ((at -= p->t[1]) < p->t[2]) f = 4096 - at * 4096 / p->t[2];
    else f = 0;
    if (!p->even) f = f * f * (3 * 4096 - 2 * f) / (4096 * 4096); /* (slowing toward each end) */
    return (int)(p->from + (p->to - p->from) * f / 4096);
}
static void put(int k, const MaSpinner *p)
{
    const uint32_t node = sn.node[k], cs = sn.cs[k];
    if (!node) return;
    int64_t ax = p->axis[0], ay = p->axis[1], az = p->axis[2], len = isqrt(ax * ax + ay * ay + az * az);
    if (len < 1) return;
    ax = ax * 4096 / len, ay = ay * 4096 / len, az = az * 4096 / len;
    /* the angle: degrees a second, the ticks 1/60 s (4096 a turn) */
    int angle = (p->swing ? swing_angle(p) : (int)((int64_t)p->speed * sn.ticks * 4096 / (360 * 60))) & 4095;
    int32_t s = rsin(angle), c = rcos(angle), v = 4096 - c;
#define M12(a, b) ((int32_t)(((int64_t)(a) * (b)) / 4096))
    const int32_t q[9] = {c + M12(M12(ax, ax), v), M12(M12(ax, ay), v) - M12(az, s), M12(M12(ax, az), v) + M12(ay, s),
                          M12(M12(ax, ay), v) + M12(az, s), c + M12(M12(ay, ay), v), M12(M12(ay, az), v) - M12(ax, s),
                          M12(M12(ax, az), v) - M12(ay, s), M12(M12(ay, az), v) + M12(ax, s), c + M12(M12(az, az), v)};
#undef M12
    int32_t pivot[3], at[3];
    for (int i = 0; i < 3; i++) pivot[i] = own_units(k, p->at[i]) - sn.from[k][i];
    for (int i = 0; i < 3; i++) {
        int64_t sum = 0;
        for (int j = 0; j < 3; j++) sum += (int64_t)q[i * 3 + j] * (sn.at[k][j] - pivot[j]);
        at[i] = (int32_t)(sum / 4096) + pivot[i];
        for (int j = 0; j < 3; j++) { /* R * transpose(Q) */
            int64_t m = 0;
            for (int n = 0; n < 3; n++) m += (int64_t)sn.r[k][i * 3 + n] * q[j * 3 + n];
            mem_w16(&M.cpu, (cs ? cs + 0x80 : node + 4) + 2 * (uint32_t)(i * 3 + j), (uint16_t)(int16_t)(m / 4096));
        }
    }
    if (cs) { /* (its own object, in world units: movers_object) */
        for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, cs + 0xA8 + 4 * i, (uint32_t)(at[i] + sn.from[k][i]));
        mem_w32(&M.cpu, cs + 0x118, (uint32_t)((sn.h.way[k] ? 4150 : 6150) + k)); /* (6000 and up: a wall) */
        return;
    }
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, node + 0x18 + 4 * i, (uint32_t)at[i]);
}
static int way_now(const MaSpinner *p) /* which way it turns: 1, -1, 0 (waiting) */
{
    if (!p->swing) return p->speed > 0 ? 1 : p->speed < 0 ? -1 : 0;
    const int64_t round = (int64_t)p->t[0] + p->t[1] + p->t[2] + p->t[3];
    int64_t at = sn.ticks % round;
    const int out = p->to > p->from ? 1 : p->to < p->from ? -1 : 0;
    if (at < p->t[0]) return out;
    if ((at -= p->t[0]) < p->t[1]) return 0;
    return at - p->t[1] < p->t[2] ? -out : 0;
}
/* The hitting spinners' rows of portMovers (movers.h: 40 bytes each): the object and whether it's on its way; the place and
 * the heading are made for each car as it hits (ma_ContactResolve) */
void spinners_hit_rows(uint32_t table, int first)
{
    const MaSpinner *p;
    int n = mod_arena_spinners(&p), row = 0;
    for (int k = 0; k < n && row < mod_arena_spinner_hits(); k++) {
        if (!p[k].hits) continue;
        const uint32_t r = table + 40u * (uint32_t)(first + row++);
        for (uint32_t i = 0; i < 40; i += 4) mem_w32(&M.cpu, r + i, 0);
        mem_w32(&M.cpu, r + 0x20, sn.cs[k]), mem_w8(&M.cpu, r + 0x25, sn.h.way[k] != 0);
    }
}
/* carContactResolve(probe, car, human): a car touching a hitting spinner on its way. It's hit head on, pushed the way the
 * spinner moves where the car is; the damage once a pass (a swing: until it turns the other way; round: half a turn, a
 * second at least). The row is written for this car, then the game's own code for a mover does the rest. */
void F_800E0C28_orig(CPU *c);
uint32_t port_sym(const char *name);
void ma_ContactResolve(CPU *c)
{
    const int hits = mod_arena_spinner_hits();
    if (!hits) { F_800E0C28_orig(c); return; }
    static uint32_t table = 1;
    if (table == 1) table = port_sym("portMovers");
    const uint32_t probe = c->r[4], rec = c->r[5], human = c->r[6] & 0xFF;
    const uint32_t obj = probe < 12 && table ? mem_r32(&M.cpu, rec + (human ? 0x234u : 0xD8u) + 0x1Cu + 32u * probe + 0x14u) : 0;
    const MaSpinner *p;
    const MaMover *m;
    int n = mod_arena_spinners(&p), row = mod_arena_movers(&m);
    for (int k = 0; obj && k < n && k < MOD_ARENA_SPINNERS; k++) {
        if (!p[k].hits) continue;
        if (sn.cs[k] != obj || !sn.h.way[k]) { row++; continue; }
        const uint32_t r = table + 40u * (uint32_t)row, at = rec + (human ? 0x6FCu : 0x73Cu);
        const int key = human ? (int)((rec - HUMAN_REC(0)) / (HUMAN_REC(1) - HUMAN_REC(0))) : CARS_HUMANS_MAX + (int)((rec - AI_REC(0)) / (AI_REC(1) - AI_REC(0)));
        if (key < 0 || key >= CARS_HUMANS_MAX + CARS_MAX) break;
        const int32_t pos[3] = {(int32_t)mem_r32(&M.cpu, at), (int32_t)mem_r32(&M.cpu, at + 4), (int32_t)mem_r32(&M.cpu, at + 8)};
        int64_t d[3], v[2];
        for (int i = 0; i < 3; i++) d[i] = pos[i] - p[k].at[i];
        v[0] = (p[k].axis[1] * d[2] - p[k].axis[2] * d[1]) * sn.h.way[k], v[1] = (p[k].axis[2] * d[0] - p[k].axis[0] * d[2]) * sn.h.way[k];
        while (llabs(v[0]) > 1000000 || llabs(v[1]) > 1000000) v[0] /= 2, v[1] /= 2;
        if (!v[0] && !v[1]) v[0] = d[0], v[1] = d[1]; /* (straight up or down there: away from its point) */
        const int32_t yaw = (int32_t)guest_call(GA(0x80140E04u), (uint32_t)(int32_t)v[0], (uint32_t)(int32_t)v[1], 0, 0);
        for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, r + 4 * i, (uint32_t)(pos[i] - (i == 0 ? rsin(yaw) / 8 : i == 1 ? rcos(yaw) / 8 : 0)));
        mem_w32(&M.cpu, r + 0xC, (uint32_t)yaw);
        const int again = p[k].swing ? p[k].t[sn.h.way[k] * (p[k].to > p[k].from ? 1 : -1) > 0 ? 0 : 2] : abs(p[k].speed) ? 180 * 60 / abs(p[k].speed) : 0;
        const int32_t was = sn.h.hit[k][key], since = sn.h.clock + 1 - was;
        const int fresh = !was || since > (again > 60 || p[k].swing ? again : 60);
        if (fresh) {
            sn.h.hit[k][key] = sn.h.clock + 1;
            if (debug()) fprintf(stderr, "spinner %d: hits car %d for %d, pushed %d of 4096, VBlank %llu\n", k + 1, key, p[k].damage, yaw, (unsigned long long)M.vblanks);
        }
        mem_w8(&M.cpu, r + 0x24, (uint8_t)(fresh ? p[k].damage : 0));
        break;
    }
    F_800E0C28_orig(c);
}
void spinners_reset(void) /* each loading of the arena: at rest */
{
    const MaSpinner *p;
    int n = mod_arena_spinners(&p);
    sn.ticks = 0;
    memset(&sn.h, 0, sizeof sn.h);
    for (int k = 0; k < n; k++) sn.h.way[k] = (int8_t)way_now(&p[k]), put(k, &p[k]);
}
void spinners_step(void) /* each step of a battle */
{
    const MaSpinner *p;
    int n = mod_arena_spinners(&p);
    if (!n) return;
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    sn.ticks = (sn.ticks + ticks) % (360 * 60 * 64); /* (a whole number of turns at any whole degrees a second: no jump;
                                                       * a swing jumps there, after 6.4 hours of battle) */
    sn.h.clock += ticks;
    for (int k = 0; k < n; k++) sn.h.way[k] = (int8_t)way_now(&p[k]), put(k, &p[k]);
    if (debug() && sn.node[0] && M.vblanks / 120 != (M.vblanks - (uint64_t)ticks) / 120)
        fprintf(stderr, "spinners: VBlank %llu, ticks %d; spinner 1 at %d, %d, %d (its own), its matrix's first row %d, %d, %d\n",
                (unsigned long long)M.vblanks, sn.ticks, (int32_t)mem_r32(&M.cpu, sn.node[0] + 0x18), (int32_t)mem_r32(&M.cpu, sn.node[0] + 0x1C),
                (int32_t)mem_r32(&M.cpu, sn.node[0] + 0x20), (int16_t)mem_r16(&M.cpu, sn.node[0] + 4), (int16_t)mem_r16(&M.cpu, sn.node[0] + 6), (int16_t)mem_r16(&M.cpu, sn.node[0] + 8));
}
