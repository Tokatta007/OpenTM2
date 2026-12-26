/* Moving pictures on a mod arena's surfaces (arena.ini's animN lines, mod_arena.c): screens, signs, water, lights, as in
 * TM3's and TM4's arenas. The frames are TIMs in the arena's anim.tms (a "PSXT" container as arena.tms: FILE_FORMATS.md
 * 3), each at the VRAM place of the arena picture it stands in for (its pixels' x, y, w, h and its CLUT's), in that
 * picture's own format. They are kept in memory and the one due is copied over the picture as the match's clock runs:
 * frame (clock x fps / 60) mod count. No VRAM of their own, no converting here: the arena's maker (the editor) writes
 * them ready. Pictures only, no match state (each machine draws its own; a re-run draws nothing). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/gpu_backend.h"
#include "mod_arena.h"

uint64_t vp_gv(void);
void hdtex_vram_written(int x, int y, int w, int h);

enum { FRAMES_MAX = 1024, FILE_MAX = 8 * 1024 * 1024 };
typedef struct { int px, py, pw, ph, cx, cy, cw, ch; const uint16_t *pix, *clut; } Frame;
static struct {
    char dir[600];          /* the arena it was read for ("" none) */
    uint8_t *file;
    int frames;
    Frame frame[FRAMES_MAX];
    int shown[MOD_ARENA_ANIMS]; /* the frame each animation shows (-1: none yet) */
} A;

static uint32_t u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void read_file(const char *dir)
{
    free(A.file);
    memset(&A, 0, sizeof A);
    snprintf(A.dir, sizeof A.dir, "%s", dir);
    for (int i = 0; i < MOD_ARENA_ANIMS; i++) A.shown[i] = -1;
    char path[700];
    snprintf(path, sizeof path, "%sanim.tms", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 16 || n > FILE_MAX || !(A.file = malloc((size_t)n)) || fread(A.file, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(A.file), A.file = NULL;
        fprintf(stderr, "mod arena: anim.tms not read (at most %d MB)\n", FILE_MAX >> 20);
        return;
    }
    fclose(f);
    const uint8_t *p = A.file, *end = A.file + n;
    uint32_t count = u32(p + 12);
    if (u32(p) != 0x50535854u || count > FRAMES_MAX || 16 + 4ull * count > (uint64_t)n) {
        fprintf(stderr, "mod arena: anim.tms is not a texture file of the game's (TMS)\n");
        return;
    }
    p += 16 + 4 * count;
    for (uint32_t i = 0; i < count; i++) {
        if (p + 12 > end) break;
        uint32_t size = u32(p);
        const uint8_t *t = p + 4, *te = t + size;
        p = te;
        if (size < 8 || te > end || u32(t) != 0x10) break;
        uint32_t flags = u32(t + 4);
        Frame fr = {0};
        const uint8_t *b = t + 8;
        if (flags & 8) { /* its CLUT */
            uint32_t len = u32(b);
            if (len < 12 || b + len > te) break;
            fr.cx = u16(b + 4), fr.cy = u16(b + 6), fr.cw = u16(b + 8), fr.ch = u16(b + 10);
            if (12 + 2ull * fr.cw * fr.ch > len) break;
            fr.clut = (const uint16_t *)(b + 12);
            b += len;
        }
        if (b + 12 > te) break;
        uint32_t len = u32(b);
        fr.px = u16(b + 4), fr.py = u16(b + 6), fr.pw = u16(b + 8), fr.ph = u16(b + 10);
        if (len < 12 || b + len > te || 12 + 2ull * fr.pw * fr.ph > len || fr.px + fr.pw > 1024 || fr.py + fr.ph > 512) break;
        if (fr.clut && (fr.cx + fr.cw > 1024 || fr.cy + fr.ch > 512)) break;
        fr.pix = (const uint16_t *)(b + 12);
        A.frame[A.frames++] = fr;
    }
    fprintf(stderr, "mod arena: anim.tms, %d frames\n", A.frames);
}

void mod_anims_round(void) { for (int i = 0; i < MOD_ARENA_ANIMS; i++) A.shown[i] = -1; } /* (the arena's own pictures back) */
/* each VBlank of a match (vp_battle_frame): every animation's frame due, copied over its picture when it changes */
void mod_anims_frame(void)
{
    const MaAnim *an;
    int n = mod_arena_anims(&an);
    if (!n || !gpu_backend || !gpu_backend->upload) return;
    if (strcmp(A.dir, mod_arena_dir())) read_file(mod_arena_dir());
    if (!A.frames) return;
    const uint64_t t = vp_gv();
    for (int k = 0; k < n; k++) {
        const MaAnim *a = &an[k];
        if (a->first < 1 || a->count < 1 || a->first - 1 + a->count > A.frames) continue;
        int due = a->first - 1 + (int)((t * (uint64_t)a->fps / 60) % (uint64_t)a->count);
        if (due == A.shown[k]) continue;
        A.shown[k] = due;
        const Frame *f = &A.frame[due];
        if (f->clut) gpu_backend->upload(f->cx, f->cy, f->cw, f->ch, f->clut);
        gpu_backend->upload(f->px, f->py, f->pw, f->ph, f->pix);
        hdtex_vram_written(f->px, f->py, f->pw, f->ph);
    }
}
