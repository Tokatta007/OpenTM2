/* A mod arena's computer-car routes past the game's 140 points (decomp request 147, ROUTE_NODES.md; the Level Editor's
 * request 33): up to 512. The game finds its way by section, from tables with room for 127 points; past 140 it asks
 * portRouteNextSlot instead: for each point and each point to go to, which of its links to take. Worked out here, the
 * shortest way by distance, as the arena loads, and again when a set piece opens or closes a link.
 *
 * The table is 256 KB and made of nothing but the points, so it is left out of a rollback's saved state and hash
 * (recompile.py): each step the points' links are compared with the ones the table was made for, whose mark is kept in
 * the table itself (a point's way to itself, never read), and it is made again when they differ (a rollback or a replay
 * back past a set piece's end). Whole numbers only: the same on every machine. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"

#define ROUTE_NODES GA(0x801B1DE8u) /* aiRouteNodes: 24 bytes a point: x, y, z s16 (+8), next s16[6] (+10), count (+22), section (+23) */
#define ROUTE_COUNT GA(0x80180AD8u) /* aiRouteNodeCount */
#define GRP_LINKS (GA(0x801A9848u) + 0x354u + 2 * 1225u) /* aiRouteLinkTargetTable: [35][35] s8 */
enum { N = MOD_ARENA_POINTS, OLD = 140, LINKS = 6, KEPT = 4 };

typedef struct { int32_t at[3]; int16_t next[LINKS]; int count; } Point;
static struct { uint32_t mark; int points; uint8_t *slot; } kept[KEPT]; /* (the last few: a rollback over a link's change asks for both again) */
static int kept_next;

static void find(uint32_t *slots, uint32_t *built, uint32_t *targets)
{
    static uint32_t a = 1, b, t;
    if (a == 1) a = port_sym("portRouteNextSlot"), b = port_sym("portRouteTableNodes"), t = port_sym("portRouteLinkTargets");
    *slots = b && t ? a : 0, *built = b, *targets = t;
}
int mod_arena_point_limit(void)
{
    uint32_t s, b, t;
    find(&s, &b, &t);
    return s ? N : OLD;
}
static uint32_t points_mark(int n) /* the points' links as they are now (and where they are) */
{
    uint32_t h = 2166136261u ^ (uint32_t)n;
    for (int i = 0; i < n; i++)
        for (uint32_t w = 0; w < 6; w++) h = (h ^ mem_r32(&M.cpu, ROUTE_NODES + 24u * (uint32_t)i + 4u * w)) * 16777619u, h ^= h >> 15;
    return h;
}
static uint32_t table_mark(uint32_t slots) /* the mark in the table: its first four points' ways to themselves */
{
    uint32_t v = 0;
    for (uint32_t i = 0; i < 4; i++) v |= (uint32_t)mem_r8(&M.cpu, slots + i * (N + 1)) << (8 * i);
    return v;
}
static uint32_t root(int64_t v)
{
    int64_t r = 0;
    for (int64_t b = (int64_t)1 << 31; b; b >>= 1) if ((r + b) * (r + b) <= v) r += b;
    return (uint32_t)r;
}

/* the ways to every point: from each one outward over the links backward (Dijkstra's), then each point's best link */
static void make(int n, uint8_t *slot)
{
    static Point p[N];
    static uint32_t len[N][LINKS];
    static int back[N * LINKS][3], first[N]; /* (links by where they lead: from, length, the next such) */
    int backs = 0;
    for (int i = 0; i < n; i++) {
        uint32_t a = ROUTE_NODES + 24u * (uint32_t)i;
        p[i].at[0] = (int32_t)mem_r32(&M.cpu, a), p[i].at[1] = (int32_t)mem_r32(&M.cpu, a + 4), p[i].at[2] = (int16_t)mem_r16(&M.cpu, a + 8);
        for (uint32_t k = 0; k < LINKS; k++) p[i].next[k] = (int16_t)mem_r16(&M.cpu, a + 10 + 2 * k);
        p[i].count = (int8_t)mem_r8(&M.cpu, a + 22);
        if (p[i].count > LINKS) p[i].count = LINKS;
        first[i] = -1;
    }
    for (int i = 0; i < n; i++)
        for (int k = 0; k < p[i].count; k++) {
            int to = p[i].next[k];
            len[i][k] = 0;
            if (to < 0 || to >= n || to == i) continue;
            int64_t dx = (int64_t)p[to].at[0] - p[i].at[0], dy = (int64_t)p[to].at[1] - p[i].at[1], dz = p[to].at[2] - p[i].at[2];
            len[i][k] = 1 + root(dx * dx + dy * dy + dz * dz);
            back[backs][0] = i, back[backs][1] = (int)len[i][k], back[backs][2] = first[to], first[to] = backs++;
        }
    static uint32_t dist[N];
    static struct { uint32_t d; int i; } heap[N * LINKS + 1];
    memset(slot, 0xFF, (size_t)N * N);
    for (int to = 0; to < n; to++) {
        for (int i = 0; i < n; i++) dist[i] = UINT32_MAX;
        int size = 1;
        dist[to] = 0, heap[0].d = 0, heap[0].i = to;
        while (size) {
            uint32_t d = heap[0].d;
            int i = heap[0].i, at = 0;
            size--;
            for (int c; (c = 2 * at + 1) < size; at = c) {
                if (c + 1 < size && heap[c + 1].d < heap[c].d) c++;
                if (heap[size].d <= heap[c].d) break;
                heap[at] = heap[c];
            }
            heap[at] = heap[size];
            if (d != dist[i]) continue;
            for (int b = first[i]; b >= 0; b = back[b][2]) {
                int from = back[b][0];
                uint32_t e = d + (uint32_t)back[b][1];
                if (e >= dist[from]) continue;
                dist[from] = e;
                for (at = size++; at > 0 && heap[(at - 1) / 2].d > e; at = (at - 1) / 2) heap[at] = heap[(at - 1) / 2];
                heap[at].d = e, heap[at].i = from;
            }
        }
        for (int i = 0; i < n; i++) {
            uint32_t best = UINT32_MAX;
            for (int k = 0; i != to && k < p[i].count; k++) {
                if (!len[i][k] || dist[p[i].next[k]] == UINT32_MAX) continue;
                uint32_t d = dist[p[i].next[k]] + len[i][k];
                if (d < best) best = d, slot[i * N + to] = (uint8_t)k; /* (as long: the first link) */
            }
        }
    }
}

/* the table as the points are now; each step of a battle, before the computer cars move, and at the arena's load */
void mod_arena_ways_step(void)
{
    int n = (int32_t)mem_r32(&M.cpu, ROUTE_COUNT);
    if (n <= OLD || n > N) return;
    uint32_t slots, built, targets;
    find(&slots, &built, &targets);
    if (!slots) return;
    uint32_t mark = points_mark(n);
    if (table_mark(slots) == mark && (int32_t)mem_r32(&M.cpu, built) == n) return;
    int k = 0;
    while (k < KEPT && !(kept[k].slot && kept[k].mark == mark && kept[k].points == n)) k++;
    if (k == KEPT) {
        k = kept_next, kept_next = (kept_next + 1) % KEPT;
        if (!kept[k].slot && !(kept[k].slot = malloc((size_t)N * N))) return; /* (none: the game walks the links itself) */
        uint64_t t0 = SDL_GetTicksNS();
        make(n, kept[k].slot);
        kept[k].mark = mark, kept[k].points = n;
        for (uint32_t i = 0; i < 4; i++) kept[k].slot[i * (N + 1)] = (uint8_t)(mark >> (8 * i));
        int none = 0;
        for (int i = 0; i < n; i++)
            for (int j = 0; j < n; j++) none += i != j && kept[k].slot[i * N + j] == 0xFF;
        fprintf(stderr, "mod arena: the ways between %d route points worked out in %.1f ms (%d of %d pairs with no way)\n", n,
                (double)(SDL_GetTicksNS() - t0) / 1e6, none, n * (n - 1));
    }
    for (uint32_t i = 0; i < (uint32_t)N * N; i++) mem_w8(&M.cpu, slots + i, kept[k].slot[i]);
    mem_w32(&M.cpu, built, (uint32_t)n);
}
/* at the load: the sections' link targets as the GRP has them (its third table; the points past 127 it cannot name) */
void mod_arena_ways_load(void)
{
    uint32_t slots, built, targets;
    find(&slots, &built, &targets);
    if (!slots) return;
    for (uint32_t i = 0; i < 1225; i++) mem_w16(&M.cpu, targets + 2 * i, (uint16_t)(int8_t)mem_r8(&M.cpu, GRP_LINKS + i));
    mod_arena_ways_step();
}
