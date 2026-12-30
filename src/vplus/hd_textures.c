/* The PC version's sharper battle textures (docs/FIRST_RUN_SETUP.md): ui/hd_arena.bin (the first-time setup's, from
 * the player's PC version: tools/art/hd_picks.txt) holds, for each chosen PS1 arena texture, its CRC-32 and the PC's
 * picture of it at twice the size. When the arena's pack is parsed (bitmapParseContainer(0x80019C40, 0)), each of its
 * TIMs found there is drawn with the PC picture's colors (Psyz_VideoSetTextureColorsHD, PSY-Z patch 19): the texel is
 * still the PS1's (see-through, semi-transparency, edges), only its color sharper.
 *
 * Nothing is taken on trust: a texture is replaced only once VRAM holds its pixels and its palette where its TIM says,
 * and when anything writes over either later (an animation, a scroll, another screen's pictures, a network state),
 * they are checked again: changed, the PS1's texture is drawn as it is. Settings: Video, Textures (settings_video.
 * textures: 0 the sharpest, 1 the PlayStation's only). Display only: the game is the same on every machine.
 *
 * The same way, Vanilla Plus's Heart health pickups (VP_HEALTH_HEART, off by default; Gibbers's picture,
 * art/health_heart.png, as the later releases' heart): the health box's texture, found by its pixels (every arena's
 * pack has it, each where its VRAM has room), drawn with the heart's colors, whatever Textures is. Only full health's:
 * its model is a copy whose primitives' CLUT has bit 15 set (vplus/fixes.c heart_model_build; PSY-Z patch 34 masks the
 * bit), and the heart's slot is keyed on that CLUT; the one third health pickups keep the cross (the user's 2026-12-06).
 *
 * Texture packs (mods/textures, docs/MODDING.md 8.3) the same way, before the PC version's and whatever Textures is: a pack's
 * picture is named by its texture's key, the CRC-32 of its palette and pixels (no VRAM place: the same texture in several
 * arenas is one picture). The texel stays the PS1's, so a pack can't make a wall see-through (the user's 2026-12-20). To
 * make one: with a folder mods/textures/_EXPORT there, each arena that loads writes its textures into it, so named.
 *
 * The cars' textures the same way (bitmapParseContainer(0x80019C40, n), n = 1..: each car's): a picture from the car's own
 * skin or character mod (its folder's hd_<key>.bmp, so it travels with the skin online), else from a texture pack. A car's
 * texture is found where its upload put it (vramPlaceTexture places it, in the car's own texture bank with the decomp's
 * TEXTURE_BANKS: PSY-Z patch 40 matches a slot's bank). A team car's repainted body keeps the PS1's colors (its palette
 * moves), and a fade (invisibility) shows the PS1's while it runs, the picture again once the palette is back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psyz/video.h>
#include "runtime/runtime.h"
#include "runtime/gpu_backend.h"
#include "settings.h"
#include "vplus/vplus.h"
#include "ui/draw.h"
#include "mods/mods.h"
#include "mods/mod_arena.h"
#include <SDL3/SDL.h>

uint32_t hd_crc32(const uint8_t *p, size_t n); /* assets/uibuild.c */
const char *ui_folder(void);

enum { FIRST_SLOT = 16, SLOTS = 1008, MAX_PICS = 512 }; /* (an arena has 232 to 382 textures) */

typedef struct { uint32_t crc; int w, h; uint8_t *rgba; } Pic;
static Pic pics[MAX_PICS];
static int npics = -1; /* (-1: the file not read yet) */

typedef struct {
    int on;                      /* registered (and its VRAM as it was) */
    int x, y, w16, h;            /* its pixels in VRAM (16-bit units) */
    int cx, cy, cw, ch;          /* its palette (cw 0: none) */
    uint32_t pix_crc, clut_crc;  /* their VRAM contents */
    int page_x, page_y, clut, u0, v0, u1, v1;
    const Pic *pic;
    int pack;                    /* a texture pack's (its picture freed with the slot) */
    int bank;                    /* a car's: its texture bank (0 the VRAM) */
    int car;                     /* a car's (n of its load, 1..): seen again when the palette is back */
} Slot;
static Slot slots[SLOTS];
static Pic pack_pics[SLOTS]; /* (the arena's from texture packs) */
static int npack;
static Pic heart;            /* (rgba NULL: art/health_heart.png not there) */
static int heart_read;
enum { HEART_PIX_CRC = 0x1BCE21ED }; /* the health box's TIM's pixels (32x64, 4 bits; its palette each arena's own) */
static void heart_load(void) /* Gibbers's 35x64 picture, to the box's 32x64 at twice the size (as the PC's pictures) */
{
    heart_read = 1;
    const char *base = SDL_GetBasePath();
    char path[1024];
    snprintf(path, sizeof path, "%sart/health_heart.png", base ? base : "");
    Image im = image_load_bmp(path);
    if (!im.px || im.w < 8 || im.h < 8) { image_free(&im); return; }
    heart.w = 64, heart.h = 128;
    heart.rgba = malloc(64 * 128 * 4);
    if (heart.rgba)
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 64; x++) {
                /* the box's face is the texture's rows 15-48, turned a quarter on the box (the cross the same either
                 * way): the picture turned to stand upright there */
                int sy = y * im.h / 128, sx = x * im.w / 64;
                if (y >= 30 && y < 98) sy = (15 + (63 - x) * 34 / 64) * im.h / 64, sx = (y - 30) * im.w / 68;
                const uint8_t *q = im.px + 3 * ((size_t)sy * im.w + (size_t)sx);
                uint8_t *o = heart.rgba + 4 * (y * 64 + x);
                o[0] = q[0], o[1] = q[1], o[2] = q[2], o[3] = 255; /* (see-through where the PS1's texel is) */
            }
    image_free(&im);
}
static int nslots, shown; /* (shown: the renderer has them) */

static void load(void)
{
    npics = 0;
    char path[1200];
    snprintf(path, sizeof path, "%sui/hd_arena.bin", ui_folder());
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint32_t head[3];
    if (fread(head, 4, 3, f) == 3 && head[0] == 0x48324D54u && head[1] == 1)
        for (uint32_t i = 0; i < head[2] && npics < MAX_PICS; i++) {
            Pic *p = &pics[npics];
            uint16_t wh[2];
            if (fread(&p->crc, 4, 1, f) != 1 || fread(wh, 2, 2, f) != 2) break;
            p->w = wh[0], p->h = wh[1];
            p->rgba = malloc((size_t)p->w * p->h * 4);
            if (!p->rgba || fread(p->rgba, 4, (size_t)p->w * p->h, f) != (size_t)p->w * p->h) { free(p->rgba); break; }
            npics++;
        }
    fclose(f);
    if (npics) fprintf(stderr, "hd textures: %d from the PC version\n", npics);
}

static uint32_t bank_crc(int bank, int x, int y, int w, int h)
{
    static uint16_t buf[256 * 256];
    if (!gpu_backend || w <= 0 || h <= 0 || w * h > 256 * 256) return 0;
    if (bank) {
        if (!gpu_backend->download_bank) return 0;
        gpu_backend->download_bank(bank, x, y, w, h, buf);
    } else {
        if (!gpu_backend->download) return 0;
        gpu_backend->download(x, y, w, h, buf);
    }
    return hd_crc32((const uint8_t *)buf, (size_t)w * h * 2);
}
static uint32_t vram_crc(int x, int y, int w, int h) { return bank_crc(0, x, y, w, h); }
static int set_slot(int i) /* slot i's picture to the renderer (0: no room) */
{
    const Slot *s = &slots[i];
    if (s->bank)
        return Psyz_VideoSetTextureColorsHDBank(FIRST_SLOT + i, s->bank, s->page_x, s->page_y, s->clut, s->u0, s->v0, s->u1,
                                                s->v1, s->pic->rgba, s->pic->w, s->pic->h);
    return Psyz_VideoSetTextureColorsHD(FIRST_SLOT + i, s->page_x, s->page_y, s->clut, s->u0, s->v0, s->u1, s->v1, s->pic->rgba,
                                        s->pic->w, s->pic->h);
}

static void show(int on) /* the slots to the renderer, or away (the heart's: by its own switch) */
{
    int none = 0;
    for (int size = 512, less = 4096; less > 32; less = size, size /= 2) /* (the biggest first: no gaps left between them) */
        for (int i = 0; i < nslots; i++) {
            const Slot *s = &slots[i];
            int side = s->pic->w > s->pic->h ? s->pic->w : s->pic->h;
            if (side >= less || (side < size && size > 32)) continue;
            if ((s->pic == &heart ? vp_on(VP_HEALTH_HEART) : on || s->pack) && s->on)
                none += !set_slot(i);
            else
                Psyz_VideoClearTextureHD(FIRST_SLOT + i);
        }
    if (none) fprintf(stderr, "hd textures: %d not shown (no room)\n", none);
    shown = 1;
}

/* more than the renderer's 12.4 million pixels for them (every texture of an arena at four times its size): the packs'
 * biggest pictures at half their size until they fit (a tenth left for the gaps between them) */
static size_t room_of(const Pic *p) { return (size_t)((p->w + 31) & ~31) * (size_t)((p->h + 31) & ~31); }
static void fit_packs(void)
{
    const size_t most = 11200000;
    size_t all = 0;
    int shrunk = 0;
    for (int i = 0; i < nslots; i++) all += room_of(slots[i].pic);
    while (all > most) {
        Pic *p = NULL;
        for (int i = 0; i < npack; i++) if (!p || room_of(&pack_pics[i]) > room_of(p)) p = &pack_pics[i];
        if (!p || p->w < 64 || p->h < 64) break;
        all -= room_of(p);
        const int w = p->w / 2, h = p->h / 2;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                for (int k = 0; k < 4; k++) {
                    const uint8_t *q = p->rgba + 4 * ((size_t)(2 * y) * p->w + 2 * x) + k;
                    p->rgba[4 * ((size_t)y * w + x) + k] = (uint8_t)((q[0] + q[4] + q[4 * p->w] + q[4 * p->w + 4] + 2) / 4);
                }
        p->w = w, p->h = h, shrunk++;
        all += room_of(p);
    }
    if (getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "texture packs: %u pixels of room for %d pictures\n", (unsigned)all, nslots);
    if (shrunk) fprintf(stderr, "texture packs: %d of the biggest pictures at half their size (not enough room)\n", shrunk);
}

static void clear_all(void)
{
    for (int i = 0; shown && i < nslots; i++) Psyz_VideoClearTextureHD(FIRST_SLOT + i); /* (the heart's and the packs' too) */
    for (int i = 0; i < npack; i++) free(pack_pics[i].rgba);
    nslots = shown = npack = 0;
}

/* a texture pack's picture for a texture (NULL: none): any size to 512 x 512; magenta (see-through where the PS1's texel
 * is) takes its neighbors' color, so the smooth edges have none in them */
static const Pic *pic_file(uint32_t key, const char *path);
static const Pic *pack_pic(uint32_t key)
{
    char name[16], path[700];
    snprintf(name, sizeof name, "%08x.bmp", key);
    if (npack == SLOTS || !mods_texture_file(name, path, sizeof path)) return NULL;
    return pic_file(key, path);
}
static const Pic *pic_file(uint32_t key, const char *path)
{
    if (npack == SLOTS) return NULL;
    Image im = image_load_bmp(path);
    Pic *p = &pack_pics[npack];
    if (!im.px || im.w > MOD_TEXTURE_SIZE || im.h > MOD_TEXTURE_SIZE || !(p->rgba = malloc((size_t)im.w * im.h * 4))) { image_free(&im); return NULL; }
    p->crc = key, p->w = im.w, p->h = im.h;
    for (int i = 0; i < im.w * im.h; i++) {
        const uint8_t *s = im.px + 3 * i;
        memcpy(p->rgba + 4 * i, s, 3);
        p->rgba[4 * i + 3] = s[0] >= 250 && s[1] <= 5 && s[2] >= 250 ? 0 : 255;
    }
    for (int pass = 1; pass <= 4; pass++) /* (alpha: 255 a color, 255 - pass one filled in by that pass) */
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                uint8_t *d = p->rgba + 4 * (y * im.w + x);
                int sum[3] = {0}, n = 0;
                if (d[3]) continue;
                for (int j = y - 1; j <= y + 1; j++)
                    for (int i = x - 1; i <= x + 1; i++) {
                        const uint8_t *o = p->rgba + 4 * (j * im.w + i);
                        if (i < 0 || j < 0 || i >= im.w || j >= im.h || o[3] <= 255 - pass) continue;
                        for (int k = 0; k < 3; k++) sum[k] += o[k];
                        n++;
                    }
                if (n) d[0] = (uint8_t)(sum[0] / n), d[1] = (uint8_t)(sum[1] / n), d[2] = (uint8_t)(sum[2] / n), d[3] = (uint8_t)(255 - pass);
            }
    for (int i = 0; i < im.w * im.h; i++) p->rgba[4 * i + 3] = 255;
    image_free(&im);
    npack++;
    return p;
}

/* mods/textures/_EXPORT there: the texture as a BMP to paint on (its first palette; see-through magenta) */
static const char *export_folder_named(const char *name) /* _EXPORT/<name>, made if needed; NULL: no export asked for */
{
    static char dir[760];
    snprintf(dir, sizeof dir, "%smods/textures/_EXPORT", mods_game_folder());
    if (!SDL_GetPathInfo(dir, NULL)) return NULL;
    size_t n = strlen(dir);
    snprintf(dir + n, sizeof dir - n, "/%s", name);
    return SDL_CreateDirectory(dir) ? dir : NULL;
}
static const char *export_folder(void) /* the arena's, made if needed; NULL: no export asked for */
{
    static char dir[760];
    static const char *const arenas[13] = {"", "los-angeles", "moscow", "paris", "amazonia", "new-york", "antarctica", "holland", "hong-kong",
                                           "arena-9", "arena-10", "cyburbia", "roof-tops"};
    snprintf(dir, sizeof dir, "%smods/textures/_EXPORT", mods_game_folder());
    if (!SDL_GetPathInfo(dir, NULL)) return NULL;
    int level = mem_r8(&M.cpu, GA(0x8016475Cu) + 24);
    size_t n = strlen(dir);
    snprintf(dir + n, sizeof dir - n, "/%s", mod_arena_on() ? mod_arena_id() : level > 0 && level < 13 ? arenas[level] : "other");
    return SDL_CreateDirectory(dir) ? dir : NULL;
}
static void export_one(const char *dir, uint32_t key, const uint8_t *clut, const uint8_t *pix, int w16, int h, int bpp)
{
    char path[800];
    snprintf(path, sizeof path, "%s/%08x.bmp", dir, key);
    if (SDL_GetPathInfo(path, NULL)) return;
    int w = w16 * (16 / bpp);
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_BGR24);
    if (!s) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *row = pix + y * w16 * 2;
            int i = bpp == 8 ? row[x] : row[x / 2] >> (x & 1 ? 4 : 0) & 15;
            unsigned c = clut[2 * i] | (unsigned)clut[2 * i + 1] << 8;
            uint8_t *d = (uint8_t *)s->pixels + y * s->pitch + 3 * x;
            for (int k = 0; k < 3; k++) { unsigned v = c >> (10 - 5 * k) & 31; d[k] = c ? (uint8_t)(v << 3 | v >> 2) : k == 1 ? 0 : 255; }
        }
    SDL_SaveBMP(s, path);
    SDL_DestroySurface(s);
}

/* each TIM of the arena's pack (TXSP: magic, version, result, count, keys, then each entry's size and TIM) */
void hdtex_arena_parsed(uint32_t buf)
{
    if (npics < 0) load();
    if (!heart_read) heart_load();
    clear_all();
    const char *out = export_folder();
    int packs = 0, full = 0;
    for (int i = 0; i < mods_count(); i++) packs += mods_get(i)->kind == MOD_TEXTURES && mod_on(mods_get(i));
    if ((!npics && !heart.rgba && !packs && !out) || mem_r32(&M.cpu, buf) != 0x50535854u) return;
    uint32_t count = mem_r32(&M.cpu, buf + 12), at = buf + 16 + 4 * count;
    static uint8_t tim[0x30000];
    Slot hearts[4];
    static Slot pcs[SLOTS];
    int nhearts = 0, npcs = 0;
    for (uint32_t k = 0; k < count && k < 4096; k++) {
        uint32_t size = mem_r32(&M.cpu, at), t = at + 4;
        at = t + (size & ~3u);
        if (mem_r32(&M.cpu, t) != 0x10) continue;
        uint32_t flags = mem_r32(&M.cpu, t + 4), p = t + 8, clut_len = 0;
        int bpp = (flags & 3) == 0 ? 4 : (flags & 3) == 1 ? 8 : 16, cx = 0, cy = 0, cw = 0, ch = 0;
        if (flags & 8) {
            clut_len = mem_r32(&M.cpu, p);
            cx = mem_r16(&M.cpu, p + 4), cy = mem_r16(&M.cpu, p + 6), cw = mem_r16(&M.cpu, p + 8), ch = mem_r16(&M.cpu, p + 10);
            p += clut_len;
        }
        uint32_t pix_len = mem_r32(&M.cpu, p);
        int x = mem_r16(&M.cpu, p + 4), y = mem_r16(&M.cpu, p + 6), w16 = mem_r16(&M.cpu, p + 8), h = mem_r16(&M.cpu, p + 10);
        uint32_t need = 12 + (uint32_t)w16 * (uint32_t)h * 2, bytes = 8 + clut_len + (pix_len > need ? pix_len : need);
        if (bytes > sizeof tim || w16 <= 0 || h <= 0) continue;
        for (uint32_t i = 0; i < bytes; i++) tim[i] = (uint8_t)mem_r8(&M.cpu, t + i);
        uint32_t crc = hd_crc32(tim, bytes);
        const Pic *pic = NULL;
        int pack = 0;
        if (bpp < 16 && cw * ch >= 1 << bpp && (packs || out)) {
            static uint8_t both[sizeof tim];
            size_t nc = (size_t)cw * ch * 2, np = (size_t)w16 * h * 2;
            memcpy(both, tim + 8 + 12, nc), memcpy(both + nc, tim + 8 + clut_len + 12, np);
            uint32_t key = hd_crc32(both, nc + np);
            if (out) export_one(out, key, tim + 8 + 12, tim + 8 + clut_len + 12, w16, h, bpp);
            if (packs && (pic = pack_pic(key)) != NULL) pack = 1;
        }
        for (int i = 0; i < npics && !pic; i++) if (pics[i].crc == crc) pic = &pics[i];
        int hearth = heart.rgba && bpp == 4 && w16 == 8 && h == 64 && hd_crc32(tim + 8 + clut_len + 12, 8 * 64 * 2) == HEART_PIX_CRC;
        if (hearth && getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "hd textures: the health box at %d,%d (clut %04X): the heart\n", x, y,
                                                       cy * 64 + cx / 16);
        if ((!pic && !hearth) || bpp == 16) continue;
        int tpw = 16 / bpp, page_x = x & ~63, page_y = y & ~255, u0 = (x - page_x) * tpw, v0 = y - page_y;
        if (u0 + w16 * tpw > 256 || v0 + h > 256) continue;
        if (pic && !pack && (pic->w != 2 * w16 * tpw || pic->h != 2 * h)) pic = NULL;
        /* (VRAM as the TIM says: its pixels, its palette) */
        uint32_t pix_crc = hd_crc32(tim + 8 + clut_len + 12, (size_t)w16 * h * 2);
        uint32_t clut_crc = cw ? hd_crc32(tim + 8 + 12, (size_t)cw * ch * 2) : 0;
        if (vram_crc(x, y, w16, h) != pix_crc || (cw && vram_crc(cx, cy, cw, ch) != clut_crc)) {
            if (getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "hd textures: a texture at %d,%d not in VRAM as its TIM: kept\n", x, y);
            continue;
        }
        Slot one = {1, x, y, w16, h, cx, cy, cw, ch, pix_crc, clut_crc, page_x, page_y, cy * 64 + cx / 16, u0, v0,
                    u0 + w16 * tpw, v0 + h, pic, pack};
        if (pic && pack && nslots < SLOTS - 4) slots[nslots++] = one; /* (the packs' first: SLOTS of them at most, room kept for the heart) */
        else if (pic && !pack && npcs < SLOTS) pcs[npcs++] = one;
        else full += pic != NULL;
        if (hearth && nhearts < 4) { /* (full health's copy only: its CLUT word marked, vplus/fixes.c heart_model_build) */
            one.pic = &heart, one.pack = 0, one.clut |= 0x8000;
            hearts[nhearts++] = one;
        }
    }
    /* (the heart's slots after the PC version's: theirs as without it, each in its own place in the renderer) */
    for (int i = 0; i < npcs && nslots < SLOTS - (nhearts ? 4 : 0); i++) slots[nslots++] = pcs[i];
    for (int i = 0; i < nhearts && nslots < SLOTS; i++) slots[nslots++] = hearts[i];
    if (npack) fit_packs();
    if (nslots) show(settings_video.textures == 0);
    if (npack) fprintf(stderr, "texture packs: %d of the arena's textures%s\n", npack, full ? " (more than there is room for: some left out)" : "");
    if (getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "hd textures: %d of the arena's sharper\n", nslots);
}

static int overlaps(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

/* (gpu.c, net: VRAM written) a texture changed there: the PS1's from now on */
void hdtex_vram_written(int x, int y, int w, int h)
{
    for (int i = 0; i < nslots; i++) {
        Slot *s = &slots[i];
        if (!s->on || s->bank) continue;
        int hit = overlaps(x, y, w, h, s->x, s->y, s->w16, s->h), hitc = s->cw && overlaps(x, y, w, h, s->cx, s->cy, s->cw, s->ch);
        if (!hit && !hitc) continue;
        if ((hit && vram_crc(s->x, s->y, s->w16, s->h) != s->pix_crc) || (hitc && vram_crc(s->cx, s->cy, s->cw, s->ch) != s->clut_crc)) {
            s->on = 0;
            if (shown) Psyz_VideoClearTextureHD(FIRST_SLOT + i);
            if (getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "hd textures: the one at %d,%d written over: the PS1's\n", s->x, s->y);
        }
    }
}

/* (Options, Video, Textures) */
void hdtex_setting_changed(void)
{
    if (!nslots) return;
    show(settings_video.textures == 0);
}

int hdtex_available(void) /* the PC version's pictures there */
{
    if (npics < 0) load();
    return npics > 0;
}

/* ---- the cars' textures ---- */
enum { UPS = 160 };
static struct { int bank, x, y, w, h; uint32_t crc; } ups[UPS]; /* a car's uploads while its textures load */
static int nups, capturing;
/* (gpu.c) every CPU upload, bank 0 the VRAM's: kept while a car's textures load; a car's bank written over (a fade): its
 * texture the PS1's while its pixels or palette differ, the picture again once they are back */
void hdtex_upload(int bank, int x, int y, int w, int h, const uint16_t *pix)
{
    if (capturing && nups < UPS && w > 0 && h > 0) {
        ups[nups].bank = bank, ups[nups].x = x, ups[nups].y = y, ups[nups].w = w, ups[nups].h = h;
        ups[nups++].crc = hd_crc32((const uint8_t *)pix, (size_t)w * h * 2);
    }
    if (!bank) return;
    for (int i = 0; i < nslots; i++) {
        Slot *s = &slots[i];
        if (s->bank != bank) continue;
        int hit = overlaps(x, y, w, h, s->x, s->y, s->w16, s->h), hitc = s->cw && overlaps(x, y, w, h, s->cx, s->cy, s->cw, s->ch);
        if (!hit && !hitc) continue;
        int same = bank_crc(bank, s->x, s->y, s->w16, s->h) == s->pix_crc && (!s->cw || bank_crc(bank, s->cx, s->cy, s->cw, s->ch) == s->clut_crc);
        if (same == s->on) continue;
        s->on = same;
        if (shown && same) set_slot(i);
        else if (shown) Psyz_VideoClearTextureHD(FIRST_SLOT + i);
    }
}
/* (net/game_tm2.c) a whole state's texture banks went in (a replay's keyframe, the host's): each car's picture only while
 * its own texture is still there. They were left on: over another car's textures, wherever the other machine's cars lay
 * elsewhere */
void hdtex_banks_replaced(void)
{
    for (int i = 0; i < nslots; i++) {
        Slot *s = &slots[i];
        if (!s->bank) continue;
        int on = bank_crc(s->bank, s->x, s->y, s->w16, s->h) == s->pix_crc && (!s->cw || bank_crc(s->bank, s->cx, s->cy, s->cw, s->ch) == s->clut_crc);
        if (on == s->on) continue;
        s->on = on;
        if (!shown) continue;
        if (on) set_slot(i);
        else Psyz_VideoClearTextureHD(FIRST_SLOT + i);
        if (getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "hd textures: car %d's at %d,%d: %s\n", s->bank, s->x, s->y, on ? "its own again" : "another texture there now");
    }
}
void hdtex_car_begin(void) /* (vplus/fixes.c) a car's textures load now */
{
    capturing = 1, nups = 0;
}
int hdtex_car_upload(int i, int *bank, int *x, int *y, int *w, int *h) /* the car last loaded's textures, where each went (0: no more) */
{
    if (i < 0 || i >= nups) return 0;
    *bank = ups[i].bank < 0 ? 0 : ups[i].bank, *x = ups[i].x, *y = ups[i].y, *w = ups[i].w, *h = ups[i].h;
    return 1;
}
static int find_up(int bank, int w, int h, uint32_t crc) /* the upload of these pixels, -1 */
{
    for (int i = nups - 1; i >= 0; i--)
        if ((bank < 0 || ups[i].bank == bank) && ups[i].w == w && ups[i].h == h && ups[i].crc == crc) return i;
    return -1;
}
/* (vplus/fixes.c) car n's textures loaded from its container at buf: name, the export's folder (a car's or a mod's id);
 * dir, its mod's folder (a skin or a character: its hd_<key>.bmp), else NULL */
void hdtex_car_parsed(uint32_t buf, int n, const char *name, const char *dir)
{
    capturing = 0;
    int packs = 0;
    for (int i = 0; i < mods_count(); i++) packs += mods_get(i)->kind == MOD_TEXTURES && mod_on(mods_get(i));
    char cars[80];
    snprintf(cars, sizeof cars, "cars/%s", name && name[0] ? name : "car");
    const char *out = NULL;
    if (export_folder_named("cars")) out = export_folder_named(cars);
    if ((!packs && !dir && !out) || mem_r32(&M.cpu, buf) != 0x50535854u) return;
    for (int i = 0; i < nslots; i++) /* (car n loaded again, mid-match: its old ones gone) */
        if (slots[i].car == n && slots[i].on) {
            slots[i].on = 0;
            if (shown) Psyz_VideoClearTextureHD(FIRST_SLOT + i);
        }
    uint32_t count = mem_r32(&M.cpu, buf + 12), at = buf + 16 + 4 * count;
    static uint8_t tim[0x30000];
    const int first = nslots;
    int found = 0, none = 0;
    for (uint32_t k = 0; k < count && k < 64; k++) {
        uint32_t size = mem_r32(&M.cpu, at), t = at + 4;
        at = t + (size & ~3u);
        if (mem_r32(&M.cpu, t) != 0x10) continue;
        uint32_t flags = mem_r32(&M.cpu, t + 4), p = t + 8, clut_len = 0;
        int bpp = (flags & 3) == 0 ? 4 : (flags & 3) == 1 ? 8 : 16, cw = 0, ch = 0;
        if (!(flags & 8) || bpp == 16) continue;
        clut_len = mem_r32(&M.cpu, p);
        cw = mem_r16(&M.cpu, p + 8), ch = mem_r16(&M.cpu, p + 10);
        p += clut_len;
        uint32_t pix_len = mem_r32(&M.cpu, p);
        int w16 = mem_r16(&M.cpu, p + 8), h = mem_r16(&M.cpu, p + 10);
        uint32_t need = 12 + (uint32_t)w16 * (uint32_t)h * 2, bytes = 8 + clut_len + (pix_len > need ? pix_len : need);
        if (bytes > sizeof tim || w16 <= 0 || h <= 0 || cw * ch < 1 << bpp) continue;
        for (uint32_t i = 0; i < bytes; i++) tim[i] = (uint8_t)mem_r8(&M.cpu, t + i);
        static uint8_t both[sizeof tim];
        size_t nc = (size_t)cw * ch * 2, np = (size_t)w16 * h * 2;
        memcpy(both, tim + 8 + 12, nc), memcpy(both + nc, tim + 8 + clut_len + 12, np);
        uint32_t key = hd_crc32(both, nc + np);
        if (out) export_one(out, key, tim + 8 + 12, tim + 8 + clut_len + 12, w16, h, bpp);
        const Pic *pic = NULL;
        if (dir) {
            char path[800];
            snprintf(path, sizeof path, "%shd_%08x.bmp", dir, key);
            if (SDL_GetPathInfo(path, NULL)) pic = pic_file(key, path);
        }
        if (!pic && packs) pic = pack_pic(key);
        if (!pic) continue;
        found++;
        /* where its upload put it: the pixels, then the palette's first row (16 or 256 colors) in the same bank */
        uint32_t pix_crc = hd_crc32(tim + 8 + clut_len + 12, np), clut_crc = hd_crc32(tim + 8 + 12, (size_t)cw * 2);
        int up = find_up(-1, w16, h, pix_crc), uc = up < 0 ? -1 : find_up(ups[up].bank, cw, 1, clut_crc);
        if (up < 0 || uc < 0 || nslots >= SLOTS) {
            if (getenv("TM2PC_HD_DEBUG")) fprintf(stderr, "hd textures: car %d's %08x: no upload of it (shared, or kept)\n", n, key);
            none++;
            continue;
        }
        int x = ups[up].x, y = ups[up].y, cx = ups[uc].x, cy = ups[uc].y, tpw = 16 / bpp;
        int page_x = x & ~63, page_y = y & ~255, u0 = (x - page_x) * tpw, v0 = y - page_y;
        if (u0 + w16 * tpw > 256 || v0 + h > 256) continue;
        Slot one = {1, x, y, w16, h, cx, cy, cw, 1, pix_crc, clut_crc, page_x, page_y, cy * 64 + cx / 16, u0, v0,
                    u0 + w16 * tpw, v0 + h, pic, 1, ups[up].bank, n};
        slots[nslots++] = one;
    }
    int unshown = 0;
    for (int i = first; i < nslots; i++) unshown += !set_slot(i);
    if (nslots > first) shown = 1;
    if (found) fprintf(stderr, "hd textures: car %d (%s): %d of its textures%s%s\n", n, name ? name : "", nslots - first,
                       none ? " (some not placed)" : "", unshown ? " (some not shown: no room)" : "");
}
