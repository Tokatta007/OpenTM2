/* Conveyor belts of a mod arena (arena.ini's beltN lines, mod_arena.c): a strip of ground that carries any car on it
 * along its heading at its speed, on top of the car's own driving, by the match's own steps: humans and computer cars
 * alike. The car keeps its wheels, its steering and its speed; each step only moves its place, as a speed pad's does
 * (jump_pads.c), so it can drive with the belt, across it, or against it.
 *
 * Whole numbers only (the heading's sine from a table of whole numbers, what is left of a unit kept for the next step),
 * so every machine, on any system, has the same. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);

static struct { int32_t ax, ay; } left_over[CARS_HUMANS_MAX + CARS_MAX]; /* (1/256 units) */
void conveyors_keep(void) { killcam_keep(left_over, sizeof left_over); } /* (rollback, replays, the kill cam) */
void conveyors_round(void) { memset(left_over, 0, sizeof left_over); }

static const int16_t SIN[91] = {0, 71, 143, 214, 286, 357, 428, 499, 570, 641, 711, 782, 852, 921, 991, 1060, 1129, 1198, 1266,
    1334, 1401, 1468, 1534, 1600, 1666, 1731, 1796, 1860, 1923, 1986, 2048, 2110, 2171, 2231, 2290, 2349, 2408, 2465, 2522, 2578,
    2633, 2687, 2741, 2793, 2845, 2896, 2946, 2996, 3044, 3091, 3138, 3183, 3228, 3271, 3314, 3355, 3396, 3435, 3474, 3511, 3547,
    3582, 3617, 3650, 3681, 3712, 3742, 3770, 3798, 3824, 3849, 3873, 3896, 3917, 3937, 3956, 3974, 3991, 4006, 4021, 4034, 4046,
    4056, 4065, 4074, 4080, 4086, 4090, 4094, 4095, 4096}; /* sin of 0..90 degrees x 4096 */
static int32_t isin(int deg) /* x 4096 */
{
    deg = ((deg % 360) + 360) % 360;
    return deg <= 90 ? SIN[deg] : deg <= 180 ? SIN[180 - deg] : deg <= 270 ? -SIN[deg - 180] : -SIN[360 - deg];
}
/* the belt's way, x 4096: east (+x) and north (+y), a compass heading */
void conveyor_way(int heading, int32_t *dx, int32_t *dy) { *dx = isin(heading), *dy = isin(heading + 90); }

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}

#define WHEEL(i) (wheels + 0x48u * (uint32_t)(i))
/* before a car's tick (humanCarTick, aiCarDrive); key: a human 0.., a computer car CARS_HUMANS_MAX.. */
void conveyors_tick(uint32_t rec, int human, int key)
{
    if (key < 0 || key >= CARS_HUMANS_MAX + CARS_MAX) return;
    const MaBelt *b;
    int n = mod_arena_belts(&b);
    if (!n) return;
    CPU *c = &M.cpu;
    if (mem_r8(c, rec + (human ? 0x9Cu : 0x6Cu))) return; /* (a wreck) */
    const uint32_t wheels = rec + (human ? 0x5A4u : 0x5E4u) + 0x18u, pos = rec + (human ? 0x6FCu : 0x73Cu);
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    int on = 0;
    int32_t z = 0;
    for (int i = 0; i < 4; i++) {
        on += mem_r8(c, WHEEL(i) + 1u) == 0; /* (a wheel on the ground) */
        z += (int32_t)mem_r32(c, WHEEL(i) + 0x44u);
    }
    z /= 4;
    int32_t x = (int32_t)mem_r32(c, pos), y = (int32_t)mem_r32(c, pos + 4);
    for (int k = 0; on && k < n; k++) {
        const MaBelt *p = &b[k];
        int32_t dx, dy;
        conveyor_way(p->heading, &dx, &dy);
        const int64_t rx = x - p->at[0], ry = y - p->at[1];
        const int64_t along = (rx * dx + ry * dy) / 4096, across = (ry * dx - rx * dy) / 4096;
        if (along < -p->length / 2 || along > p->length / 2 || across < -p->width / 2 || across > p->width / 2) continue;
        if (z < p->at[2] - 60 || z > p->at[2] + 100) continue;
        /* its speed, units a second, for these ticks, in 1/256 units */
        int64_t mx = left_over[key].ax + (int64_t)p->speed * dx * ticks * 256 / (60 * 4096);
        int64_t my = left_over[key].ay + (int64_t)p->speed * dy * ticks * 256 / (60 * 4096);
        x += (int32_t)(mx / 256), y += (int32_t)(my / 256);
        left_over[key].ax = (int32_t)(mx % 256), left_over[key].ay = (int32_t)(my % 256);
        mem_w32(c, pos, (uint32_t)x), mem_w32(c, pos + 4, (uint32_t)y);
        if (debug()) {
            static uint64_t next[CARS_HUMANS_MAX + CARS_MAX];
            if (M.vblanks >= next[key]) next[key] = M.vblanks + 60, fprintf(stderr, "belt %d: car %d at %d, %d\n", k + 1, key, x, y);
        }
        return;
    }
    left_over[key].ax = left_over[key].ay = 0;
}
