/* A mod car's cockpit in the first person camera (docs/MODDING.md 4.1, the user's 2026-12-19: TM1's): cockpit.bmp, the
 * view's frame (320 x 240, see-through where it is pure magenta), and wheel.bmp, which turns about its own middle with
 * the car's steering, its middle at mod.ini's wheel_at. A car without a cockpit.bmp has the plain view.
 *
 * Drawn at the very front of the view's own scene (its order table's last place), so the rear-view mirror and the HUD
 * come over it. hole.bmp (optional): the bullet holes in the windshield, behind the cockpit, as Twisted Metal 1 has them:
 * 2 under half of the car's health, 3 under 30%, 6 under 10%. The pictures are the renderer's (Psyz_VideoSetTextureHD, slots 11-14, one a view): the quads name texels
 * of a 16-bit texture page the battle never draws from. This machine's drawing only.
 *
 * Other shapes: the picture (4:3) is stretched with the view up to 16:9's third; a wider view has it in the middle, the
 * game to its left and right (the user's 2026-12-20). Always the whole picture: the HUD and the mirror go in its screens
 * (cockpit_hud, cockpit_mirror_rect).
 *
 * Bullet holes (Customize HUD): in a cockpit's windshield, in any first person view, or over every camera. A car's own
 * hole.bmp, or the port's, drawn here (hole_make), each turned its own way. */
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
#include "settings.h"
#include "cars.h"
#include "vplus.h"
#include "runtime/rebase_table.h"
#include "cockpit.h"

void gte_precise_put(uint32_t ea, uint32_t word, float x, float y, float w); /* runtime/gte.c */
float wide_k(void);                      /* wide.c */
int first_person(int view);              /* four.c */
int humans_of_slot(int L);               /* humans.c: view -> human */
int mod_cars_human_car(int h);           /* mod_cars.c */
int mod_car_index(int number);

enum { HOLES = 6, HOLE_X = 336, HOLE_LEFT = 20, HOLE_TOP = 50, HOLE_W = 294, HOLE_H = 104, /* (where the holes may be) */
       CELL = 512, WHEEL_Y = 244, HD_SLOT = 11, VIEW_W = 320, VIEW_H = 240, TURN = 28, OWN_HOLE = 128 };
#define STRETCH_MAX 1.34f
static struct { int mod, generation, loaded, on, mirror, wheel_w, wheel_h, hole_w, hole_h, hole_own, holes, at_x, at_y; short hole[HOLES][2], hole_turn[HOLES]; float turn, wheel_x[4], wheel_y[4]; } cp[4];

/* where the picture is in a view as seen */
static void picture_rect(float vw, float vh, float r[4])
{
    float w = vw / vh * 3 / 4 > STRETCH_MAX ? STRETCH_MAX * vh * 4 / 3 : vw;
    r[0] = (vw - w) / 2, r[1] = 0, r[2] = w, r[3] = vh;
}
static void part(const float p[4], float x0, float y0, float x1, float y1, float r[4]) /* a part of the picture, in its pixels */
{
    r[0] = p[0] + x0 * p[2] / VIEW_W, r[1] = p[1] + y0 * p[3] / VIEW_H;
    r[2] = (x1 - x0) * p[2] / VIEW_W, r[3] = (y1 - y0) * p[3] / VIEW_H;
}
static int shown(int view) { return view >= 0 && view < 4 && first_person(view) && cp[view].on; }
void cockpit_hud(int view, float vw, float vh, float size, CockpitHud *h)
{
    float p[4];
    memset(h, 0, sizeof *h);
    h->mode = !shown(view) ? 3 : cp[view].mirror ? 1 : 2;
    picture_rect(vw, vh, p);
    if (h->mode == 1) {
        part(p, 97, 19, 193, 52, h->top);
        part(p, 97, 196, 139, 219, h->speed);
        part(p, 217, 188, 306, 230, h->panel);
        return;
    }
    float m = 8 * size, w = 119 * size, t = 42 * size;
    h->panel[0] = vw - m - w, h->panel[1] = vh - m - t, h->panel[2] = w, h->panel[3] = t;
    if (h->mode == 2) part(p, 97, 196, 139, 219, h->speed); /* (the box in the view's corner, as in the other cameras) */
    else h->speed[2] = 36 * size, h->speed[3] = 20 * size, h->speed[0] = h->panel[0] - 3 * size - h->speed[2],
           h->speed[1] = h->panel[1] + t - h->speed[3];
}
int cockpit_mirror_rect(int view, float vw, float vh, float r[4])
{
    float p[4];
    if (!cockpit_mirror(view)) return 0;
    picture_rect(vw, vh, p);
    part(p, 211, 20, 312, 50, r); /* (the game's own mirror in one view: 101 x 30 at 211, 20) */
    return 1;
}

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
int cockpit_wheel(int view, float x[4], float y[4], int uv[4])
{
    if (!shown(view) || !cp[view].wheel_w) return 0;
    memcpy(x, cp[view].wheel_x, sizeof cp[view].wheel_x), memcpy(y, cp[view].wheel_y, sizeof cp[view].wheel_y);
    uv[0] = 0, uv[1] = WHEEL_Y / 2, uv[2] = cp[view].wheel_w / 2, uv[3] = (WHEEL_Y + cp[view].wheel_h) / 2;
    return view | (1 << 4) | (2 << 7);
}
int cockpit_shown(int view) { return shown(view); }
int cockpit_mirror(int view) { return shown(view) && cp[view].mirror; }

/* ---- the port's own bullet hole: the hole, the crushed glass round it, cracks out from it and between them ---- */
static uint32_t hole_rng = 0x5EED1E5;
static float rnd(float lo, float hi) { hole_rng ^= hole_rng << 13, hole_rng ^= hole_rng >> 17, hole_rng ^= hole_rng << 5; return lo + (hi - lo) * (float)(hole_rng % 4096) / 4095; }
static void hole_put(uint8_t *px, float a, int c) /* over what is there */
{
    float was = px[3] / 255.0f, all = a + was * (1 - a);
    if (all <= 0) return;
    for (int k = 0; k < 3; k++) px[k] = (uint8_t)((c * a + px[k] * was * (1 - a)) / all);
    px[3] = (uint8_t)(all * 255);
}
static void hole_line(uint8_t *cell, float x0, float y0, float x1, float y1, float w0, float w1, float a, int c)
{
    float dx = x1 - x0, dy = y1 - y0, len = dx * dx + dy * dy;
    for (int y = 0; y < OWN_HOLE; y++)
        for (int x = 0; x < OWN_HOLE; x++) {
            float t = len > 0 ? ((x - x0) * dx + (y - y0) * dy) / len : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float ex = x - x0 - t * dx, ey = y - y0 - t * dy, in = (w0 + (w1 - w0) * t) / 2 + 0.5f - sqrtf(ex * ex + ey * ey);
            if (in > 0) hole_put(cell + 4 * (y * CELL + HOLE_X + x), a * (in > 1 ? 1 : in), c);
        }
}
static void hole_make(uint8_t *cell)
{
    enum { RAYS = 13 };
    float mid = OWN_HOLE / 2.0f, ray[RAYS][4][2];
    int knots[RAYS];
    hole_rng = 0x5EED1E5;
    for (int i = 0; i < RAYS; i++) { /* the cracks: a little crooked, some short */
        float at = (i + rnd(-0.3f, 0.3f)) * 6.2832f / RAYS, far_ = rnd(0, 1) < 0.35f ? rnd(26, 36) : rnd(44, 60);
        knots[i] = 4;
        for (int k = 0; k < 4; k++) {
            float r = 9 + (far_ - 9) * k / 3, b = at + (k ? rnd(-0.07f, 0.07f) : 0);
            ray[i][k][0] = mid + r * cosf(b), ray[i][k][1] = mid + r * sinf(b);
        }
    }
    for (int pass = 0; pass < 2; pass++) /* (the dark edge first, its light over it, a pixel up and left) */
        for (int i = 0; i < RAYS; i++) {
            float o = pass ? 0 : 1.1f;
            for (int k = 0; k + 1 < knots[i]; k++)
                hole_line(cell, ray[i][k][0] + o, ray[i][k][1] + o, ray[i][k + 1][0] + o, ray[i][k + 1][1] + o, 2.2f - 0.6f * k, 1.6f - 0.6f * k,
                          pass ? 0.9f - 0.15f * k : 0.5f, pass ? 225 : 20);
            int j = (i + 1) % RAYS; /* between two cracks: the web's threads */
            for (int k = 1; k < 3; k++)
                if ((i * 7 + k * 5) % 9 < (k == 1 ? 7 : 4))
                    hole_line(cell, ray[i][k][0] + o, ray[i][k][1] + o, ray[j][k][0] + o, ray[j][k][1] + o, 1.1f, 1.1f, pass ? 0.6f : 0.35f, pass ? 205 : 20);
        }
    for (int y = 0; y < OWN_HOLE; y++)
        for (int x = 0; x < OWN_HOLE; x++) { /* the crushed glass, then the hole itself */
            float ex = x - mid, ey = y - mid, r = sqrtf(ex * ex + ey * ey), a = atan2f(ey, ex);
            float rim = 15 + 2.5f * sinf(5 * a + 1) + 1.5f * sinf(11 * a), in = 7.5f + 0.9f * sinf(3 * a + 2) + 0.7f * sinf(7 * a);
            uint8_t *px = cell + 4 * (y * CELL + HOLE_X + x);
            if (r < rim) hole_put(px, r > rim - 4 ? (rim - r) / 4 * 0.8f : 0.8f, (int)(rnd(95, 235) * (ex + ey < 0 ? 0.75f : 1)));
            if (r < in) hole_put(px, in - r > 1 ? 1 : in - r, 6);
        }
}
static void load(int view, int mod)
{
    static int which = -1; /* tests: TM2PC_TEST_HOLE=own, the port's hole in every car */
    if (which < 0) which = getenv("TM2PC_TEST_HOLE") != NULL;
    cp[view].mod = mod, cp[view].generation = mods_generation(), cp[view].on = 0, cp[view].turn = 0, cp[view].holes = 0, cp[view].loaded = 1;
    const Mod *m = mod >= 0 ? mods_get(mod) : NULL;
    char path[700];
    Image im = {0}, wh = {0}, ho = {0};
    if (m && m->cockpit) {
        snprintf(path, sizeof path, "%scockpit.bmp", m->dir);
        im = image_load_bmp(path);
        snprintf(path, sizeof path, "%swheel.bmp", m->dir);
        if (m->cockpit > 1) wh = image_load_bmp(path);
        snprintf(path, sizeof path, "%shole.bmp", m->dir);
        if (!which && SDL_GetPathInfo(path, NULL)) ho = image_load_bmp(path);
    }
    if (!which && mods_texture_file("hole.bmp", path, sizeof path)) { /* (a texture pack's: every car's) */
        image_free(&ho);
        ho = image_load_bmp(path);
        fprintf(stderr, "cockpit: view %d, a texture pack's bullet holes\n", view + 1);
    }
    uint8_t *cell = calloc(CELL * CELL, 4);
    if (cell) {
        int on = im.px && im.w == VIEW_W && im.h == VIEW_H;
        if (on) put_picture(cell, &im, 0, 0);
        int wheel = on && wh.px && wh.w <= MOD_WHEEL_W && wh.h <= MOD_WHEEL_H;
        if (wheel) put_picture(cell, &wh, 0, WHEEL_Y);
        cp[view].wheel_w = wheel ? wh.w : 0, cp[view].wheel_h = wheel ? wh.h : 0;
        int hole = ho.px && ho.w <= MOD_HOLE && ho.h <= MOD_HOLE;
        if (hole) put_picture(cell, &ho, HOLE_X, 0);
        else hole_make(cell);
        cp[view].hole_own = !hole;
        cp[view].hole_w = hole ? ho.w : OWN_HOLE, cp[view].hole_h = hole ? ho.h : OWN_HOLE;
        cp[view].mirror = on && has_mirror(cell);
        if (on) cp[view].at_x = m->wheel_at[0], cp[view].at_y = m->wheel_at[1];
        int set = Psyz_VideoSetTextureHD(HD_SLOT + view, 64 * view, 256, -1, 0, 0, 256, 256, cell, CELL, CELL);
        cp[view].on = on && set;
        if (!set) cp[view].hole_w = 0;
        if (on) fprintf(stderr, "cockpit: view %d, %s%s\n", view + 1, m->id, set ? "" : " (not with this renderer)");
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
                cp[view].hole[i][0] = (short)at[0], cp[view].hole[i][1] = (short)at[1], cp[view].hole_turn[i] = (short)(r >> 8 & 1023);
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

/* the bullet holes of view's car (put last: drawn first, behind the dashboard), pic: the cockpit's place, or the view */
static void draw_holes(int view, uint32_t rec, uint32_t car, const float pic[4], float wk)
{
    for (int k = cp[view].hole_w ? holes_of(view, car) - 1 : -1; k >= 0; k--) {
        float x = pic[0] + cp[view].hole[k][0] * pic[2] / VIEW_W, y = pic[1] + cp[view].hole[k][1] * pic[3] / VIEW_H;
        float hx[4], hy[4], w = cp[view].hole_w * pic[2] / VIEW_W, h = cp[view].hole_h * pic[3] / VIEW_H, a = 0;
        if (cp[view].hole_own) { /* (its size by the view's height, each turned another way) */
            w = h = (float)(40 + cp[view].hole_turn[k] % 14) * pic[3] / VIEW_H;
            a = cp[view].hole_turn[k] * 6.2832f / 1024;
        }
        float ca = cosf(a), sa = sinf(a);
        for (int i = 0; i < 4; i++) {
            float px = (i & 1 ? 0.5f : -0.5f) * w, py = (i & 2 ? 0.5f : -0.5f) * h;
            hx[i] = (x + w / 2 * !cp[view].hole_own + px * ca - py * sa) / wk;
            hy[i] = y + h / 2 * !cp[view].hole_own + px * sa + py * ca;
        }
        quad(rec, view, hx, hy, HOLE_X / 2, 0, (HOLE_X + cp[view].hole_w) / 2, cp[view].hole_h / 2);
    }
}
void cockpit_draw(int view, uint32_t rec, uint32_t car) /* four.c, after the view's world is built (car: first person's, or 0) */
{
    WmView wv;
    if (view < 0 || view > 3 || !rec) return;
    const HudSettings *hs = hud_of(view);
    static int test = -2; /* tests: TM2PC_TEST_HOLES=0..3, every player's */
    if (test == -2) test = getenv("TM2PC_TEST_HOLES") ? atoi(getenv("TM2PC_TEST_HOLES")) : -1;
    int fp = car && first_person(view), holes = test >= 0 ? test : hs->bullet_holes; /* 0 in a cockpit, 1 first person, 2 every camera, 3 off */
    if (!fp) {
        extern int killcam_replaying;
        int killcam_showing(void), photo_open(void), podium_scene_on(void), replay_playing(void), vp_watch_hud(int player);
        if (holes != 2 || killcam_replaying || killcam_showing() || photo_open() || podium_scene_on() || replay_playing() || vp_watch_hud(view)) return;
        car = VIEW_REC(view);
        if (!car || mem_r8(&M.cpu, car + 0x9C) || (int32_t)mem_r32(&M.cpu, car + 0x1F0) <= 0) { cp[view].holes = 0; return; }
    }
    int h = humans_of_slot(view), mod = mod_car_index(mod_cars_human_car(h < 0 ? 0 : h));
    if (!cp[view].loaded || cp[view].mod != mod || cp[view].generation != mods_generation()) load(view, mod);
    if (!wm_view(view, &wv)) return;
    float vw = (float)wv.cx * 2, vh = (float)wv.cy * 2, wk = wide_k(), pic[4];
    if (vw < 1 || vh < 1 || wk <= 0) return;
    int on = fp && cp[view].on, hole_here = on ? holes != 3 : holes == 2 || (fp && holes == 1);
    if (on) picture_rect(vw * wk, vh, pic);
    else pic[0] = pic[1] = 0, pic[2] = vw * wk, pic[3] = vh;
    float kx = pic[2] / VIEW_W / wk, ky = pic[3] / VIEW_H, x0 = pic[0] / wk;
    if (on && cp[view].wheel_w) { /* (put first: drawn over the cockpit) */
        int limit = (int16_t)mem_r16(&M.cpu, car + 0x1B0), steer = (int16_t)mem_r16(&M.cpu, car + 0x6DC);
        float want = limit > 0 ? (float)steer / limit : 0;
        want = want < -1 ? -1 : want > 1 ? 1 : want;
        cp[view].turn += (want - cp[view].turn) * 0.3f;
        float a = cp[view].turn * TURN * 3.14159265f / 180, ca = cosf(a), sa = sinf(a), x[4], y[4];
        for (int i = 0; i < 4; i++) {
            float px = (i & 1 ? 0.5f : -0.5f) * cp[view].wheel_w, py = (i & 2 ? 0.5f : -0.5f) * cp[view].wheel_h;
            x[i] = x0 + (cp[view].at_x + px * ca - py * sa) * kx;
            y[i] = (cp[view].at_y + px * sa + py * ca) * ky;
        }
        memcpy(cp[view].wheel_x, x, sizeof x), memcpy(cp[view].wheel_y, y, sizeof y);
        quad(rec, view, x, y, 0, WHEEL_Y / 2, cp[view].wheel_w / 2, (WHEEL_Y + cp[view].wheel_h) / 2);
    }
    if (on) {
        const float x[4] = {x0, x0 + VIEW_W * kx, x0, x0 + VIEW_W * kx}, y[4] = {0, 0, VIEW_H * ky, VIEW_H * ky};
        quad(rec, view, x, y, 0, 0, VIEW_W / 2, VIEW_H / 2);
    }
    if (hole_here) draw_holes(view, rec, car, pic, wk);
    else cp[view].holes = 0;
}
