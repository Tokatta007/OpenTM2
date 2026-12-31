/* No wobble (Video > Wobble, gte.c): the near-polygon pass.
 *
 * The model emitter (800CDC54) defers a polygon nearer than a threshold (the
 * scratchpad's +0x40: 70, 20 in split screen) to renderNearPolys (80154690),
 * which cuts it at screen-space midpoints from the integer coordinates: on the
 * PS1 that hides the affine texture warp up close. With perspective-correct
 * textures (wobble "none") nothing needs cutting, and cut pieces would lose
 * their precise vertices, so the threshold is 0 while the emitter runs: every
 * polygon goes to the order table whole, at its depth, as the far ones do. */
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
uint64_t vp_gv(void); /* vplus/fixes.c: the gameplay clock */

#define NEAR_OTZ 0x1F800040u /* the emitter's near threshold (scratchpad) */

extern int gte_precise_on;
/* The car select's car (ui/options.c sets it around its draw): its polygons over 4 times the order-table slots. The
 * emitter's slot is the polygon's deepest SZ >> its mesh entry's shift (+0x10 of each 32-byte entry, renderWorldShift
 * 3: 8 depth units a slot); a car took only ~25 slots, so a small part and the body by it shared one and swapped as it
 * turned (Mr. Slam's rear stand flickering in the 4-player car select, the user). The walker rebuilds the entries for
 * every draw: nothing to put back. */
int vp_emit_fine;
void F_800CDC54_orig(CPU *c);
/* The draw entries each car's scene object queued in this view (renderWalkModel's queue pointer, the scratchpad's
 * renderCtx +0x20, before and after its walk): vp_ModelEmit emits them on their own, so the packets of each car's model
 * are known (runtime/gpu.c gpu_car_range). */
enum { WALKED_MAX = 48 };
static struct { uint32_t f, l; int id; } walked[WALKED_MAX];
static int walked_n;
static int car_id_of(uint32_t obj) /* 1..16 a human's, 17.. a computer car's; -1 a view's sky; 0 neither */
{
    if (!obj) return 0;
    for (int v = 0; v < 4; v++)
        if (mem_r32(&M.cpu, RB_viewFollowObjects + 4u * (uint32_t)v) == obj) return -1; /* (viewFollowObjects: the sky) */
    int h = (int)mem_r32(&M.cpu, GA(0x80181014u)), a = (int)mem_r32(&M.cpu, GA(0x8018101Cu)); /* humanCarTotal, aiCarTotal */
    for (int i = 0; i < h && i < 16; i++)
        if (mem_r32(&M.cpu, RB_humanCarObjects + 4u * (uint32_t)i) == obj) return i + 1;
    for (int i = 0; i < a && i < 32; i++)
        if (mem_r32(&M.cpu, GA(0x80188B38u) + 4u * (uint32_t)i) == obj) return 17 + i; /* (aiCarObjects) */
    return 0;
}
/* The hit detection's walk of an object's collision tree (hdpWalk 8014EA60: the node in r8, the object at the
 * scratchpad's +0xAC; its push 8014EF3C: a child in r4). The user's 2026-12-15 game froze in it as a level came up: a
 * tree with an empty child or one that leads back into itself never ends. An empty child, or one outside memory, is
 * left out (the game reads address 0 as a node), and a walk of HIT_WALK_MAX nodes ends. Logged with the object, so the
 * cause can be found. */
void F_8014EA60_orig(CPU *c);
void F_8014EF3C_orig(CPU *c);
enum { HIT_WALK_MAX = 100000 };
static int hit_walk_n, hit_walk_said;
static int hit_node_ok(uint32_t n) { return n - 0x80000000u < 0x01000000u && !(n & 3); }
static void hit_walk_log(CPU *c, const char *what, uint32_t node)
{
    if (hit_walk_said++ >= 20) return;
    uint32_t obj = mem_r32(c, c->r[16] + 0xAC);
    fprintf(stderr, "hit walk: %s: node %08X under %08X (%08X %08X %08X), object %08X (%s %d, model %08X), %d nodes\n", what, node,
            c->r[8], hit_node_ok(c->r[8]) ? mem_r32(c, c->r[8]) : 0, hit_node_ok(c->r[8]) ? mem_r32(c, c->r[8] + 4) : 0,
            hit_node_ok(c->r[8]) ? mem_r32(c, c->r[8] + 8) : 0, obj, car_id_of(obj) > 0 ? "car" : "not a car", car_id_of(obj),
            hit_node_ok(obj) ? mem_r32(c, obj + 0x11C) : 0, hit_walk_n);
}
void vp_HitWalk(CPU *c)
{
    hit_walk_n = 0;
    if (!hit_node_ok(c->r[8])) { hit_walk_log(c, "a bad tree, left out", c->r[8]); return; }
    F_8014EA60_orig(c);
}
void vp_HitWalkPush(CPU *c)
{
    if (hit_node_ok(c->r[4]) && ++hit_walk_n <= HIT_WALK_MAX) { F_8014EF3C_orig(c); return; }
    if (hit_walk_n <= HIT_WALK_MAX) hit_walk_log(c, "a bad child, left out", c->r[4]);
    else if (hit_walk_n == HIT_WALK_MAX + 1) hit_walk_log(c, "a tree with no end, cut", c->r[4]);
}
void F_801526CC_orig(CPU *c);
void vp_WalkModel(CPU *c)
{
    static int deep;
    uint32_t obj = c->r[4], f = mem_r32(c, 0x1F800020u);
    deep++;
    F_801526CC_orig(c);
    deep--;
    if (deep) return;
    uint32_t l = mem_r32(c, 0x1F800020u);
    int id = l > f ? car_id_of(obj) : 0;
    if (id && walked_n < WALKED_MAX) walked[walked_n].f = f, walked[walked_n].l = l, walked[walked_n++].id = id;
}
static void emit_cars(CPU *c);
/* the draw entries [f, l) moved to `to` (before them), the ones between moved up after them; the walks' ranges with them */
static void entries_to(CPU *c, uint32_t to, uint32_t f, uint32_t l)
{
    static uint8_t moved[2048 * 32];
    uint32_t s = l - f, d = f - to;
    if (l <= f || f <= to || s > sizeof moved) return;
    for (uint32_t i = 0; i < s; i += 4) *(uint32_t *)(moved + i) = mem_r32(c, f + i); /* (memcpy: aligned) */
    for (uint32_t a = f; a > to; a -= 4) mem_w32(c, a - 4 + s, mem_r32(c, a - 4));
    for (uint32_t i = 0; i < s; i += 4) mem_w32(c, to + i, *(uint32_t *)(moved + i));
    for (int j = 0; j < walked_n; j++)
        if (walked[j].f >= f && walked[j].l <= l) walked[j].f -= d, walked[j].l -= d;
        else if (walked[j].f >= to && walked[j].l <= f) walked[j].f += s, walked[j].l += s;
}
enum { OT_BYTES = 4096 * 4 }; /* (the emitter's order table) */
void vp_ModelEmit(CPU *c)
{
    static int off = -1;
    if (off < 0) off = getenv("TM2PC_NO_FINE_SORT") != NULL; /* (tests: as before) */
    { /* a draw entry whose mesh, vertices or primitives lie outside memory: left out (the user's 2026-11-09 co-op, Dark
       * Tooth's phase: both machines' emitter walked garbage at FDA1F150 and froze, one after the other; decomp
       * request 110 (PLAYTEST_ANSWERS.md)). Logged, so the object can be found. */
        uint32_t entries = c->r[5];
        int count = (int)c->r[6];
        static int said;
        for (int i = 0; i < count && i < 4096; i++) {
            uint32_t e = entries + 32u * (uint32_t)i, mesh = mem_r32(c, e);
            int bad = !mem_direct(c, mesh, 0x1C);
            if (!bad) {
                uint32_t verts = mem_r32(c, mesh + 4), prims = mem_r32(c, mesh + 0xC);
                bad = (verts && !mem_direct(c, verts, 8)) || (prims && !mem_direct(c, prims, 4));
                /* a mesh's primitives follow its header (+0x2C; +0x58 for the longer one), on the disc and in every test
                 * run (2026-11-25: the arenas, the cars, Minion's and Dark Tooth's phases): a pointer elsewhere, though in
                 * memory, is a damaged mesh (request 122's word written over, an absolute value), and its garbage drawn
                 * took the graphics driver down (Navi's and Terry's Minion phase, 2026-11-24). Left out and logged: the
                 * step and the mesh, to find what wrote it */
                /* (models of the port's own lay theirs elsewhere: the copies of far meshes with sprites or beams, their
                 * sizes scaled, at +48 (decomp request 61, portFarSprites), and Antarctica's Santa (vplus/fixes.c, his
                 * PC model, 0x80CFC000 on) at +220. Taken for damaged until 2026-12-06: far sprites missing at Far and
                 * Farthest, and Santa unseen since 2026-11-25) */
                static uint32_t far_copies = 1;
                if (far_copies == 1) far_copies = port_sym("portFarSprites");
                if (!bad && prims == mesh + 0x30 && far_copies && mesh - far_copies < 0x40000u) prims = 0;
                /* (Paris's church roof, hidden from below: two copies of its meshes' headers, the primitives the nave's own.
                 * Taken for damaged until 2026-12-21: a roof missing, and the log's lines) */
                static uint32_t roof = 1;
                if (roof == 1) roof = port_sym("portHiddenRoof");
                if (!bad && roof && mesh - roof < 0xACu) prims = 0; /* (struct TM2PortHiddenRoof: its two headers at +0x54 and +0x80; the second one was taken for damaged until 2026-12-28) */
                if (!bad && mesh - 0x80CFC000u < 0x1000u && prims - 0x80CFC000u < 0x1000u && prims > mesh) prims = 0;
                /* (a skin's shot with its car's trail, mod_specials.c's SKIN_SHOT_RAM: copies of the stock shot's mesh
                 * headers, the primitives the stock mesh's own) */
                if (!bad && mesh - 0x80CAA000u < 0x5000u) prims = 0;
                if (!bad && prims && prims != mesh + 0x2C && prims != mesh + 0x58) {
                    static int told;
                    if (told++ < 20)
                        fprintf(stderr, "emitter: mesh %08X damaged: prims %08X (%+d, not +44 or +88), verts %08X, at VBlank %llu, "
                                "step %llu\n", mesh, prims, (int)(prims - mesh), verts, (unsigned long long)M.vblanks,
                                (unsigned long long)vp_gv());
                    bad = 1;
                }
            }
            if (!bad) continue;
            if (said++ < 20)
                fprintf(stderr, "emitter: draw entry %d of %d left out: mesh %08X (verts %08X, prims %08X), entry %08X %08X %08X\n",
                        i, count, mesh, mem_direct(c, mesh, 0x1C) ? mem_r32(c, mesh + 4) : 0,
                        mem_direct(c, mesh, 0x1C) ? mem_r32(c, mesh + 0xC) : 0, mem_r32(c, e + 0x14), mem_r32(c, e + 0x18),
                        mem_r32(c, e + 0x1C));
            for (int j = i; j + 1 < count; j++) /* (the rest moved down one) */
                for (uint32_t w = 0; w < 32; w += 4) mem_w32(c, entries + 32u * (uint32_t)j + w, mem_r32(c, entries + 32u * (uint32_t)(j + 1) + w));
            for (int k = 0; k < walked_n; k++) { /* (the walks' entries after it moved down with them) */
                if (walked[k].f > e) walked[k].f -= 32;
                if (walked[k].l > e) walked[k].l -= 32;
            }
            count--, i--;
        }
        c->r[6] = (uint32_t)count;
    }
    if (vp_emit_fine && !off) {
        uint32_t entries = c->r[5];
        int count = (int)c->r[6];
        for (int i = 0; i < count && i < 280; i++) {
            uint32_t at = entries + 32u * (uint32_t)i + 0x10;
            int shift = (int)mem_r32(c, at) - vp_emit_fine;
            mem_w32(c, at, (uint32_t)(shift < 0 ? 0 : shift));
        }
    }
    /* A frame that fills the packet buffer emitted again with the sky's and the objects' entries first (Gibbers's grey
     * Cyburbia sky, 2026-12-06). The emitter stops where the buffer is full, and what was walked last was cut: the sky,
     * walked after the level and the world models, and the objects after it (the cars, the pickups). The whole sky the
     * clear color and the car being watched gone, for a frame or a few (15 computer cars on Cyburbia at Farthest, the
     * camera turned to a crowded part, before Farthest's detail budget steps down). Now on such a frame the order table
     * and the packet cursor are put back as they were and the entries emitted again, the sky's and the objects' first
     * (in their order), then the level's: the level's last pieces (its far bands) are what is cut. On such a frame an
     * object or the sky is drawn over the level's polygons in an order-table slot they share (the first emitted is
     * drawn last in a slot); every other frame exactly as before. Tests: TM2PC_NO_SKY_FIRST=1, as before;
     * TM2PC_FULL_LOG=1, the frames emitted again */
    static int no_sky = -1, log = -1;
    if (no_sky < 0) no_sky = getenv("TM2PC_NO_SKY_FIRST") != NULL, log = getenv("TM2PC_FULL_LOG") != NULL;
    uint32_t db = c->r[4], entries = c->r[5], end = entries + 32u * c->r[6], sky = 0;
    for (int k = 0; k < walked_n && !no_sky; k++) {
        uint32_t f = walked[k].f, l = walked[k].l;
        if (walked[k].id == -1 && f > entries && l <= end && l > f && !((f - entries) % 32) && !((l - f) % 32) &&
            car_id_of(mem_r32(c, f + 0x14)) == -1) { /* (+0x14: the entry's object, the sky's own) */
            sky = f;
            break;
        }
    }
    uint8_t *ot = sky && mem_direct(c, db, 16) ? mem_direct(c, mem_r32(c, db), OT_BYTES) : NULL;
    static uint8_t ot_kept[OT_BYTES];
    static struct { uint32_t f, l; int id; } walked_kept[WALKED_MAX];
    uint32_t r4 = c->r[4], r5 = c->r[5], r6 = c->r[6], r7 = c->r[7], cur0 = 0;
    int kept_n = walked_n;
    if (ot) {
        memcpy(ot_kept, ot, OT_BYTES), memcpy(walked_kept, walked, sizeof walked);
        cur0 = mem_r32(c, db + 8);
    }
    uint32_t from = mem_direct(c, db, 16) ? mem_r32(c, db + 8) : 0;
    for (int again = 0; again < 2; again++) {
        if (gte_precise_on < 2) {
            walked_n = 0;
            F_800CDC54_orig(c);
        } else
            emit_cars(c);
        if (again || !ot || mem_r32(c, db + 8) <= mem_r32(c, db + 12)) break; /* (the buffer not run out) */
        memcpy(ot, ot_kept, OT_BYTES), memcpy(walked, walked_kept, sizeof walked), walked_n = kept_n;
        mem_w32(c, db + 8, cur0);
        static uint32_t stats = 1; /* (what the first try left out, not counted: decomp request 138) */
        if (stats == 1) stats = port_sym("portPacketViews") ? port_sym("portRenderStats") : 0;
        if (stats) mem_w32(c, stats + 8, 0), mem_w32(c, stats + 12, 0);
        c->r[4] = r4, c->r[5] = r5, c->r[6] = r6, c->r[7] = r7;
        entries_to(c, entries, sky, end);
        if (gte_precise_on >= 2) {
            void gpu_car_ranges_forget(uint32_t a, uint32_t b);
            gpu_car_ranges_forget(cur0, mem_r32(c, db + 12) + 0x1000);
        }
        if (log)
            fprintf(stderr, "full view: VBlank %llu, emitted again with %u sky and objects' entries of %u first\n",
                    (unsigned long long)M.vblanks, (end - sky) / 32, r6);
    }
    void seams_emitted(uint32_t a, uint32_t b); /* ground_seams.c */
    if (from && gte_precise_on >= 2 && !vp_emit_fine) seams_emitted(from, mem_r32(c, db + 8));
}
/* the draw entries [a, b) of one car, each emitted on its own: their packets are a piece's (gpu_car_range) */
static struct { uint32_t a, b, mesh; int id; } piece[1024];
static int piece_n;
static void emit_pieces(CPU *c, uint32_t a, uint32_t b, int car)
{
    uint32_t r4 = c->r[4], r7 = c->r[7], db = r4;
    if (a >= b) { /* (no entries: still called, it empties the near polygons' list, which the game's next step goes through:
                   * the last one's was, over other memory, and car select stood still on Dark Tooth: 2026-12-30) */
        c->r[4] = r4, c->r[5] = a, c->r[6] = 0, c->r[7] = r7;
        F_800CDC54_orig(c);
        return;
    }
    for (int k = 0; a < b; a += 32, k++) {
        uint32_t at = mem_r32(c, db + 8), mesh = mem_r32(c, a);
        c->r[4] = r4, c->r[5] = a, c->r[6] = 1, c->r[7] = r7;
        F_800CDC54_orig(c);
        uint32_t to = mem_r32(c, db + 8);
        if (to <= at || piece_n >= (int)(sizeof piece / sizeof piece[0])) continue;
        piece[piece_n].a = at, piece[piece_n].b = to, piece[piece_n].mesh = mesh;
        piece[piece_n++].id = car * CAR_PIECES + (k < CAR_PIECES ? k : CAR_PIECES - 1);
    }
}
static void emit_cars(CPU *c)
{
    piece_n = 0;
    uint32_t near = mem_r32(c, NEAR_OTZ);
    mem_w32(c, NEAR_OTZ, 0);
    /* each car's draw entries (vp_WalkModel) emitted on their own, so the packets each car's model got are known
     * (runtime/gpu.c gpu_car_range: a car's model drawn in the PS1's order) */
    uint32_t db = c->r[4], entries = c->r[5], end = entries + 32u * c->r[6];
    struct { uint32_t f, l; int id; } car[WALKED_MAX];
    int nc = 0;
    if (mem_direct(c, db, 16))
        for (int k = 0; k < walked_n; k++) {
            uint32_t f = walked[k].f, l = walked[k].l;
            if (walked[k].id <= 0 || f < entries || l > end || l <= f || (f - entries) % 32 || (l - f) % 32) continue;
            int i = nc++;
            while (i > 0 && car[i - 1].f > f) car[i] = car[i - 1], i--; /* (by place) */
            car[i].f = f, car[i].l = l, car[i].id = walked[k].id;
        }
    walked_n = 0;
    if (vp_emit_fine && mem_direct(c, db, 16)) {
        /* car select: all this draw emits is one turning car, drawn in its own order as in a battle (Mr. Slam's number is a
         * plate right over the same number mirrored, Grasshopper's sides too: the depth test alone picked either as they
         * turned, the user's 2026-12-30). An id for each draw: 2-4 players' cars are in one frame */
        void gpu_car_ranges_forget(uint32_t a, uint32_t b), gpu_car_range(uint32_t a, uint32_t b, int id, uint32_t mesh);
        static unsigned turn;
        uint32_t start = mem_r32(c, db + 8);
        if (mem_r32(c, db + 12) > start) gpu_car_ranges_forget(start, mem_r32(c, db + 12) + 0x1000);
        emit_pieces(c, entries, end, 56 + (int)(turn++ & 7)); /* (a battle's: 1..48) */
        for (int i = 0; i < piece_n; i++) gpu_car_range(piece[i].a, piece[i].b, piece[i].id, piece[i].mesh);
        mem_w32(c, NEAR_OTZ, near);
        return;
    }
    for (int i = 1; i < nc; i++) /* (overlapping: not a car's own, left as one call) */
        if (car[i].f < car[i - 1].l) nc = 0;
    /* the ranges of an earlier frame from here to the buffer's end forgotten first, with no car in the view too: the
     * level's packets in an old car's place were drawn as that car's layers, the later one over the nearer (Suburbs'
     * white towers through the trench's wall: the user's playtest, 2026-12-18) */
    void gpu_car_ranges_forget(uint32_t a, uint32_t b), gpu_car_range(uint32_t a, uint32_t b, int id, uint32_t mesh);
    if (mem_direct(c, db, 16) && mem_r32(c, db + 12) > mem_r32(c, db + 8)) gpu_car_ranges_forget(mem_r32(c, db + 8), mem_r32(c, db + 12) + 0x1000);
    if (!nc) {
        F_800CDC54_orig(c);
    } else {
        uint32_t r4 = c->r[4], r7 = c->r[7], from = entries, start = mem_r32(c, db + 8);
        for (int i = 0; i <= nc; i++) {
            for (int part = 0; part < 2; part++) { /* (the entries before the car, then the car's) */
                uint32_t a = part ? (i < nc ? car[i].f : end) : from, b = part ? (i < nc ? car[i].l : end) : (i < nc ? car[i].f : end);
                if (part && i == nc) break;
                c->r[4] = r4, c->r[7] = r7;
                if (part) emit_pieces(c, a, b, car[i].id), from = b;
                else if (b > a) {
                    c->r[4] = r4, c->r[5] = a, c->r[6] = (b - a) / 32, c->r[7] = r7;
                    F_800CDC54_orig(c);
                }
            }
        }
        gpu_car_ranges_forget(start, mem_r32(c, db + 8));
        for (int i = 0; i < piece_n; i++) gpu_car_range(piece[i].a, piece[i].b, piece[i].id, piece[i].mesh);
    }
    mem_w32(c, NEAR_OTZ, near);
}
