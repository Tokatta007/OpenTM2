/* Mod characters' own sounds (docs/MODDING.md 4.1): engine.wav and special.wav in place of their base car's.
 *
 * The game keeps its samples in SPU RAM (UACORE.VAB from boot, the arena's bank) and has no room for more, so a
 * character's are played from a bank of the port's: PSY-Z patch 22's Psyz_SpuSetVoiceBank, a voice decoding from the
 * host's memory (512 KB laid out as SPU RAM) from its key-on. At each key-on (runtime/hw.c) the decomp says whose sound
 * the voice plays (request 87: portVoiceCar, the car slot + 1, and portVoiceKind, 1 the engine, 2 the special); a car
 * slot on a character with that file gets the character's sample in place of the base's: its registers as the game set
 * them (volume, envelope, reverb, pitch as the engine's revs move it), its pitch scaled so the file plays at its own
 * rate at the pitch the game starts it with: some sounds have it written before the key-on, others just after, so the
 * key-on's pitch until the first one written after it, or until two VBlanks have passed without one. The engine loops;
 * the special plays once, whole (since 2026-12-14: below).
 *
 * A car's sounds are read and encoded as its match loads (mod_wav.c; any other at its first key-on, as car select's),
 * kept until the mods change. Sounds are not
 * match state (the rollback hashes no SPU), so a machine without a character's sounds plays the base's.
 * Tests: TM2PC_TEST_MOD_SOUND=<mod index>,<kind>,<sample> plays that mod's sound on every voice keyed on with that
 * sample (the start address register, as TM2PC_SPU_TRACE prints it; * every sound), without the decomp's tags. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "runtime/runtime.h"
#include <SDL3/SDL.h>
#include "mods/mod_files.h"
#include "mods/mods.h"
#include "tv/tv.h"

#define BANK_BYTES (512u * 1024u) /* (PSYZ_SPU_RAM_SIZE: the decoder's addresses wrap within it) */
enum { KIND_ENGINE = 1, KIND_SPECIAL = 2, KIND_SCREAM = 3 };
/* A mod's sounds, files 0 engine.wav, 1-5 special.wav and special_2.wav to special_5.wav, 6-10 scream.wav to scream_5.wav
 * (up to five of each since request 37, the user's 2026-12-27; three before). All of a car's are packed into its set of
 * banks, each 512 KB laid out as SPU RAM (0 silent, 16 a moment of silence played once, then the files, each once: the
 * engine's looped): most cars fit one bank, the longest files four (a 6-second special at 48000 Hz takes some 160 KB).
 * A match's are read and encoded as it loads (mod_sounds_preload, from vplus/mod_cars.c), none mid-match */
enum { FILES = 11, PER_KIND = 5, SET_BANKS = 4, SETS = 32, SILENT_AT = 16, FIRST_AT = 32 };
static const char *const file_stem[FILES] = {"engine", "special", "special_2", "special_3", "special_4", "special_5",
                                             "scream", "scream_2", "scream_3", "scream_4", "scream_5"};
static int file_of(int kind, int n) /* n: its file of the kind, 1 to PER_KIND */
{
    return kind == KIND_ENGINE ? 0 : (kind == KIND_SCREAM ? PER_KIND : 0) + n;
}
static int kind_of(int f) { return f == 0 ? KIND_ENGINE : f <= PER_KIND ? KIND_SPECIAL : KIND_SCREAM; }
/* file f's path (a label before its name too: mods/mod_files.c): 1 and its path */
static int sound_path(const Mod *m, int f, char *path, size_t n)
{
    return mod_sound_file(m->dir, m->kind, file_stem[f], path, n, NULL, 0) == 1;
}
static struct {
    int mod, generation;                      /* its index in the mods list, at mods_generation */
    unsigned char *ram[SET_BANKS];            /* its banks (NULL: none needed) */
    struct {
        int bank;                             /* -1: not there (its base's sound instead) */
        unsigned start;                       /* its byte offset in the bank */
        int rate, frames, loud;               /* (loud: its loudest fifth of a second, RMS) */
    } f[FILES];
    unsigned long used;                       /* (the oldest set goes first when all are taken) */
} sets[SETS];
static unsigned long set_clock;

int mod_cars_group_number(int g);  /* vplus/mod_cars.c */
int mod_car_mod(int number);
unsigned short Psyz_SpuRead(unsigned int reg_offset);
unsigned short Psyz_SpuReadExt(unsigned int reg_offset);
unsigned char *Psyz_SpuGetRam(void);

static unsigned short voice_reg(int v, unsigned reg)
{
    return v < 24 ? Psyz_SpuRead((unsigned)v * 16 + reg) : Psyz_SpuReadExt((unsigned)(v - 24) * 16 + reg);
}

/* one file read and encoded, on a thread of its own (a car's files at once: a car of ten 6-second sounds took a second
 * alone, a match of many such cars several) */
typedef struct {
    char path[700], why[80];
    int f, ok, rate, frames, loud;
    unsigned n;
    unsigned char *enc;
} SoundJob;
static int SDLCALL sound_job(void *p)
{
    SoundJob *j = p;
    const int k = kind_of(j->f);
    ModWav w;
    if (!mod_wav_read(j->path, &w, k == KIND_ENGINE ? MOD_ENGINE_SECONDS : k == KIND_SPECIAL ? MOD_SPECIAL_SECONDS : MOD_SCREAM_SECONDS,
                      j->why, sizeof j->why))
        return 0;
    j->n = (unsigned)mod_adpcm_size(w.frames);
    j->enc = malloc(j->n);
    if (j->enc) {
        mod_adpcm_encode(w.pcm, w.frames, k == KIND_ENGINE, j->enc);
        j->rate = w.rate;
        j->frames = w.frames;
        const int fifth = w.rate / 5 > 0 ? w.rate / 5 : 1;
        double most = 0;
        for (int i = 0; i < (int)w.frames; i += fifth / 4 + 1) {
            double sum = 0;
            for (int q = i; q < i + fifth && q < (int)w.frames; q++) sum += (double)w.pcm[q] * w.pcm[q];
            if (sum > most) most = sum;
        }
        j->loud = (int)sqrt(most / fifth);
        j->ok = 1;
    }
    mod_wav_free(&w);
    return 0;
}
/* the mod's sounds encoded into set s: each file into the first of its banks with room */
static void set_load(int s, int mod)
{
    const Mod *m = mods_get(mod);
    sets[s].mod = mod;
    sets[s].generation = mods_generation();
    sets[s].used = ++set_clock;
    for (int f = 0; f < FILES; f++) sets[s].f[f].bank = -1;
    unsigned at[SET_BANKS] = {0}; /* (0: the bank not used) */
    static const short quiet[28];
    const Uint64 t0 = SDL_GetTicksNS();
    static SoundJob job[FILES];
    SDL_Thread *th[FILES] = {0};
    int jobs = 0, files = 0;
    for (int f = m && m->kind == MOD_CHARACTER ? 0 : 1; m && f < FILES; f++) {
        memset(&job[jobs], 0, sizeof job[jobs]);
        job[jobs].f = f;
        if (!sound_path(m, f, job[jobs].path, sizeof job[jobs].path)) continue;
        th[jobs] = SDL_CreateThread(sound_job, "mod sound", &job[jobs]);
        if (!th[jobs]) sound_job(&job[jobs]); /* (no thread: here) */
        jobs++;
    }
    for (int i = 0; i < jobs; i++) if (th[i]) SDL_WaitThread(th[i], NULL);
    for (int i = 0; i < jobs; i++) { /* (in file order: the same banks whatever finished first) */
        SoundJob *j = &job[i];
        const int f = j->f;
        if (!j->ok) {
            if (j->why[0]) fprintf(stderr, "mods: %s: %s.wav %s (its base's sound instead)\n", m->name, file_stem[f], j->why);
            free(j->enc);
            continue;
        }
        int b = 0;
        while (b < SET_BANKS && at[b] && at[b] + j->n > BANK_BYTES) b++;
        if (b < SET_BANKS && FIRST_AT + j->n <= BANK_BYTES && !at[b]) { /* (the limits keep a file from not fitting) */
            if (!sets[s].ram[b]) sets[s].ram[b] = malloc(BANK_BYTES);
            if (sets[s].ram[b]) {
                memset(sets[s].ram[b], 0, BANK_BYTES);
                mod_adpcm_encode(quiet, 28, 0, sets[s].ram[b] + SILENT_AT);
                at[b] = FIRST_AT;
            }
        }
        if (b < SET_BANKS && at[b] && at[b] + j->n <= BANK_BYTES) {
            memcpy(sets[s].ram[b] + at[b], j->enc, j->n);
            sets[s].f[f].bank = b;
            sets[s].f[f].start = at[b];
            sets[s].f[f].rate = j->rate;
            sets[s].f[f].frames = j->frames;
            sets[s].f[f].loud = j->loud;
            at[b] += j->n;
            fprintf(stderr, "mods: %s: %s.wav, %.2f s at %d Hz\n", m->name, file_stem[f], (double)j->frames / j->rate, j->rate);
            files++;
        }
        free(j->enc);
    }
    int used = 0;
    for (int b = 0; b < SET_BANKS; b++) {
        if (at[b]) used++;
        else free(sets[s].ram[b]), sets[s].ram[b] = NULL; /* (not needed this time) */
    }
    if (files) fprintf(stderr, "mods: %s: %d sound%s in %d bank%s, %.0f ms\n", m->name, files, files == 1 ? "" : "s", used,
                       used == 1 ? "" : "s", (double)(SDL_GetTicksNS() - t0) / 1e6);
    const char *dump = getenv("TM2PC_MOD_SOUND_DUMP"); /* tests: the first bank as encoded */
    FILE *fd = dump && at[0] ? fopen(dump, "wb") : NULL;
    if (fd) { fwrite(sets[s].ram[0], 1, at[0], fd); fclose(fd); }
}
static int set_of(int mod)
{
    if (mod < 0 || mod >= MODS_MAX || !mods_get(mod)) return -1;
    int oldest = 0;
    for (int s = 0; s < SETS; s++) {
        if (sets[s].used && sets[s].mod == mod && sets[s].generation == mods_generation()) {
            sets[s].used = ++set_clock;
            return s;
        }
        if (sets[s].used < sets[oldest].used) oldest = s;
    }
    set_load(oldest, mod);
    return oldest;
}

/* the key-ons of a sound the port starts for a mod (vplus/fixes.c: a character's scream as its car is destroyed, its
 * special in car select): mod_sound_force(mod, kind) before soundPlay, (-1, 0) after; libsnd keys its voices on within */
static int force_mod = -1, force_kind;
uint64_t mod_sound_forced; /* the voices keyed on since for it (its silent copies too) */
void mod_sound_force(int mod, int kind) { force_mod = mod, force_kind = kind; if (mod >= 0) mod_sound_forced = 0; }
static int scream_mod = -1, scream_female;
static uint64_t scream_at;
void mod_sound_scream(int mod, int female) { scream_mod = mod, scream_female = female, scream_at = M.vblanks; } /* (fixes.c) */
/* which of the mod's files are there: a bit by file (a character's; a skin's but the engine) */
static int present(int mod)
{
    static int gen = -1;
    static int have[MODS_MAX]; /* (bit 30: looked) */
    if (gen != mods_generation()) gen = mods_generation(), memset(have, 0, sizeof have);
    const Mod *m = mods_get(mod);
    if (!m || mod < 0 || mod >= MODS_MAX || (m->kind != MOD_CHARACTER && m->kind != MOD_SKIN)) return 0;
    if (m->kind == MOD_SKIN && tv_on()) return 0; /* (OpenTM2 TV: a skin's car looks and sounds as the game's own) */
    if (!(have[mod] & 1 << 30)) {
        int bits = 1 << 30;
        for (int f = m->kind == MOD_CHARACTER ? 0 : 1; f < FILES; f++) {
            char path[700];
            if (sound_path(m, f, path, sizeof path)) bits |= 1 << f;
        }
        have[mod] = bits;
    }
    return have[mod] & ~(1 << 30);
}
static int has_n(int mod, int kind, int n) { return (present(mod) >> file_of(kind, n)) & 1; }
int mod_sound_has(int mod, int kind) /* any of the mod's files for that sound is there */
{
    if (kind < KIND_ENGINE || kind > KIND_SCREAM) return 0;
    for (int n = 1; n <= (kind == KIND_ENGINE ? 1 : PER_KIND); n++) if (has_n(mod, kind, n)) return 1;
    return 0;
}
/* a match's cars' sounds read and encoded as it loads (vplus/mod_cars.c), so none is read the first time it plays */
void mod_sounds_preload(int mod)
{
    if (mod >= 0 && mod < MODS_MAX && present(mod)) set_of(mod);
}
/* which of its files a sound plays, at random among those there (a random number of the port's own: sounds are no match
 * state, so machines may pick differently). The same pick for one car's sound keyed on again within a moment (a sound
 * of several voices, a special's next shot) */
static int pick(int mod, int kind, int who)
{
    static uint32_t seed;
    static struct { int mod, kind, who, n; uint64_t at; } last[8];
    if (kind == KIND_ENGINE) return 1;
    for (int i = 0; i < 8; i++)
        if (last[i].at && last[i].mod == mod && last[i].kind == kind && last[i].who == who && M.vblanks - last[i].at < 20) {
            last[i].at = M.vblanks;
            return last[i].n;
        }
    int have[PER_KIND], count = 0;
    for (int n = 1; n <= PER_KIND; n++) if (has_n(mod, kind, n)) have[count++] = n;
    if (!count) return 1;
    if (!seed) seed = (uint32_t)SDL_GetTicksNS() | 1u;
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    int n = have[seed % (uint32_t)count], o = 0;
    for (int i = 1; i < 8; i++) if (last[i].at < last[o].at) o = i;
    last[o].mod = mod, last[o].kind = kind, last[o].who = who, last[o].n = n, last[o].at = M.vblanks ? M.vblanks : 1;
    return n;
}

/* car select: the volume (of a voice's 0x3FFF) at which that mod's special is as loud as every other's */
int mod_sound_carsel_volume(int mod)
{
    int s = set_of(mod), loud = s >= 0 && sets[s].f[1].bank >= 0 ? sets[s].f[1].loud : 0;
    if (loud <= 0) return 0;
    long long v = 70000000LL / loud;
    return v > 14000 ? 14000 : v < 1500 ? 1500 : (int)v;
}

/* whose sound voice v is keyed on for: the mod (its index in the mods list) and kind, else 0 */
static int owner_slot; /* (voice_owner's: the car slot the voice is keyed for, -1 none known) */
static int voice_owner(int v, int *mod, int *who)
{
    *who = -1;
    owner_slot = -1;
    if (force_mod >= 0) { *mod = force_mod; return force_kind; }
    /* a character's scream: keyed on at the game's sound flush later in the frame, so its voice by the scream's sample
     * (UACORE.VAB's, loaded once at boot: 508C the male one, the pedestrians' too; 5574 the female one) */
    static int trace = -1;
    if (trace < 0) trace = getenv("TM2PC_SOUND_TRACE") != NULL;
    if (trace && scream_mod >= 0) fprintf(stderr, "mod sound: voice %d keyed on with sample %04X, VBlank %llu (a scream waits from %llu)\n", v,
                                          voice_reg(v, 6), (unsigned long long)M.vblanks, (unsigned long long)scream_at);
    if (scream_mod >= 0 && M.vblanks - scream_at <= 1 && voice_reg(v, 6) == (scream_female ? 0x5574u : 0x508Cu)) {
        *mod = scream_mod;
        scream_mod = -1;
        *who = 1000 + (int)(M.vblanks & 0xFFFF); /* (a new pick each death) */
        return KIND_SCREAM;
    }
    const char *t = getenv("TM2PC_TEST_MOD_SOUND");
    if (t) {
        int m, k;
        unsigned sample;
        if (sscanf(t, "%d,%d,%x", &m, &k, &sample) == 3 && voice_reg(v, 6) == sample) { *mod = m; return k; }
        if (sscanf(t, "%d,%d,*", &m, &k) == 2 && strchr(t, '*')) { *mod = m; return k; } /* (every sound) */
        return 0;
    }
    static uint32_t car = 1, kind, groups;
    if (car == 1) { car = port_sym("portVoiceCar"); kind = port_sym("portVoiceKind"); groups = port_sym("portCarGroups"); }
    if (!car || !kind || !groups || v < 0 || v >= 48) return 0;
    int slot = mem_r8(&M.cpu, car + (uint32_t)v) - 1, k = mem_r8(&M.cpu, kind + (uint32_t)v);
    if (slot < 0 || (k != KIND_ENGINE && k != KIND_SPECIAL)) return 0;
    int group = (int)mem_r32(&M.cpu, groups + 4u * (uint32_t)slot); /* (portCarGroups.slot_group) */
    int m = mod_car_mod(mod_cars_group_number(group));
    const Mod *md = m >= 0 ? mods_get(m) : NULL;
    if (!md || !mod_on(md) || !mod_sound_has(m, k)) return 0; /* (a character's or a skin's) */
    *mod = m, *who = slot;
    owner_slot = slot;
    return k;
}

static int voice_rate[48];  /* a voice playing from a bank: its file's rate */
static uint64_t voice_keep[48]; /* a mod's special sound: the VBlank it has played to its end by (key-offs before ignored) */
int mod_sound_keep(int v) { return v >= 0 && v < 48 && M.vblanks < voice_keep[v]; }
/* car select's special cut short (another car chosen, car select left, its time up): those voices' key-off taken again.
 * Kept, a mod's special went on under the next car's (Mr. Grimm TM1's under Mr. Grimm's, the pitch heard rising and
 * staying: the user's 2026-12-14) */
void mod_sound_unkeep(uint64_t voices)
{
    for (int v = 0; v < 48; v++)
        if ((voices >> v) & 1) voice_keep[v] = 0;
}
static uint64_t voice_until[48]; /* the VBlank its starting pitch is taken by (0: taken) */
static int scale_for(int rate, unsigned pitch) /* the file at its own rate at that pitch: rate / 44100 x 4096 / pitch */
{
    long long scale = (long long)rate * 4096 * 4096 / (44100LL * (pitch ? pitch : 4096));
    return scale < 1 ? 1 : scale > 16 * 4096 ? 16 * 4096 : (int)scale;
}

/* runtime/hw.c, a voice's pitch written: its bank's scale from now (0: none to change) */
int mod_sound_pitch(int v, unsigned pitch)
{
    if (v < 0 || v >= 48 || M.vblanks >= voice_until[v] || !(pitch & 0x3FFF)) return 0;
    voice_until[v] = 0;
    static int trace = -1;
    if (trace < 0) trace = getenv("TM2PC_SOUND_TRACE") != NULL;
    if (trace) fprintf(stderr, "mod sound: voice %d's pitch %04X: the file at %.2f times its rate\n", v, pitch & 0x3FFF,
                       (double)(pitch & 0x3FFF) * scale_for(voice_rate[v], pitch & 0x3FFF) / 4096.0 / 4096.0 * 44100.0 / (voice_rate[v] ? voice_rate[v] : 44100));
    return scale_for(voice_rate[v], pitch & 0x3FFF);
}

/* runtime/hw.c, before voice v's key-on is written: the bank it plays from (NULL: SPU RAM), its start, pitch scale */
void mod_sound_keyon(int v, const unsigned char **ram, unsigned *start, int *pitch_scale)
{
    *ram = NULL;
    *start = 0;
    *pitch_scale = 4096;
    if (v >= 0 && v < 48) voice_until[v] = 0, voice_keep[v] = 0;
    int mod = -1, who, k = voice_owner(v, &mod, &who);
    if (!k) return;
    int n = pick(mod, k, who), s = set_of(mod), f = file_of(k, n);
    if (s < 0 || sets[s].f[f].bank < 0) return;
    unsigned char *bank = sets[s].ram[sets[s].f[f].bank];
    /* the special once, whole, whatever its base's does (the base's looped while its shot flew and stopped at its hit:
     * Crimson Fury's cut short, and a loop that stuttered; the user's 2026-12-14) */
    int loop = k == KIND_ENGINE;
    if (force_mod >= 0) mod_sound_forced |= 1ull << v;
    /* the game's special: some built of several copies of one sample keyed on together, each at its own pitch (Mr.
     * Grimm's two, Axel's and Mr. Slam's 4-5). The mod's file once: on the first; the others silent. Each played it,
     * at its copy's pitch: Mr. Grimm TM1's twice, once high (the user's 2026-12-14) */
    static uint64_t special_at;
    static int special_set = -1, special_file, special_slot;
    if (k == KIND_SPECIAL && special_at == M.vblanks && special_set == s && special_file == f && special_slot == owner_slot) {
        *ram = bank;
        *start = SILENT_AT;
        if (getenv("TM2PC_SOUND_TRACE")) fprintf(stderr, "mod sound: voice %d silent (another copy of the special)\n", v);
        return;
    }
    if (k == KIND_SPECIAL) special_at = M.vblanks, special_set = s, special_file = f, special_slot = owner_slot; /* (another car's the
                                                                                * same VBlank, the same mod: its own) */
    const int rate = sets[s].f[f].rate;
    *ram = bank;
    *start = sets[s].f[f].start;
    *pitch_scale = scale_for(rate, voice_reg(v, 4) & 0x3FFF);
    voice_rate[v] = rate;
    voice_until[v] = M.vblanks + 2;
    if (k == KIND_SPECIAL && rate > 0) /* (to its end at its own rate; the pitch can only stretch it a bit) */
        voice_keep[v] = M.vblanks + 2 + (uint64_t)sets[s].f[f].frames * 60 / (unsigned)rate;
    if (getenv("TM2PC_SOUND_TRACE"))
        fprintf(stderr, "mod sound: voice %d plays %s's %s.wav%s (pitch %04X)\n", v, mods_get(mod)->name, file_stem[f],
                loop ? " (looped)" : "", voice_reg(v, 4));
}

/* tm2pc --test-mod-sound <character folder> <out.wav> (tests): the folder's sounds encoded into a bank and played by
 * the SPU's voice 0 as the game would key them (the special once at pitch 0x0800, the engine looped at 0x1000, at
 * full volume), 3 seconds of the SPU's output written to out.wav: each file at its own rate, the engine twice over */
int mod_sound_selftest(const char *folder, const char *out)
{
    void Psyz_SpuInit(void);
    void Psyz_SpuWrite(unsigned int reg_offset, unsigned short value);
    void Psyz_SpuSetVoiceBank(int voice, const unsigned char *ram, unsigned int start, int pitch_scale);
    void Psyz_SpuPullSamples(short *out, int num_frames);
    static Mod m;
    snprintf(m.dir, sizeof m.dir, "%s%s", folder, folder[0] && folder[strlen(folder) - 1] != '/' ? "/" : "");
    snprintf(m.name, sizeof m.name, "test");
    m.kind = MOD_CHARACTER;
    /* (bank_load reads mods_get: this folder as the mods list's only entry is not possible, so its own copy) */
    unsigned char *ram = calloc(1, BANK_BYTES);
    unsigned start[3][2] = {{0}};
    int rate[3] = {0};
    unsigned at = 16;
    static const char *const files[3] = {NULL, "engine.wav", "special.wav"};
    for (int k = KIND_ENGINE; k <= KIND_SPECIAL; k++) {
        char path[700], why[80];
        ModWav w;
        snprintf(path, sizeof path, "%s%s", m.dir, files[k]);
        if (!mod_wav_read(path, &w, k == KIND_ENGINE ? MOD_ENGINE_SECONDS : MOD_SPECIAL_SECONDS, why, sizeof why)) {
            fprintf(stderr, "%s %s\n", files[k], why);
            free(ram);
            return 1;
        }
        unsigned n = (unsigned)mod_adpcm_size(w.frames);
        for (int loop = 0; loop < 2; loop++) {
            mod_adpcm_encode(w.pcm, w.frames, loop, ram + at);
            start[k][loop] = at;
            at += n;
        }
        rate[k] = w.rate;
        mod_wav_free(&w);
    }
    Psyz_SpuInit();
    Psyz_SpuWrite(0x180, 0x3FFF); /* main volume */
    Psyz_SpuWrite(0x182, 0x3FFF);
    Psyz_SpuWrite(0x1AA, 0xC000); /* SPUCNT: on, not muted */
    FILE *f = fopen(out, "wb");
    if (!f) { free(ram); return 1; }
    const int frames = 3 * 44100;
    uint32_t data = (uint32_t)frames * 4, riff = 36 + data, sr = 44100, br = 44100 * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    static const unsigned pitches[3] = {0, 0x1000, 0x0800};
    for (int pass = 0; pass < 2; pass++) { /* the special for 1 s, then the engine for 2 */
        int k = pass ? KIND_ENGINE : KIND_SPECIAL;
        Psyz_SpuWrite(0x18C, 1); /* key off */
        Psyz_SpuWrite(0x00, 0x3FFF);
        Psyz_SpuWrite(0x02, 0x3FFF);
        Psyz_SpuWrite(0x04, (unsigned short)pitches[k]);
        Psyz_SpuWrite(0x06, 0x1000); /* (some sample of the game's: the bank's plays instead) */
        Psyz_SpuWrite(0x08, 0x000F); /* ADSR: at once to full, held */
        Psyz_SpuWrite(0x0A, 0x1FC0);
        Psyz_SpuSetVoiceBank(0, ram, start[k][k == KIND_ENGINE], scale_for(rate[k], pitches[k]));
        Psyz_SpuWrite(0x188, 1); /* key on */
        short buf[2 * 441];
        for (int i = 0; i < (pass ? 200 : 100); i++) {
            Psyz_SpuPullSamples(buf, 441);
            fwrite(buf, 4, 441, f);
        }
    }
    fclose(f);
    free(ram);
    return 0;
}
