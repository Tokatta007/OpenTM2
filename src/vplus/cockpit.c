/* A mod car's cockpit in the first person camera (docs/MODDING.md 4.1, the user's 2026-12-19: TM1's): cockpit.bmp, the
 * view's frame (320 x 240, see-through where it is pure magenta), and wheel.bmp, which turns about its own middle with
 * the car's steering, its middle at mod.ini's wheel_at. A car without a cockpit.bmp has the plain view.
 *
 * Drawn at the very front of the view's own scene (its order table's last place), so the rear-view mirror and the HUD
 * come over it. hole.bmp (optional): the bullet holes in the windshield, behind the cockpit, as Twisted Metal 1 has them:
 * 2 under half of the car's health, 3 under 30%, 6 under 10%. The pictures are the renderer's (Psyz_VideoSetTextureHD, slots 11-14, one a view): the quads name texels
 * of a 16-bit texture page the battle never draws from. This machine's drawing only.
 *
 * Other shapes: the picture is stretched with the view up to 16:9's third; past that (the halves of a split) it keeps
 * its proportions and the view shows a part of it, the dashboard as tall a share of the view as ever. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <psyz/video.h>
#include "runtime/runtime.h"
#include "mods/mods.h"
#include "ui/draw.h"
#include "world_marks.h"
#include "cockpit.h"

void gte_precise_put(uint32_t ea, uint32_t word, float x, float y, float w); /* runtime/gte.c */
float wide_k(void);                      /* wide.c */
int first_person(int view);              /* four.c */
int humans_of_slot(int L);               /* humans.c: view -> human */
int mod_cars_human_car(int h);           /* mod_cars.c */
int mod_car_index(int number);

enum { HOLES = 6, HOLE_X = 336, HOLE_LEFT = 20, HOLE_TOP = 50, HOLE_W = 294, HOLE_H = 104, /* (where the holes may be) */
       CELL = 512, WHEEL_Y = 244, HD_SLOT = 11, VIEW_W = 320, VIEW_H = 240, DASH_Y = 160, TURN = 28 };
#define STRETCH_MAX 1.34f
#define STRETCH_MIN 0.66f
static struct { int mod, generation, on, mirror, wheel_w, wheel_h, hole_w, hole_h, holes, at_x, at_y; short hole[HOLES][2]; float turn; } cp[4] = {{-1}, {-1}, {-1}, {-1}};

static void put_picture(uint8_t *cell, const Image *im, int x0, int y0)
{
#define KEYED(p) ((p)[0] >= 250 && (p)[1] <= 5 && (p)[2] >= 250)
    for (int y = 0; y < im->h; y++)
        for (int x = 0; x < im->w; x++) {
            const uint8_t *s = im->px + 3 * (y * im->w + x);
            uint8_t *d = cell + 4 * ((y + y0) * CELL + x + x0);
            if (!KEYED(s)) { memcpy(d, s, 3), d[3] = 255; continue; }
            int sum[3] = {0}, n = 0; /* see-through: its neighbors' color, so the smooth edge has no magenta or black in it */
            for (int j = y - 1; j <= y + 1; j++)
                for (int i = x - 1; i <= x + 1; i++) {
                    if (i < 0 || j < 0 || i >= im->w || j >= im->h) continue;
                    const uint8_t *o = im->px + 3 * (j * im->w + i);
                    if (KEYED(o)) continue;
                    for (int k = 0; k < 3; k++) sum[k] += o[k];
                    n++;
                }
            for (int k = 0; k < 3; k++) d[k] = (uint8_t)(n ? sum[k] / n : 0);
        }
#undef KEYED
}
/* a cockpit's mirror: the picture is solid where the game's rear-view mirror is (209..314, 18..52: TM1's cockpits) */
static int has_mirror(const uint8_t *cell)
{
    for (int y = 20; y <= 50; y += 10)
        for (int x = 215; x <= 305; x += 10)
            if (!cell[4 * (y * CELL + x) + 3]) return 0;
    return 1;
}
int cockpit_mirror(int view) { return view >= 0 && view < 4 && first_person(view) && cp[view].on && cp[view].mirror; }

static void load(int view, int mod)
{
    cp[view].mod = mod, cp[view].generation = mods_generation(), cp[view].on = 0, cp[view].turn = 0;
    const Mod *m = mod >= 0 ? mods_get(mod) : NULL;
    if (!m || !m->cockpit) return;
    char path[700];
    snprintf(path, sizeof path, "%scockpit.bmp", m->dir);
    Image im = image_load_bmp(path), wh = {0};
    snprintf(path, sizeof path, "%swheel.bmp", m->dir);
    if (m->cockpit > 1) wh = image_load_bmp(path);
    snprintf(path, sizeof path, "%shole.bmp", m->dir);
    Image ho = SDL_GetPathInfo(path, NULL) ? image_load_bmp(path) : (Image){0};
    uint8_t *cell = im.px && im.w == VIEW_W && im.h == VIEW_H ? calloc(CELL * CELL, 4) : NULL;
    if (cell) {
        put_picture(cell, &im, 0, 0);
        int wheel = wh.px && wh.w <= MOD_WHEEL_W && wh.h <= MOD_WHEEL_H;
        if (wheel) put_picture(cell, &wh, 0, WHEEL_Y);
        cp[view].wheel_w = wheel ? wh.w : 0, cp[view].wheel_h = wheel ? wh.h : 0;
        int hole = ho.px && ho.w <= MOD_HOLE && ho.h <= MOD_HOLE;
        if (hole) put_picture(cell, &ho, HOLE_X, 0);
        cp[view].hole_w = hole ? ho.w : 0, cp[view].hole_h = hole ? ho.h : 0, cp[view].holes = 0;
        cp[view].mirror = has_mirror(cell);
        cp[view].at_x = m->wheel_at[0], cp[view].at_y = m->wheel_at[1];
        cp[view].on = Psyz_VideoSetTextureHD(HD_SLOT + view, 64 * view, 256, -1, 0, 0, 256, 256, cell, CELL, CELL);
        fprintf(stderr, "cockpit: view %d, %s%s\n", view + 1, m->id, cp[view].on ? "" : " (not with this renderer)");
    }
    free(cell);
    image_free(&im);
    image_free(&wh);
    image_free(&ho);
}
/* how many holes the windshield has; their places are picked when the first ones come (this PC's drawing only: never the
 * game's random numbers), and a healed car has none */
static int holes_of(int view, uint32_t car)
{
    int hp = (int32_t)mem_r32(&M.cpu, car + 0x1F0), full = (int16_t)mem_r16(&M.cpu, car + 0x186);
    int pct = full > 0 && hp > 0 ? hp * 100 / full : 100, n = pct < 10 ? HOLES : pct < 30 ? 3 : pct < 50 ? 2 : 0;
    if (n && !cp[view].holes) {
        static uint32_t r;
        if (!r) r = (uint32_t)SDL_GetTicks() | 1;
        for (int i = 0; i < HOLES; i++) {
            for (int tries = 0; tries < 20; tries++) { /* (apart from the ones before it) */
                int at[2], near = 0;
                for (int k = 0; k < 2; k++) {
                    r ^= r << 13, r ^= r >> 17, r ^= r << 5;
                    at[k] = (k ? HOLE_TOP : HOLE_LEFT) + (int)(r % (uint32_t)(k ? HOLE_H : HOLE_W));
                }
                for (int j = 0; j < i; j++) near |= abs(at[0] - cp[view].hole[j][0]) < 20 && abs(at[1] - cp[view].hole[j][1]) < 20;
                cp[view].hole[i][0] = (short)at[0], cp[view].hole[i][1] = (short)at[1];
                if (!near) break;
            }
        }
    }
    return cp[view].holes = n;
}

/* a quad of the view's picture at the front of the frame (rec: order table +0, packets +8, their end +0xC) */
static void quad(uint32_t rec, int view, const float x[4], const float y[4], int u0, int v0, int u1, int v1)
{
    uint32_t cur = mem_r32(&M.cpu, rec + 8), end = mem_r32(&M.cpu, rec + 0xC), slot = mem_r32(&M.cpu, rec);
    if (cur + 40 > end || !slot) return;
    mem_w32(&M.cpu, rec + 8, cur + 40);
    uint32_t link = mem_r32(&M.cpu, slot), tpage = (uint32_t)view | (1 << 4) | (2 << 7);
    mem_w32(&M.cpu, cur, (9u << 24) | (link & 0xFFFFFF)); /* addPrim */
    mem_w32(&M.cpu, slot, (link & 0xFF000000u) | (cur & 0xFFFFFF));
    const int u[4] = {u0, u1, u0, u1}, v[4] = {v0, v0, v1, v1};
    mem_w32(&M.cpu, cur + 4, (0x2Cu << 24) | 0x808080u);
    for (uint32_t i = 0; i < 4; i++) {
        int ix = (int)lrintf(x[i]), iy = (int)lrintf(y[i]);
        uint32_t word = ((uint32_t)(uint16_t)iy << 16) | (uint16_t)ix, ea = cur + 8 + 8 * i;
        mem_w32(&M.cpu, ea, word);
        gte_precise_put(ea, word, x[i], y[i], 1);
        mem_w32(&M.cpu, ea + 4, (i == 1 ? tpage << 16 : 0) | ((uint32_t)v[i] << 8) | (uint32_t)u[i]);
    }
}

void cockpit_draw(int view, uint32_t rec, uint32_t car) /* four.c, after the view's world is built */
{
    WmView wv;
    if (view < 0 || view > 3 || !rec || !car || !first_person(view)) return;
    int h = humans_of_slot(view), mod = mod_car_index(mod_cars_human_car(h < 0 ? 0 : h));
    if (cp[view].mod != mod || cp[view].generation != mods_generation()) load(view, mod);
    if (!cp[view].on || !wm_view(view, &wv)) return;
    float vw = (float)wv.cx * 2, vh = (float)wv.cy * 2;
    if (vw < 1 || vh < 1) return;
    /* s: the view's shape as seen, against 4:3's; the part of the picture shown: all of it, fewer rows, or fewer columns */
    float s = vw * wide_k() / vh * 3 / 4, fx = s < STRETCH_MIN ? s / STRETCH_MIN : 1, fy = s > STRETCH_MAX ? STRETCH_MAX / s : 1;
    float kx = vw / (VIEW_W * fx), ky = vh / (VIEW_H * fy), x0 = cp[view].at_x * (1 - fx), y0 = DASH_Y * (1 - fy);
    if (cp[view].wheel_w) { /* (put first: drawn over the cockpit) */
        int limit = (int16_t)mem_r16(&M.cpu, car + 0x1B0), steer = (int16_t)mem_r16(&M.cpu, car + 0x6DC);
        float want = limit > 0 ? (float)steer / limit : 0;
        want = want < -1 ? -1 : want > 1 ? 1 : want;
        cp[view].turn += (want - cp[view].turn) * 0.3f;
        float a = cp[view].turn * TURN * 3.14159265f / 180, ca = cosf(a), sa = sinf(a), x[4], y[4];
        for (int i = 0; i < 4; i++) {
            float px = (i & 1 ? 0.5f : -0.5f) * cp[view].wheel_w, py = (i & 2 ? 0.5f : -0.5f) * cp[view].wheel_h;
            x[i] = (cp[view].at_x + px * ca - py * sa - x0) * kx;
            y[i] = (cp[view].at_y + px * sa + py * ca - y0) * ky;
        }
        quad(rec, view, x, y, 0, WHEEL_Y / 2, cp[view].wheel_w / 2, (WHEEL_Y + cp[view].wheel_h) / 2);
    }
    const float x[4] = {-x0 * kx, (VIEW_W - x0) * kx, -x0 * kx, (VIEW_W - x0) * kx};
    const float y[4] = {-y0 * ky, -y0 * ky, (VIEW_H - y0) * ky, (VIEW_H - y0) * ky};
    quad(rec, view, x, y, 0, 0, VIEW_W / 2, VIEW_H / 2);
    for (int k = cp[view].hole_w ? holes_of(view, car) - 1 : -1; k >= 0; k--) { /* (put last: drawn first, behind the dashboard) */
        float l = (cp[view].hole[k][0] - x0) * kx, t = (cp[view].hole[k][1] - y0) * ky;
        float w = cp[view].hole_w * kx, h1 = cp[view].hole_h * ky;
        const float hx[4] = {l, l + w, l, l + w}, hy[4] = {t, t, t + h1, t + h1};
        quad(rec, view, hx, hy, HOLE_X / 2, 0, (HOLE_X + cp[view].hole_w) / 2, cp[view].hole_h / 2);
    }
}
