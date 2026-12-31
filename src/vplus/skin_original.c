/* Skins are looks only (the user's 2026-12-29): the match has the car itself, and here the skin is drawn in its place, on
 * this PC alone. Who does not have a skin, or does not want it (Options > Mods > Other Players' Skins: Original; Noopy's idea,
 * 2026-12-21), sees the car. (Until v1.1.38 the skin's model was the match's, on every machine, and this drew the original
 * car over it: a replay from then still has the skin in its state, and the car, or the skin's own files, are drawn over it.)
 *
 * For each such car this keeps a copy of the model and textures to show, from the skin's files or the disc, in RAM no state
 * keeps (the mod files' load room, free in a match) and in car select's texture banks (free in a match; car select loads its
 * own again). Round each renderScene (four.c) the objects drawn with a node of the match's model point at the same node of the
 * copy (+0x11C), and are put back after it; before it, what the game changed in its nodes (damage, wheels, flames, ice, hidden
 * parts, turned parts) goes into the copy's, matched by their ids (FILE_FORMATS.md 2.3), and the invisibility's fade into its
 * palettes. Nothing of the game's is written that is not put back.
 *
 * Its shadow (node 3, drawn from the game's world models) and its wreck's flying parts (node 5's) are drawn the same way.
 * The burst of pieces a wreck leaves is a list of meshes the game makes as the car blows up: a second list is made then
 * from the copy, and drawn in its place (vp_DebrisStartBurst, skin_original_burst).
 *
 * A car keeps the match's look when anything about its copy fails. A character (a mod car of its own) is never changed.
 * In the names below "skin" is the match's model and "copy" the one shown. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "runtime/gpu_backend.h"
#include "mods/mods.h"
#include "cars.h"
#include "tv/tv.h"

enum { ROOM = 0x80E64000, ROOM_END = 0x81000000, TMS_MAX = 0x60000, /* (mod_cars.c's MOD_FILES; the TMS read at its end) */
       BANK = 124, BANKS = 4, IMAGES = 32, NODES = 1500, PAIRS = 160, WORLD_MODELS = 40, BURSTS = 4, BURST_SIZE = 0x228, BURST_PIECES = 0xE8, SHAPE = 255, COPIES = 32, CLUT_ANIMS = 20, OBJ = 0x128, OBJ_MODEL = 0x11C, KEYS = 48,
       ORIGIN = 0x80019C40, HD_CARS = 64 /* (hd_textures.c's car numbers: past the load groups) */ };
typedef struct { uint32_t node; uint16_t id, inst; uint8_t type; } Named;
typedef struct { uint32_t skin, copy; int32_t t0[3], c0[3]; uint8_t type; } Pair;
typedef struct { int used, bank, x, y, n, faded; uint16_t color[256]; } Clut;
typedef struct {
    uint32_t base; /* the skin's model, where the game loaded it; 0 free */
    int number, team, ok, pairs, shadow, disc; /* (disc: the copy is the car's own, not the skin's files) */
    Pair pair[PAIRS];
    uint32_t lo, hi;       /* its paired nodes' addresses */
    Clut fade;             /* the palette the invisibility fades (id type * 16 + 8) */
} Copy;
static Copy copies[COPIES];
#define ROOM_COPIES (ROOM + 0x1000u) /* (the bursts' second lists before them) */
static uint32_t room_at = ROOM_COPIES;
static struct { int n; uint32_t piece[(BURST_SIZE - BURST_PIECES) / 4]; } burst[BURSTS]; /* the game's list each second one stands for */
static struct { int x, y, w, h; } taken[BANKS][COPIES * 8];
static int ntaken[BANKS], nclut[BANKS];

static int state_in; /* a whole state was put in place since the load: a replay's cars' own models are there */
void skin_original_drop(void) /* (a load: mod_cars.c reads its files over the copies) */
{
    state_in = 0;
    memset(copies, 0, sizeof copies);
    memset(ntaken, 0, sizeof ntaken);
    memset(nclut, 0, sizeof nclut);
    memset(burst, 0, sizeof burst);
    room_at = ROOM_COPIES;
}

/* A whole state goes in (a replay's keyframe, the host's for a machine joining or resynced: net/game_tm2.c): it is all of
 * the RAM, the copies' room too, with the other machine's leftovers there: every such car was invisible from then on.
 * The room as it is here kept (put 0) and put back (put 1) */
void skin_original_keep(int put)
{
    static uint32_t *mine;
    static int have;
    const uint32_t words = (ROOM_END - ROOM) / 4;
    if (!put) {
        have = 0;
        for (int i = 0; i < COPIES; i++) have |= copies[i].ok;
        if (!have || (!mine && !(mine = malloc(words * 4)))) { have = 0; return; }
    }
    if (put) state_in = 1;
    if (!have) return;
    for (uint32_t k = 0; k < words; k++)
        if (put) mem_w32(&M.cpu, (uint32_t)ROOM + 4 * k, mine[k]);
        else mine[k] = mem_r32(&M.cpu, (uint32_t)ROOM + 4 * k);
}

static int ram(uint32_t a) { return a >= 0x80000000u && a < 0x80000000u + GUEST_RAM_BYTES - 0x60u && !(a & 3); }
static uint32_t read_disc(const char *dir, const char *code, uint32_t at, uint32_t end)
{
    char path[32];
    uint32_t lba, size;
    uint8_t sec[2048];
    snprintf(path, sizeof path, "\\%s\\%s.%s;1", dir, code, dir);
    if (!cd_find_file(path, &lba, &size)) {
        snprintf(path, sizeof path, "%s/%s.%s", dir, code, dir);
        if (!cd_find_file(path, &lba, &size)) return 0;
    }
    if (size < 0x20 || at + size > end) return 0;
    for (uint32_t n = 0; n < size; n += 2048, lba++) {
        if (!cd_read_sector(lba, sec)) return 0;
        for (uint32_t k = 0; k < 2048 && n + k < size; k++) mem_w8(&M.cpu, at + n + k, sec[k]);
    }
    return size;
}

/* a node's children (FILE_FORMATS.md 2.4): how many, and where child i's address is */
static int kids(uint32_t n)
{
    switch (mem_r8(&M.cpu, n)) {
    case 1: return mem_r8(&M.cpu, n + 0x14);
    case 2: { uint32_t k = mem_r32(&M.cpu, n + 0x10); return k > 32 ? 32 : (int)k; }
    case 3: return mem_r8(&M.cpu, n + 0x0B);
    case 4: return mem_r8(&M.cpu, n + 0x12);
    case 5: return mem_r8(&M.cpu, n + 0x26);
    case 9: return mem_r8(&M.cpu, n + 0x06);
    case 11: return 2;
    case 12: return mem_r16(&M.cpu, n + 0x06);
    default: return 0;
    }
}
static uint32_t kid_at(uint32_t n, int i)
{
    static const uint8_t first[13] = {0, 0x18, 0x14, 0x20, 0x14, 0x28, 0, 0, 0, 0x10, 0, 0x08, 0x08};
    uint32_t p = n + first[mem_r8(&M.cpu, n)] + 4u * (uint32_t)i;
    return mem_r8(&M.cpu, n) == 2 ? mem_r32(&M.cpu, p) + 8 : p;
}

typedef struct { int tpage, x, y, cx, cy; } Image; /* (an image's place: vramTexSlots' five words) */
static int upload(int bank, int x, int y, int w, int h, uint32_t data)
{
    static uint32_t up = 1;
    if (up == 1) up = port_sym("portTexLoadImage");
    if (!up) return 0;
    const uint32_t rect = ROOM_END - 16;
    mem_w16(&M.cpu, rect, (uint16_t)x), mem_w16(&M.cpu, rect + 2, (uint16_t)y);
    mem_w16(&M.cpu, rect + 4, (uint16_t)w), mem_w16(&M.cpu, rect + 6, (uint16_t)h);
    guest_call(up, (uint32_t)bank, rect, data, 0);
    return 1;
}
/* the file's images into one bank: pixels in rows 0..479, palettes in 480..511 (256 colors a spot); 0: no room there */
static int place(int bank, uint32_t tms, uint32_t len, Image *im, int count, int dry)
{
    int had = ntaken[bank], hadc = nclut[bank], ok = 1;
    uint32_t e = tms + 16 + 4u * (uint32_t)count;
    for (int i = 0; i < count && ok; i++) {
        if (e + 24 > tms + len) { ok = 0; break; }
        uint32_t size = mem_r32(&M.cpu, e), t = e + 4, flags = mem_r32(&M.cpu, t + 4), clut = 0, pix = t + 8;
        int mode = (int)(flags & 7), lim = mode == 0 ? 64 : mode == 1 ? 128 : 256;
        if (size < 20 || size > len || t + size > tms + len || mem_r32(&M.cpu, t) != 0x10u || mode > 2) { ok = 0; break; }
        if (flags & 8) clut = pix, pix += mem_r32(&M.cpu, clut);
        if (pix < t || pix + 12 > t + size) { ok = 0; break; }
        int w = mem_r16(&M.cpu, pix + 8), h = mem_r16(&M.cpu, pix + 10), found = 0;
        if (w <= 0 || h <= 0 || w > lim || h > 256 || pix + 12 + 2u * (uint32_t)(w * h) > t + size) { ok = 0; break; }
        int sx = w < 64 ? w : 64, sy = h; /* (as car select's portCarSelPlace: inside one texture page) */
        for (int y = 0; y + h <= 480 && !found; y += sy) {
            if ((y & 0xFF) + h > 256) continue;
            for (int x = 0; x + w <= 1024 && !found; x += sx) {
                if (x % 64 + w > lim) continue;
                int k = 0;
                while (k < ntaken[bank] && !(x < taken[bank][k].x + taken[bank][k].w && taken[bank][k].x < x + w &&
                                             y < taken[bank][k].y + taken[bank][k].h && taken[bank][k].y < y + h)) k++;
                if (k == ntaken[bank]) im[i].x = x, im[i].y = y, found = 1;
            }
        }
        if (!found || ntaken[bank] == COPIES * 8 || (clut && nclut[bank] == 128)) { ok = 0; break; }
        taken[bank][ntaken[bank]].x = im[i].x, taken[bank][ntaken[bank]].y = im[i].y;
        taken[bank][ntaken[bank]].w = w, taken[bank][ntaken[bank]].h = h;
        ntaken[bank]++;
        im[i].tpage = im[i].x >> 6 | im[i].y >> 8 << 4;
        im[i].cx = im[i].cy = 0;
        if (clut) {
            im[i].cx = nclut[bank] % 4 * 256, im[i].cy = 480 + nclut[bank] / 4;
            nclut[bank]++;
        }
        if (!dry && (!upload(BANK + bank, im[i].x, im[i].y, w, h, pix + 12) ||
                     (clut && !upload(BANK + bank, im[i].cx, im[i].cy, mode == 0 ? 16 : 256, 1, clut + 12)))) ok = 0;
        e = t + size;
    }
    if (!ok || dry) ntaken[bank] = had, nclut[bank] = hadc;
    return ok;
}

/* a mesh's primitives: each texture reference (its image's number in the tpage's low 5 bits) to the image's place, as
 * modelRemapTextures (80120744) does for the game's cars */
static int remap(uint32_t mesh, uint32_t lo, uint32_t hi, const Image *im, int images, int bank)
{
    uint32_t p = mem_r32(&M.cpu, mesh + 0x0C), n = mem_r32(&M.cpu, mesh + 0x10);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t words = mem_r8(&M.cpu, p + 2);
        if (p < lo || !words || p + 4 * words > hi) return 0;
        int tex = mem_r8(&M.cpu, p) & 0x7F, window = mem_r8(&M.cpu, p) >> 7;
        if (tex) {
            uint32_t t = p + 16 + 4u * mem_r8(&M.cpu, p + 1);
            uint16_t page = mem_r16(&M.cpu, t + 6);
            int img = page & 0x1F, mode = page >> 7 & 3;
            if (img >= images || t + 4u * (uint32_t)tex > hi) return 0;
            mem_w16(&M.cpu, t + 2, (uint16_t)((im[img].cx >> 4 & 0x3F) | im[img].cy << 6));
            mem_w16(&M.cpu, t + 6, (uint16_t)((page & 0x1E0) | im[img].tpage | bank << 9));
            int u = im[img].x % 64 * (mode == 0 ? 4 : mode == 1 ? 2 : 1), v = im[img].y & 0xFF;
            if (window) {
                uint32_t a = t + 4u * (uint32_t)tex, w = mem_r32(&M.cpu, a);
                mem_w32(&M.cpu, a, (w & 0xFFF003FFu) | ((uint32_t)u << 7 & 0x7C00u) | (uint32_t)v >> 3 << 15);
            } else
                for (int k = 0; k < tex && k < 4; k++) {
                    mem_w8(&M.cpu, t + 4u * (uint32_t)k, (uint8_t)(mem_r8(&M.cpu, t + 4u * (uint32_t)k) + u));
                    mem_w8(&M.cpu, t + 4u * (uint32_t)k + 1, (uint8_t)(mem_r8(&M.cpu, t + 4u * (uint32_t)k + 1) + v));
                }
        }
        p += 4 * words;
    }
    return 1;
}
/* the file's tree: every pointer moved by delta, each mesh's textures placed; 0: something not as a car's file has it */
static int nodes_left, nchains;
static struct { uint32_t node, to; } chains[16];
static int relocate(uint32_t n, uint32_t delta, uint32_t lo, uint32_t hi, const Image *im, int images, int bank, int depth)
{
    /* (each type's bytes before its children: a model may end with its root, as TM1's skins do) */
    static const uint8_t own[13] = {0x14, 0x18, 0x14, 0x20, 0x14, 0x28, 4, 4, 4, 0x10, 4, 8, 8};
    if (n < lo || n + 4 > hi || (n & 3) || depth > 24 || --nodes_left < 0) return 0;
    int t = mem_r8(&M.cpu, n);
    if (mem_r8(&M.cpu, n + 1) == 0xB1) return 1; /* (moved already: shared by two parents) */
    if (t > 12 || n + own[t] > hi) return 0;
    if (t == 0) {
        for (uint32_t o = 4; o <= 0x0C; o += 4) mem_w32(&M.cpu, n + o, mem_r32(&M.cpu, n + o) + delta);
        mem_w8(&M.cpu, n + 1, 0xB1);
        if (!remap(n, lo, hi, im, images, bank)) return 0;
        guest_call(GA(0x8014D4CCu), n, 0, 0, 0); /* meshSetPrimQuadrants */
        return 1;
    }
    if (t == 6 || t == 7 || t == 8 || t == 10) return 1; /* (hit boxes: not drawn) */
    if (t == 11) return 0; /* (zones: no car has them) */
    mem_w8(&M.cpu, n + 1, 0xB1);
    if (t == 3 && mem_r32(&M.cpu, n + 0x1C)) { /* (its chained node: the game's own, once they are paired: make) */
        if (nchains < 16) chains[nchains].node = n, chains[nchains++].to = mem_r32(&M.cpu, n + 0x1C) + delta;
        mem_w32(&M.cpu, n + 0x1C, 0);
    }
    int k = kids(n);
    for (int i = 0; i < k; i++) {
        if (t == 2) mem_w32(&M.cpu, n + 0x14 + 4u * (uint32_t)i, mem_r32(&M.cpu, n + 0x14 + 4u * (uint32_t)i) + delta);
        uint32_t a = kid_at(n, i);
        if (a < lo || a + 4 > hi || (a & 3)) return 0;
        uint32_t c = mem_r32(&M.cpu, a) + delta;
        mem_w32(&M.cpu, a, c);
        if (!relocate(c, delta, lo, hi, im, images, bank, depth + 1)) return 0;
    }
    return 1;
}
static int draws(uint32_t n, int depth) /* (a tree with something drawn: a level of hit boxes alone has none) */
{
    int t = mem_r8(&M.cpu, n);
    if (t == 0) return 1;
    for (int i = 0, k = depth < 24 ? kids(n) : 0; i < k; i++) if (draws(mem_r32(&M.cpu, kid_at(n, i)), depth + 1)) return 1;
    return 0;
}
/* its levels of detail: the farthest one drawn shows at every distance (the game's own would vanish: the far-distance
 * lists hold only the cars the game loaded) */
static void far_levels(uint32_t n, int depth)
{
    int k = depth < 24 ? kids(n) : 0;
    if (mem_r8(&M.cpu, n) == 2) {
        uint32_t top = 0, most = 0;
        for (int i = 0; i < k; i++) {
            uint32_t r = mem_r32(&M.cpu, n + 0x14 + 4u * (uint32_t)i);
            if (mem_r32(&M.cpu, r) >= most && draws(mem_r32(&M.cpu, r + 8), 0)) most = mem_r32(&M.cpu, r), top = r;
        }
        if (top) mem_w32(&M.cpu, top, 0xFFFFFFFFu);
    }
    for (int i = 0; i < k; i++) far_levels(mem_r32(&M.cpu, kid_at(n, i)), depth + 1);
}

static Named named[2][NODES];
static int nnamed[2];
static void collect(int w, uint32_t n, int depth) /* the nodes with an id, in the tree's order */
{
    if (!ram(n) || depth > 24 || mem_r8(&M.cpu, n) > 12) return;
    int t = mem_r8(&M.cpu, n), id = t == 6 || t == 12 ? 0 : mem_r16(&M.cpu, n + 2);
    if (id && nnamed[w] < NODES) {
        int k = 0;
        while (k < nnamed[w] && named[w][k].node != n) k++;
        if (k < nnamed[w]) return; /* (a shared one: once) */
        Named *a = &named[w][nnamed[w]++];
        a->node = n, a->id = (uint16_t)id, a->type = (uint8_t)t;
        a->inst = t == 9 ? mem_r16(&M.cpu, n + 4) : 0;
    }
    if (t == 8 || t == 7) return;
    for (int i = 0, k = kids(n); i < k; i++) {
        uint32_t a = kid_at(n, i);
        if (ram(a)) collect(w, mem_r32(&M.cpu, a), depth + 1);
    }
}
static uint32_t groups(void) { static uint32_t g = 1; if (g == 1) g = port_sym("portCarGroups"); return g; }
static int registered(uint32_t node, uint32_t key) /* (portCarGroups: the node the game changes for this car's key) */
{
    const uint32_t g = groups(), k = key >> 4;
    if (k >= KEYS) return 0;
    if (mem_r32(&M.cpu, g + 0x3C8 + 4 * k) == node || mem_r32(&M.cpu, g + 0x488 + 4 * k) == node ||
        mem_r32(&M.cpu, g + 0x548 + 4 * k) == node || mem_r32(&M.cpu, g + 0x908 + 4 * k) == node) return 1;
    for (uint32_t i = 0; i < 3; i++) if (mem_r32(&M.cpu, g + 0x608 + 12 * k + 4 * i) == node) return 1;
    for (uint32_t i = 0; i < 6; i++) if (mem_r32(&M.cpu, g + 0x9C8 + 24 * k + 4 * i) == node) return 1;
    return 0;
}
static uint32_t trans_at(int type) { return type == 4 ? 0x04u : 0x18u; }
static void add_pair(Copy *c, uint32_t skin, uint32_t copy, int type)
{
    if (c->pairs == PAIRS) return;
    Pair *p = &c->pair[c->pairs++];
    p->skin = skin, p->copy = copy, p->type = (uint8_t)type;
    if (type == 4 || type == 5)
        for (uint32_t k = 0; k < 3; k++) {
            p->t0[k] = (int32_t)mem_r32(&M.cpu, skin + trans_at(type) + 4 * k);
            p->c0[k] = (int32_t)mem_r32(&M.cpu, copy + trans_at(type) + 4 * k);
        }
    if (c->pairs == 1 || skin < c->lo) c->lo = skin;
    if (c->pairs == 1 || skin > c->hi) c->hi = skin;
}
static void pair_up(Copy *c, uint32_t key)
{
    for (int i = 0; i < nnamed[1]; i++) {
        const Named *o = &named[1][i];
        int nth = 0, k = 0, seen = 0, reg = -1, first = -1, same = -1, no = 0, ns = 0;
        for (k = 0; k < nnamed[1]; k++)
            if (named[1][k].id == o->id && named[1][k].type == o->type && named[1][k].inst == o->inst) { if (k < i) nth++; no++; }
        for (k = 0; k < nnamed[0]; k++) {
            const Named *s = &named[0][k];
            if (s->id != o->id || s->type != o->type || s->inst != o->inst) continue;
            if (first < 0) first = k;
            if (seen++ == nth) same = k;
            if (registered(s->node, key)) reg = k;
            ns++;
        }
        int pick = no == ns ? same : reg >= 0 ? reg : first; /* (a skin with more or fewer of them: the one the game changes) */
        if (pick >= 0) add_pair(c, named[0][pick].node, o->node, o->type);
    }
}

int vp_slot_paint(int slot);                            /* fixes.c: a car's color (its team's, its player's own), -1 none */
void vp_team_car_file(uint32_t buf, int car, int team); /* fixes.c: a car's TMS in its team's color */
static const char *const codes[14] = {"HH", "OT", "WH", "MG", "PV", "TH", "SP", "RK", "IR", "AX", "FL", "HS", "ST", "MN"};
static uint32_t read_file(const char *dir, const char *name, uint32_t at, uint32_t end)
{
    char path[700];
    snprintf(path, sizeof path, "%s%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t n = 0;
    int ch;
    while (at + n < end && (ch = fgetc(f)) != EOF) mem_w8(&M.cpu, at + n++, (uint8_t)ch);
    int more = fgetc(f) != EOF;
    fclose(f);
    return more || n < 0x20 ? 0 : n;
}
void hdtex_car_begin(void); /* hd_textures.c: the sharper textures */
void hdtex_car_parsed(uint32_t buf, int n, const char *name, const char *dir);
int vp_team_mod_file(uint32_t buf, int number, int team); /* fixes.c: a mod's TMS in its team's color */
static int make(Copy *c, uint32_t key, int base, const Mod *skin) /* the copy for the car loaded at c->base: skin's files, NULL its own from the disc */
{
    if (base < 0 || base > (skin ? 14 : 13) || !(gpu_backend->banks && gpu_backend->banks())) return 0;
    const uint32_t tms = ROOM_END - 0x100 - TMS_MAX;
    uint32_t len = skin ? read_file(skin->dir, "car.tms", tms, ROOM_END - 0x100) : read_disc("TMS", codes[base], tms, ROOM_END - 0x100), dmd = room_at;
    uint32_t dlen = skin ? read_file(skin->dir, "car.dmd", dmd, tms) : read_disc("DMD", codes[base], dmd, tms);
    if (!len || !dlen || mem_r32(&M.cpu, tms) != 0x50535854u || mem_r32(&M.cpu, dmd) != 0x50535844u) return 0;
    int count = (int)mem_r32(&M.cpu, tms + 12), roots = (int)mem_r32(&M.cpu, dmd + 0x18), bank = 0;
    if (count < 1 || count > IMAGES || roots < 1 || roots > 8) return 0;
    if (c->team >= 0 && skin) vp_team_mod_file(tms, c->number, c->team);
    else if (c->team >= 0) vp_team_car_file(tms, base, c->team);
    static Image im[IMAGES];
    while (bank < BANKS && !place(bank, tms, len, im, count, 1)) bank++;
    if (bank == BANKS) return 0;
    hdtex_car_begin();
    int placed = place(bank, tms, len, im, count, 0);
    hdtex_car_parsed(tms, HD_CARS + (int)(c - copies), skin ? skin->id : NULL, skin ? skin->dir : NULL);
    if (!placed) return 0;
    const uint32_t delta = dmd - (uint32_t)ORIGIN, hi = dmd + dlen;
    nodes_left = 6000, nchains = 0;
    nnamed[0] = nnamed[1] = 0;
    int sroots = (int)mem_r32(&M.cpu, c->base + 0x18);
    if (sroots < 1 || sroots > 8) return 0;
    for (int i = 0; i < roots; i++) {
        uint32_t r = mem_r32(&M.cpu, dmd + 0x1C + 4u * (uint32_t)i) + delta;
        if (!relocate(r, delta, dmd, hi, im, count, BANK + bank, 0)) return 0;
        far_levels(r, 0);
        collect(1, r, 0);
    }
    const uint32_t sdelta = c->base - (uint32_t)ORIGIN; /* (the root table is not moved: assetInstallImage) */
    for (int i = 0; i < sroots; i++) collect(0, mem_r32(&M.cpu, c->base + 0x1C + 4u * (uint32_t)i) + sdelta, 0);
    pair_up(c, key);
    /* an animation advances as it is drawn, so the copy's does, not the game's; its last frame hides it through a select node
     * (Axel's shockwave, 2324): the game's, which the copy's follows. (Cut until v1.1.38: the ring stayed on, blue) */
    for (int i = 0; i < nchains; i++)
        for (int k = 0; k < c->pairs; k++)
            if (c->pair[k].copy == chains[i].to) mem_w32(&M.cpu, chains[i].node + 0x1C, c->pair[k].skin);
    int have_root = 0;
    for (int i = 0, n = c->pairs; i < n; i++) { /* the wreck's flying parts (debrisBreakModel: each an object of its own) */
        uint32_t s = c->pair[i].skin, o = c->pair[i].copy;
        if (c->pair[i].type != 1 || (mem_r16(&M.cpu, o + 2) & 15) != 5) continue;
        for (int k = 0, ks = kids(s), ko = kids(o); ko && k < ks; k++) {
            uint32_t a = mem_r32(&M.cpu, kid_at(s, k)), b = mem_r32(&M.cpu, kid_at(o, k % ko));
            if (ram(a) && ram(b) && mem_r8(&M.cpu, a) == 4 && mem_r8(&M.cpu, b) == 4)
                add_pair(c, mem_r32(&M.cpu, a + 0x14), mem_r32(&M.cpu, b + 0x14), SHAPE);
        }
    }
    for (int i = 0; i < c->pairs; i++) {
        uint32_t s = c->pair[i].skin, o = c->pair[i].copy;
        int id = mem_r16(&M.cpu, o + 2);
        if (id >= 0x10 && id <= 0xF0 && !(id & 15)) { /* (a car's root) */
            have_root = 1;
            /* the ice: the root's third child is the game's record of this car (carFreezeBuild), shared as it is */
            uint32_t ice = kids(s) > 2 ? mem_r32(&M.cpu, s + 0x20) : 0, recs = groups() + 0xF08;
            if (kids(o) > 2 && ice >= recs && ice < recs + 264 * KEYS) mem_w32(&M.cpu, o + 0x20, ice);
            /* the damage stages: the root's first child, a select without an id (carChoiceRegisterGroup) */
            uint32_t a = kids(s) ? mem_r32(&M.cpu, kid_at(s, 0)) : 0, b = kids(o) ? mem_r32(&M.cpu, kid_at(o, 0)) : 0;
            if (ram(a) && ram(b) && mem_r8(&M.cpu, a) == 9 && mem_r8(&M.cpu, b) == 9 && !mem_r16(&M.cpu, b + 2)) add_pair(c, a, b, 9);
        }
    }
    if (!have_root) return 0;
    for (int i = 0; i < nnamed[1]; i++) { /* the mesh whose palette the invisibility fades: which image's */
        uint32_t m = named[1][i].node, p = named[1][i].type == 0 && (named[1][i].id & 15) == 8 ? mem_r32(&M.cpu, m + 0x0C) : 0;
        if (!p || !(mem_r8(&M.cpu, p) & 0x7F) || c->fade.used) continue;
        uint16_t id = mem_r16(&M.cpu, p + 16 + 4u * mem_r8(&M.cpu, p + 1) + 2);
        int x = (id & 0x3F) * 16, y = id >> 6;
        uint32_t e = tms + 16 + 4u * (uint32_t)count;
        for (int k = 0; k < count; e += 4 + mem_r32(&M.cpu, e), k++) {
            if (im[k].cx != x || im[k].cy != y || !(mem_r32(&M.cpu, e + 8) & 8)) continue;
            c->fade.used = 1, c->fade.bank = BANK + bank, c->fade.x = x, c->fade.y = y;
            c->fade.n = (mem_r32(&M.cpu, e + 8) & 7) == 0 ? 16 : 256;
            for (int q = 0; q < c->fade.n; q++) c->fade.color[q] = mem_r16(&M.cpu, e + 24 + 2u * (uint32_t)q);
            break;
        }
    }
    room_at = (hi + 3) & ~3u;
    return 1;
}

static void sync_nodes(const Copy *c) /* what the game changed in the skin's nodes, into the copy's */
{
    for (int i = 0; i < c->pairs; i++) {
        const Pair *p = &c->pair[i];
        uint32_t s = p->skin, o = p->copy;
        switch (p->type) {
        case 1: mem_w8(&M.cpu, o + 0x15, mem_r8(&M.cpu, s + 0x15)); break;
        case 3: { /* the frame (one that advances as it is drawn: the copy's own) */
            if (!mem_r8(&M.cpu, o + 0x12)) break;
            int n = mem_r8(&M.cpu, o + 0x0B), f = mem_r8(&M.cpu, s + 0x0C);
            if (n) mem_w8(&M.cpu, o + 0x0C, (uint8_t)(f < n ? f : n - 1));
            break;
        }
        case 4: case 5: {
            uint32_t t = trans_at(p->type), flags = p->type == 4 ? 0x13u : 0x27u;
            if (p->type == 5 && (mem_r16(&M.cpu, o + 2) & 15) == 3) { /* the shadow: posed whole (carBodyPoseUpdate) */
                for (uint32_t k = 4; k < 0x24; k += 4) mem_w32(&M.cpu, o + k, mem_r32(&M.cpu, s + k));
                break;
            }
            for (uint32_t k = 0; k < 3; k++)
                mem_w32(&M.cpu, o + t + 4 * k, (uint32_t)(p->c0[k] + (int32_t)mem_r32(&M.cpu, s + t + 4 * k) - p->t0[k]));
            if (p->type == 5) for (uint32_t k = 0; k < 18; k += 2) mem_w16(&M.cpu, o + 4 + k, mem_r16(&M.cpu, s + 4 + k));
            mem_w8(&M.cpu, o + flags, mem_r8(&M.cpu, s + flags));
            break;
        }
        case 9: {
            int n = mem_r8(&M.cpu, o + 0x06), f = mem_r8(&M.cpu, s + 0x07);
            mem_w8(&M.cpu, o + 0x07, (uint8_t)(n && f >= n ? n - 1 : f));
            break;
        }
        }
    }
}
static void sync_fade(Copy *c, uint32_t key) /* the invisibility's fade (clutAnimStepFade): entries gone from the first on */
{
    Clut *f = &c->fade;
    if (!f->used) return;
    const uint32_t a0 = GA(0x80197FE8u); /* clutAnimRunning */
    int gone = 0, from = 0;
    for (uint32_t i = 0; i < CLUT_ANIMS; i++) {
        uint32_t a = a0 + 0x424u * i, def = mem_r32(&M.cpu, a) ? mem_r32(&M.cpu, a + 0x20) : 0;
        if (!def || mem_r16(&M.cpu, def) != key + 8 || mem_r32(&M.cpu, def + 4) != 2) continue;
        int pos = (int)mem_r32(&M.cpu, a + 4), tick = (int)mem_r32(&M.cpu, a + 0x0C), last = (int)mem_r32(&M.cpu, a + 0x1C);
        int at = last > 0 ? pos * f->n / last : f->n;
        if (at > f->n || pos >= last) at = f->n;
        if (tick == 2) from = at, gone = f->n; /* (coming back) */
        else gone = tick == 1 ? f->n : at;
        break;
    }
    int now = gone << 9 | from;
    if (now == f->faded) return;
    f->faded = now;
    const uint32_t row = ROOM_END - 0x100 - TMS_MAX;
    for (int q = 0; q < f->n; q++) mem_w16(&M.cpu, row + 2u * (uint32_t)q, q >= from && q < gone ? 0 : f->color[q]);
    upload(f->bank, f->x, f->y, f->n, 1, row);
}

static struct { uint32_t at, was; } put[320 + WORLD_MODELS + KEYS];
static int nput;
static uint32_t copy_of(const Copy *c, uint32_t node) /* 0: none */
{
    if (!node || node < c->lo || node > c->hi) return 0;
    for (int k = 0; k < c->pairs; k++) if (c->pair[k].skin == node) return c->pair[k].copy;
    return 0;
}
static void swap(const Copy *c, uint32_t at)
{
    uint32_t was = mem_r32(&M.cpu, at), to = copy_of(c, was);
    if (!to || nput == (int)(sizeof put / sizeof put[0])) return;
    put[nput].at = at, put[nput++].was = was;
    mem_w32(&M.cpu, at, to);
}
static int cycle(void) /* tests: TM2PC_TEST_SKIN_CYCLE=n: each such car another of its car's skins every n VBlanks */
{
    static int n = -1;
    if (n < 0) n = getenv("TM2PC_TEST_SKIN_CYCLE") ? atoi(getenv("TM2PC_TEST_SKIN_CYCLE")) : 0;
    return n;
}
static int original_on(void)
{
    static int test = -2; /* tests: TM2PC_TEST_SKINS_ORIGINAL=1 other players', 2 this player's too */
    if (test == -2) test = getenv("TM2PC_TEST_SKINS_ORIGINAL") ? atoi(getenv("TM2PC_TEST_SKINS_ORIGINAL")) : 0;
    if (cycle() || test < 0) return 0; /* (-1: shown, in TV too) */
    int replay_playing(void), replay_live(void); /* replay.c */
    return test ? test : tv_on() || (replay_playing() && !replay_live() && !mods_replay_skins()) ? 2 : mods_skins_original(); /* (OpenTM2 TV: every skin its normal car, the user's 2026-12-28) */
}

static int drawn_on(void) /* some car is drawn from a copy */
{
    for (int i = 0; i < COPIES; i++) if (copies[i].ok) return 1;
    return 0;
}

/* debrisStartBurst: a car blown up. The game lists its meshes, at most 16, in a free burst (renderDrawObjectUnculled into
 * lightCurrentSet: no camera, no packets). For a skin drawn as its original car, the same once more with the copy into
 * this file's room; the game's own burst, its random numbers, and lightCurrentSet stay as they were. */
void F_8014BAD4_orig(CPU *c);
void vp_DebrisStartBurst(CPU *c)
{
    const uint32_t obj = c->r[4], bursts = GA(0x801A3E70u), set = GA(0x801810F0u);
    int b = 0;
    while (b < BURSTS && mem_r32(c, bursts + BURST_SIZE * (uint32_t)b)) b++; /* (debrisFreeBurst's: the first free one) */
    F_8014BAD4_orig(c);
    if (b == BURSTS || !ram(obj) || !drawn_on()) return;
    burst[b].n = 0;
    const uint32_t f = bursts + BURST_SIZE * (uint32_t)b, f2 = ROOM + BURST_SIZE * (uint32_t)b, model = mem_r32(c, obj + OBJ_MODEL);
    if (!mem_r32(c, f)) return;
    for (int i = 0; i < COPIES; i++) {
        uint32_t to = copies[i].ok ? copy_of(&copies[i], model) : 0;
        if (!to) continue;
        uint32_t was = mem_r32(c, set);
        sync_nodes(&copies[i]);
        for (uint32_t a = 0; a < BURST_SIZE; a += 4) mem_w32(c, f2 + a, 0);
        mem_w32(c, set, f2);
        mem_w32(c, obj + OBJ_MODEL, to);
        guest_call(GA(0x801514B8u), obj, 0, 0, 0);
        mem_w32(c, obj + OBJ_MODEL, model);
        mem_w32(c, set, was);
        burst[b].n = (int)mem_r32(c, f + 4);
        for (uint32_t a = 0; a < BURST_SIZE - BURST_PIECES; a += 4) burst[b].piece[a / 4] = mem_r32(c, f + BURST_PIECES + a);
        if (getenv("TM2PC_MODS_DEBUG"))
            fprintf(stderr, "mods: a burst of %d pieces, its original car's %d\n", burst[b].n, (int)mem_r32(c, f2 + 4));
        return;
    }
}
uint32_t skin_original_burst(uint32_t f) /* (fixes.c vp_FxDebrisDraw) the burst to draw in place of f, 0: f itself */
{
    const uint32_t bursts = GA(0x801A3E70u), b = (f - bursts) / BURST_SIZE, f2 = ROOM + BURST_SIZE * b;
    if (f < bursts || b >= BURSTS || !burst[b].n || !drawn_on() || burst[b].n != (int)mem_r32(&M.cpu, f + 4)) return 0;
    int n = burst[b].n < 16 ? burst[b].n : 16;
    for (int a = 0; a < 5 * n; a++) /* (another burst there since, a rollback's or a joined match's: its own pieces) */
        if (burst[b].piece[a] != mem_r32(&M.cpu, f + BURST_PIECES + 4u * (uint32_t)a)) return 0;
    if (!mem_r32(&M.cpu, f2 + 4)) return 0;
    for (uint32_t a = 0; a < BURST_PIECES; a += 4) if (a != 4) mem_w32(&M.cpu, f2 + a, mem_r32(&M.cpu, f + a)); /* where it is now */
    return f2;
}
int replay_old_skins(void); /* replay.c: the replay on is from before: its skins' models are in its state */
int mod_cars_count(void); /* mod_cars.c */
void vp_skins_view(int before) /* (four.c, round each renderScene) */
{
    if (!before) {
        for (int i = nput; i-- > 0;) mem_w32(&M.cpu, put[i].at, put[i].was);
        nput = 0;
        return;
    }
    const int test = original_on(), in_state = state_in && replay_old_skins();
    if (!mod_cars_count() || !groups()) return;
    static uint32_t images = 1;
    if (images == 1) images = port_sym("portDmdImages");
    if (!images) return;
    const uint32_t pool = GA(0x8019A950u);
    int objs = (int)mem_r32(&M.cpu, GA(0x801810DCu));
    objs = objs < 0 ? 0 : objs > 320 ? 320 : objs;
    int mod_of_slot(int slot), mod_cars_group_number(int g); /* mod_cars.c */
    int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)), humans_slot(int h);
    uint32_t tried = 0; /* (groups seen this view) */
    for (int slot = 0; slot < 64; slot++) { /* (TM2_CAR_SLOT_CAP: a Minion has two) */
        int m = mod_of_slot(slot);
        const Mod *mod = m >= 0 ? mods_get(m) : NULL;
        if (!mod || mod->kind != MOD_SKIN) continue;
        int mine = 0;
        for (int h = 0; h < humans && h < CARS_HUMANS_MAX; h++)
            if ((int16_t)mem_r16(&M.cpu, HUMAN_REC(h) + 4) == slot && humans_slot(h) >= 0) mine = 1;
        /* its own look, unless it is not here or not wanted (this machine's players see the skin they chose) */
        const Mod *skin = mod->stand_in || (test && !(mine && test < 2)) ? NULL : mod;
        if (!skin && !in_state) continue; /* (the match's car as it is) */
        int group = (int)mem_r32(&M.cpu, groups() + 4u * (uint32_t)slot);
        uint32_t key = mem_r32(&M.cpu, groups() + 0x100 + 4u * (uint32_t)slot);
        uint32_t base = group > 0 && group < 64 ? mem_r32(&M.cpu, images + 4u * (uint32_t)group) : 0;
        if (!ram(base) || !key || (group < 32 && (tried >> group & 1))) continue;
        if (group < 32) tried |= 1u << group;
        int team = vp_slot_paint(slot);
        Copy *c = NULL, *room = NULL;
        for (int i = 0; i < COPIES; i++) {
            if (copies[i].base == base) c = &copies[i];
            if (!copies[i].base && !room) room = &copies[i];
        }
        int number = mod_cars_group_number(group);
        if (cycle()) {
            int mod_skins_of(int base, int *out, int max), mod_car_mod(int k), of[64], n = mod_skins_of(mod->base, of, 64);
            if (n) number = of[M.vblanks / (unsigned)cycle() % (unsigned)n], skin = mod = mods_get(mod_car_mod(number));
        }
        if (c && (c->number != number || c->team != team || c->disc != !skin)) { /* (another car loaded there, another team: all made again) */
            skin_original_drop();
            c = NULL, room = &copies[0];
        }
        if (!c) {
            if (!(c = room)) continue;
            memset(c, 0, sizeof *c);
            c->base = base, c->number = number, c->team = team, c->fade.faded = 0, c->disc = !skin;
            c->ok = make(c, key, mod->base, skin);
            fprintf(stderr, "mods: %s drawn %s%s (slot %d, team %d, %d nodes)\n", mod->name, skin ? "over its car" : "as its original car",
                    c->ok ? "" : ": not made, the match's look instead", slot, team, c->pairs);
            if (getenv("TM2PC_MODS_DEBUG"))
                for (int i = 0; i < c->pairs; i++)
                    fprintf(stderr, "mods:   node %u type %d\n", mem_r16(&M.cpu, c->pair[i].copy + 2), c->pair[i].type);
        }
        if (!c->ok) continue;
        sync_nodes(c);
        sync_fade(c, key);
        for (int i = 0; i < objs; i++) {
            swap(c, pool + OBJ * (uint32_t)i + OBJ_MODEL);
        }
        /* the shadow: in the list of world models, and the car's own word for it (the shadow's sorting reads both) */
        const uint32_t world = GA(0x801A4E1Cu);
        const int had = nput;
        for (uint32_t i = 0; i < (world == 0x801A4E1Cu ? 20u : (uint32_t)WORLD_MODELS); i++) swap(c, world + 4 * i);
        swap(c, groups() + 0x3C8 + 4 * (key >> 4));
        if (nput - had == 2 && !c->shadow) { /* (told once) */
            c->shadow = 1;
            if (getenv("TM2PC_MODS_DEBUG")) fprintf(stderr, "mods: %s's shadow is its original car's\n", mod->name);
        }
    }
}
