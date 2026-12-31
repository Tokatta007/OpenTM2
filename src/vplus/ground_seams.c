/* Ground tiles that overlap their neighbors a little, one always over the other (GitHub issue 157, CutterXYZ's report).
 *
 * Los Angeles's concrete is laid as separate squares, each about a world unit over the next one's edge, at the very same
 * height (3,000 such pairs, its lower detail levels with it). Nothing in the level says which is on top: the PS1 drew
 * them in its order table's order, by each one's deepest corner, and the depth test here goes by the same slots. So the
 * line between two columns of squares was at the left one's edge in one row and at the right one's in the next, and changed
 * as the camera moved: it wiggled ahead of the car. Now the one with the lower x is always on top, and of two in a column
 * the one with the lower y, so a whole line is one column's edge.
 *
 * seams_scan finds the squares in the arena's model as it comes up, on this machine only (nothing in the game's memory is
 * changed). A polygon being drawn is found by its place: its corners are taken back from the screen through its view's
 * camera (seams_factor, runtime/gpu.c). Its depth is then its own times a factor by where it is from the camera, in place of
 * its slot's: a little more for each square farther along x and y. Counted from the camera the steps stay small, however
 * far the grid goes, and which of two is on top never changes with it.
 *
 * Only level polygons of an arena's fixed parts, at one height. A square with another flat polygon lying on it (road lines,
 * marks) keeps its slot's depth: the slots say which of those is on top. Tests: TM2PC_NO_SEAMS=1, as before;
 * TM2PC_SEAMS_LOG=1; TM2PC_PRECISE_SHOW=4, the squares found tinted */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "world_marks.h"

uint32_t mod_arena_level_base(void); /* mods/mod_arena.c: where the arena's model file is */

enum { CELL = 512, KEYS = 8192, FIND_CELL = 64 };
#define FILE_BUILT_FOR 0x80019C40u

enum { LEVELS = 4 };
typedef struct { uint32_t node; float lo, hi, at[3]; } Level; /* a detail switch, its place, and how far from it this level is drawn */
typedef struct {
    float x[4], y[4]; /* around, counter-clockwise */
    float x0, y0, x1, y1, z, cx, cy, area;
    Level at[LEVELS]; /* the detail levels it is in, outermost first */
    uint32_t tex; /* its first texture word (its image and colors), 0 untextured */
    uint8_t levels, n, clear /* seen through, or a part that changes: never ordered itself */, tagged, covered;
} Flat;
typedef struct { float x, y, z, size; uint32_t tex; int next; } Tag;

static Flat *flat;
static int flat_n, flat_max;
static int pairs;
static Tag *tag;
static int tag_n, tag_head[KEYS];
static int dirty = 1;

static uint32_t rd(uint32_t a) { return mem_r32(&M.cpu, a); }
static int32_t rs(uint32_t a) { return (int32_t)mem_r32(&M.cpu, a); }
static int rh(uint32_t a) { return (int16_t)mem_r16(&M.cpu, a); }
static int inside(uint32_t a, uint32_t n) { return !(a & 3) && mem_direct(&M.cpu, a, n) != NULL; }

typedef struct { uint32_t node; int levels, moving; Level at[LEVELS]; float m[3][3], t[3]; } Walk;

static void place(const Walk *w, const float p[3], float o[3])
{
    for (int k = 0; k < 3; k++) o[k] = w->m[k][0] * p[0] + w->m[k][1] * p[1] + w->m[k][2] * p[2] + w->t[k];
}
static void add_mesh(const Walk *w)
{
    uint32_t verts = rd(w->node + 4), prim = rd(w->node + 0xC), count = rd(w->node + 0x10);
    for (uint32_t i = 0; i < count && i < 20000; i++) {
        if (!inside(prim, 20)) return;
        uint32_t head = rd(prim), ctl = rd(prim + 12), op = rd(prim + 16) >> 24, len = head >> 16 & 255;
        int nv = (int)(ctl >> 16 & 7);
        uint32_t at = prim + 16 + 4 * (head >> 8 & 255), tex = (op & 4) && inside(at, 4) ? rd(at) : 0;
        if (nv == 3 || nv == 4) {
            float p[4][3];
            int ok = 1;
            for (int k = 0; k < nv && ok; k++) {
                uint32_t v = verts + 8u * (uint32_t)(rh(prim + 4 + 2 * (uint32_t)k) & 0x7FFF);
                if (!(ok = inside(v, 8))) break;
                float q[3] = {(float)rh(v), (float)rh(v + 2), (float)rh(v + 4)};
                place(w, q, p[k]);
                ok = fabsf(p[k][2] - p[0][2]) <= 1;
            }
            if (ok && flat_n == flat_max) {
                int max = flat_max ? flat_max * 2 : 8192;
                Flat *f = realloc(flat, (size_t)max * sizeof *f);
                if (!f) return;
                flat = f, flat_max = max;
            }
            if (ok) {
                static const int around[4] = {0, 1, 3, 2};
                Flat f = {.n = (uint8_t)nv, .z = p[0][2], .clear = (op & 2) != 0 || w->moving, .tex = tex, .levels = (uint8_t)w->levels};
                memcpy(f.at, w->at, sizeof f.at);
                for (int k = 0; k < nv; k++) {
                    int c = nv == 4 ? around[k] : k;
                    f.x[k] = p[c][0], f.y[k] = p[c][1];
                    f.cx += f.x[k] / (float)nv, f.cy += f.y[k] / (float)nv;
                    if (!k || f.x[k] < f.x0) f.x0 = f.x[k];
                    if (!k || f.x[k] > f.x1) f.x1 = f.x[k];
                    if (!k || f.y[k] < f.y0) f.y0 = f.y[k];
                    if (!k || f.y[k] > f.y1) f.y1 = f.y[k];
                }
                for (int k = 0; k < nv; k++) f.area += f.x[k] * f.y[(k + 1) % nv] - f.x[(k + 1) % nv] * f.y[k];
                f.area /= 2;
                if (f.area < 0) {
                    f.area = -f.area;
                    for (int k = 0; k < nv / 2; k++) {
                        float a = f.x[k], b = f.y[k];
                        f.x[k] = f.x[nv - 1 - k], f.y[k] = f.y[nv - 1 - k];
                        f.x[nv - 1 - k] = a, f.y[nv - 1 - k] = b;
                    }
                }
                if (f.area > 16) flat[flat_n++] = f;
            }
        }
        if (!len) return;
        prim += 4 * len;
    }
}
/* the arena's model tree, its fixed parts (the decomp's FILE_FORMATS.md 2.4) */
static void walk_tree(void)
{
    enum { DEEP = 4096 };
    static Walk st[DEEP];
    uint32_t base = mod_arena_level_base(), moved = base - FILE_BUILT_FOR;
    int n = 0, visits = 0;
    if (!inside(base, 0x20) || rd(base) != 0x50535844u) return;
    uint32_t roots = rd(base + 0x18);
    for (uint32_t i = 0; i < roots && i < 32; i++) {
        uint32_t at = rd(base + 0x1C + 4 * i);
        if (moved && inside(base + 0x14, 4) && rd(base + 0x14) == FILE_BUILT_FOR + 0x18) at += moved; /* (its pointers as built) */
        st[n++] = (Walk){at, 0, 0, {{0}}, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {0, 0, 0}};
    }
    while (n > 0 && visits++ < 400000) {
        Walk w = st[--n], k = w;
        uint32_t o = w.node, list = 0;
        int kids = 0;
        if (!inside(o, 0x30)) continue;
        uint32_t w0 = rd(o);
        switch (w0 & 255) {
        case 0: add_mesh(&w); continue;
        case 1: kids = rd(o + 0x14) & 255, list = o + 0x18; break;
        case 2:
            for (int i = 0, c = rs(o + 0x10); i < c && i < 32; i++) {
                uint32_t r = rd(o + 0x14 + 4 * (uint32_t)i);
                if (!inside(r, 12)) continue;
                k.node = rd(r + 8), k.levels = w.levels;
                if (k.levels < LEVELS) { /* (its distances are kept squared, in eighths of these units) */
                    Level *l = &k.at[k.levels++];
                    float c[3] = {(float)rs(o + 4), (float)rs(o + 8), (float)rs(o + 12)};
                    l->node = o, l->lo = 8 * sqrtf((float)rd(r + 4)), l->hi = 8 * sqrtf((float)rd(r));
                    place(&w, c, l->at);
                }
                if (n < DEEP) st[n++] = k; /* (every detail level: its squares lie over each other too) */
            }
            continue;
        case 4: {
            float T[3] = {(float)rs(o + 4), (float)rs(o + 8), (float)rs(o + 12)};
            place(&w, T, k.t);
            kids = rd(o + 0x10) >> 16 & 255, list = o + 0x14;
            break;
        }
        case 5: {
            float T[3] = {(float)rs(o + 0x18), (float)rs(o + 0x1C), (float)rs(o + 0x20)};
            place(&w, T, k.t);
            for (int a = 0; a < 3; a++) /* (a child's frame is turned by the transpose) */
                for (int b = 0; b < 3; b++) {
                    k.m[a][b] = 0;
                    for (int e = 0; e < 3; e++) k.m[a][b] += w.m[a][e] * (float)rh(o + 4 + 2 * (uint32_t)(b * 3 + e)) / 4096.0f;
                }
            kids = rd(o + 0x24) >> 16 & 255, list = o + 0x28;
            break;
        }
        case 11: k.node = rd(o + 8); if (n < DEEP) st[n++] = k; continue;
        case 12: kids = rd(o + 4) >> 16, list = o + 8; break;
        case 3: kids = rd(o + 8) >> 24, list = o + 0x20, k.moving = 1; break; /* (animated, or chosen in play: what may lie on the ground) */
        case 9: kids = rd(o + 4) >> 16 & 255, list = o + 0x10, k.moving = 1; break;
        default: continue;
        }
        for (int i = 0; i < kids && n < DEEP; i++) {
            if (!inside(list + 4 * (uint32_t)i, 4)) break;
            k.node = rd(list + 4 * (uint32_t)i);
            st[n++] = k;
        }
    }
}
/* how much two flat polygons share (one cut by the other's sides) */
static float shared(const Flat *a, const Flat *b)
{
    float x[16], y[16], u[16], v[16];
    int n = a->n;
    memcpy(x, a->x, sizeof a->x), memcpy(y, a->y, sizeof a->y);
    for (int i = 0; i < b->n; i++) {
        float ax = b->x[i], ay = b->y[i], dx = b->x[(i + 1) % b->n] - ax, dy = b->y[(i + 1) % b->n] - ay;
        int m = 0;
        for (int j = 0; j < n; j++) {
            int e = (j + 1) % n;
            float c = dx * (y[j] - ay) - dy * (x[j] - ax), d = dx * (y[e] - ay) - dy * (x[e] - ax);
            if (c >= 0 && m < 16) u[m] = x[j], v[m++] = y[j];
            if (((c > 0 && d < 0) || (c < 0 && d > 0)) && m < 16)
                u[m] = x[j] + (x[e] - x[j]) * c / (c - d), v[m] = y[j] + (y[e] - y[j]) * c / (c - d), m++;
        }
        n = m;
        if (n < 3) return 0;
        memcpy(x, u, sizeof x), memcpy(y, v, sizeof y);
    }
    float s = 0;
    for (int i = 0; i < n; i++) s += x[i] * y[(i + 1) % n] - x[(i + 1) % n] * y[i];
    return fabsf(s) / 2;
}
/* can both be drawn from one place? Not two levels of one switch, and not two switches' whose distances don't allow it
 * (Draw Distance's Far moves the levels farther out, which allows less) */
static int together(const Flat *a, const Flat *b)
{
    for (int i = 0; i < a->levels; i++)
        for (int j = 0; j < b->levels; j++) {
            const Level *p = &a->at[i], *q = &b->at[j];
            float x = p->at[0] - q->at[0], y = p->at[1] - q->at[1], z = p->at[2] - q->at[2], d = sqrtf(x * x + y * y + z * z);
            if (p->node == q->node) d = 0;
            if (p->lo >= q->hi + d || q->lo >= p->hi + d) return 0;
        }
    return 1;
}
static void pair(int i, int j)
{
    Flat *a = &flat[i], *b = &flat[j];
    float dz = fabsf(a->z - b->z);
    if (dz > 32 || a->x1 <= b->x0 || b->x1 <= a->x0 || a->y1 <= b->y0 || b->y1 <= a->y0) return;
    float s = shared(a, b);
    if (s < 8) return;
    if (!together(a, b)) return;
    if (s > 0.2f * (a->area < b->area ? a->area : b->area)) { a->covered = b->covered = 1; return; }
    if (dz > 1 || a->clear || b->clear) return;
    pairs++;
    a->tagged = b->tagged = 1;
}
/* the square at a place (a little off: it comes back from the screen), of that size and image: its tag, or -1 */
static int find(double x, double y, double z, double size, uint32_t tex)
{
    int gx = (int)floor((x - FIND_CELL / 2) / FIND_CELL), gy = (int)floor((y - FIND_CELL / 2) / FIND_CELL);
    for (int q = 0; q < 4; q++) { /* (the four cells around it) */
        uint32_t k = ((uint32_t)(gx + (q & 1)) * 73856093u ^ (uint32_t)(gy + (q >> 1)) * 19349663u) % KEYS;
        for (int i = tag_head[k]; i >= 0; i = tag[i].next)
            if (tag[i].tex == tex && fabs(tag[i].x - x) < 24 && fabs(tag[i].y - y) < 24 && fabs(tag[i].z - z) < 24 &&
                fabs(tag[i].size - size) < 48)
                return i;
    }
    return -1;
}
static void seams_scan(void)
{
    static int log = -1;
    if (log < 0) log = getenv("TM2PC_SEAMS_LOG") != NULL;
    flat_n = pairs = tag_n = 0;
    memset(tag_head, -1, sizeof tag_head);
    walk_tree();
    if (!flat_n) return;
    /* the pairs, by a grid's cells: a polygon is in each cell it touches, a pair looked at in the first they share */
    static int head[KEYS];
    typedef struct { int f, next, cx, cy; } In;
    In *in = NULL;
    int in_n = 0, in_max = 0;
    memset(head, -1, sizeof head);
    for (int i = 0; i < flat_n; i++) {
        Flat *f = &flat[i];
        int gx0 = (int)floorf(f->x0 / CELL), gx1 = (int)floorf(f->x1 / CELL), gy0 = (int)floorf(f->y0 / CELL), gy1 = (int)floorf(f->y1 / CELL);
        if ((gx1 - gx0 + 1) * (gy1 - gy0 + 1) > 256) continue; /* (a sea under everything) */
        for (int gx = gx0; gx <= gx1; gx++)
            for (int gy = gy0; gy <= gy1; gy++) {
                uint32_t k = ((uint32_t)gx * 73856093u ^ (uint32_t)gy * 19349663u) % KEYS;
                for (int e = head[k]; e >= 0; e = in[e].next) {
                    if (in[e].cx != gx || in[e].cy != gy) continue;
                    const Flat *g = &flat[in[e].f];
                    int fx = (int)floorf((f->x0 > g->x0 ? f->x0 : g->x0) / CELL), fy = (int)floorf((f->y0 > g->y0 ? f->y0 : g->y0) / CELL);
                    if (fx == gx && fy == gy) pair(in[e].f, i);
                }
                if (in_n == in_max) {
                    int max = in_max ? in_max * 2 : 16384;
                    In *p = realloc(in, (size_t)max * sizeof *p);
                    if (!p) { free(in); return; }
                    in = p, in_max = max;
                }
                in[in_n] = (In){i, head[k], gx, gy};
                head[k] = in_n++;
            }
    }
    free(in);
    int tagged = 0, covered = 0;
    for (int i = 0; i < flat_n; i++) tagged += flat[i].tagged && !flat[i].covered, covered += flat[i].tagged && flat[i].covered;
    if (log) fprintf(stderr, "ground seams: %d flat polygons, %d overlapping pairs, %d squares (%d more with something on them)\n",
                     flat_n, pairs, tagged, covered);
    if (!tagged) return;
    Tag *t = realloc(tag, (size_t)tagged * sizeof *t);
    if (!t) return;
    tag = t;
    for (int i = 0; i < flat_n; i++) {
        const Flat *f = &flat[i];
        if (!f->tagged || f->covered) continue;
        uint32_t k = ((uint32_t)(int)floorf(f->cx / FIND_CELL) * 73856093u ^ (uint32_t)(int)floorf(f->cy / FIND_CELL) * 19349663u) % KEYS;
        tag[tag_n] = (Tag){f->cx, f->cy, f->z, f->x1 - f->x0 + f->y1 - f->y0, f->tex, tag_head[k]};
        tag_head[k] = tag_n++;
    }
    /* not those that a covered one could be taken for: Los Angeles's burn marks lie alone near by, and from farther on a
     * larger square, in the same place both times */
    int alike = 0;
    for (int i = 0; i < flat_n; i++) {
        const Flat *f = &flat[i];
        if (!f->covered && !f->clear) continue;
        for (int t; (t = find(f->cx, f->cy, f->z, f->x1 - f->x0 + f->y1 - f->y0, f->tex)) >= 0; alike++) tag[t].size = -1000;
    }
    if (log && alike) fprintf(stderr, "ground seams: %d of them left as they were, like one with something on it\n", alike);
}
void seams_new_arena(void) { dirty = 1; } /* (vplus/four.c, as a match loads) */

/* the camera each view's packets were made with (vplus/precise.c, after the emitter): [a, b) guest addresses */
typedef struct { uint32_t a, b; WmView v; double back[3][3]; } Range; /* (back: the camera's turn undone; its matrix is stretched, so not its transpose) */
enum { RANGES = 32 };
static Range range[RANGES];
static int range_n, range_last, now_view = -1;
void seams_view(int view) { now_view = view; } /* (vplus/four.c: the view whose world is drawn, -1 none or a mirror) */
static int seams_off(void)
{
    static int off = -1;
    if (off < 0) off = getenv("TM2PC_NO_SEAMS") != NULL;
    return off;
}
void seams_emitted(uint32_t a, uint32_t b)
{
    if (seams_off()) return;
    static uint32_t was;
    uint32_t base = mod_arena_level_base(), sig = base;
    if (inside(base, 0x40)) for (uint32_t i = 0; i < 0x40; i += 4) sig = (sig ^ rd(base + i)) * 16777619u;
    if (dirty || sig != was) dirty = 0, was = sig, seams_scan();
    a &= GUEST_RAM_BYTES - 1u, b &= GUEST_RAM_BYTES - 1u;
    int k = 0;
    for (int i = 0; i < range_n; i++) /* (what was there before is written over) */
        if (range[i].b <= a || range[i].a >= b) range[k++] = range[i];
    range_n = k, range_last = 0;
    if (!tag_n || now_view < 0 || b <= a) return;
    Range r = {.a = a, .b = b};
    if (!wm_view(now_view, &r.v)) return;
    r.v.cx = (int32_t)M.cpu.gte_ctrl[24] / 65536.0, r.v.cy = (int32_t)M.cpu.gte_ctrl[25] / 65536.0;
    double (*m)[3] = r.v.m, det = 0;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) {
            int i1 = (i + 1) % 3, i2 = (i + 2) % 3, j1 = (j + 1) % 3, j2 = (j + 2) % 3;
            r.back[j][i] = m[i1][j1] * m[i2][j2] - m[i1][j2] * m[i2][j1];
        }
    for (int j = 0; j < 3; j++) det += m[0][j] * r.back[j][0];
    if (fabs(det) < 0.01) return;
    for (int i = 0; i < 9; i++) r.back[i / 3][i % 3] /= det;
    if (range_n == RANGES) memmove(range, range + 1, sizeof range[0] * (RANGES - 1)), range_n--;
    range[range_n++] = r;
}
/* how far along from the camera, in squares: near ones are 192 wide, and each farther detail level's twice the last's */
static double along(double d)
{
    double a = fabs(d);
    a = a < 1152 ? a / 192 : a < 2304 ? 6 + (a - 1152) / 384 : a < 4608 ? 9 + (a - 2304) / 768 : 12 + (a - 4608) / 1536;
    return d < 0 ? -a : a;
}
/* an opaque polygon about to be drawn, its packet's address and its corners (x, y, depth): 0, or its depths' factor. w: its
 * packet's words */
float seams_factor(uint32_t addr, const uint32_t *w, const float *xyw, int nv)
{
    if (!tag_n || !range_n) return 0;
    addr &= GUEST_RAM_BYTES - 1u;
    if (range_last >= range_n || addr < range[range_last].a || addr >= range[range_last].b) {
        int i = 0;
        while (i < range_n && (addr < range[i].a || addr >= range[i].b)) i++;
        if (i == range_n) return 0;
        range_last = i;
    }
    const WmView *v = &range[range_last].v;
    double (*back)[3] = range[range_last].back;
    double c[3] = {0, 0, 0}, z0 = 0, lo[2] = {0, 0}, hi[2] = {0, 0};
    for (int i = 0; i < nv; i++) {
        double d = xyw[i * 3 + 2], o[3] = {(xyw[i * 3] - v->cx) * d / v->hx, (xyw[i * 3 + 1] - v->cy) * d / v->hy, d}, p[3];
        for (int k = 0; k < 3; k++) p[k] = back[k][0] * o[0] + back[k][1] * o[1] + back[k][2] * o[2] - v->eye[k];
        if (!i) z0 = p[2];
        else if (fabs(p[2] - z0) > 24) return 0; /* (not level) */
        for (int k = 0; k < 3; k++) c[k] += p[k] / nv;
        for (int k = 0; k < 2; k++) {
            if (!i || p[k] < lo[k]) lo[k] = p[k];
            if (!i || p[k] > hi[k]) hi[k] = p[k];
        }
    }
    uint32_t tex = w[0] >> 24 & 4 ? w[2] : 0;
    int i = find(c[0], c[1], c[2], hi[0] - lo[0] + hi[1] - lo[1], tex);
    if (i < 0) return 0;
    /* its slot's quarter unit a world unit (1/32 of its depth) as gpu.c's, a little more (every slot is by the deepest
     * corner: what lies on the ground stays over it), and its place's (v->eye: the eye negated) */
    return (float)(1 + 1.0 / 32 + 0.008 + 0.001 * (along(tag[i].x + v->eye[0]) + along(tag[i].y + v->eye[1])));
}
