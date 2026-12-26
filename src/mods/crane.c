/* Magnet cranes of a mod arena (arena.ini's craneN lines, mod_arena.c; the level editor's request 15, TM4's Construction
 * Yard): a player who parks in the crane's cab spot stops driving and works the crane, seen from up by its jib.
 *
 * - Steering turns the crane, accelerate (or Up) runs the magnet out along the jib, brake (or Down) brings it in.
 * - Fire (either fire button) lowers the magnet: it takes the first car it comes down on and lifts it; fire again drops
 *   the car (it also lets go by itself after `hold` seconds). A dropped car takes `damage` when it lands, the crane's
 *   driver's hit (a kill counts as theirs).
 * - Turbo leaves the crane (the car has to leave the spot before it takes the crane again).
 * The driver's car stays in the spot, and can be shot there; a wreck, or a car pushed off the spot, leaves the crane.
 *
 * The model: arena.dmd's transform node 4140 + 2 (N - 1) is the part that turns (the jib, turning about the pivot's
 * up axis), node 4141 + 2 (N - 1) the magnet (put where the magnet is, turned with the jib; out of the hit tests). Both
 * are optional; the port draws the cable, and a magnet when the model has none.
 *
 * A held car hangs from the magnet as a jump pad's car flies (jump_pads.c: its wheels in the air, a fall speed each
 * step to the height wanted); let go, the game's own fall. All whole numbers and the game's sine table, on the game's
 * step, the state kept for rollback and replays: every machine has the same. Computer cars don't work cranes. */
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

enum { SUB = 16 };                         /* the state's units: 1/16 of a world unit, 1/16 of the game's angle unit */
enum { TURN = 512 * SUB / 60 };            /* a tick: 45 degrees a second */
enum { RUN = 500 * SUB / 60 };             /* along the jib: 500 units a second */
enum { LOWER = 900 * SUB / 60, RAISE = 600 * SUB / 60 };
enum { REST = 220 };                       /* the cable's length at rest, units under the jib */
enum { BEAM_HANG = 260 };                  /* the beam: a held car's roof this much under the magnet */
enum { FLOOR = 40 };                       /* the magnet's lowest: this far over the pivot's height */
enum { SIT = 30 };                         /* ticks stopped in the spot before the crane is the car's */
enum { FALL_HURT = 300 };                  /* a drop hurts only from this high */
enum { C_UP, C_DOWN, C_RISE };

#define KEYS (CARS_HUMANS_MAX + CARS_MAX)
static struct {
    struct {
        int32_t yaw, reach, drop;          /* SUB units: the jib's heading (4096 * SUB a turn), the magnet along it, under it */
        int8_t state;                      /* C_* */
        int8_t op;                         /* its driver: human index + 1, 0 none */
        int8_t held;                       /* the car on the magnet: key + 1, 0 none */
        uint8_t fire_was, in;              /* the driver's fire last step; this step's buttons (IN_*) */
        int16_t held_t;                    /* ticks it has held the car */
        int16_t turned;                    /* this step's turn (game units): the held car turns with it */
    } c[MOD_ARENA_CRANES];
    int16_t sit[CARS_HUMANS_MAX];          /* ticks stopped in a spot */
    uint8_t out[CARS_HUMANS_MAX];          /* 1: left the crane, still in its spot (not again until it leaves) */
    int8_t dropped[KEYS];                  /* a dropped car falling: crane + 1 */
    int8_t dropped_by[KEYS];               /* its driver then: human index + 1 */
    int32_t dropped_z[KEYS];               /* where it was let go */
    uint8_t lift[KEYS];                    /* 1: lifted this step (its wheels off the ground already) */
} cr;
enum { IN_LEFT = 1, IN_RIGHT = 2, IN_OUT = 4, IN_IN = 8, IN_FIRE = 16, IN_LEAVE = 32 };

static struct {
    uint32_t node[MOD_ARENA_CRANES][2];    /* jib, magnet (0: none) */
    int16_t r[MOD_ARENA_CRANES][2][9];     /* the node at rest */
    int32_t from[MOD_ARENA_CRANES][2][3];  /* where the nodes above it put it */
    int8_t fine[MOD_ARENA_CRANES][2];      /* its units: 2^fine a world unit */
} nd;

void crane_keep(void) { killcam_keep(&cr, sizeof cr); } /* (rollback, replays, the kill cam) */

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}
static int32_t rsin(int a) { return (int32_t)guest_call(GA(0x8013F260u), (uint32_t)a, 0, 0, 0); }
static int32_t rcos(int a) { return (int32_t)guest_call(GA(0x8013F33Cu), (uint32_t)a, 0, 0, 0); }

static const MaCrane *cranes(int *n)
{
    const MaCrane *p;
    *n = mod_arena_cranes(&p);
    if (*n > MOD_ARENA_CRANES) *n = MOD_ARENA_CRANES;
    return p;
}
/* the magnet's bottom and the jib's tip over it, world units */
static void magnet_at(int k, const MaCrane *q, int32_t mag[3], int32_t tip[3])
{
    int a = cr.c[k].yaw / SUB;
    int32_t r = cr.c[k].reach / SUB, s = rsin(a), co = rcos(a);
    tip[0] = q->at[0] + (int32_t)((int64_t)r * s / 4096), tip[1] = q->at[1] + (int32_t)((int64_t)r * co / 4096), tip[2] = q->at[2] + q->height;
    mag[0] = tip[0], mag[1] = tip[1], mag[2] = tip[2] - cr.c[k].drop / SUB;
}
/* where the magnet is drawn: at the grab (a cable), or (the beam, the level editor's request 21) no lower than its rest
 * under the jib, its light reaching down to the grab */
static void hang_at(const MaCrane *q, const int32_t mag[3], const int32_t tip[3], int32_t hang[3])
{
    const int rest = REST < q->height - FLOOR ? REST : q->height - FLOOR;
    hang[0] = mag[0], hang[1] = mag[1], hang[2] = !q->cable && mag[2] < tip[2] - rest ? tip[2] - rest : mag[2];
}
int crane_draw(int k, int32_t mag[3], int32_t tip[3], int32_t hang[3], int *yaw, int *driver, int *has_magnet) /* (the drawing, hud_styles.c; has_magnet: 1 the model's, 2 holding a car) */
{
    int n;
    const MaCrane *q = cranes(&n);
    if (k < 0 || k >= n || !q[k].height) return 0;
    magnet_at(k, &q[k], mag, tip);
    hang_at(&q[k], mag, tip, hang);
    *yaw = cr.c[k].yaw / SUB, *driver = cr.c[k].op - 1, *has_magnet = (nd.node[k][1] != 0) | (cr.c[k].held ? 2 : 0);
    return 1;
}

/* ---- the model ---- */
static int32_t own_units(int k, int j, int32_t world) { return nd.fine[k][j] >= 0 ? world * (1 << nd.fine[k][j]) : world / (1 << -nd.fine[k][j]); }
void crane_node(int k, int j, uint32_t node, const int32_t place[3], int fine) /* (set_pieces.c ma_WorldLoadObject: 4140..) */
{
    if (k < 0 || k >= MOD_ARENA_CRANES || j < 0 || j > 1) return;
    nd.node[k][j] = node, nd.fine[k][j] = (int8_t)fine;
    for (uint32_t i = 0; i < 9; i++) nd.r[k][j][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) nd.from[k][j][i] = own_units(k, j, place[i]) - (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
    if (j == 1) mem_w8(&M.cpu, node + 0x27, mem_r8(&M.cpu, node + 0x27) | 1); /* (the magnet: out of the hit tests) */
    if (debug()) fprintf(stderr, "crane %d: %s node %08X at %d, %d, %d\n", k + 1, j ? "magnet" : "jib", node, place[0], place[1], place[2]);
}
/* node j of crane k at pos, turned by yaw about the up axis (as movers.c's put: R = R_rest * transpose(yaw)) */
static void put(int k, int j, int yaw, const int32_t pos[3])
{
    uint32_t node = nd.node[k][j];
    if (!node) return;
    int32_t s = rsin(yaw), co = rcos(yaw);
    const int32_t m[9] = {co, s, 0, -s, co, 0, 0, 0, 4096};
    for (int i = 0; i < 3; i++)
        for (int jj = 0; jj < 3; jj++) {
            int64_t v = 0;
            for (int n = 0; n < 3; n++) v += (int64_t)nd.r[k][j][i * 3 + n] * m[jj * 3 + n];
            mem_w16(&M.cpu, node + 4 + 2 * (uint32_t)(i * 3 + jj), (uint16_t)(int16_t)(v / 4096));
        }
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, node + 0x18 + 4 * i, (uint32_t)(own_units(k, j, pos[i]) - nd.from[k][j][i]));
}
static void put_all(int k, const MaCrane *q)
{
    int32_t mag[3], tip[3], hang[3];
    magnet_at(k, q, mag, tip);
    hang_at(q, mag, tip, hang);
    int yaw = (cr.c[k].yaw / SUB - q->heading * 4096 / 360) & 4095; /* (the model as built points the start heading) */
    put(k, 0, yaw, q->at);
    put(k, 1, yaw, hang);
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
static int keys_count(int *humans)
{
    *humans = (int)mem_r32(&M.cpu, GA(0x80181014u));
    if (*humans > CARS_HUMANS_MAX) *humans = CARS_HUMANS_MAX;
    return cars_ai_count();
}
static void let_go(int k, const char *why)
{
    int key = cr.c[k].held - 1;
    cr.c[k].held = 0, cr.c[k].held_t = 0;
    if (cr.c[k].state != C_UP) cr.c[k].state = C_RISE;
    if (key < 0 || key >= KEYS) return;
    cr.dropped[key] = (int8_t)(k + 1), cr.dropped_by[key] = cr.c[k].op;
    cr.dropped_z[key] = (int32_t)mem_r32(&M.cpu, pos_of(key) + 8);
    if (debug()) fprintf(stderr, "crane %d: car %d let go (%s) at %d, VBlank %llu\n", k + 1, key, why, cr.dropped_z[key], (unsigned long long)M.vblanks);
}
static void leave(int k, const char *why)
{
    int h = cr.c[k].op - 1;
    if (cr.c[k].held) let_go(k, "its driver left");
    cr.c[k].op = 0, cr.c[k].in = 0, cr.c[k].fire_was = 0;
    if (h >= 0 && h < CARS_HUMANS_MAX) cr.out[h] = 1, cr.sit[h] = 0;
    if (debug()) fprintf(stderr, "crane %d: player %d leaves (%s), VBlank %llu\n", k + 1, h + 1, why, (unsigned long long)M.vblanks);
}
static int in_spot(const MaCrane *q, int key, int grow)
{
    uint32_t pos = pos_of(key);
    int64_t dx = (int32_t)mem_r32(&M.cpu, pos) - q->spot[0], dy = (int32_t)mem_r32(&M.cpu, pos + 4) - q->spot[1];
    int64_t r = (int64_t)q->spot[3] * grow / 100;
    return dx * dx + dy * dy <= r * r && abs((int32_t)mem_r32(&M.cpu, pos + 8) - q->spot[2]) < 400;
}
int crane_let_go_of(int key) /* (transports.c: a car it takes) */
{
    int n;
    cranes(&n);
    for (int k = 0; k < n; k++)
        if (cr.c[k].held == key + 1) { let_go(k, "a transport took it"); cr.dropped[key] = 0; return 1; }
    return 0;
}
int crane_driver(uint32_t rec) /* the crane human rec works, -1 none */
{
    int n;
    cranes(&n);
    if (rec < HUMAN_REC(0) || rec >= HUMAN_REC(CARS_HUMANS_MAX)) return -1;
    int h = (int)((rec - HUMAN_REC(0)) / HUMAN_REC_SIZE);
    for (int k = 0; k < n; k++) if (cr.c[k].op == h + 1) return k;
    return -1;
}

/* after the game's reading of a human's buttons (vplus/four.c vp_HumanCarReadInput): taking a crane, and its driver's
 * buttons (the car's own controls then cleared: it stays where it is) */
void crane_input(uint32_t rec)
{
    int n;
    const MaCrane *q = cranes(&n);
    if (!n || rec < HUMAN_REC(0) || rec >= HUMAN_REC(CARS_HUMANS_MAX)) return;
    CPU *c = &M.cpu;
    int h = (int)((rec - HUMAN_REC(0)) / HUMAN_REC_SIZE);
    int k = crane_driver(rec);
    if (k < 0) { /* stopped in a free crane's spot a moment: it's the car's */
        int spot = -1;
        for (int i = 0; i < n && spot < 0; i++) if (q[i].spot[3] && in_spot(&q[i], h, 100)) spot = i;
        if (spot < 0) { cr.out[h] = 0, cr.sit[h] = 0; return; }
        if (cr.out[h] || cr.c[spot].op || !alive(h) || abs((int16_t)mem_r16(c, rec + 0x6E6)) > 20) { cr.sit[h] = 0; return; }
        if (++cr.sit[h] < SIT) return;
        cr.sit[h] = 0;
        for (int i = 0; i < n; i++) if (cr.c[i].held == h + 1) let_go(i, "it took a crane");
        cr.c[spot].op = (int8_t)(h + 1), cr.c[spot].fire_was = 1; /* (a fire held from before: not a press) */
        if (debug()) fprintf(stderr, "crane %d: player %d takes it, VBlank %llu\n", spot + 1, h + 1, (unsigned long long)M.vblanks);
        k = spot;
    }
    if (!alive(h)) { leave(k, "wrecked"); return; }
    if (!in_spot(&q[k], h, 150)) { leave(k, "pushed off the spot"); return; }
    uint8_t in = 0;
    if (mem_r8(c, rec + 0xDF)) in |= IN_LEFT;
    if (mem_r8(c, rec + 0xE0)) in |= IN_RIGHT;
    int gas = mem_r8(c, rec + 0xE1), back = mem_r8(c, rec + 0xDE);
    if (gas || (mem_r8(c, rec + 0xE4) && !back)) in |= IN_OUT;
    if ((mem_r8(c, rec + 0xE3) && !gas) || back) in |= IN_IN;
    if (mem_r8(c, rec + 0xEA) || mem_r8(c, rec + 0xEB)) in |= IN_FIRE;
    if (mem_r8(c, rec + 0xD3)) in |= IN_LEAVE;
    if (in & IN_LEAVE) { leave(k, "turbo"); return; } /* (the turbo then the car's own: it drives off) */
    cr.c[k].in = in;
    for (uint32_t a = 0xD0; a <= 0xEE; a++) mem_w8(c, rec + a, 0); /* (its own driving, fire and weapons: none) */
    mem_w8(c, rec + 0xA2, 0);
}

/* each step of a battle (set_pieces.c): the cranes move */
void crane_step(void)
{
    int n;
    const MaCrane *q = cranes(&n);
    if (!n) return;
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    int humans, ais = keys_count(&humans);
    for (int k = 0; k < n; k++) {
        const MaCrane *p = &q[k];
        if (!p->height) continue;
        uint8_t in = cr.c[k].op ? cr.c[k].in : 0;
        int fire = (in & IN_FIRE) && !cr.c[k].fire_was;
        cr.c[k].fire_was = (in & IN_FIRE) != 0;
        int32_t yaw_was = cr.c[k].yaw;
        if (in & IN_LEFT) cr.c[k].yaw -= TURN * ticks;
        if (in & IN_RIGHT) cr.c[k].yaw += TURN * ticks;
        cr.c[k].yaw &= 4096 * SUB - 1;
        cr.c[k].turned = (int16_t)(((((cr.c[k].yaw - yaw_was) / SUB) + 2048) & 4095) - 2048);
        if (in & IN_OUT) cr.c[k].reach += RUN * ticks;
        if (in & IN_IN) cr.c[k].reach -= RUN * ticks;
        if (cr.c[k].reach < p->reach[0] * SUB) cr.c[k].reach = p->reach[0] * SUB;
        if (cr.c[k].reach > p->reach[1] * SUB) cr.c[k].reach = p->reach[1] * SUB;
        int32_t lowest = (p->height - FLOOR) * SUB, rest = (REST < p->height - FLOOR ? REST : p->height - FLOOR) * SUB;
        if (!p->cable && cr.c[k].held) /* (the beam: a held car hangs a beam's length under the magnet, the light between) */
            rest = (REST + BEAM_HANG < p->height - FLOOR ? REST + BEAM_HANG : p->height - FLOOR) * SUB;
        if (cr.c[k].held) cr.c[k].held_t += (int16_t)ticks;
        if (cr.c[k].held && (fire || cr.c[k].held_t > p->hold * 60)) let_go(k, fire ? "fire" : "held long enough");
        else if (fire && cr.c[k].state == C_UP) cr.c[k].state = C_DOWN;
        else if (fire && cr.c[k].state == C_DOWN) cr.c[k].state = C_RISE;
        if (cr.c[k].held) { /* a held car still there? */
            int key = cr.c[k].held - 1;
            if (!alive(key)) let_go(k, "wrecked");
        }
        if (cr.c[k].state == C_DOWN) {
            cr.c[k].drop += LOWER * ticks;
            if (cr.c[k].drop > lowest) cr.c[k].drop = lowest;
            /* (at its lowest, a beam reaches 300 further down: a crane whose foot stands on a base, over lower ground) */
            const int below = !p->cable && cr.c[k].drop >= lowest ? 300 : 30;
            int32_t mag[3], tip[3];
            magnet_at(k, p, mag, tip);
            /* the first car under it whose roof it reaches (nearest the magnet's middle) */
            int best = -1;
            int64_t best_d = 0;
            for (int i = 0; i < humans + ais; i++) {
                int key = i < humans ? i : CARS_HUMANS_MAX + (i - humans);
                if (key == cr.c[k].op - 1 || !alive(key)) continue;
                int taken = 0;
                for (int j = 0; j < n; j++) taken |= cr.c[j].held == key + 1;
                if (taken || transports_carrying(key) >= 0) continue; /* (not one a transport carries) */
                uint32_t pos = pos_of(key);
                int64_t dx = (int32_t)mem_r32(&M.cpu, pos) - mag[0], dy = (int32_t)mem_r32(&M.cpu, pos + 4) - mag[1];
                int32_t top = (int32_t)mem_r32(&M.cpu, pos + 8) + roof_of(key);
                if (dx * dx + dy * dy > (int64_t)p->pull * p->pull || top < mag[2] - below || top > mag[2] + 400) continue;
                if (best < 0 || dx * dx + dy * dy < best_d) best = key, best_d = dx * dx + dy * dy;
            }
            if (best >= 0) {
                for (int j = 0; j < n; j++) if (cr.c[j].op == best + 1) leave(j, "lifted by a crane");
                cr.c[k].held = (int8_t)(best + 1), cr.c[k].held_t = 0, cr.c[k].state = C_RISE;
                cr.dropped[best] = 0, cr.lift[best] = 0;
                jump_pads_cancel(best);
                if (debug()) fprintf(stderr, "crane %d: car %d picked up at %d, %d, %d, VBlank %llu\n", k + 1, best, mag[0], mag[1], mag[2], (unsigned long long)M.vblanks);
            } else if (cr.c[k].drop >= lowest) cr.c[k].drop = lowest, cr.c[k].state = C_RISE;
        } else if (cr.c[k].state == C_RISE && cr.c[k].drop > rest) {
            cr.c[k].drop -= RAISE * ticks;
            if (cr.c[k].drop <= rest) cr.c[k].drop = rest, cr.c[k].state = C_UP;
        } else { /* up (or risen past where it rests: a beam's car taken high): eased to its rest, as fast as it rises */
            cr.c[k].state = C_UP;
            if (cr.c[k].drop > rest) cr.c[k].drop = cr.c[k].drop - RAISE * ticks < rest ? rest : cr.c[k].drop - RAISE * ticks;
            else if (cr.c[k].drop < rest) cr.c[k].drop = cr.c[k].drop + RAISE * ticks > rest ? rest : cr.c[k].drop + RAISE * ticks;
        }
        put_all(k, p);
        if (debug() && M.vblanks / 120 != (M.vblanks - (uint64_t)ticks) / 120) {
            int32_t mag[3], tip[3];
            magnet_at(k, p, mag, tip);
            fprintf(stderr, "crane %d: VBlank %llu heading %d reach %d magnet %d, %d, %d state %d driver %d holding %d\n", k + 1, (unsigned long long)M.vblanks,
                    cr.c[k].yaw / SUB * 360 / 4096, cr.c[k].reach / SUB, mag[0], mag[1], mag[2], cr.c[k].state, cr.c[k].op, cr.c[k].held - 1);
        }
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

/* before a car's tick (humanCarTick, aiCarDrive), before the jump pads': a held car hangs from its magnet; a dropped
 * one's landing hurts */
void crane_tick(uint32_t rec, int human, int key)
{
    int n;
    const MaCrane *q = cranes(&n);
    if (!n || key < 0 || key >= KEYS) return;
    CPU *c = &M.cpu;
    const uint32_t wheels = rec + (human ? 0x5A4u : 0x5E4u) + 0x18u, motion = rec + (human ? 0x6DCu : 0x71Cu), pos = motion + 0x20u;
    int k = -1;
    for (int i = 0; i < n && k < 0; i++) if (cr.c[i].held == key + 1) k = i;
    if (k < 0) {
        if (!cr.dropped[key]) return;
        int air = 0;
        for (int i = 0; i < 4; i++) air += mem_r8(c, WHEEL(i) + W_AIR) != 0;
        if (air) return;
        int from = cr.dropped[key] - 1, by = cr.dropped_by[key] - 1;
        int32_t fell = cr.dropped_z[key] - (int32_t)mem_r32(c, pos + 8);
        cr.dropped[key] = 0;
        if (!human && !mem_r8(c, rec + 0x83u)) guest_call(GA(0x800E9578u), rec, 0, 0, 0); /* aiReplanRoute: on from here */
        if (from < 0 || from >= n || fell < FALL_HURT || q[from].damage <= 0 || !alive(key)) return;
        uint32_t id = guest_call(GA(0x8011D280u), (uint32_t)(human ? key : key - CARS_HUMANS_MAX), (uint32_t)human, 0, 0); /* carObjectId */
        uint32_t by_id = by >= 0 ? guest_call(GA(0x8011D280u), (uint32_t)by, 1, 0, 0) : 0xFFFFFFFFu;
        guest_call5(GA(0x800E5628u), id, (uint32_t)q[from].damage, pos, 0, by_id); /* carApplyDamage, the crane's driver's hit */
        if (debug()) fprintf(stderr, "crane %d: car %d landed from %d up: %d damage (player %d's)\n", from + 1, key, fell, q[from].damage, by + 1);
        return;
    }
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0);
    if (ticks < 1) return;
    int32_t mag[3], tip[3];
    magnet_at(k, &q[k], mag, tip);
    int32_t x = (int32_t)mem_r32(c, pos), y = (int32_t)mem_r32(c, pos + 4);
    x += (mag[0] - x) / 3, y += (mag[1] - y) / 3; /* (onto the magnet over a few steps) */
    mem_w32(c, pos, (uint32_t)x), mem_w32(c, pos + 4, (uint32_t)y);
    if (cr.c[k].turned) { /* turned with the jib */
        uint32_t yaw = (mem_r32(c, motion + 0x34u) + (uint32_t)(int32_t)cr.c[k].turned) & 4095u;
        mem_w32(c, motion + 0x34u, yaw), mem_w32(c, motion + 0x40u, yaw);
    }
    for (int i = 0; i < 3; i++) mem_w16(c, motion + 0x08u + 2u * (uint32_t)i, 0), mem_w16(c, motion + 0x10u + 2u * (uint32_t)i, 0);
    mem_w32(c, motion + 0xE8u, 0);
    const int32_t want = mag[2] - roof_of(key);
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

/* ---- the driver's eye ---- */
/* the view of a crane's driver: up behind the pivot, looking at the magnet (four.c, after the chase camera) */
int crane_eye(uint32_t rec, int32_t eye[3], int16_t rot[3])
{
    int n;
    const MaCrane *q = cranes(&n);
    int k = crane_driver(rec);
    if (k < 0 || k >= n) return 0;
    int32_t mag[3], tip[3];
    magnet_at(k, &q[k], mag, tip);
    int a = cr.c[k].yaw / SUB;
    /* (with no craneN_eye, the level editor's request 24: high beside the tower, over the jib and down the beam to the
     * ground where the magnet aims) */
    const int32_t back = 0, side = 180, up = 800;
    int32_t s = rsin(a), co = rcos(a); /* (out along the jib: s, co; to its right: co, -s) */
    int32_t look[3] = {mag[0], mag[1], q[k].at[2]};
    if (q[k].has_eye) { /* craneN_eye (the level editor's request 25, TM4's own camera: inside the tower, its walls and
                         * the jib and magnet out of the driver's view, four.c) */
        const int *e = q[k].eye;
        for (int j = 0; j < 2; j++) {
            int32_t *p = j ? look : eye, o = e[3 * j], sd = e[3 * j + 1];
            p[0] = q[k].at[0] + (o * s + sd * co) / 4096, p[1] = q[k].at[1] + (o * co - sd * s) / 4096, p[2] = q[k].at[2] + e[3 * j + 2];
        }
    } else
        eye[0] = q[k].at[0] - back * s / 4096 + side * co / 4096, eye[1] = q[k].at[1] - back * co / 4096 - side * s / 4096, eye[2] = q[k].at[2] + q[k].height + up;
    double dx = look[0] - eye[0], dy = look[1] - eye[1], dz = look[2] - eye[2], flat = __builtin_sqrt(dx * dx + dy * dy);
    rot[0] = (int16_t)((int)(-__builtin_atan2(dz, flat) * 4096 / 6.283185307179586) & 4095);
    rot[1] = 0;
    rot[2] = (int16_t)(q[k].has_eye && flat > 0 ? (int)(__builtin_atan2(dx, dy) * 4096 / 6.283185307179586) & 4095 : a);
    return 1;
}
/* the driver's own view with an eye set: the jib's and magnet's models hidden (a node's +0x27 bit 2, as movers.c hides
 * its originals) while that view's world is drawn, so the eye inside TM4's tower sees out; everyone else's view as ever */
void crane_hide(int k, int on)
{
    int n;
    const MaCrane *q = cranes(&n);
    static uint8_t was[MOD_ARENA_CRANES][2];
    if (k < 0 || k >= n || !q[k].has_eye) return;
    for (int j = 0; j < 2; j++) {
        uint32_t node = nd.node[k][j];
        if (!node) continue;
        uint8_t f = mem_r8(&M.cpu, node + 0x27);
        if (on) was[k][j] = f, mem_w8(&M.cpu, node + 0x27, f | 2);
        else mem_w8(&M.cpu, node + 0x27, (uint8_t)((f & ~2) | (was[k][j] & 2)));
    }
}

/* the cab's ring (the level editor's request 24, TM4's Construction Yard: the cab behind door walls, its ring shown once
 * they're broken): no breakable left standing (targetPool's records, 20 bytes each, health at +4, place at +8) within the
 * spot's radius and 250 more, side to side, and 400 up or down */
int crane_spot_open(int k)
{
    int n;
    const MaCrane *q = cranes(&n);
    if (k < 0 || k >= n || !q[k].spot[3]) return 0;
    static uint32_t pool = 1;
    if (pool == 1 && !(pool = port_sym("targetPool"))) pool = GA(0x801909D0u);
    const int64_t r = q[k].spot[3] + 250;
    for (uint32_t t = pool; t < pool + 50 * 20; t += 20) {
        if ((int16_t)mem_r16(&M.cpu, t + 4) <= 0) continue;
        int64_t dx = (int32_t)mem_r32(&M.cpu, t + 8) - q[k].spot[0], dy = (int32_t)mem_r32(&M.cpu, t + 12) - q[k].spot[1];
        int32_t dz = (int32_t)mem_r32(&M.cpu, t + 16) - q[k].spot[2];
        if (dx * dx + dy * dy <= r * r && dz > -400 && dz < 400) {
            static int said = -1;
            if (debug() && said != (int)(t - pool) / 20) said = (int)(t - pool) / 20,
                fprintf(stderr, "crane %d: spot covered by breakable %d (health %d)\n", k + 1, said, (int16_t)mem_r16(&M.cpu, t + 4));
            return 0;
        }
    }
    return 1;
}

void crane_round(void) /* a round's start */
{
    int n;
    const MaCrane *q = cranes(&n);
    memset(&cr, 0, sizeof cr);
    for (int k = 0; k < n; k++) {
        cr.c[k].yaw = (q[k].heading * 4096 / 360) * SUB;
        cr.c[k].reach = (q[k].reach[0] + q[k].reach[1]) / 2 * SUB;
        cr.c[k].drop = (REST < q[k].height - FLOOR ? REST : q[k].height - FLOOR) * SUB;
        put_all(k, &q[k]);
    }
}
void crane_forget(void) { memset(&nd, 0, sizeof nd); } /* arena.dmd read anew: its nodes come after */
