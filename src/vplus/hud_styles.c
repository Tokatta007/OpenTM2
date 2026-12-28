/* HUD styles (Customize HUD > Style): Twisted Metal 2 (the game's parts),
 * TM:Black and TM2012. In the last two the game's health, energy, turbo and
 * weapon parts are left out (hud_layout.c drops their primitives by their
 * place in the player's HUD record) and drawn here instead, from the
 * player's car (health, energy, turbo, the weapons and their counts), with
 * the game's own weapon pictures (the record's big icons) and bars in the
 * game's look. The radar, the target and the messages stay the game's.
 *
 * TM:Black: in the bottom right corner a weapons box (the chosen weapon,
 * the one before and after it small at its sides, its count), the health
 * as an upright bar to its right, under them two bars: energy (blue) and
 * turbo (orange).
 * TM2012: energy (blue) in the bottom left corner; health and under it a
 * smaller turbo bar (orange) in the bottom right; the weapons carried along
 * the bottom middle, see-through, the chosen one in the middle (the row
 * moves as the choice changes), only those with something left.
 *
 * Everything is drawn in the view's coordinates (under its drawing area),
 * scaled with the view and the HUD Size. */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "settings.h"
#include "vplus.h"
#include "hud_layout.h"
#include "cockpit.h"
void gte_precise_put(uint32_t ea, uint32_t word, float x, float y, float w); /* runtime/gte.c */
#include "cars.h" /* HUMAN_REC */
#include "super_weapons.h"
#include <SDL3/SDL_filesystem.h>
#include <psyz/video.h>
#include "ui/draw.h" /* image_load_bmp: the kill feed's pictures */
void hudlay_force(int group);
extern int hudstyle_raw;

#define PRIMS 0x80DDF000u      /* our list (4 KB, under the moved arrays at 80DE0000) */
#define PRIMS_END 0x80DDFF00u
#define TEXT_BUF 0x80DDFF00u   /* a number to print */
#define HUD_RECORD 1900u

static int style_chosen(void) /* the player's (0 TM2, 1 TM:Black, 2 TM:2012) */
{
    static int test = -2; /* tests: TM2PC_TEST_HUD_STYLE=0/1/2, every player's style */
    if (test == -2) test = getenv("TM2PC_TEST_HUD_STYLE") ? atoi(getenv("TM2PC_TEST_HUD_STYLE")) : -1;
    if (test >= 0) return test % 3; /* (3: TM2's list, below) */
    return settings_video.hud_style == 1 || settings_video.hud_style == 2 ? settings_video.hud_style : 0;
}

int hudstyle(void) { return hudlay_cockpit() ? 3 : style_chosen(); } /* (3: the Cockpit HUD, the style's parts in its panel) */

/* hud_layout.c: the record parts a style replaces (offsets in a player's HUD record) */
int hudstyle_drops(uint32_t offset)
{
    if (!hudstyle()) return 0;
    return (offset >= 0x024 && offset < 0x06C) || /* health and its back */
           (offset >= 0x0B4 && offset < 0x0FC) || /* energy and its back */
           (offset >= 0x100 && offset < 0x5D0) || /* weapon markers, icons, counts, the list's box */
           (offset >= 0x6B8 && offset < 0x70C);   /* turbo's icon and number (the speedometer stays) */
}

static uint32_t at, prev_node, at_end = PRIMS_END;
static void begin(void) { at = PRIMS; at_end = PRIMS_END; prev_node = 0; }
static uint32_t node(int words) /* a primitive of n words after its tag, linked after the last */
{
    if (at + 4u * (uint32_t)(words + 1) > at_end) return 0;
    uint32_t n = at;
    mem_w32(&M.cpu, n, ((uint32_t)words << 24) | 0xFFFFFF);
    if (prev_node) mem_w32(&M.cpu, prev_node, (mem_r32(&M.cpu, prev_node) & 0xFF000000u) | (n & 0xFFFFFF));
    prev_node = n;
    at += 4u * (uint32_t)(words + 1);
    return n + 4;
}
static float sq = 1; /* widescreen: drawn in the view as seen (wider), x squeezed back into the game's frame */
static int sqx(int x) { return sq == 1 ? x : (int)lrintf(x * sq); }
static uint32_t xy(int x, int y) { return ((uint32_t)(uint16_t)y << 16) | (uint16_t)sqx(x); }
static void mode(int abr, uint32_t tpage) /* draw mode: blending (abr) and texture page */
{
    uint32_t p = node(1);
    if (p) mem_w32(&M.cpu, p, 0xE1000000u | 0x200u | (tpage & 0x1FF & ~0x60u) | ((uint32_t)(abr & 3) << 5));
}
static void rect(int x, int y, int w, int h, int r, int g, int b, int semi)
{
    if (w <= 0 || h <= 0) return;
    uint32_t p = node(3);
    if (!p) return;
    mem_w32(&M.cpu, p, ((0x60u | (semi ? 2u : 0)) << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r);
    int x1 = sqx(x + w);
    mem_w32(&M.cpu, p + 4, xy(x, y));
    mem_w32(&M.cpu, p + 8, ((uint32_t)h << 16) | (uint32_t)(x1 - sqx(x) > 0 ? x1 - sqx(x) : 1));
}
static void bar(int x, int y, int w, int h, int r0, int g0, int b0, int r1, int g1, int b1) /* a gradient, left to right */
{
    if (w <= 0 || h <= 0) return;
    uint32_t p = node(8);
    if (!p) return;
    mem_w32(&M.cpu, p, (0x38u << 24) | ((uint32_t)b0 << 16) | ((uint32_t)g0 << 8) | (uint32_t)r0);
    mem_w32(&M.cpu, p + 4, xy(x, y));
    mem_w32(&M.cpu, p + 8, ((uint32_t)b1 << 16) | ((uint32_t)g1 << 8) | (uint32_t)r1);
    mem_w32(&M.cpu, p + 12, xy(x + w, y));
    mem_w32(&M.cpu, p + 16, ((uint32_t)b0 << 16) | ((uint32_t)g0 << 8) | (uint32_t)r0);
    mem_w32(&M.cpu, p + 20, xy(x, y + h));
    mem_w32(&M.cpu, p + 24, ((uint32_t)b1 << 16) | ((uint32_t)g1 << 8) | (uint32_t)r1);
    mem_w32(&M.cpu, p + 28, xy(x + w, y + h));
}
static void rect_px(int x0, int y, int x1, int h, int r, int g, int b, int semi) /* x already squeezed (widescreen) */
{
    if (x1 <= x0 || h <= 0) return;
    uint32_t p = node(3);
    if (!p) return;
    mem_w32(&M.cpu, p, ((0x60u | (semi ? 2u : 0)) << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r);
    mem_w32(&M.cpu, p + 4, ((uint32_t)(uint16_t)y << 16) | (uint16_t)x0);
    mem_w32(&M.cpu, p + 8, ((uint32_t)h << 16) | (uint32_t)(x1 - x0));
}
static void frame(int x, int y, int w, int h, int t) /* the game's dark frame: a back, a thin light edge */
{
    int x0 = sqx(x), x1 = sqx(x + w); /* (the edge t whole pixels on both sides, however squeezed) */
    rect_px(x0 - t, y - t, x1 + t, h + 2 * t, 20, 60, 20, 1);
    rect_px(x0, y, x1, h, 0, 0, 0, 1);
}
/* a sprite of the HUD record, scaled: the big weapon icons (TM2Sprt at +0x240 + slot x 0x14, their draw
 * modes after the ten at + 10 x 0x14 + slot x 12) or the weapon names of the list (+0x100, the same); its
 * texture page from the draw mode; rgb 0x808080 as it is (a name: the HUD's green); see-through or not */
static void sprite(uint32_t hud, uint32_t base, int slot, int cx, int cy, float s, int semi, uint32_t rgb, int left)
{
    uint32_t spr = hud + base + 0x14u * (uint32_t)slot, md = hud + base + 0x14u * 10 + 12u * (uint32_t)slot;
    uint32_t uvc = mem_r32(&M.cpu, spr + 12), wh = mem_r32(&M.cpu, spr + 16);
    int w = (int)(wh & 0xFFFF), h = (int)(wh >> 16);
    if (w <= 0 || h <= 0 || w > 128 || h > 128) return;
    uint32_t e1 = mem_r32(&M.cpu, md + 4);
    if ((e1 >> 24) != 0xE1) e1 = mem_r32(&M.cpu, md + 8);
    mode(0, e1);
    int dw = (int)(w * s + 0.5f), dh = (int)(h * s + 0.5f), x0 = left ? cx : cx - dw / 2, y0 = cy - dh / 2;
    int u = (int)(uvc & 0xFF), v = (int)((uvc >> 8) & 0xFF), u1 = u + w > 255 ? 255 : u + w, v1 = v + h > 255 ? 255 : v + h;
    uint32_t p = node(9);
    if (!p) return;
    mem_w32(&M.cpu, p, ((0x2Cu | (semi ? 2u : 0)) << 24) | (rgb & 0xFFFFFF));
    mem_w32(&M.cpu, p + 4, xy(x0, y0));
    mem_w32(&M.cpu, p + 8, (uvc & 0xFFFF0000u) | ((uint32_t)v << 8) | (uint32_t)u);
    mem_w32(&M.cpu, p + 12, xy(x0 + dw, y0));
    mem_w32(&M.cpu, p + 16, ((e1 & 0x9FFu) << 16) | ((uint32_t)v << 8) | (uint32_t)u1);
    mem_w32(&M.cpu, p + 20, xy(x0, y0 + dh));
    mem_w32(&M.cpu, p + 24, ((uint32_t)v1 << 8) | (uint32_t)u);
    mem_w32(&M.cpu, p + 28, xy(x0 + dw, y0 + dh));
    mem_w32(&M.cpu, p + 32, ((uint32_t)v1 << 8) | (uint32_t)u1);
}
static void sprite_ink(uint32_t hud, uint32_t base, int slot, int *l, int *r);
static void icon(uint32_t hud, int slot, int cx, int cy, float s, int semi) /* centered on its picture (not its sprite's box) */
{
    int l, r;
    sprite_ink(hud, 0x240, slot, &l, &r);
    sprite(hud, 0x240, slot, cx - (int)((l + r) * s / 2 + 0.5f), cy, s, semi, 0x808080u, 1);
}

/* A sprite's lettering, left to right (its columns with a non-clear pixel): the weapon names sit at
 * the left of their images. Read once from VRAM per image (its place, size and palette). */
void gpu_vram_read(int x, int y, int w, int h, uint16_t *p); /* runtime/gpu_psyz.c */
static void sprite_ink(uint32_t hud, uint32_t base, int slot, int *l, int *r)
{
    static struct { uint32_t uvc, wh, e1; int l, r; } cache[32];
    static int next;
    static uint16_t pix[128 * 130], pal[256];
    uint32_t spr = hud + base + 0x14u * (uint32_t)slot, md = hud + base + 0x14u * 10 + 12u * (uint32_t)slot;
    uint32_t uvc = mem_r32(&M.cpu, spr + 12), wh = mem_r32(&M.cpu, spr + 16), e1 = mem_r32(&M.cpu, md + 4);
    if ((e1 >> 24) != 0xE1) e1 = mem_r32(&M.cpu, md + 8);
    int w = (int)(wh & 0xFFFF), h = (int)(wh >> 16);
    *l = 0;
    *r = w;
    if (w <= 0 || h <= 0 || w > 128 || h > 128) return;
    for (int i = 0; i < 32; i++)
        if (cache[i].uvc == uvc && cache[i].wh == wh && cache[i].e1 == e1) { *l = cache[i].l; *r = cache[i].r; return; }
    int tp = (int)(e1 >> 7) & 3, tx = (int)(e1 & 0xF) * 64, ty = (int)((e1 >> 4) & 1) * 256;
    int u = (int)(uvc & 0xFF), v = (int)((uvc >> 8) & 0xFF), clut = (int)(uvc >> 16);
    int per = tp == 0 ? 4 : tp == 1 ? 2 : 1, x0 = tx + u / per, words = (u % per + w + per - 1) / per;
    if (tp < 2) gpu_vram_read((clut & 0x3F) * 16, (clut >> 6) & 0x1FF, tp == 0 ? 16 : 256, 1, pal);
    gpu_vram_read(x0, ty + v, words, h, pix);
    int lo = w, hi = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int t = u % per + x;
            uint16_t word = pix[y * words + t / per];
            uint16_t c = tp == 0 ? pal[(word >> (4 * (t & 3))) & 0xF] : tp == 1 ? pal[(word >> (8 * (t & 1))) & 0xFF] : word;
            if (c) { if (x < lo) lo = x; if (x > hi) hi = x; }
        }
    if (hi >= lo) { *l = lo; *r = hi + 1; }
    cache[next].uvc = uvc; cache[next].wh = wh; cache[next].e1 = e1; cache[next].l = *l; cache[next].r = *r;
    next = (next + 1) % 32;
}
static void weapon_name(uint32_t hud, int slot, int cx, int cy, float s) /* its lettering centred on cx */
{
    int l, r;
    sprite_ink(hud, 0x100, slot, &l, &r);
    sprite(hud, 0x100, slot, cx - (int)((l + r) * s / 2 + 0.5f), cy, s, 0, 0x30E830u, 1);
}
/* A count: the game's font 2 (as at full size), centred on x, in the HUD's green, at the HUD's scale k: its
 * letters as sprites in an order table of our own, drawn through the layout (hud_layout.c) scaled by k about
 * the count's middle first, so it shrinks with the rest of the HUD (more players, the HUD's size). The kill
 * feed's way (fixes.c feed_text); fontPrintXY draws straight to the screen, past the layout. */
#define NUM_OT 0x80DF6A00u      /* (high RAM: an order table of 2, */
#define NUM_SPRITES 0x80DF6A10u /*  then the draw mode and 20 bytes a letter) */
void hudlay_prescale(int x, int y, float k);
void hudlay_unmap(int X, int Y, int *x, int *y);
float hudlay_wk(void);
static int number_dark; /* the count drawn black (a remote bomb out: below) */
static void number(int n, int x, int y, float k)
{
    const int font = 2;
    char t[12];
    int len = snprintf(t, sizeof t, "%d", n);
    for (int i = 0; i <= len; i++) mem_w8(&M.cpu, TEXT_BUF + (uint32_t)i, (uint8_t)t[i]);
    uint32_t font_was = vp_font_color_get(font);
    if (number_dark) guest_call(GA(0x80114284u), (uint32_t)font, 0, 0, 0);
    else guest_call(GA(0x80114284u), (uint32_t)font, 36, 150, 36); /* fontSetColor */
    int w = (int)guest_call(GA(0x8011355Cu), (uint32_t)font, TEXT_BUF, 0, 0); /* fontStringWidth: centred on x exactly */
    for (uint32_t o = 0; o < 12; o += 4) mem_w32(&M.cpu, NUM_SPRITES + o, mem_r32(&M.cpu, GA(0x80181E28u) + o)); /* font 2's draw mode */
    /* through the layout: in the view's own places (squeezed for widescreen there), scaled by k about its middle */
    hudlay_force(G_VIEW);
    hudstyle_raw = 0;
    hudlay_prescale(x, y + 5, k);
    guest_call(GA(0x80141938u), NUM_OT, 2, 0, 0); /* ClearOTagR */
    guest_call7(GA(0x801139D8u), (uint32_t)font, (uint32_t)(x - w / 2), (uint32_t)y, NUM_SPRITES, NUM_SPRITES + 12, TEXT_BUF, NUM_OT); /* fontSpritePrintXY */
    guest_call(GA(0x80141A30u), NUM_OT + 4, 0, 0, 0); /* DrawOTag */
    hudlay_prescale(0, 0, 1);
    hudstyle_raw = 1;
    hudlay_force(G_C);
    vp_font_color_put(font, font_was); /* (the color it had: vp_font_color_get) */
}
/* the game's health bar colors (UAdashHealthColor by hudHealthLevel: >= 41%, >= 13%, > 0): its two ends */
static void health_rgb(int pct, int c[6])
{
    static const int lv[4][6] = {{255, 0, 0, 255, 0, 0}, {255, 42, 0, 255, 115, 0}, {186, 155, 32, 221, 231, 50},
                                 {0, 112, 10, 49, 148, 41}};
    int l = pct >= 41 ? 3 : pct >= 13 ? 2 : pct > 0;
    for (int i = 0; i < 6; i++) c[i] = lv[l][i];
}
static void vbar(int x, int y, int w, int h, const int c[6]) /* upright: the dark end at the bottom */
{
    if (w <= 0 || h <= 0) return;
    uint32_t p = node(8);
    if (!p) return;
    uint32_t top = ((uint32_t)c[5] << 16) | ((uint32_t)c[4] << 8) | (uint32_t)c[3], bot = ((uint32_t)c[2] << 16) | ((uint32_t)c[1] << 8) | (uint32_t)c[0];
    mem_w32(&M.cpu, p, (0x38u << 24) | top);
    mem_w32(&M.cpu, p + 4, xy(x, y));
    mem_w32(&M.cpu, p + 8, top);
    mem_w32(&M.cpu, p + 12, xy(x + w, y));
    mem_w32(&M.cpu, p + 16, bot);
    mem_w32(&M.cpu, p + 20, xy(x, y + h));
    mem_w32(&M.cpu, p + 24, bot);
    mem_w32(&M.cpu, p + 28, xy(x + w, y + h));
}

int hudstyle_raw; /* hud_layout.c: our own list and text, drawn as they are */

/* The kill feed's weapon: a HUD icon (the player's HUD record, by weapon slot), w wide, its left at x
 * and its middle at cy, in the game's HUD coordinates (drawn through the layout, as the feed's text) */
void hudstyle_feed_icon(int player, int slot, int x, int cy, int w)
{
    if (player < 0 || player > 3 || slot < 0 || slot > 9) return;
    uint32_t hud = RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player, spr = hud + 0x240 + 0x14u * (uint32_t)slot;
    int sw = (int)(mem_r32(&M.cpu, spr + 16) & 0xFFFF);
    if (sw <= 0 || sw > 128) return;
    begin();
    sprite(hud, 0x240, slot, x, cy, (float)w / sw, 0, 0x808080u, 1);
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
}

/* The kill feed's mine (which 0) or freeze shot (1): the sprite in this arena's VRAM (decomp request 81:
 * portWeaponIcon), w wide, opaque (the game blends them; opaque reads best on the HUD). 0: none here (w 0: only that) */
int hudstyle_feed_vram_icon(int which, int x, int cy, int w)
{
    static uint32_t fn = 1;
    if (fn == 1) fn = port_sym("portWeaponIcon");
    const uint32_t out = TEXT_BUF + 0x80; /* (a TM2PortIcon: tpage, clut, u v w h, colour) */
    if (!fn || !guest_call(fn, (uint32_t)which, 0, out, 0)) return 0;
    uint32_t tpage = mem_r16(&M.cpu, out), clut = mem_r16(&M.cpu, out + 2);
    int u = mem_r8(&M.cpu, out + 4), v = mem_r8(&M.cpu, out + 5), iw = mem_r8(&M.cpu, out + 6), ih = mem_r8(&M.cpu, out + 7);
    if (iw <= 0 || ih <= 0) return 0;
    if (w <= 0) return 1;
    int dh = (ih * w + iw / 2) / iw, x0 = x, y0 = cy - dh / 2;
    int u1 = u + iw > 255 ? 255 : u + iw, v1 = v + ih > 255 ? 255 : v + ih;
    begin();
    mode(0, tpage);
    uint32_t p = node(9);
    if (!p) return 0;
    uint32_t rgb = mem_r32(&M.cpu, out + 8) & 0xFFFFFFu; /* (the model's colour: the freeze's blue) */
    if (!rgb) rgb = 0x808080u;
    mem_w32(&M.cpu, p, (0x2Cu << 24) | rgb);
    mem_w32(&M.cpu, p + 4, xy(x0, y0));
    mem_w32(&M.cpu, p + 8, (clut << 16) | ((uint32_t)v << 8) | (uint32_t)u);
    mem_w32(&M.cpu, p + 12, xy(x0 + w, y0));
    mem_w32(&M.cpu, p + 16, ((tpage & 0x9FFu) << 16) | ((uint32_t)v << 8) | (uint32_t)u1);
    mem_w32(&M.cpu, p + 20, xy(x0, y0 + dh));
    mem_w32(&M.cpu, p + 24, ((uint32_t)v1 << 8) | (uint32_t)u);
    mem_w32(&M.cpu, p + 28, xy(x0 + w, y0 + dh));
    mem_w32(&M.cpu, p + 32, ((uint32_t)v1 << 8) | (uint32_t)u1);
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
    return 1;
}

/* The kill feed's own pictures (art/feed_*.png, Gibbers's, 2026-12-04): the machine gun, the freeze, a ram, a car wrecked
 * (the last two twice as wide). Each drawn as a quad of a 15-bit texture page in a corner of VRAM no battle draws from
 * (x 832.., v 200..231 of the page at 832, 256; car select's names use v 144..191 of it), whose texels the renderer
 * takes from the picture (PSY-Z patch 10, HD texture replacement, slots 7-10): the black around each picture see-through.
 * 0: not here (a renderer without it, the files missing): the feed's words. */
enum { FEED_PICS = 4, FEED_HD_SLOT = 7, FEED_PAGE_X = 832, FEED_V = 200, FEED_UP = 8,
       FEED_TPAGE = (FEED_PAGE_X / 64) | (1 << 4) | (2 << 7) };
static const char *const feed_pic_file[FEED_PICS] = {"feed_gun.png", "feed_freeze.png", "feed_ram.png", "feed_wreck.png"};
static const int feed_pic_u[FEED_PICS] = {0, 32, 64, 128};
static int feed_pic_w[FEED_PICS], feed_pic_h[FEED_PICS];
static int feed_pics_ready(void)
{
    static int ready = -1;
    if (ready >= 0) return ready;
    ready = 0;
    const char *base = SDL_GetBasePath();
    int got = 0;
    for (int k = 0; k < FEED_PICS; k++) {
        char path[1024];
        snprintf(path, sizeof path, "%sart/%s", base ? base : "", feed_pic_file[k]);
        Image im = image_load_bmp(path);
        int want_w = k < 2 ? 32 : 64;
        if (!im.px || im.w != want_w || im.h != 32) { image_free(&im); continue; }
        /* see-through: the black joined to the picture's edges (black inside it, a tire, stays) */
        int w = im.w, h = im.h;
        uint8_t *clear = calloc((size_t)w * h, 1);
        int *todo = malloc(sizeof(int) * (size_t)w * h), n = 0;
        if (!clear || !todo) { free(clear); free(todo); image_free(&im); continue; }
#define FEED_DARK(i) (im.px[3 * (i)] + im.px[3 * (i) + 1] + im.px[3 * (i) + 2] <= 24)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if ((x == 0 || y == 0 || x == w - 1 || y == h - 1) && FEED_DARK(y * w + x) && !clear[y * w + x])
                    clear[y * w + x] = 1, todo[n++] = y * w + x;
        while (n) {
            int i = todo[--n], x = i % w, y = i / w;
            const int nb[4] = {x > 0 ? i - 1 : -1, x < w - 1 ? i + 1 : -1, y > 0 ? i - w : -1, y < h - 1 ? i + w : -1};
            for (int d = 0; d < 4; d++)
                if (nb[d] >= 0 && !clear[nb[d]] && FEED_DARK(nb[d])) clear[nb[d]] = 1, todo[n++] = nb[d];
        }
#undef FEED_DARK
        /* FEED_UP times as big, each pixel a block: the renderer's smooth sampling keeps the pixel art's edges */
        int W = w * FEED_UP, H = h * FEED_UP;
        uint8_t *rgba = malloc((size_t)W * H * 4);
        if (rgba) {
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    int i = (y / FEED_UP) * w + x / FEED_UP;
                    uint8_t *o = rgba + 4 * ((size_t)y * W + x);
                    o[0] = im.px[3 * i], o[1] = im.px[3 * i + 1], o[2] = im.px[3 * i + 2], o[3] = clear[i] ? 0 : 255;
                }
            if (Psyz_VideoSetTextureHD(FEED_HD_SLOT + k, FEED_PAGE_X, 256, -1, feed_pic_u[k], FEED_V, feed_pic_u[k] + w,
                                       FEED_V + h, rgba, W, H)) {
                feed_pic_w[k] = w, feed_pic_h[k] = h;
                got++;
            }
            free(rgba);
        }
        free(clear);
        free(todo);
        image_free(&im);
    }
    fprintf(stderr, "kill feed: %d of %d pictures%s\n", got, FEED_PICS, got < FEED_PICS ? " (the others: words)" : "");
    ready = 1;
    return ready;
}
int hudstyle_feed_pic_width(int k, int h) /* picture k's width at height h; 0: not here */
{
    if (k < 0 || k >= FEED_PICS || !feed_pics_ready() || !feed_pic_w[k]) return 0;
    return h * feed_pic_w[k] / feed_pic_h[k];
}
int hudstyle_feed_pic_at(int k, uint32_t *tpage, int uv[4]) /* picture k's texture page and corners (vplus/super_weapons.c) */
{
    if (k < 0 || k >= FEED_PICS || !feed_pics_ready() || !feed_pic_w[k]) return 0;
    *tpage = FEED_TPAGE;
    uv[0] = feed_pic_u[k], uv[1] = FEED_V, uv[2] = uv[0] + feed_pic_w[k] - 1, uv[3] = FEED_V + feed_pic_h[k] - 1;
    return 1;
}
void hudstyle_feed_pic(int k, int x, int cy, int h) /* picture k, h tall, its left at x and middle at cy (the HUD's units) */
{
    int w = hudstyle_feed_pic_width(k, h);
    if (!w) return;
    int y0 = cy - h / 2, u = feed_pic_u[k], u1 = u + feed_pic_w[k], v = FEED_V, v1 = FEED_V + feed_pic_h[k];
    if (u1 > 255) u1 = 255;
    begin();
    mode(0, FEED_TPAGE);
    uint32_t p = node(9);
    if (!p) return;
    mem_w32(&M.cpu, p, (0x2Cu << 24) | 0x808080u); /* (a textured quad, opaque, its colors as they are) */
    mem_w32(&M.cpu, p + 4, xy(x, y0));
    mem_w32(&M.cpu, p + 8, ((uint32_t)v << 8) | (uint32_t)u);
    mem_w32(&M.cpu, p + 12, xy(x + w, y0));
    mem_w32(&M.cpu, p + 16, ((uint32_t)FEED_TPAGE << 16) | ((uint32_t)v << 8) | (uint32_t)u1);
    mem_w32(&M.cpu, p + 20, xy(x, y0 + h));
    mem_w32(&M.cpu, p + 24, ((uint32_t)v1 << 8) | (uint32_t)u);
    mem_w32(&M.cpu, p + 28, xy(x + w, y0 + h));
    mem_w32(&M.cpu, p + 32, ((uint32_t)v1 << 8) | (uint32_t)u1);
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
}

/* The super weapons' own pictures (art/super_*.png, Gibbers's, 2026-12-21), per weapon (napalm, guns, cone): its icon
 * (32 x 32: the weapons bay), its label (32 x 8: the TM2 list's rows), its pickup's card (32 wide, up to 64 tall) and
 * its name over the pickup (up to 128 x 32). Three HD slots (12-14) on the kill feed's page, at v 0..103 (nothing
 * else of ours there): the icons and labels, the cards, the names; each picture in its own cell, the black around it
 * see-through. Missing: the red stand-ins of before. */
enum { SUP_ICON, SUP_LABEL, SUP_PICKUP, SUP_NAME, SUP_PARTS, SUP_HD_SLOT = 12 };
static const char *const sup_weapon[SUPER_COUNT] = {"napalm", "guns", "cone"}; /* (SUPER_NAPALM, SUPER_GUNS, SUPER_CONES) */
static const char *const sup_part[SUP_PARTS] = {"icon", "label", "pickup", "name"};
static const int sup_max[SUP_PARTS][2] = {{32, 32}, {32, 8}, {32, 64}, {128, 32}};
static int sup_wh[SUPER_COUNT][SUP_PARTS][2];
static void sup_cell(int k, int part, int *u, int *v) /* the picture's top-left in the page */
{
    *u = part == SUP_NAME ? 96 : 32 * k;
    *v = part == SUP_ICON ? 0 : part == SUP_LABEL ? 32 : part == SUP_PICKUP ? 40 : 32 * k;
}
static int sup_pics_ready(void)
{
    static int ready = -1;
    if (ready >= 0) return ready;
    ready = 1;
    static const int slot_rect[3][4] = {{0, 0, 96, 40}, {0, 40, 96, 104}, {96, 0, 224, 96}}; /* u0, v0, u1, v1 */
    const char *base = SDL_GetBasePath();
    int got = 0;
    for (int s = 0; s < 3; s++) {
        int RW = slot_rect[s][2] - slot_rect[s][0], RH = slot_rect[s][3] - slot_rect[s][1];
        int up = 512 / (RW > RH ? RW : RH), W = RW * up, H = RH * up;
        uint8_t *rgba = calloc((size_t)W * H * 4, 1);
        if (!rgba) continue;
        int any = 0;
        for (int k = 0; k < SUPER_COUNT; k++)
            for (int part = 0; part < SUP_PARTS; part++) {
                if ((part == SUP_ICON || part == SUP_LABEL) != (s == 0) || (part == SUP_PICKUP) != (s == 1) || (part == SUP_NAME) != (s == 2))
                    continue;
                char path[1024];
                snprintf(path, sizeof path, "%sart/super_%s_%s.png", base ? base : "", sup_weapon[k], sup_part[part]);
                Image im = image_load_bmp(path);
                int w = im.w, h = im.h;
                if (!im.px || w < 1 || h < 1 || w > sup_max[part][0] || h > sup_max[part][1]) { image_free(&im); continue; }
                uint8_t *clear = calloc((size_t)w * h, 1);
                int *todo = malloc(sizeof(int) * (size_t)w * h), n = 0;
                if (!clear || !todo) { free(clear); free(todo); image_free(&im); continue; }
#define SUP_DARK(i) (im.px[3 * (i)] + im.px[3 * (i) + 1] + im.px[3 * (i) + 2] <= 24)
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++)
                        if ((part == SUP_LABEL || x == 0 || y == 0 || x == w - 1 || y == h - 1) && SUP_DARK(y * w + x) && !clear[y * w + x])
                            /* (a label: all its black, the holes of its letters too, as the game's names in the list) */
                            clear[y * w + x] = 1, todo[n++] = y * w + x;
                while (n) {
                    int i = todo[--n], x = i % w, y = i / w;
                    const int nb[4] = {x > 0 ? i - 1 : -1, x < w - 1 ? i + 1 : -1, y > 0 ? i - w : -1, y < h - 1 ? i + w : -1};
                    for (int d = 0; d < 4; d++)
                        if (nb[d] >= 0 && !clear[nb[d]] && SUP_DARK(nb[d])) clear[nb[d]] = 1, todo[n++] = nb[d];
                }
#undef SUP_DARK
                int u, v;
                sup_cell(k, part, &u, &v);
                u -= slot_rect[s][0], v -= slot_rect[s][1];
                for (int y = 0; y < h * up; y++)
                    for (int x = 0; x < w * up; x++) {
                        int i = (y / up) * w + x / up;
                        uint8_t *o = rgba + 4 * ((size_t)(v * up + y) * W + (size_t)(u * up + x));
                        o[0] = im.px[3 * i], o[1] = im.px[3 * i + 1], o[2] = im.px[3 * i + 2], o[3] = clear[i] ? 0 : 255;
                    }
                sup_wh[k][part][0] = w, sup_wh[k][part][1] = h;
                any++;
                free(clear);
                free(todo);
                image_free(&im);
            }
        if (any && !Psyz_VideoSetTextureHD(SUP_HD_SLOT + s, FEED_PAGE_X, 256, -1, slot_rect[s][0], slot_rect[s][1],
                                           slot_rect[s][2], slot_rect[s][3], rgba, W, H))
            for (int k = 0; k < SUPER_COUNT; k++)
                for (int part = 0; part < SUP_PARTS; part++)
                    if ((s == 0 && part <= SUP_LABEL) || (s == 1 && part == SUP_PICKUP) || (s == 2 && part == SUP_NAME))
                        sup_wh[k][part][0] = sup_wh[k][part][1] = 0, any = 0;
        got += any;
        free(rgba);
    }
    int pics = 0;
    for (int k = 0; k < SUPER_COUNT; k++)
        for (int part = 0; part < SUP_PARTS; part++) pics += sup_wh[k][part][0] > 0;
    fprintf(stderr, "super weapons: %d of %d pictures\n", pics, SUPER_COUNT * SUP_PARTS);
    return ready;
}
/* a super weapon's picture: its texture page, its corners (inclusive) and size; 0 none (vplus/super_weapons.c too) */
int hudstyle_super_pic(int what, int part, uint32_t *tpage, int uv[4], int wh[2])
{
    if (what < 0 || what >= SUPER_COUNT || part < 0 || part >= SUP_PARTS || !sup_pics_ready() || !sup_wh[what][part][0]) return 0;
    int u, v;
    sup_cell(what, part, &u, &v);
    *tpage = FEED_TPAGE;
    uv[0] = u, uv[1] = v, uv[2] = u + sup_wh[what][part][0] - 1, uv[3] = v + sup_wh[what][part][1] - 1;
    if (wh) wh[0] = sup_wh[what][part][0], wh[1] = sup_wh[what][part][1];
    return 1;
}
/* drawn: w x h, its middle at (cx, cy), the colors modulated by rgb (0x808080 as they are) */
static int sup_pic(int what, int part, int cx, int cy, int w, int h, uint32_t rgb, int semi)
{
    uint32_t tpage;
    int uv[4];
    if (!hudstyle_super_pic(what, part, &tpage, uv, NULL)) return 0;
    mode(0, tpage);
    uint32_t p = node(9);
    if (!p) return 0;
    int x0 = cx - w / 2, y0 = cy - h / 2;
    mem_w32(&M.cpu, p, ((0x2Cu | (semi ? 2u : 0)) << 24) | (rgb & 0xFFFFFF));
    mem_w32(&M.cpu, p + 4, xy(x0, y0));
    mem_w32(&M.cpu, p + 8, (uint32_t)(uv[1] << 8 | uv[0]));
    mem_w32(&M.cpu, p + 12, xy(x0 + w, y0));
    mem_w32(&M.cpu, p + 16, tpage << 16 | (uint32_t)(uv[1] << 8 | (uv[2] + 1)));
    mem_w32(&M.cpu, p + 20, xy(x0, y0 + h));
    mem_w32(&M.cpu, p + 24, (uint32_t)((uv[3] + 1) << 8 | uv[0]));
    mem_w32(&M.cpu, p + 28, xy(x0 + w, y0 + h));
    mem_w32(&M.cpu, p + 32, (uint32_t)((uv[3] + 1) << 8 | (uv[2] + 1)));
    return 1;
}

/* The TM2 style's turbo as a thin orange bar (Turbo shown as: Bar) under the health bar, in the game's
 * HUD coordinates (laid out with the health: hud_layout.c; in split screen the health is moved up to
 * make room). src: the game's layout (0 one view, 1 side by side, 2 one above the other). */
int vp_watch_hud(int player); /* fixes.c: spectating (their own car's numbers left out) */
void hudstyle_tm2_turbo(int player, int src)
{
    if (vp_watch_hud(player)) return;
    if (hudstyle() || !settings_video.hud_turbo_bar || settings_video.hud_no_turbo || player < 0 || player > 3) return;
    int turbo = (int16_t)mem_r16(&M.cpu, VIEW_REC(player) + 0x7FA);
    int pct = turbo < 0 ? 0 : turbo > 1000 ? 100 : turbo / 10;
    int y = src == 0 ? 227 : src == 1 ? 234 : 114;
    hudlay_force(-1); /* (grouped by its place, with the health: the survival banner before it left G_C forced, and the bar
                       * went with the view's middle, right of the health and lower; the user's 2026-10-31) */
    begin();
    mode(0, 0);
    /* as long as the health bar and its back: one view 9..81 (the bar from 10), split 10..82 (from 11) */
    int bx = src == 0 ? 9 : 10, bw = 72, ix = src == 0 ? 10 : 11;
    /* the frame: the health bar's back (the HUD record's POLY_F4 after the health's POLY_G4, +0x48), its color and blending */
    uint32_t back = mem_r32(&M.cpu, RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player + 0x48 + 4);
    rect(bx, y - 1, bw, 5, (int)(back & 0xFF), (int)(back >> 8 & 0xFF), (int)(back >> 16 & 0xFF), (back >> 25) & 1);
    rect(ix, y, 70, 3, 0, 0, 0, 1);
    bar(ix, y, 70 * pct / 100, 3, 160, 60, 0, 255, 150, 20);
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0); /* (through the layout) */
}
static void draw_style(int player, int vw, int vh);
static int box_top[4], box_right[4]; /* a style's box, its top and right (draw_style): the super weapons over it */
/* A super weapon's icon (vplus/super_weapons.c), h tall, centered: Gibbers's picture; without it, red stand-ins (the
 * napalm and the special's globe from the HUD's icons, the machine gun the kill feed's picture) */
static void super_icon(uint32_t hud, int what, int cx, int cy, int h, int semi)
{
    const uint32_t red = 0x2828FFu;
    int wh[2], uvx[4];
    uint32_t tpx;
    if (hudstyle_super_pic(what, SUP_ICON, &tpx, uvx, wh)) { /* Gibbers's */
        sup_pic(what, SUP_ICON, cx, cy, h * wh[0] / wh[1], h, 0x808080u, semi);
        return;
    }
    if (what != SUPER_GUNS) {
        int slot = what == SUPER_NAPALM ? 5 : 0, l, r;
        int sh = (int)(mem_r32(&M.cpu, hud + 0x240 + 0x14u * (uint32_t)slot + 16) >> 16);
        if (sh <= 0) return;
        float s = (float)h / sh;
        sprite_ink(hud, 0x240, slot, &l, &r);
        sprite(hud, 0x240, slot, cx - (int)((l + r) * s / 2 + 0.5f), cy, s, semi, red, 1);
        return;
    }
    int hudstyle_feed_pic_at(int k, uint32_t *tpage, int uv[4]), uv[4];
    uint32_t tpage;
    if (!hudstyle_feed_pic_at(0, &tpage, uv)) return;
    mode(0, tpage);
    uint32_t p = node(9);
    if (!p) return;
    int w = h, x0 = cx - w / 2, y0 = cy - h / 2;
    mem_w32(&M.cpu, p, (0x2Cu << 24) | red);
    mem_w32(&M.cpu, p + 4, xy(x0, y0));
    mem_w32(&M.cpu, p + 8, (uint32_t)(uv[1] << 8 | uv[0]));
    mem_w32(&M.cpu, p + 12, xy(x0 + w, y0));
    mem_w32(&M.cpu, p + 16, tpage << 16 | (uint32_t)(uv[1] << 8 | (uv[2] + 1)));
    mem_w32(&M.cpu, p + 20, xy(x0, y0 + h));
    mem_w32(&M.cpu, p + 24, (uint32_t)((uv[3] + 1) << 8 | uv[0]));
    mem_w32(&M.cpu, p + 28, xy(x0 + w, y0 + h));
    mem_w32(&M.cpu, p + 32, (uint32_t)((uv[3] + 1) << 8 | (uv[2] + 1)));
}
static int super_kinds(int h) /* how many kinds a human holds */
{
    int n = 0;
    for (int k = 0; h >= 0 && k < SUPER_COUNT; k++) n += super_held(h, k) > 0;
    return n;
}
static int super_list(int player) /* this view has the TM2 List: rows under it */
{
    return !hudstyle() && mem_r8(&M.cpu, GA(0x80180A70u) + (uint32_t)(player & 3)) != 0;
}
int hudstyle_super_rows(int player) /* hud_layout.c: the list raised by this many rows (none: it scrolls instead) */
{
    (void)player;
    return 0;
}
/* The TM2 List with super weapons (the user's 2026-12-21): Homing Napalm and Dark Cone are rows after the game's (its
 * places, empty ones kept), in the box as tall as ever: it scrolls to show the chosen one (hud_layout.c moves the
 * game's names and counts up; small arrows say more is above or below). Drawing only: each view's own scroll. */
static int list_scroll[4];
static int list_count(uint32_t hud)
{
    int n = (int16_t)mem_r16(&M.cpu, hud + 0xFC);
    return n >= 1 && n <= 10 ? n : 8;
}
static int list_total(int player, int *chosen) /* rows: the game's, then the super weapons held; *chosen the chosen row */
{
    uint32_t rec = VIEW_REC(player);
    int h = (int16_t)mem_r16(&M.cpu, rec), sup = super_selected(h), total = list_count(RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player);
    *chosen = (int8_t)mem_r8(&M.cpu, rec + 0x7D5);
    static const int sk[2] = {SUPER_NAPALM, SUPER_CONES};
    for (int i = 0; i < 2; i++)
        if (super_held(h, sk[i]) > 0) {
            if (sk[i] == sup) *chosen = total;
            total++;
        }
    return total;
}
int hudstyle_list_scroll(int player) /* hud_layout.c: the rows scrolled off the top */
{
    if (player < 0 || player > 3 || hudstyle() || !vp_super_on() || !super_list(player) || vp_watch_hud(player)) return 0;
    int chosen, total = list_total(player, &chosen), count = list_count(RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player);
    int up = list_scroll[player];
    if (chosen >= 0 && chosen < up) up = chosen;
    if (chosen >= up + count) up = chosen - count + 1;
    if (up > total - count) up = total - count;
    if (up < 0) up = 0;
    return list_scroll[player] = up;
}
static void arrow(int x, int y, int dir) /* a small green triangle, its tip at (x, y), pointing up (-1) or down (1) */
{
    uint32_t p = node(4);
    if (!p) return;
    mem_w32(&M.cpu, p, (0x20u << 24) | 0x0A8C00u);
    mem_w32(&M.cpu, p + 4, xy(x, y));
    mem_w32(&M.cpu, p + 8, xy(x - 3, y - 3 * dir));
    mem_w32(&M.cpu, p + 12, xy(x + 3, y - 3 * dir));
}
static void list_super_rows(int player) /* in the game's HUD coordinates, as its rows (hud_main: names at 288, 163 + 8 a
                                         * row, counts at 276 and 272 for tens, the box at 273, 160; his labels,
                                         * 32 wide, 3 further left to stay in the box) */
{
    uint32_t rec = VIEW_REC(player), hud = RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player;
    int h = (int16_t)mem_r16(&M.cpu, rec), sup = super_selected(h), chosen, total = list_total(player, &chosen);
    int count = list_count(hud), up = hudstyle_list_scroll(player);
    int mx = (int16_t)mem_r16(&M.cpu, hud + 0x588 + 8), my = (int16_t)mem_r16(&M.cpu, hud + 0x588 + 10);
    hudlay_force(-1);
    hudstyle_raw = 0;
    begin();
    static const int sk[2] = {SUPER_NAPALM, SUPER_CONES};
    for (int i = 0, row = count - up; i < 2; i++) {
        if (super_held(h, sk[i]) <= 0) continue;
        if (row >= 0 && row < count) {
            uint32_t rgb = sk[i] == sup ? 0x0A8C00u : 0; /* (the game's: green chosen, else black) */
            int wh[2], uv[4], y = my + 3 + 8 * row;
            uint32_t tp;
            if (hudstyle_super_pic(sk[i], SUP_LABEL, &tp, uv, wh)) sup_pic(sk[i], SUP_LABEL, mx + 12 + wh[0] / 2, y + wh[1] / 2, wh[0], wh[1], rgb, 0);
            int n = super_held(h, sk[i]);
            n = n > 99 ? 99 : n;
            for (int d = n >= 10 ? 0 : 1; d < 2; d++) { /* the game's digits (the record's font) */
                int dig = d ? n % 10 : n / 10, x = d ? mx + 3 : mx - 1;
                uint32_t g = hud + 0x620 + 8u * (uint32_t)dig;
                int gu = mem_r8(&M.cpu, g), gv = mem_r8(&M.cpu, g + 1), gw = mem_r8(&M.cpu, g + 2), gh = mem_r8(&M.cpu, g + 3);
                mode(0, mem_r16(&M.cpu, g + 4));
                uint32_t p = node(4);
                if (!p) break;
                mem_w32(&M.cpu, p, (0x64u << 24) | rgb);
                mem_w32(&M.cpu, p + 4, xy(x, y - 1));
                mem_w32(&M.cpu, p + 8, (uint32_t)mem_r16(&M.cpu, g + 6) << 16 | (uint32_t)(gv << 8 | gu));
                mem_w32(&M.cpu, p + 12, (uint32_t)gh << 16 | (uint32_t)gw);
            }
        }
        row++;
    }
    mode(0, 0);
    if (up > 0) arrow(mx + 11, my + 1, -1); /* (between the counts and the names) */
    if (total - up > count) arrow(mx + 11, my + 8 * count + 1, 1);
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0); /* (through the layout) */
    (void)chosen;
}
int hudlay_br_block(int p, float b[4], float *scale); /* hud_layout.c */
void hudstyle_super(int player, int vw, int vh)
{
    if (!vp_super_on() || vp_watch_hud(player) || player < 0 || player > 3) return;
    uint32_t rec = VIEW_REC(player), hud = RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player;
    int h = (int16_t)mem_r16(&M.cpu, rec), chosen = super_selected(h);
    if (!super_kinds(h)) return;
    if (super_list(player)) list_super_rows(player);
    hudstyle_raw = 1;
    float wk = hudlay_wk(), b[4], s = 1;
    sq = 1 / wk;
    vw = (int)lrintf(vw * wk);
    int seen = hudlay_br_block(player, b, &s);
    begin();
    mode(0, 0);
    static const int order[SUPER_COUNT] = {SUPER_NAPALM, SUPER_CONES, SUPER_GUNS};
    int num[SUPER_COUNT][3], nn = 0; /* the counts, after the pictures: value, x, y */
    { /* the machine guns' shots, small, over the block in the corner (the napalm and the cones are in the bay, or the
       * TM2 List's rows: list_super_rows) */
        int right = hudstyle() ? box_right[player] : seen ? (int)(b[3] * wk) : vw - 4;
        int top = hudstyle() ? box_top[player] : seen ? (int)b[0] : vh - 66;
        if (hudstyle()) s = vh <= 120 && vw <= (int)(170 * wk) ? 0.6f : 0.9f; /* (a quarter: smaller) */
        int ih = (int)(13 * s), cell = (int)(30 * s), x = right, cy = top - ih / 2 - 3;
        for (int i = SUPER_COUNT - 1; i >= 0; i--) {
            int k = order[i];
            if (super_held(h, k) <= 0 || k == chosen || (k != SUPER_GUNS && (hudstyle() || seen || super_list(player)))) continue;
            x -= cell;
            super_icon(hud, k, x + ih / 2 + 1, cy, ih, 0);
            num[nn][0] = super_held(h, k), num[nn][1] = x + ih + (cell - ih) / 2, num[nn][2] = cy, nn++;
        }
        if (!hudstyle() && chosen >= 0 && seen && !super_list(player)) { /* TM2 Icon: the chosen one where the game has its weapon's icon, under the energy */
            int mid = (int)((b[2] + b[3]) / 2 * wk), y = (int)(b[1] + 16 * s);
            super_icon(hud, chosen, mid + (int)(8 * s), y, (int)(24 * s), 0);
            num[nn][0] = super_held(h, chosen), num[nn][1] = (int)(b[2] * wk + 6 * s), num[nn][2] = y, nn++;
        }
    }
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
    float k = s * 0.8f; /* (number(): its letters' middle is 10 k over the y given plus 5) */
    for (int i = 0; i < nn; i++) number(num[i][0], num[i][1], num[i][2] - 5 + (int)lrintf(10 * k), k);
    hudlay_force(-1);
    sq = 1;
    hudstyle_raw = 0;
}
/* the box the speedometer stands beside (TM:Black: energy and turbo; TM:2012: health and turbo), per player, in the
 * view's own coordinates: its outer left and bottom edges (hud_layout.c puts the speedometer's right and bottom there) */
int hudstyle_box_ok[4], hudstyle_box_left[4], hudstyle_box_bottom[4];
/* TM:2012's energy bar (bottom left), per player, in the same coordinates: the lives go just above it (hud_layout.c) */
int hudstyle_en_ok[4], hudstyle_en_left[4], hudstyle_en_top[4];
void hudstyle_draw(int player, int vw, int vh)
{
    if (vp_watch_hud(player)) return; /* spectating: the box shows their own wreck's */
    if (!hudstyle() || player < 0 || player > 3) return;
    hudstyle_raw = 1;
    float wk = hudlay_wk();
    sq = 1 / wk;
    draw_style(player, (int)lrintf(vw * wk), vh);
    sq = 1;
    hudstyle_raw = 0;
}
/* The weapons bay's entries: a game weapon's slot (0..9), or BAY_SUPER + the napalm or the cones (vplus/super_weapons.c),
 * after the game's, as the weapon switch goes round them; the machine guns' shots stay over the bay (hudstyle_super) */
enum { BAY_SUPER = 100 };
static void bay_icon(uint32_t hud, int e, int cx, int cy, float s, int semi)
{
    if (e < BAY_SUPER) icon(hud, e, cx, cy, s, semi);
    else super_icon(hud, e - BAY_SUPER, cx, cy, (int)(34 * s), semi); /* (his pictures have more room round them than the game's) */
}
static void bay_name(uint32_t hud, int e, int cx, int cy, float s)
{
    int wh[2], uv[4];
    uint32_t tp;
    if (e < BAY_SUPER) weapon_name(hud, e, cx, cy, s);
    else if (hudstyle_super_pic(e - BAY_SUPER, SUP_LABEL, &tp, uv, wh))
        sup_pic(e - BAY_SUPER, SUP_LABEL, cx, cy, (int)(wh[0] * s + 0.5f), (int)(wh[1] * s + 0.5f), 0x30E830u, 0);
}
static int bay_list(uint32_t rec, const int have[10], int n, int at_sel, int seq[12], int *cur) /* how many; *cur the chosen, -1 */
{
    int h = (int16_t)mem_r16(&M.cpu, rec), sup = super_selected(h), sel = (int8_t)mem_r8(&M.cpu, rec + 0x7D5), m = 0;
    *cur = -1;
    for (int i = 0; i < n; i++) {
        if (sup < 0 && have[i] == sel && i == at_sel) *cur = m;
        seq[m++] = have[i];
    }
    static const int sk[2] = {SUPER_NAPALM, SUPER_CONES};
    for (int i = 0; i < 2; i++)
        if (super_held(h, sk[i]) > 0) {
            if (sk[i] == sup) *cur = m;
            seq[m++] = BAY_SUPER + sk[i];
        }
    return m;
}
static int bay_count(uint32_t rec, const int ammo[10], int e)
{
    return e < BAY_SUPER ? ammo[e] : super_held((int16_t)mem_r16(&M.cpu, rec), e - BAY_SUPER);
}
static void draw_cockpit(int player);
static void draw_style(int player, int vw, int vh)
{
    int style = hudstyle();
    if (style == 3) { draw_cockpit(player); return; }
    uint32_t rec = VIEW_REC(player), hud = RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player;
    int hp = (int32_t)mem_r32(&M.cpu, rec + 0x1F0), max_hp = (int16_t)mem_r16(&M.cpu, rec + 0x186);
    int energy = (int16_t)mem_r16(&M.cpu, rec + 0x7F8), turbo = (int16_t)mem_r16(&M.cpu, rec + 0x7FA);
    int sel = (int8_t)mem_r8(&M.cpu, rec + 0x7D5), count = (int16_t)mem_r16(&M.cpu, hud + 0xFC);
    if (count < 1 || count > 10) count = 10;
    int ammo[10];
    for (int i = 0; i < 10; i++) ammo[i] = (int16_t)mem_r16(&M.cpu, rec + 0x7D6 + 2u * (uint32_t)i);
    int hp_pct = max_hp > 0 ? hp * 100 / max_hp : 0;
    if (hp_pct < 0) hp_pct = 0;
    if (hp_pct > 100) hp_pct = 100;
    int en_pct = energy < 0 ? 0 : energy > 1000 ? 100 : energy / 10;
    int tu_pct = turbo < 0 ? 0 : turbo > 1000 ? 100 : turbo / 10;
    float user = (settings_video.hud_size >= 50 && settings_video.hud_size <= 150 ? settings_video.hud_size : 100) / 100.0f;
    float k = vw / 320.0f < vh / 240.0f ? vw / 320.0f : vh / 240.0f;
    /* a quarter (3-4 players): smaller than a half view, not only as tall (the user); vw comes widened in widescreen */
    const float QUARTER = vh <= 120 && vw <= (int)(170 * hudlay_wk()) ? 0.71f : 1.0f;
    float s = user * (k >= 1 ? 1 : powf(k, 0.85f) < 0.4f ? 0.4f : powf(k, 0.85f));
    int small = s < 0.8f, font = small ? 3 : 2, hc[6];
    health_rgb(hp_pct, hc);
    /* the weapons carried, in the game's order (its next weapon: the following slot) */
    /* a remote bomb out: its count blinks, 5 of the HUD's frames each way, as the game's own HUD (hudBlinkWeaponDigits:
     * the car's drop_armed, +0x7CE, and weapon 3) */
    number_dark = mem_r8(&M.cpu, rec + 0x7CE) && sel == 3 && (M.vblanks / 10 & 1);
    int have[10], n = 0, at_sel = 0;
    for (int i = 0; i < count; i++) if (ammo[i] > 0) { if (i == sel) at_sel = n; have[n++] = i; }
    begin();
    mode(0, 0);
    if (style == 1) {
        /* TM:Black: an upright weapons box in the bottom right corner (the chosen weapon big, the one
         * before and after it small and higher up, behind it; its count above, its name under), the
         * health upright to its right, under both a box with energy (blue) and turbo (orange) */
        s = (s < 0.7f ? 0.7f : s) * 0.9f * QUARTER; /* (a small view: room for the count's digits, a fixed size; a quarter smaller) */
        int bw = (int)(46 * s), bh = (int)(64 * s), hw = (int)(9 * s) + 1, gap = (int)(3 * s) + 1, lh = (int)(3 * s) + 1;
        int energy_on = !settings_video.hud_no_energy, turbo_on = !settings_video.hud_no_turbo;
        int lw = bw + gap / 2 + 1 + hw, m = (int)(8 * s), bars = energy_on + turbo_on; /* energy, turbo */
        int x0 = vw - m - lw, y0 = vh - m - (bars ? bars * lh + (bars + 1) * gap + gap : 0) - bh;
        int hx = x0 + bw + gap / 2 + 1, in = (int)(1.5f * s); /* the health: near the bay, its bar inside a border */
        frame(x0, y0, bw, bh, 1);
        frame(hx, y0, hw, bh, 1);
        int hh = (bh - 2 * in) * hp_pct / 100;
        vbar(hx + in, y0 + bh - in - hh, hw - 2 * in, hh, hc);
        int ly = y0 + bh + gap;
        if (bars) frame(x0, ly, lw, bars * lh + (bars + 1) * gap, 1);
        hudstyle_box_ok[player & 3] = 1;
        hudstyle_box_left[player & 3] = x0 - gap; /* (the user's: the speedometer as far from the box as the box is from
                                                   * the weapons and health above it, bottoms level) */
        hudstyle_box_bottom[player & 3] = bars ? ly + bars * lh + (bars + 1) * gap : y0 + bh;
        box_top[player & 3] = y0, box_right[player & 3] = x0 + lw;
        if (energy_on) bar(x0 + gap, ly + gap, (lw - 2 * gap) * en_pct / 100, lh, 20, 60, 160, 60, 140, 255); /* energy: blue */
        if (turbo_on) bar(x0 + gap, ly + gap + energy_on * (gap + lh), (lw - 2 * gap) * tu_pct / 100, lh, 160, 60, 0, 255, 150, 20); /* turbo: orange */
        int seq[12], cur, sm = bay_list(rec, have, n, at_sel, seq, &cur);
        if (cur >= 0) {
            int e = seq[cur], prev = sm > 1 ? seq[(cur - 1 + sm) % sm] : -1, next = sm > 2 ? seq[(cur + 1) % sm] : -1;
            int cy = y0 + bh / 2 + (int)(5 * s), ty = y0 + (int)(13 * s);
            /* left to right as the TM2 list top to bottom: the one before on the left, the next on the right */
            if (prev >= 0) bay_icon(hud, prev, x0 + (int)(10 * s), ty, s * 0.42f, 1);
            if (next >= 0) bay_icon(hud, next, x0 + bw - (int)(10 * s), ty, s * 0.42f, 1);
            bay_icon(hud, e, x0 + bw / 2, cy, s * 1.1f, 0); /* as big as the box allows */
            bay_name(hud, e, x0 + bw / 2, y0 + bh - (int)(6 * s), s * (small ? 0.8f : 1.0f));
            guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
            /* between the small ones, clear of the top; with the bay's size. number() scales the count about its middle,
             * 5 pixels under the y it is given, so the middle is put where the bay's proportions have it (20.5 of its 64:
             * as one player's at s 0.9). With y0 + 15 s the middle was 5 pixels lower at every size: a quarter's count
             * sat on the weapon (the user's 2026-11-15 4-player take) */
            number(bay_count(rec, ammo, e), x0 + bw / 2, y0 + (int)lrintf(20.5f * s) - 5, s);
            return;
        }
    } else {
        /* TM:2012: energy (blue) bottom left, under the lives; health and a thinner turbo bar (orange), as
         * long, bottom right; the weapons along the bottom middle, see-through, as a revolver: the chosen
         * one in the middle, the next ones to its right and the last ones to its left, round */
        s *= QUARTER;
        int bw = (int)(70 * s), bh = (int)(6 * s) + 1, th = (int)(3 * s) + 1, m = (int)(8 * s);
        hudstyle_en_ok[player & 3] = !settings_video.hud_no_energy;
        hudstyle_en_left[player & 3] = m;
        hudstyle_en_top[player & 3] = vh - m - bh;
        if (!settings_video.hud_no_energy) {
            frame(m, vh - m - bh, bw, bh, 1);
            bar(m, vh - m - bh, bw * en_pct / 100, bh, 20, 60, 160, 60, 140, 255);
        }
        int turbo_bar = !settings_video.hud_no_turbo;
        int rx = vw - m - bw, ry = vh - m - bh - (turbo_bar ? th + 2 : 0);
        hudstyle_box_ok[player & 3] = 1;
        hudstyle_box_left[player & 3] = rx - (int)(5 * s) - 2; /* (the speedometer a little apart from the bars) */
        hudstyle_box_bottom[player & 3] = ry + bh + (turbo_bar ? 2 + th : 0) + 1;
        box_top[player & 3] = ry, box_right[player & 3] = rx + bw;
        frame(rx, ry, bw, bh, 1);
        bar(rx, ry, bw * hp_pct / 100, bh, hc[0], hc[1], hc[2], hc[3], hc[4], hc[5]); /* (emptying right to left) */
        if (turbo_bar) {
            frame(rx, ry + bh + 2, bw, th, 1);
            bar(rx, ry + bh + 2, bw * tu_pct / 100, th, 160, 60, 0, 255, 150, 20);
        }
        int seq[12], cur, sn = bay_list(rec, have, n, at_sel, seq, &cur);
        if (cur < 0 && sn) cur = 0; /* (as before: nothing chosen with ammo, the first one carried) */
        if (sn) {
            /* in line with the bars: the chosen weapon's bottom on their bottom edge, its count on its
             * bottom right corner */
            float is = (s < 0.85f ? 0.85f : s) * QUARTER; /* the icons: never smaller than the count beside them */
            int step = (int)(26 * is), cx = vw / 2, cy = vh - m - (int)(9 * is), most = small ? 1 : 3;
            for (int d = -(sn - 1) / 2; d <= sn / 2; d++) { /* round: each weapon once; the next ones on the right (the TM2 list's order) */
                if (d == 0 || d < -most || d > most) continue;
                bay_icon(hud, seq[((cur + d) % sn + sn) % sn], cx + d * step, cy, is * 0.55f, 1);
            }
            bay_icon(hud, seq[cur], cx, cy, is * 0.75f, 1);
            guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
            int ny = vh - m + 5 < vh - 2 ? vh - m + 5 : vh - 2;
            number(bay_count(rec, ammo, seq[cur]), cx + (int)(12 * is), ny, is); /* on the corner, partly below it */
            return;
        }
    }
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
}

/* The Cockpit HUD's panel (a cockpit's dashboard screen; a box in the other cameras): the style's weapons, with the
 * health (its green, yellow, red), energy (blue) and turbo (orange) bars and the lives, as the settings have them. Laid
 * out for 104 x 46, wider or narrower with the screen, everything's size by the smaller of the two.
 * - TM2 Icon: the weapon, its count and name; TM2 List: the weapon and the ones before and after it, by name
 * - TM:Black: as TM2 Icon, with the weapons before and after it, small (the user's 2026-12-20); TM:2012: the row of weapons over the bars */
static void track(int x, int y, int w, int h) { rect(x - 1, y - 1, w + 2, h + 2, 30, 34, 30, 0); rect(x, y, w, h, 0, 0, 0, 0); }
static int test_list(void) /* tests: TM2PC_TEST_HUD_LIST=1 */
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_TEST_HUD_LIST") != NULL;
    return on;
}
void hudstyle_cockpit_box(void) /* (hud_layout.c, before the HUD: the panel's box, the lives come over it) */
{
    const float *q = hudlay_cockpit_panel();
    if (hudlay_cockpit() < 2) return;
    hudstyle_raw = 1;
    sq = 1 / hudlay_wk();
    begin();
    mode(0, 0);
    frame((int)q[0] - 3, (int)q[1] - 2, (int)q[2] + 6, (int)q[3] + 4, 1);
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
    sq = 1;
    hudstyle_raw = 0;
}
/* the Cockpit HUD's speed in split screen (the game has none there), then the steering wheel, hands and arms again where the
 * speed is, over it (TM1's way, the user's 2026-12-20). Cut into small pieces: only those at the speed are drawn, so the
 * motorcycle's arms stay behind the panel */
static void speed_and_hands(int player)
{
    enum { NX = 16, NY = 8 };
    if (settings_video.hud_no_speed) return;
    if (hudlay_split()) {
        uint32_t rec = RB_hudPlayerRecords + 1900u * (uint32_t)(player & 3);
        int v = (int)guest_call(GA(0x8011CD08u), (uint32_t)player, 0, 0, 0); /* carGetDisplaySpeed */
        guest_call(GA(0x80141938u), NUM_OT, 2, 0, 0); /* ClearOTagR */
        hudstyle_raw = 0;
        hudlay_force(-1);
        guest_call7(GA(0x800FB768u), (uint32_t)(v < 0 ? -v : v), 216, 223, rec + 0x670, rec + 0x5D0, rec + 0x6AC, NUM_OT);
        guest_call(GA(0x80141A30u), NUM_OT + 4, 0, 0, 0); /* DrawOTag */
        hudstyle_raw = 1;
        hudlay_force(G_C);
    }
    float wx[4], wy[4];
    int uv[4], tp = hudlay_cockpit() < 3 ? cockpit_wheel(player, wx, wy, uv) : 0;
    if (!tp || mem_r32(&M.cpu, GA(0x80180A60u))) return; /* (not over the game's screen flash) */
    const float *r = hudlay_cockpit_speed();
    begin();
    for (int j = 0; j < NY; j++)
        for (int i = 0; i < NX; i++) {
            float x[4], y[4], x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
            int u[4], v[4];
            for (int c = 0; c < 4; c++) {
                int ci = i + (c & 1), cj = j + (c >> 1);
                u[c] = uv[0] + (uv[2] - uv[0]) * ci / NX, v[c] = uv[1] + (uv[3] - uv[1]) * cj / NY;
                float fu = (float)(u[c] - uv[0]) / (float)(uv[2] - uv[0]), fv = (float)(v[c] - uv[1]) / (float)(uv[3] - uv[1]);
                x[c] = wx[0] + (wx[1] - wx[0]) * fu + (wx[2] - wx[0]) * fv;
                y[c] = wy[0] + (wy[1] - wy[0]) * fu + (wy[2] - wy[0]) * fv;
                if (x[c] < x0) x0 = x[c];
                if (x[c] > x1) x1 = x[c];
                if (y[c] < y0) y0 = y[c];
                if (y[c] > y1) y1 = y[c];
            }
            if (x1 < r[0] || x0 > r[0] + r[2] || y1 < r[1] || y0 > r[1] + r[3]) continue;
            uint32_t p = node(9);
            if (!p) break;
            mem_w32(&M.cpu, p, (0x2Cu << 24) | 0x808080u);
            for (uint32_t c = 0; c < 4; c++) {
                int ix = (int)lrintf(x[c]), iy = (int)lrintf(y[c]);
                uint32_t word = ((uint32_t)(uint16_t)iy << 16) | (uint16_t)ix, ea = p + 4 + 8 * c;
                mem_w32(&M.cpu, ea, word);
                gte_precise_put(ea, word, x[c], y[c], 1);
                mem_w32(&M.cpu, ea + 4, (c == 1 ? (uint32_t)tp << 16 : 0) | ((uint32_t)v[c] << 8) | (uint32_t)u[c]);
            }
        }
    if (prev_node) guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
}
static void draw_cockpit(int player)
{
    const float *q = hudlay_cockpit_panel();
    int style = style_chosen(), list = !style && (settings_video.hud_full_weapons || (test_list()));
    uint32_t rec = VIEW_REC(player), hud = RB_hudPlayerRecords + HUD_RECORD * (uint32_t)player;
    int hp = (int32_t)mem_r32(&M.cpu, rec + 0x1F0), max_hp = (int16_t)mem_r16(&M.cpu, rec + 0x186);
    int energy = (int16_t)mem_r16(&M.cpu, rec + 0x7F8), turbo = (int16_t)mem_r16(&M.cpu, rec + 0x7FA);
    int sel = (int8_t)mem_r8(&M.cpu, rec + 0x7D5), count = (int16_t)mem_r16(&M.cpu, hud + 0xFC);
    if (count < 1 || count > 10) count = 10;
    int have[10], ammo[10], n = 0, at_sel = 0, hc[6];
    for (int i = 0; i < count; i++) {
        ammo[i] = (int16_t)mem_r16(&M.cpu, rec + 0x7D6 + 2u * (uint32_t)i);
        if (ammo[i] > 0) { if (i == sel) at_sel = n; have[n++] = i; }
    }
    int pct[3] = {max_hp > 0 ? hp * 100 / max_hp : 0, energy / 10, turbo / 10}, on[3] = {1, !settings_video.hud_no_energy, !settings_video.hud_no_turbo};
    for (int i = 0; i < 3; i++) pct[i] = pct[i] < 0 ? 0 : pct[i] > 100 ? 100 : pct[i];
    health_rgb(pct[0], hc);
    number_dark = mem_r8(&M.cpu, rec + 0x7CE) && sel == 3 && (M.vblanks / 10 & 1); /* (a remote bomb out: as the styles') */
    float kx = q[2] / 104, ky = q[3] / 46, u = kx < ky ? kx : ky;
#define PX(a) ((int)lrintf(q[0] + (a) * kx))
#define PY(a) ((int)lrintf(q[1] + (a) * ky))
#define PW(a) ((int)lrintf((a) * kx))
#define PH(a) ((int)lrintf((a) * ky) > 0 ? (int)lrintf((a) * ky) : 1)
    speed_and_hands(player);
    begin();
    mode(0, 0);
    int has = n && sel >= 0 && sel < 10 && ammo[sel] > 0, prev = n > 1 ? have[(at_sel + n - 1) % n] : -1, next = n > 2 ? have[(at_sel + 1) % n] : -1;
    const float mid = hudlay_cockpit() == 1 ? 78 : 77; /* (the middle of the weapons' half) */
    int bx = 2, bw = 45, top = 18; /* the bars on the left (their left, width and first one's top), the weapons on the right
                                    * (the user's 2026-12-20) */
    hudlay_lives_at[player & 3][0] = lrintf(PX(2) * sq) / sq, hudlay_lives_at[player & 3][1] = q[1] + 7 * ky, hudlay_lives_at[player & 3][2] = 0.86f * u;
    struct { int v, x, y; float k; } num[3];
    int nn = 0;
    if (style == 2) {
        bx = -1;
        hudlay_lives_at[player & 3][0] = lrintf(PX(2) * sq) / sq, hudlay_lives_at[player & 3][1] = q[1] + 30 * ky, hudlay_lives_at[player & 3][2] = 0.8f * u;
        if (on[1]) { track(PX(2), PY(38), PW(46), PH(5)); bar(PX(2), PY(38), PW(46) * pct[1] / 100, PH(5), 20, 60, 160, 60, 140, 255); }
        track(PX(55), PY(30), PW(47), PH(6));
        bar(PX(55), PY(30), PW(47) * pct[0] / 100, PH(6), hc[0], hc[1], hc[2], hc[3], hc[4], hc[5]);
        if (on[2]) { track(PX(55), PY(40), PW(47), PH(3)); bar(PX(55), PY(40), PW(47) * pct[2] / 100, PH(3), 160, 60, 0, 255, 150, 20); }
        for (int d = -(n - 1) / 2; has && d <= n / 2; d++)
            if (d && d >= -2 && d <= 2) icon(hud, have[((at_sel + d) % n + n) % n], PX(50 + d * 23), PY(12), u * 0.5f, 1);
        if (has) icon(hud, sel, PX(50), PY(12), u * 0.75f, 0), num[0].v = ammo[sel], num[0].x = PX(50) + (int)(14 * u), num[0].y = PY(20), num[0].k = u * 0.75f, nn = 1;
    } else if (style == 1) {
        if (has) {
            if (prev >= 0) icon(hud, prev, PX(59), PY(9), u * 0.42f, 1);
            if (next >= 0) icon(hud, next, PX(95), PY(9), u * 0.42f, 1);
            icon(hud, sel, PX(mid), PY(26), u * 0.8f, 0);
            weapon_name(hud, sel, PX(mid), PY(42), u * 0.85f);
            num[0].v = ammo[sel], num[0].x = PX(mid), num[0].y = PY(7), num[0].k = u * 0.85f, nn = 1;
        }
    } else if (list) {
        const int slot[3] = {prev, has ? sel : -1, next};
        for (int i = 0; i < 3; i++) {
            if (slot[i] < 0) continue;
            int y = PY(8 + 15 * i), l, r;
            sprite_ink(hud, 0x100, slot[i], &l, &r);
            float k = u * 0.9f;
            if (i == 1) rect(PX(51), y - (int)(6 * u), PW(53), (int)(12 * u), 20, 70, 20, 0);
            if ((r - l) * k > 36 * kx) k = 36 * kx / (r - l);
            sprite(hud, 0x100, slot[i], PX(53) - (int)(l * k + 0.5f), y, k, 0, i == 1 ? 0x30E830u : 0x188018u, 1);
            num[nn].v = ammo[slot[i]], num[nn].x = PX(98), num[nn].y = y, num[nn++].k = u * (i == 1 ? 0.85f : 0.7f);
        }
    } else if (has) {
        int l, r; /* (the weapon and its name in the middle of their half, the count by the picture's top right corner) */
        sprite_ink(hud, 0x240, sel, &l, &r);
        icon(hud, sel, PX(mid), PY(18), u, 0);
        weapon_name(hud, sel, PX(mid), PY(41), u * 0.95f);
        num[0].v = ammo[sel], num[0].x = PX(mid) + (int)((fmaxf((r - l) / 2.0f + 3, 15) + (ammo[sel] > 9 ? 3 : 0)) * u), num[0].y = PY(9), num[0].k = u, nn = 1;
        if (num[0].x > PX(98)) num[0].x = PX(98);
    }
    if (bx >= 0)
        for (int i = 0, y = top; i < 3; i++) {
            static const int rgb[3][6] = {{0}, {20, 60, 160, 60, 140, 255}, {160, 60, 0, 255, 150, 20}};
            const int *c = i ? rgb[i] : hc, h = i ? 5 : 7;
            if (!on[i]) continue;
            track(PX(bx), PY(y), PW(bw), PH(h));
            bar(PX(bx), PY(y), PW(bw) * pct[i] / 100, PH(h), c[0], c[1], c[2], c[3], c[4], c[5]);
            y += h + 4;
        }
    guest_call(GA(0x80141A30u), PRIMS, 0, 0, 0);
    for (int i = 0; i < nn; i++) number(num[i].v, num[i].x, num[i].y + 1, num[i].k);
#undef PX
#undef PY
#undef PW
#undef PH
}

/* ---- The marks over the view (vplus/world_marks.c): King of the Hill's hill, the cars' markers, the lock-on ----
 * Drawn after the HUD in the view's own coordinates, from the world's places through the view's camera; every
 * corner at its exact place (gte_precise_put: no whole-pixel steps as the camera moves). Sizes follow the
 * distance (as the car looks), within limits, and the view's size; widescreen: widths squeezed as the HUD's.
 * - The hill (King of the Hill): a wireframe box over its circle, white while free, the holder's color (its team's,
 *   else its car's radar color); white again while contested.
 * - Enemy markers (Customize HUD): over each other car a small triangle pointing down, in its radar color (its
 *   team's in a team game), red while your missiles are locked on it; over it a thin health bar (green, yellow,
 *   red, as the HUD's) and its name: players only (their profile names) or every car (computer cars by car).
 * - Lock-on reticle (Customize HUD): TM2012's, four red arcs round the car your missiles would home on. */
#include "world_marks.h"
#define WM_OT 0x80CA0010u      /* (world_marks.c's RAM: an order table of 2, */
#define WM_SPRITES 0x80CA0020u /*  the font's draw mode and 20 bytes a letter, */
#define WM_TEXT 0x80CA0220u    /*  a name, */
#define WM_PRIMS 0x80CA0400u   /*  the marks' primitives, 32 KB) */
#define WM_PRIMS_END 0x80CA8400u
void gte_precise_put(uint32_t ea, uint32_t word, float x, float y, float w); /* runtime/gte.c */
static uint32_t wm_word(float x, float y)
{
    int ix = (int)lrintf(x), iy = (int)lrintf(y);
    ix = ix < -1000 ? -1000 : ix > 1000 ? 1000 : ix;
    iy = iy < -1000 ? -1000 : iy > 1000 ? 1000 : iy;
    return ((uint32_t)(uint16_t)iy << 16) | (uint16_t)ix;
}
static float wm_w[2] = {1, 1}; /* the depths of a line's two ends (the hill's box, in the world); 1: the HUD's marks */
static void wm_vertex(uint32_t at_word, float x, float y, float w)
{
    uint32_t word = wm_word(x, y);
    mem_w32(&M.cpu, at_word, word);
    gte_precise_put(at_word, word, x, y, w);
}
static uint32_t wm_rgb(const int c[3]) { return ((uint32_t)c[2] << 16) | ((uint32_t)c[1] << 8) | (uint32_t)c[0]; }
static int wm_far(float x, float y) { return x < -900 || x > 900 || y < -900 || y > 900; }
/* In a view's world (the hill's box): the quads go into its frame's order table at wm_otz, from its packets */
static uint32_t wm_rec; /* the frame record (order table +0, packets +8, their end +0xC), 0: our own list */
static int wm_otz;
static uint32_t wm_world_node(void)
{
    uint32_t cur = mem_r32(&M.cpu, wm_rec + 8), end = mem_r32(&M.cpu, wm_rec + 0xC);
    if (cur + 24 > end) return 0;
    mem_w32(&M.cpu, wm_rec + 8, cur + 24);
    uint32_t slot = mem_r32(&M.cpu, wm_rec) + 4u * (uint32_t)wm_otz, link = mem_r32(&M.cpu, slot);
    mem_w32(&M.cpu, cur, (5u << 24) | (link & 0xFFFFFF)); /* addPrim */
    mem_w32(&M.cpu, slot, (link & 0xFF000000u) | (cur & 0xFFFFFF));
    return cur + 4;
}
static void wm_quad(const float x[4], const float y[4], const int c[3], int semi) /* corners in Z order */
{
    for (int i = 0; i < 4; i++) if (wm_far(x[i], y[i])) return;
    uint32_t p = wm_rec ? wm_world_node() : node(5);
    if (!p) return;
    mem_w32(&M.cpu, p, ((0x28u | (semi ? 2u : 0)) << 24) | wm_rgb(c));
    for (int i = 0; i < 4; i++) wm_vertex(p + 4 + 4u * (uint32_t)i, x[i], y[i], wm_w[i & 1]); /* (a line's: 0, 2 its start) */
}
static void wm_tri(float x0, float y0, float x1, float y1, float x2, float y2, const int c[3])
{
    if (wm_far(x0, y0) || wm_far(x1, y1) || wm_far(x2, y2)) return;
    uint32_t p = node(4);
    if (!p) return;
    mem_w32(&M.cpu, p, (0x20u << 24) | wm_rgb(c));
    wm_vertex(p + 4, x0, y0, 1);
    wm_vertex(p + 8, x1, y1, 1);
    wm_vertex(p + 12, x2, y2, 1);
}
static void wm_line(float x0, float y0, float x1, float y1, float t, const int c[3]) /* t: half its thickness */
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    float nx = -dy / len * t * sq, ny = dx / len * t;
    const float x[4] = {x0 + nx, x1 + nx, x0 - nx, x1 - nx}, y[4] = {y0 + ny, y1 + ny, y0 - ny, y1 - ny};
    wm_quad(x, y, c, 0);
}
static void wm_rect(float x, float y, float w, float h, const int c[3], int semi)
{
    const float qx[4] = {x, x + w, x, x + w}, qy[4] = {y, y, y + h, y + h};
    wm_quad(qx, qy, c, semi);
}
/* a name centred on x, its bottom at y: the game's font 2 in the color given, scaled by k (through the layout: the
 * view's places, as the counts) */
static void wm_name(const char *text, float x, float y, float k, const int c[3])
{
    const int font = 2;
    int len = 0;
    for (; text[len] && len < 23; len++) mem_w8(&M.cpu, WM_TEXT + (uint32_t)len, (uint8_t)text[len]);
    mem_w8(&M.cpu, WM_TEXT + (uint32_t)len, 0);
    uint32_t font_was = vp_font_color_get(font);
    guest_call(GA(0x80114284u), (uint32_t)font, (uint32_t)c[0] / 2, (uint32_t)c[1] / 2, (uint32_t)c[2] / 2); /* fontSetColor (128: the font's own) */
    int w = (int)guest_call(GA(0x8011355Cu), (uint32_t)font, WM_TEXT, 0, 0);
    for (uint32_t o = 0; o < 12; o += 4) mem_w32(&M.cpu, WM_SPRITES + o, mem_r32(&M.cpu, GA(0x80181E28u) + o));
    int vx = (int)lrintf(x / sq), vy = (int)lrintf(y); /* (the layout's view places: unsqueezed) */
    hudlay_force(G_VIEW);
    hudstyle_raw = 0;
    hudlay_prescale(vx, vy, k);
    guest_call(GA(0x80141938u), WM_OT, 2, 0, 0);
    guest_call7(GA(0x801139D8u), (uint32_t)font, (uint32_t)(vx - w / 2), (uint32_t)(vy - 9), WM_SPRITES, WM_SPRITES + 12, WM_TEXT, WM_OT);
    guest_call(GA(0x80141A30u), WM_OT + 4, 0, 0, 0);
    hudlay_prescale(0, 0, 1);
    hudstyle_raw = 1;
    vp_font_color_put(font, font_was); /* (the color it had: vp_font_color_get) */
}

static void wm_begin(void) { at = WM_PRIMS; at_end = WM_PRIMS_END; prev_node = 0; }
static void wm_flush(void)
{
    if (at != WM_PRIMS) guest_call(GA(0x80141A30u), WM_PRIMS, 0, 0, 0);
    wm_begin();
    mode(0, 0);
}

/* the hill: a box over its circle (as wide), 600 units high, each edge in pieces (a piece behind the eye left out).
 * In the view's world: each piece sorted at its depth among the arena and the cars (the emitter's order-table
 * index: depth >> 3, compressed past 1024 with the far draw distance, as portFarDistanceFxOtz), so whatever is
 * nearer (a car, a wall) is drawn over it, and the HUD after it. */
static int wm_otz_of(double depth)
{
    static uint32_t far_word = 1;
    if (far_word == 1) far_word = port_sym("portFarDistance");
    int z = (int)(depth / 8);
    if (far_word && mem_r32(&M.cpu, far_word) && z >= 1024)
        z = z < 4096 ? ((z - 1024) >> 2) + 1024 : z < 16384 ? ((z - 4096) >> 3) + 1792 : ((z - 16384) >> 5) + 3328;
    return z < 1 ? 1 : z > 4094 ? 4094 : z;
}
static void wm_hill_one(const WmView *v, float k, int which);
static void wm_hill(const WmView *v, float k) /* every hill */
{
    for (int i = 0; i < 3; i++) wm_hill_one(v, k, i);
}
static void wm_hill_one(const WmView *v, float k, int which)
{
    double hx, hy, hz, half;
    uint8_t rgb[3];
    if (!vp_hill_mark(which, &hx, &hy, &hz, &half, rgb)) return;
    const int c[3] = {rgb[0], rgb[1], rgb[2]};
    const double H = vp_hill_height(which);
    double cx[8], cy[8], cz[8];
    for (int i = 0; i < 8; i++) {
        cx[i] = hx + ((i & 1) ? half : -half);
        cy[i] = hy + ((i & 2) ? half : -half);
        cz[i] = hz + WM_UP * ((i & 4) ? H : 2); /* (the bottom on the ground: 12 up looked floating, the user's 2026-12-20) */
    }
    static const int edge[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    float t = 0.7f * k;
    if (t < 0.5f) t = 0.5f;
    for (int e = 0; e < 12; e++) {
        const int a = edge[e][0], b = edge[e][1], pieces = 12;
        double px = 0, py = 0, pd = 0, d;
        int prev = 0;
        for (int s = 0; s <= pieces; s++) {
            double f = (double)s / pieces, sx = 0, sy = 0;
            int in = wm_project(v, cx[a] + (cx[b] - cx[a]) * f, cy[a] + (cy[b] - cy[a]) * f, cz[a] + (cz[b] - cz[a]) * f, &sx, &sy, &d);
            int z = wm_otz_of((pd + d) / 2); /* (a little nearer, more far away: over the ground's big polygons, sorted at their
                                                * middles; up close as it is, under the cars on it) */
            wm_otz = z - (a < 4 && b < 4 ? z / 6 : z / 16);
            if (in && prev) { /* the edge, then a dark rim under it (an order table slot draws its newest first): seen
                               * on snow and sand alike. With the depth buffer at its own depth (it was given the eye's:
                               * drawn over a car in front of it, the user's Axel 2026-10-29) */
                const int rim[3] = {20, 20, 20};
                wm_w[0] = (float)(pd > 1 ? pd : 1), wm_w[1] = (float)(d > 1 ? d : 1);
                wm_line((float)px, (float)py, (float)sx, (float)sy, t, c);
                /* the rim a little behind its edge: at the same depth the depth test let it win every other piece, the
                 * edges dashed black and changing as the eye moved (the user's New York hill, 2026-11-17) */
                wm_w[0] *= 1.004f, wm_w[1] *= 1.004f;
                wm_line((float)px, (float)py, (float)sx, (float)sy, t + 0.6f, rim);
                wm_w[0] = wm_w[1] = 1;
            }
            prev = in, px = sx, py = sy, pd = d;
        }
    }
}

/* The Versus Tournament's podium (vplus/podium.c): three solid blocks in the world, 1st in the middle and highest,
 * 2nd on its left, 3rd on its right as seen from the front, each with its number on the front face. Each face cut in
 * pieces, each piece sorted at its depth in the view's order table and drawn with its corners' depths (the depth
 * buffer: a car in front of a block covers it, a block in front of a car covers it). Faces turned away are left out. */
static void wm_world_quad(const WmView *v, const double P[4][3], const int c[3], double bias)
{
    float x[4], y[4], w[4];
    double dsum = 0;
    for (int i = 0; i < 4; i++) {
        double sx, sy, d;
        if (!wm_project(v, P[i][0], P[i][1], P[i][2], &sx, &sy, &d)) return;
        x[i] = (float)sx, y[i] = (float)sy, w[i] = (float)d, dsum += d;
        if (wm_far(x[i], y[i])) return;
    }
    int z = wm_otz_of(dsum / 4 - bias);
    wm_otz = z;
    uint32_t q = wm_world_node();
    if (!q) return;
    mem_w32(&M.cpu, q, (0x28u << 24) | wm_rgb(c));
    for (int i = 0; i < 4; i++) wm_vertex(q + 4 + 4u * (uint32_t)i, x[i], y[i], w[i]);
}
/* a face: corners a (origin), along u (n pieces) and along t (m pieces); P = a + u * i / n + t * j / m */
static void wm_world_face(const WmView *v, const double a[3], const double u[3], const double t[3], int n, int m, const int c[3], double bias)
{
    for (int i = 0; i < n; i++)
        for (int j = 0; j < m; j++) {
            double P[4][3];
            for (int k = 0; k < 4; k++) {
                double fi = (double)(i + (k & 1)) / n, fj = (double)(j + (k >> 1)) / m;
                for (int e = 0; e < 3; e++) P[k][e] = a[e] + u[e] * fi + t[e] * fj;
            }
            wm_world_quad(v, P, c, bias);
        }
}
static int podium_facing(const WmView *v, const double ctr[3], const double nrm[3]) /* the face's front toward the eye */
{
    double d = 0;
    for (int e = 0; e < 3; e++) d += nrm[e] * (-v->eye[e] - ctr[e]);
    return d > 0;
}
/* The numbers' shapes: from one of the game's fonts (ui/gamefont.c: the in-battle fonts, their own pixels) or the
 * menus' font (ui/text.c), drawn once into a picture and read back as cells (lit: the letter itself, not its outline
 * or shadow). podium_font: 0-6 a game font, 7 the menus' font, -1 the built-in 5x7 blocks. */
#include "ui/gamefont.h"
#include "podium.h"
enum { PG_MAX = 40 };
static struct { int w, h; unsigned char on[PG_MAX][PG_MAX]; } pg[3];
static int pg_font = -2;
static int podium_font(void)
{
    static int f = -3;
    if (f == -3) f = getenv("TM2PC_TEST_PODIUM_FONT") ? atoi(getenv("TM2PC_TEST_PODIUM_FONT")) : 7; /* (the menus' font, as the standings' 1ST, 2ND: the user's 2026-11-07) */
    return f;
}
static int pg_build(int font)
{
    Image im = {0, 0, NULL};
    if (font < 0 || font > 7 || !image_resize(&im, 160, 160)) return 0;
    static const uint8_t white[3] = {255, 255, 255};
    int ok = 1;
    for (int d = 0; d < 3 && ok; d++) {
        memset(im.px, 0, (size_t)im.w * im.h * 3);
        char str[2] = {(char)('1' + d), 0};
        int down = 1; /* (the menus' font: drawn large, read at half) */
        if (font < 7) {
            if (!gfont_ready(font)) { ok = 0; break; }
            gfont_draw(&im, font, str, 8, 120, 2, white);
            down = 2; /* (drawn at 2x: read back at the font's own pixels) */
        } else {
            if (!text_ready()) { ok = 0; break; }
            const TextColor wc = {{255, 255, 255}, {255, 255, 255}};
            text_set_style(0.02f, 1.12f, 0.045f); /* (the standings' lettering) */
            text_draw(&im, str, 8, 8, 64, wc);
            text_set_style(0, 1, 0);
            down = 2;
        }
        int x0 = im.w, y0 = im.h, x1 = -1, y1 = -1;
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                const uint8_t *q = im.px + ((size_t)y * im.w + x) * 3;
                if (q[0] + q[1] + q[2] > 3 * 150) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
            }
        if (x1 < 0) { ok = 0; break; }
        int w = (x1 - x0) / down + 1, h = (y1 - y0) / down + 1;
        if (w > PG_MAX) w = PG_MAX;
        if (h > PG_MAX) h = PG_MAX;
        pg[d].w = w, pg[d].h = h;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int lit = 0, n = 0;
                for (int dy = 0; dy < down; dy++)
                    for (int dx = 0; dx < down; dx++) {
                        int sx = x0 + x * down + dx, sy = y0 + y * down + dy;
                        if (sx > x1 || sy > y1) continue;
                        const uint8_t *q = im.px + ((size_t)sy * im.w + sx) * 3;
                        lit += q[0] + q[1] + q[2] > 3 * 150, n++;
                    }
                pg[d].on[y][x] = n && lit * 2 >= n;
            }
    }
    image_free(&im);
    return ok;
}
void hudstyle_podium(const WmView *v)
{
    int podium_spot(double *x, double *y, double *z, double *yaw); /* vplus/podium.c */
    double px, py, pz, yaw;
    if (!podium_spot(&px, &py, &pz, &yaw)) return;
    double fw, ff, fb;
    if (podium_lineup_on() && podium_lineup_floor(&fw, &ff, &fb)) { /* tools: the line-up's own roof (a spot without one
                                                                    * drawn): the roof's color, each tile a shade apart */
        double n[3] = {sin(yaw), cos(yaw), 0}, r[3] = {-cos(yaw), sin(yaw), 0};
        enum { TX = 96, TY = 40 };
        double tw = 2 * fw / TX, td = (ff + fb) / TY;
        for (int i = 0; i < TX; i++)
            for (int j = 0; j < TY; j++) {
                unsigned h = (unsigned)(i * 73856093u ^ j * 19349663u);
                h = (h ^ (h >> 13)) * 2654435761u;
                int d = (int)(h >> 30) - 1; /* (-1..2) */
                const int c[3] = {34 + d, 33 + d, 36 + d};
                double a[3], u[3], t[3];
                for (int e = 0; e < 3; e++) {
                    a[e] = (e == 0 ? px : e == 1 ? py : pz) - r[e] * fw + r[e] * tw * i - n[e] * fb + n[e] * td * j;
                    u[e] = r[e] * tw, t[e] = n[e] * td;
                }
                wm_world_face(v, a, u, t, 1, 1, c, 0);
            }
    }
    if (podium_lineup_on()) return; /* (tools: the line-up stands on the roof, no blocks) */
    const double W = podium_block_w(), D = podium_block_d(); /* (grown for a big car: vplus/podium.c) */
    const double H[3] = {podium_block_h(0), podium_block_h(1), podium_block_h(2)}; /* 1st, 2nd, 3rd */
    static const double off[3] = {0, -1, 1};          /* along the right (as seen from the front): 2nd left, 3rd right */
    double n[3] = {sin(yaw), cos(yaw), 0}, r[3] = {-cos(yaw), sin(yaw), 0}, up[3] = {0, 0, 1};
    /* light gray, a little under white (the user's: at night the white blocks glared), shaded by face */
    static const int face_rgb[5][3] = {{192, 192, 196}, {168, 168, 174}, {144, 144, 152}, {144, 144, 152}, {124, 124, 132}}; /* top, front, sides, back */
    static const int red[3] = {184, 26, 30};
    static int dumped;
    if (getenv("TM2PC_TEST_PODIUM_FONTS") && !dumped) { /* tests: every font's numbers in the log */
        dumped = 1;
        for (int f = 0; f <= 7; f++) {
            if (!pg_build(f)) { fprintf(stderr, "podium font %d: none\n", f); continue; }
            for (int d = 0; d < 3; d++) {
                fprintf(stderr, "podium font %d digit %d: %dx%d\n", f, d + 1, pg[d].w, pg[d].h);
                for (int y = 0; y < pg[d].h; y++) {
                    char line[PG_MAX + 1];
                    for (int x = 0; x < pg[d].w; x++) line[x] = pg[d].on[y][x] ? '#' : '.';
                    line[pg[d].w] = 0;
                    fprintf(stderr, "  %s\n", line);
                }
            }
        }
        pg_font = -2;
    }
    if (pg_font != podium_font()) pg_font = pg_build(podium_font()) ? podium_font() : -1;
    static const char *const digit[3][7] = {
        {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."},
        {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"},
        {"####.", "....#", "....#", ".###.", "....#", "....#", "####."},
    };
    for (int b = 0; b < 3; b++) {
        double base[3] = {px + r[0] * W * off[b], py + r[1] * W * off[b], pz}, h = H[b];
        /* corners: the front's bottom left (as seen from the front: -r is the viewer's left... the right vector r) */
        double fl[3], u[3], t[3], c[3], nn[3];
        for (int e = 0; e < 3; e++) fl[e] = base[e] + n[e] * D / 2 - r[e] * W / 2; /* front, left, bottom */
        /* front: along r, up */
        for (int e = 0; e < 3; e++) u[e] = r[e] * W, t[e] = up[e] * h, c[e] = base[e] + n[e] * D / 2 + up[e] * h / 2;
        if (podium_facing(v, c, n)) {
            /* The face in pieces, its number over it as a few solid bars (the user's 2026-11-14: the number made of a
             * grid of font cells, up to 40 x 40, crawled like TV static, far and near: every cell edge a place for
             * pixels to come and go). The bars stand a little out from the face (DIGIT_OUT), so the depth test keeps
             * them in front at any angle. Each digit in a 5 x 7 box: x right, y down. */
            static const float bars[3][5][8] = {
                {{2.0f, 0, 3.2f, 0, 3.2f, 7, 2.0f, 7}, {2.0f, 0, 2.0f, 1.4f, 0.7f, 2.3f, 0.7f, 1.0f},
                 {0.8f, 5.9f, 4.4f, 5.9f, 4.4f, 7, 0.8f, 7}},                                             /* 1 */
                {{0.6f, 0, 4.4f, 0, 4.4f, 1.1f, 0.6f, 1.1f}, {3.3f, 0, 4.4f, 0, 4.4f, 3.0f, 3.3f, 3.0f},
                 {3.3f, 2.4f, 4.4f, 3.4f, 1.8f, 6.0f, 0.6f, 6.0f}, {0.6f, 5.9f, 4.4f, 5.9f, 4.4f, 7, 0.6f, 7},
                 {0.6f, 0, 1.7f, 0, 1.7f, 1.9f, 0.6f, 1.9f}},                                             /* 2 */
                {{0.6f, 0, 4.4f, 0, 4.4f, 1.1f, 0.6f, 1.1f}, {1.6f, 2.95f, 4.4f, 2.95f, 4.4f, 4.05f, 1.6f, 4.05f},
                 {0.6f, 5.9f, 4.4f, 5.9f, 4.4f, 7, 0.6f, 7}, {3.3f, 0, 4.4f, 0, 4.4f, 7, 3.3f, 7}},      /* 3 */
            };
            static const int nbars[3] = {3, 5, 4};
            const double DIGIT_OUT = 6.0; /* (2 lost to the face at some angles: parts of a 1 cut away) */
            wm_world_face(v, fl, u, t, 6, 4, face_rgb[1], 0);
            double bh = 0.84 * H[2], bw = bh * 5 / 7, gx0 = (W - bw) / 2, gz1 = h / 2.0 + bh / 2;
            for (int q = 0; q < nbars[b]; q++) {
                double P[4][3];
                for (int k = 0; k < 4; k++) { /* (corners 0, 1, 3, 2: a quad's order) */
                    int kk = k == 2 ? 3 : k == 3 ? 2 : k;
                    double ox = gx0 + bars[b][q][2 * kk] * bw / 5, oz = gz1 - bars[b][q][2 * kk + 1] * bh / 7;
                    for (int e2 = 0; e2 < 3; e2++) P[k][e2] = fl[e2] + r[e2] * ox + up[e2] * oz + n[e2] * DIGIT_OUT;
                }
                wm_world_quad(v, P, red, 400); /* (sorted after every piece of its face: a nearer piece drawn after
                                                * it covered it where their depths tied) */
            }
        }
        /* top: along r, then back */
        double tl[3];
        for (int e = 0; e < 3; e++) tl[e] = fl[e] + up[e] * h, u[e] = r[e] * W, t[e] = -n[e] * D, c[e] = base[e] + up[e] * h;
        if (podium_facing(v, c, up)) wm_world_face(v, tl, u, t, 6, 6, face_rgb[0], 0);
        /* the sides (left: -r, right: +r) and the back (-n). A side against a neighbor only above it (the part inside
         * the neighbor, drawn, bled through the neighbor's front at its edge: the user's 2026-11-08); none against a
         * taller one */
        for (int side = 0; side < 2; side++) {
            double sg = side ? 1 : -1, a[3], sn[3], lo = 0;
            for (int k = 0; k < 3; k++)
                if (off[k] == off[b] + sg) lo = H[k];
            if (lo >= h) continue;
            for (int e = 0; e < 3; e++) {
                sn[e] = r[e] * sg;
                a[e] = base[e] + r[e] * sg * W / 2 + n[e] * D / 2 + up[e] * lo;
                u[e] = -n[e] * D, t[e] = up[e] * (h - lo), c[e] = base[e] + r[e] * sg * W / 2 + up[e] * (h + lo) / 2;
            }
            if (podium_facing(v, c, sn)) wm_world_face(v, a, u, t, 6, lo > 0 ? 2 : 3, face_rgb[2 + side], 0);
        }
        double a[3];
        for (int e = 0; e < 3; e++) {
            nn[e] = -n[e];
            a[e] = base[e] - n[e] * D / 2 - r[e] * W / 2;
            u[e] = r[e] * W, t[e] = up[e] * h, c[e] = base[e] - n[e] * D / 2 + up[e] * h / 2;
        }
        if (podium_facing(v, c, nn)) wm_world_face(v, a, u, t, 6, 3, face_rgb[4], 0);
    }
}

uint64_t vp_gv(void); /* killcam.c: the gameplay clock (the target diamond's pulse) */

/* A mod arena's jump pads (mods/jump_pads.c), made of light: blended onto what is behind (added), never hiding a car.
 * - The gentle one ("to"): square rings on the ground, running outward, and faint ones rising over it.
 * - The strong one ("push"): a tunnel of wind: streaks and hoops flying the way a car is thrown, along its curve.
 * Each piece sorted at its depth as the hill's; the pads far off with fewer pieces, farther still none. */
#include "mods/mod_arena.h"
static int pad_pieces; /* left for this view */
static void pad_glow(const float x[4], const float y[4], const float w[4], const int c[3])
{
    uint32_t cur = mem_r32(&M.cpu, wm_rec + 8), end = mem_r32(&M.cpu, wm_rec + 0xC);
    if (pad_pieces <= 0 || cur + 32 + 4096 > end) return;
    for (int i = 0; i < 4; i++) if (wm_far(x[i], y[i])) return;
    pad_pieces--;
    uint32_t q = wm_world_node();
    if (!q) return;
    mem_w32(&M.cpu, q, (0x2Au << 24) | wm_rgb(c));
    for (int i = 0; i < 4; i++) wm_vertex(q + 4 + 4u * (uint32_t)i, x[i], y[i], w[i]);
    cur = mem_r32(&M.cpu, wm_rec + 8); /* its blending, drawn before it */
    mem_w32(&M.cpu, wm_rec + 8, cur + 8);
    uint32_t slot = mem_r32(&M.cpu, wm_rec) + 4u * (uint32_t)wm_otz, link = mem_r32(&M.cpu, slot);
    mem_w32(&M.cpu, cur, (1u << 24) | (link & 0xFFFFFF));
    mem_w32(&M.cpu, cur + 4, 0xE1000000u | 0x200u | (1u << 5));
    mem_w32(&M.cpu, slot, (link & 0xFF000000u) | (cur & 0xFFFFFF));
}
static void pad_streak(const WmView *v, const double a[3], const double b[3], double wide, const int c[3]) /* wide: world units */
{
    double x0, y0, d0, x1, y1, d1;
    if (!wm_project(v, a[0], a[1], a[2], &x0, &y0, &d0) || !wm_project(v, b[0], b[1], b[2], &x1, &y1, &d1)) return;
    double dx = x1 - x0, dy = y1 - y0, len = sqrt(dx * dx + dy * dy);
    if (len < 0.05) return;
    double t0 = wide * v->hy / d0 / 2, t1 = wide * v->hy / d1 / 2;
    if (t0 < 0.3) t0 = 0.3;
    if (t1 < 0.3) t1 = 0.3;
    double nx = -dy / len * sq, ny = dx / len;
    const float x[4] = {(float)(x0 + nx * t0), (float)(x1 + nx * t1), (float)(x0 - nx * t0), (float)(x1 - nx * t1)};
    const float y[4] = {(float)(y0 + ny * t0), (float)(y1 + ny * t1), (float)(y0 - ny * t0), (float)(y1 - ny * t1)};
    const float w[4] = {(float)d0, (float)d1, (float)d0, (float)d1};
    int z = wm_otz_of((d0 + d1) / 2);
    wm_otz = z - z / 16 < 1 ? 1 : z - z / 16;
    pad_glow(x, y, w, c);
}
static void pad_ring(const WmView *v, const double at[3], double half, double wide, const int c[3], int cuts)
{
    static const int cx[5] = {-1, 1, 1, -1, -1}, cy[5] = {-1, -1, 1, 1, -1};
    for (int s = 0; s < 4; s++)
        for (int i = 0; i < cuts; i++) {
            double f = (double)i / cuts, g = (double)(i + 1) / cuts;
            const double a[3] = {at[0] + half * (cx[s] + (cx[s + 1] - cx[s]) * f), at[1] + half * (cy[s] + (cy[s + 1] - cy[s]) * f), at[2]};
            const double b[3] = {at[0] + half * (cx[s] + (cx[s + 1] - cx[s]) * g), at[1] + half * (cy[s] + (cy[s + 1] - cy[s]) * g), at[2]};
            pad_streak(v, a, b, wide, c);
        }
}
static void pad_color(int c[3], int r, int g, int b, double k)
{
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    c[0] = (int)(r * k), c[1] = (int)(g * k), c[2] = (int)(b * k);
}
static void pad_curve(const MaJump *p, double t, double o[3]) /* t seconds after the pad (jump_pads.c's gravity) */
{
    o[0] = p->at[0] + p->to[0] * t, o[1] = p->at[1] + p->to[1] * t;
    o[2] = p->at[2] + p->to[2] * t - 85.0 / 256 * 3600 / 2 * t * t;
}
static void wm_pads(const WmView *v)
{
    double interp_redraw_t(void);
    const MaJump *p;
    int n = mod_arena_jumps(&p);
    if (!n) return;
    const double T = ((double)vp_gv() + (interp_redraw_t() - 1) * 2) / 60; /* seconds */
    pad_pieces = 700;
    for (int k = 0; k < n; k++, p++) {
        const double dx = p->at[0] + v->eye[0], dy = p->at[1] + v->eye[1], dz = p->at[2] + v->eye[2];
        const double dist = sqrt(dx * dx + dy * dy + dz * dz), half = p->width / 2.0;
        if (!p->look || dist > 9000 + half) continue;
        const double fade = dist < 5000 ? 1 : 1 - (dist - 5000) / (4000 + half);
        const int near_by = dist < 3500 + half;
        int c[3];
        if (p->push == 2) { /* a speed pad: an orange plate on the ground, arrows floating over it pointing its way (the jump
                             * pads are green and blue) */
            const double len = sqrt((double)p->to[0] * p->to[0] + (double)p->to[1] * p->to[1]) + 1, ux = p->to[0] / len, uy = p->to[1] / len;
            const double hw = half * 0.6; /* (across: jump_pads.c's SPEED_ACROSS) */
            { /* the plate, flat on the ground (in quarters: none too big for its depth), `width` along its way */
                pad_color(c, 255, 110, 20, fade * 0.35);
                for (int qa = 0; qa < 2; qa++)
                    for (int qc = 0; qc < 2; qc++) {
                        const double a0 = -half + half * qa, a1 = a0 + half, c0 = -hw + hw * qc, c1 = c0 + hw;
                        const double al[4] = {a1, a1, a0, a0}, ac[4] = {c0, c1, c0, c1};
                        float sx[4], sy[4], sw[4];
                        double deep = 0;
                        int ok = 1;
                        for (int i = 0; i < 4 && ok; i++) {
                            double X, Y, D;
                            ok = wm_project(v, p->at[0] + ux * al[i] + uy * ac[i], p->at[1] + uy * al[i] - ux * ac[i], p->at[2] + 4.0, &X, &Y, &D);
                            sx[i] = (float)X, sy[i] = (float)Y, sw[i] = (float)D;
                            if (D > deep) deep = D;
                        }
                        if (!ok) continue;
                        wm_otz = wm_otz_of(deep);
                        pad_glow(sx, sy, sw, c);
                    }
                /* its edge */
                pad_color(c, 255, 130, 30, fade * 0.8);
                static const int ca[5] = {-1, 1, 1, -1, -1}, cc[5] = {-1, -1, 1, 1, -1};
                const int cuts = near_by ? 4 : 1;
                for (int e = 0; e < 4; e++)
                    for (int i = 0; i < cuts; i++) {
                        const double f = (double)i / cuts, g = (double)(i + 1) / cuts;
                        const double la = half * (ca[e] + (ca[e + 1] - ca[e]) * f), lc = hw * (cc[e] + (cc[e + 1] - cc[e]) * f);
                        const double ma = half * (ca[e] + (ca[e + 1] - ca[e]) * g), mc = hw * (cc[e] + (cc[e + 1] - cc[e]) * g);
                        const double a[3] = {p->at[0] + ux * la + uy * lc, p->at[1] + uy * la - ux * lc, p->at[2] + 5.0};
                        const double b[3] = {p->at[0] + ux * ma + uy * mc, p->at[1] + uy * ma - ux * mc, p->at[2] + 5.0};
                        pad_streak(v, a, b, half * 0.06, c);
                    }
            }
            /* the arrows' wings: across the pad's way as the camera sees it (the way crossed with the look at the pad), so each
             * reads as an arrow from any side; looking along the way, up and down */
            double wx = uy * dz, wy = -ux * dz, wz = ux * dy - uy * dx; /* (the way x the look: dx, dy, dz, the pad less the eye) */
            double wl = sqrt(wx * wx + wy * wy + wz * wz);
            if (wl < 1e-6 * (dist + 1)) wx = 0, wy = 0, wz = 1, wl = 1;
            wx /= wl, wy /= wl, wz /= wl;
            for (int i = 0; i < 2; i++) { /* the arrows, one behind the other, bobbing */
                const double bob = 10 * sin(T * 4 + i * 1.6), up = p->at[2] + (half < 160 ? half * 0.6 : 95) + bob;
                const double at = half * (0.4 - 0.6 * i) + half * 0.12 * sin(T * 3), back = half * 0.35, side = hw * 0.7;
                pad_color(c, 255, 160, 40, fade * (1.2 - 0.3 * i));
                const double tip[3] = {p->at[0] + ux * at, p->at[1] + uy * at, up};
                for (int s2 = -1; s2 <= 1; s2 += 2) {
                    const double end[3] = {tip[0] - ux * back + wx * side * s2, tip[1] - uy * back + wy * side * s2, up + wz * side * s2};
                    pad_streak(v, tip, end, half * 0.14 < 8 ? 8 : half * 0.14, c);
                }
            }
            continue;
        }
        if (!p->push) {
            for (int i = 0; i < 3; i++) { /* outward on the ground */
                double f = T * 0.6 + i / 3.0;
                f -= floor(f);
                const double at[3] = {(double)p->at[0], (double)p->at[1], p->at[2] + 6.0};
                pad_color(c, 40, 220, 110, fade * (1 - f) * 1.2);
                pad_ring(v, at, half * (0.15 + 0.85 * f), half * 0.09, c, near_by ? 4 : 1);
            }
            const double edge[3] = {(double)p->at[0], (double)p->at[1], p->at[2] + 5.0};
            pad_color(c, 60, 230, 120, fade * 0.6);
            pad_ring(v, edge, half, half * 0.05, c, near_by ? 4 : 1);
            for (int i = 0; i < 3; i++) { /* rising */
                double f = T * 0.45 + i / 3.0;
                f -= floor(f);
                const double at[3] = {(double)p->at[0], (double)p->at[1], p->at[2] + 10 + f * (half < 300 ? half * 1.4 : 420)};
                pad_color(c, 50, 200, 110, fade * 0.6 * (1 - f));
                pad_ring(v, at, half * 0.92, half * 0.03, c, near_by ? 3 : 1);
            }
            continue;
        }
        /* the wind: how far it shows, in seconds of flight, and the two ways across it */
        const double speed = sqrt((double)p->to[0] * p->to[0] + (double)p->to[1] * p->to[1] + (double)p->to[2] * p->to[2]) + 1;
        double show = (half * 7 < 700 ? 700 : half * 7) / speed, level = sqrt((double)p->to[0] * p->to[0] + (double)p->to[1] * p->to[1]);
        double u[3] = {1, 0, 0}, w[3];
        if (level > 1) u[0] = -p->to[1] / level, u[1] = p->to[0] / level;
        const double d[3] = {p->to[0] / speed, p->to[1] / speed, p->to[2] / speed};
        w[0] = d[1] * u[2] - d[2] * u[1], w[1] = d[2] * u[0] - d[0] * u[2], w[2] = d[0] * u[1] - d[1] * u[0];
        const int streaks = near_by ? 60 : 16;
        for (int i = 0; i < streaks; i++) {
            double seed = i * 0.61803398875, f = T * (0.9 + 0.35 * (seed * 7 - floor(seed * 7))) + i * 0.7548776662;
            f -= floor(f);
            const double turn = i * 2.39996 + f * 0.8, r = half * (0.35 + 0.6 * sqrt(fmod(i * 0.37, 1.0)));
            double from[3], to[3], off[3];
            pad_curve(p, f * show, from), pad_curve(p, (f + 0.2) * show, to);
            for (int e = 0; e < 3; e++) off[e] = r * (cos(turn) * u[e] + sin(turn) * w[e]) * (1 - 0.25 * f), from[e] += off[e], to[e] += off[e];
            if (from[2] < p->at[2] + 4) { if (to[2] < p->at[2] + 4) continue; from[2] = p->at[2] + 4; }
            pad_color(c, 70, 170, 255, fade * (f < 0.15 ? f / 0.15 : (1 - f) * 1.1));
            pad_streak(v, from, to, half * 0.035, c);
        }
        for (int i = 0; near_by && i < 5; i++) { /* the hoops */
            double f = T * 0.8 + i / 5.0, mid[3];
            f -= floor(f);
            pad_curve(p, f * show, mid);
            pad_color(c, 40, 110, 220, fade * 0.7 * (f < 0.2 ? f / 0.2 : (1 - f)));
            for (int s = 0; s < 14; s++) {
                double a[3], b[3], g = s * 6.2831853 / 14, h = (s + 1) * 6.2831853 / 14, r = half * (0.95 - 0.2 * f);
                for (int e = 0; e < 3; e++) a[e] = mid[e] + r * (cos(g) * u[e] + sin(g) * w[e]), b[e] = mid[e] + r * (cos(h) * u[e] + sin(h) * w[e]);
                if (a[2] < p->at[2] || b[2] < p->at[2]) continue;
                pad_streak(v, a, b, half * 0.05, c);
            }
        }
        const double edge[3] = {(double)p->at[0], (double)p->at[1], p->at[2] + 5.0};
        pad_color(c, 60, 150, 255, fade * 0.7);
        pad_ring(v, edge, half, half * 0.05, c, near_by ? 4 : 1);
    }
}

/* A mod arena's floating teleporters (mods/teleporters.c), light as the pads: a ball of purple (the game's own teleporters'
 * color) with three rings turning around it and sparks drawn in to its middle; at the far end a faint ring on the ground,
 * so a driver sees where it lets out. */
static void tele_circle(const WmView *v, const double at[3], double r, const double u[3], const double w[3], double wide,
                        const int c[3], int cuts)
{
    for (int i = 0; i < cuts; i++) {
        const double a0 = i * 6.2831853 / cuts, a1 = (i + 1) * 6.2831853 / cuts;
        double a[3], b[3];
        for (int e = 0; e < 3; e++)
            a[e] = at[e] + r * (cos(a0) * u[e] + sin(a0) * w[e]), b[e] = at[e] + r * (cos(a1) * u[e] + sin(a1) * w[e]);
        pad_streak(v, a, b, wide, c);
    }
}
static void wm_teles(const WmView *v)
{
    double interp_redraw_t(void);
    const MaTele *p;
    int n = mod_arena_teles(&p);
    if (!n) return;
    const double T = ((double)vp_gv() + (interp_redraw_t() - 1) * 2) / 60; /* seconds */
    pad_pieces = 600;
    for (int k = 0; k < n; k++, p++) {
        if (!p->look) continue;
        const double r = p->radius * 0.36; /* (drawn smaller than its reach: a car is taken when its body touches the ball,
                                           * its middle being nearer than `radius`) */
        for (int end = 0; end < 2; end++) {
            const int *at_i = end ? p->to : p->at;
            const double at[3] = {(double)at_i[0], (double)at_i[1], (double)at_i[2]};
            const double dx = at[0] + v->eye[0], dy = at[1] + v->eye[1], dz = at[2] + v->eye[2];
            const double dist = sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 9000 + r) continue;
            const double fade = dist < 5000 ? 1 : 1 - (dist - 5000) / (4000 + r);
            const int near_by = dist < 3500 + r, cuts = near_by ? 24 : 10;
            int c[3];
            if (end) { /* the way out: a ring on the ground, breathing */
                const double g[3] = {at[0], at[1], at[2] + 5.0}, u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
                pad_color(c, 170, 80, 255, fade * (0.35 + 0.15 * sin(T * 3)));
                tele_circle(v, g, r, u, w, r * 0.08, c, cuts);
                continue;
            }
            for (int i = 0; i < 3; i++) { /* the rings, each on its own tilted way round */
                const double tilt = 1.0 + i * 0.55, spin = T * (0.7 + 0.3 * i) + i * 2.1;
                const double u[3] = {cos(spin), sin(spin), 0};
                const double w[3] = {-sin(spin) * cos(tilt), cos(spin) * cos(tilt), sin(tilt)};
                pad_color(c, 180 - 30 * i, 70 + 30 * i, 255, fade * 0.9);
                tele_circle(v, at, r * (0.95 - 0.07 * i), u, w, r * 0.05, c, cuts);
            }
            { /* its middle, a glow */
                const double u[3] = {1, 0, 0}, w[3] = {0, 0, 1}, u2[3] = {0, 1, 0};
                pad_color(c, 200, 120, 255, fade * (0.5 + 0.2 * sin(T * 5)));
                tele_circle(v, at, r * 0.18, u, w, r * 0.12, c, near_by ? 10 : 5);
                tele_circle(v, at, r * 0.18, u2, w, r * 0.12, c, near_by ? 10 : 5);
            }
            for (int i = 0; near_by && i < 24; i++) { /* sparks, drawn in */
                double f = T * 0.8 + i * 0.7548776662;
                f -= floor(f);
                const double th = i * 2.39996, ph = acos(1 - 2 * fmod(i * 0.61803398875, 1.0));
                const double d[3] = {sin(ph) * cos(th), sin(ph) * sin(th), cos(ph)};
                const double far = r * 1.3 * (1 - f), near = far - r * 0.25;
                if (near < r * 0.1) continue;
                const double a[3] = {at[0] + d[0] * far, at[1] + d[1] * far, at[2] + d[2] * far};
                const double b[3] = {at[0] + d[0] * near, at[1] + d[1] * near, at[2] + d[2] * near};
                pad_color(c, 230, 160, 255, fade * (f < 0.2 ? f / 0.2 : 1 - f));
                pad_streak(v, a, b, r * 0.025, c);
            }
        }
    }
}

/* A mod arena's conveyor belts (mods/conveyors.c): a strip of belt lying on the ground, its texture running the belt's way at
 * its speed. The texture is the arena's belt.bmp (or .png; its top the belt's way, its width across the belt, repeated
 * along it), else the port's own: gray rubber with dark ribs. Drawn as quads of a 15-bit texture page in a corner of VRAM
 * no battle draws from (x 832 + 192.., v 200..231, beside the kill feed's pictures), whose texels the renderer takes from
 * the picture (PSY-Z patch 10, slot 11); a renderer without it: flat gray stripes. */
enum { BELT_HD_SLOT = 11, BELT_U = 192, BELT_V = 200, BELT_UW = 64, BELT_VH = 32 };
static int belt_tex = -1;           /* 1 the texture is in place, 0 none (stripes) */
static double belt_aspect = 2;      /* the picture's height / width: one repeat is the belt's width times it */
static char belt_dir[600];
static void belt_texture(void)
{
    const char *dir = mod_arena_dir();
    if (belt_tex >= 0 && !strcmp(dir, belt_dir)) return;
    snprintf(belt_dir, sizeof belt_dir, "%s", dir);
    Image im = {0};
    for (int i = 0; i < 2 && !im.px; i++) {
        char path[700];
        snprintf(path, sizeof path, "%sbelt.%s", dir, i ? "png" : "bmp");
        im = image_load_bmp(path);
        if (im.px && (im.w < 4 || im.h < 4 || im.w > 512 || im.h > 512)) image_free(&im);
    }
    int W = im.px ? im.w : 64, H = im.px ? im.h : 128;
    uint8_t *rgba = malloc((size_t)W * H * 4);
    belt_tex = 0;
    if (!rgba) { image_free(&im); return; }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t *o = rgba + 4 * ((size_t)y * W + x);
            if (im.px) {
                const uint8_t *i = im.px + 3 * ((size_t)y * W + x);
                o[0] = i[0], o[1] = i[1], o[2] = i[2];
            } else { /* the port's own: rubber, a rib every 16 rows, the edges' rollers darker */
                uint32_t h = (uint32_t)(x * 73856093u ^ y * 19349663u);
                h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
                int g = 70 + (int)(h % 12), r = y % 16;
                if (r < 3) g = 38 + (int)(h % 6);
                else if (r == 3) g = 105;
                if (x < 3 || x >= W - 3) g = 30 + (int)(h % 6);
                o[0] = (uint8_t)g, o[1] = (uint8_t)g, o[2] = (uint8_t)(g + 4);
            }
            o[3] = 255;
        }
    belt_aspect = (double)H / W;
    belt_tex = Psyz_VideoSetTextureHD(BELT_HD_SLOT, FEED_PAGE_X, 256, -1, BELT_U, BELT_V, BELT_U + BELT_UW, BELT_V + BELT_VH,
                                      rgba, W, H) ? 1 : 0;
    fprintf(stderr, "belts: %s texture%s\n", im.px ? "the arena's" : "the port's", belt_tex ? "" : " (none here: stripes)");
    free(rgba);
    image_free(&im);
}
static void belt_quad(const WmView *v, const double p[4][3], const int uv[4][2], int gray)
{
    double sx[4], sy[4], d[4], deep = 0;
    for (int i = 0; i < 4; i++) {
        if (!wm_project(v, p[i][0], p[i][1], p[i][2], &sx[i], &sy[i], &d[i])) return;
        if (wm_far((float)sx[i], (float)sy[i])) return;
        if (d[i] > deep) deep = d[i]; /* (sorted at its farthest corner: the ground, behind whatever stands on it) */
    }
    if (pad_pieces <= 0) return;
    pad_pieces--;
    const int words = belt_tex ? 9 : 5;
    uint32_t cur = mem_r32(&M.cpu, wm_rec + 8), end = mem_r32(&M.cpu, wm_rec + 0xC);
    if (cur + 4 + 4u * words + 64 > end) return;
    mem_w32(&M.cpu, wm_rec + 8, cur + 4 + 4u * words);
    int z = wm_otz_of(deep);
    uint32_t slot = mem_r32(&M.cpu, wm_rec) + 4u * (uint32_t)z, link = mem_r32(&M.cpu, slot);
    mem_w32(&M.cpu, cur, ((uint32_t)words << 24) | (link & 0xFFFFFF)); /* addPrim */
    mem_w32(&M.cpu, slot, (link & 0xFF000000u) | (cur & 0xFFFFFF));
    const uint32_t q = cur + 4;
    if (belt_tex) {
        mem_w32(&M.cpu, q, (0x2Cu << 24) | 0x808080u); /* (a textured quad, opaque, its colors as they are) */
        for (int i = 0; i < 4; i++) wm_vertex(q + 4 + 8u * (uint32_t)i, (float)sx[i], (float)sy[i], (float)d[i]);
        const uint32_t hi[4] = {0, (uint32_t)FEED_TPAGE << 16, 0, 0};
        for (int i = 0; i < 4; i++) mem_w32(&M.cpu, q + 8 + 8u * (uint32_t)i, hi[i] | ((uint32_t)uv[i][1] << 8) | (uint32_t)uv[i][0]);
    } else {
        mem_w32(&M.cpu, q, (0x28u << 24) | (uint32_t)gray * 0x010101u);
        for (int i = 0; i < 4; i++) wm_vertex(q + 4 + 4u * (uint32_t)i, (float)sx[i], (float)sy[i], (float)d[i]);
    }
}
/* a mod arena's cranes (mods/crane.c): the cable from the jib to the magnet, a magnet when the model has none, the cab's
 * spot as a green ring on the ground (while the crane is free), and its controls for its driver */
/* An energy beam pulling down from `top` to `bottom` (a crane's magnet, a transport's craft; the level editor's request
 * 21): a pale blue core in a wide blue glow, rings of light running down it, and a glow where it ends. f 0..1 fades it,
 * r its width at the bottom (narrower at the top) */
static void energy_beam(const WmView *v, const double top[3], const double bottom[3], double r, double f, double T)
{
    const double len = top[2] - bottom[2];
    if (f <= 0 || len < 10) return;
    const double mx = (top[0] + bottom[0]) / 2 + v->eye[0], my = (top[1] + bottom[1]) / 2 + v->eye[1], mz = (top[2] + bottom[2]) / 2 + v->eye[2];
    const double dist = sqrt(mx * mx + my * my + mz * mz);
    if (dist > 12000 + len) return;
    f *= dist < 7000 ? 1 : 1 - (dist - 7000) / (5000 + len);
    if (f <= 0) return;
    const int near_by = dist < 4000 + len, cuts = len < 300 ? 1 : len > 6000 ? 16 : (int)(len / 300);
    /* (its rings and end glow faded for an eye close by: a held car's own camera, just behind it) */
    const double ex = bottom[0] + v->eye[0], ey = bottom[1] + v->eye[1], ez = bottom[2] + v->eye[2], close_d = sqrt(ex * ex + ey * ey + ez * ez);
    const double ring_f = close_d < 600 ? 0 : close_d > 1600 ? 1 : (close_d - 600) / 1000;
    int c[3];
    static const struct { double wide; int r, g, b; double a; } layer[3] = {{1.0, 40, 120, 255, 0.35}, {0.45, 90, 190, 255, 0.6}, {0.12, 210, 245, 255, 0.9}};
    for (int l = 0; l < 3; l++) { /* the column: pieces (each sorted at its own depth), wider at the bottom */
        const double flick = 0.85 + 0.15 * sin(T * 11 + l * 1.7);
        pad_color(c, layer[l].r, layer[l].g, layer[l].b, f * layer[l].a * flick * (0.3 + 0.7 * ring_f));
        for (int i = 0; i < cuts; i++) {
            double p0[3], p1[3];
            for (int e = 0; e < 3; e++) p0[e] = top[e] + (bottom[e] - top[e]) * i / cuts, p1[e] = top[e] + (bottom[e] - top[e]) * (i + 1) / cuts;
            pad_streak(v, p0, p1, r * layer[l].wide * (0.55 + 0.45 * (i + 0.5) / cuts), c);
        }
    }
    const double u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
    for (int i = 0; near_by && i < 4; i++) { /* rings running down */
        double g = T * 0.9 + i * 0.25;
        g -= floor(g);
        const double at[3] = {top[0] + (bottom[0] - top[0]) * g, top[1] + (bottom[1] - top[1]) * g, top[2] - len * g};
        pad_color(c, 150, 220, 255, ring_f * f * 0.7 * (g < 0.15 ? g / 0.15 : g > 0.6 ? (g > 0.8 ? 0 : (0.8 - g) / 0.2) : 1)); /* (gone before the end: not through what it holds) */
        tele_circle(v, at, r * (0.6 + 0.4 * g), u, w, r * 0.06, c, 16);
    }
    { /* where it ends: a glow, breathing */
        const double g[3] = {bottom[0], bottom[1], bottom[2] + 4.0};
        pad_color(c, 110, 200, 255, ring_f * f * (0.45 + 0.15 * sin(T * 4)));
        tele_circle(v, g, r * 0.9, u, w, r * 0.18, c, near_by ? 24 : 10);
    }
}
/* TM4's crane beam (the level editor's request 24, the default look): a soft pale column, bright at the magnet and
 * fading toward the ground, no rings; r_top and r_bottom its half widths (a held car: wide at the head, a point at the
 * car) */
static void pale_beam(const WmView *v, const double top[3], const double bottom[3], double r_top, double r_bottom, double f, double T)
{
    const double len = top[2] - bottom[2];
    if (f <= 0 || len < 10) return;
    const double mx = (top[0] + bottom[0]) / 2 + v->eye[0], my = (top[1] + bottom[1]) / 2 + v->eye[1], mz = (top[2] + bottom[2]) / 2 + v->eye[2];
    const double dist = sqrt(mx * mx + my * my + mz * mz);
    if (dist > 12000 + len) return;
    f *= dist < 7000 ? 1 : 1 - (dist - 7000) / (5000 + len);
    if (f <= 0) return;
    const double ex = bottom[0] + v->eye[0], ey = bottom[1] + v->eye[1], ez = bottom[2] + v->eye[2], close_d = sqrt(ex * ex + ey * ey + ez * ez);
    f *= close_d < 500 ? 0.35 : close_d > 1400 ? 1 : 0.35 + 0.65 * (close_d - 500) / 900; /* (soft for a held car's own camera) */
    const int cuts = len < 200 ? 2 : len > 4000 ? 20 : (int)(len / 200);
    static const struct { double wide; int r, g, b; double a; } layer[2] = {{1.0, 190, 225, 255, 0.28}, {0.42, 240, 250, 255, 0.5}};
    int c[3];
    for (int l = 0; l < 2; l++) {
        const double flick = 0.93 + 0.07 * sin(T * 6 + l * 1.3);
        for (int i = 0; i < cuts; i++) {
            const double g = (i + 0.5) / cuts; /* (0 at the magnet) */
            double p0[3], p1[3];
            for (int e = 0; e < 3; e++) p0[e] = top[e] + (bottom[e] - top[e]) * i / cuts, p1[e] = top[e] + (bottom[e] - top[e]) * (i + 1) / cuts;
            pad_color(c, layer[l].r, layer[l].g, layer[l].b, f * layer[l].a * flick * (1 - 0.8 * g));
            pad_streak(v, p0, p1, (r_top + (r_bottom - r_top) * g) * layer[l].wide, c);
        }
    }
}
static void wm_cranes(const WmView *v, int viewer)
{
    double interp_redraw_t(void);
    const MaCrane *p;
    int n = mod_arena_cranes(&p);
    if (!n) return;
    const double T = ((double)vp_gv() + (interp_redraw_t() - 1) * 2) / 60;
    pad_pieces = 400;
    for (int k = 0; k < n && k < MOD_ARENA_CRANES; k++, p++) {
        int32_t mag[3], tip[3], hang[3];
        int yaw, driver, has_magnet;
        if (!crane_draw(k, mag, tip, hang, &yaw, &driver, &has_magnet)) continue;
        const int held = (has_magnet & 2) != 0;
        has_magnet &= 1;
        const double dx = mag[0] + v->eye[0], dy = mag[1] + v->eye[1], dz = mag[2] + v->eye[2];
        const double dist = sqrt(dx * dx + dy * dy + dz * dz);
        int c[3];
        if (dist < 12000) {
            const double top = has_magnet ? 60 : 50; /* (the cable down to the magnet's top) */
            const double a[3] = {tip[0], tip[1], tip[2]}, b[3] = {hang[0], hang[1], hang[2] + top};
            pad_color(c, 40, 40, 40, 1);
            if (b[2] < a[2]) pad_streak(v, a, b, 5, c);
            if (hang[2] > mag[2]) { /* the beam: from under the magnet down to the grab (a held car's roof, or the ground) */
                const double bt[3] = {hang[0], hang[1], hang[2] + 5.0}, bb[3] = {mag[0], mag[1], mag[2]};
                const double grow = (hang[2] - mag[2]) / 60.0;
                if (p->look == 1) energy_beam(v, bt, bb, p->pull * 0.6, grow > 1 ? 1 : grow, T);
                else if (held) pale_beam(v, bt, bb, p->pull * 0.75, 10, grow > 1 ? 1 : grow, T); /* (a triangle down to the car) */
                else pale_beam(v, bt, bb, p->pull * 0.42, p->pull * 0.5, grow > 1 ? 1 : grow, T);
            }
            if (!has_magnet && p->look == 0) { /* TM4's dark bell-shaped head, 60 high, its mouth down */
                const double u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
                pad_color(c, 45, 45, 52, 1);
                for (int i = 0; i < 6; i++) {
                    const double at[3] = {hang[0], hang[1], hang[2] + 5.0 + 10 * i};
                    tele_circle(v, at, 78 - 9 * i - (i > 3 ? 8 * (i - 3) : 0), u, w, 7, c, 16);
                }
                const double cap[3] = {hang[0], hang[1], hang[2] + 60.0};
                tele_circle(v, cap, 12, u, w, 12, c, 8);
                pad_color(c, 230, 245, 255, 0.5 + 0.1 * sin(T * 5)); /* (the light in its mouth) */
                const double mouth[3] = {hang[0], hang[1], hang[2] + 4.0};
                tele_circle(v, mouth, 50, u, w, 18, c, 14);
            } else if (!has_magnet) { /* a dark round magnet, 50 high */
                const double r = 70, mid[3] = {hang[0], hang[1], hang[2] + 25.0}, u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
                pad_color(c, 70, 70, 80, 1);
                for (int i = 0; i < 5; i++) {
                    const double at[3] = {mid[0], mid[1], hang[2] + 5.0 + 10 * i};
                    tele_circle(v, at, r, u, w, 6, c, 16);
                }
                tele_circle(v, mid, r * 0.5, u, w, r * 0.5, c, 12);
            }
        }
        if (driver >= 0 && driver == viewer && dist < 12000) { /* its driver's aim (request 24, TM4's): a green ring with
                                                                  * arrows on the ground under the beam, the driver's view only */
            const double r = p->pull * 0.9, g[3] = {mag[0], mag[1], p->at[2] + 6.0} /* (the ground: the tower foot's height) */, u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
            pad_color(c, 70, 255, 100, 0.75 + 0.15 * sin(T * 6));
            tele_circle(v, g, r, u, w, r * 0.05, c, 28);
            for (int i = 0; i < 4; i++) { /* the arrows, pointing in */
                const double a = i * 1.5707963 + T * 0.6, ca = cos(a), sa = sin(a), o = r * 1.35, tip_d = r * 1.08, side = r * 0.16;
                const double tp[3] = {g[0] + ca * tip_d, g[1] + sa * tip_d, g[2]};
                const double l[3] = {g[0] + ca * o - sa * side, g[1] + sa * o + ca * side, g[2]};
                const double rr[3] = {g[0] + ca * o + sa * side, g[1] + sa * o - ca * side, g[2]};
                pad_streak(v, l, tp, r * 0.05, c);
                pad_streak(v, rr, tp, r * 0.05, c);
            }
        }
        if (driver < 0 && p->spot[3] && crane_spot_open(k)) { /* the cab's spot: free, and no breakable left over it (request
                                                               * 24, TM4's: a big green glowing ring once the door walls fall) */
            const double sx = p->spot[0] + v->eye[0], sy = p->spot[1] + v->eye[1], sz = p->spot[2] + v->eye[2];
            const double sd = sqrt(sx * sx + sy * sy + sz * sz);
            if (sd < 9000) {
                const double g[3] = {p->spot[0], p->spot[1], p->spot[2] + 5.0}, u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
                const double fade = sd < 5000 ? 1 : 1 - (sd - 5000) / 4000, hd = sqrt(sx * sx + sy * sy) - p->spot[3] - 100;
                const double inside = hd < 0 ? 0.35 : hd > 300 ? 1 : 0.35 + 0.65 * hd / 300; /* (soft round an eye in it) */
                pad_color(c, 60, 255, 110, fade * inside * (0.25 + 0.1 * sin(T * 3)));
                tele_circle(v, g, p->spot[3], u, w, p->spot[3] * 0.2, c, sd < 3500 ? 32 : 12); /* (the glow) */
                pad_color(c, 150, 255, 170, fade * inside * (0.6 + 0.15 * sin(T * 3)));
                tele_circle(v, g, p->spot[3], u, w, p->spot[3] * 0.05, c, sd < 3500 ? 32 : 12);
            }
        }
    }
}

/* A mod arena's transports (mods/transports.c): the craft when the model has none (a dark saucer with a blue glow under
 * it), its beam down to the car it carries (or, over the pickup spot, a faint one to the ground), and the pickup spot
 * as a blue ring on the ground (the drop-off a fainter one) */
static void wm_transports(const WmView *v)
{
    double interp_redraw_t(void);
    const MaTransport *p;
    int n = mod_arena_transports(&p);
    if (!n) return;
    const double T = ((double)vp_gv() + (interp_redraw_t() - 1) * 2) / 60;
    pad_pieces = 500;
    for (int k = 0; k < n && k < MOD_ARENA_TRANSPORTS; k++, p++) {
        int32_t craft[3], top[3];
        int yaw, has_model;
        const int st = transports_draw(k, craft, &yaw, top, &has_model);
        if (!st) continue;
        const double u[3] = {1, 0, 0}, w[3] = {0, 1, 0};
        int c[3];
        const double dx = craft[0] + v->eye[0], dy = craft[1] + v->eye[1], dz = craft[2] + v->eye[2];
        const double dist = sqrt(dx * dx + dy * dy + dz * dz);
        if (!has_model && dist < 14000) { /* the craft: a saucer, 180 across */
            const double fade = (dist < 9000 ? 1 : 1 - (dist - 9000) / 5000) * (dist < 600 ? 0 : dist < 1100 ? (dist - 600) / 500 : 1); /* (not for an eye
                                                                                            * under it: a carried car's) */
            pad_color(c, 60, 60, 75, fade);
            for (int i = 0; i < 4; i++) {
                const double at[3] = {craft[0], craft[1], craft[2] - 10.0 + 8 * i};
                tele_circle(v, at, 180 - 30 * abs(i - 1), u, w, 14, c, dist < 4000 ? 20 : 10);
            }
            const double dome[3] = {craft[0], craft[1], craft[2] + 30.0};
            tele_circle(v, dome, 50, u, w, 30, c, 10);
            pad_color(c, 90, 190, 255, fade * (0.5 + 0.2 * sin(T * 5)));
            const double glow[3] = {craft[0], craft[1], craft[2] - 16.0};
            tele_circle(v, glow, 90, u, w, 20, c, dist < 4000 ? 16 : 8);
        }
        const double from[3] = {craft[0], craft[1], craft[2] - 20.0};
        if (st == 2) { /* carrying: the beam down to the car's roof */
            const double to[3] = {top[0], top[1], top[2]};
            energy_beam(v, from, to, 130, 1, T);
        } else { /* over its pickup spot, empty: a faint beam to the ground */
            const double sx = craft[0] - p->pickup[0], sy = craft[1] - p->pickup[1];
            if (p->pickup[3] && sx * sx + sy * sy <= (double)p->pickup[3] * p->pickup[3]) {
                const double to[3] = {craft[0], craft[1], (double)p->pickup[2]};
                energy_beam(v, from, to, 110, 0.35, T);
            }
        }
        for (int e = 0; e < 2; e++) { /* the spots */
            const int *spot = e ? p->dropoff : p->pickup;
            if (!spot[3]) continue;
            const double sx = spot[0] + v->eye[0], sy = spot[1] + v->eye[1], sz = spot[2] + v->eye[2];
            const double sd = sqrt(sx * sx + sy * sy + sz * sz);
            if (sd > 9000) continue;
            const double g[3] = {spot[0], spot[1], spot[2] + 5.0}, hd = sqrt(sx * sx + sy * sy) - spot[3] - 100;
            const double inside = hd < 0 ? 0 : hd > 300 ? 1 : hd / 300; /* (not round an eye in it: its pieces would cross the view) */
            pad_color(c, 90, 190, 255, inside * (sd < 5000 ? 1 : 1 - (sd - 5000) / 4000) * (e ? 0.25 : 0.45 + 0.15 * sin(T * 3)));
            tele_circle(v, g, spot[3], u, w, spot[3] * 0.05, c, sd < 3500 ? 32 : 12);
        }
    }
}

/* A map weapon's beam (mods/map_weapons.c: the radar's pink laser): light from the dish to the car it struck, a white-pink
 * core in a wide pink glow, fading out over its time */
static void wm_weapon_beams(const WmView *v)
{
    double interp_redraw_t(void);
    pad_pieces = 300;
    for (int k = 0; k < MOD_ARENA_WEAPONS; k++) {
        int32_t from[3], to[3];
        int left, total;
        if (!map_weapons_beam(k, from, to, &left, &total)) continue;
        double f = (left - (interp_redraw_t() - 1) * 2) / total; /* (between the steps too) */
        f = f < 0 ? 0 : f > 1 ? 1 : f;
        const double a[3] = {from[0], from[1], from[2]}, b[3] = {to[0], to[1], to[2]};
        const double len = sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
        const int cuts = len < 600 ? 1 : len > 12000 ? 20 : (int)(len / 600); /* (pieces, each sorted at its own depth) */
        static const struct { double wide; int r, g, b; } layer[3] = {{220, 150, 20, 110}, {90, 255, 60, 200}, {30, 255, 210, 255}};
        for (int l = 0; l < 3; l++) {
            int c[3];
            pad_color(c, layer[l].r, layer[l].g, layer[l].b, l == 2 ? f : f * f);
            const double wide = layer[l].wide * (0.4 + 0.6 * f);
            for (int i = 0; i < cuts; i++) {
                double p0[3], p1[3];
                for (int e = 0; e < 3; e++) p0[e] = a[e] + (b[e] - a[e]) * i / cuts, p1[e] = a[e] + (b[e] - a[e]) * (i + 1) / cuts;
                pad_streak(v, p0, p1, wide, c);
            }
        }
    }
}

static void wm_belts(const WmView *v)
{
    double interp_redraw_t(void);
    const MaBelt *p;
    int n = mod_arena_belts(&p);
    if (!n) return;
    belt_texture();
    const double T = ((double)vp_gv() + (interp_redraw_t() - 1) * 2) / 60; /* seconds */
    pad_pieces = 2400;
    for (int k = 0; k < n; k++, p++) {
        if (!p->look) continue;
        int32_t ix, iy;
        conveyor_way(p->heading, &ix, &iy);
        const double ux = ix / 4096.0, uy = iy / 4096.0, L = p->length / 2.0, W = p->width / 2.0;
        const double dx = p->at[0] + v->eye[0], dy = p->at[1] + v->eye[1], dz = p->at[2] + v->eye[2];
        const double dist = sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > 12000 + L) continue;
        const double z = p->at[2] + 3.0, rep = p->width * belt_aspect, run = fmod(T * p->speed, rep);
        /* small pieces near the camera (a texture bends across a big one: the game's texturing is flat), bigger far off */
        const double size = dist < 2500 + L ? 50 : dist < 6000 + L ? 120 : 300;
        int across = (int)(p->width / size) + 1;
        if (across > 8) across = 8;
        /* along, from the back end: pieces split where the texture repeats */
        for (double s0 = -L; s0 < L - 0.5;) {
            /* (nearer the camera, smaller still) */
            const double mx = p->at[0] + ux * s0 + v->eye[0], my = p->at[1] + uy * s0 + v->eye[1];
            const double here = sqrt(mx * mx + my * my + dz * dz), step = here < 1200 ? 40 : here < 3000 ? 90 : size * 1.5;
            const double q0 = (s0 - run) / rep, tile = floor(q0);
            double s1 = (tile + 1) * rep + run;
            if (s1 > s0 + step) s1 = s0 + step;
            if (s1 > L) s1 = L;
            const double f0 = q0 - tile, f1 = (s1 - run) / rep - tile;
            const int v0 = BELT_V + BELT_VH - 1 - (int)lround(f0 * (BELT_VH - 1)), v1 = BELT_V + BELT_VH - 1 - (int)lround(f1 * (BELT_VH - 1));
            for (int a = 0; a < across; a++) {
                const double c0 = -W + 2 * W * a / across, c1 = -W + 2 * W * (a + 1) / across; /* (left to right) */
                const int u0 = BELT_U + (int)lround((double)a / across * (BELT_UW - 1)), u1 = BELT_U + (int)lround((double)(a + 1) / across * (BELT_UW - 1));
                const double pt[4][3] = {{p->at[0] + ux * s1 + uy * c0, p->at[1] + uy * s1 - ux * c0, z},
                                         {p->at[0] + ux * s1 + uy * c1, p->at[1] + uy * s1 - ux * c1, z},
                                         {p->at[0] + ux * s0 + uy * c0, p->at[1] + uy * s0 - ux * c0, z},
                                         {p->at[0] + ux * s0 + uy * c1, p->at[1] + uy * s0 - ux * c1, z}};
                const int uv[4][2] = {{u0, v1}, {u1, v1}, {u0, v0}, {u1, v0}};
                belt_quad(v, pt, uv, ((int)tile & 1) ? 60 : 85);
            }
            s0 = s1;
        }
    }
}

/* A mod arena's colored lights (arena.ini lightN): light added onto what's behind it, brightest in the middle, fading
 * to nothing at its edge (shaded triangles, blended by adding). A glow: a disc facing the camera, sorted just in front
 * of its place. A pool: a disc lying flat at its height (on the ground), its rim's points each where they are, sorted
 * at its middle's depth. Far ones faded out, farther still not drawn. */
static void light_tri(const float x[3], const float y[3], const float w[3], const int c[3][3])
{
    for (int i = 0; i < 3; i++) if (wm_far(x[i], y[i])) return;
    if (pad_pieces <= 0) return;
    uint32_t cur = mem_r32(&M.cpu, wm_rec + 8), end = mem_r32(&M.cpu, wm_rec + 0xC);
    if (cur + 28 + 8 + 4096 > end) return;
    pad_pieces--;
    mem_w32(&M.cpu, wm_rec + 8, cur + 28);
    uint32_t slot = mem_r32(&M.cpu, wm_rec) + 4u * (uint32_t)wm_otz, link = mem_r32(&M.cpu, slot);
    mem_w32(&M.cpu, cur, (6u << 24) | (link & 0xFFFFFF)); /* addPrim */
    mem_w32(&M.cpu, slot, (link & 0xFF000000u) | (cur & 0xFFFFFF));
    for (uint32_t i = 0; i < 3; i++) {
        mem_w32(&M.cpu, cur + 4 + 8 * i, (i ? 0 : 0x32u << 24) | wm_rgb(c[i])); /* (a shaded triangle, blended) */
        wm_vertex(cur + 8 + 8 * i, x[i], y[i], w[i]);
    }
    cur = mem_r32(&M.cpu, wm_rec + 8); /* its blending (added), drawn before it */
    mem_w32(&M.cpu, wm_rec + 8, cur + 8);
    link = mem_r32(&M.cpu, slot);
    mem_w32(&M.cpu, cur, (1u << 24) | (link & 0xFFFFFF));
    mem_w32(&M.cpu, cur + 4, 0xE1000000u | 0x200u | (1u << 5));
    mem_w32(&M.cpu, slot, (link & 0xFF000000u) | (cur & 0xFFFFFF));
}
static void wm_lights(const WmView *v)
{
    const MaLight *p;
    int n = mod_arena_lights(&p);
    if (!n) return;
    pad_pieces = 900;
    for (int k = 0; k < n; k++, p++) {
        if (!p->size) continue;
        const double at[3] = {(double)p->at[0], (double)p->at[1], (double)p->at[2]};
        const double dx = at[0] + v->eye[0], dy = at[1] + v->eye[1], dz = at[2] + v->eye[2];
        const double dist = sqrt(dx * dx + dy * dy + dz * dz), reach = 14000 + p->size;
        if (dist > reach) continue;
        const double fade = dist < reach - 4000 ? 1 : (reach - dist) / 4000;
        int mid[3], rim[3] = {0, 0, 0};
        pad_color(mid, p->rgb[0], p->rgb[1], p->rgb[2], fade);
        const int cuts = dist < 3000 + p->size ? 20 : 12;
        double cx, cy, cd;
        if (!p->pool) {
            if (!wm_project(v, at[0], at[1], at[2], &cx, &cy, &cd) || cd < 32) continue;
            const double r = p->size * v->hy / cd;
            if (r < 0.5) continue;
            int z = wm_otz_of(cd - p->size * 0.5 > 16 ? cd - p->size * 0.5 : 16);
            wm_otz = z < 1 ? 1 : z;
            for (int i = 0; i < cuts; i++) {
                const double a0 = 6.283185307179586 * i / cuts, a1 = 6.283185307179586 * (i + 1) / cuts;
                const float x[3] = {(float)cx, (float)(cx + r * cos(a0) * sq), (float)(cx + r * cos(a1) * sq)};
                const float y[3] = {(float)cy, (float)(cy + r * sin(a0)), (float)(cy + r * sin(a1))};
                const float w[3] = {(float)cd, (float)cd, (float)cd};
                const int c[3][3] = {{mid[0], mid[1], mid[2]}, {0, 0, 0}, {0, 0, 0}};
                light_tri(x, y, w, c);
            }
            continue;
        }
        if (!wm_project(v, at[0], at[1], at[2] + 4, &cx, &cy, &cd)) continue;
        int z = wm_otz_of(cd);
        wm_otz = z - z / 16 < 1 ? 1 : z - z / 16;
        double px[21], py[21], pd[21];
        int in[21];
        for (int i = 0; i <= cuts; i++) {
            const double a = 6.283185307179586 * i / cuts;
            in[i] = wm_project(v, at[0] + p->size * cos(a), at[1] + p->size * sin(a), at[2] + 4, &px[i], &py[i], &pd[i]);
        }
        for (int i = 0; i < cuts; i++) {
            if (!in[i] || !in[i + 1]) continue;
            const float x[3] = {(float)cx, (float)px[i], (float)px[i + 1]}, y[3] = {(float)cy, (float)py[i], (float)py[i + 1]};
            const float w[3] = {(float)cd, (float)pd[i], (float)pd[i + 1]};
            const int c[3][3] = {{mid[0], mid[1], mid[2]}, {rim[0], rim[1], rim[2]}, {rim[0], rim[1], rim[2]}};
            light_tri(x, y, w, c);
        }
    }
}

/* four.c, after a view's world is built (renderScene; not a mirror's): the hill's box into its order table */
float hudlay_wk(void);
void hudstyle_world_marks(int view, uint32_t rec)
{
    WmView v;
    if (!rec || !wm_view(view, &v)) return;
    float k = (float)(v.cx * 2 / 320.0 < v.cy * 2 / 240.0 ? v.cx * 2 / 320.0 : v.cy * 2 / 240.0);
    sq = 1 / hudlay_wk();
    wm_rec = rec;
    wm_hill(&v, k);
    wm_pads(&v);
    wm_teles(&v);
    wm_belts(&v);
    wm_cranes(&v, humans_view_human(view));
    wm_transports(&v);
    wm_lights(&v);
    wm_weapon_beams(&v);
    hudstyle_podium(&v);
    wm_rec = 0;
    sq = 1;
}

/* The marks between steps (Frame rate 60 and Uncapped, vplus/interp.c): a step's frame is shown a step after it is
 * drawn (the PS1's two buffers), the in-between frames at once. Projected from the redraw's own car places, the marks
 * ran a step ahead of the step frames around them and jumped back at each one (the user's stuttering names, health
 * bars and lock-on circle). So each step frame keeps where it put every mark, and an in-between frame puts it between
 * the step frame on screen (the one before) and the next (the one just drawn), as far as the redraw is between them. */
enum { MARK_KINDS = 3, MARK_SLOTS_MAX = 64 }; /* (kinds: 0 the marker's top, 1 the lock circle's middle, 2 Hunted's) */
typedef struct { double x, y, d; unsigned gen; int in; } MarkPlace;
static MarkPlace mark_at[4][MARK_SLOTS_MAX][MARK_KINDS][2]; /* (by the step's parity) */
static unsigned mark_gen[4];
static int mark_project(const WmView *v, int player, int slot, int kind, double x, double y, double z, double *sx, double *sy,
                        double *d)
{
    double interp_redraw_t(void); /* vplus/interp.c (1 between frames: a step's own) */
    int interp_redrawing(void);
    if (slot < 0 || slot >= MARK_SLOTS_MAX || kind < 0 || kind >= MARK_KINDS) return wm_project(v, x, y, z, sx, sy, d);
    unsigned g = mark_gen[player];
    if (!interp_redrawing()) { /* a step's frame: projected and kept */
        MarkPlace *m = &mark_at[player][slot][kind][g & 1];
        m->in = wm_project(v, x, y, z, &m->x, &m->y, &m->d);
        m->gen = g;
        *sx = m->x, *sy = m->y, *d = m->d;
        return m->in;
    }
    const MarkPlace *b = &mark_at[player][slot][kind][g & 1], *a = &mark_at[player][slot][kind][(g + 1) & 1];
    if (g < 2 || b->gen != g || a->gen != g - 1 || !a->in || !b->in) return wm_project(v, x, y, z, sx, sy, d); /* (new: as it is) */
    double t = interp_redraw_t();
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    *sx = a->x + (b->x - a->x) * t, *sy = a->y + (b->y - a->y) * t, *d = a->d + (b->d - a->d) * t;
    return 1;
}

#define MARK_DETAIL_NEAR 8000.0 /* (world units from the camera: fighting range; the lock-on reaches 8000) */
/* a hit's number's color by its weapon (feat_hooks.c's attacks: none, machine gun, fire, homing, power, napalm, freeze,
 * remote, mine, ricochet, lightning, ram, special, other; then a burn's tick) */
static void damage_rgb(int attack, int c[3])
{
    /* (the user's: machine gun gray, mine charcoal, burning as napalm; ricochet white; lightning its bolts' gold,
     * weaponArcsDraw's) */
    static const int rgb[15][3] = {{255, 255, 255}, {175, 175, 175}, {255, 140, 30}, {200, 100, 255}, {255, 50, 50},
                                   {255, 190, 40},  {130, 210, 255}, {90, 230, 90},  {80, 80, 85},    {255, 255, 255},
                                   {255, 200, 50},  {220, 220, 220}, {70, 150, 255}, {255, 255, 255}, {255, 190, 40}};
    int a = attack >= 0 && attack < 15 ? attack : 0;
    c[0] = rgb[a][0], c[1] = rgb[a][1], c[2] = rgb[a][2];
}
/* Damage numbers (Boxes's TM2012 idea, the user's 2026-12-27): each of this view's player's hits, its damage over the
 * car hit for a second, rising, in its weapon's color; hits close together side by side (world_marks.c keeps them) */
static void damage_numbers(int player, const WmView *v, float view_k)
{
    static long long test_at = -2; /* tests: TM2PC_TEST_DAMAGE=V, from VBlank V view 0's player hits the nearest car: a
                                    * weapon each half second, then machine gun hits (each drawn, the message adding up) */
    static int test_view;  /* (V:N: view N's player) */
    if (test_at == -2) {
        const char *e = getenv("TM2PC_TEST_DAMAGE");
        test_at = e ? atoll(e) : -1;
        test_view = e && strchr(e, ':') ? atoi(strchr(e, ':') + 1) & 3 : 0;
    }
    if (test_at >= 0 && player == test_view && M.vblanks >= (uint64_t)test_at && M.vblanks < (uint64_t)test_at + 600) {
        static uint64_t last;
        uint64_t t = M.vblanks - (uint64_t)test_at;
        int step = t < 300 ? 30 : 6;
        if (M.vblanks / step != last / step) {
            WmCar cars[24];
            int n = vp_mark_cars(cars, 24), mine = -1, best = -1;
            double bd = 1e18;
            for (int i = 0; i < n; i++) if (cars[i].human == humans_view_human(player)) mine = i;
            for (int i = 0; mine >= 0 && i < n; i++) { /* (the nearest one in view) */
                double sx, sy, dep;
                if (i == mine || !wm_project(v, cars[i].x, cars[i].y, cars[i].z, &sx, &sy, &dep) || sx < 0 || sx > v->cx * 2 ||
                    sy < 0 || sy > v->cy * 2)
                    continue;
                if (dep < bd) { bd = dep; best = i; }
            }
            void vp_damage_message(int attacker_slot, int attack, int amount, int car);
            static const int weapons[10] = {2, 3, 4, 5, 6, 7, 9, 10, 11, 12};
            int a = t < 300 ? weapons[(t / 30) % 10] : 1, amount = t < 300 ? 8 + (int)(t / 30) * 3 : 2;
            static int mixed = -1; /* (TM2PC_TEST_DAMAGE_MIXED=1: the gun and the flamethrower at once, a power missile among them) */
            if (mixed < 0) mixed = getenv("TM2PC_TEST_DAMAGE_MIXED") != NULL;
            if (mixed) a = t < 300 ? ((t / 30) == 5 ? 4 : (t / 30) & 1 ? 1 : 12) : ((t / 6) % 25 == 0 ? 4 : (t / 6) & 1 ? 1 : 12), amount = a == 4 ? 15 : 1;
            static int test_car = -2; /* (TM2PC_TEST_DAMAGE_CAR=N: the special's car, 100 damage) */
            if (test_car == -2) test_car = getenv("TM2PC_TEST_DAMAGE_CAR") ? atoi(getenv("TM2PC_TEST_DAMAGE_CAR")) : -1;
            if (a == 12 && test_car >= 0) amount = 100;
            if (best >= 0) { wm_note_damage(cars[mine].slot, cars[best].slot, a, amount); vp_damage_message(cars[mine].slot, a, amount, a == 12 ? (test_car >= 0 ? test_car : mixed ? 5 : 4) : -1); }
        }
        last = M.vblanks;
    }
    if (settings_video.hud_no_damage_numbers) return;
    const WmDamage *d;
    int nd = wm_damage_list(&d), me = humans_view_human(player), any = 0;
    for (int j = 0; j < nd && !any; j++) any = d[j].amount && d[j].human == me && M.vblanks - d[j].at < 60;
    if (!any) return;
    WmCar cars[24];
    int n = vp_mark_cars(cars, 24);
    for (int i = 0; i < n; i++) wm_drawn_place(player, &cars[i]);
    wm_flush();
    for (int j = 0; j < nd; j++) {
        uint64_t age = M.vblanks - d[j].at;
        if (!d[j].amount || d[j].human != me || age >= 60) continue;
        int i = 0;
        while (i < n && cars[i].slot != d[j].victim) i++;
        if (i == n) continue; /* (gone: a wreck taken away) */
        /* in the world (the user's 2026-12-27): at the car, its size the perspective's (as a sign 55 units high there:
         * nearer bigger, farther smaller), bigger for a bigger hit; rising a little as it goes */
        double hx = 0, hy = 0, dd = 0;
        if (!wm_project(v, cars[i].x, cars[i].y, cars[i].z + WM_UP * 12, &hx, &hy, &dd) || dd > 20000) continue; /* (a little
                                                     * above the car, beside it: the user's, not over it) */
        if (hx < -40 || hx > v->cx * 2 + 40 || hy < -40 || hy > v->cy * 2 + 40) continue;
        float px = (float)(150.0 * v->hy / dd); /* (its height in the view's pixels: as a sign 150 units high there) */
        float k = px / 9.0f; /* (the font's letters: 9 high) */
        int amt = d[j].amount;
        k *= amt < 10 ? 1.0f : amt < 25 ? 1.15f : amt < 50 ? 1.3f : amt < 100 ? 1.45f : 1.6f;
        k = k < 0.8f ? 0.8f : k > 1.6f ? 1.6f : k; /* (readable far off, not a wall up close) */
        k *= 0.6f; /* (Boxes's 2026-12-27: a third to a half smaller) */
        if (age > 45) k *= (float)(60 - age) / 15.0f * 0.4f + 0.6f; /* (the last quarter second: smaller, then gone) */
        static const float lane_x[5] = {1, -1, 1.9f, -1.9f, 2.8f}; /* (right of the car, then left, farther out) */
        float x = (float)hx + lane_x[d[j].lane % 5] * (px * 0.15f + k * 7.0f) * sq, y = (float)hy - (float)age * 0.35f * k;
        (void)view_k;
        char t[12];
        snprintf(t, sizeof t, "%d", d[j].amount);
        int c[3];
        damage_rgb(d[j].attack, c);
        if (test_at >= 0 && age == 0) /* (tests: where it is drawn) */
            fprintf(stderr, "damage number: view %d slot %d at %.0f %.0f (view %.0f x %.0f) k %.2f depth %.0f hy %.0f\n", player, d[j].victim, x, y,
                    v->cx * 2, v->cy * 2, k, dd, v->hy);
        wm_name(t, x, y, k, c);
    }
}
void hudstyle_marks(int player, int vw, int vh)
{
    if (player < 0 || player > 3) return;
    WmView v;
    if (!wm_view(player, &v)) return;
    int interp_redrawing(void);
    if (!interp_redrawing()) mark_gen[player]++; /* (a step's frame: its marks the newest kept) */
    int markers = settings_video.hud_markers, health = !settings_video.hud_no_marker_health;
    int names = settings_video.hud_marker_names % 3, reticle = settings_video.hud_reticle; /* names: 0 players, 1 all, 2 off */
    float wk = hudlay_wk(), view_k = vw / 320.0f < vh / 240.0f ? vw / 320.0f : vh / 240.0f;
    sq = 1 / wk;
    hudstyle_raw = 1;
    wm_begin();
    mode(0, 0);
    { /* Hunted: a diamond over each target, its team's color, its edge pulsing (the markers' place, a little higher) */
        WmCar cars[24];
        int n = vp_mark_cars(cars, 24);
        for (int i = 0; i < n; i++) {
            WmCar *car = &cars[i];
            if (!car->target || car->human == humans_view_human(player)) continue; /* (online: the view's human) */
            wm_drawn_place(player, car);
            double hx = 0, hy = 0, d = 0;
            if (!mark_project(&v, player, car->slot, 2, car->x, car->y, car->z + WM_UP * 30, &hx, &hy, &d) || d > 20000) continue;
            if (hx < -40 || hx > v.cx * 2 + 40 || hy < -40 || hy > v.cy * 2 + 40) continue;
            float s = (float)(v.hx * 9.0 / d);
            s = s < 3.5f ? 3.5f : s > 9.0f ? 9.0f : s;
            s *= view_k < 0.5f ? 0.5f : view_k;
            float cx = (float)hx, cy = (float)hy - (markers ? s * 3.2f + 10 : 4) - s * 1.6f; /* (over the marker and its bar) */
            int phase = (int)(vp_gv() % 40), lit = phase < 20 ? phase : 40 - phase; /* (0..20..0: two-thirds of a second) */
            float o = s * 1.6f + 1.2f, in = s * 1.6f;
            const int dark[3] = {10, 10, 10};
            int col[3];
            for (int j = 0; j < 3; j++) col[j] = car->target_rgb[j] + (255 - car->target_rgb[j]) * lit / 40; /* (brighter, and back) */
            float ox[4] = {cx, cx + o * sq * 0.75f, cx - o * sq * 0.75f, cx}, oy[4] = {cy - o, cy, cy, cy + o};
            float ix[4] = {cx, cx + in * sq * 0.75f, cx - in * sq * 0.75f, cx}, iy[4] = {cy - in, cy, cy, cy + in};
            wm_quad(ox, oy, dark, 0);
            /* a cut stone: four facets lit from the top left (the color's own on the top right), so it reads as metal or
             * a gem, not a flat sign (the Juggernaut's platinum, a team's color) */
            static const int shade[4] = {130, 100, 78, 60}; /* (percent: top left, top right, bottom left, bottom right) */
            for (int f = 0; f < 4; f++) {
                int fc[3];
                for (int j = 0; j < 3; j++) {
                    int v2 = shade[f] > 100 ? col[j] + (255 - col[j]) * (shade[f] - 100) / 50 : col[j] * shade[f] / 100;
                    fc[j] = v2 > 255 ? 255 : v2;
                }
                int top = f < 2, left = f == 0 || f == 2; /* (the facet between the middle, a side point and the top or bottom) */
                wm_tri(cx, cy, left ? ix[2] : ix[1], cy, cx, top ? iy[0] : iy[3], fc);
            }
        }
        wm_flush();
    }
    if (markers || reticle) {
        int vp_teams_for_config(uint8_t human[16], uint8_t ai[16]); /* vplus/fixes.c: a team game's teams (0: none) */
        uint8_t th[16], ta[16];
        int team_game = vp_teams_for_config(th, ta) != 0; /* (it returns 1 for a team game: the red lock triangle off then) */
        WmCar cars[24];
        int n = vp_mark_cars(cars, 24), lock = wm_lock_slot(player);
        for (int i = 0; i < n; i++) wm_drawn_place(player, &cars[i]);
        int mine = -1; /* the view's own car's slot (its hits) */
        for (int i = 0; i < n; i++) if (cars[i].human >= 0 && cars[i].human == humans_view_human(player)) mine = cars[i].slot;
        int watched = -1; /* spectating: the car the camera follows (the nearest to it), as one's own */
        if (vp_watch_hud(player)) {
            double best = 700.0 * 700.0;
            for (int i = 0; i < n; i++) {
                double dx = cars[i].x + v.eye[0], dy = cars[i].y + v.eye[1], dz = cars[i].z + v.eye[2], dd = dx * dx + dy * dy + dz * dz;
                if (dd < best) { best = dd; watched = i; }
            }
        }
        for (int i = 0; i < n; i++) {
            const WmCar *car = &cars[i];
            if (car->human == humans_view_human(player) || i == watched || car->ghost) continue; /* (online: the view's human) */
            double hx = 0, hy = 0, d = 0, bx = 0, by = 0, bd = 0;
            int in = mark_project(&v, player, car->slot, 0, car->x, car->y, car->z + WM_UP * 30, &hx, &hy, &d);
            if (!in || d > (vp_draw_distance() == 2 ? 33000 : vp_draw_distance() ? 17000 : 9000)) continue;
            /* (as far as the cars are drawn: Far 16,000, Farthest 32,000; the user's target circle missing on Antarctica) */
            if (hx < -40 || hx > v.cx * 2 + 40 || hy < -40 || hy > v.cy * 2 + 40) continue;
            float s = (float)(v.hx * 7.0 / d); /* the triangle's half width (as 7 units at the focal distance) */
            s = s < 2.2f ? 2.2f : s > 7.5f ? 7.5f : s;
            s *= view_k < 0.5f ? 0.5f : view_k;
            int locked = car->slot == lock;
            if (locked && getenv("TM2PC_MARKS_DEBUG")) { /* tests: the locked car's mark, frame by frame */
                int interp_redrawing(void);
                uint32_t car_slot_object(int slot);
                uint32_t o = car_slot_object(car->slot);
                fprintf(stderr, "marks: %llu %s slot %d object %08X (at %d %d %d) car %.0f %.0f %.0f eye %d %d %d -> %.1f %.1f\n",
                        (unsigned long long)M.vblanks, interp_redrawing() ? "redraw" : "step", car->slot, o,
                        o ? (int32_t)mem_r32(&M.cpu, o + 0xA8) : 0, o ? (int32_t)mem_r32(&M.cpu, o + 0xAC) : 0,
                        o ? (int32_t)mem_r32(&M.cpu, o + 0xB0) : 0, car->x, car->y, car->z, v.eye[0], v.eye[1], v.eye[2], hx, hy);
            }
            const int red[3] = {255, 30, 30}, col[3] = {car->rgb[0], car->rgb[1], car->rgb[2]}, dark[3] = {10, 10, 10};
            if (reticle && locked && mark_project(&v, player, car->slot, 1, car->x, car->y, car->z - WM_UP * 4, &bx, &by, &bd)) {
                /* TM2012's lock: a circle of four arcs, gaps at the top, bottom and sides */
                float r = (float)(v.hx * 62.0 / bd), t = r * 0.07f;
                r = r < 7 ? 7 : r > 70 ? 70 : r;
                t = t < 0.6f ? 0.6f : t > 2.0f ? 2.0f : t;
                for (int q = 0; q < 4; q++) {
                    const int pieces = 8;
                    float a0 = (float)(q * 1.5707963 + 0.28), a1 = (float)((q + 1) * 1.5707963 - 0.28), px = 0, py = 0;
                    for (int k = 0; k <= pieces; k++) {
                        float a = a0 + (a1 - a0) * k / pieces, x = (float)bx + cosf(a) * r * sq, y = (float)by + sinf(a) * r;
                        if (k) wm_line(px, py, x, y, t, red);
                        px = x, py = y;
                    }
                }
            }
            if (!markers) continue;
            float tx = (float)hx, ty = (float)hy - 2; /* the triangle: its point down, over the car */
            float ts = s * 0.9f; /* (the triangle a little smaller than the bar's measure) */
            float top;
            if (settings_video.hud_team_smile && vp_mark_teammate(humans_view_human(player), car->slot, car->human)) {
                /* Teammate smiley (Head-On's): dark eyes and smile where the triangle was; the face in the team's color in a
                 * team game, else (co-op, Survival) the player's own as car select's: red, blue, green, yellow (the user's) */
                static const int player_face[4][3] = {{228, 24, 36}, {50, 110, 235}, {50, 190, 70}, {238, 190, 60}};
                int face[3] = {col[0], col[1], col[2]};
                if (!team_game && car->human >= 0) memcpy(face, player_face[car->human % 4], sizeof face);
                float r = ts * 1.2f < 3.6f ? 3.6f : ts * 1.2f, cx = tx, cy = ty - r;
                const int segs = 16;
                for (int k = 0; k < segs; k++) {
                    float a0 = (float)(k * 6.2831853 / segs), a1 = (float)((k + 1) * 6.2831853 / segs);
                    wm_tri(cx, cy, cx + cosf(a0) * (r + 0.8f) * sq, cy + sinf(a0) * (r + 0.8f),
                           cx + cosf(a1) * (r + 0.8f) * sq, cy + sinf(a1) * (r + 0.8f), dark);
                }
                for (int k = 0; k < segs; k++) {
                    float a0 = (float)(k * 6.2831853 / segs), a1 = (float)((k + 1) * 6.2831853 / segs);
                    wm_tri(cx, cy, cx + cosf(a0) * r * sq, cy + sinf(a0) * r, cx + cosf(a1) * r * sq, cy + sinf(a1) * r, face);
                }
                float ew = r * 0.09f, eh = r * 0.3f;
                wm_rect(cx - r * 0.32f * sq - ew * sq, cy - r * 0.48f, ew * 2 * sq, eh, dark, 0);
                wm_rect(cx + r * 0.32f * sq - ew * sq, cy - r * 0.48f, ew * 2 * sq, eh, dark, 0);
                float lt = r * 0.055f, px = 0, py = 0;
                for (int k = 0; k <= 8; k++) { /* the smile: the lower part of a circle */
                    float a = (float)(0.5 + (3.1415927 - 1.0) * k / 8);
                    float x = cx + cosf(a) * r * 0.6f * sq, y = cy - r * 0.05f + sinf(a) * r * 0.55f;
                    if (k) wm_line(px, py, x, y, lt, dark);
                    px = x, py = y;
                }
                top = cy - r - 2.8f;
            } else {
                wm_tri(tx - (ts + 0.6f) * sq, ty - ts * 1.4f - 0.4f, tx + (ts + 0.6f) * sq, ty - ts * 1.4f - 0.4f, tx, ty + 0.9f, dark);
                /* (a team game: never red when locked on, the team's color only: red read as the red team, the user's; the
                 * lock-on reticle still shows the target) */
                wm_tri(tx - ts * sq, ty - ts * 1.4f, tx + ts * sq, ty - ts * 1.4f, tx, ty, locked && !team_game ? red : col);
                top = ty - ts * 1.4f - 2;
            }
            /* the name and the health only for a car in fighting range, one this player hit in the last 4 seconds, or the
             * one their missiles lock on (as Black's and TM2012's): the triangles alone farther off, the view uncluttered
             * (Gibbers', 2026-12-06: names, triangles and bars all over the arena online) */
            int close = d < MARK_DETAIL_NEAR || locked || wm_hit_lately(mine, car->slot, 240);
            if (health && close && car->max_hp > 0) {
                int pct = car->hp * 100 / car->max_hp, hc[6];
                pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
                health_rgb(pct, hc);
                float bw = s * 5.0f, bh = s * 0.56f < 1 ? 1 : s * 0.56f;
                const int back[3] = {0, 0, 0}, fill[3] = {hc[3], hc[4], hc[5]};
                wm_rect(tx - (bw / 2 + 1) * sq, top - bh - 1, (bw + 2) * sq, bh + 2, back, 1);
                wm_rect(tx - bw / 2 * sq, top - bh, bw * pct / 100 * sq, bh, fill, 0);
                top -= bh + 3;
            }
            if (close && names < 2 && (names == 1 || car->human >= 0)) {
                wm_flush();
                const int white[3] = {255, 255, 255};
                wm_name(car->name, tx, top, s / 10.0f < 0.35f ? 0.35f : s / 10.0f, white);
            }
        }
        wm_flush();
    }
    damage_numbers(player, &v, view_k);
    { /* a crane's driver: its controls (here in the HUD's pass, each view in its own place; mods/crane.c) */
        int k = crane_driver(HUMAN_REC(humans_view_human(player)));
        int32_t mag[3], tip[3], hang[3];
        int yaw, driver, has_magnet;
        if (k >= 0 && crane_draw(k, mag, tip, hang, &yaw, &driver, &has_magnet)) {
            static const int gold[3] = {255, 230, 120};
            const float k2 = (float)(v.cx * 2 / 320.0 < v.cy * 2 / 240.0 ? v.cx * 2 / 320.0 : v.cy * 2 / 240.0);
            wm_name(has_magnet & 2 ? "FIRE DROP  TURBO LEAVE" : "FIRE GRAB  TURBO LEAVE", (float)v.cx * sq, (float)(v.cy * 1.55), k2 * 0.6f / view_k, gold);
        }
    }
    hudstyle_raw = 0;
    sq = 1;
}
