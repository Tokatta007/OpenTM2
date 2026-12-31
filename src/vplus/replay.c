/* Replays (docs/REPLAYS.md): every match recorded, offline and online, into replays/ beside the game.
 *
 * The game is deterministic (the kill cam and rollback depend on it), so a replay is a keyframe (the whole machine as a
 * joining PC is sent it, net/game_tm2.c net_state_whole) at each battle's start and after anything the inputs do not
 * carry (a resync's state), then every frame's inputs as the kill cam records them (killcam_input: per human, its pad,
 * steering, easy buttons and throttle, and which of them the frame read) with the frame's cars' hash (the check while
 * playing). Frames are written once final (online: every machine's inputs for it known): a frame rollback runs again is written as it finally ran.
 *
 * The file: chunks, each a tag byte and a 32-bit length, then its bytes:
 *   'H' the header: "key = value" lines (the version, the date, online, the Vanilla Plus values, the mods)
 *   'B' a battle's start: "key = value" lines (the arena, the game type, the players)
 *   'K' a keyframe: u32 frame, then the state ('Z' as the network's)
 *   'F' frames: u32 first frame, u32 count, u32 raw length, then the deflated frames: each u32 cars' hash, u64 the words
 *       read (bit 4 * human + kind), then those words (u32 each)
 *   'E' a battle's end: "key = value" lines (the result)
 * Settings ([replays]): record (on / off), keep (how many unnamed ones are kept: the oldest goes first). A replay's file
 * named "auto_*" is the recorder's; renamed, it is the player's and never removed. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL3/SDL.h>
#include "car_paint.h"
#include "runtime/runtime.h"
#include "runtime/update.h"
#include "mods/mods.h"
#define MOD_NAMES 0x80E60000u /* (vplus/mod_cars.c: 64 bytes a mod car's name) */
#include "mods/mod_arena.h"
#include "vplus.h"
#include "tv/tv.h"
#include "miniz.h"
#include "profile/battle.h"
#include "profile/feats.h"
#include "net/spectate.h"

size_t net_state_whole(uint8_t **out);              /* net/game_tm2.c */
int netplay_in_match(void);
int killcam_rec_get(uint64_t frame, uint32_t v[16][4], uint8_t set[16][4], uint32_t *hash); /* vplus/killcam.c */
const char *ui_folder(void);                         /* ui/options.c */
extern int rbs_resimulating;

enum { BLOCK = 150, IDLE_CLOSE = 120 * 60 }; /* (frames: about 5 s a block; 2 minutes out of battle) */
int netplay_unconfirmed_steps(void); /* net/game_tm2.c: online, the frames run but not final yet */
static uint64_t final_to; /* the battle's frames before this one are final (online: their inputs all known) */
static int rec_on = 1, keep_n = 50; /* (on from v1.1.5: every match recorded; the 50 newest kept, 20 before v1.1.40) */
/* Replays kept: 10 to 200, in tens (the user's 2026-11-30); 20 by default */
void replays_set_keep(int n) { n = (n + 5) / 10 * 10; keep_n = n < 10 ? 10 : n > 200 ? 200 : n; }
static struct {
    FILE *f;
    char path[700];
    int battles;
    int online;           /* recorded online */
    int key_due;          /* a battle begun: its keyframe at frame 1 */
    int f_written;        /* this battle: frame chunks written */
    uint64_t next;        /* the next frame to write */
    int have_key;         /* this battle has a keyframe */
    int over;             /* its results are written: what still runs behind them is not recorded */
    uint8_t *blk;         /* the frames waiting (raw) */
    size_t blk_n, blk_cap;
    uint64_t blk_first;
    int blk_frames;
    uint64_t idle;        /* frames out of battle since the last one */
} R;

static void play_check(void);
static void play_frame(uint64_t frame);
int replay_playing(void);
int replay_recording(void) { return R.f != NULL; }
void replays_ini_key(const char *key, const char *val)
{
    if (!SDL_strcasecmp(key, "record")) rec_on = SDL_strcasecmp(val, "off") != 0;
    else if (!SDL_strcasecmp(key, "keep")) replays_set_keep(atoi(val));
}
void replays_ini_write(FILE *f)
{
    fprintf(f, "[replays]\n; record: every match recorded into replays/ (on or off)\n");
    fprintf(f, "record = %s\n", rec_on ? "on" : "off");
    fprintf(f, "; keep: how many recorded replays are kept (the oldest goes first; a renamed one is always kept)\n");
    fprintf(f, "keep = %d\n", keep_n);
}
int replays_record(void) { return rec_on; }
void replays_set_record(int on) { rec_on = on != 0; }
int replays_keep(void) { return keep_n; }


/* The battle for the spectators of an online match (net/spectate.h), kept as it is recorded, whether or not a file is
 * written: its setup's chunks as a file has them, then its frames in small blocks */
enum { LIVE_BLOCK = 4 }; /* (a fifth of a second) */
static struct {
    int setup_on;              /* the setup's chunks being gathered */
    uint8_t *setup; size_t n, cap;
    int have;                  /* this battle's keyframe given */
    uint64_t next;             /* the next frame */
    uint8_t blk[LIVE_BLOCK * (12 + 256)]; size_t blk_n; int blk_frames; uint32_t first, hash;
} L;
static int name_order(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
enum { HEADER_MAX = MODS_MAX * 128 + VP_COUNT * 64 + 1024 };
static char header_now[HEADER_MAX]; /* (header_text, below) */
static size_t header_same; /* where the part starts that is the same for as long as its mods and rules are (past the date) */
static void header_text(void);
static void live_add(const void *p, size_t n)
{
    if (L.cap < L.n + n) {
        uint8_t *q = realloc(L.setup, L.n + n + 8192);
        if (!q) { L.setup_on = 0; return; }
        L.setup = q, L.cap = L.n + n + 8192;
    }
    memcpy(L.setup + L.n, p, n);
    L.n += n;
}
static void live_flush(void)
{
    if (!L.blk_frames) return;
    uint8_t out[sizeof L.blk + 256];
    mz_ulong z = sizeof out - 12;
    if (mz_compress2(out + 12, &z, L.blk, (mz_ulong)L.blk_n, 6) == MZ_OK) {
        uint32_t w[3] = {L.first, (uint32_t)L.blk_frames, (uint32_t)L.blk_n};
        memcpy(out, w, 12);
        spec_battle_frames(L.first, L.hash, out, 12 + z);
    } else { spec_battle_drop(); L.have = 0; }
    L.blk_n = 0;
    L.blk_frames = 0;
}

void replay_shutdown(void);
static void chunk(char tag, const void *p, size_t n)
{
    if (L.setup_on) {
        uint32_t len = (uint32_t)n;
        live_add(&tag, 1), live_add(&len, 4), live_add(p, n);
    }
    if (!R.f) return;
    uint32_t len = (uint32_t)n;
    fputc(tag, R.f);
    fwrite(&len, 4, 1, R.f);
    if (n) fwrite(p, 1, n, R.f);
}
static void chunk_text(char tag, const char *s) { chunk(tag, s, strlen(s)); }

/* ---- the matches without a replay (the user's 2026-12-30: Options > Replays lists every match, "Not recorded" beside these) ----
 * replays/history.dat, all of them in one file (300 files took a second to read), about 1 KB each: its name, as a replay's,
 * its size, and the same chunks as a replay's, only those its card in the list needs
 * ('H' the version and date, 'B', 'A', 'E'; 'N' the game type's name). Written as each battle ends while nothing records,
 * and from a replay before it is removed. The newest HISTORY_KEEP stay. */
enum { HISTORY_KEEP = 1000, HISTORY_SHORT = 30 * 30 }; /* (a match left within 30 seconds, without a result: not listed) */
static struct { uint8_t *b; size_t n, cap, mark; char *same; char name[40]; } HS; /* mark: where this battle starts */
static void hist_chunk(char tag, const char *s)
{
    uint32_t len = (uint32_t)strlen(s);
    if (HS.cap < HS.n + 5 + len) {
        uint8_t *q = realloc(HS.b, HS.n + 5 + len + 8192);
        if (!q) return;
        HS.b = q, HS.cap = HS.n + 5 + len + 8192;
    }
    HS.b[HS.n] = (uint8_t)tag;
    memcpy(HS.b + HS.n + 1, &len, 4);
    memcpy(HS.b + HS.n + 5, s, len);
    HS.n += 5 + len;
}
enum { HIST_NAME = 40 };
static struct { char name[HIST_NAME]; uint8_t *b; uint32_t n; } HL[HISTORY_KEEP + 1]; /* the file's, the oldest first */
static int hl_n, hl_read;
static void hist_path(char *q, size_t n, const char *more) { snprintf(q, n, "%sreplays/history.dat%s", ui_folder(), more); }
static void hist_load(void)
{
    if (hl_read) return;
    hl_read = 1;
    char q[800], magic[8];
    hist_path(q, sizeof q, "");
    FILE *f = fopen(q, "rb");
    if (!f) return;
    if (fread(magic, 1, 8, f) == 8 && !memcmp(magic, "OTM2HIS1", 8))
        while (hl_n < HISTORY_KEEP && fread(HL[hl_n].name, 1, HIST_NAME, f) == HIST_NAME && fread(&HL[hl_n].n, 4, 1, f) == 1) {
            HL[hl_n].name[HIST_NAME - 1] = 0;
            if (HL[hl_n].n > 1u << 20 || !(HL[hl_n].b = malloc(HL[hl_n].n + 1))) break;
            if (fread(HL[hl_n].b, 1, HL[hl_n].n, f) != HL[hl_n].n) { free(HL[hl_n].b); break; }
            hl_n++;
        }
    fclose(f);
}
static void hist_save(void) /* (written beside, then put in its place) */
{
    char dir[700], q[800], w[800];
    snprintf(dir, sizeof dir, "%sreplays", ui_folder());
    SDL_CreateDirectory(dir);
    hist_path(q, sizeof q, "");
    hist_path(w, sizeof w, ".new");
    FILE *f = fopen(w, "wb");
    if (!f) { fprintf(stderr, "replay: cannot write %s\n", w); return; }
    int ok = fwrite("OTM2HIS1", 1, 8, f) == 8;
    for (int i = 0; i < hl_n; i++)
        ok &= fwrite(HL[i].name, 1, HIST_NAME, f) == HIST_NAME && fwrite(&HL[i].n, 4, 1, f) == 1 && fwrite(HL[i].b, 1, HL[i].n, f) == HL[i].n;
    ok &= fclose(f) == 0;
    if (!ok || !SDL_RenamePath(w, q)) { fprintf(stderr, "replay: %s not written\n", q); remove(w); }
}
static void hist_drop(int i)
{
    free(HL[i].b);
    memmove(&HL[i], &HL[i + 1], (size_t)(hl_n - i - 1) * sizeof HL[0]);
    hl_n--;
}
static int hist_find(const char *name) { for (int i = 0; i < hl_n; i++) if (!strcmp(HL[i].name, name)) return i; return -1; }
static void hist_put(const char *name, const uint8_t *b, size_t n) /* a match in the list (again: as it is now); hist_save after */
{
    hist_load();
    uint8_t *c = malloc(n);
    if (!c) return;
    memcpy(c, b, n);
    if (hist_find(name) >= 0) hist_drop(hist_find(name));
    int at = hl_n;
    while (at > 0 && strcmp(HL[at - 1].name, name) > 0) at--; /* (their names are their dates) */
    memmove(&HL[at + 1], &HL[at], (size_t)(hl_n - at) * sizeof HL[0]);
    memset(HL[at].name, 0, HIST_NAME);
    snprintf(HL[at].name, HIST_NAME, "%s", name);
    HL[at].b = c, HL[at].n = (uint32_t)n;
    hl_n++;
    if (hl_n > HISTORY_KEEP) hist_drop(0);
}
static void hist_battle(const char *b, const char *type) /* a battle starts, its 'B' chunk */
{
    if (R.f) { HS.n = 0; return; } /* (recorded: its replay is in the list) */
    header_text();
    if (HS.n && (!HS.same || strcmp(HS.same, header_now + header_same))) HS.n = 0; /* (other mods or rules: a match of its own, as a replay's file) */
    if (!HS.n) {
        char h[200];
        time_t now = time(NULL);
        struct tm tm = *localtime(&now);
        snprintf(HS.name, sizeof HS.name, "auto_%04d%02d%02d_%02d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        snprintf(h, sizeof h, "format = 1\nversion = %s\ndate = %04d-%02d-%02d %02d:%02d\nonline = %d\n", update_current(), tm.tm_year + 1900,
                 tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, netplay_in_match());
        hist_chunk('H', h);
        free(HS.same);
        HS.same = SDL_strdup(header_now + header_same);
    }
    HS.mark = HS.n;
    hist_chunk('B', b);
    hist_chunk('N', type);
}
static void hist_end(const char *e, uint64_t frames, int result) /* it is over, its 'E' chunk */
{
    if (R.f || !HS.n || HS.n == HS.mark) return;
    if (!result && frames < HISTORY_SHORT) { /* (not listed; the ones before it as they were) */
        HS.n = HS.mark;
        uint32_t h = 0;
        memcpy(&h, HS.b + 1, 4);
        if (HS.n <= 5 + h) HS.n = 0;
        return;
    }
    hist_chunk('E', e);
    HS.mark = HS.n;
    hist_put(HS.name, HS.b, HS.n);
    hist_save();
}
/* a replay about to be removed: its match stays in the list */
static void hist_from_replay(const char *path, const char *file)
{
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char magic[8], date[24] = "", name[HIST_NAME];
    size_t was = HS.n, mark = HS.mark, start;
    int battles = 0;
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "OTM2RPL1", 8)) { fclose(f); return; }
    start = HS.n; /* (gathered past the match being kept, if one is) */
    for (;;) {
        int tag = fgetc(f);
        uint32_t n;
        if (tag == EOF || fread(&n, 4, 1, f) != 1) break;
        if (tag != 'H' && tag != 'B' && tag != 'A' && tag != 'E' && tag != 'T') { if (fseek(f, (long)n, SEEK_CUR)) break; continue; }
        char *b = malloc((size_t)n + 1);
        if (!b || fread(b, 1, n, f) != n) { free(b); break; }
        b[n] = 0;
        if (tag == 'H') {
            char h[200], version[16] = "";
            const char *v;
            if ((v = strstr(b, "version = "))) sscanf(v + 10, "%15s", version);
            if ((v = strstr(b, "date = "))) sscanf(v + 7, "%23[^\n]", date);
            snprintf(h, sizeof h, "format = 1\nversion = %s\ndate = %s\nonline = %d\nremoved = 1\n", version, date,
                     (v = strstr(b, "online = ")) ? atoi(v + 9) : 0);
            hist_chunk('H', h);
        } else if (tag == 'T') { if (n == sizeof(GameType)) hist_chunk('N', ((const GameType *)b)->name); }
        else hist_chunk((char)tag, b), battles += tag == 'B';
        free(b);
    }
    fclose(f);
    int y, mo, d, h, mi;
    if (!strncmp(file, "auto_", 5)) snprintf(name, sizeof name, "%.*s", (int)strcspn(file, "."), file);
    else if (sscanf(date, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) == 5) snprintf(name, sizeof name, "auto_%04d%02d%02d_%02d%02d00r", y, mo, d, h, mi);
    else battles = 0;
    if (battles) hist_put(name, HS.b + start, HS.n - start);
    HS.n = was, HS.mark = mark;
}

/* the oldest of the recorder's own past `keep`, removed (their matches stay in the list) */
static void prune(void)
{
    char dir[700];
    snprintf(dir, sizeof dir, "%sreplays", ui_folder());
    int n = 0;
    int gone = 0;
    char **names = SDL_GlobDirectory(dir, "auto_*.tm2r", 0, &n);
    if (!names) return;
    /* (their names are their dates, oldest first) */
    qsort(names, (size_t)n, sizeof *names, name_order);
    for (int i = 0; i + keep_n < n; i++) {
        char p[900];
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        if (!strcmp(p, R.path)) continue;
        hist_from_replay(p, names[i]);
        remove(p);
        gone = 1;
    }
    if (gone) hist_save();
    SDL_free(names);
}

static int key_busy(void);
static void flush_block(void)
{
    if (!R.f) { R.blk_n = 0; R.blk_frames = 0; return; } /* (no file: the spectators' only) */
    if (!R.blk_frames || key_busy()) return;
    mz_ulong z = mz_compressBound((mz_ulong)R.blk_n);
    uint8_t *out = malloc(12 + z);
    if (out && mz_compress2(out + 12, &z, R.blk, (mz_ulong)R.blk_n, 6) == MZ_OK) {
        uint32_t first = (uint32_t)R.blk_first, count = (uint32_t)R.blk_frames, raw = (uint32_t)R.blk_n;
        memcpy(out, &first, 4); memcpy(out + 4, &count, 4); memcpy(out + 8, &raw, 4);
        chunk('F', out, 12 + z);
        R.f_written++;
    }
    free(out);
    R.blk_n = 0;
    R.blk_frames = 0;
    fflush(R.f);
}
static void put_frame(uint64_t frame)
{
    if (!R.f && !L.have) return; /* (only the match's place in the list) */
    uint32_t v[16][4], hash;
    uint8_t set[16][4];
    if (!killcam_rec_get(frame, v, set, &hash)) return;
    uint64_t mask = 0;
    for (int h = 0; h < 16; h++) for (int k = 0; k < 4; k++) if (set[h][k]) mask |= 1ull << (4 * h + k);
    if (L.have && frame >= L.next) { /* (the spectators': every frame, in order; one missing: not this battle any more) */
        if (frame != L.next) { spec_battle_drop(); L.have = 0; L.blk_n = 0; L.blk_frames = 0; }
        else {
            L.next++;
            if (!L.blk_frames) L.first = (uint32_t)frame, L.hash = hash;
            memcpy(L.blk + L.blk_n, &hash, 4), memcpy(L.blk + L.blk_n + 4, &mask, 8), L.blk_n += 12;
            for (int j = 0; j < 64; j++) if (mask >> j & 1) { memcpy(L.blk + L.blk_n, &v[j / 4][j % 4], 4); L.blk_n += 4; }
            if (++L.blk_frames >= LIVE_BLOCK) live_flush();
        }
    }
    if (!R.f) return;
    if (!R.blk_frames) R.blk_first = frame;
    if (R.blk_cap < R.blk_n + 12 + 256 && !(R.blk = realloc(R.blk, R.blk_cap = R.blk_n + 65536))) { R.blk_cap = R.blk_n = 0; return; }
    memcpy(R.blk + R.blk_n, &hash, 4); R.blk_n += 4;
    memcpy(R.blk + R.blk_n, &mask, 8); R.blk_n += 8;
    for (int h = 0; h < 16; h++) for (int k = 0; k < 4; k++)
        if (set[h][k]) { memcpy(R.blk + R.blk_n, &v[h][k], 4); R.blk_n += 4; }
    if (++R.blk_frames >= BLOCK) flush_block(); /* (a keyframe still packing: they wait) */
}

/* The layout a keyframe needs (another version can play a replay only at the same one; the user's 2026-12-01: a newer
 * version may play it, warned it can differ): where the game's code and data are (rc_layout_id, the recompiler's) and
 * the shape of the port's own part of the state */
extern const char rc_layout_id[];
uint32_t killcam_state_layout(void); /* vplus/killcam.c */
const char *replay_layout(void)
{
    static char s[40];
    if (!s[0]) {
        snprintf(s, sizeof s, "%s-%08x", rc_layout_id, killcam_state_layout());
        fprintf(stderr, "replay: this version's layout %s\n", s);
    }
    return s;
}
#define REPLAY_LAYOUT_V114 "08bc7063a0bb-8a1f0ac7" /* (the v1.1.4 release's: its build logged it, and its replays play here frame for frame) */
/* the versions from before the layout was written in a replay (v1.1.4): theirs, as their builds had it */
static const struct { const char *version, *layout; } known_layouts[] = {
    {"v1.1.4", REPLAY_LAYOUT_V114},
};
static const char *layout_of_version(const char *version)
{
    for (size_t i = 0; i < sizeof known_layouts / sizeof known_layouts[0]; i++)
        if (!strcmp(known_layouts[i].version, version)) return known_layouts[i].layout;
    return "";
}

/* its text (room for every mod: it was 8 KB, and a server's list past 94 mods lost its last ones, the arenas: 2026-12-29) */
static void header_text(void)
{
    char *t = header_now, *w = t, *end = t + sizeof header_now;
    time_t now = time(NULL);
    struct tm tm = *localtime(&now);
    w += snprintf(w, (size_t)(end - w), "format = 1\nversion = %s\nlayout = %s\ndate = %04d-%02d-%02d %02d:%02d\n",
                  update_current(), replay_layout(), tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    header_same = (size_t)(w - t);
    w += snprintf(w, (size_t)(end - w), "online = %d\n", netplay_in_match());
    w += snprintf(w, (size_t)(end - w), "codes = 1\nlooks = 1\n"); /* (looks: skins are not in the match's state, v1.1.39 on; replay_old_skins)
    * (the energy codes' presses in the input: humans_codes_port) */
    for (int i = 0; i < VP_COUNT && w < end - 64; i++) w += snprintf(w, (size_t)(end - w), "vp %s = %d\n", vp_changes[i].key, vp_value((VpChangeId)i));
    /* the mods: the mod cars in their table's order (the cars' numbers in the keyframe are 0x20 + their place), then the
     * other mods on (arenas); playback puts this list in force as a server's (mods_online_set) */
    int mod_cars_count(void), mod_car_mod(int number); /* vplus/mod_cars.c */
    for (int k = 0; k < mod_cars_count() && w < end - 96; k++) {
        const Mod *m = mods_get(mod_car_mod(0x20 + k));
        if (m) w += snprintf(w, (size_t)(end - w), "mod = %s %016llx %s\n", m->uid, m->fingerprint, m->name);
    }
    for (int i = 0; i < mods_count() && w < end - 96; i++) {
        const Mod *m = mods_get(i);
        if (mod_on(m) && m->kind != MOD_SKIN && m->kind != MOD_CHARACTER && m->kind != MOD_TEXTURES)
            w += snprintf(w, (size_t)(end - w), "mod = %s %016llx %s\n", m->uid, m->fingerprint, m->name);
    }
}
static char *file_same; /* the open file's */
static void header(void) { header_text(); chunk_text('H', header_now); }
static int header_changed(void) /* other mods or rules than the open file's (another server, a switch in Options) */
{
    header_text();
    return !file_same || strcmp(file_same, header_now + header_same) != 0;
}
static void open_file(void)
{
    char dir[700];
    snprintf(dir, sizeof dir, "%sreplays", ui_folder());
    SDL_CreateDirectory(dir);
    time_t now = time(NULL);
    struct tm tm = *localtime(&now);
    snprintf(R.path, sizeof R.path, "%s/auto_%04d%02d%02d_%02d%02d%02d.tm2r", dir, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    static int at_exit;
    if (!at_exit) { at_exit = 1; atexit(replay_shutdown); }
    R.f = fopen(R.path, "wb");
    if (!R.f) { fprintf(stderr, "replay: cannot write %s\n", R.path); return; }
    fwrite("OTM2RPL1", 1, 8, R.f);
    header();
    free(file_same);
    file_same = SDL_strdup(header_now + header_same); /* (SDL's and C's are the same here: free) */
    R.battles = 0;
    R.online = netplay_in_match();
    fprintf(stderr, "replay: recording into %s\n", R.path);
    prune();
}
static void close_file(void)
{
    if (!R.f) return;
    flush_block();
    fclose(R.f);
    R.f = NULL;
    fprintf(stderr, "replay: %s done (%d battle%s)\n", R.path, R.battles, R.battles == 1 ? "" : "s");
}

/* A keyframe: the machine copied now (on the game's thread: its RAM and the devices), packed and deflated on a thread of
 * its own (about 100 ms: online the others would wait for this machine), written once done; the frames after it wait
 * in memory meanwhile (flush_block) */
size_t net_state_raw(uint8_t **raw);                                   /* net/game_tm2.c */
size_t net_state_pack_raw(const uint8_t *raw, size_t n, uint8_t **out);
static struct { SDL_Thread *t; uint8_t *raw, *z; size_t n, zn; uint32_t frame; uint64_t t0; } KT;
static SDL_AtomicInt key_done;
static int KT_done(void) { return SDL_GetAtomicInt(&key_done) != 0; }
static int key_pack(void *u) { (void)u; KT.zn = net_state_pack_raw(KT.raw, KT.n, &KT.z); SDL_SetAtomicInt(&key_done, 1); return 0; }
static void key_finish(int wait) /* a keyframe packed: written (wait: until it is) */
{
    if (!KT.t || (!wait && !KT_done())) return;
    SDL_SetAtomicInt(&key_done, 0);
    SDL_WaitThread(KT.t, NULL);
    KT.t = NULL;
    free(KT.raw);
    KT.raw = NULL;
    if (KT.zn && R.f) {
        uint8_t *c = malloc(4 + KT.zn);
        if (c) {
            memcpy(c, &KT.frame, 4);
            memcpy(c + 4, KT.z, KT.zn);
            chunk('K', c, 4 + KT.zn);
            free(c);
        }
        fprintf(stderr, "replay: keyframe at frame %u (%u KB, packed in %.0f ms)\n", KT.frame, (unsigned)(KT.zn / 1024),
                (SDL_GetTicksNS() - KT.t0) / 1e6);
    } else if (!KT.zn) fprintf(stderr, "replay: no keyframe at frame %u\n", KT.frame);
    free(KT.z);
    KT.z = NULL;
    KT.zn = 0;
}
/* the settings a battle is loaded from (replay_launch: its keyframe's, or a spectator's 'S' chunk) */
typedef struct { const char *sym; uint32_t addr, n; } SetPart;
static const SetPart set_parts[4] = {
    {NULL, 0x8016475Cu, 48},                  /* sessionSettings */
    {"portSettingsHumanCar", 0, 2 * 16},      /* the cars' numbers (car_numbers.h) */
    {"portSettingsOpponentCar", 0, 2 * 16},
    {"sessionPortHumanCars", 0, 14},          /* players 3..'s settings bytes */
};
enum { LIVE_SET_BYTES = 48 + 32 + 32 + 14 };
static uint32_t set_part_at(int i) { return set_parts[i].sym ? port_sym(set_parts[i].sym) : GA(0x8016475Cu); }
static void live_settings(uint8_t *out)
{
    for (int i = 0; i < 4; out += set_parts[i].n, i++)
        for (uint32_t k = 0, a = set_part_at(i); k < set_parts[i].n; k++) out[k] = a ? mem_r8(&M.cpu, a + k) : 0;
}
static void keyframe(uint64_t frame)
{
    key_finish(1); /* (one before it still packing: written first) */
    if (!R.f) { /* (its arena, as below) */
        char a[32];
        snprintf(a, sizeof a, "arena = %d\n", mem_r8(&M.cpu, GA(0x8016475Cu) + 24));
        if (HS.n && HS.n != HS.mark) hist_chunk('A', a);
        if (L.have || !L.setup_on) { R.have_key = 1; R.next = frame; return; } /* (no file, no spectators to come: no copy of the machine) */
    }
    uint64_t t0 = SDL_GetTicksNS();
    KT.n = net_state_raw(&KT.raw);
    if (KT.n && !L.have && L.setup_on) { /* (the battle's first: the spectators' start, with the settings replay_launch reads) */
        uint8_t set[LIVE_SET_BYTES], *copy = R.f ? malloc(KT.n) : KT.raw;
        live_settings(set);
        uint32_t fr = (uint32_t)frame;
        char a[32];
        snprintf(a, sizeof a, "arena = %d\n", mem_r8(&M.cpu, GA(0x8016475Cu) + 24));
        FILE *f = R.f;
        R.f = NULL; /* (these two chunks the spectators' only) */
        chunk_text('A', a);
        chunk('S', set, sizeof set);
        R.f = f;
        L.setup_on = 0;
        if (copy && R.f) memcpy(copy, KT.raw, KT.n);
        spec_battle_begin(L.setup, L.n, copy, KT.n, fr);
        L.have = 1;
        L.next = frame;
        L.blk_n = 0;
        L.blk_frames = 0;
        if (!R.f) KT.raw = NULL; /* (given) */
    }
    if (KT.n && !R.f) { /* no file: nothing to pack */
        free(KT.raw);
        KT.raw = NULL;
        R.have_key = 1;
        R.next = frame;
        return;
    }
    if (!KT.n) { fprintf(stderr, "replay: no keyframe at frame %llu\n", (unsigned long long)frame); return; }
    flush_block();
    { /* the arena the keyframe has (a battle joined while it was on: the host's, not the one this PC loaded first, which
       * its 'B' chunk names; Joodeh's 2026-12-01: "1 OF 34: LOS ANGELES" played Cyburbia) */
        char a[32];
        snprintf(a, sizeof a, "arena = %d\n", mem_r8(&M.cpu, GA(0x8016475Cu) + 24));
        chunk_text('A', a);
    }
    KT.frame = (uint32_t)frame;
    KT.t0 = t0;
    KT.zn = 0;
    SDL_SetAtomicInt(&key_done, 0);
    KT.t = SDL_CreateThread(key_pack, "replay keyframe", NULL);
    if (!KT.t) { key_pack(NULL); KT.t = NULL; } /* (no thread: here) */
    R.have_key = 1;
    R.next = frame;
    if (getenv("TM2PC_REPLAY_DEBUG"))
        fprintf(stderr, "replay: keyframe at frame %llu copied in %.1f ms\n", (unsigned long long)frame, (SDL_GetTicksNS() - t0) / 1e6);
}

/* tests: TM2PC_REPLAY_DUMP=<path>,<frame>: the cars' records (2 humans, 9 computer cars) as frame <frame> starts, recording
 * or playing (<path>.rec1.. / <path>.play1.., a number a battle): what parts the two */
#include "runtime/rebase_table.h"
#include "cars.h"
static void test_dump(uint64_t frame)
{
    static int read = 0;
    static char path[600];
    static long long at = -1;
    if (!read) {
        read = 1;
        const char *e = getenv("TM2PC_REPLAY_DUMP");
        if (e && sscanf(e, "%599[^,],%lld", path, &at) != 2) at = -1;
    }
    if (at < 0 || (long long)frame != at) return;
    char p[700];
    static int dumps; /* (each battle's, by its turn in this run) */
    snprintf(p, sizeof p, "%s.%s%d", path, replay_playing() ? "play" : "rec", ++dumps);
    FILE *f = fopen(p, "wb");
    fprintf(stderr, "replay: test dump at frame %lld into %s: %s\n", at, p, f ? "written" : "cannot write");
    if (!f) return;
    if (getenv("TM2PC_REPLAY_DUMP_RAM")) /* (the whole of the game's RAM: two runs diffed) */
        for (uint32_t i = 0; i < GUEST_RAM_BYTES; i++) fputc(mem_r8(&M.cpu, 0x80000000u + i), f);
    else {
        for (uint32_t i = 0; i < 2 * HUMAN_REC_SIZE; i++) fputc(mem_r8(&M.cpu, HUMAN_REC(0) + i), f);
        for (uint32_t i = 0; i < 9 * AI_REC_SIZE; i++) fputc(mem_r8(&M.cpu, AI_REC(0) + i), f);
    }
    fclose(f);
}
/* killcam_frame, each live battle frame's start (frame: the frame about to run) */
void replay_battle_frame(uint64_t frame)
{
    if (guest_call(GA(0x8011EDC4u), 0, 0, 0, 0)) return; /* gameIsAttractDemo: the title's demo is no match of the player's */
    test_dump(frame);
    R.idle = 0;
    play_check();
    if (replay_playing()) { play_frame(frame); return; } /* (a replay playing is not recorded) */
    static int test_rec = -2; /* tests: TM2PC_REPLAY_RECORD=1, recorded whatever the setting (0: not) */
    if (test_rec == -2) test_rec = getenv("TM2PC_REPLAY_RECORD") ? atoi(getenv("TM2PC_REPLAY_RECORD")) != 0 : -1;
    int live = spec_keep_on(), file = test_rec >= 0 ? test_rec : rec_on; /* (live: the match's spectators') */
    if (rbs_resimulating) return;
    if (frame == 0) R.over = 0;
    if (R.over) return;
    key_finish(0); /* (a keyframe packed meanwhile: written) */
    /* a battle's start (frame 0): its chunk; its keyframe a frame later, at frame 1's start, once the port's battle-start
     * work has run (where the cars start, its own blocks set: some of it reads the port's state outside the keyframe; a
     * tournament's replay parted at frame 1) */
    if (frame == 0 || (frame >= 1 && R.key_due) || !R.have_key) {
        /* (a file is of one set of mods and rules, its header's: joining a server within two minutes of a match offline, or
         * of another server's, went on in the same file, and its cars were looked up in the wrong list: rainbow textures and a
         * replay gone its own way: 2026-12-29) */
        if (frame == 0 && R.f && (!file || header_changed())) { key_finish(1); close_file(); } /* (or recording was turned off) */
        if (!R.f && file) open_file();
        if (frame == 0) { /* a battle's start */
            flush_block();
            if (L.have) { live_flush(); spec_battle_end((uint32_t)L.next); } /* (a Survival's round: the one before over, no results) */
            L.have = L.setup_on = 0;
            L.n = 0;
            R.online = netplay_in_match();
            if (live) { /* (the header: a file's is at its start) */
                FILE *f = R.f;
                R.f = NULL;
                L.setup_on = 1;
                header();
                R.f = f;
            }
            char b[2200];
            int ui_play_players(void);
            int ui_replay_survival(void); /* ui/options.c */
            int ui_battle_live(void);
            /* (live: the port's Challenge Match rules ran (a Challenge Match, Survival); a tournament's level without them) */
            snprintf(b, sizeof b, "battle = %d\narena = %d\nplayers here = %d\nsurvival = %d\nlive = %d\n", R.battles,
                     mem_r8(&M.cpu, GA(0x8016475Cu) + 24), ui_play_players(), ui_replay_survival(), ui_battle_live());
            int music_mod_level(void); /* music/music.c */
            if (mod_arena_on()) /* (a mod arena: which one, the level number the same for all of them; its music) */
                snprintf(b + strlen(b), sizeof b - strlen(b), "mod arena = %s\nmod music = %d\n", mod_arena_uid(), music_mod_level());
            { /* each player's name as the feed and the markers show it (online: each one's own; the viewer's PC has other
               * profiles: Joodeh's 2026-12-01, his name on another player's car) */
                void vp_human_name_upper(int h, char *out, size_t n); /* vplus/fixes.c */
                int humans = (int)mem_r32(&M.cpu, GA(0x80181014u));
                for (int h = 0; h < humans && h < 16; h++) {
                    char nm[32];
                    vp_human_name_upper(h, nm, sizeof nm);
                    for (char *q = nm; *q; q++) if (*q == '\n' || *q == '\r') *q = ' ';
                    snprintf(b + strlen(b), sizeof b - strlen(b), "name %d = %s\n", h, nm);
                }
                int ui_match_human_picture(int h); /* ui/options.c: their portraits (OpenTM2 TV's card before the match) */
                for (int h = 0; h < humans && h < 16; h++)
                    if (ui_match_human_picture(h) >= 0)
                        snprintf(b + strlen(b), sizeof b - strlen(b), "pic %d = %d\n", h, ui_match_human_picture(h));
                for (int h = 0; h < humans && h < 16; h++) /* (their cars' colors, whoever this PC shows them of) */
                    if (ui_human_paint(h, 0) >= 0) snprintf(b + strlen(b), sizeof b - strlen(b), "paint %d = %d\n", h, ui_human_paint(h, 0));
            }
            { /* what the match is, for whoever picks replays without playing them (tools/tv) */
                const char *ui_match_kind(void); /* ui/options.c */
                int four_computer_cars(void), vp_minion_opponent(void), mod_cars_human_car(int h), mod_car_mod(int number);
                int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)), cpus = four_computer_cars(), mod_cars = 0;
                if (vp_minion_opponent() >= 0 && cpus > 0) cpus--; /* (no car: Minion's own place) */
                for (int h = 0; h < humans && h < 16; h++) mod_cars += mod_car_mod(mod_cars_human_car(h)) >= 0 && mods_get(mod_car_mod(mod_cars_human_car(h)))->kind == MOD_CHARACTER;
                const GameType *t = battle_match_type();
                snprintf(b + strlen(b), sizeof b - strlen(b), "kind = %s\nmode = %s\nteams = %d\ncomputer cars = %d\nmod cars = %d\n", ui_match_kind(),
                         t->mode >= 0 && t->mode < MODE_COUNT ? battle_mode_names[t->mode] : "", battle_match_teams(), cpus, mod_cars);
            }
            if (!R.online) { /* the computer cars, for the line-up: past the ninth they come with the keyframe, after it */
                int four_computer_cars(void);
                int cpus = four_computer_cars();
                snprintf(b + strlen(b), sizeof b - strlen(b), "ai cars =");
                for (int i = 0; i < cpus && i < 16; i++) {
                    int car = (int16_t)guest_call(GA(0x8013783Cu), GA(0x8016475Cu), (uint32_t)i, 0, 0);
                    snprintf(b + strlen(b), sizeof b - strlen(b), " %d", car >= 0 && car <= 14 ? car : -1);
                }
                snprintf(b + strlen(b), sizeof b - strlen(b), "\n");
            }
            chunk_text('B', b);
            hist_battle(b, battle_match_type()->name);
            chunk('M', battle_match(), sizeof(MatchSetup)); /* (the match's rules and game type, as the port ran it: online, the host's) */
            chunk('T', battle_match_type(), sizeof(GameType));
            R.battles++;
            R.key_due = 1;
            R.have_key = 0;
            R.f_written = 0;
            return;
        }
        R.key_due = 0;
        keyframe(frame);
        return;
    }
    int back = netplay_unconfirmed_steps();
    final_to = frame > (uint64_t)back ? frame - (uint64_t)back : 0;
    while (R.next < final_to) put_frame(R.next++);
}
/* net/game_tm2.c: the host's state just put in place (a joining PC's battle start, a resync) */
void replay_state_loaded(void)
{
    if (R.over || (!R.f && !R.have_key && !R.key_due)) return;
    if (L.have) L.have = 0, L.setup_on = 1; /* (the spectators', were this machine the host: the battle from this state on) */
    /* (its keyframe at the next frame's start, as every keyframe: taken here, in the middle of the frame's work, a replay
     * loading it at a frame's start ran a frame unlike the battle's; the frames before it are not written) */
    if (!R.f_written) R.blk_n = R.blk_frames = 0; /* (the battle's first frames, before the host's state: its start is this) */
    else flush_block();                          /* (a resync in the battle: its frames so far kept, a keyframe here) */
    R.key_due = 1;
    R.have_key = 0;
}
/* the battle over (its results: ui/options.c; else killcam_frame out of battle): its last frames, its result */
static void play_report(void);
void replay_battle_over(const char *result)
{
    play_report();
    if (!R.have_key) return;
    key_finish(1);
    int killcam_battle_frame(void);
    /* (the frames the kill cam recorded and that are final: online, a player who left or was cut off keeps only the
     * frames every machine's inputs were known for, so a replay never plays a guess) */
    uint64_t last = (uint64_t)killcam_battle_frame();
    int back = netplay_unconfirmed_steps();
    if (back) last = last > (uint64_t)back ? last - (uint64_t)back : 0;
    else if (R.online && !netplay_in_match() && final_to < last) last = final_to; /* (the session gone: the last known final) */
    while (R.next < last) put_frame(R.next++);
    flush_block();
    if (L.have) { live_flush(); spec_battle_end((uint32_t)last); L.have = 0; }
    char e[3600];
    snprintf(e, sizeof e, "frames = %llu\nresult = %s\n", (unsigned long long)last, result ? result : "");
    if (result) { /* (how it went: each car's human (-1 a computer car), car, kills, deaths, damage, place, lives left, points) */
        snprintf(e + strlen(e), sizeof e - strlen(e), "seconds = %d\n", match_seconds());
        for (int i = 0; i < match_cars() && i < MATCH_MAX; i++) {
            const MatchCar *m = match_car(i);
            snprintf(e + strlen(e), sizeof e - strlen(e), "car %d = %d %d %d %d %d %d %d %d\n", i, m->human, m->car, m->kills, m->deaths,
                     m->damage, m->place, m->lives, m->points);
        }
    }
    chunk_text('E', e);
    hist_end(e, last, result != NULL);
    if (R.f) fflush(R.f);
    R.have_key = 0;
    R.over = 1;
}
/* killcam_frame, out of battle: the battle's last frames written; a while out of battle, the file closed */
void replay_out_of_battle(void)
{
    replay_battle_over(NULL);
    if ((R.f || HS.n) && ++R.idle > IDLE_CLOSE) { close_file(); HS.n = 0; }
}
static int key_busy(void) { return KT.t != NULL; }
void replay_shutdown(void) { if (R.have_key) replay_out_of_battle(); close_file(); }

/* ---- playback: a file's battles one after another (Options > Replays' Watch; tests: TM2PC_REPLAY_PLAY=<file>) ----
 * Its first battle set up and loaded as recorded (replay_launch), its keyframe put in place at the battle's first frame,
 * then each frame's inputs from the file; each frame's cars checked against the recorded hash. The next battle: a Survival
 * round or a tournament's level the game starts itself (its first frame takes the next battle's keyframe), a Challenge
 * Match's (a playlist's next match, a Versus Tournament's stage) launched again from its results (replay_next_request).
 * The recording's end (or a battle past its last): the battle quits, as the pause menu's Quit, and Options > Replays. */
typedef struct { uint32_t hash; uint64_t mask; uint32_t v[64]; } PFrame;
typedef struct {
    uint8_t *key; size_t key_n; uint64_t key_frame;
    PFrame *fr; uint64_t first, n;
    MatchSetup match;     /* the battle's rules and game type (as the port ran it) */
    GameType type;
    int have_match, have_type, players, survival; /* players: on the recording PC; survival: a Survival run's flags */
    int live;             /* the port's Challenge Match rules on (a tournament's level: off) */
    char arena_uid[40];   /* a mod arena's mod, "" none */
    int arena_music;      /* its music (another arena's track, 1..8; 0 its own or at random) */
    struct { uint8_t *key; size_t n; uint64_t frame; } rk[16]; /* later keyframes (resyncs): each put in place at its frame */
    int nrk, rk_next;
    signed char ai_cars[16]; /* the computer cars (-1 a mod's, or not known) */
    int paints[16];       /* each player's car color (car_paint.h), -1 none */
    int pics[16];         /* each player's portrait as recorded, -1 none in the file */
    char names[16][32];   /* each player's name as recorded ("": none in the file, v1.1.4's) */
    uint8_t set[LIVE_SET_BYTES]; int have_set; /* (a spectator's battle: its settings, its keyframe not here before it loads) */
} PBattle;
enum { PB_MAX = 96 };
static struct {
    int tried, on;
    PBattle b[PB_MAX];
    int nb, cur;          /* the battles; the one playing (-1 none yet) */
    int started, ended;   /* this battle: its keyframe in place; 1 its recording over, 2 reported */
    uint64_t parted;      /* this battle: the first frame whose cars differed (+1), 0 none */
    int parted_won;       /* and that was after the match was won */
    uint64_t ndiff;       /* this battle: the frames whose cars differed */
    int pause_req;        /* the viewer's Start: the pause menu next */
    uint64_t checked;
    int quit;             /* the battle asked to quit (the recording over) */
    int first_battle;     /* the battle replay_launch set up: the first to play */
    int key_in;           /* this battle's keyframe in place */
    int online;           /* recorded online: the online rules while it plays (vp_online_rules) */
    int several;          /* 2 or more players on the recording PC: none is this PC's here (one view) */
    int live;             /* a match watched as it is played (net/spectate.h): its frames still coming */
    int live_end; uint64_t live_frames; /* its battle's last frame known */
    int fast, wait;       /* (live) running on unseen to where the match is; frames awaited */
    char date[24];        /* when it was recorded */
    int looks;            /* skins only drawn, not in the state (v1.1.39 on) */
    int codes;            /* recorded with the energy codes' presses in the input (v1.1.13 on: humans_codes_port) */
    char path[900];       /* its file (RESTART: again) */
    char mod_uid[MODS_MAX][40], mod_name[MODS_MAX][64]; /* the mods it was recorded with, in order */
    unsigned long long mod_fp[MODS_MAX];
    int mods;
    int vp[VP_COUNT], vp_had[VP_COUNT], vp_saved[VP_COUNT], vp_on_now; /* the Vanilla Plus values it ran with (had: in the file) */
} P;
static char pending_play[900];
static int launch_at; /* the battle replay_launch sets up (0, or the next after a Challenge Match's results) */
static int start_at;  /* the battle the viewer chose to start from (Options > Replays' Start from): RESTART's */
#define CB (&P.b[P.cur < 0 ? 0 : P.cur])
int replay_online(void) { return P.on && P.online; }
int replay_several(void) { return P.on && (P.online || P.several); } /* no player of it is this PC's: one view, the viewer's */
int replay_old_skins(void) { return P.on && !P.looks; }
int replay_old_codes(void) { return P.on && !P.codes; } /* (a replay from before the port read the energy codes) */
const char *replay_human_name(int h) /* player h's name as recorded while a replay plays (NULL: none recorded) */
{
    if (!P.on || h < 0 || h >= 16 || !P.nb) return NULL;
    const PBattle *b = &P.b[P.cur >= 0 ? P.cur : P.first_battle < P.nb ? P.first_battle : 0];
    return b->names[h][0] ? b->names[h] : NULL;
}
int replay_human_paint(int h) /* player h's car color as recorded, -1 none */
{
    if (!P.on || h < 0 || h >= 16 || !P.nb) return -1;
    return P.b[P.cur >= 0 ? P.cur : P.first_battle < P.nb ? P.first_battle : 0].paints[h];
}
int replay_ai_car(int i) /* the replay's computer car i for the line-up, -1 not known */
{
    if (!P.on || !P.nb || i < 0 || i > 15) return -1;
    return P.b[P.cur >= 0 ? P.cur : P.first_battle < P.nb ? P.first_battle : 0].ai_cars[i];
}
int replay_human_picture(int h) /* player h's portrait as recorded while a replay plays (-1: none recorded) */
{
    if (!P.on || h < 0 || h >= 16 || !P.nb) return -1;
    return P.b[P.cur >= 0 ? P.cur : P.first_battle < P.nb ? P.first_battle : 0].pics[h];
}
static void play_header(const char *t, size_t n)
{
    char line[256];
    for (size_t i = 0; i < n;) {
        size_t k = 0;
        while (i < n && t[i] != '\n' && k < sizeof line - 1) line[k++] = t[i++];
        line[k] = 0;
        i++;
        char key[96];
        int v;
        char uid[40], name[64] = "";
        unsigned long long fp;
        if (sscanf(line, "online = %d", &v) == 1) P.online = v;
        else if (sscanf(line, "codes = %d", &v) == 1) P.codes = v;
        else if (sscanf(line, "looks = %d", &v) == 1) P.looks = v;
        else if (!strncmp(line, "date = ", 7)) snprintf(P.date, sizeof P.date, "%.23s", line + 7);
        else if (P.mods < MODS_MAX && sscanf(line, "mod = %39s %llx %63[^\n]", uid, &fp, name) >= 2) {
            snprintf(P.mod_uid[P.mods], 40, "%s", uid);
            snprintf(P.mod_name[P.mods], 64, "%s", name);
            P.mod_fp[P.mods++] = fp;
        }
        else if (sscanf(line, "vp %95s = %d", key, &v) == 2)
            for (int j = 0; j < VP_COUNT; j++)
                if (!strcmp(vp_changes[j].key, key)) { P.vp[j] = v; P.vp_had[j] = 1; }
    }
}
static void play_rules(int on) /* the file's Vanilla Plus values in place while it plays, the player's back after */
{
    if (on == P.vp_on_now) return;
    P.vp_on_now = on;
    for (int j = 0; j < VP_COUNT; j++) {
        if (!P.vp_had[j] || j == VP_CAR_COLORS) continue; /* (looks: the player's own; a replay's colors: its page's Show colors) */
        if (on) { P.vp_saved[j] = vp_value((VpChangeId)j); vp_set((VpChangeId)j, P.vp[j]); }
        else vp_set((VpChangeId)j, P.vp_saved[j]);
    }
}
static PBattle *bt_in;     /* the battle the chunks read are of */
static void moments_forget(void);
void replay_seek_end(void);
static void play_free(void)
{
    moments_forget();
    for (int i = 0; i < P.nb; i++) {
        free(P.b[i].key);
        free(P.b[i].fr);
        for (int k = 0; k < P.b[i].nrk; k++) free(P.b[i].rk[k].key);
    }
    bt_in = NULL;
    memset(&P, 0, sizeof P);
}
int netplay_in_match(void);
/* a chunk of a replay (a file's, a live one's): 0 past the battles there is room for */
static int bt_over;        /* its end was read: what follows it, up to the next battle, is not of it */
static int frames_seen;    /* its frames have begun (a keyframe after them: a resync's) */
static int play_chunk(char tag, const uint8_t *b, uint32_t n)
{
    PBattle *bt = bt_in;
    if (tag == 'H') { play_header((const char *)b, n); return 1; }
    if (tag == 'B') {
        if (P.nb >= PB_MAX) return 0;
        bt = bt_in = &P.b[P.nb++];
        frames_seen = bt_over = 0;
        char t[1900];
        size_t k = n < sizeof t - 1 ? n : sizeof t - 1;
        memcpy(t, b, k);
        t[k] = 0;
        for (const char *q = strstr(t, "name "); q; q = strstr(q + 5, "name ")) {
            int h;
            char nm[32];
            if (sscanf(q, "name %d = %31[^\n]", &h, nm) == 2 && h >= 0 && h < 16) snprintf(bt->names[h], sizeof bt->names[h], "%s", nm);
        }
        if (getenv("TM2PC_TV_NAMES")) { /* (OpenTM2 TV: the names to show, a line each: an alias for whoever has not put theirs on
                                         * the website, tools/tv) */
            const char *q = getenv("TM2PC_TV_NAMES");
            for (int h = 0; h < 16 && *q; h++) {
                size_t w = strcspn(q, "\n");
                if (w && bt->names[h][0]) snprintf(bt->names[h], sizeof bt->names[h], "%.*s", (int)w, q);
                q += w + (q[w] == '\n');
            }
        }
        for (int h = 0; h < 16; h++) { /* (none in a file from before v1.1.38: -1) */
            char key[16];
            snprintf(key, sizeof key, "\npic %d = ", h);
            const char *q = strstr(t, key);
            bt->pics[h] = q ? atoi(q + strlen(key)) : -1;
            snprintf(key, sizeof key, "\npaint %d = ", h);
            q = strstr(t, key);
            bt->paints[h] = q ? atoi(q + strlen(key)) : -1;
        }
        const char *ai = strstr(t, "ai cars =");
        ai = ai ? ai + 9 : "";
        for (int i = 0; i < 16; i++) {
            int car, used = 0;
            bt->ai_cars[i] = -1;
            if (*ai == ' ' && sscanf(ai, " %d%n", &car, &used) == 1) bt->ai_cars[i] = (signed char)car, ai += used;
        }
        const char *ph = strstr(t, "players here = "), *sv = strstr(t, "survival = "), *lv = strstr(t, "live = ");
        bt->live = lv ? atoi(lv + 7) : 1;
        bt->players = ph ? atoi(ph + 15) : 1;
        bt->survival = sv ? atoi(sv + 11) : 0;
        const char *ma = strstr(t, "mod arena = ");
        if (ma) sscanf(ma + 12, "%39s", bt->arena_uid);
        const char *mm = strstr(t, "mod music = ");
        bt->arena_music = mm ? atoi(mm + 12) : 0;
        return 1;
    }
    if (tag == 'E') bt_over = 1;
    if (!bt || bt_over) return 1;
    if (tag == 'S' && n == LIVE_SET_BYTES) { memcpy(bt->set, b, n); bt->have_set = 1; return 1; }
    if (tag == 'M' && n == sizeof(MatchSetup)) { memcpy(&bt->match, b, n); bt->have_match = 1; return 1; }
    if (tag == 'M' && n == offsetof(MatchSetup, rules)) { /* (v1.1.35's, before Rules: OpenTM2) */
        memcpy(&bt->match, b, n); bt->match.rules = 0; bt->have_match = 1; return 1;
    }
    if (tag == 'M' && n == offsetof(MatchSetup, physics)) { /* (from before Physics: the PlayStation's) */
        memcpy(&bt->match, b, n); bt->match.physics = 0; bt->match.rules = 0; bt->have_match = 1; return 1;
    }
    if (tag == 'M' && n == offsetof(MatchSetup, hill_points)) { /* (from before King of the Hill's own points: they were points) */
        memcpy(&bt->match, b, n); bt->match.hill_points = bt->match.points; bt->match.physics = 0; bt->match.rules = 0; bt->have_match = 1; return 1;
    }
    if (tag == 'T' && n == sizeof(GameType)) { memcpy(&bt->type, b, n); bt->have_type = 1; return 1; }
    if (tag == 'T' && n == offsetof(GameType, energy_shield)) { /* (from before the Energy shield row: 3 s) */
        memcpy(&bt->type, b, n); bt->type.energy_shield = 0; bt->have_type = 1; return 1;
    }
    if (tag == 'K' && frames_seen && n > 4 && bt->nrk < 16) { /* (a resync's: its state at its frame) */
        uint32_t fr;
        memcpy(&fr, b, 4);
        bt->rk[bt->nrk].key = malloc(n - 4);
        if (bt->rk[bt->nrk].key) {
            memcpy(bt->rk[bt->nrk].key, b + 4, n - 4);
            bt->rk[bt->nrk].n = n - 4;
            bt->rk[bt->nrk++].frame = fr;
        }
        return 1;
    }
    if (tag == 'K' && !frames_seen && n > 4) { /* (the battle's start: the last keyframe before its frames) */
        free(bt->key);
        bt->key = malloc(n - 4);
        if (bt->key) memcpy(bt->key, b + 4, n - 4);
        bt->key_n = bt->key ? n - 4 : 0;
        uint32_t fr;
        memcpy(&fr, b, 4);
        bt->key_frame = fr;
    } else if (tag == 'F' && n > 12) {
        uint32_t first, count, raw;
        memcpy(&first, b, 4); memcpy(&count, b + 4, 4); memcpy(&raw, b + 8, 4);
        uint8_t *u = malloc(raw);
        mz_ulong ul = raw;
        if (!u || mz_uncompress(u, &ul, b + 12, n - 12) != MZ_OK) { free(u); return 1; }
        if (!frames_seen) bt->first = first;
        frames_seen = 1;
        if (first < bt->first) { free(u); return 1; }
        uint64_t need = first + count - bt->first;
        if (need > bt->n) {
            PFrame *q = realloc(bt->fr, need * sizeof *bt->fr);
            if (!q) { free(u); return 1; }
            bt->fr = q;
            memset(bt->fr + bt->n, 0, (need - bt->n) * sizeof *bt->fr);
            bt->n = need;
        }
        const uint8_t *r = u;
        for (uint32_t k = 0; k < count && r + 12 <= u + ul; k++) {
            PFrame *pf = &bt->fr[first + k - bt->first];
            memcpy(&pf->hash, r, 4); memcpy(&pf->mask, r + 4, 8); r += 12;
            for (int j = 0; j < 64; j++) if (pf->mask >> j & 1) { memcpy(&pf->v[j], r, 4); r += 4; }
        }
        free(u);
    }
    return 1;
}
static int play_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = len > 8 ? malloc((size_t)len) : NULL;
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len || memcmp(d, "OTM2RPL1", 8)) { fclose(f); free(d); return 0; }
    fclose(f);
    size_t i = 8;
    frames_seen = 0;
    bt_in = NULL;
    while (i + 5 <= (size_t)len) {
        char tag = (char)d[i];
        uint32_t n;
        memcpy(&n, d + i + 1, 4);
        const uint8_t *b = d + i + 5;
        if (i + 5 + n > (size_t)len) break;
        i += 5 + n;
        if (!play_chunk(tag, b, n)) break;
    }
    free(d);
    while (P.nb && (!P.b[P.nb - 1].key || !P.b[P.nb - 1].n)) { P.nb--; free(P.b[P.nb].key); free(P.b[P.nb].fr); memset(&P.b[P.nb], 0, sizeof P.b[0]); }
    P.cur = -1;
    fprintf(stderr, "replay: %s: %d battle%s\n", path, P.nb, P.nb == 1 ? "" : "s");
    return P.nb > 0;
}
int replay_playing(void) { return P.on; }
uint64_t replay_parted(void) { return P.on && !P.parted_won ? P.parted : 0; } /* (tv/tv.c) the frame it began to differ from the recording,
 * 0: as recorded, to the win at least (two of a server's matches, 2026-12-29: another place for a car in the moment after it) */
static void play_report(void);
static void play_quit(const char *why);
int replay_more_battles(void);
void replay_next_request(void);
static int playable(int i) { return P.b[i].key && P.b[i].n; } /* (its keyframe and frames in the file) */

/* ---- a match watched as it is played (a spectator: net/spectate.h) ----
 * The same playback: the battle's setup comes first (replay_live_begin), its state at its first frame is this machine's
 * own load with what differs put over it, and its frames arrive as the match goes on. Played live_behind frames behind
 * the newest (a late packet is not seen): a little under half a second, and a fifth of a second more each time the
 * frames run out (a connection that needs it), a second at most; LIVE_FAR further back than that (a match joined while it
 * was on, a slow load): run on unseen and unheard until it is there. Out of frames: it waits, never ahead of what the players did. */
enum { LIVE_BEHIND = 8, LIVE_BEHIND_MAX = 20, LIVE_FAR = 16 }; /* (20 frames a second) */
static int live_behind = LIVE_BEHIND;
void netplay_poll(void);
void ui_net_wait_notice(const char *title, const char *line); /* ui/options.c */
void ui_replay_mute(int on);                                  /* ui/options.c: the effects' volume */
int replay_live(void) { return P.on && P.live; }
static int live_setup(void) /* the setup that came: the replay's one battle (0: not usable) */
{
    size_t n, i = 0;
    const uint8_t *d = spec_setup_take(&n);
    if (!d) return 0;
    play_rules(0); /* (the one before it) */
    play_free();
    frames_seen = 0;
    while (i + 5 <= n) {
        uint32_t k;
        memcpy(&k, d + i + 1, 4);
        if (k > n - i - 5) break;
        if (!play_chunk((char)d[i], d + i + 5, k)) break;
        i += 5 + k;
    }
    P.tried = 1;
    P.cur = -1;
    P.on = P.live = P.nb == 1 && P.b[0].have_match && P.b[0].have_type && P.b[0].have_set;
    if (!P.on) fprintf(stderr, "spectating: the battle's setup is not usable\n");
    return P.on;
}
int replay_live_begin(void) /* (ui/options.c's lobby) the battle that came, launched next from the title */
{
    launch_at = start_at = 0;
    pending_play[0] = 0;
    return live_setup();
}
void replay_live_frames(const uint8_t *chunk, size_t n) /* (net/spectate.c) */
{
    if (!P.on || !P.live || P.nb != 1) return;
    play_chunk('F', chunk, (uint32_t)n);
    if (P.b[0].n) spec_next_frame((uint32_t)(P.b[0].first + P.b[0].n));
}
void replay_live_end(uint32_t frames) { if (P.on && P.live) P.live_end = 1, P.live_frames = frames; }
static void live_fast(int on, uint64_t behind)
{
    extern int rt_fast_forward, rt_unseen; /* main.c */
    static uint64_t shown;
    if (on != P.fast) {
        P.fast = on;
        rt_fast_forward = rt_unseen = on;
        ui_replay_mute(on);
        if (on) shown = 0;
        else ui_net_wait_notice(NULL, NULL);
        static uint64_t since;
        if (on) since = SDL_GetTicks();
        fprintf(stderr, "spectating: %s (%llu frames behind)", on ? "catching up" : "caught up", (unsigned long long)behind);
        if (on) fprintf(stderr, "\n"); else fprintf(stderr, ", in %.1f s\n", (double)(SDL_GetTicks() - since) / 1000);
    }
    if (on && SDL_GetTicks() - shown >= 200) {
        shown = SDL_GetTicks();
        char t[64];
        snprintf(t, sizeof t, "%llu:%02llu behind the match", (unsigned long long)(behind / 1200), (unsigned long long)(behind / 20 % 60));
        ui_net_wait_notice("CATCHING UP", t);
    }
}
/* held until `ready` (its notice after a moment); 0: it cannot come any more */
static int live_wait(int (*ready)(void), const char *title, const char *line, uint32_t most_ms)
{
    uint64_t t0 = SDL_GetTicks(), drawn = 0;
    int ok, noticed = 0;
    while (!(ok = ready()) && !spec_over()) {
        if (most_ms && SDL_GetTicks() - t0 > most_ms) break;
        if (SDL_GetTicks() - t0 >= (P.fast ? 0 : 700) && SDL_GetTicks() - drawn >= 100) {
            drawn = SDL_GetTicks();
            noticed = 1;
            ui_net_wait_notice(title, line);
        }
        netplay_poll();
        SDL_Delay(2);
    }
    if (noticed && !P.fast) ui_net_wait_notice(NULL, NULL);
    return ok;
}
static int live_state_here(void) { size_t n; return spec_state_got(&n) != NULL; }
static uint64_t live_at; /* the frame about to run */
static int live_frames_here(void) /* a little store again, not one frame at a time (or all there are) */
{
    uint64_t to = P.b[0].first + P.b[0].n;
    return P.live_end || (P.b[0].n && to >= live_at + (uint64_t)live_behind);
}
static int live_next_here(void)
{
    int netplay_server_playing(void); /* ui/options.c */
    return spec_setup_ready() || !netplay_server_playing();
}
static int live_key(void) /* the battle's state at its first frame: this machine's load, what differs put over it */
{
    uint8_t *mine = NULL, *h = NULL, *raw = NULL;
    size_t n = net_state_raw(&mine), hn, dn, rn = 0;
    size_t net_spec_base(const uint8_t *raw, size_t n, uint8_t **out); /* net/game_tm2.c */
    size_t net_spec_apply(const uint8_t *in, size_t len, const uint8_t *mine, size_t mine_n, uint8_t **raw);
    int net_state_raw_load(const uint8_t *raw, size_t n);
    if (n && (hn = net_spec_base(mine, n, &h)) != 0) {
        spec_base_send(h, hn);
        if (live_wait(live_state_here, "SPECTATING", "Waiting for the match...", 60000)) {
            const uint8_t *d = spec_state_got(&dn);
            rn = net_spec_apply(d, dn, mine, n, &raw);
            fprintf(stderr, "spectating: the match's state in place (%u bytes came)\n", (unsigned)dn);
        }
    }
    int ok = rn && net_state_raw_load(raw, rn);
    free(mine); free(h); free(raw);
    return ok;
}
/* each live frame's start: where the match is against this machine; 0: nothing more to play (the battle quits) */
static int live_pace(uint64_t frame)
{
    live_at = frame;
    netplay_poll(); /* (run unseen: the VBlanks' own poll, at that speed, is enough; a moment's wait needs this one) */
    uint64_t to = P.b[0].n ? P.b[0].first + P.b[0].n : 0;
    if (frame + 1 >= to && !P.live_end) { /* (the one after it too: its inputs are read before its own start; not here yet, they
                                           * were no one's, and the match parted from there) */
        if (P.b[0].n && !P.fast && live_behind < LIVE_BEHIND_MAX) {
            live_behind += LIVE_BLOCK;
            fprintf(stderr, "spectating: out of frames at %llu: %d frames kept ahead now\n", (unsigned long long)frame, live_behind);
        }
        if (!live_wait(live_frames_here, "SPECTATING", "Waiting for the match...", 0)) return 0;
        to = P.b[0].n ? P.b[0].first + P.b[0].n : 0;
    }
    uint64_t behind = to > frame ? to - frame : 0;
    static int told = -1;
    if (told < 0) told = getenv("TM2PC_NET_DEBUG") != NULL;
    if (told && frame % 200 == 0) fprintf(stderr, "spectating: frame %llu, %llu behind\n", (unsigned long long)frame, (unsigned long long)behind);
    int far_by = frame < P.b[0].first + 20 ? LIVE_BLOCK : LIVE_FAR; /* (the battle's first second: as near as it goes, at once) */
    if (P.fast ? behind <= (uint64_t)live_behind + 1 : behind > (uint64_t)(live_behind + far_by)) live_fast(!P.fast, behind);
    else if (P.fast) live_fast(1, behind);
    return 1;
}
static void play_quit(const char *why) /* the battle quits (as the pause menu's Quit): the replay's end */
{
    if (P.quit) return;
    P.quit = 1;
    tv_stop(why);
    fprintf(stderr, "replay: %s: the battle quits\n", why);
    if (P.live) { void killcam_forget(void); killcam_forget(); } /* (no kill cam of the last kill on the way out) */
    guest_call(GA(0x800D181Cu), 2, 0, 0, 0);
}
/* ---- back and forward (the user's 2026-12-30: rewind and fast forward, as photo mode has) ----
 * While a replay plays, the machine is kept every 10 seconds of the battle (its RAM and the port's kept blocks, packed
 * on a thread of its own: a few hundred KB each), from its first frame on. L2 moves a mark back along the bar, R2
 * forward, as on photo mode's timeline, and X goes there:
 * back, the latest kept moment before it comes back; then the frames up to it run unseen and unheard with their recorded
 * inputs, as fast as they run. The battle is the recording's own from there on, checked frame by frame as before. */
enum { STEP_FRAMES = 200, MOMENTS = 128, QUARTER = 5, MARK_MS = 6000, BAR_MS = 2500 };
size_t net_state_pack_raw(const uint8_t *raw, size_t n, uint8_t **out);  /* net/game_tm2.c */
size_t net_state_unpack_raw(const uint8_t *in, size_t len, uint8_t *raw, size_t cap);
size_t killcam_state_size(void), killcam_state_save(uint8_t *out, size_t cap); /* vplus/killcam.c */
int killcam_state_load(const uint8_t *in, size_t len);
void killcam_kill_get(int64_t k[5]), killcam_kill_put(const int64_t k[5]);
typedef struct { uint64_t frame; uint8_t *z; size_t n; int64_t kill[5]; } Moment;
static struct {
    Moment m[MOMENTS]; int n; uint64_t every;
    SDL_Thread *t; SDL_AtomicInt done; Moment in; /* the one being packed */
    uint8_t *raw; size_t raw_n;
    int on;               /* going somewhere: unseen */
    uint64_t to;          /* where */
    int asked; uint64_t mark, asked_at, tick_at; int held_for, eat; /* the mark moved, not gone to yet */
    uint64_t bar_until;   /* the bar shown (SDL_GetTicks) */
    uint64_t at;          /* the frame playing */
    uint64_t t0, from;    /* (the log) */
} S;
static int moment_pack(void *u) { (void)u; S.in.n = net_state_pack_raw(S.raw, S.raw_n, &S.in.z); SDL_SetAtomicInt(&S.done, 1); return 0; }
static void moment_finish(int wait)
{
    if (!S.t || (!wait && !SDL_GetAtomicInt(&S.done))) return;
    SDL_WaitThread(S.t, NULL);
    S.t = NULL;
    SDL_SetAtomicInt(&S.done, 0);
    if (S.in.n && S.n == MOMENTS) { /* full: every second one, twice as far apart */
        int k = 0;
        for (int i = 0; i < S.n; i++) if (i % 2) free(S.m[i].z); else S.m[k++] = S.m[i];
        S.n = k;
        S.every *= 2;
    }
    if (S.in.n) S.m[S.n++] = S.in;
    else free(S.in.z);
    memset(&S.in, 0, sizeof S.in);
}
static void moments_forget(void)
{
    moment_finish(1);
    size_t kept = 0;
    for (int i = 0; i < S.n; i++) kept += S.m[i].n, free(S.m[i].z);
    if (S.n) fprintf(stderr, "replay: %d moments kept, %.1f MB\n", S.n, (double)kept / 1048576);
    uint8_t *raw = S.raw;
    if (S.on) replay_seek_end();
    memset(&S, 0, sizeof S);
    S.raw = raw;
    S.every = STEP_FRAMES;
}
static void moment_keep(uint64_t frame) /* a frame's start: the machine kept, when it is time */
{
    moment_finish(0);
    if (S.t || (S.n && frame < S.m[S.n - 1].frame + S.every)) return;
    size_t cap = killcam_state_size();
    if (!S.raw && !(S.raw = malloc(cap))) return;
    if (!(S.raw_n = killcam_state_save(S.raw, cap))) return;
    S.in.frame = frame;
    killcam_kill_get(S.in.kill);
    S.t = SDL_CreateThread(moment_pack, "replay moment", NULL);
}
static void seek_unseen(int on)
{
    extern int rt_fast_forward, rt_unseen; /* main.c */
    void photo_hold(int on);  /* ui/photo.c: the last picture kept on the screen */
    if (on == S.on) return;
    S.on = on;
    void port_sounds_stop(void); /* vplus/killcam.c */
    port_sounds_stop();
    if (on) photo_hold(1);
    rt_fast_forward = rt_unseen = on;
    ui_replay_mute(on);
    if (on) return;
    photo_hold(0);
    void interp_snap(void); /* vplus/interp.c: another moment: nothing to blend from */
    interp_snap();
    S.bar_until = SDL_GetTicks() + BAR_MS;
    fprintf(stderr, "replay: from frame %llu to %llu in %llu ms\n", (unsigned long long)S.from, (unsigned long long)S.at,
            (unsigned long long)(SDL_GetTicks() - S.t0));
}
void replay_seek_end(void) { if (S.on) seek_unseen(0); } /* (killcam.c too: the final kill cam begins on the way) */
static uint64_t seek_last(void) { return CB->first + CB->n > CB->first + 20 ? CB->first + CB->n - 20 : CB->first; }
static int seek_go(uint64_t frame, uint64_t to) /* 1: the machine replaced (this frame is another now) */
{
    moment_finish(1);
    if (!S.n) return 0;
    if (to < S.m[0].frame) to = S.m[0].frame;
    if (to > seek_last()) to = seek_last();
    S.to = to, S.from = S.at = frame, S.t0 = SDL_GetTicks();
    if (to == frame || (to > frame && P.ended)) return 0;
    const Moment *b = NULL;
    for (int i = 0; i < S.n && S.m[i].frame <= to; i++) b = &S.m[i];
    int back = b && (to < frame || b->frame > frame);
    if (!back && to < frame) return 0;
    seek_unseen(1);
    if (!back) return 0;
    size_t cap = killcam_state_size();
    if (net_state_unpack_raw(b->z, b->n, S.raw, cap) != cap || !killcam_state_load(S.raw, cap)) {
        fprintf(stderr, "replay: the moment at frame %llu did not load\n", (unsigned long long)b->frame);
        seek_unseen(0);
        return 0;
    }
    killcam_kill_put(b->kill);
    S.at = b->frame;
    P.ended = 0;
    CB->rk_next = 0;
    while (CB->rk_next < CB->nrk && CB->rk[CB->rk_next].frame <= b->frame) CB->rk_next++;
    if (to <= b->frame) seek_unseen(0);
    return 1;
}
static uint64_t test_jump(uint64_t frame) /* tests: TM2PC_TEST_REPLAY_JUMPS=N:T,...: at frame N on, to frame T (each once, in turn) */
{
    static const char *p = (const char *)1;
    if (p == (const char *)1) p = getenv("TM2PC_TEST_REPLAY_JUMPS");
    unsigned long long n, t;
    if (!p || S.on || S.asked || sscanf(p, "%llu:%llu", &n, &t) != 2 || frame < n) return 0;
    p = strchr(p, ',');
    if (p) p++;
    return t;
}
int replay_mark_up(void) { return P.on && (S.asked || S.eat); } /* vplus/fixes.c: X and O are the mark's */
/* the viewer's L2, R2, X, and O; 1: the machine replaced */
static int seek_frame(uint64_t frame, uint16_t pad, uint16_t pressed)
{
    uint64_t now = SDL_GetTicks(), t = test_jump(frame);
    S.at = frame;
    moment_keep(frame);
    if (t) { S.asked = 0; return seek_go(frame, t); }
    if (S.on) { /* (drawn again a few frames before: the picture is that moment's when it is shown) */
        extern int rt_unseen;
        if (frame + 4 >= S.to) rt_unseen = 0;
        if (frame >= S.to) seek_unseen(0);
        return 0;
    }
    /* photo mode's timeline (ui/photo.c), the same buttons and the same pace: L2 back, R2 forward, a press a quarter second;
     * held: on, faster the harder the trigger is pressed and the longer it is held. X goes to the mark, O leaves it. The
     * match plays on meanwhile, so a mark left alone goes away */
    int dir = (pad & 0x0100 ? 1 : 0) ? -1 : (pad & 0x0200) ? 1 : 0;
    if (!(pad & 0x6000)) S.eat = 0;
    if (dir) {
        void input_player_axes(int player, int ax[6]); /* runtime/input.c */
        int tax[6], ticks = 1;
        input_player_axes(0, tax);
        double press = (dir < 0 ? tax[4] : tax[5]) / 32767.0; /* (0: a digital trigger or a key) */
        if (!S.held_for) S.tick_at = now;
        else for (ticks = 0; ticks < 30 && now >= S.tick_at + 17; ticks++) S.tick_at += 17; /* (photo mode counts pictures, 60 a second) */
        uint64_t low = S.n ? S.m[0].frame : CB->first, high = seek_last() > frame ? seek_last() : frame;
        int64_t v = (int64_t)(S.asked ? S.mark : frame);
        for (; ticks > 0; ticks--) {
            S.held_for++;
            if (S.held_for == 1 || (S.held_for > 15 && S.held_for % 2 == 0))
                v += dir * QUARTER * (S.held_for > 75 ? 4 : 1) * (S.held_for > 1 && press > 0.9 ? 3 : S.held_for > 1 && press > 0.6 ? 2 : 1);
        }
        S.mark = v < (int64_t)low ? low : v > (int64_t)high ? high : (uint64_t)v;
        S.asked = 1;
        S.asked_at = now;
    } else S.held_for = 0;
    if (S.asked) S.bar_until = now + BAR_MS;
    if (!S.asked) return 0;
    if (pressed & 0x6000) S.asked = 0, S.eat = 1; /* (not the next driver as well) */
    if (now >= S.asked_at + MARK_MS) S.asked = 0;
    if (!(pressed & 0x4000)) return 0;
    return seek_go(frame, S.mark);
}
/* ui/options.c: the bar while it is shown: the seconds at, in all, and where the mark is (-1: none moved); 0 not shown */
int replay_bar(int *at, int *all, int *mark)
{
    if (!P.on || P.live || !P.key_in || P.quit || P.cur < 0 || !CB->n || (!S.on && SDL_GetTicks() >= S.bar_until)) return 0;
    uint64_t f = S.at > CB->first ? S.at - CB->first : 0, to = S.on ? S.to : S.mark;
    *at = (int)(f / 20);
    *all = (int)(CB->n / 20);
    *mark = S.on || S.asked ? (int)((to > CB->first ? to - CB->first : 0) / 20) : -1;
    return 1;
}
/* replay_battle_frame's: a live frame's start while a replay plays */
static void play_frame(uint64_t frame)
{
    int net_state_whole_load(const uint8_t *in, size_t len);
    if (frame == 0) { /* a battle's start: the recording's first, or its next */
        if (P.started && !P.checked) return; /* (its keyframe just put in place: frame 0 again) */
        if (P.live && P.started) { /* a spectator's next round, begun by the game itself (Survival): its setup, as it comes */
            play_report();
            live_fast(0, 0);
            spec_done();
            if (!live_wait(live_next_here, "SPECTATING", "Waiting for the next round...", 60000) || !spec_setup_ready() || !live_setup()) {
                play_quit("no next round to watch");
                return;
            }
        }
        int next = !P.started ? P.first_battle : P.cur + 1;
        if (P.cur >= 0 && P.started) play_report();
        if (next >= P.nb) { play_quit("no more battles recorded"); return; }
        P.cur = next;
        if (!P.live && !playable(next)) { /* (nothing of it in the file: the one after it) */
            P.started = 1;
            P.ended = 2;
            P.quit = 0;
            if (replay_more_battles()) replay_next_request();
            play_quit("nothing of this battle was recorded");
            return;
        }
        P.started = 1;
        P.ended = 0;
        P.parted = P.checked = 0;
        P.ndiff = 0;
        P.quit = 0;
        P.key_in = 0;
        CB->rk_next = 0;
        moments_forget();
        if (CB->have_match) battle_match_override(&CB->match);
        if (CB->have_type) battle_type_override(&CB->type);
        play_rules(1);
    }
    if (!P.started) return;
    if (P.key_in && CB->rk_next < CB->nrk && frame == CB->rk[CB->rk_next].frame) { /* a resync's state, as the battle had it */
        int k = CB->rk_next++;
        void killcam_state_replaced(void); /* vplus/killcam.c */
        if (net_state_whole_load(CB->rk[k].key, CB->rk[k].n)) {
            killcam_state_replaced();
            if (P.online) { void four_one_view_again(void); four_one_view_again(); }
            fprintf(stderr, "replay: battle %d's resync at frame %llu in place\n", P.cur + 1, (unsigned long long)CB->rk[k].frame);
        }
        return;
    }
    if (!P.key_in) { /* the battle's keyframe at its first frame (it has its own frame: a battle joined while it was on, its
                      * keyframe the host's state's, later; until then the battle this PC loaded ran, its players still
                      * and the viewer's pad on one of them: Joodeh's 2026-12-01) */
        if (frame < 1) return;
        P.key_in = 1;
        if (P.live ? !live_key() : !net_state_whole_load(CB->key, CB->key_n)) { fprintf(stderr, "replay: the keyframe did not load\n"); play_quit("no keyframe"); return; }
        void killcam_state_replaced(void); /* vplus/killcam.c: the snapshots from the keyframe on */
        killcam_state_replaced();
        { /* its PC's views came with it: one view here, the viewer's, as a spectator's */
            void four_one_view_again(void), four_replay_views(int n); /* vplus/four.c */
            int split = mem_r32(&M.cpu, GA(0x801809E4u)) != 0, n = (int)mem_r32(&M.cpu, GA(0x80181014u)); /* viewSplitScreenMode, the humans */
            four_replay_views(P.online || !split ? 0 : n > 4 ? 4 : n < 2 ? 2 : n);
            four_one_view_again();
        }
        fprintf(stderr, "replay: battle %d of %d, from frame %llu%s\n", P.cur + 1, P.nb, (unsigned long long)CB->key_frame,
                P.online ? " (an online match's)" : "");
        tv_start();
        S.bar_until = SDL_GetTicks() + 2 * BAR_MS; /* (its buttons told as it starts) */
        return;
    }
    int ui_net_quit_take(void); /* ui/options.c: the online menu's Quit */
    if (P.live && !P.quit && ui_net_quit_take()) { live_fast(0, 0); play_quit("the viewer's Quit"); return; }
    if (P.live && !P.quit && !live_pace(frame)) { live_fast(0, 0); play_quit("the match is gone"); return; }
    { /* the viewer's own pad: photo mode's buttons (L2 and R2 the time, L1 and R1 the camera down and up: vplus/fixes.c), and
       * the D-pad's left and right its speed, half to 4x, in every camera (the user's 2026-12-30: the right stick turns it) */
        extern int rt_speed; /* main.c */
        static uint16_t prev = 0xFFFF;
        uint16_t pad = (uint16_t)~M.pad_buttons[0], pressed = (uint16_t)(pad & ~prev);
        prev = pad;
        if (P.live) pressed = 0; /* (a match as it is played: no pause, its own speed; Start: the online menu, ui/options.c) */
        if (!P.live && !tv_on() && seek_frame(frame, pad, pressed)) return;
        if (S.on) pressed = 0; /* (on its way: nothing else) */
        if (pressed & 0x0008) P.pause_req = 1; /* (Start: the pause, at the game's pause check: ui/options.c) */
        int was = rt_speed;
        if (pressed & 0x0020) rt_speed = rt_speed >= 400 ? 400 : rt_speed * 2;
        if (pressed & 0x0080) rt_speed = rt_speed <= 50 ? 50 : rt_speed / 2;
        if (rt_speed != was) {
            fprintf(stderr, "replay: speed %d%%\n", rt_speed);
            char t[24];
            snprintf(t, sizeof t, rt_speed == 50 ? "HALF SPEED" : "SPEED %dX", rt_speed / 100);
            void vp_net_notice(const char *t); /* vplus/fixes.c: the message line's notice */
            vp_net_notice(t);
            S.bar_until = SDL_GetTicks() + BAR_MS;
        }
    }
    uint32_t v[16][4], hash;
    uint8_t set[16][4];
    uint64_t done = frame - 1; /* (the frame just ended: its cars against the recorded) */
    if (done >= CB->first && done < CB->first + CB->n && killcam_rec_get(done, v, set, &hash)) {
        P.checked++;
        P.ndiff += hash != CB->fr[done - CB->first].hash;
        if (hash != CB->fr[done - CB->first].hash && !P.parted) {
            int vp_win_total(void); /* vplus/fixes.c: the round's result, -1 none yet */
            P.parted = done + 1, P.parted_won = vp_win_total() >= 0;
            fprintf(stderr, "replay: frame %llu differs from the recording (cars %08x, recorded %08x)\n", (unsigned long long)done,
                    hash, CB->fr[done - CB->first].hash);
        }
    }
    if (frame >= CB->first + CB->n && !P.ended && (!P.live || P.live_end)) {
        P.ended = 1;
        fprintf(stderr, "replay: the recording's end at frame %llu: %s\n", (unsigned long long)frame,
                P.parted ? "it differed" : "every frame as recorded");
    }
    /* (the recording stopped before the battle ended: a player left, the game was closed. Three seconds on, the battle quits,
     * and the next one recorded begins: with one still to come it went on for good, everybody frozen: 2026-12-29) */
    if (P.ended && frame >= CB->first + CB->n + 60 && !P.quit) {
        if (replay_more_battles()) replay_next_request();
        play_quit("the recording is over");
    }
}
int replay_hash_at(uint64_t f, uint32_t *hash) /* the cars' hash a recorded frame ended with; 0 none */
{
    if (!P.on || !P.started || f < CB->first || f >= CB->first + CB->n) return 0;
    *hash = CB->fr[f - CB->first].hash;
    return 1;
}
uint32_t replay_input_at(int kind, int player, uint64_t f);
/* killcam_input's: a frame's input while a replay plays (the recorded one; Start the viewer's own) */
uint32_t replay_input(int kind, int player, uint32_t live)
{
    if (!P.on || player < 0 || player > 15 || kind < 0 || kind > 3) return live;
    /* nothing recorded for it (before the battle's keyframe, past the recording's end, a player whose input the frame
     * did not read): no one's, never the viewer's pad (Joodeh's 2026-12-01: his pad drove Roadkill while the others
     * stood still); the idle input online's (netplay_input) */
    const uint32_t idle = kind == 0 ? 0xFFFFu : kind == 1 || kind == 3 ? 4096u : 0u;
    if (!P.started || !P.key_in) return idle;
    int killcam_battle_frame(void);
    return replay_input_at(kind, player, (uint64_t)killcam_battle_frame());
}
/* the input recorded at a frame (OpenTM2 TV's best play: played again from the replay itself, however far back) */
uint32_t replay_input_at(int kind, int player, uint64_t f)
{
    const uint32_t idle = kind == 0 ? 0xFFFFu : kind == 1 || kind == 3 ? 4096u : 0u;
    if (f < CB->first || f >= CB->first + CB->n) return idle;
    const PFrame *pf = &CB->fr[f - CB->first];
    uint32_t v = (pf->mask >> (4 * player + kind) & 1) ? pf->v[4 * player + kind] : idle;
    if (kind == 0) v |= 0x0008u; /* (Start never the game's: the viewer's opens the pause between the game's own steps,
                                  * replay_pause_take; seen by the game, a pause made its frame unlike the recording's) */
    return v;
}
static void play_check(void)
{
    if (P.tried) return;
    P.tried = 1;
    const char *replay_pending_path(void);
    const char *p = replay_pending_path();
    if (p && play_load(p)) { P.on = 1; snprintf(P.path, sizeof P.path, "%s", p); }
    else P.on = 0;
}
static void play_report(void)
{
    replay_seek_end();
    if (!P.on || P.ended == 2 || P.checked < 2) return; /* (a menu frame before it played: not its end) */
    P.ended = 2;
    { extern int rt_speed; rt_speed = 100; } /* (the results at their own pace) */
    fprintf(stderr, "replay: battle %d over: %llu frames checked, %s (%llu differed)\n", P.cur + 1,
            (unsigned long long)(P.checked > 0 ? P.checked - 1 : 0), P.parted ? "it differed" : "every frame as recorded",
            (unsigned long long)P.ndiff);
}
int replay_more_battles(void) { return P.on && !P.live && P.cur >= 0 && P.cur + 1 < P.nb; } /* (ui/options.c: the results go on) */
/* A tournament's next stage while a replay plays (ui/options.c, after it picks the stage's computer cars): the cars as
 * they were recorded, from the next battle's keyframe. The stage's picks are random: picked again, other cars came (other
 * models and handling), and the replay parted from the recording a few frames in (a Mod Tournament's stages 2 on). */
void replay_next_cars(void)
{
    if (!P.on || P.live || P.cur < 0 || P.cur + 1 >= P.nb) return;
    PBattle *bt = &P.b[P.cur + 1];
    int net_state_whole_peek(const uint8_t *in, size_t len, uint32_t addr, void *out, size_t n); /* net/game_tm2.c */
    static const char *const sym[2] = {"portSettingsOpponentCar", "sessionPortHumanCars"};
    static const uint32_t len[2] = {2 * 16, 14};
    uint8_t buf[64];
    for (int i = 0; i < 2; i++) {
        uint32_t a = port_sym(sym[i]);
        if (!a || !bt->key || !net_state_whole_peek(bt->key, bt->key_n, a, buf, len[i])) continue;
        for (uint32_t k = 0; k < len[i]; k++) mem_w8(&M.cpu, a + k, buf[k]);
    }
    uint32_t s = GA(0x8016475Cu); /* (sessionSettings: the opponents' bytes, 8.. after the players') */
    if (bt->key && net_state_whole_peek(bt->key, bt->key_n, s, buf, 48))
        for (uint32_t k = 0; k < 48; k++) mem_w8(&M.cpu, s + k, buf[k]);
    fprintf(stderr, "replay: battle %d's computer cars as recorded\n", P.cur + 2);
}

/* Playback's start (ui/options.c's title screen): a battle of the file (launch_at: its first, or the next after a
 * Challenge Match's results) set up as it was loaded (its rules and game type over the player's, as an online joiner's;
 * the session's settings and every car's number from its keyframe's RAM), then the game's own load from there
 * (screenWorldGlobe: a Challenge Match's goes straight to the session, which loads the arena and the cars). At the
 * battle's first frame its keyframe takes the machine. Returns the screen to go to, 0 when there is nothing to play;
 * *players: the views the recording PC had */
/* The replay's mods that are not here (the user's 2026-12-29: OpenTM2 TV without everyone's skins): a skin changes only the
 * looks, and its model is in the keyframe's RAM, so its place in the list is enough (the cars' numbers are places) and it
 * is drawn as its car. The keyframe's table of mod cars (portModCars, as many as the list begins with) has each one's car.
 * Needed: a mod car (character) or a mod arena that is played. 0: such a one is missing */
static int needs(int i)
{
    fprintf(stderr, "replay: it needs the mod %s (that version), not here\n", P.mod_name[i][0] ? P.mod_name[i] : P.mod_uid[i]);
    return 0;
}
static int stand_ins(const PBattle *bt)
{
    enum { TABLE = 128, ENTRY = 0x20 };
    int net_state_whole_peek(const uint8_t *in, size_t len, uint32_t addr, void *out, size_t n); /* net/game_tm2.c */
    static uint8_t t[TABLE * ENTRY];
    uint8_t human[2 * 16], cpu[2 * 16];
    int missing = 0, skins = 0;
    for (int i = 0; i < P.mods; i++) missing += mods_find(P.mod_uid[i], P.mod_fp[i]) < 0;
    if (!missing) return 1;
    const uint32_t table = port_sym("portModCars"), h = port_sym("portSettingsHumanCar"), c = port_sym("portSettingsOpponentCar");
    int known = table && h && c && bt->key && net_state_whole_peek(bt->key, bt->key_n, table, t, sizeof t) &&
                net_state_whole_peek(bt->key, bt->key_n, h, human, sizeof human) && net_state_whole_peek(bt->key, bt->key_n, c, cpu, sizeof cpu);
    for (int i = 0; i < P.mods; i++) {
        if (mods_find(P.mod_uid[i], P.mod_fp[i]) >= 0) continue;
        if (!known || !strcmp(P.mod_uid[i], bt->arena_uid)) return needs(i);
        const uint8_t *e = t + ENTRY * i;
        if (i >= TABLE || !(e[4] | e[5] | e[6] | e[7])) continue; /* (no mod car: an arena, a tournament that is not played) */
        int character = e[0x14] == 1 && !(e[0x15] | e[0x16] | e[0x17]), number = 0x20 + i; /* (mod_cars_sync's) */
        for (int k = 0; k < 16 && character; k++)
            if ((human[2 * k] | human[2 * k + 1] << 8) == number || (cpu[2 * k] | cpu[2 * k + 1] << 8) == number) return needs(i);
        if (!mods_stand_in(P.mod_uid[i], P.mod_fp[i], P.mod_name[i], e[1], character)) return needs(i);
        skins += !character;
    }
    fprintf(stderr, "replay: %d of its mods not here, none needed (%d skins: their cars' own looks)\n", missing, skins);
    return 1;
}
/* The list as the keyframe has it: a file from before v1.1.39 can have lost its last mods (past 8 KB), or have another
 * server's (its header is its first battle's). The keyframe's table of mod cars has each one's name and car in order: with
 * others in the list, each looked up again among the mods here (its name and car; none: a stand-in, by its name); and the
 * arena played, the version here */
static void list_mend(const PBattle *bt)
{
    enum { TABLE = 128, ENTRY = 0x20 };
    int net_state_whole_peek(const uint8_t *in, size_t len, uint32_t addr, void *out, size_t n); /* net/game_tm2.c */
    static uint8_t t[TABLE * ENTRY], names[TABLE * 64];
    const uint32_t table = port_sym("portModCars");
    if (!bt->key) return;
    if (table && net_state_whole_peek(bt->key, bt->key_n, table, t, sizeof t) && net_state_whole_peek(bt->key, bt->key_n, MOD_NAMES, names, sizeof names)) {
        static char uid[TABLE][40], nm[TABLE][64];
        static unsigned long long fp[TABLE];
        int n = 0, wrong = 0, here = 0;
        for (; n < TABLE; n++) {
            const uint8_t *e = t + ENTRY * n;
            const char *name = (const char *)names + 64 * n;
            uint32_t at;
            memcpy(&at, e + 4, 4);
            if (!at) break;
            int character = e[0x14] == 1 && !(e[0x15] | e[0x16] | e[0x17]);
            /* the listed one first: the same name (as the game has it, its first letters) and, if it is here, the same car */
            int i = n < P.mods ? mods_find(P.mod_uid[n], P.mod_fp[n]) : -1;
            int fits = n < P.mods && !strncmp(P.mod_name[n], name, MOD_NAME_MAX) && (i < 0 || mods_get(i)->base == e[1]);
            if (fits) { snprintf(uid[n], 40, "%s", P.mod_uid[n]); snprintf(nm[n], 64, "%s", P.mod_name[n]); fp[n] = P.mod_fp[n]; continue; }
            wrong++;
            int best = -1;
            for (int k = 0; k < mods_count(); k++) {
                const Mod *m = mods_get(k);
                if (!m->ok || m->base != e[1] || m->kind != (character ? MOD_CHARACTER : MOD_SKIN) || strncmp(m->name, name, MOD_NAME_MAX)) continue;
                int used = 0;
                for (int j = 0; j < n; j++) used |= !strcmp(uid[j], m->uid) && fp[j] == m->fingerprint;
                if (!used && (best < 0 || (mods_get(best)->alt && !m->alt))) best = k;
            }
            if (best >= 0) here++, snprintf(uid[n], 40, "%s", mods_get(best)->uid), fp[n] = mods_get(best)->fingerprint;
            else snprintf(uid[n], 40, "not-listed-%d", n), fp[n] = 0;
            snprintf(nm[n], 64, "%.*s", MOD_NAME_MAX, name);
        }
        if (wrong) {
            for (int i = 0; i < n; i++) { snprintf(P.mod_uid[i], 40, "%s", uid[i]); snprintf(P.mod_name[i], 64, "%s", nm[i]); P.mod_fp[i] = fp[i]; }
            P.mods = n;
            fprintf(stderr, "replay: its list had other mod cars than the match: %d of its %d looked up again, %d of them here\n", wrong, n, here);
        }
    }
    if (!bt->arena_uid[0] || P.mods >= MODS_MAX) return;
    for (int i = 0; i < P.mods; i++) if (!strcmp(P.mod_uid[i], bt->arena_uid)) return;
    int at = -1;
    for (int k = 0; k < mods_count(); k++) {
        const Mod *m = mods_get(k);
        if (m->ok && m->kind == MOD_ARENA && !strcmp(m->uid, bt->arena_uid) && (at < 0 || (mods_get(at)->alt && !m->alt))) at = k;
    }
    if (at < 0) return; /* (not here: stand_ins says so) */
    snprintf(P.mod_uid[P.mods], 40, "%s", bt->arena_uid);
    snprintf(P.mod_name[P.mods], 64, "%s", mods_get(at)->name);
    P.mod_fp[P.mods++] = mods_get(at)->fingerprint;
    fprintf(stderr, "replay: its arena %s was not in its list: the one here\n", mods_get(at)->name);
}
static uint32_t launch_one(int *players);
uint32_t replay_launch(int *players)
{
    play_check();
    if (!P.on) return 0;
    uint32_t to;
    while (!(to = launch_one(players)) && !P.live && !tv_wanted() && launch_at + 1 < P.nb) { /* (a mod it needs is not here: the next) */
        launch_at++;
        P.on = 1;
    }
    if (!to) launch_at = 0;
    return to;
}
static uint32_t launch_one(int *players)
{
    if (launch_at >= P.nb) launch_at = 0; /* (a battle past its end: its first) */
    while (!P.live && launch_at + 1 < P.nb && !playable(launch_at)) launch_at++; /* (the last one always is: play_load) */
    PBattle *bt = &P.b[launch_at];
    if (!bt->have_match || !bt->have_type) { P.on = 0; return 0; }
    if (!P.live) list_mend(bt);
    if (!P.live && !stand_ins(bt)) { mods_online_set(NULL, NULL, 0); P.on = 0; return 0; } /* (live: the mods that matter are the server's, here already; its host's own others are not) */
    if (!P.live) mods_online_set((const char (*)[40])P.mod_uid, P.mod_fp, P.mods); /* (exactly its mods, in its order; live: the
                                                                                   * server's are on already, lobby_mods.c) */
    void mod_cars_sync(int online); /* vplus/mod_cars.c: its table of mod cars now, not at the next battle frame: the cars load
                                     * before it, and without it a computer car's number is only its base car (a Mod
                                     * Tournament's Yellow Jacket threw Roadkill's special, and the replay parted there) */
    mod_cars_sync(P.online);
    if (bt->arena_uid[0] && !mod_arena_choose(bt->arena_uid)) { /* (a mod arena: the one it was) */
        if (!P.live) mods_online_set(NULL, NULL, 0);
        P.on = 0;
        return 0;
    }
    void music_mod_level_next(int level); /* music/music.c */
    if (bt->arena_uid[0]) music_mod_level_next(bt->arena_music);
    int net_state_whole_peek(const uint8_t *in, size_t len, uint32_t addr, void *out, size_t n); /* net/game_tm2.c */
    uint8_t buf[96];
    const uint8_t *from = bt->set;
    for (int i = 0; i < 4; from += set_parts[i].n, i++) {
        uint32_t a = set_part_at(i);
        if (!a) continue;
        if (bt->have_set) memcpy(buf, from, set_parts[i].n);
        else if (!net_state_whole_peek(bt->key, bt->key_n, a, buf, set_parts[i].n)) { fprintf(stderr, "replay: its setup could not be read\n"); P.on = 0; return 0; }
        for (uint32_t k = 0; k < set_parts[i].n; k++) mem_w8(&M.cpu, a + k, buf[k]);
    }
    battle_match_override(&bt->match);
    battle_type_override(&bt->type);
    void ui_replay_survival_set(int v); /* ui/options.c */
    ui_replay_survival_set(bt->survival);
    P.first_battle = launch_at; /* (its first frame: this battle) */
    P.cur = -1;
    P.started = 0;
    launch_at = 0;
    /* (online: "players here" is the match's players, every PC's, up to 16; offline the PC's, up to 4) */
    int most = P.online ? 16 : 4;
    P.several = bt->players > 1;
    *players = bt->players < 1 ? 1 : bt->players > most ? most : bt->players;
    fprintf(stderr, "replay: battle %d set up (arena %d, %d player%s here, %s)\n", P.first_battle + 1, mem_r8(&M.cpu, GA(0x8016475Cu) + 24), *players,
            *players == 1 ? "" : "s", bt->type.name);
    return GA(0x801334E8u); /* (screenWorldGlobe) */
}
/* its end: the player's own rules again */
void replay_stop(void)
{
    if (!P.on) return;
    play_report();
    play_rules(0);
    battle_match_override(NULL);
    battle_type_override(NULL);
    void ui_replay_survival_set(int v);
    ui_replay_survival_set(0);
    if (!P.live) mods_online_set(NULL, NULL, 0); /* (the player's own mods again) */
    { void humans_set_map(int n, const int8_t *slots), four_replay_views(int n); humans_set_map(0, NULL); four_replay_views(0); } /* (every human local again) */
    P.on = 0;
    if (P.live) { live_fast(0, 0); spec_done(); play_free(); return; } /* (the server's lobby: the next battle as it comes) */
    int replay_pending(void);
    if (replay_pending()) play_free(); /* (RESTART or the next battle: the file read again at the title) */
}
/* a Challenge Match's results with battles still to come (ui/options.c): the next one, launched from the title */
void replay_next_request(void)
{
    void replay_restart_request(void);
    int next = P.cur + 1;
    replay_restart_request();
    launch_at = next;
}

/* ---- Options > Replays (ui/options.c): the files, newest first; rename, delete, watch ---- */
#include "vplus/replay.h"
typedef struct { FILE *f; const uint8_t *b; size_t n, at; } Src; /* a replay's file, or a match's chunks in memory */
static int src_read(Src *s, void *p, size_t n)
{
    if (s->f) return fread(p, 1, n, s->f) == n;
    if (s->n - s->at < n) return 0;
    memcpy(p, s->b + s->at, n);
    s->at += n;
    return 1;
}
static int src_skip(Src *s, size_t n)
{
    if (s->f) return !fseek(s->f, (long)n, SEEK_CUR);
    if (s->n - s->at < n) return 0;
    s->at += n;
    return 1;
}
static int info_read(const char *dir, const char *file, const uint8_t *mem, size_t mem_n, ReplayInfo *o) /* (mem: a match without a replay) */
{
    memset(o, 0, sizeof *o);
    snprintf(o->file, sizeof o->file, "%s", file);
    snprintf(o->name, sizeof o->name, "%s", file);
    char *dot = strrchr(o->name, '.');
    if (dot) *dot = 0;
    o->named = strncmp(file, "auto_", 5) != 0;
    o->history = mem != NULL;
    Src src = {0};
    if (mem) src.b = mem, src.n = mem_n;
    else {
        char p[900], magic[8];
        snprintf(p, sizeof p, "%s/%s", dir, file);
        if (!(src.f = fopen(p, "rb"))) return 0;
        if (!src_read(&src, magic, 8) || memcmp(magic, "OTM2RPL1", 8)) { fclose(src.f); return 0; }
    }
    short pics[REPLAY_INFO_CARS];
    for (int i = 0; i < REPLAY_INFO_CARS; i++) pics[i] = -1;
    int ended = 0, typed = 0, no_arena = 0, mod_cars = 0; /* battles in an arena that is not here; battles with mod cars */
    for (;;) {
        uint8_t tag;
        uint32_t n;
        if (!src_read(&src, &tag, 1) || !src_read(&src, &n, 4)) break;
        if (tag == 'H' || tag == 'B' || tag == 'E' || tag == 'T' || tag == 'A' || tag == 'N') {
            uint8_t *b = malloc(n + 1);
            if (!b || !src_read(&src, b, n)) { free(b); break; }
            b[n] = 0;
            const char *t = (const char *)b, *v;
            if (tag == 'H') {
                for (const char *q = strstr(t, "mod = "); q && !o->missing[0]; q = strstr(q + 6, "mod = ")) {
                    char uid[40], name[64] = "";
                    unsigned long long fp;
                    if (sscanf(q, "mod = %39s %llx %63[^\n]", uid, &fp, name) >= 2 && mods_find(uid, fp) < 0)
                        snprintf(o->missing, sizeof o->missing, "%s", name[0] ? name : uid);
                }
                if ((v = strstr(t, "version = "))) sscanf(v + 10, "%15s", o->version);
                if ((v = strstr(t, "layout = "))) sscanf(v + 9, "%39s", o->layout);
                if ((v = strstr(t, "date = "))) sscanf(v + 7, "%23[^\n]", o->date);
                if ((v = strstr(t, "online = "))) o->online = atoi(v + 9);
                if (o->history && strstr(t, "removed = 1")) o->history = 2;
            } else if (tag == 'A' && o->battles > 0 && (v = strstr(t, "arena = "))) { /* (its keyframe's: the arena it was) */
                if (o->battles == 1) o->arena = atoi(v + 8);
                if (o->battles <= REPLAY_INFO_BATTLES) o->arenas[o->battles - 1] = (unsigned char)atoi(v + 8);
            } else if (tag == 'B') {
                if (!o->battles && (v = strstr(t, "arena = "))) o->arena = atoi(v + 8);
                char uid[40];
                if ((v = strstr(t, "mod arena = ")) && sscanf(v + 12, "%39s", uid) == 1) {
                    int here = 0;
                    for (int k = 0; k < mods_count(); k++) here |= mods_get(k)->ok && mods_get(k)->kind == MOD_ARENA && !strcmp(mods_get(k)->uid, uid);
                    no_arena += !here;
                }
                if (!ended) o->ncars = 0;
                for (int i = 0; i < REPLAY_INFO_CARS; i++) {
                    char key[16];
                    snprintf(key, sizeof key, "\npic %d = ", i);
                    pics[i] = (short)((v = strstr(t, key)) ? atoi(v + strlen(key)) : -1);
                    if (v && !ended) { /* (until a battle has its result: the players) */
                        o->cars[o->ncars].human = (signed char)i;
                        o->cars[o->ncars].place = -1;
                        o->cars[o->ncars].car = -1;
                        o->cars[o->ncars++].pic = pics[i];
                    }
                }
                if (!o->type[0] && (v = strstr(t, "kind = "))) sscanf(v + 7, "%39[^\n]", o->type);
                mod_cars += !(v = strstr(t, "mod cars = ")) || atoi(v + 11) > 0; /* (an older file does not say) */
                if (o->battles < REPLAY_INFO_BATTLES && (v = strstr(t, "arena = "))) o->arenas[o->battles] = (unsigned char)atoi(v + 8);
                o->battles++;
            } else if (tag == 'N' && !typed && t[0]) {
                typed = 1;
                snprintf(o->type, sizeof o->type, "%s", t);
            } else if (tag == 'T' && n == sizeof(GameType) && !typed) {
                typed = 1;
                snprintf(o->type, sizeof o->type, "%s", ((const GameType *)b)->name);
            } else if (tag == 'E' && (v = strstr(t, "result = "))) {
                sscanf(v + 9, "%63[^\n]", o->result);
                if ((v = strstr(t, "seconds = "))) o->seconds += atoi(v + 10);
                int got = 0;
                for (v = strstr(t, "\ncar "); v; v = strstr(v + 5, "\ncar ")) {
                    int k, human, car, kills, deaths, damage, place;
                    if (sscanf(v, "\ncar %d = %d %d %d %d %d %d", &k, &human, &car, &kills, &deaths, &damage, &place) != 7) continue;
                    int at = got; /* (kept in the order of the places) */
                    while (at > 0 && o->cars[at - 1].place > place) at--;
                    if (at >= REPLAY_INFO_CARS) continue;
                    int last = got < REPLAY_INFO_CARS ? got : REPLAY_INFO_CARS - 1;
                    memmove(&o->cars[at + 1], &o->cars[at], (size_t)(last - at) * sizeof o->cars[0]);
                    o->cars[at].human = (signed char)human;
                    o->cars[at].place = (signed char)place;
                    o->cars[at].car = (short)car;
                    o->cars[at].pic = human >= 0 && human < REPLAY_INFO_CARS ? pics[human] : -1;
                    if (got < REPLAY_INFO_CARS) got++;
                }
                if (got) o->ncars = got, ended = 1;
            }
            free(b);
        } else if (!src_skip(&src, n)) break;
    }
    /* (a skin that is not here is not needed: only a mod car, or the arena of every battle. One battle's arena missing: it is
     * passed over, replay_launch) */
    if (!mod_cars) o->missing[0] = 0;
    if (no_arena && no_arena == o->battles) snprintf(o->missing, sizeof o->missing, "%s", "of its arena");
    if (src.f) {
        fseek(src.f, 0, SEEK_END);
        o->bytes = ftell(src.f);
        fclose(src.f);
    } else o->bytes = (long)mem_n;
    static const char *as_version; /* tests: TM2PC_TEST_REPLAY_VERSION=v9.9.9, the page as another version would show it */
    if (!as_version) as_version = getenv("TM2PC_TEST_REPLAY_VERSION") ? getenv("TM2PC_TEST_REPLAY_VERSION") : update_current();
    o->same_version = !strcmp(o->version, as_version);
    if (!o->layout[0]) snprintf(o->layout, sizeof o->layout, "%s", layout_of_version(o->version));
    int layout_same = o->layout[0] && !strcmp(o->layout, replay_layout());
    o->same_layout = o->same_version || layout_same;
    return o->battles > 0;
}
static int info_newest_first(const void *a, const void *b)
{
    return strcmp(((const ReplayInfo *)b)->date, ((const ReplayInfo *)a)->date);
}
int replays_list(ReplayInfo *out, int max)
{
    char dir[700];
    int got = 0;
    uint64_t t0 = SDL_GetTicksNS();
    int n = 0;
    snprintf(dir, sizeof dir, "%sreplays", ui_folder());
    char **names = SDL_GlobDirectory(dir, "*.tm2r", 0, &n);
    if (names) qsort(names, (size_t)n, sizeof *names, name_order);
    for (int i = n - 1; names && i >= 0 && got < max; i--) /* (the newest first: the oldest are left out of a full list) */
        if (info_read(dir, names[i], NULL, 0, &out[got])) got++;
    SDL_free(names);
    hist_load();
    for (int i = hl_n - 1; i >= 0 && got < max; i--) { /* the matches without one */
        char file[HIST_NAME + 8];
        snprintf(file, sizeof file, "%s.tm2h", HL[i].name);
        if (info_read(NULL, file, HL[i].b, HL[i].n, &out[got])) got++;
    }
    qsort(out, (size_t)got, sizeof *out, info_newest_first);
    fprintf(stderr, "replays: %d matches listed in %.0f ms\n", got, (SDL_GetTicksNS() - t0) / 1e6);
    return got;
}
static int env_used; /* (tests: TM2PC_REPLAY_PLAY started once) */
int replay_pending(void)
{
    static int env_from; /* tests: TM2PC_REPLAY_PLAY from battle TM2PC_REPLAY_FROM (1 its first), once */
    if (!env_from && !pending_play[0] && getenv("TM2PC_REPLAY_PLAY") && !env_used && getenv("TM2PC_REPLAY_FROM")) {
        env_from = 1;
        int n = atoi(getenv("TM2PC_REPLAY_FROM")) - 1;
        launch_at = start_at = n > 0 ? n : 0;
    }
    if (P.on && P.live && P.cur < 0) return 1; /* (a match to watch) */
    return pending_play[0] != 0 || (getenv("TM2PC_REPLAY_PLAY") && !env_used);
}
void replay_play_file(const char *path, int battle) /* (main.c: --tv; battle: 0 its first) */
{
    snprintf(pending_play, sizeof pending_play, "%s", path);
    launch_at = start_at = battle > 0 ? battle : 0;
}
int replay_day(int *y, int *m, int *d) /* the day the replay playing was recorded (1: known) */
{
    return P.on && sscanf(P.date, "%d-%d-%d", y, m, d) == 3 && *m >= 1 && *m <= 12;
}
void replay_select(const char *file) { replay_select_at(file, 0); }
void replay_select_at(const char *file, int battle)
{
    snprintf(pending_play, sizeof pending_play, "%sreplays/%s", ui_folder(), file);
    memset(&P, 0, sizeof P); /* (a new one: tried again) */
    launch_at = start_at = battle > 0 ? battle : 0;
}
const char *replay_pending_path(void) { return pending_play[0] ? pending_play : env_used ? NULL : getenv("TM2PC_REPLAY_PLAY"); }
void replay_pending_clear(void) { if (!pending_play[0]) env_used = 1; pending_play[0] = 0; }
/* a new name (letters, digits, spaces, - and _): the file renamed, kept for good (not the recorder's any more); 1 done */
int replay_rename(const char *file, const char *name)
{
    char clean[64];
    int k = 0;
    for (const char *c = name; *c && k < (int)sizeof clean - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == ' ' || *c == '-' || *c == '_')
            clean[k++] = *c;
    clean[k] = 0;
    while (k && clean[k - 1] == ' ') clean[--k] = 0;
    if (!k || !strncmp(clean, "auto_", 5)) return 0;
    char from[900], to[900];
    snprintf(from, sizeof from, "%sreplays/%s", ui_folder(), file);
    snprintf(to, sizeof to, "%sreplays/%s.tm2r", ui_folder(), clean);
    FILE *t = fopen(to, "rb");
    if (t) { fclose(t); return 0; } /* (that name taken) */
    if (!strcmp(from, R.path)) return 0; /* (the one being recorded) */
    return rename(from, to) == 0;
}
int replay_delete(const char *file)
{
    char p[900];
    size_t n = strlen(file);
    if (n > 5 && !strcmp(file + n - 5, ".tm2h")) { /* (a match without a replay: off the list) */
        snprintf(p, sizeof p, "%.*s", (int)n - 5, file);
        hist_load();
        int i = hist_find(p);
        if (i < 0) return 0;
        if (HS.n && !strcmp(HS.name, p)) HS.n = 0; /* (the last one played: not written again) */
        hist_drop(i);
        hist_save();
        return 1;
    }
    snprintf(p, sizeof p, "%sreplays/%s", ui_folder(), file);
    if (!strcmp(p, R.path)) return 0;
    hist_from_replay(p, file); /* (its match stays in the list) */
    hist_save();
    return remove(p) == 0;
}
/* the results' RESTART (ui/options.c): the same file again from its start, once this one has stopped */
void replay_restart_request(void)
{
    const char *p = replay_pending_path();
    static char again[900];
    snprintf(again, sizeof again, "%s", P.path);
    if (!again[0] && p) snprintf(again, sizeof again, "%s", p);
    snprintf(pending_play, sizeof pending_play, "%s", again);
    launch_at = start_at; /* (from where the viewer started it) */
}
int replay_battle_live(void) { return P.b[P.first_battle].live; } /* (ui/options.c: the launch's battle_live) */
int replay_pause_take(void) { int r = P.on && P.pause_req; P.pause_req = 0; return r; } /* (ui/options.c: the viewer's pause) */
