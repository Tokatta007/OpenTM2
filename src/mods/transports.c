/* Transports of a mod arena (arena.ini's transportN lines, mod_arena.c; the level editor's request 22, TM4's Neon City
 * hover craft): a craft no one drives flies a path; a car in its pickup spot as it comes over is lifted up to it in a
 * beam, carried along, and let go over the drop-off.
 *
 * - The path is a mover's (movers.c): points the craft's middle flies through at `speed` units a second, a loop or back
 *   and forth. It turns to face its way, smoothly.
 * - Pickup: while the craft is over its pickup spot (its middle within the spot's radius, seen from above) and carries
 *   no car, the car nearest the spot's middle that is in it (within its radius and 400 of its height, on its wheels or
 *   not) is taken: drawn up to `beam` under the craft and carried. One car at a time; any car, computer cars too.
 * - Drop-off: over its drop-off spot it lets go where it is nearest the spot's middle (the car falls, no damage); also
 *   if the car is wrecked, or after 60 s.
 *   A car let go isn't taken again until the craft has left the pickup spot.
 * - It can't be hurt.
 *
 * The model: arena.dmd's transform node 4180 + N - 1 (type 5), its origin the craft's middle, its +y its front; out of
 * the hit tests. Without one the port draws a craft. The beam is drawn as the cranes' (hud_styles.c energy_beam).
 *
 * A carried car flies as a crane's held car (crane.c, jump_pads.c: its wheels in the air, a fall speed each step to the
 * height wanted). All whole numbers and the game's sine table, on the game's step, the state kept for rollback and
 * replays: every machine has the same. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);
void jump_pads_cancel(int key);

enum { AHEAD = 256 };                      /* where it looks along its path (units) */
enum { TURN = 2048 / 60 };                 /* its turn: at most half a turn a second */
enum { RISE = 700 };                       /* a car drawn up: units a second */
enum { HOLD_MAX = 60 * 60 };               /* the longest it carries a car (ticks) */
#define KEYS (CARS_HUMANS_MAX + CARS_MAX)
static struct {
    struct {
        int32_t seg, dist;                 /* segment (points seg..seg+1), 1/60 units along it */
        int8_t dir;                        /* +1 forward, -1 back (back and forth) */
        int8_t held;                       /* the car carried: key + 1, 0 none */
        int8_t away;                       /* 1: has left the pickup spot since it last let go (it may take one) */
        int8_t pad;
        int16_t yaw;                       /* its facing (4096 a turn) */
        int16_t turned;                    /* this step's turn: the carried car turns with it */
        int32_t pos[3];
        int32_t lift;                      /* the carried car's roof: where it is drawn up to now */
        int32_t held_t;                    /* ticks it has carried it */
        int32_t near;                      /* over the drop-off: its distance from the middle last step (0: not over) */
    } t[MOD_ARENA_TRANSPORTS];
    int8_t dropped[KEYS];                  /* a car let go, falling: transport + 1 */
} tr;
static struct {
    uint32_t node[MOD_ARENA_TRANSPORTS];   /* 0: none in arena.dmd */
    int16_t r[MOD_ARENA_TRANSPORTS][9];    /* the node at rest */
    int32_t from[MOD_ARENA_TRANSPORTS][3]; /* where the nodes above it put it */
    int8_t fine[MOD_ARENA_TRANSPORTS];     /* its units: 2^fine a world unit */
} nd;
void transports_keep(void) { killcam_keep(&tr, sizeof tr); } /* (rollback, replays, the kill cam) */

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
/* the angle whose sine goes with x and cosine with y (4096 a turn), whole numbers (movers.c's) */
static int iatan2(int64_t x, int64_t y)
{
    static const int16_t at[33] = {0, 20, 41, 61, 81, 101, 121, 141, 160, 179, 198, 217, 235, 253, 270, 287, 304, 320,
                                   336, 351, 366, 380, 394, 407, 420, 433, 445, 457, 469, 480, 491, 501, 512};
    if (!x && !y) return 0;
    int64_t ax = llabs(x), ay = llabs(y);
    int swap = ax > ay;
    int64_t lo = swap ? ay : ax, hi = swap ? ax : ay, q = lo * 32 * 256 / hi;
    int i = (int)(q >> 8), f = (int)(q & 255);
    int a = i >= 32 ? 512 : at[i] + (at[i + 1] - at[i]) * f / 256;
    if (swap) a = 1024 - a;
    if (y < 0) a = 2048 - a;
    if (x < 0) a = -a;
    return a & 4095;
}
static int32_t seg_len(const MaMover *p, int s)
{
    int64_t d = 0;
    for (int i = 0; i < 3; i++) {
        int64_t v = p->pt[(s + 1) % p->n][i] - p->pt[s][i];
        d += v * v;
    }
    int64_t l = isqrt(d);
    return l < 1 ? 1 : (int32_t)l;
}
/* the place `ahead` units on from segment s at dist (1/60 units), going dir (movers.c's place_at) */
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
static const MaTransport *transports(int *n)
{
    const MaTransport *p;
    *n = mod_arena_transports(&p);
    if (*n > MOD_ARENA_TRANSPORTS) *n = MOD_ARENA_TRANSPORTS;
    return p;
}

/* ---- the model ---- */
static int32_t own_units(int k, int32_t world) { return nd.fine[k] >= 0 ? world * (1 << nd.fine[k]) : world / (1 << -nd.fine[k]); }
void transports_forget(void) { memset(&nd, 0, sizeof nd); } /* arena.dmd read anew: its nodes come after */
void transports_node(int k, uint32_t node, const int32_t place[3], int fine) /* (set_pieces.c ma_WorldLoadObject: 4180..) */
{
    if (k < 0 || k >= MOD_ARENA_TRANSPORTS) return;
    nd.node[k] = node, nd.fine[k] = (int8_t)fine;
    for (uint32_t i = 0; i < 9; i++) nd.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) nd.from[k][i] = own_units(k, place[i]) - (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
    mem_w8(&M.cpu, node + 0x27, mem_r8(&M.cpu, node + 0x27) | 1); /* (out of the hit tests) */
    if (debug()) fprintf(stderr, "transport %d: node %08X at %d, %d, %d\n", k + 1, node, place[0], place[1], place[2]);
}
/* the node at the craft's place, turned by its yaw about the up axis (as movers.c's put: R = R_rest * transpose(yaw)) */
static void put(int k)
{
    uint32_t node = nd.node[k];
    if (!node) return;
    int32_t sy = rsin(tr.t[k].yaw), cy = rcos(tr.t[k].yaw);
    const int32_t m[9] = {cy, sy, 0, -sy, cy, 0, 0, 0, 4096};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            int64_t v = 0;
            for (int q = 0; q < 3; q++) v += (int64_t)nd.r[k][i * 3 + q] * m[j * 3 + q];
            mem_w16(&M.cpu, node + 4 + 2 * (uint32_t)(i * 3 + j), (uint16_t)(int16_t)(v / 4096));
        }
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, node + 0x18 + 4 * i, (uint32_t)(own_units(k, tr.t[k].pos[i]) - nd.from[k][i]));
}

/* ---- the cars ---- */
static uint32_t rec_of(int key) { return key < CARS_HUMANS_MAX ? HUMAN_REC(key) : AI_REC(key - CARS_HUMANS_MAX); }
static int is_human(int key) { return key < CARS_HUMANS_MAX; }
static uint32_t pos_of(int key) { return rec_of(key) + (is_human(key) ? 0x6FCu : 0x73Cu); }
static int alive(int key)
{
    uint32_t rec = rec_of(key);
    return !mem_r8(&M.cpu, rec + (is_human(key) ? 0x9Cu : 0x6Cu)) && (int32_t)mem_r32(&M.cpu, rec + (is_human(key) ? 0x1F0u : 0x5A0u)) > 0;
}
static int roof_of(int key) { return (int16_t)mem_r16(&M.cpu, rec_of(key) + (is_human(key) ? 0x14Cu : 0x4FCu) + 0x46u); }
static int over(const int spot[4], const int32_t at[3])
{
    int64_t dx = at[0] - spot[0], dy = at[1] - spot[1];
    return spot[3] && dx * dx + dy * dy <= (int64_t)spot[3] * spot[3];
}
static void let_go(int k, const char *why)
{
    int key = tr.t[k].held - 1;
    tr.t[k].held = 0, tr.t[k].held_t = 0, tr.t[k].away = 0, tr.t[k].near = 0;
    if (key < 0 || key >= KEYS) return;
    tr.dropped[key] = (int8_t)(k + 1);
    if (debug()) fprintf(stderr, "transport %d: car %d let go (%s) at %d, %d, %d, VBlank %llu\n", k + 1, key, why, (int32_t)mem_r32(&M.cpu, pos_of(key)),
                         (int32_t)mem_r32(&M.cpu, pos_of(key) + 4), (int32_t)mem_r32(&M.cpu, pos_of(key) + 8), (unsigned long long)M.vblanks);
}
int transports_carrying(int key) /* the transport carrying car key, -1 none (crane.c: not taken by a magnet too) */
{
    int n;
    transports(&n);
    for (int k = 0; k < n; k++) if (tr.t[k].held == key + 1) return k;
    return -1;
}

/* ---- each step ---- */
static void face(int k, const MaMover *p, int ticks, int snap)
{
    int32_t a[3], b[3];
    place_at(p, tr.t[k].seg, tr.t[k].dist, tr.t[k].dir, 0, a);
    place_at(p, tr.t[k].seg, tr.t[k].dist, tr.t[k].dir, AHEAD, b);
    int64_t dx = b[0] - a[0], dy = b[1] - a[1];
    int16_t was = tr.t[k].yaw;
    if (dx || dy) {
        int want = iatan2(dx, dy), d = ((want - tr.t[k].yaw + 2048) & 4095) - 2048, most = TURN * ticks;
        if (snap) tr.t[k].yaw = (int16_t)want;
        else tr.t[k].yaw = (int16_t)((tr.t[k].yaw + (d > most ? most : d < -most ? -most : d)) & 4095);
    }
    tr.t[k].turned = (int16_t)((((tr.t[k].yaw - was) + 2048) & 4095) - 2048);
    memcpy(tr.t[k].pos, a, sizeof a);
}
void transports_reset(void) /* each loading of the arena, each round: at its first point, going forward */
{
    int n;
    const MaTransport *p = transports(&n);
    memset(&tr, 0, sizeof tr);
    for (int k = 0; k < n; k++) {
        tr.t[k].dir = 1, tr.t[k].away = 1;
        if (p[k].path.n >= 2) face(k, &p[k].path, 1, 1), put(k);
    }
}
void transports_step(void) /* each step of a battle (set_pieces.c) */
{
    int n;
    const MaTransport *p = transports(&n);
    if (!n) return;
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)), ais = cars_ai_count();
    if (humans > CARS_HUMANS_MAX) humans = CARS_HUMANS_MAX;
    for (int k = 0; k < n; k++) {
        const MaTransport *q = &p[k];
        const MaMover *path = &q->path;
        if (path->n < 2) continue;
        /* along the path (movers.c's step, a back-and-forth one turning as it goes) */
        int segs = path->loop ? path->n : path->n - 1;
        int64_t d = tr.t[k].dist + tr.t[k].dir * (int64_t)path->speed * ticks;
        int32_t s = tr.t[k].seg;
        for (int guard = 0; guard < 256; guard++) {
            int32_t len = seg_len(path, s) * 60;
            if (d >= 0 && d <= len) break;
            if (d > len) {
                if (s + 1 < segs) d -= len, s++;
                else if (path->loop) d -= len, s = 0;
                else { d = len; tr.t[k].dir = -1; break; }
            } else {
                if (s > 0) s--, d += seg_len(path, s) * 60;
                else if (path->loop) s = segs - 1, d += seg_len(path, s) * 60;
                else { d = 0; tr.t[k].dir = 1; break; }
            }
        }
        tr.t[k].seg = s, tr.t[k].dist = (int32_t)d;
        face(k, path, ticks, 0);
        put(k);
        /* its car: let go over the drop-off (or wrecked, or held too long); else one taken over the pickup */
        if (!over(q->pickup, tr.t[k].pos)) tr.t[k].away = 1;
        if (tr.t[k].held) {
            int key = tr.t[k].held - 1;
            tr.t[k].held_t += ticks;
            if (!alive(key)) let_go(k, "wrecked");
            else if (over(q->dropoff, tr.t[k].pos)) { /* (let go nearest the middle: as it starts to move away) */
                int64_t dx = tr.t[k].pos[0] - q->dropoff[0], dy = tr.t[k].pos[1] - q->dropoff[1];
                int32_t dd = (int32_t)isqrt(dx * dx + dy * dy) + 1;
                if (tr.t[k].near && dd > tr.t[k].near) let_go(k, "the drop-off");
                else tr.t[k].near = dd;
            }
            else if (tr.t[k].near) let_go(k, "the drop-off"); /* (a fast craft or a small spot: over it one step only) */
            else if (tr.t[k].held_t > HOLD_MAX) let_go(k, "held long enough");
        } else if (tr.t[k].away && over(q->pickup, tr.t[k].pos)) {
            int best = -1;
            int64_t best_d = 0;
            for (int i = 0; i < humans + ais; i++) {
                int key = i < humans ? i : CARS_HUMANS_MAX + (i - humans);
                if (!alive(key)) continue;
                int taken = 0;
                for (int j = 0; j < n; j++) taken |= tr.t[j].held == key + 1;
                if (taken) continue;
                uint32_t pos = pos_of(key);
                int64_t dx = (int32_t)mem_r32(&M.cpu, pos) - q->pickup[0], dy = (int32_t)mem_r32(&M.cpu, pos + 4) - q->pickup[1];
                if (dx * dx + dy * dy > (int64_t)q->pickup[3] * q->pickup[3] || abs((int32_t)mem_r32(&M.cpu, pos + 8) - q->pickup[2]) > 400) continue;
                if (best < 0 || dx * dx + dy * dy < best_d) best = key, best_d = dx * dx + dy * dy;
            }
            if (best >= 0) {
                crane_let_go_of(best); /* (one on a magnet: let go first) */
                tr.t[k].held = (int8_t)(best + 1), tr.t[k].held_t = 0, tr.t[k].away = 0;
                tr.t[k].lift = (int32_t)mem_r32(&M.cpu, pos_of(best) + 8) + roof_of(best);
                tr.dropped[best] = 0;
                jump_pads_cancel(best);
                if (debug()) fprintf(stderr, "transport %d: car %d picked up at %d, %d, %d, VBlank %llu\n", k + 1, best, tr.t[k].pos[0], tr.t[k].pos[1], tr.t[k].pos[2], (unsigned long long)M.vblanks);
            }
        }
        if (tr.t[k].held) { /* drawn up toward its place under the craft (it follows the craft down too) */
            int32_t want = tr.t[k].pos[2] - q->beam, step = RISE * ticks / 60;
            tr.t[k].lift = tr.t[k].lift + step < want ? tr.t[k].lift + step : want;
        }
        if (debug() && M.vblanks / 120 != (M.vblanks - (uint64_t)ticks) / 120)
            fprintf(stderr, "transport %d: VBlank %llu at %d, %d, %d, facing %d, segment %d, carrying %d (at %d, %d)\n", k + 1, (unsigned long long)M.vblanks,
                    tr.t[k].pos[0], tr.t[k].pos[1], tr.t[k].pos[2], tr.t[k].yaw, tr.t[k].seg, tr.t[k].held - 1,
                    tr.t[k].held ? (int32_t)mem_r32(&M.cpu, pos_of(tr.t[k].held - 1)) : 0, tr.t[k].held ? (int32_t)mem_r32(&M.cpu, pos_of(tr.t[k].held - 1) + 4) : 0);
    }
}

/* the wheels: struct TM2CarWheels + 0x18, 0x48 each (jump_pads.c) */
#define WHEEL(i) (wheels + 0x48u * (uint32_t)(i))
#define W_ON 0u
#define W_AIR 1u
#define W_HELD 3u
#define W_SURFACE 0x0Au
#define W_NEXT 0x0Cu
#define W_BOUNCE 0x12u
#define W_FALL 0x14u
#define W_LEVEL 0x16u
#define W_Z 0x44u

/* before a car's tick (humanCarTick, aiCarDrive), as crane.c's: a carried car hangs under its craft */
void transports_tick(uint32_t rec, int human, int key)
{
    int n;
    const MaTransport *q = transports(&n);
    if (!n || key < 0 || key >= KEYS) return;
    CPU *c = &M.cpu;
    const uint32_t wheels = rec + (human ? 0x5A4u : 0x5E4u) + 0x18u, motion = rec + (human ? 0x6DCu : 0x71Cu), pos = motion + 0x20u;
    int k = -1;
    for (int i = 0; i < n && k < 0; i++) if (tr.t[i].held == key + 1) k = i;
    if (k < 0) {
        if (!tr.dropped[key]) return;
        int air = 0;
        for (int i = 0; i < 4; i++) air += mem_r8(c, WHEEL(i) + W_AIR) != 0;
        if (air) return;
        tr.dropped[key] = 0; /* (landed) */
        if (!human && !mem_r8(c, rec + 0x83u)) guest_call(GA(0x800E9578u), rec, 0, 0, 0); /* aiReplanRoute: on from here */
        return;
    }
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0);
    if (ticks < 1) return;
    int32_t x = (int32_t)mem_r32(c, pos), y = (int32_t)mem_r32(c, pos + 4);
    if (tr.t[k].held_t < 20) x += (tr.t[k].pos[0] - x) / 3, y += (tr.t[k].pos[1] - y) / 3; /* (in under the craft over a few steps) */
    else x = tr.t[k].pos[0], y = tr.t[k].pos[1];                                             /* (then right under it) */
    mem_w32(c, pos, (uint32_t)x), mem_w32(c, pos + 4, (uint32_t)y);
    if (tr.t[k].turned) { /* turned with the craft */
        uint32_t yaw = (mem_r32(c, motion + 0x34u) + (uint32_t)(int32_t)tr.t[k].turned) & 4095u;
        mem_w32(c, motion + 0x34u, yaw), mem_w32(c, motion + 0x40u, yaw);
    }
    for (int i = 0; i < 3; i++) mem_w16(c, motion + 0x08u + 2u * (uint32_t)i, 0), mem_w16(c, motion + 0x10u + 2u * (uint32_t)i, 0);
    mem_w32(c, motion + 0xE8u, 0);
    const int32_t want = tr.t[k].lift - roof_of(key);
    int32_t mean = 0;
    for (int i = 0; i < 4; i++) mean += (int16_t)mem_r16(c, WHEEL(i) + W_LEVEL);
    mean /= 4;
    for (int i = 0; i < 4; i++) {
        uint32_t w = WHEEL(i);
        if (!mem_r8(c, w + W_ON) || !mem_r8(c, w + W_AIR)) { /* (off the ground, as a jump pad throws it) */
            mem_w16(c, w + W_LEVEL, (uint16_t)(mem_r32(c, w + W_Z) + 1));
            mem_w16(c, w + W_NEXT, mem_r16(c, w + W_SURFACE));
        }
        int32_t d = want - mean + (mean - (int16_t)mem_r16(c, w + W_LEVEL)) / 4;
        int32_t fall = (abs(d) * 32 + ticks - 1) / ticks;
        if (fall > 32000) fall = 32000;
        mem_w8(c, w + W_ON, 1), mem_w8(c, w + W_AIR, 1), mem_w8(c, w + W_HELD, 1);
        mem_w16(c, w + W_BOUNCE, 0);
        mem_w16(c, w + W_FALL, (uint16_t)(d < 0 ? -fall : fall));
    }
}

void transports_after(uint32_t rec, int human, int key)
{
    int n;
    transports(&n);
    if (!n || key < 0 || key >= KEYS) return;
    for (int k = 0; k < n; k++)
        if (tr.t[k].held == key + 1 && tr.t[k].held_t >= 20) {
            const uint32_t pos = rec + (human ? 0x6FCu : 0x73Cu);
            mem_w32(&M.cpu, pos, (uint32_t)tr.t[k].pos[0]), mem_w32(&M.cpu, pos + 4, (uint32_t)tr.t[k].pos[1]);
        }
}

/* ---- the drawing (hud_styles.c) ---- */
int transports_draw(int k, int32_t craft[3], int *yaw, int32_t car_top[3], int *has_model)
{
    int n;
    const MaTransport *q = transports(&n);
    if (k < 0 || k >= n || q[k].path.n < 2) return 0;
    memcpy(craft, tr.t[k].pos, sizeof tr.t[k].pos);
    *yaw = tr.t[k].yaw, *has_model = nd.node[k] != 0;
    car_top[0] = car_top[1] = car_top[2] = 0;
    if (!tr.t[k].held) return 1;
    uint32_t pos = pos_of(tr.t[k].held - 1);
    car_top[0] = (int32_t)mem_r32(&M.cpu, pos), car_top[1] = (int32_t)mem_r32(&M.cpu, pos + 4);
    car_top[2] = (int32_t)mem_r32(&M.cpu, pos + 8) + roof_of(tr.t[k].held - 1);
    return 2;
}
