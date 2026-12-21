/* Set pieces of a mod arena (arena.ini's eventN lines, mod_arena.c): the big destruction scenes (Paris's tower) as an
 * arena's data. An event waits for its start (a breakable destroyed, a remote bomb near a place, or a time), then moves
 * parts of the arena's model, and at its end opens what it leads to: other drivable ground, more links for the computer
 * cars, sections closed, a rubble model shown, blasts that hurt. Once down, down until the arena is loaded again, as the
 * tower.
 *
 * A part is a transform node (type 5) of arena.dmd with an object id 4100-4109; its hit boxes move with it. A model that
 * changes is a select node (type 9) with an id 4110-4119. The drawing takes a vertex v of a type 5 node to
 * transpose(R) * v + T (renderWalkModel), so a tip about a pivot P by a rotation Q is R' = R * transpose(Q),
 * T' = Q * (T - P) + P. Whole numbers and the game's own sine table: every machine has the same. */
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

#define PARTS 10 /* ids 4100.. */
#define MODELS 10 /* ids 4110.. */
#define EVENT_RAM 0x80CA9340u /* free high RAM (mod_arena.c's lightning block, after it): a place handed to the game */
static struct {
    uint32_t part[PARTS], model[MODELS]; /* the nodes, 0 none */
    int16_t r[PARTS][9];                 /* the parts at rest */
    int32_t at[PARTS][3], from[PARTS][3]; /* from: where the nodes above it put it (they only move it), model units (8 a unit) */
    struct { uint8_t state; int32_t t; } ev[MOD_ARENA_EVENTS]; /* 0 waiting, 1 under way, 2 over */
    int32_t clock;                       /* ticks of battle since the arena's loading */
} sp;
void set_pieces_keep(void) { killcam_keep(&sp, sizeof sp); }

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}
static void part_put(int k, const int16_t r[9], const int32_t at[3])
{
    if (!sp.part[k]) return;
    for (uint32_t i = 0; i < 9; i++) mem_w16(&M.cpu, sp.part[k] + 4 + 2 * i, (uint16_t)r[i]);
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, sp.part[k] + 0x18 + 4 * i, (uint32_t)at[i]);
}
void set_pieces_forget(void) { memset(&sp, 0, sizeof sp); } /* arena.dmd is read anew: its nodes come after */
void set_pieces_reset(void)                                  /* the arena's ground and routes are read anew */
{
    for (int k = 0; k < PARTS; k++) part_put(k, sp.r[k], sp.at[k]);
    for (int k = 0; k < MODELS; k++) if (sp.model[k]) guest_call(GA(0x80151F14u), sp.model[k], 0, 0, 0); /* animSetStep */
    memset(sp.ev, 0, sizeof sp.ev);
    sp.clock = 0;
}
/* worldLoadObject(id, node, place, parent): the arena's nodes with ids */
void F_800D1DB0_orig(CPU *c);
void ma_WorldLoadObject(CPU *c)
{
    int id = (int)c->r[4];
    uint32_t node = c->r[5];
    if (id < 4100 || id >= 4120 || !mod_arena_on()) { F_800D1DB0_orig(c); return; }
    int type = mem_r8(&M.cpu, node), k = id - (id < 4110 ? 4100 : 4110);
    if (type != (id < 4110 ? 5 : 9)) { fprintf(stderr, "mod arena: object %d is a node of type %d, not %d\n", id, type, id < 4110 ? 5 : 9); return; }
    if (id >= 4110) { sp.model[k] = node; return; }
    sp.part[k] = node;
    if (debug()) fprintf(stderr, "set piece: part %d at %d, %d, %d (its own %d, %d, %d)\n", id, (int32_t)mem_r32(&M.cpu, c->r[6]), (int32_t)mem_r32(&M.cpu, c->r[6] + 4), (int32_t)mem_r32(&M.cpu, c->r[6] + 8), (int32_t)mem_r32(&M.cpu, node + 0x18), (int32_t)mem_r32(&M.cpu, node + 0x1C), (int32_t)mem_r32(&M.cpu, node + 0x20));
    for (uint32_t i = 0; i < 9; i++) sp.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) {
        sp.at[k][i] = (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
        sp.from[k][i] = (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i) * 8 - sp.at[k][i];
    }
}

static int near_place(const int a[3], const int32_t b[3], int range)
{
    for (int i = 0; i < 3; i++) if (abs(a[i] - b[i]) > range) return 0;
    return 1;
}
static void start(int k)
{
    if (sp.ev[k].state) return;
    sp.ev[k].state = 1, sp.ev[k].t = 0;
    if (debug()) fprintf(stderr, "set piece: event %d starts, VBlank %llu; its first part %08X at %d, %d, %d\n", k + 1, (unsigned long long)M.vblanks, sp.part[0], sp.at[0][0], sp.at[0][1], sp.at[0][2]);
}
static void started_at(int how, const int32_t at[3])
{
    const MaEvent *e;
    int n = mod_arena_events(&e);
    for (int k = 0; k < n; k++)
        if (e[k].how == how && near_place(e[k].at, at, how == MA_EVENT_BREAK ? 400 : e[k].range)) start(k);
}
/* targetDamage(type, instance, amount): a breakable destroyed (its record: targetPool, 20 bytes each) */
void F_80125118_orig(CPU *c);
void ma_TargetDamage(CPU *c)
{
    const MaEvent *e;
    if (!mod_arena_events(&e)) { F_80125118_orig(c); return; }
    static uint32_t pool = 1;
    if (pool == 1 && !(pool = port_sym("targetPool"))) pool = GA(0x801909D0u);
    int type = (int)c->r[4], instance = (int)c->r[5], found = 0;
    int32_t at[3] = {0};
    for (uint32_t r = pool; r < pool + 50 * 20; r += 20)
        if ((int16_t)mem_r16(&M.cpu, r) == type && (int16_t)mem_r16(&M.cpu, r + 2) == instance && (int16_t)mem_r16(&M.cpu, r + 4) > 0) {
            for (uint32_t i = 0; i < 3; i++) at[i] = (int32_t)mem_r32(&M.cpu, r + 8 + 4 * i);
            found = 1;
        }
    F_80125118_orig(c);
    uint32_t r2 = c->r[2];
    if (found && r2) started_at(MA_EVENT_BREAK, at);
    c->r[2] = r2;
}
/* eiffelTowerBombCheck(place): a remote bomb's explosion. The game asks it on Paris only: gameGetLevel answers Paris for
 * the two functions with those explosions (weaponDropWrite, weaponDropCheckHit; mod_arena.c) */
void F_800D6698_orig(CPU *c);
void ma_BombCheck(CPU *c)
{
    if (!mod_arena_on()) { F_800D6698_orig(c); return; }
    int32_t at[3];
    for (uint32_t i = 0; i < 3; i++) at[i] = (int32_t)mem_r32(&M.cpu, c->r[4] + 4 * i);
    started_at(MA_EVENT_BOMB, at);
}

static int32_t rsin(int a) { return (int32_t)guest_call(GA(0x8013F260u), (uint32_t)a, 0, 0, 0); }
static int32_t rcos(int a) { return (int32_t)guest_call(GA(0x8013F33Cu), (uint32_t)a, 0, 0, 0); }
static void boom(const int at[3], int big)
{
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, EVENT_RAM + 4 * i, (uint32_t)at[i]);
    guest_call(big ? GA(0x80111888u) : GA(0x801116E0u), EVENT_RAM, 0, 0, 0); /* fxExplosion192, fxExplosion48 */
    guest_call(GA(0x801121D4u), EVENT_RAM, 0, 0, 0);                         /* fxSmokeA48 */
}
static void part_move(const MaPart *p, int t) /* t ticks into its movement */
{
    const int k = p->id;
    if (!sp.part[k]) return;
    if (t > p->ticks) t = p->ticks;
    int64_t u = (int64_t)t * 4096 / p->ticks;
    int32_t at[3];
    int16_t r[9];
    if (!p->tip) { /* moved: from rest to rest */
        u = (3 * u * u - 2 * u * u * u / 4096) / 4096;
        for (int i = 0; i < 3; i++) at[i] = sp.at[k][i] + (int32_t)(p->to[i] * 8 * u / 4096);
        part_put(k, sp.r[k], at);
        return;
    }
    int angle = (int)((int64_t)p->degrees * 4096 / 360 * u / 4096 * u / 4096); /* faster and faster */
    int32_t dx = rsin(p->toward * 4096 / 360), dy = rcos(p->toward * 4096 / 360), s = rsin(angle), c = rcos(angle), v = 4096 - c;
    const int32_t ax = -dy, ay = dx;
#define M12(a, b) ((int32_t)(((int64_t)(a) * (b)) / 4096))
    const int32_t q[9] = {c + M12(M12(ax, ax), v), M12(M12(ax, ay), v), M12(ay, s),
                          M12(M12(ax, ay), v), c + M12(M12(ay, ay), v), -M12(ax, s),
                          -M12(ay, s), M12(ax, s), c};
    int32_t pivot[3];
    for (int i = 0; i < 3; i++) pivot[i] = p->to[i] * 8 - sp.from[k][i];
    for (int i = 0; i < 3; i++) {
        int64_t sum = 0;
        for (int j = 0; j < 3; j++) sum += (int64_t)q[i * 3 + j] * (sp.at[k][j] - pivot[j]);
        at[i] = (int32_t)(sum / 4096) + pivot[i];
        for (int j = 0; j < 3; j++) { /* R * transpose(Q) */
            int64_t m = 0;
            for (int n = 0; n < 3; n++) m += (int64_t)sp.r[k][i * 3 + n] * q[j * 3 + n];
            r[i * 3 + j] = (int16_t)(m / 4096);
        }
    }
    part_put(k, r, at);
}
static void sound(int id, const int at[3])
{
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, EVENT_RAM + 4 * i, (uint32_t)at[i]);
    if (guest_call(GA(0x800D1C18u), 0, 0, 0, 0)) guest_call(GA(0x800D3570u), EVENT_RAM, 0xFFFFFFFFu, 0, 0); /* soundLocateForView */
    else guest_call(GA(0x800D3550u), EVENT_RAM, 0, 0, 0);
    uint32_t dist = guest_call(GA(0x800D3590u), 0, 0, 0, 0), pan = guest_call(GA(0x800D35A0u), 0, 0, 0, 0);
    guest_call(GA(0x800D3334u), (uint32_t)id, dist, pan, 99); /* soundPlay */
}
static void end(int n, const MaEvent *e)
{
    for (int i = 0; i + 2 < e->grounds; i += 3) {
        mem_w8(&M.cpu, GA(0x801AAF92u) + (uint32_t)e->ground[i], (uint8_t)e->ground[i + 1]); /* worldSectionFirstSurface */
        mem_w8(&M.cpu, GA(0x801AAFB5u) + (uint32_t)e->ground[i], (uint8_t)e->ground[i + 2]); /* worldSectionLastSurface */
    }
    int points = (int32_t)mem_r32(&M.cpu, GA(0x80180AD8u)); /* aiRouteNodeCount */
    for (int i = 0; i + 1 < e->links; i += 2) { /* aiRouteNodes[]: next[4] at +0x0A, count at +0x16 */
        uint32_t node = GA(0x801B1DE8u) + 24u * (uint32_t)e->link[i];
        int ok = e->link[i] < points;
        for (int j = 0; j < e->link[i + 1]; j++) {
            int to = (int16_t)mem_r16(&M.cpu, node + 0x0A + 2u * (uint32_t)j);
            if (to < 0 || to >= points) ok = 0;
        }
        if (ok) mem_w8(&M.cpu, node + 0x16, (uint8_t)e->link[i + 1]);
        else fprintf(stderr, "mod arena: event %d: route point %d has no %d links\n", n + 1, e->link[i], e->link[i + 1]);
    }
    for (int i = 0; i < e->closes; i++) guest_call(GA(0x800F20C8u), (uint32_t)e->close[i], 0, 0, 0); /* worldSectionDisable */
    for (int i = 0; i < e->shows; i++) if (sp.model[e->show[i]]) guest_call(GA(0x80151F14u), sp.model[e->show[i]], 1, 0, 0);
    for (int b = 0; b < e->blasts; b++) {
        const int *at = e->blast[b], range = at[3], hurt = at[4];
        for (int i = 0; i < 5; i++) { /* the middle, and round it */
            const int p[3] = {at[0] + (i == 1 ? range : i == 2 ? -range : 0) / 2, at[1] + (i == 3 ? range : i == 4 ? -range : 0) / 2, at[2]};
            boom(p, 1);
        }
        sound(62, at), sound(2, at);
        int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)), ais = cars_ai_count();
        for (int i = 0; hurt > 0 && i < humans + ais; i++) {
            int human = i < humans, k = human ? i : i - humans;
            uint32_t rec = human ? HUMAN_REC(k) : AI_REC(k), pos = rec + (human ? 0x6FCu : 0x73Cu);
            if (mem_r8(&M.cpu, rec + (human ? 0x9Cu : 0x6Cu)) || (int32_t)mem_r32(&M.cpu, rec + (human ? 0x1F0u : 0x5A0u)) <= 0) continue;
            int32_t place[3];
            for (uint32_t j = 0; j < 3; j++) place[j] = (int32_t)mem_r32(&M.cpu, pos + 4 * j);
            if (!near_place(at, place, range)) continue;
            uint32_t id = guest_call(GA(0x8011D280u), (uint32_t)k, (uint32_t)human, 0, 0); /* carObjectId */
            guest_call5(GA(0x800E5628u), id, (uint32_t)hurt, pos, 0, 0xFFFFFFFFu);         /* carApplyDamage, by nobody */
        }
    }
    if (e->blasts) guest_call(GA(0x800DC45Cu), 3, 255, 200, 200); /* fxSheetStart: the flash */
    if (debug()) fprintf(stderr, "set piece: event %d over, VBlank %llu\n", n + 1, (unsigned long long)M.vblanks);
}
void set_pieces_step(void) /* each step of a battle */
{
    const MaEvent *e;
    int n = mod_arena_events(&e);
    if (!n) return;
    int ticks = (int32_t)guest_call(GA(0x8015531Cu), 0, 0, 0, 0); /* timerGetFrameTicks */
    if (ticks < 1) return;
    sp.clock += ticks;
    for (int k = 0; k < n; k++) {
        if (!sp.ev[k].state && e[k].how == MA_EVENT_TIME && sp.clock >= e[k].at[0] * 60) start(k);
        if (sp.ev[k].state != 1) continue;
        int was = sp.ev[k].t, t = sp.ev[k].t += ticks, last = 0;
        for (int i = 0; i < e[k].parts; i++) {
            const MaPart *p = &e[k].part[i];
            if (p->delay + p->ticks > last) last = p->delay + p->ticks;
            if (t > p->delay && was <= p->delay + p->ticks) part_move(p, t - p->delay);
        }
        for (int i = 0; i < e[k].smokes && t < last; i++) /* on the way: a small explosion at each place in turn, every 12 */
            if ((was / 12) != (t / 12) && (t / 12) % e[k].smokes == i) boom(e[k].smoke[i], 0);
        if (t >= last) sp.ev[k].state = 2, end(k, &e[k]);
    }
}
