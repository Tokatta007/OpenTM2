/* Jump pads of a mod arena (arena.ini's jumpN lines, mod_arena.c): a car driving onto one is thrown, by the match's own
 * steps, humans and computer cars alike.
 *
 * - "to" (gentle): the car goes to one exact spot, along an arc that tops H above the higher of the two ends. Its way is
 *   corrected toward the spot each step, so a hit in the air (or its own driving) moves it about, and it still gets there.
 * - "push" (strong): a speed, x y z, added to what the car has. It flies on from there, so where it lands depends on how it
 *   came in; what is left of the push when it lands runs out over a few steps.
 *
 * - "speed": along the ground at the speed given (x y), whichever way the car came on. The car keeps its wheels, its steering
 *   and its own speed; each step moves it on along the pad's way by what its own driving lacks of the pad's speed, so it
 *   stays flat and can turn or slide. Full for SPEED_FULL ticks, then less and less, down to the car's own speed.
 *
 * A car in the air is, to the game, four wheels in the air (car_wheels.c: touch, a fall speed, a level each). A flight
 * gives every wheel the fall speed that takes it to the arc's height each step, before the car's own tick, and moves the
 * car's place sideways; the game does the rest: the way over ledges and ramps, the landing (the wheels' own test), walls,
 * hits, the drawing. Heights and speeds are whole numbers in 1/256 units, so every machine has the same. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);

enum { GRAVITY = 85 };        /* 1/256 units a tick (1/60 s), each tick: a third of a unit, about the game's own hop */
enum { FALL_MOST = 45 * 256 }; /* the fastest a pushed car falls, a tick */
enum { HOLD = 120 };          /* ticks past its time a gentle flight waits for the ground, then the game's own fall */
enum { SPEED_FULL = 45, SPEED_EASE = 105 }; /* ticks */
enum { SPEED_ACROSS = 60 }; /* a speed pad's size across its way, % of its width (along it) */
enum { F_NONE, F_AIR, F_SLIDE, F_SPEED };
static struct {
    uint8_t state, pad; /* F_*, its pad */
    int32_t t, end;     /* ticks flown; a gentle flight's time */
    int32_t z0, vz;     /* its start height; its first upward speed, 1/256 a tick */
    int32_t px, py;     /* a push, 1/256 a tick (a speed pad: its whole speed) */
    int32_t x, y;       /* a speed pad: where the last step put the car (from there, its own driving) */
} fly[CARS_HUMANS_MAX + CARS_MAX];

void jump_pads_keep(void) { killcam_keep(fly, sizeof fly); } /* (rollback, replays, the kill cam) */
void jump_pads_round(void) { memset(fly, 0, sizeof fly); }
enum { THROWN = 0xFF }; /* (a flight's pad: none, a throw: map_weapons.c's, as a push pad's) */
void jump_pads_throw(int key, int px, int py, int vz) /* units a second */
{
    if (key < 0 || key >= CARS_HUMANS_MAX + CARS_MAX) return;
    memset(&fly[key], 0, sizeof fly[key]);
    fly[key].state = F_AIR, fly[key].pad = THROWN, fly[key].z0 = -1; /* (its height at its next tick) */
    fly[key].px = px * 256 / 60, fly[key].py = py * 256 / 60, fly[key].vz = vz * 256 / 60;
}
void jump_pads_cancel(int key) /* (a crane took the car: crane.c) */
{
    if (key >= 0 && key < CARS_HUMANS_MAX + CARS_MAX) memset(&fly[key], 0, sizeof fly[key]);
}

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}
static int32_t root(int64_t v)
{
    int64_t r = 0, bit = (int64_t)1 << 62;
    if (v <= 0) return 0;
    while (bit > v) bit >>= 2;
    for (; bit; bit >>= 2) {
        if (v >= r + bit) v -= r + bit, r = (r >> 1) + bit;
        else r >>= 1;
    }
    return (int32_t)r;
}

/* the wheels: struct TM2CarWheels + 0x18, 0x48 each */
#define WHEEL(i) (wheels + 0x48u * (uint32_t)(i))
#define W_ON 0u
#define W_AIR 1u    /* (the decomp's touch: off the ground) */
#define W_HELD 3u   /* thrown: its fall speed not bound to the car's speed; the game clears it at the landing */
#define W_SURFACE 0x0Au
#define W_NEXT 0x0Cu
#define W_BOUNCE 0x12u
#define W_FALL 0x14u
#define W_LEVEL 0x16u
#define W_Z 0x44u
static int32_t s16at(uint32_t a) { return (int16_t)mem_r16(&M.cpu, a); }

static void sound(uint32_t pos)
{
    if (guest_call(GA(0x800D1C18u), 0, 0, 0, 0)) guest_call(GA(0x800D3570u), pos, 0xFFFFFFFFu, 0, 0); /* soundLocateForView */
    else guest_call(GA(0x800D3550u), pos, 0, 0, 0);                                                   /* soundLocateForView0 */
    uint32_t dist = guest_call(GA(0x800D3590u), 0, 0, 0, 0), pan = guest_call(GA(0x800D35A0u), 0, 0, 0, 0);
    guest_call7(GA(0x800D3398u), 11, dist, pan, 99, 0x4A50u, 0, 0); /* soundPlayVariant: a homing missile's launch */
}

/* before a car's tick (humanCarTick, aiCarDrive); key: a human 0.., a computer car CARS_HUMANS_MAX.. */
void jump_pads_tick(uint32_t rec, int human, int key)
{
    if (key < 0 || key >= CARS_HUMANS_MAX + CARS_MAX) return;
    const MaJump *pads;
    int n = mod_arena_jumps(&pads);
    if (!n && fly[key].pad != THROWN) return;
    CPU *c = &M.cpu;
    const uint32_t wheels = rec + (human ? 0x5A4u : 0x5E4u) + 0x18u, pos = rec + (human ? 0x6FCu : 0x73Cu);
    if (mem_r8(c, rec + (human ? 0x9Cu : 0x6Cu))) { fly[key].state = F_NONE; return; } /* (a wreck: the game's own) */
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    int air = 0;
    int32_t mean = 0;
    for (int i = 0; i < 4; i++) air += mem_r8(c, WHEEL(i) + W_AIR) != 0;
    int32_t x = (int32_t)mem_r32(c, pos), y = (int32_t)mem_r32(c, pos + 4);

    if (debug() && !human) { /* where a thrown computer car goes afterward */
        static int after[CARS_HUMANS_MAX + CARS_MAX];
        if (fly[key].state) after[key] = 600;
        else if (after[key] > 0 && (after[key] -= ticks) % 60 < ticks)
            fprintf(stderr, "jump pad: car %d after: %d, %d node %d to %d\n", key, x, y, (int16_t)mem_r16(c, rec + 0x464), (int16_t)mem_r16(c, rec + 0x466));
    }
    if (fly[key].state == F_AIR && fly[key].t >= 3 * ticks && !air) { /* landed */
        if (debug()) fprintf(stderr, "jump pad: car %d down at %d, %d, %d after %d ticks\n", key, x, y, (int32_t)mem_r32(c, pos + 8), fly[key].t);
        fly[key].state = fly[key].pad == THROWN || pads[fly[key].pad < n ? fly[key].pad : 0].push ? F_SLIDE : F_NONE;
        if (!human && !mem_r8(c, rec + 0x83u)) guest_call(GA(0x800E9578u), rec, 0, 0, 0); /* aiReplanRoute: on from the route point nearest to here */
    }
    if (fly[key].state != F_AIR && air < 4) { /* onto a pad? */
        int32_t z = 0;
        for (int i = 0; i < 4; i++) z += (int32_t)mem_r32(c, WHEEL(i) + W_Z);
        z /= 4;
        for (int k = 0; k < n; k++) {
            const MaJump *p = &pads[k];
            if (p->push == 2 && fly[key].state == F_SPEED && fly[key].pad == k && fly[key].t < 30) continue; /* (still on it) */
            if (z < p->at[2] - 60 || z > p->at[2] + 100) continue;
            if (p->push == 2) { /* a speed pad: `width` along its way, SPEED_ACROSS of it across */
                const int64_t vx = p->to[0], vy = p->to[1], len = root(vx * vx + vy * vy), rx = x - p->at[0], ry = y - p->at[1];
                if (!len || llabs(rx * vx + ry * vy) > (int64_t)p->width / 2 * len ||
                    llabs(ry * vx - rx * vy) > (int64_t)p->width * SPEED_ACROSS / 200 * len) continue;
            } else if (abs(x - p->at[0]) > p->width / 2 || abs(y - p->at[1]) > p->width / 2) continue;
            memset(&fly[key], 0, sizeof fly[key]);
            fly[key].state = F_AIR, fly[key].pad = (uint8_t)k, fly[key].z0 = z;
            if (p->push == 2) {
                fly[key].state = F_SPEED, fly[key].x = x, fly[key].y = y;
                fly[key].px = p->to[0] * 256 / 60, fly[key].py = p->to[1] * 256 / 60;
                sound(pos);
                if (debug()) fprintf(stderr, "jump pad: car %d on speed pad %d at %d, %d, %d\n", key, k + 1, x, y, z);
                break;
            }
            if (p->push) {
                fly[key].px = p->to[0] * 256 / 60, fly[key].py = p->to[1] * 256 / 60, fly[key].vz = p->to[2] * 256 / 60;
            } else {
                int32_t top = (z > p->to[2] ? z : p->to[2]) + p->height;
                int32_t down = root((int64_t)2 * GRAVITY * 256 * (top - p->to[2]));
                fly[key].vz = root((int64_t)2 * GRAVITY * 256 * (top - z));
                fly[key].end = (fly[key].vz + down) / GRAVITY;
            }
            for (int i = 0; i < 4; i++) { /* off the ground, as a spin-out throws a wheel (carSpinOut) */
                uint32_t w = WHEEL(i);
                if (!mem_r8(c, w + W_ON)) {
                    mem_w16(c, w + W_LEVEL, (uint16_t)(mem_r32(c, w + W_Z) + 1));
                    mem_w16(c, w + W_NEXT, mem_r16(c, w + W_SURFACE));
                }
                mem_w8(c, w + W_ON, 1);
                mem_w8(c, w + W_AIR, 1);
            }
            sound(pos);
            if (debug()) fprintf(stderr, "jump pad: car %d on pad %d at %d, %d, %d, %d ticks\n", key, k + 1, x, y, z, fly[key].end);
            break;
        }
    }
    if (fly[key].state == F_NONE) return;
    if (fly[key].pad >= n && fly[key].pad != THROWN) { fly[key].state = F_NONE; return; }
    static const MaJump thrown = {.push = 1};
    const MaJump *p = fly[key].pad == THROWN ? &thrown : &pads[fly[key].pad];
    if (fly[key].state == F_AIR && fly[key].z0 == -1 && fly[key].pad == THROWN) { /* a throw's start: off the ground here */
        int32_t z = 0;
        for (int i = 0; i < 4; i++) z += (int32_t)mem_r32(c, WHEEL(i) + W_Z);
        fly[key].z0 = z / 4;
        for (int i = 0; i < 4; i++) {
            uint32_t w = WHEEL(i);
            if (!mem_r8(c, w + W_ON)) {
                mem_w16(c, w + W_LEVEL, (uint16_t)(mem_r32(c, w + W_Z) + 1));
                mem_w16(c, w + W_NEXT, mem_r16(c, w + W_SURFACE));
            }
            mem_w8(c, w + W_ON, 1);
            mem_w8(c, w + W_AIR, 1);
        }
        if (debug()) fprintf(stderr, "jump pad: car %d thrown from %d, %d, %d\n", key, x, y, fly[key].z0);
    }

    if (fly[key].state == F_SPEED) {
        const uint32_t contact = rec + (human ? 0x234u : 0xD8u);
        const int32_t vx = fly[key].px, vy = fly[key].py, full = root((int64_t)vx * vx + (int64_t)vy * vy);
        const int32_t t = fly[key].t;
        int32_t want = t < SPEED_FULL ? full : (int32_t)((int64_t)full * (SPEED_FULL + SPEED_EASE - t) / SPEED_EASE);
        /* what its own driving did since the last step, along the pad's way */
        int32_t own = full && t ? (int32_t)(((int64_t)(x - fly[key].x) * vx + (int64_t)(y - fly[key].y) * vy) * 256 / full / ticks) : 0;
        /* a wall: the game's own flag, or the game having put the car back most of the way the pad took it */
        int wall = t > 0 && ((mem_r8(c, contact + 2) && mem_r8(c, contact + 0x34C + 1)) || own < -want * 7 / 10);
        int32_t more = want - own;
        if (more > want) more = want; /* (driving against it: no more than the pad's own) */
        if (debug()) fprintf(stderr, "speed pad: car %d t %d at %d, %d, %d own %d of %d%s\n", key, t, x, y, (int32_t)mem_r32(c, pos + 8), own * 60 / 256, want * 60 / 256, wall ? " WALL" : "");
        if (wall || !full || t >= SPEED_FULL + SPEED_EASE || (t >= SPEED_FULL && more <= 0)) {
            fly[key].state = F_NONE;
            if (!human && !mem_r8(c, rec + 0x83u)) guest_call(GA(0x800E9578u), rec, 0, 0, 0); /* aiReplanRoute */
            return;
        }
        if (more > 0) x += (int32_t)((int64_t)more * vx / full) * ticks / 256, y += (int32_t)((int64_t)more * vy / full) * ticks / 256;
        fly[key].x = x, fly[key].y = y, fly[key].t += ticks;
        mem_w32(c, pos, (uint32_t)x), mem_w32(c, pos + 4, (uint32_t)y);
        return;
    }
    /* sideways */
    if (p->push) {
        const uint32_t contact = rec + (human ? 0x234u : 0xD8u);
        if (mem_r8(c, contact + 2) && mem_r8(c, contact + 0x34C + 1)) fly[key].px = fly[key].py = 0; /* a wall: the push is spent */
        x += fly[key].px * ticks / 256, y += fly[key].py * ticks / 256;
        if (fly[key].state == F_SLIDE) {
            fly[key].px -= fly[key].px / 6, fly[key].py -= fly[key].py / 6;
            if (abs(fly[key].px) < 128 && abs(fly[key].py) < 128) fly[key].state = F_NONE;
        }
    } else {
        int left = fly[key].end - fly[key].t;
        if (left > ticks) x += (p->to[0] - x) * ticks / left, y += (p->to[1] - y) * ticks / left;
        else if (left > 0) x = p->to[0], y = p->to[1];
    }
    mem_w32(c, pos, (uint32_t)x), mem_w32(c, pos + 4, (uint32_t)y);
    if (fly[key].state != F_AIR) return;

    /* the height at this step's end, and each wheel's fall speed to be there */
    if (!p->push && fly[key].t > fly[key].end + HOLD) { fly[key].state = F_NONE; return; }
    fly[key].t += ticks;
    int64_t t = fly[key].t, fast = fly[key].vz - GRAVITY * t;
    int32_t want = fly[key].z0;
    if (p->push && fast < -FALL_MOST) { /* (past its fastest: at that speed from there) */
        int64_t t1 = (fly[key].vz + FALL_MOST) / GRAVITY;
        want += (int32_t)((fly[key].vz * t1 - GRAVITY * t1 * t1 / 2 - (t - t1) * FALL_MOST) / 256);
    } else want += (int32_t)((fly[key].vz * t - GRAVITY * t * t / 2) / 256);
    for (int i = 0; i < 4; i++) mean += s16at(WHEEL(i) + W_LEVEL);
    mean /= 4;
    for (int i = 0; i < 4; i++) {
        uint32_t w = WHEEL(i);
        if (fly[key].t > ticks && !mem_r8(c, w + W_AIR)) continue; /* (this one is down already) */
        int32_t d = want - mean + (mean - s16at(w + W_LEVEL)) / 4; /* (a car thrown off a slope levels out) */
        int32_t fall = (abs(d) * 32 + ticks - 1) / ticks;
        if (fall > 32000) fall = 32000;
        mem_w8(c, w + W_ON, 1);
        mem_w8(c, w + W_HELD, 1);
        mem_w16(c, w + W_BOUNCE, 0);
        mem_w16(c, w + W_FALL, (uint16_t)(d < 0 ? -fall : fall));
    }
    mem_w32(c, rec + (human ? 0x6DCu : 0x71Cu) + 0xE8u, 0); /* (no turning of its own: a spin-out's rate) */
}
