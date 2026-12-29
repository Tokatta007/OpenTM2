/* Path movers of a mod arena (arena.ini's moverN lines, mod_arena.c; the level editor's request 13): a model that runs
 * along a list of points at a set speed, looping or back and forth, as trains and roller coasters.
 *
 * The model is a transform node (type 5) of arena.dmd with an object id 4120 + N - 1 (its hit boxes move with it, as a
 * set piece's part). A point is where the node's origin goes (model the train with its origin at its bottom middle);
 * the model's +y is its front, turned toward the way it goes (looking a little ahead on the path, so it turns smoothly
 * through corners) and tilted with the slope. A back-and-forth mover turns around in place at each end.
 *
 * With decomp request 141 (MOVERS.md) a mover is a scene object of its own that hits as Hong Kong's trains do, and its
 * roof (moverN_roof) is a moving surface cars ride; without it, the node moves in place (no hits, no riding). All whole numbers and the game's sine table, on the game's step, its state kept for rollback and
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
uint32_t port_sym(const char *name);
static void movers_step_one(int k, const MaMover *q, int ticks);
static void more_step(int k, const MaMover *q, int ticks);
enum { REST, GOING, ENDED, GONE };

enum { AHEAD = 256, TURN_TICKS = 90 };
#define COPIES 0x80DEF000u /* the movers' node copies: 256 bytes each (the top of rebase.py's area, which stops under it) */
#define COPY_BYTES 256u /* where it looks (units along the path), a turnaround's ticks (1.5 s) */
static struct {
    uint32_t node[MOD_ARENA_MOVERS];          /* 0: none in arena.dmd */
    uint32_t cs[MOD_ARENA_MOVERS];            /* its scene object (decomp request 141): 0 = the node moved in place */
    int16_t r[MOD_ARENA_MOVERS][9];           /* the node at rest */
    int32_t from[MOD_ARENA_MOVERS][3];        /* where the nodes above it put it */
    int8_t fine[MOD_ARENA_MOVERS];            /* its units: 2^fine a world unit */
    struct {
        int32_t seg, dist;                    /* segment (points seg..seg+1), 1/60 units along it */
        int8_t dir;                           /* +1 forward, -1 back (back and forth) */
        int16_t turn;                         /* a turnaround's ticks left */
        int16_t yaw, pitch;                   /* its facing (4096 a turn) */
        int32_t pos[3];
        int32_t move[3];                      /* this step's movement and turn (the riders', decomp request 141) */
        int16_t turned;
        /* (a mover with the lines since v1.1.38: MaMover.more) */
        uint8_t phase;                        /* REST at its first point, GOING, ENDED at its last, GONE */
        uint8_t moving, holding;              /* this step: on its way (it hits), or held over a car under it */
        uint8_t ready;                        /* a car on its roof sets it off (none was on it since its last round) */
        int32_t wait, hold;                   /* ticks left at a point; ticks held so far */
        int32_t gone_in;                      /* ticks since its _until event started */
        int32_t rounds;                       /* how many it has started (a mover it sets off follows) */
        int32_t followed;                     /* the rounds of the one it follows, seen */
        int32_t yaw256;                       /* its facing in 1/256 (a slow _turn) */
        int64_t rolled;                       /* how far it has rolled, 1/60 units, within its wheel's round */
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
        int64_t v = p->pt[(s + 1) % p->n][i] - p->pt[s][i];
        d += v * v;
    }
    int64_t l = isqrt(d);
    return l < 1 ? 1 : (int32_t)l;
}
/* the place `ahead` units on from segment s at dist (1/60 units), going dir; the path's ends hold (back and forth) or
 * wrap (a loop: the last point joins the first) */
static void place_at(const MaMover *p, int s, int64_t dist, int dir, int64_t ahead, int32_t out[3])
{
    const int loop = p->loop == MA_MOVER_LOOP;
    int segs = loop ? p->n : p->n - 1;
    dist += dir * ahead * 60;
    for (int guard = 0; guard < 256; guard++) {
        int32_t len = seg_len(p, s) * 60;
        if (dist >= 0 && dist <= len) break;
        if (dist > len) {
            if (s + 1 < segs) dist -= len, s++;
            else if (loop) dist -= len, s = 0;
            else { dist = len; break; }
        } else {
            if (s > 0) s--, dist += seg_len(p, s) * 60;
            else if (loop) s = segs - 1, dist += seg_len(p, s) * 60;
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
static int64_t roll_round(const MaMover *q) { int64_t r = (int64_t)q->roll * 376991 / 1000; return r > 0 ? r : 1; } /* its wheel's way round, 1/60 units */
/* the node put at pos, facing yaw (its +y), tilted by pitch: the drawing takes v to transpose(R) * v + T, so
 * R = R_rest * transpose(M), M = yaw about z, then pitch about the model's x */
static void put(int k)
{
    uint32_t node = mv.node[k];
    if (!node) return;
    const uint32_t cs = mv.cs[k];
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
    int32_t pos[3] = {mv.m[k].pos[0], mv.m[k].pos[1], mv.m[k].pos[2]};
    const MaMover *q;
    if (mod_arena_movers(&q) > k && q[k].more) { /* rolled about its axle, and its front where its model has it */
        const int32_t R = q[k].roll, a = R ? (int32_t)(mv.m[k].rolled * 4096 / roll_round(&q[k])) & 4095 : 0;
        const int32_t s = rsin(a), c = rcos(a), sf = rsin(-q[k].facing), cf = rcos(-q[k].facing);
        const int32_t rol[9] = {4096, 0, 0, 0, c, s, 0, -s, c}, front[9] = {cf, sf, 0, -sf, cf, 0, 0, 0, 4096};
        if (R) /* (about the axle: M * (axle - rolled axle) added to its place) */
            for (int i = 0; i < 3; i++) pos[i] += (int32_t)(((int64_t)m[i * 3 + 1] * -s + (int64_t)m[i * 3 + 2] * (4096 - c)) / 4096 * R / 4096);
        for (int w = 0; w < 2; w++) {
            const int32_t *by = w ? front : rol;
            int32_t o[9];
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) {
                    int64_t sum = 0;
                    for (int n = 0; n < 3; n++) sum += (int64_t)m[i * 3 + n] * by[n * 3 + j];
                    o[i * 3 + j] = (int32_t)(sum / 4096);
                }
            memcpy(m, o, sizeof m);
        }
        for (int i = 0; i < 3; i++) /* R_rest * transpose(M), again */
            for (int j = 0; j < 3; j++) {
                int64_t sum = 0;
                for (int n = 0; n < 3; n++) sum += (int64_t)mv.r[k][i * 3 + n] * m[j * 3 + n];
                r[i * 3 + j] = (int32_t)(sum / 4096);
            }
        /* gone: out of the hit tests and not drawn (the object's own copy of the node, or the node); standing: a wall, the
         * id of one (carContactResolve: 6000 and up); on its way: its own */
        const uint32_t flags = (cs ? COPIES + COPY_BYTES * (uint32_t)k : node) + 0x27;
        const uint8_t was = mem_r8(&M.cpu, flags);
        mem_w8(&M.cpu, flags, (uint8_t)(mv.m[k].phase == GONE ? was | 3 : was & ~3));
        if (cs) mem_w32(&M.cpu, cs + 0x118, (uint32_t)((mv.m[k].moving ? 4120 : 6120) + k)), mem_w32(&M.cpu, cs + 0xC, mv.m[k].phase == GONE ? 0 : 1);
    }
    if (cs) { /* a scene object: its matrix R (as the node's, drawn the same), its place the mover's */
        for (uint32_t i = 0; i < 3; i++)
            for (uint32_t j = 0; j < 3; j++) mem_w16(&M.cpu, cs + 0x80 + 2 * (3 * i + j), (uint16_t)(int16_t)r[3 * i + j]);
        mem_w16(&M.cpu, cs + 0xA0, (uint16_t)mv.m[k].pitch), mem_w16(&M.cpu, cs + 0xA2, 0), mem_w16(&M.cpu, cs + 0xA4, (uint16_t)mv.m[k].yaw);
        for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, cs + 0xA8 + 4 * i, (uint32_t)pos[i]);
        return;
    }
    for (uint32_t i = 0; i < 9; i++) mem_w16(&M.cpu, node + 4 + 2 * i, (uint16_t)(int16_t)r[i]);
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, node + 0x18 + 4 * i, (uint32_t)(own_units(k, pos[i]) - mv.from[k][i]));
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

/* ---- a mover with the lines since v1.1.38 (MaMover.more) ----
 * its facing: the way it goes (or as moverN_level has it), turned to at _turn's rate at most (ticks 0: at once) */
static void face_more(int k, const MaMover *q, int ticks)
{
    int32_t a[3], b[3];
    if (q->n < 2) { memcpy(a, q->pt[0], sizeof a), memcpy(b, a, sizeof b); }
    else place_at(q, mv.m[k].seg, mv.m[k].dist, mv.m[k].dir, 0, a), place_at(q, mv.m[k].seg, mv.m[k].dist, mv.m[k].dir, AHEAD, b);
    memcpy(mv.m[k].pos, a, sizeof a);
    if (q->level) { mv.m[k].yaw = (int16_t)q->level_yaw, mv.m[k].pitch = 0; return; }
    int64_t dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    if (dx || dy || dz) mv.m[k].pitch = (int16_t)iatan2(dz, isqrt(dx * dx + dy * dy));
    if (dx || dy) {
        int32_t to = iatan2(dx, dy) * 256, off = ((to - mv.m[k].yaw256 + 2048 * 256) & (4096 * 256 - 1)) - 2048 * 256, most = q->turn * ticks * 256 / 60;
        if (q->turn && ticks && abs(off) > most) to = mv.m[k].yaw256 + (off < 0 ? -most : most);
        mv.m[k].yaw256 = to & (4096 * 256 - 1);
    }
    mv.m[k].yaw = (int16_t)(mv.m[k].yaw256 / 256);
}
static int stretch_speed(int k, const MaMover *q) /* this stretch's: in the order gone over; the way back's left out: the way out's */
{
    int s = mv.m[k].seg, i = mv.m[k].dir > 0 ? s : 2 * (q->n - 1) - 1 - s;
    return i < q->speeds ? q->stretch[i] : s < q->speeds ? q->stretch[s] : q->speed;
}
/* a car on its roof (any wheel on mover k), or, below: a live one under it (its middle inside the roof's rectangle and a
 * car's half length, lower than the roof by up to `deep`) */
static int car_on(int k)
{
    int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)), ais = cars_ai_count();
    for (int i = 0; i < humans + ais; i++) {
        const int human = i < humans, c = human ? i : i - humans;
        const uint32_t rec = human ? HUMAN_REC(c) : AI_REC(c), w = rec + (human ? 0x5A4u : 0x5E4u) + 0x18u;
        if (mem_r8(&M.cpu, rec + (human ? 0x9Cu : 0x6Cu)) || (int32_t)mem_r32(&M.cpu, rec + (human ? 0x1F0u : 0x5A0u)) <= 0) continue; /* (wrecked) */
        for (uint32_t j = 0; j < 4; j++)
            if (mem_r8(&M.cpu, w + 0x48 * j + 8) && (int16_t)mem_r16(&M.cpu, w + 0x48 * j + 0xE) == k) return 1;
    }
    return 0;
}
static int car_under(int k, const MaMover *q, int32_t drop)
{
    if (q->roof[0] <= 0 || q->roof[1] <= 0) return 0;
    const int32_t sn = rsin(mv.m[k].yaw), cs = rcos(mv.m[k].yaw), top = mv.m[k].pos[2] + (q->roof[2] < 0 ? q->roof[2] : 0);
    int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)), ais = cars_ai_count();
    for (int i = 0; i < humans + ais; i++) {
        const int human = i < humans, c = human ? i : i - humans;
        const uint32_t rec = human ? HUMAN_REC(c) : AI_REC(c), pos = rec + (human ? 0x6FCu : 0x73Cu);
        if (mem_r8(&M.cpu, rec + (human ? 0x9Cu : 0x6Cu)) || (int32_t)mem_r32(&M.cpu, rec + (human ? 0x1F0u : 0x5A0u)) <= 0) continue;
        const int64_t dx = (int32_t)mem_r32(&M.cpu, pos) - mv.m[k].pos[0], dy = (int32_t)mem_r32(&M.cpu, pos + 4) - mv.m[k].pos[1];
        const int32_t z = (int32_t)mem_r32(&M.cpu, pos + 8);
        const int64_t across = (dx * cs - dy * sn) / 4096, along = (dx * sn + dy * cs) / 4096;
        if (llabs(across) < q->roof[0] / 2 + 60 && llabs(along) < q->roof[1] / 2 + 60 && z < top && z + 160 > top - drop) return 1;
    }
    return 0;
}
static void go(int k, const MaMover *q) /* its round starts */
{
    mv.m[k].phase = GOING, mv.m[k].wait = q->wait[0], mv.m[k].rounds++, mv.m[k].ready = 0;
    if (debug()) fprintf(stderr, "mover %d: starts, VBlank %llu\n", k + 1, (unsigned long long)M.vblanks);
}
static void more_step(int k, const MaMover *q, int ticks)
{
    const int by = q->trigger - 2, boss = by >= 0 && by < MOD_ARENA_MOVERS && by != k;
    mv.m[k].moving = 0, mv.m[k].holding = 0;
    if (q->until && mv.m[k].phase != GONE && mod_arena_event_started(q->until - 1)) {
        if (mv.m[k].gone_in >= q->until_ticks) {
            mv.m[k].phase = GONE;
            if (debug()) fprintf(stderr, "mover %d: gone, VBlank %llu\n", k + 1, (unsigned long long)M.vblanks);
        }
        mv.m[k].gone_in += ticks;
    }
    if (mv.m[k].phase == REST) {
        if (q->event && q->trigger == 0) { if (mod_arena_event_started(q->event - 1)) go(k, q); }
        else if (q->event && !mod_arena_event_started(q->event - 1)) ; /* (both: the trigger works once the event has started) */
        else if (q->trigger == 1) {
            const int on = car_on(k);
            if (on && mv.m[k].ready) go(k, q);
            else if (!on) mv.m[k].ready = 1;
        } else if (boss && mv.m[k].followed != mv.m[by].rounds) go(k, q);
        if (boss) mv.m[k].followed = mv.m[by].rounds;
        if (mv.m[k].phase == REST && q->roll) mv.m[k].rolled += roll_round(q) * q->roll_rest / 360 * ticks / 60;
    }
    if (mv.m[k].phase == GOING && q->n >= 2) {
        int held = boss && mv.m[by].holding;
        if (!held && q->level && !mv.m[k].wait) { /* coming down on a car: held, 5 seconds at most */
            const int s = mv.m[k].seg, d = q->pt[(s + 1) % q->n][2] - q->pt[s][2];
            const int32_t drop = (int32_t)((int64_t)stretch_speed(k, q) * ticks / 60) + 40;
            if ((mv.m[k].dir > 0 ? d : -d) < 0 && car_under(k, q, drop)) {
                if (mv.m[k].hold < 5 * 60) mv.m[k].hold += ticks, held = 1;
            } else mv.m[k].hold = 0;
        }
        mv.m[k].holding = (uint8_t)held;
        int32_t left = held ? 0 : ticks * 256; /* (1/256 ticks) */
        for (int guard = 0; left > 0 && guard < 256; guard++) {
            if (mv.m[k].wait > 0) {
                const int32_t w = mv.m[k].wait * 256 < left ? mv.m[k].wait * 256 : left;
                left -= w, mv.m[k].wait -= (w + 255) / 256;
                continue;
            }
            const int speed = stretch_speed(k, q);
            if (speed <= 0) break;
            const int64_t len = (int64_t)seg_len(q, mv.m[k].seg) * 60, rest = mv.m[k].dir > 0 ? len - mv.m[k].dist : mv.m[k].dist, step = (int64_t)speed * left / 256;
            mv.m[k].moving = 1;
            if (step < rest) { mv.m[k].dist += (int32_t)(mv.m[k].dir * step), mv.m[k].rolled += step; break; }
            left -= (int32_t)(rest * 256 / speed), mv.m[k].rolled += rest;
            /* at a point */
            int at = mv.m[k].dir > 0 ? mv.m[k].seg + 1 : mv.m[k].seg, over = 0;
            if (q->loop == MA_MOVER_LOOP) {
                if (at >= q->n) at = 0, over = 1;
                mv.m[k].seg = at, mv.m[k].dist = 0;
            } else if (mv.m[k].dir > 0 && at >= q->n - 1) {
                mv.m[k].seg = q->n - 2, mv.m[k].dist = seg_len(q, q->n - 2) * 60;
                if (q->loop == MA_MOVER_ONCE) {
                    mv.m[k].phase = q->hide ? GONE : ENDED;
                    if (debug()) fprintf(stderr, "mover %d: at its last point, VBlank %llu\n", k + 1, (unsigned long long)M.vblanks);
                    break;
                }
                mv.m[k].dir = -1;
            } else if (mv.m[k].dir > 0) mv.m[k].seg = at, mv.m[k].dist = 0;
            else if (at <= 0) mv.m[k].seg = 0, mv.m[k].dist = 0, mv.m[k].dir = 1, over = 1;
            else mv.m[k].seg = at - 1, mv.m[k].dist = seg_len(q, at - 1) * 60;
            if (over && q->trigger) { /* its round done: at rest until the next */
                mv.m[k].phase = REST, mv.m[k].wait = 0;
                if (debug()) fprintf(stderr, "mover %d: back, VBlank %llu\n", k + 1, (unsigned long long)M.vblanks);
                break;
            }
            mv.m[k].wait = q->wait[at];
        }
    }
    if (q->roll) mv.m[k].rolled = (mv.m[k].rolled % roll_round(q) + roll_round(q)) % roll_round(q);
    face_more(k, q, ticks);
    if (mv.m[k].phase == GONE) mv.m[k].moving = 0;
    put(k);
    if (debug() && M.vblanks / 60 != (M.vblanks - (uint64_t)ticks) / 60)
        fprintf(stderr, "mover %d: VBlank %llu at %d, %d, %d, facing %d, tilt %d, %s, stretch %d%s%s\n", k + 1, (unsigned long long)M.vblanks, mv.m[k].pos[0],
                mv.m[k].pos[1], mv.m[k].pos[2], mv.m[k].yaw, mv.m[k].pitch, mv.m[k].phase == REST ? "at rest" : mv.m[k].phase == GOING ? "going" : mv.m[k].phase == ENDED ? "ended" : "gone",
                mv.m[k].seg + 1, mv.m[k].wait ? ", waiting" : "", mv.m[k].holding ? ", held" : "");
}

void movers_forget(void) { memset(&mv, 0, sizeof mv); } /* arena.dmd read anew: its nodes come after */
/* A scene object of its own with a copy of the node (its children shared; no turn, no offset), the node itself hidden and
 * out of the hit tests; row: its copy's room (a mover's number, or after them a hitting spinner's, spinners.c) */
uint32_t movers_object(int row, uint32_t node, int fine, int id)
{
    const uint32_t n = mem_r8(&M.cpu, node + 0x26), copy = COPIES + COPY_BYTES * (uint32_t)row;
    if (!port_sym("portMovers") || fine || row < 0 || row >= MOD_ARENA_MOVERS || 40 + 4 * n > COPY_BYTES) {
        if (port_sym("portMovers")) fprintf(stderr, "mod arena: object %d: %s: moved in place, no hits\n", id, fine ? "not in world units" : "too many children");
        return 0;
    }
    for (uint32_t i = 0; i < 40 + 4 * n; i += 4) mem_w32(&M.cpu, copy + i, mem_r32(&M.cpu, node + i));
    static const int16_t one[9] = {4096, 0, 0, 0, 4096, 0, 0, 0, 4096};
    for (uint32_t i = 0; i < 9; i++) mem_w16(&M.cpu, copy + 4 + 2 * i, (uint16_t)one[i]);
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, copy + 0x18 + 4 * i, 0);
    mem_w8(&M.cpu, copy + 0x27, 0);
    mem_w8(&M.cpu, node + 0x27, mem_r8(&M.cpu, node + 0x27) | 3); /* (the original: out of the hit tests, hidden) */
    const uint32_t cs = guest_call(GA(0x800D1D64u), copy, 0, 0, 0); /* dbInitCsForAModel */
    if (cs) {
        mem_w32(&M.cpu, cs + 0x118, (uint32_t)id);
        if (!mem_r32(&M.cpu, cs + 0xC)) mem_w32(&M.cpu, cs + 0xC, 1); /* (0 takes it out of the hit pass) */
    }
    if (debug()) fprintf(stderr, "mod arena: object %d: scene object %08X, its node copied to %08X (%u children)\n", id, cs, copy, n);
    return cs;
}
/* worldLoadObject's node 4120 + k (set_pieces.c ma_WorldLoadObject): place = where the nodes above it put it */
void movers_node(int k, uint32_t node, const int32_t place[3], int fine)
{
    if (k < 0 || k >= MOD_ARENA_MOVERS) return;
    mv.node[k] = node, mv.fine[k] = (int8_t)fine;
    if (debug()) fprintf(stderr, "mover %d: node %08X, placed at %d, %d, %d, 2^%d of its units a world unit\n", k + 1, node, place[0], place[1], place[2], fine);
    for (uint32_t i = 0; i < 9; i++) mv.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) mv.from[k][i] = own_units(k, place[i]) - (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
    /* Its own scene object, as Hong Kong's trains (decomp request 141, MOVERS.md 3): a hit on anything inside the level
     * model reports the level's root object, so a mover hits as one only as an object of its own. The object gets a copy
     * of the node (its children shared; no turn, no offset: the object's place is the mover's), the node itself hidden
     * and out of the hit tests. In world units only (a node under a scale node of another shift: moved in place). */
    mv.cs[k] = movers_object(k, node, fine, 4120 + k);
}
/* Riding and hits (decomp request 141, MOVERS.md): the game's portMovers table (40 bytes a mover: pos, heading, move,
 * turn, obj, damage, on, regen) and portMoverCount, and mover k's roof as surface terrainSurfaceCount - (k + 1), a
 * rectangle as a Hong Kong train's (trackVehicleSurfaceSet): corner (x, y), turned by its heading, width across and
 * length along the path, its two ends' heights from the tilt. Written each step from the movers' own state. */
#define SURFACE_COUNT GA(0x80180ACCu) /* terrainSurfaceCount */
static void roof(int k, const MaMover *q, uint32_t rec)
{
    int32_t sn = rsin(mv.m[k].yaw), cs = rcos(mv.m[k].yaw), w = q->roof[0], l = q->roof[1];
    int32_t x = mv.m[k].pos[0], y = mv.m[k].pos[1], z = mv.m[k].pos[2] + q->roof[2], h0 = z, h2 = z;
    if (w <= 0 || l <= 0 || !mv.node[k] || mv.m[k].phase == GONE) { x = y = 0x5DC0; w = l = 0; } /* (none: far away, as a destroyed train's) */
    else {
        /* the corner at (-w/2, -l/2) along the mover: world = (cs * u + sn * v, -sn * u + cs * v) */
        x += (cs * (-w / 2) + sn * (-l / 2)) / 4096, y += (-sn * (-w / 2) + cs * (-l / 2)) / 4096;
        int32_t cp = rcos(mv.m[k].pitch), dz = cp ? (int32_t)((int64_t)(l / 2) * rsin(mv.m[k].pitch) / cp) : 0;
        h0 = z - dz, h2 = z + dz; /* (the rear end at v = 0, the front at v = l) */
    }
    mem_w8(&M.cpu, rec + 0, 0), mem_w8(&M.cpu, rec + 1, 0), mem_w16(&M.cpu, rec + 2, 0);
    mem_w16(&M.cpu, rec + 4, (uint16_t)w), mem_w16(&M.cpu, rec + 6, (uint16_t)l);
    mem_w16(&M.cpu, rec + 8, (uint16_t)sn), mem_w16(&M.cpu, rec + 0xA, (uint16_t)cs);
    mem_w16(&M.cpu, rec + 0xC, (uint16_t)h0), mem_w16(&M.cpu, rec + 0xE, (uint16_t)h0);
    mem_w16(&M.cpu, rec + 0x10, (uint16_t)h2), mem_w16(&M.cpu, rec + 0x12, (uint16_t)h2);
    mem_w32(&M.cpu, rec + 0x14, (uint32_t)x), mem_w32(&M.cpu, rec + 0x18, (uint32_t)y);
}
void movers_publish(void)
{
    static uint32_t table = 1, count;
    if (table == 1) table = port_sym("portMovers"), count = port_sym("portMoverCount");
    if (!table || !count) return; /* (a decomp without request 141) */
    const MaMover *p;
    int n = mod_arena_mover_roofs() ? mod_arena_movers(&p) : 0;
    if (n > MOD_ARENA_MOVERS) n = MOD_ARENA_MOVERS;
    const int spin = mod_arena_mover_roofs() ? mod_arena_spinner_hits() : 0; /* (their rows after the movers': spinners.c) */
    if ((int)mem_r32(&M.cpu, count) != n + spin) mem_w32(&M.cpu, count, (uint32_t)(n + spin));
    if (!n && !spin) return;
    uint32_t surfaces = GA(0x801B0418u) /* worldSurfaces (moved to port memory by request 140) */, total = mem_r32(&M.cpu, SURFACE_COUNT);
    for (int k = 0; k < n; k++) {
        uint32_t r = table + 40u * (uint32_t)k;
        for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, r + 4 * i, (uint32_t)mv.m[k].pos[i]), mem_w32(&M.cpu, r + 0x10 + 4 * i, (uint32_t)mv.m[k].move[i]);
        mem_w32(&M.cpu, r + 0xC, (uint32_t)mv.m[k].yaw), mem_w32(&M.cpu, r + 0x1C, (uint32_t)(int32_t)mv.m[k].turned);
        mem_w32(&M.cpu, r + 0x20, mv.cs[k]); /* (its object: a car's contact with it, 0 none) */
        mem_w8(&M.cpu, r + 0x24, (uint8_t)p[k].damage), mem_w8(&M.cpu, r + 0x25, !p[k].more || mv.m[k].moving), mem_w8(&M.cpu, r + 0x26, (uint8_t)p[k].regen), mem_w8(&M.cpu, r + 0x27, 0);
        roof(k, &p[k], surfaces + 28u * (total - 1u - (uint32_t)k));
    }
    if (spin) {
        for (int k = n; k < n + spin; k++) {
            const uint32_t s = surfaces + 28u * (total - 1u - (uint32_t)k);
            for (uint32_t i = 0; i < 28; i += 4) mem_w32(&M.cpu, s + i, 0);
            mem_w32(&M.cpu, s + 0x14, 0x5DC0), mem_w32(&M.cpu, s + 0x18, 0x5DC0);
        }
        spinners_hit_rows(table, n);
    }
    if (debug() && M.vblanks / 120 != (M.vblanks - 1) / 120) { /* (tests: player 1's wheels on a mover) */
        uint32_t w = HUMAN_REC(0) + 0x5A4u + 0x18u, z = HUMAN_REC(0) + 0x6FCu;
        fprintf(stderr, "movers: VBlank %llu, player 1 at %d, %d, %d, its wheels on movers %d%d%d%d (mover %d), health %d\n", (unsigned long long)M.vblanks,
                (int32_t)mem_r32(&M.cpu, z), (int32_t)mem_r32(&M.cpu, z + 4), (int32_t)mem_r32(&M.cpu, z + 8), mem_r8(&M.cpu, w + 8),
                mem_r8(&M.cpu, w + 0x48 + 8), mem_r8(&M.cpu, w + 0x90 + 8), mem_r8(&M.cpu, w + 0xD8 + 8), (int16_t)mem_r16(&M.cpu, w + 0xE) + 1, (int32_t)mem_r32(&M.cpu, HUMAN_REC(0) + 0x1F0u));
    }
}
void movers_reset(void) /* each loading of the arena: at its first point, going forward */
{
    const MaMover *p;
    int n = mod_arena_movers(&p);
    memset(mv.m, 0, sizeof mv.m);
    for (int k = 0; k < n && k < MOD_ARENA_MOVERS; k++) {
        mv.m[k].dir = 1;
        if (p[k].more) {
            mv.m[k].phase = p[k].event || p[k].trigger ? REST : GOING, mv.m[k].wait = p[k].wait[0], mv.m[k].ready = 1;
            if (p[k].n) face_more(k, &p[k], 0), put(k);
        } else if (p[k].n >= 2) face(k, &p[k]), put(k);
    }
    movers_publish();
}
void movers_step(void) /* each step of a battle */
{
    const MaMover *p;
    int n = mod_arena_movers(&p);
    if (!n) { movers_publish(); return; } /* (none: the count 0) */
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    for (int k = 0; k < n && k < MOD_ARENA_MOVERS; k++) {
        const MaMover *q = &p[k];
        int32_t was[3] = {mv.m[k].pos[0], mv.m[k].pos[1], mv.m[k].pos[2]};
        int16_t was_yaw = mv.m[k].yaw;
        memset(mv.m[k].move, 0, sizeof mv.m[k].move), mv.m[k].turned = 0;
        if (q->n < (q->more ? 1 : 2) || !mv.node[k]) continue;
        if (q->more) more_step(k, q, ticks);
        else movers_step_one(k, q, ticks);
        for (int i = 0; i < 3; i++) mv.m[k].move[i] = mv.m[k].pos[i] - was[i];
        mv.m[k].turned = (int16_t)((((mv.m[k].yaw - was_yaw) + 2048) & 4095) - 2048);
    }
    movers_publish();
}
static void movers_step_one(int k, const MaMover *q, int ticks)
{
    {
        if (mv.m[k].turn > 0) { /* turning round in place */
            int left = mv.m[k].turn -= (int16_t)ticks;
            if (left <= 0) mv.m[k].turn = 0, face(k, q);
            else mv.m[k].yaw = (int16_t)((mv.m[k].yaw + 2048 * ticks / TURN_TICKS) & 4095);
            put(k);
            return;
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
