/* Sound loops of a mod arena (arena.ini's loopN lines; the level editor's request 14): a WAV of the arena's own playing
 * over and over at a place, as TM4's Carnival ghosts, louder as a player's camera comes near.
 *
 * The game's SPU has no room for an arena's own samples, and its voices belong to its sound driver, so the loops are
 * mixed here and played through an audio stream of the port's beside the game's. Each battle frame (vp_battle_frame)
 * the stream is topped up to about a tenth of a second: when the battle stops (the pause, the menus, the results) it
 * runs dry and goes quiet by itself. Volume: the loop's own (1-100) x the Sound effects setting x the distance's,
 * from the nearest of the local players' cameras (as the game's sounds: sndListenerTransform's views), full at the
 * place, falling to nothing at `range`; the pan from where it is in that camera's view.
 *
 * Sounds are no match state: nothing here is kept, hashed, or the same on every machine.
 * Tests: TM2PC_LOOP_DUMP=<file.wav> writes the mix as it's played (also without a sound device). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mod_arena.h"
#include "mods.h"

uint32_t port_sym(const char *name);
void audio_get_volumes(int *music, int *effects); /* runtime/cd_audio.c */

enum { RATE = 44100, AHEAD = 4410, LOOP_SECONDS = 30 };
static struct {
    char dir[600];          /* the arena they were read for */
    int count;
    ModWav wav[MOD_ARENA_LOOPS];
    int64_t at[MOD_ARENA_LOOPS]; /* its place in the file, 1/65536 samples */
    int gain_l[MOD_ARENA_LOOPS], gain_r[MOD_ARENA_LOOPS]; /* now, 0-32768 */
} lp;
static SDL_AudioStream *stream;
static FILE *dump;
static uint32_t dump_frames;

static void dump_header(void)
{
    uint32_t data = dump_frames * 4, riff = 36 + data, rate = RATE, br = RATE * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
    fseek(dump, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, dump); fwrite(&riff, 4, 1, dump); fwrite("WAVEfmt ", 1, 8, dump); fwrite(&fmt, 4, 1, dump);
    fwrite(&pcm, 2, 1, dump); fwrite(&ch, 2, 1, dump); fwrite(&rate, 4, 1, dump); fwrite(&br, 4, 1, dump);
    fwrite(&align, 2, 1, dump); fwrite(&bits, 2, 1, dump); fwrite("data", 1, 4, dump); fwrite(&data, 4, 1, dump);
    fseek(dump, 0, SEEK_END);
}

static void unload(void)
{
    for (int k = 0; k < MOD_ARENA_LOOPS; k++) mod_wav_free(&lp.wav[k]);
    memset(&lp, 0, sizeof lp);
}
static void load(const MaLoop *l, int n)
{
    unload();
    snprintf(lp.dir, sizeof lp.dir, "%s", mod_arena_dir());
    lp.count = n;
    for (int k = 0; k < n; k++) {
        char path[700], why[80];
        if (!l[k].file[0] || !l[k].range) continue;
        snprintf(path, sizeof path, "%s%s", lp.dir, l[k].file);
        if (!mod_wav_read(path, &lp.wav[k], LOOP_SECONDS, why, sizeof why)) {
            fprintf(stderr, "mod arena: loop%d: %s %s\n", k + 1, l[k].file, why);
            memset(&lp.wav[k], 0, sizeof lp.wav[k]);
        }
    }
}

/* the distance's volume (0-32768) and the pan (-4096 left .. 4096 right) from the nearest local camera */
static void locate(const int at[3], int range, int *gain, int *pan)
{
    static uint32_t local = 1;
    if (local == 1) local = port_sym("portLocalHuman");
    int64_t best = -1;
    int best_pan = 0;
    for (int v = 0; v < 4; v++) {
        if (v >= 2 && (!local || (int32_t)guest_call(local, (uint32_t)v, 0, 0, 0) < 0)) continue;
        uint32_t eye = guest_call(GA(0x80156694u), (uint32_t)v, 0, 0, 0), mat = guest_call(GA(0x801566B0u), (uint32_t)v, 0, 0, 0);
        int64_t d[3];
        for (uint32_t i = 0; i < 3; i++) d[i] = (int64_t)at[i] + (int32_t)mem_r32(&M.cpu, eye + 4 * i);
        int64_t dist2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (best >= 0 && dist2 >= best) continue;
        best = dist2;
        int64_t x = 0;
        for (uint32_t j = 0; j < 3; j++) x += (int16_t)mem_r16(&M.cpu, mat + 2 * j) * d[j];
        x /= 4096;
        int64_t dist = (int64_t)SDL_sqrt((double)dist2);
        best_pan = dist > 0 ? (int)(x * 4096 / dist) : 0;
    }
    int64_t dist = best < 0 ? range : (int64_t)SDL_sqrt((double)best);
    int64_t f = dist >= range ? 0 : (range - dist) * 32768 / range;
    *gain = (int)(f * f / 32768);
    *pan = best_pan < -4096 ? -4096 : best_pan > 4096 ? 4096 : best_pan;
}

void sound_loops_frame(void)
{
    const MaLoop *l;
    int n = mod_arena_loops(&l);
    if (!n) { if (lp.count) unload(); return; }
    if (!lp.count || strcmp(lp.dir, mod_arena_dir())) load(l, n);
    static int dump_tried;
    if (!dump_tried) {
        dump_tried = 1;
        const char *d = getenv("TM2PC_LOOP_DUMP");
        if (d && (dump = fopen(d, "wb")) != NULL) dump_header();
    }
    if (!stream && !dump) {
        static int tried;
        if (tried) return;
        tried = 1;
        const SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, RATE};
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!stream) { fprintf(stderr, "mod arena: no sound for its loops: %s\n", SDL_GetError()); return; }
        SDL_ResumeAudioStreamDevice(stream);
    }
    int music, effects;
    audio_get_volumes(&music, &effects);
    int64_t master = (int64_t)effects * effects * 32768 / 10000 * 841 / 1000; /* (cd_audio.c's effects gain and trim) */
    for (int k = 0; k < n; k++) {
        if (!lp.wav[k].pcm) continue;
        int g, pan;
        locate(l[k].at, l[k].range, &g, &pan);
        int64_t v = (int64_t)g * l[k].volume / 100 * master / 32768;
        lp.gain_l[k] = (int)(v * (pan > 0 ? 4096 - pan / 2 : 4096) / 4096); /* (the far side half as loud at the edge) */
        lp.gain_r[k] = (int)(v * (pan < 0 ? 4096 + pan / 2 : 4096) / 4096);
        static int debug = -1;
        if (debug < 0) debug = getenv("TM2PC_MODS_DEBUG") != NULL;
        if (debug && M.vblanks % 120 < 2)
            fprintf(stderr, "loop %d: VBlank %llu, distance's volume %d, pan %d: left %d, right %d (of 32768)\n", k + 1,
                    (unsigned long long)M.vblanks, g, pan, lp.gain_l[k], lp.gain_r[k]);
    }
    /* topped up to AHEAD frames queued (the dump: a frame's worth, 1/30 s) */
    int want = stream ? AHEAD - SDL_GetAudioStreamQueued(stream) / 4 : RATE / 30;
    if (want <= 0) return;
    if (want > AHEAD) want = AHEAD;
    static short out[2 * AHEAD];
    static int mix[2 * AHEAD];
    memset(mix, 0, sizeof(int) * 2 * (size_t)want);
    for (int k = 0; k < n; k++) {
        const ModWav *w = &lp.wav[k];
        if (!w->pcm || (!lp.gain_l[k] && !lp.gain_r[k])) {
            if (w->pcm) lp.at[k] = (lp.at[k] + (int64_t)want * w->rate * 65536 / RATE) % ((int64_t)w->frames * 65536);
            continue;
        }
        int64_t step = (int64_t)w->rate * 65536 / RATE, end = (int64_t)w->frames * 65536, at = lp.at[k];
        for (int i = 0; i < want; i++) {
            int s = w->pcm[at >> 16];
            mix[2 * i] += (int)((int64_t)s * lp.gain_l[k] / 32768);
            mix[2 * i + 1] += (int)((int64_t)s * lp.gain_r[k] / 32768);
            if ((at += step) >= end) at -= end;
        }
        lp.at[k] = at;
    }
    for (int i = 0; i < 2 * want; i++) out[i] = (short)(mix[i] < -32768 ? -32768 : mix[i] > 32767 ? 32767 : mix[i]);
    if (stream) SDL_PutAudioStreamData(stream, out, want * 4);
    if (dump) {
        fwrite(out, 4, (size_t)want, dump);
        dump_frames += (uint32_t)want;
        if ((dump_frames & 0x3FFF) < (uint32_t)want) { dump_header(); fflush(dump); }
    }
}
