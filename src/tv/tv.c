/* OpenTM2 TV (the user's 2026-12-28): a replay drawn into a 60 FPS video file, picture and sound, however slow the PC is
 * (docs/TV.md): OpenTM2 --tv <replay.tm2r> <video.mp4>.
 *
 * While it writes, the game's display time is the video's own clock: it stands still while a picture is drawn, and goes
 * on a sixtieth of a second with each one written. The pacing (main.c), the in-between pictures (vplus/interp.c) and the
 * cameras placed by the clock read it (rt_now_ns), so each is drawn for the exact moment it will be seen. The sound is
 * taken from the sound chip by the same clock, 735 samples a picture, instead of by the audio device.
 *
 * ffmpeg (on the PATH, or TM2PC_FFMPEG) encodes the pictures as they come (its standard input); the sound goes to a .wav
 * beside the video, and the two are joined at the end. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <psyz.h>
#include <psyz/audio.h>
#include <psyz/spu.h>
#include <psyz/video.h>
#include "runtime/runtime.h"
#include "settings.h"
#include "tv/tv.h"

enum { FPS = 60, RATE = 44100, SAMPLES = RATE / FPS };

static struct {
    char out[900], pictures[920], sound[920];
    int on, failed, warm, battle, volume; /* warm: waiting for the cinematic camera, nothing written; battle: it has begun */
    uint64_t clock;   /* the video's time, ns, from the real time it began */
    uint64_t begun, pictures_n, dropped;
    uint64_t base, base_n; /* the next picture's time: from here, base_n pictures on at the speed */
    int rate; /* the battle's speed, percent */
    SDL_Process *enc;
    SDL_IOStream *in;
    FILE *wav;
    uint32_t wav_n;
    unsigned char *last; /* the last picture shown (a gap repeats it) */
    size_t last_n;
    int w, h;
    uint64_t real_from;
} T;

int tv_wanted(void) { return T.out[0] != 0; }
int tv_on(void) { return T.on; }
void tv_want(const char *out) { snprintf(T.out, sizeof T.out, "%s", out); }
static uint32_t seed = 2012;
void tv_seed(void) /* (others in every video, of the same replay too: the user's 2026-12-28) */
{
    seed = getenv("TM2PC_TV_SEED") ? (uint32_t)atoi(getenv("TM2PC_TV_SEED")) : (uint32_t)(SDL_GetPerformanceCounter() * 2654435761u >> 8) & 0x7FFFFFFF;
    fprintf(stderr, "tv: the shots' seed %u (TM2PC_TV_SEED: the same ones again)\n", seed);
}
int tv_random(int n)
{
    uint32_t s = seed;
    seed = s = s * 1103515245u + 12345u;
    return n > 0 ? (int)((s >> 16) & 0x7FFF) % n : 0;
}
/* The video's picture settings, whatever this computer's are (for this run, not saved). Wobble None above all: at Smooth
 * the close shots bent the textures, and what is nearer than half the lens's length is where the PS1 put it: Mr. Grimm's
 * helmet flew off his shoulders (the user's 2026-12-28). Tests: TM2PC_TV_OWN_VIDEO=1, the file's settings kept */
static void picture_settings(void)
{
    if (getenv("TM2PC_TV_OWN_VIDEO")) return;
    settings_video.wobble = 2;
    settings_video.depth = 1;
    settings_video.frame_rate = 1;
    settings_video.draw_distance = 2;
    settings_video.widescreen = 1;
    settings_video.textures = 0;
    settings_video.dithering = 0;
    settings_video.resolution = 0;
}
uint64_t rt_now_ns(void) { return T.on ? T.clock : SDL_GetTicksNS(); }
static uint64_t due(void) { return T.base + T.base_n * 10000000ull * (uint64_t)T.rate / FPS; } /* the next picture's time */
int tv_rate(void) { return T.on ? T.rate : 100; }
void tv_speed(int percent)
{
    if (!T.on || percent == T.rate) return;
    T.base = due(), T.base_n = 0, T.rate = percent;
}
/* a picture's sixtieth of a second of sound, at its own speed however slow the battle goes: only the music is heard then, as
 * in a sports broadcast (killcam.c; slowed down with it, it was deeper: the user's 2026-12-28) */
static void sound(short *pcm)
{
    Psyz_AudioLock();
    Psyz_SpuPullSamples(pcm, SAMPLES);
    Psyz_AudioUnlock();
}

static const char *ffmpeg(void)
{
    const char *e = getenv("TM2PC_FFMPEG");
    return e && e[0] ? e : "ffmpeg";
}
static void wav_head(void)
{
    uint32_t bytes = T.wav_n * 4, v[4] = {36 + bytes, 16, RATE, RATE * 4};
    unsigned char h[44] = "RIFF....WAVEfmt ....\1\0\2\0........\4\0\20\0data";
    memcpy(h + 4, &v[0], 4); memcpy(h + 16, &v[1], 4); memcpy(h + 24, &v[2], 4); memcpy(h + 28, &v[3], 4); memcpy(h + 40, &bytes, 4);
    fseek(T.wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, T.wav);
    fseek(T.wav, 0, SEEK_END);
}
static int encoder_open(int w, int h, int bgr)
{
    char size[32], rate[8];
    snprintf(size, sizeof size, "%dx%d", w, h);
    snprintf(rate, sizeof rate, "%d", FPS);
    const char *args[] = {ffmpeg(), "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", bgr ? "bgr0" : "rgb0", "-s", size, "-r", rate,
                          "-i", "-", "-an", "-vf", "scale=out_color_matrix=bt709:out_range=tv", "-c:v", "libx264", "-preset", "veryfast", "-crf", "19",
                          "-pix_fmt", "yuv420p", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-g", "120",
                          "-maxrate", "5500k", "-bufsize", "5500k", /* (Twitch takes 6000 with the sound, a key picture every 2 s at least) */
                          T.pictures, NULL};
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    T.enc = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    T.in = T.enc ? SDL_GetProcessInput(T.enc) : NULL;
    if (!T.in) { fprintf(stderr, "tv: ffmpeg did not start: %s\n", SDL_GetError()); return 0; }
    T.w = w, T.h = h;
    fprintf(stderr, "tv: %dx%d at %d FPS into %s\n", w, h, FPS, T.out);
    return 1;
}
static void fail(const char *what)
{
    if (!T.failed) fprintf(stderr, "tv: %s\n", what);
    T.failed = 1;
}
static void drop(void) /* a picture before the show: its time goes by, its sound too */
{
    short pcm[SAMPLES * 2];
    sound(pcm);
    T.pictures_n++, T.dropped++, T.base_n++;
}
static int fade_len, fade_at; /* (the globe after the card, the user's 2026-12-29) */
void tv_fade_in(int pictures) { fade_len = pictures, fade_at = 0; }
static const unsigned char *faded(const unsigned char *px, size_t n)
{
    static unsigned char *b;
    static size_t have;
    if (!fade_at) { /* (black still: it waits) */
        size_t i = 0;
        while (i < n && px[i] < 24 && px[i + 1] < 24 && px[i + 2] < 24) i += 4 * 7;
        if (i >= n) return px;
    }
    if (have < n) { free(b); b = malloc(n); have = b ? n : 0; }
    if (!b || ++fade_at >= fade_len) { fade_len = 0; return px; }
    for (size_t i = 0; i < n; i++) b[i] = (i & 3) == 3 ? px[i] : (unsigned char)(px[i] * fade_at / fade_len);
    return b;
}
static void picture(const unsigned char *px) /* one picture, and its sixtieth of a second of sound */
{
    size_t n = (size_t)T.w * (size_t)T.h * 4, at = 0;
    if (fade_len) px = faded(px, n);
    while (at < n && !T.failed) {
        size_t k = SDL_WriteIO(T.in, px + at, n - at);
        at += k;
        if (k) continue;
        if (SDL_GetIOStatus(T.in) != SDL_IO_STATUS_NOT_READY) fail("ffmpeg stopped taking pictures");
        else SDL_Delay(1); /* (it is behind) */
    }
    short pcm[SAMPLES * 2];
    sound(pcm);
    static int was = -1; /* (from the last picture's volume to this one's, sample by sample: a step is a click) */
    if (was < 0) was = T.volume;
    if (T.volume < 256 || was < 256)
        for (int i = 0; i < SAMPLES * 2; i++) pcm[i] = (short)(pcm[i] * (was * SAMPLES + (T.volume - was) * (i / 2 + 1)) / (256 * SAMPLES));
    was = T.volume;
    fwrite(pcm, 4, SAMPLES, T.wav);
    T.wav_n += SAMPLES;
    T.pictures_n++, T.base_n++;
}
/* PSY-Z's, in each present: the finished picture, shown from the clock's time on */
static void shown(const unsigned char *px, int w, int h, int bgr)
{
    if (!T.on || T.failed) return;
    int killcam_cinema_ready(void); /* vplus/killcam.c */
    if (T.warm && (T.warm == 2 || !killcam_cinema_ready())) { /* (the load, then the player's own view: a flash at the start) */
        while (due() <= T.clock) drop();
        return;
    }
    T.warm = 0;
    if (!T.in && !encoder_open(w, h, bgr)) { T.failed = 1; return; }
    if (w != T.w || h != T.h) { fail("the window changed its size"); return; }
    size_t n = (size_t)w * (size_t)h * 4;
    while (T.last && due() + 10000000ull * (uint64_t)T.rate / FPS <= T.clock && !T.failed) picture(T.last); /* (none shown for a while) */
    if (due() <= T.clock) picture(px);
    if (!T.last) T.last = malloc(n);
    if (T.last) memcpy(T.last, px, n);
}
int tv_wait(uint64_t vblank_ns)
{
    uint64_t t = due();
    if (t >= vblank_ns) { if (vblank_ns > T.clock) T.clock = vblank_ns; return 0; }
    if (t > T.clock) T.clock = t;
    return 1;
}
void tv_none(uint64_t vblank_ns) { if (vblank_ns > T.clock) T.clock = vblank_ns; }
void tv_ending(void) { T.battle = T.warm = 0; }
void tv_volume(int v) { T.volume = v < 0 ? 0 : v > 256 ? 256 : v; }
void tv_skip(void) { if (T.on) T.warm = 2; }
void tv_cut(void) { if (T.on) T.warm = 1; }
void tv_start(void)
{
    if (!T.on) tv_open();
    tv_cut();
    T.battle = 1;
    tv_date();
    tv_director_reset();
}
void tv_open(void)
{
    if (!tv_wanted() || T.on) return;
    snprintf(T.pictures, sizeof T.pictures, "%s.pictures.mkv", T.out);
    snprintf(T.sound, sizeof T.sound, "%s.sound.wav", T.out);
    T.wav = fopen(T.sound, "wb");
    if (!T.wav) { fprintf(stderr, "tv: %s can't be written\n", T.sound); exit(1); }
    wav_head();
    picture_settings();
    Psyz_AudioPause(); /* (the sound: taken here, by the video's clock) */
    T.begun = T.base = T.clock = T.real_from = SDL_GetTicksNS();
    T.rate = 100;
    T.on = 1;
    T.volume = 256;
    void rt_pace_restart(void); /* main.c */
    rt_pace_restart();
    Psyz_VideoSetPresentCallback(shown);
}
void tv_stop(const char *why)
{
    if (!T.on) return;
    T.on = 0;
    Psyz_VideoSetPresentCallback(NULL);
    double real = (double)(SDL_GetTicksNS() - T.real_from) / 1e9, secs = (double)(T.pictures_n - T.dropped) / FPS;
    fprintf(stderr, "tv: %s: %.1f s of video in %.1f s (%.1f pictures a second)\n", why, secs, real, real > 0 ? T.pictures_n / real : 0);
    wav_head();
    fclose(T.wav);
    int code = -1;
    if (T.in) SDL_CloseIO(T.in);
    if (T.enc && SDL_WaitProcess(T.enc, true, &code) && code) fail("ffmpeg failed");
    if (T.enc) SDL_DestroyProcess(T.enc);
    if (!T.failed && T.enc) {
        const char *args[] = {ffmpeg(), "-loglevel", "error", "-y", "-i", T.pictures, "-i", T.sound, "-c:v", "copy", "-c:a", "aac", "-b:a", "160k",
                              "-movflags", "+faststart", T.out, NULL};
        SDL_Process *join = SDL_CreateProcess(args, false);
        code = -1;
        if (!join || !SDL_WaitProcess(join, true, &code) || code) fail("the picture and the sound could not be joined");
        if (join) SDL_DestroyProcess(join);
    }
    if (!T.failed && T.enc) { remove(T.pictures); remove(T.sound); fprintf(stderr, "tv: %s is ready\n", T.out); }
    exit(T.failed || !T.enc ? 1 : 0);
}
void tv_vblank(void)
{
    int feats_in_battle(void); /* profile/feat_hooks.c */
    static int out;
    if (!T.on) return;
    uint64_t replay_parted(void); /* vplus/replay.c */
    if (replay_parted()) fail("the replay plays differently here than it was recorded (another version's?): no video");
    if (T.failed) tv_stop("given up");
    if (!T.battle) return;
    out = feats_in_battle() ? 0 : out + 1;
    if (out > 30) tv_stop("the battle is over");
}
