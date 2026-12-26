/* OpenTM2 --encode-music <cd audio> <out.wav>: raw CD audio (44.1 kHz, stereo, 16-bit) as a 4-bit IMA ADPCM WAV, about a
 * quarter of its size, so a mod's music.wav stays small enough to share (mods/mod_files.c: 16 MB a file). For
 * tools/tm1/music.py, which reads the tracks from the player's own disc. SDL_LoadWAV reads it back (music.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int16_t ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130,
    143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282,
    1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
    9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t ima_index[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

typedef struct { int value, index; } Ima;
static int ima_encode(Ima *s, int sample)
{
    int step = ima_step[s->index], diff = sample - s->value, code = 0, got = step >> 3;
    if (diff < 0) code = 8, diff = -diff;
    if (diff >= step) code |= 4, diff -= step, got += step;
    if (diff >= step >> 1) code |= 2, diff -= step >> 1, got += step >> 1;
    if (diff >= step >> 2) code |= 1, got += step >> 2;
    s->value += code & 8 ? -got : got;
    if (s->value > 32767) s->value = 32767;
    if (s->value < -32768) s->value = -32768;
    s->index += ima_index[code & 7];
    if (s->index < 0) s->index = 0;
    if (s->index > 88) s->index = 88;
    return code;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xFFFF), put16(p + 2, v >> 16); }

enum { BLOCK = 2048, PER_BLOCK = (BLOCK - 8) / 8 * 8 + 1 }; /* stereo: 4 bytes a channel, then 4 bytes (8 samples) each in turn */
int music_encode(const char *in_path, const char *out_path)
{
    FILE *in = fopen(in_path, "rb"), *out = in ? fopen(out_path, "wb") : NULL;
    if (!out) {
        fprintf(stderr, "--encode-music: cannot open %s\n", in ? out_path : in_path);
        if (in) fclose(in);
        return 0;
    }
    uint8_t h[60] = {0};
    fwrite(h, 1, sizeof h, out); /* (the header, once the length is known) */
    static int16_t pcm[PER_BLOCK][2];
    uint32_t frames = 0, data = 0;
    Ima s[2] = {{0, 0}, {0, 0}};
    int ok = 1;
    for (;;) {
        size_t n = fread(pcm, 4, PER_BLOCK, in);
        if (!n) break;
        frames += (uint32_t)n;
        memset(pcm + n, 0, (PER_BLOCK - n) * 4);
        uint8_t b[BLOCK] = {0};
        for (int c = 0; c < 2; c++) {
            s[c].value = pcm[0][c];
            put16(b + 4 * c, (uint16_t)pcm[0][c]);
            b[4 * c + 2] = (uint8_t)s[c].index;
        }
        uint8_t *p = b + 8;
        for (int at = 1; at < PER_BLOCK; at += 8)
            for (int c = 0; c < 2; c++)
                for (int k = 0; k < 8; k += 2) {
                    int lo = ima_encode(&s[c], pcm[at + k][c]);
                    *p++ = (uint8_t)(lo | ima_encode(&s[c], pcm[at + k + 1][c]) << 4);
                }
        ok &= fwrite(b, 1, BLOCK, out) == BLOCK;
        data += BLOCK;
    }
    memcpy(h, "RIFF", 4), put32(h + 4, 52 + data), memcpy(h + 8, "WAVEfmt ", 8), put32(h + 16, 20);
    put16(h + 20, 0x11), put16(h + 22, 2), put32(h + 24, 44100), put32(h + 28, (uint32_t)(44100.0 * BLOCK / PER_BLOCK));
    put16(h + 32, BLOCK), put16(h + 34, 4), put16(h + 36, 2), put16(h + 38, PER_BLOCK);
    memcpy(h + 40, "fact", 4), put32(h + 44, 4), put32(h + 48, frames);
    memcpy(h + 52, "data", 4), put32(h + 56, data);
    rewind(out);
    ok &= fwrite(h, 1, sizeof h, out) == sizeof h && frames > 0;
    fclose(in);
    ok &= fclose(out) == 0;
    if (!ok) { remove(out_path); fprintf(stderr, "--encode-music: %s could not be written\n", out_path); }
    else printf("%s: %.1f seconds\n", out_path, frames / 44100.0);
    return ok;
}
