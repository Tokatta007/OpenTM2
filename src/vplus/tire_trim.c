/* A wheel's side cut to its tread (the user's 2026-12-30: "on the outer side of the tires, for just a paper width of the
 * tire, it gets wider").
 *
 * The game's cars have a wheel as a ring of flat tread pieces (7 to 20 of them) with a picture of a round wheel over each
 * open side. The picture is as wide as the ring's corners, so between two corners it stands out past the tread: up to a
 * twelfth of the wheel, on Twister's a sixth. On a PS1's screen that was a pixel; at 4K it is a thin wide disc on each tire.
 * Now such a side is drawn only as far as its ring goes. The model in the game's memory is as it was, and so is every
 * other mode's drawing (Wobble at PS1 or Smooth).
 *
 * Found by shape, once a model: a flat textured four-sided polygon, and around its middle a closed ring of edges in its
 * plane, of polygons that go away from it, all about as far from the ring's middle. So a skin's or a mod car's own wheels
 * built that way are cut too, and nothing else on a car is taken for one. runtime/gpu.c's car_hold draws the cut side.
 * Tests: TM2PC_NO_TIRE_TRIM=1, as before; TM2PC_TIRE_LOG=1, the sides found */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"

enum { SIDES = 24, POINTS = 36, POLYS = 256, MODELS = 256, RING = 32 };
typedef struct { uint32_t uv; uint32_t uv2; int n; float p[POINTS][2]; } Side; /* (its corners' texels; the cut shape, 0..1 along its corner 0 to 1 and 0 to 2) */
typedef struct { uint32_t mesh, sig; int n; Side *side; } Model;
static Model model[MODELS];

typedef struct { float v[4][3]; int n; } Poly;
typedef struct { float a[3], b[3]; int used; } EdgeOf;

static uint32_t rd(uint32_t a) { return mem_r32(&M.cpu, a); }
static int ok(uint32_t a, uint32_t n) { return !(a & 3) && mem_direct(&M.cpu, a, n) != NULL; }
static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void sub(const float *a, const float *b, float *o) { for (int i = 0; i < 3; i++) o[i] = a[i] - b[i]; }
static float apart(const float *a, const float *b) { float d[3]; sub(a, b, d); return sqrtf(dot(d, d)); }

/* the polygon p's part with side * (p[axis] - at) >= 0 */
static int cut(float p[][2], int n, int axis, float at, float side)
{
    float q[POINTS][2];
    int m = 0;
    for (int i = 0; i < n; i++) {
        const float *a = p[i], *b = p[(i + 1) % n];
        float da = side * (a[axis] - at), db = side * (b[axis] - at);
        if (da >= 0 && m < POINTS) q[m][0] = a[0], q[m++][1] = a[1];
        if (((da > 0 && db < 0) || (da < 0 && db > 0)) && m < POINTS) {
            float t = da / (da - db);
            q[m][0] = a[0] + (b[0] - a[0]) * t, q[m++][1] = a[1] + (b[1] - a[1]) * t;
        }
    }
    memcpy(p, q, sizeof q[0] * (size_t)m);
    return m;
}
static int side_of(const Poly *all, int count, int at, float p[POINTS][2])
{
    enum { NEAR_PLANE = 6, AWAY = 8 };
    const float NEAR_POINT = 1.6f;
    const Poly *f = &all[at];
    float e1[3], e2[3], e3[3], nrm[3], mid[3];
    sub(f->v[1], f->v[0], e1), sub(f->v[2], f->v[0], e2), sub(f->v[3], f->v[0], e3);
    nrm[0] = e1[1] * e2[2] - e1[2] * e2[1], nrm[1] = e1[2] * e2[0] - e1[0] * e2[2], nrm[2] = e1[0] * e2[1] - e1[1] * e2[0];
    float len = sqrtf(dot(nrm, nrm)), l1 = dot(e1, e1), l2 = dot(e2, e2), l12 = dot(e1, e2);
    if (len < 64) return 0;
    for (int i = 0; i < 3; i++) {
        nrm[i] /= len, mid[i] = (f->v[1][i] + f->v[2][i]) / 2;
        if (fabsf(e3[i] - e1[i] - e2[i]) > 3) return 0; /* (not a rectangle) */
    }
    static EdgeOf edge[POLYS];
    int n = 0;
    for (int i = 0; i < count; i++) {
        static const int around[2][4] = {{0, 1, 2, 0}, {0, 1, 3, 2}};
        const Poly *g = &all[i];
        float d[4], far = 0;
        int on = 0;
        if (i == at) continue;
        for (int k = 0; k < g->n; k++) {
            float r[3];
            sub(g->v[around[g->n == 4][k]], f->v[0], r);
            d[k] = fabsf(dot(r, nrm)), on += d[k] <= NEAR_PLANE;
            if (d[k] > far) far = d[k];
        }
        if (on != 2 || far < AWAY) continue;
        for (int k = 0; k < g->n; k++) {
            int l = (k + 1) % g->n;
            if (d[k] > NEAR_PLANE || d[l] > NEAR_PLANE) continue;
            for (int j = 0; j < 3; j++) { /* (moved into the side's plane) */
                edge[n].a[j] = g->v[around[g->n == 4][k]][j], edge[n].b[j] = g->v[around[g->n == 4][l]][j];
            }
            float r[3];
            sub(edge[n].a, f->v[0], r);
            float da = dot(r, nrm);
            sub(edge[n].b, f->v[0], r);
            float db = dot(r, nrm);
            for (int j = 0; j < 3; j++) edge[n].a[j] -= nrm[j] * da, edge[n].b[j] -= nrm[j] * db;
            edge[n++].used = 0;
            break;
        }
    }
    for (int i = 0; i < n; i++) {
        if (edge[i].used) continue;
        float ring[RING][3];
        int m = 1, on = i, closed = 0;
        memcpy(ring[0], edge[i].a, sizeof ring[0]);
        const float *end = edge[i].b;
        edge[i].used = 1;
        while (on >= 0 && !(closed = apart(end, ring[0]) <= NEAR_POINT) && m < RING) {
            memcpy(ring[m++], end, sizeof ring[0]);
            on = -1;
            for (int j = 0; j < n && on < 0; j++) {
                if (edge[j].used) continue;
                if (apart(edge[j].a, end) <= NEAR_POINT) edge[j].used = 1, on = j, end = edge[j].b;
                else if (apart(edge[j].b, end) <= NEAR_POINT) edge[j].used = 1, on = j, end = edge[j].a;
            }
        }
        if (!closed || m < 6) continue;
        float c[3] = {0, 0, 0}, lo = 1e9f, hi = 0;
        for (int k = 0; k < m; k++) for (int j = 0; j < 3; j++) c[j] += ring[k][j] / (float)m;
        for (int k = 0; k < m; k++) {
            float r = apart(ring[k], c);
            if (r < lo) lo = r;
            if (r > hi) hi = r;
        }
        if (hi > lo * 1.17f || apart(mid, c) > hi) continue; /* (round, and around this side's middle: the game's are within 1.13) */
        float det = l1 * l2 - l12 * l12, area = 0;
        for (int k = 0; k < m; k++) {
            float r[3];
            sub(ring[k], f->v[0], r);
            float a = dot(r, e1), b = dot(r, e2);
            p[k][0] = (a * l2 - b * l12) / det, p[k][1] = (b * l1 - a * l12) / det;
        }
        m = cut(p, m, 0, 0, 1), m = cut(p, m, 0, 1, -1), m = cut(p, m, 1, 0, 1), m = cut(p, m, 1, 1, -1);
        for (int k = 0; k < m; k++) area += p[k][0] * p[(k + 1) % m][1] - p[(k + 1) % m][0] * p[k][1];
        /* (a round wheel in its square, or a quarter of one: 0.65 to 0.76 of it, 7 corners or more. A few of the car bodies'
         * windows and plates lie in a ring by chance: 4 or 5 corners, all of them or nearly) */
        if (m >= 7 && fabsf(area) / 2 > 0.55f && fabsf(area) / 2 < 0.9f) return m;
    }
    return 0;
}
static uint32_t sign(uint32_t mesh, uint32_t verts, uint32_t prims, uint32_t count)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < 0x2C; i += 4) h = (h ^ rd(mesh + i)) * 16777619u;
    if (count && ok(prims, 128)) for (uint32_t i = 0; i < 128; i += 4) h = (h ^ rd(prims + i)) * 16777619u;
    if (count && ok(verts, 128)) for (uint32_t i = 0; i < 128; i += 4) h = (h ^ rd(verts + i)) * 16777619u;
    return h;
}
static const Model *model_of(uint32_t mesh)
{
    if (!ok(mesh, 0x2C) || (rd(mesh) & 255)) return NULL;
    uint32_t verts = rd(mesh + 4), prim = rd(mesh + 0xC), count = rd(mesh + 0x10), sig = sign(mesh, verts, prim, count);
    enum { TRIES = 8 };
    static unsigned turn;
    uint32_t slot = (mesh >> 2) * 2654435761u >> 24;
    Model *m = NULL;
    for (uint32_t i = 0; i < TRIES; i++) {
        Model *k = &model[(slot + i) % MODELS];
        if (k->mesh == mesh && k->sig == sig) return k;
        if (!m && (!k->mesh || k->mesh == mesh)) m = k;
    }
    if (!m) m = &model[(slot + turn++ % TRIES) % MODELS];
    free(m->side);
    *m = (Model){mesh, sig, 0, NULL};
    if (count > POLYS) return m;
    static Poly all[POLYS];
    static uint32_t uv[POLYS][2];
    static Side found[SIDES];
    int n = 0, sides = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (!ok(prim, 20)) break;
        uint32_t head = rd(prim), len = head >> 16 & 255, tex = prim + 16 + 4 * (head >> 8 & 255);
        int nv = (int)(rd(prim + 12) >> 16 & 7), good = nv == 3 || nv == 4;
        for (int k = 0; k < nv && good; k++) {
            uint32_t v = verts + 8u * (uint32_t)((int16_t)mem_r16(&M.cpu, prim + 4 + 2 * (uint32_t)k) & 0x7FFF);
            if (!(good = ok(v, 8))) break;
            for (int j = 0; j < 3; j++) all[n].v[k][j] = (float)(int16_t)mem_r16(&M.cpu, v + 2 * (uint32_t)j);
        }
        if (good) {
            int side = nv == 4 && (rd(prim + 16) >> 26 & 1) && (head & 127) == 4 && ok(tex, 16);
            uv[n][0] = uv[n][1] = 0;
            if (side) uv[n][0] = (rd(tex) & 0xFFFF) | rd(tex + 4) << 16, uv[n][1] = (rd(tex + 8) & 0xFFFF) | rd(tex + 12) << 16;
            all[n++].n = nv;
        }
        if (!len) break;
        prim += 4 * len;
    }
    for (int i = 0; i < n && sides < SIDES; i++) {
        if (!uv[i][0] && !uv[i][1]) continue;
        Side *s = &found[sides];
        if (!(s->n = side_of(all, n, i, s->p))) continue;
        s->uv = uv[i][0], s->uv2 = uv[i][1], sides++;
    }
    static int log = -1;
    if (log < 0) log = getenv("TM2PC_TIRE_LOG") != NULL;
    if (log && sides) fprintf(stderr, "tire trim: mesh %08X, %d polygons, %d wheel sides (%d corners the first)\n", mesh, n, sides, found[0].n);
    if (sides && (m->side = malloc(sizeof(Side) * (size_t)sides))) memcpy(m->side, found, sizeof(Side) * (size_t)sides), m->n = sides;
    return m;
}
/* a four-sided textured polygon of a car's piece about to be drawn: its words, its packet's address, the piece's first
 * packet and mesh. Its cut shape's corner count, or 0 (whole) */
int tire_side(uint32_t mesh, uint32_t from, uint32_t addr, const uint32_t *w, const float (**shape)[2])
{
    static int off = -1;
    if (off < 0) off = getenv("TM2PC_NO_TIRE_TRIM") != NULL;
    const Model *m;
    if (off || !(m = model_of(mesh)) || !m->n) return 0;
    int step = w[0] >> 28 & 1 ? 3 : 2, last = -1, seen = 0;
#define UV(p, i) ((p)[2 + step * (i)] & 0xFFFF)
    uint32_t a = UV(w, 0) | UV(w, 1) << 16, b = UV(w, 2) | UV(w, 3) << 16;
    int same = 0;
    for (int i = 0; i < m->n; i++) same += m->side[i].uv == a && m->side[i].uv2 == b;
    if (!same) return 0;
    if (same > 1) /* (the front and the rear wheel, one picture: which of them, by the packets before it) */
        for (uint32_t p = from; p + 4 < addr;) {
            uint32_t n = rd(0x80000000u | p) >> 24, q[12];
            if (n >= (step == 3 ? 12u : 9u)) {
                for (uint32_t i = 0; i < (step == 3 ? 12u : 9u); i++) q[i] = rd(0x80000000u | (p + 4 + 4 * i));
                seen += q[0] >> 24 == w[0] >> 24 && (UV(q, 0) | UV(q, 1) << 16) == a && (UV(q, 2) | UV(q, 3) << 16) == b;
            }
            p += 4 * (n + 1);
        }
#undef UV
    for (int i = 0; i < m->n; i++)
        if (m->side[i].uv == a && m->side[i].uv2 == b) {
            last = i;
            if (!seen--) break;
        }
    *shape = (const float (*)[2])m->side[last].p;
    return m->side[last].n;
}
