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
static void parts_hide(void);

#define PARTS 10 /* ids 4100.. */
#define MODELS 10 /* ids 4110.. */
#define EVENT_RAM 0x80CA9340u /* free high RAM (mod_arena.c's lightning block, after it): a place handed to the game */
static struct {
    uint32_t part[PARTS], model[MODELS]; /* the nodes, 0 none */
    int16_t r[PARTS][9];                 /* the parts at rest */
    int32_t at[PARTS][3], from[PARTS][3]; /* from: where the nodes above it put it (they only move it), its own units */
    int8_t fine[PARTS];                  /* its units: 2^fine a world unit (part_fine) */
    struct { uint8_t state; int32_t t; } ev[MOD_ARENA_EVENTS]; /* 0 waiting, 1 under way, 2 over */
    int32_t clock;                       /* ticks of battle since the arena's loading */
} sp;
void set_pieces_keep(void) { killcam_keep(&sp, sizeof sp); movers_keep(); crane_keep(); transports_keep(); ice_keep(); death_spots_keep(); spinners_keep(); map_weapons_keep(); }

static int debug(void)
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_MODS_DEBUG") != NULL;
    return on;
}
/* A node's places are in the units of its branch of the model: the file's own (its shift, 3 in every arena: plain world
 * units), or a scale node's (type 12, its shift) above it. The branch searched as dbscanHierarchy walks it (decomp
 * engine_clut_anim.c); -1 not in it. */
#define FILE_SHIFT (mod_arena_level_base() + 0x10u) /* arena.dmd: its shift; +8 how many roots, +0xC the roots (built for
                                                    * 0x80019C40: plus where it is, a big file's area) */
static int part_shift(uint32_t node, uint32_t part, int shift, int deep)
{
    CPU *c = &M.cpu;
    if (node == part) return shift;
    if (deep > 40 || node < 0x80000000u || node >= 0x81000000u || (node & 3)) return -1;
    uint32_t n = 0, at = 0, more = 0;
    switch (mem_r8(c, node)) {
    case 1: n = mem_r8(c, node + 20), at = 24; break;
    case 2: n = mem_r32(c, node + 16), at = 20, more = 1; break; /* (each a record, its node at +8) */
    case 3: n = mem_r8(c, node + 11), at = 32; break;
    case 4: n = mem_r8(c, node + 18), at = 20; break;
    case 5: n = mem_r8(c, node + 38), at = 40; break;
    case 9: n = mem_r8(c, node + 6), at = 16; break;
    case 11: n = 2, at = 8; break;
    case 12: n = mem_r16(c, node + 6), at = 8, shift = mem_r16(c, node + 4); break;
    }
    for (uint32_t i = 0; i < n && i < 4096; i++) {
        uint32_t to = mem_r32(c, node + at + 4 * i);
        if (more) to = mem_r32(c, to + 8);
        int found = part_shift(to, part, shift, deep + 1);
        if (found >= 0) return found;
    }
    return -1;
}
static int part_fine(uint32_t part)
{
    int file = (int)mem_r32(&M.cpu, FILE_SHIFT), n = (int)mem_r32(&M.cpu, FILE_SHIFT + 8);
    for (int i = 0; i < n && i < 256; i++) {
        int shift = part_shift(mem_r32(&M.cpu, FILE_SHIFT + 0xC + 4 * (uint32_t)i) + (mod_arena_level_base() - 0x80019C40u), part, file, 0);
        if (shift >= 0 && shift - file >= -12 && shift - file <= 12) return shift - file;
    }
    return 0;
}
static int32_t own_units(int k, int32_t world) { return sp.fine[k] >= 0 ? world * (1 << sp.fine[k]) : world / (1 << -sp.fine[k]); }
static void part_put(int k, const int16_t r[9], const int32_t at[3])
{
    if (!sp.part[k]) return;
    for (uint32_t i = 0; i < 9; i++) mem_w16(&M.cpu, sp.part[k] + 4 + 2 * i, (uint16_t)r[i]);
    for (uint32_t i = 0; i < 3; i++) mem_w32(&M.cpu, sp.part[k] + 0x18 + 4 * i, (uint32_t)at[i]);
}
void set_pieces_forget(void) { memset(&sp, 0, sizeof sp); movers_forget(); crane_forget(); transports_forget(); spinners_forget(); map_weapons_forget(); } /* arena.dmd is read anew: its nodes come after */
void set_pieces_reset(void)                                  /* the arena's ground and routes are read anew */
{
    for (int k = 0; k < PARTS; k++) part_put(k, sp.r[k], sp.at[k]);
    for (int k = 0; k < MODELS; k++) if (sp.model[k]) guest_call(GA(0x80151F14u), sp.model[k], 0, 0, 0); /* animSetStep */
    memset(sp.ev, 0, sizeof sp.ev);
    sp.clock = 0;
    parts_hide();
    movers_reset(); /* (movers.c) */
    death_spots_reset(); /* (mod_arena.c) */
    spinners_reset(); /* (spinners.c) */
    map_weapons_reset(); /* (map_weapons.c) */
    crane_round(); /* (crane.c) */
    transports_reset(); /* (transports.c) */
    ice_reset(); /* (ice.c) */
}
/* worldLoadObject(id, node, place, parent): the arena's nodes with ids */
void F_800D1DB0_orig(CPU *c);
void ma_WorldLoadObject(CPU *c)
{
    int id = (int)c->r[4];
    uint32_t node = c->r[5];
    if (id >= 4120 && id < 4120 + MOD_ARENA_MOVERS && mod_arena_on()) { /* a mover's model (movers.c) */
        if (mem_r8(&M.cpu, node) != 5) { fprintf(stderr, "mod arena: mover %d is a node of type %d, not 5\n", id - 4119, mem_r8(&M.cpu, node)); return; }
        int32_t place[3];
        for (uint32_t i = 0; i < 3; i++) place[i] = (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i);
        movers_node(id - 4120, node, place, part_fine(node));
        return;
    }
    if (id >= 4150 && id < 4150 + MOD_ARENA_SPINNERS && mod_arena_on()) { /* a spinner's model (spinners.c) */
        if (mem_r8(&M.cpu, node) != 5) { fprintf(stderr, "mod arena: spinner %d is a node of type %d, not 5\n", id - 4149, mem_r8(&M.cpu, node)); return; }
        int32_t place[3];
        for (uint32_t i = 0; i < 3; i++) place[i] = (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i);
        spinners_node(id - 4150, node, place, part_fine(node));
        return;
    }
    if (id >= 4170 && id < 4170 + MOD_ARENA_WEAPONS && mod_arena_on()) { /* a map weapon's model (map_weapons.c) */
        if (mem_r8(&M.cpu, node) != 5) { fprintf(stderr, "mod arena: weapon %d is a node of type %d, not 5\n", id - 4169, mem_r8(&M.cpu, node)); return; }
        int32_t place[3];
        for (uint32_t i = 0; i < 3; i++) place[i] = (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i);
        map_weapons_node(id - 4170, node, place, part_fine(node));
        return;
    }
    if (id >= 4180 && id < 4180 + MOD_ARENA_TRANSPORTS && mod_arena_on()) { /* a transport's craft (transports.c) */
        if (mem_r8(&M.cpu, node) != 5) { fprintf(stderr, "mod arena: transport %d is a node of type %d, not 5\n", id - 4179, mem_r8(&M.cpu, node)); return; }
        int32_t place[3];
        for (uint32_t i = 0; i < 3; i++) place[i] = (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i);
        transports_node(id - 4180, node, place, part_fine(node));
        return;
    }
    if (id >= 4140 && id < 4140 + 2 * MOD_ARENA_CRANES && mod_arena_on()) { /* a crane's jib or magnet (crane.c) */
        if (mem_r8(&M.cpu, node) != 5) { fprintf(stderr, "mod arena: crane object %d is a node of type %d, not 5\n", id, mem_r8(&M.cpu, node)); return; }
        int32_t place[3];
        for (uint32_t i = 0; i < 3; i++) place[i] = (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i);
        crane_node((id - 4140) / 2, (id - 4140) % 2, node, place, part_fine(node));
        return;
    }
    if (id < 4100 || id >= 4120 || !mod_arena_on()) { F_800D1DB0_orig(c); return; }
    int type = mem_r8(&M.cpu, node), k = id - (id < 4110 ? 4100 : 4110);
    if (type != (id < 4110 ? 5 : 9)) { fprintf(stderr, "mod arena: object %d is a node of type %d, not %d\n", id, type, id < 4110 ? 5 : 9); return; }
    if (id >= 4110) { sp.model[k] = node; return; }
    sp.part[k] = node;
    sp.fine[k] = (int8_t)part_fine(node);
    if (debug()) fprintf(stderr, "set piece: part %d: 2^%d of its units a world unit\n", id, sp.fine[k]);
    if (debug()) fprintf(stderr, "set piece: part %d at %d, %d, %d (its own %d, %d, %d)\n", id, (int32_t)mem_r32(&M.cpu, c->r[6]), (int32_t)mem_r32(&M.cpu, c->r[6] + 4), (int32_t)mem_r32(&M.cpu, c->r[6] + 8), (int32_t)mem_r32(&M.cpu, node + 0x18), (int32_t)mem_r32(&M.cpu, node + 0x1C), (int32_t)mem_r32(&M.cpu, node + 0x20));
    for (uint32_t i = 0; i < 9; i++) sp.r[k][i] = (int16_t)mem_r16(&M.cpu, node + 4 + 2 * i);
    for (uint32_t i = 0; i < 3; i++) {
        sp.at[k][i] = (int32_t)mem_r32(&M.cpu, node + 0x18 + 4 * i);
        sp.from[k][i] = own_units(k, (int32_t)mem_r32(&M.cpu, c->r[6] + 4 * i)) - sp.at[k][i];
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
    if (!mod_arena_events(&e) && !mod_arena_deaths()) { F_80125118_orig(c); return; }
    static uint32_t pool = 1;
    if (pool == 1) pool = targets_pool();
    int type = (int)c->r[4], instance = (int)c->r[5], found = 0;
    int32_t at[3] = {0};
    for (uint32_t r = pool; r < pool + 20u * (uint32_t)targets_max(); r += 20)
        if ((int16_t)mem_r16(&M.cpu, r) == type && (int16_t)mem_r16(&M.cpu, r + 2) == instance && (int16_t)mem_r16(&M.cpu, r + 4) > 0) {
            for (uint32_t i = 0; i < 3; i++) at[i] = (int32_t)mem_r32(&M.cpu, r + 8 + 4 * i);
            found = 1;
        }
    F_80125118_orig(c);
    uint32_t r2 = c->r[2];
    if (found && r2) started_at(MA_EVENT_BREAK, at), death_spots_break(at); /* (and a death spot under it armed) */
    c->r[2] = r2;
}
/* A breakable lying flat (arena.ini floorN): a shot that lands on the arena over its area hurts it, as a hit on it would
 * (weaponApplyHit, profile/feat_hooks.c: the shot's place) */
void set_pieces_floor_hit(const int32_t at[3], int amount)
{
    const int (*f)[5];
    int n = mod_arena_floors(&f);
    if (!n || amount <= 0) return;
    static uint32_t pool = 1;
    if (pool == 1) pool = targets_pool();
    for (int k = 0; k < n; k++) {
        if (f[k][3] <= 0 || abs(at[0] - f[k][0]) > f[k][3] || abs(at[1] - f[k][1]) > f[k][4] || at[2] < f[k][2] - 60 || at[2] > f[k][2] + 300) continue;
        for (uint32_t r = pool; r < pool + 20u * (uint32_t)targets_max(); r += 20) {
            if ((int16_t)mem_r16(&M.cpu, r + 4) <= 0) continue;
            int near_ = 1;
            for (uint32_t i = 0; i < 3; i++) if (abs((int32_t)mem_r32(&M.cpu, r + 8 + 4 * i) - f[k][i]) > 400) near_ = 0;
            if (!near_) continue;
            if (debug()) fprintf(stderr, "set piece: floor %d hit at %d, %d, %d for %d (its health %d)\n", k + 1, at[0], at[1], at[2], amount, (int16_t)mem_r16(&M.cpu, r + 4));
            uint32_t done = guest_call(GA(0x80125118u), mem_r16(&M.cpu, r), mem_r16(&M.cpu, r + 2), (uint32_t)amount, 0); /* targetDamage (ma_TargetDamage) */
            if (done && (int16_t)mem_r16(&M.cpu, r + 4) <= 0) { /* broken: what waits for it (as ma_TargetDamage; each once) */
                int32_t place[3];
                for (uint32_t i = 0; i < 3; i++) place[i] = (int32_t)mem_r32(&M.cpu, r + 8 + 4 * i);
                started_at(MA_EVENT_BREAK, place), death_spots_break(place);
                if (debug()) fprintf(stderr, "set piece: floor %d broken, VBlank %llu\n", k + 1, (unsigned long long)M.vblanks);
            }
            break;
        }
        static int listed;
        if (debug() && !listed++) /* (tests: once, where the breakables are) */
            for (uint32_t r = pool; r < pool + 20u * (uint32_t)targets_max(); r += 20)
                if ((int16_t)mem_r16(&M.cpu, r + 4) > 0)
                    fprintf(stderr, "set piece: floor %d: a breakable at %d, %d, %d (health %d)\n", k + 1, (int32_t)mem_r32(&M.cpu, r + 8),
                            (int32_t)mem_r32(&M.cpu, r + 12), (int32_t)mem_r32(&M.cpu, r + 16), (int16_t)mem_r16(&M.cpu, r + 4));
    }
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
    map_weapons_bomb(at); /* (a sphinx's laser: map_weapons.c) */
}

int mod_arena_event_started(int k) { return k >= 0 && k < MOD_ARENA_EVENTS && sp.ev[k].state != 0; }
/* a part marked hidden: out of the hit tests and not drawn until its own delay after its event's start (each step, and at
 * the arena's loading: made from the event's own state) */
static void parts_hide(void)
{
    const MaEvent *e;
    int n = mod_arena_events(&e);
    for (int k = 0; k < n; k++)
        for (int i = 0; i < e[k].parts; i++) {
            const uint32_t node = e[k].part[i].hidden ? sp.part[e[k].part[i].id] : 0;
            if (!node) continue;
            const int there = sp.ev[k].state == 2 || (sp.ev[k].state == 1 && sp.ev[k].t > e[k].part[i].delay);
            const uint8_t was = mem_r8(&M.cpu, node + 0x27), now = (uint8_t)(there ? was & ~3 : was | 3);
            if (was != now) mem_w8(&M.cpu, node + 0x27, now);
        }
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
        for (int i = 0; i < 3; i++) at[i] = sp.at[k][i] + (int32_t)((int64_t)own_units(k, p->to[i]) * u / 4096);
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
    for (int i = 0; i < 3; i++) pivot[i] = own_units(k, p->to[i]) - sp.from[k][i];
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
        mod_arena_section_set(e->ground[i], e->ground[i + 1], e->ground[i + 2]); /* (16 bits: past 255 too) */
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
    mod_arena_ways_step(); /* (route_ways.c) */
    spinners_step(); /* (spinners.c) */ /* (before the movers: their table has the hitting ones too) */
    movers_step(); /* (movers.c) */
    crane_step(); /* (crane.c) */
    transports_step(); /* (transports.c) */
    map_weapons_step(); /* (map_weapons.c) */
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
    parts_hide();
}
