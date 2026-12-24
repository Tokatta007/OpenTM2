/* Mod arenas: ice (the level editor's request 23, the user's OK, 2026-12-23; TM3's North Pole rinks).
 *
 * A section's ground class (worldSectionGroundClass, the GRP's +0x125E) 5 is ice. Retail has classes 1 (covered),
 * 2 (lava), 3 (water) and 4 (sinking water) and treats any other as plain ground, so an arena with ice still plays (on
 * plain ground) in an older OpenTM2.
 *
 * The game moves a car by its velocity along its body's heading each step (carMoveByVelocity 800DF594, decomp
 * car_motion.c). With two or more of its wheels over ice (on the ground or just above it), a car keeps most of its
 * last step's movement instead: each step it moves its last step's way, turned and sped toward the game's by
 * ice_grip / 4 percent of the difference (arena.ini ice_grip, 5..100, 25 if not set: about a sixteenth each step). So
 * it slides on the way it was going, and speeds up, brakes, and turns its way slowly; a little grip stays, so it can
 * always get off. Its last step's movement is where it really went (walls, hits, and pushes count), so a car stopped by
 * a wall isn't pushed on into it. Computer cars slide the same.
 *
 * Whole numbers (1/256 units), its state kept for rollback and replays. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "vplus/cars.h"

void killcam_keep(void *p, size_t n);
int vp_round_frames(void);

enum { ICE = 5 };                          /* the ground class */
enum { FAR = 600 };                        /* a step longer than this (units): a teleport or a respawn, not a slide */
#define KEYS (CARS_HUMANS_MAX + CARS_MAX)
static struct {
    struct {
        int32_t start[2];                  /* where its last step began (1/256 units) */
        int32_t end[2];                    /* where it put it (1/256 units) */
        int32_t frame;                     /* the round's frame of its last step, + 1 (0: none) */
    } c[KEYS];
} ice;
void ice_keep(void) { killcam_keep(&ice, sizeof ice); } /* (rollback, replays, the kill cam) */
void ice_reset(void) { memset(&ice, 0, sizeof ice); }   /* each round */

static int key_of(uint32_t rec, int human)
{
    if (human) {
        if (rec < HUMAN_REC(0) || (rec - HUMAN_REC(0)) % HUMAN_REC_SIZE) return -1;
        uint32_t k = (rec - HUMAN_REC(0)) / HUMAN_REC_SIZE;
        return k < CARS_HUMANS_MAX ? (int)k : -1;
    }
    if (rec < AI_REC(0) || (rec - AI_REC(0)) % AI_REC_SIZE) return -1;
    uint32_t k = (rec - AI_REC(0)) / AI_REC_SIZE;
    return k < CARS_MAX ? CARS_HUMANS_MAX + (int)k : -1;
}

static int on_ice(uint32_t rec, int human)
{
    static int all = -1; /* tests: TM2PC_TEST_ICE, all ground ice */
    if (all < 0) all = getenv("TM2PC_TEST_ICE") != NULL;
    if (all) return 1;
    const uint32_t w = rec + (human ? 0x5A4u : 0x5E4u) + 0x18u; /* (TM2CarWheels.wheel[4], 0x48 each) */
    int n = 0;
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t wh = w + 0x48u * i;
        int kind = (int16_t)mem_r16(&M.cpu, wh + 0x10);
        if ((mem_r8(&M.cpu, wh) || mem_r8(&M.cpu, wh + 1)) && kind >= 0 && kind < 256 && mem_r8(&M.cpu, GA(0x801AAAA6u) + (uint32_t)kind) == ICE) n++;
    }
    return n >= 2;
}

void F_800DF594_orig(CPU *c);
void vp_CarMoveByVelocity(CPU *c) /* carMoveByVelocity(car, human) */
{
    const uint32_t rec = c->r[4];
    const int human = (c->r[5] & 0xFF) != 0;
    const int grip = mod_arena_ice_grip(), key = grip ? key_of(rec, human) : -1;
    if (key < 0) { F_800DF594_orig(c); return; }
    const uint32_t pos = rec + (human ? 0x6FCu : 0x73Cu);
    const int32_t x0 = (int32_t)mem_r32(&M.cpu, pos), y0 = (int32_t)mem_r32(&M.cpu, pos + 4);
    F_800DF594_orig(c);
    const int32_t x1 = (int32_t)mem_r32(&M.cpu, pos), y1 = (int32_t)mem_r32(&M.cpu, pos + 4);
    const int frame = vp_round_frames() + 1;
    static int trace = -1; /* tests: TM2PC_ICE_TRACE, each car's place each step */
    if (trace < 0) trace = getenv("TM2PC_ICE_TRACE") != NULL;
    if (trace) fprintf(stderr, "ice: car %d step %d at %d, %d, on ice %d\n", key, frame - 1, x0, y0, on_ice(rec, human));
    int64_t s[2] = {(int64_t)x0 * 256, (int64_t)y0 * 256}, game[2] = {(int64_t)(x1 - x0) * 256, (int64_t)(y1 - y0) * 256};
    if (on_ice(rec, human) && ice.c[key].frame && (frame - ice.c[key].frame == 1 || frame == ice.c[key].frame)) {
        int64_t last[2], out[2];
        for (int i = 0; i < 2; i++) {
            if (llabs(s[i] - ice.c[key].end[i]) < 256) s[i] = ice.c[key].end[i]; /* (where it put it: its fraction kept) */
            last[i] = s[i] - ice.c[key].start[i];                                 /* (where it really went last step) */
        }
        if (llabs(last[0]) < FAR * 256 && llabs(last[1]) < FAR * 256) {
            for (int i = 0; i < 2; i++) out[i] = last[i] + (game[i] - last[i]) * grip / 400;
            mem_w32(&M.cpu, pos, (uint32_t)(int32_t)((s[0] + out[0]) >> 8));
            mem_w32(&M.cpu, pos + 4, (uint32_t)(int32_t)((s[1] + out[1]) >> 8));
            for (int i = 0; i < 2; i++) ice.c[key].start[i] = (int32_t)s[i], ice.c[key].end[i] = (int32_t)(s[i] + out[i]);
            ice.c[key].frame = frame;
            return;
        }
    }
    for (int i = 0; i < 2; i++) ice.c[key].start[i] = (int32_t)s[i], ice.c[key].end[i] = (int32_t)(s[i] + game[i]);
    ice.c[key].frame = frame;
}
