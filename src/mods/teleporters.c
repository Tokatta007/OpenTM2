/* Floating teleporters of a mod arena (arena.ini's teleN lines, mod_arena.c; the editor's TM3 and TM4 maps): a car whose
 * middle comes within `radius` of the teleporter's place, at any height, comes out a little above its other place facing its
 * heading, stopped, and drops to the ground (as in TM3 and TM4), by the match's own steps: humans and computer cars alike.
 * It then has to leave every teleporter's ball before one takes it again (an exit inside another's ball, or its own, sends nobody back and forth).
 *
 * The car is placed as the game's own teleporters place it (worldWarpsUpdate: the wheels reset on the ground's section
 * there, the body's attitude, a human's camera with it), and a computer car plans its way on from there. Whole numbers
 * only, so every machine has the same. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);

enum { DROP = 250 }; /* units above the exit's ground a car comes out at */

static uint8_t away[CARS_HUMANS_MAX + CARS_MAX]; /* 1: out of every ball since its last teleport (0 at a round's start: in one
                                                  * already, it has to leave it first) */
void teleporters_keep(void) { killcam_keep(away, sizeof away); } /* (rollback, replays, the kill cam) */
void teleporters_round(void) { memset(away, 0, sizeof away); }

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}

static void sound(uint32_t pos) /* the game's teleporter sound (worldWarpStart's) */
{
    if (guest_call(GA(0x800D1C18u), 0, 0, 0, 0)) guest_call(GA(0x800D3570u), pos, 0xFFFFFFFFu, 0, 0); /* soundLocateForView */
    else guest_call(GA(0x800D3550u), pos, 0, 0, 0);                                                   /* soundLocateForView0 */
    uint32_t dist = guest_call(GA(0x800D3590u), 0, 0, 0, 0), pan = guest_call(GA(0x800D35A0u), 0, 0, 0, 0);
    guest_call(GA(0x800D3334u), 0x17, dist, pan, 99); /* soundPlay */
}

/* before a car's tick (humanCarTick, aiCarDrive); key: a human 0.., a computer car CARS_HUMANS_MAX.. */
void teleporters_tick(uint32_t rec, int human, int key)
{
    if (key < 0 || key >= CARS_HUMANS_MAX + CARS_MAX) return;
    const MaTele *tp;
    int n = mod_arena_teles(&tp);
    if (!n) return;
    CPU *c = &M.cpu;
    if (mem_r8(c, rec + (human ? 0x9Cu : 0x6Cu))) return; /* (a wreck) */
    const uint32_t motion = rec + (human ? 0x6DCu : 0x71Cu), wheels = rec + (human ? 0x5A4u : 0x5E4u), pos = motion + 0x20u;
    int32_t p[3];
    for (int i = 0; i < 3; i++) p[i] = (int32_t)mem_r32(c, pos + 4u * (uint32_t)i);
    int in = -1;
    for (int k = 0; k < n && in < 0; k++) {
        int64_t dx = p[0] - tp[k].at[0], dy = p[1] - tp[k].at[1], dz = p[2] - tp[k].at[2], r = tp[k].radius;
        if (dx * dx + dy * dy + dz * dz <= r * r) in = k;
    }
    if (in < 0) { away[key] = 1; return; }
    if (!away[key]) return; /* (still in the ball it came out in, or the one it started in) */
    away[key] = 0;
    const MaTele *t = &tp[in];
    int32_t yaw = t->heading * 4096 / 360;
    if (debug())
        fprintf(stderr, "teleporter %d: car %d from %d, %d, %d to %d, %d, %d facing %d, speed %d\n", in + 1, key, p[0], p[1], p[2], t->to[0],
                t->to[1], t->to[2], t->heading, (int16_t)mem_r16(c, motion + 0x0A));
    sound(pos);
    const int32_t out[3] = {t->to[0], t->to[1], t->to[2] + DROP};
    for (int i = 0; i < 3; i++) mem_w32(c, pos + 4u * (uint32_t)i, (uint32_t)out[i]);
    /* facing its heading, stopped (as TM3's and TM4's: it drops from a little above the exit and drives on) */
    mem_w32(c, motion + 0x34u, (uint32_t)yaw);
    mem_w32(c, motion + 0x40u, (uint32_t)yaw); /* (the body's) */
    mem_w16(c, motion + 0x08u, 0), mem_w16(c, motion + 0x0Au, 0), mem_w16(c, motion + 0x0Cu, 0);
    mem_w16(c, motion + 0x10u, 0), mem_w16(c, motion + 0x12u, 0), mem_w16(c, motion + 0x14u, 0);
    for (int i = 0; i < 3; i++) mem_w16(c, motion + 0x18u + 2u * (uint32_t)i, 0);
    mem_w32(c, motion + 0xE8u, 0);
    /* as worldWarpsUpdate: the wheels on the ground's section there, the body's attitude */
    guest_call(GA(0x800F34D4u), wheels, 0, 0, 0); /* wheelBlockReset */
    uint32_t sec = guest_call(GA(0x800EFF34u), (uint32_t)t->to[0], (uint32_t)t->to[1], (uint32_t)t->to[2], 0); /* worldSectionAt */
    guest_call(GA(0x800F3628u), wheels, sec, 0, 0);                  /* wheelBlockSetSection */
    guest_call(GA(0x800F3670u), wheels, (uint32_t)t->to[2], 0, 0);   /* wheelBlockSetHeight */
    guest_call(GA(0x800F0944u), rec, human ? 1u : 0u, 0, 0);         /* carBodyAttitudeUpdate */
    if (human) { /* its camera with it (cam_pos, cam_rot) */
        for (int i = 0; i < 3; i++) {
            mem_w32(c, rec + 0x14u + 4u * (uint32_t)i, (uint32_t)out[i]);
            mem_w16(c, rec + 0x0Cu + 2u * (uint32_t)i, (uint16_t)mem_r32(c, motion + 0x2Cu + 4u * (uint32_t)i));
        }
    } else if (!mem_r8(c, rec + 0x83u)) guest_call(GA(0x800E9578u), rec, 0, 0, 0); /* aiReplanRoute: on from here */
}
