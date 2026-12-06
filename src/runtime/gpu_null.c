/* Null GPU backend: VRAM in host memory, drawing commands only counted.
 * Used for headless runs and tests. */
#include <stdlib.h>
#include <string.h>
#include "gpu_backend.h"

static uint16_t vram[512][1024];
unsigned long long gpu_null_draws;

static int init(void) { return 1; }
static void command(const uint32_t *words, int count) { (void)words; (void)count; gpu_null_draws++; }

static void upload(int x, int y, int w, int h, const uint16_t *p)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            vram[(y + j) & 511][(x + i) & 1023] = p[j * w + i];
}

static void download(int x, int y, int w, int h, uint16_t *p)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            p[j * w + i] = vram[(y + j) & 511][(x + i) & 1023];
}

static void copy(int sx, int sy, int dx, int dy, int w, int h)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            vram[(dy + j) & 511][(dx + i) & 1023] = vram[(sy + j) & 511][(sx + i) & 1023];
}

static void fill(int x, int y, int w, int h, uint32_t c)
{
    uint16_t v = (uint16_t)(((c >> 3) & 0x1F) | (((c >> 11) & 0x1F) << 5) | (((c >> 19) & 0x1F) << 10));
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            vram[(y + j) & 511][(x + i) & 1023] = v;
}

static void gp1(uint32_t word) { (void)word; }
static void vblank(void) { }

static int capture(const char *path, int whole_vram) { (void)path; (void)whole_vram; return 0; }

/* Texture banks (as PSY-Z's, 1..127, each a VRAM of its own, made as first written): only for a dedicated server
 * (gpu_null_banks_on, main.c), whose players' renderers have them: the game's choices that depend on banks (cars_banks:
 * any mix of cars, room for a boss) and the state's layout (net/game_tm2.c devices_save) the same as theirs. Tests
 * without a window keep none, as before. */
int gpu_null_banks_on;
enum { NULL_BANKS = 128 };
static uint16_t *bank_vram[NULL_BANKS];
static void upload_bank(int b, int x, int y, int w, int h, const uint16_t *p)
{
    if (b <= 0) { upload(x, y, w, h, p); return; }
    if (b >= NULL_BANKS || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > 1024 || y + h > 512) return;
    if (!bank_vram[b] && !(bank_vram[b] = calloc(1024 * 512, sizeof(uint16_t)))) return;
    for (int j = 0; j < h; j++) memcpy(&bank_vram[b][(size_t)(y + j) * 1024 + x], &p[(size_t)j * w], (size_t)w * 2);
}
static void download_bank(int b, int x, int y, int w, int h, uint16_t *p)
{
    if (b <= 0) { download(x, y, w, h, p); return; }
    if (b >= NULL_BANKS || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > 1024 || y + h > 512) return;
    for (int j = 0; j < h; j++) {
        if (bank_vram[b]) memcpy(&p[(size_t)j * w], &bank_vram[b][(size_t)(y + j) * 1024 + x], (size_t)w * 2);
        else memset(&p[(size_t)j * w], 0, (size_t)w * 2);
    }
}
static int banks(void) { return gpu_null_banks_on; }

const GpuBackend gpu_null_backend = {"null", init, command, upload, download, copy, fill, gp1, vblank, capture, NULL,
                                     upload_bank, download_bank, banks, NULL, NULL};
