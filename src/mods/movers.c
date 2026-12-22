/* Path movers of a mod arena (arena.ini's moverN lines, mod_arena.c; the level editor's request 13): a model that runs
 * along a list of points at a set speed, looping or back and forth, as TM4's trains and roller coasters.
 *
 * The model is a transform node (type 5) of arena.dmd with an object id 4120 + N - 1 (its hit boxes move with it, as a
 * set piece's part). A point is where the node's origin goes (model the train with its origin at its bottom middle);
 * the model's +y is its front, turned toward the way it goes (looking a little ahead on the path, so it turns smoothly
 * through corners) and tilted with the slope. A back-and-forth mover turns around in place at each end.
 *
 * Riding on top and being hit like Hong Kong's train come with decomp request 141; until then a mover is its model and
 * hit boxes moving. All whole numbers and the game's sine table, on the game's step, its state kept for rollback and
 * replays: every machine has the same. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"

void killcam_keep(void *p, size_t n);

enum { AHEAD = 256, TURN_TICKS = 90 }; /* where it looks (units along the path), a turnaround's ticks (1.5 s) */
static struct {
    uint32_t node[MOD_ARENA_MOVERS];          /* 0: none in arena.dmd */
    int16_t r[MOD_ARENA_MOVERS][9];           /* the node at rest */
    int32_t from[MOD_ARENA_MOVERS][3];        /* where the nodes above it put it */
    int8_t fine[MOD_ARENA_MOVERS];            /* its units: 2^fine a world unit */
    struct {
        int32_t seg, dist;                    /* segment (points seg..seg+1), 1/60 units along it */
        int8_t dir;                           /* +1 forward, -1 back (back and forth) */
        int16_t turn;                         /* a turnaround's ticks left */
        int16_t yaw, pitch;                   /* its facing (4096 a turn) */
        int32_t pos[3];
    } m[MOD_ARENA_MOVERS];
} mv;
void movers_keep(void) { killcam_keep(&mv.m, sizeof mv.m); }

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
/* the angle whose sine goes with x and cosine with y (4096 a turn), whole numbers: atan of 0..1 from a table of 33 */
static int iatan2(int64_t x, int64_t y)
{
    static const int16_t at[33] = {0, 20, 41, 61, 81, 101, 121, 141, 160, 179, 198, 217, 235, 253, 270, 287, 304, 320,
                                   336, 351, 366, 380, 394, 407, 420, 433, 445, 457, 469, 480, 491, 501, 512};
    if (!x && !y) return 0;
    int64_t ax = llabs(x), ay = llabs(y);
    int swap = ax > ay;
    int64_t lo = swap ? ay : ax, hi = swap ? ax : ay, q = lo * 32 * 256 / hi; /* 0..32 in 1/256 */
    int i = (int)(q >> 8), f = (int)(q & 255);
    int a = i >= 32 ? 512 : at[i] + (at[i + 1] - at[i]) * f / 256; /* 0..512: the angle off the y axis toward x */
    if (swap) a = 1024 - a;
    if (y < 0) a = 2048 - a;
    if (x < 0) a = -a;
    return a & 4095;
}
static int32_t seg_len(const MaMover *p, int s)
{
    int64_t d = 0;
    for (int i = 0; i < 3; i++) {
        int64_t v = p->pt[s + 1][i] - p->pt[s][i];
        d += v * v;
    }
    int64_t l = isqrt(d);
    return l < 1 ? 1 : (int32_t)l;
}
/* the place `ahead` units on from segment s at dist (1/60 units), going dir; the path's ends hold (back and forth) or
 * wrap (a loop: the last point joins the first) */
static void place_at(const MaMover *p, int s, int64_t dist, int dir, int64_t ahead, int32_t out[3])
{
    int segs = p->loop ? p->n : p->n - 1;
    dist += dir * ahead * 60;
    for (int guard = 0; guard < 256; guard++) {
        int32_t len = seg_len(p, s) * 60;
        if (dist >= 0 && dist <= len) break;
        if (dist > len) {
            if (s + 1 < segs) dist -= len, s++;
            else if (p->loop) dist -= len, s = 0;
            else { dist = len; break; }
        } else {
            if (s > 0) s--, dist += seg_len(p, s) * 60;
            else if (p->loop) s = segs - 1, dist += seg_len(p, s) * 60;
            else { dist = 0; break; }
        }
    }
    int32_t len = seg_len(p, s) * 60;
    for (int i = 0; i < 3; i++) {
        int32_t a = p->pt[s][i], b = p->pt[(s + 1) % p->n][i];
        out[i] = a + (int32_t)((int64_t)(b - a) * dist / len);
    }
}
static int32_t own_units(int k, int32_t world) { return mv.fine[k] >= 0 ? world * (1 << mv.fine[k]) : world / (1 << -mv.fine[k]); }
/* the node put at pos, facing yaw (its +y), tilted by pitch: the drawing takes v to transpose(R) * v + T, so
 * R = R_rest * transpose(M), M = yaw about z, then pitch about the model's x */
static void put(int k)
{
    uint32_t node = mv.node[k];
    if (!node) return;
#define M12(a, b) ((int32_t)(((int64_t)(a) * (b)) / 4096))
    int32_t sy = rsin(mv.m[k].yaw), cy = rcos(mv.m[k].yaw), sp = rsin(mv.m[k].pitch), cp = rcos(mv.m[k].pitch);
    const int32_t yaw[9] = {cy, sy, 0, -sy, cy, 0, 0, 0, 4096}, pit[9] = {4096, 0, 0, 0, cp, -sp, 0, sp, cp};
    int32_t m[9], r[9];
    for (int i = 0; i < 3; i++) /* M = yaw * pitch */
        for (int j = 0; j < 3; j++) {
            int64_t s = 0;
            for (int n = 0; n < 3; n++) s += (int64_t)yaw[i * 3 + n] * pit[n * 3 + j];
            m[i * 3 + j] = (int32_t)(s / 4096);
        }
    for (int i = 0; i < 3; i++) /* R_rest * transpose(M) */
        for (int j = 0; j < 3; j++) {
            int64_t s = 0;
            for (int n = 0; n < 3; n++) s += (int64_t)mv.r[k][i * 3 + n] * m[j * 3 + n];
            r[i * 3 + j] = (int32_t)(s / 4096);
        }
    for (uint32_t i = 0; i < 9; i++) mem_w16(&M.cpu, node + 4 + 2 * i, (uint16_t)(int16_t)r[i]);
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, node + 0x18 + 4 * i, (uint32_t)(own_units(k, mv.m[k].pos[i]) - mv.from[k][i]));
#undef M12
}
static void face(int k, const MaMover *p)
{
    int32_t a[3], b[3];
    place_at(p, mv.m[k].seg, mv.m[k].dist, mv.m[k].dir, 0, a);
    place_at(p, mv.m[k].seg, mv.m[k].dist, mv.m[k].dir, AHEAD, b);
    int64_t dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    if (dx || dy) mv.m[k].yaw = (int16_t)iatan2(dx, dy);
    mv.m[k].pitch = (int16_t)((dx || dy || dz) ? iatan2(dz, isqrt(dx * dx + dy * dy)) : 0);
    memcpy(mv.m[k].pos, a, sizeof a);
}

void movers_forget(void) { memset(&mv, 0, sizeof mv); } /* arena.dmd read anew: its nodes come after */
/* worldLoadObject's node 4120 + k (set_pieces.c ma_WorldLoadObject): place = where the nodes above it put it */
void movers_node(int k, uint32_t node, const int32_t place[3], int fine)
{
    if (k < 0 || k >= MOD_ARENA_MOVERS) return;
    mv.node[k] = node, mv.fine[k] = (int8_t)fine;
    if (debug()) fprintf(stderr, "mover %d: node %08X, placed at %d, %d, %d, 2^%d of its units a world unit\n", k + 1, node, place[0], place[1], place[2], fine);
    for (uint32_t i = 0; i < 9; i++) mv.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) mv.from[k][i] = own_units(k, place[i]) - (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
}
void movers_reset(void) /* each loading of the arena: at its first point, going forward */
{
    const MaMover *p;
    int n = mod_arena_movers(&p);
    memset(mv.m, 0, sizeof mv.m);
    for (int k = 0; k < n && k < MOD_ARENA_MOVERS; k++) {
        mv.m[k].dir = 1;
        if (p[k].n >= 2) face(k, &p[k]), put(k);
    }
}
void movers_step(void) /* each step of a battle */
{
    const MaMover *p;
    int n = mod_arena_movers(&p);
    if (!n) return;
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    for (int k = 0; k < n && k < MOD_ARENA_MOVERS; k++) {
        const MaMover *q = &p[k];
        if (q->n < 2 || !mv.node[k]) continue;
        if (mv.m[k].turn > 0) { /* turning round in place */
            int left = mv.m[k].turn -= (int16_t)ticks;
            if (left <= 0) mv.m[k].turn = 0, face(k, q);
            else mv.m[k].yaw = (int16_t)((mv.m[k].yaw + 2048 * ticks / TURN_TICKS) & 4095);
            put(k);
            continue;
        }
        int segs = q->loop ? q->n : q->n - 1;
        int64_t go = (int64_t)q->speed * ticks; /* (1/60 units) */
        int32_t s = mv.m[k].seg;
        int64_t d = mv.m[k].dist + mv.m[k].dir * go;
        for (int guard = 0; guard < 256; guard++) {
            int32_t len = seg_len(q, s) * 60;
            if (d >= 0 && d <= len) break;
            if (d > len) {
                if (s + 1 < segs) d -= len, s++;
                else if (q->loop) d -= len, s = 0;
                else { d = len; mv.m[k].dir = -1; mv.m[k].turn = TURN_TICKS; break; }
            } else {
                if (s > 0) s--, d += seg_len(q, s) * 60;
                else if (q->loop) s = segs - 1, d += seg_len(q, s) * 60;
                else { d = 0; mv.m[k].dir = 1; mv.m[k].turn = TURN_TICKS; break; }
            }
        }
        mv.m[k].seg = s, mv.m[k].dist = (int32_t)d;
        if (!mv.m[k].turn) face(k, q);
        else { int32_t a[3]; place_at(q, s, d, 1, 0, a); memcpy(mv.m[k].pos, a, sizeof a); }
        put(k);
        if (debug() && M.vblanks / 120 != (M.vblanks - (uint64_t)ticks) / 120)
            fprintf(stderr, "mover %d: VBlank %llu at %d, %d, %d, facing %d, tilt %d, segment %d%s\n", k + 1, (unsigned long long)M.vblanks,
                    mv.m[k].pos[0], mv.m[k].pos[1], mv.m[k].pos[2], mv.m[k].yaw, mv.m[k].pitch, mv.m[k].seg, mv.m[k].turn ? ", turning" : "");
    }
}
