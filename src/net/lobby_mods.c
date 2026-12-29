/* A server's mods (docs/MODDING.md 10; the user's, 2026-10-25): the host's mods that are on are the server's list;
 * a machine joining gets the list, and the mods it lacks (by uid and fingerprint: the same files) are downloaded from
 * the host once the player agrees (the UI's pop-up, up to their download limit), checked (mods/mod_files.c: names,
 * contents, hashes, sizes) and put in mods/. While in the server, its mods are on and every other mod is off
 * (mods_online_set); leaving puts Options > Mods' switches back.
 *
 * On the lobby's reliable channel (lobby_ext_send): LM_LIST (host -> machine: each mod's kind, uid, fingerprint,
 * size, id, name), LM_ASK (machine -> host: the mods it wants, a bit each), LM_FILES (host: one mod's file list),
 * LM_PART (host: 8 KB of a file, in order), LM_FAIL (host: it cannot send that mod). A player's skin travels as an
 * index in the list (lobby_set_skin, LobbyStart.skin), the same on every machine whatever order their mods are in. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "lobby.h"
#include "lobby_mods.h"
#include "../mods/mods.h"
#include "../mods/mod_files.h"

/* A dedicated server's mods (the user's 2026-12-10): the player hosting it sends theirs up (LM_OFFER: the list, as LM_LIST;
 * the server asks for the ones it lacks with LM_ASK and they come as LM_FILES / LM_PART, the other way round), up to the
 * server's limit (dedicated.ini mods_mb, 100 MB); once in, they are the server's list for everyone. LM_NOTE: the server's
 * word to its host (chat). The mods that came up are deleted when nobody is left (lobby_mods_uploads_clear). */
enum { LM_LIST = LOBBY_EXT_FIRST, LM_ASK, LM_FILES, LM_PART, LM_FAIL, LM_OFFER, LM_NOTE };
enum { PART_BYTES = 8192 };

/* a bit for each of the server's mods (LOBBY_MODS_MAX of them; 32 until v1.1.3, Joodeh's: a server listed only 32) */
enum { MASK_WORDS = (LOBBY_MODS_MAX + 31) / 32 };
typedef struct { uint32_t w[MASK_WORDS]; } Mask;
static int mask_get(const Mask *m, int i) { return i >= 0 && i < LOBBY_MODS_MAX && (m->w[i >> 5] >> (i & 31) & 1); }
static void mask_set(Mask *m, int i) { if (i >= 0 && i < LOBBY_MODS_MAX) m->w[i >> 5] |= 1u << (i & 31); }
static void mask_clr(Mask *m, int i) { if (i >= 0 && i < LOBBY_MODS_MAX) m->w[i >> 5] &= ~(1u << (i & 31)); }
static int mask_any(const Mask *m) { for (int k = 0; k < MASK_WORDS; k++) if (m->w[k]) return 1; return 0; }

static Lobby *bound;
static LobbyMod list[LOBBY_MODS_MAX];
static int list_n, list_known;
static struct {              /* (host) each machine's downloads */
    int listed;              /* the list sent since it came */
    Mask want;               /* the mods it asked for, a bit each */
    int mod, file, nfiles;   /* the one on its way (mod -1: none) */
    long off;
    ModFile files[MOD_FILES_MAX];
    char dir[700];
} serve[SES_MAX_NODES];
static ModReceive rx;        /* (a machine) the mod coming in */
static int rx_mod = -1, state;
static Mask asked;
static long done_bytes, total_bytes, limit_bytes;
static char why[160];

static uint8_t *put32(uint8_t *w, uint32_t v) { w[0] = (uint8_t)v; w[1] = (uint8_t)(v >> 8); w[2] = (uint8_t)(v >> 16); w[3] = (uint8_t)(v >> 24); return w + 4; }
static uint32_t get32(const uint8_t *r) { return r[0] | r[1] << 8 | r[2] << 16 | (uint32_t)r[3] << 24; }
static uint8_t *put64(uint8_t *w, uint64_t v) { w = put32(w, (uint32_t)v); return put32(w, (uint32_t)(v >> 32)); }
static uint64_t get64(const uint8_t *r) { return get32(r) | (uint64_t)get32(r + 4) << 32; }
static uint8_t *put_str(uint8_t *w, const char *s, int max)
{
    int n = (int)strlen(s);
    if (n > max) n = max;
    *w++ = (uint8_t)n;
    memcpy(w, s, (size_t)n);
    return w + n;
}
static const uint8_t *get_str(const uint8_t *r, const uint8_t *end, char *out, int size)
{
    if (r >= end) return NULL;
    int n = *r++;
    if (n >= size || end - r < n) return NULL;
    memcpy(out, r, (size_t)n);
    out[n] = 0;
    return r + n;
}

static int have(int i) { return mods_find(list[i].uid, list[i].fingerprint) >= 0; }
static int skins_choice = -1; /* (this server's, the player's on its Server Mods page; -1 none: Options > Mods > Download Skins) */
int lobby_mods_skins(void) { return skins_choice < 0 ? mods_download_skins() : skins_choice; }
void lobby_mods_set_skins(int on) { if (state == LOBBY_MODS_ASK) skins_choice = on != 0; }
/* A skin is looks only (vplus/skin_original.c): one not here only shows its car, so nobody has to have it. The others (vehicles,
 * arenas, tournaments) everyone needs */
static int optional(int i) { return list[i].kind == MOD_SKIN && list[i].base <= 14; }
static int wanted(int i) { return !have(i) && !(optional(i) && !lobby_mods_skins()); }
static void set_online(void) /* the server's mods on, every other off */
{
    int without = 0;
    for (int i = 0; i < list_n; i++) /* (its place in the list kept: every machine numbers the cars by it) */
        if (!have(i) && optional(i)) without += mods_stand_in(list[i].uid, list[i].fingerprint, list[i].name, list[i].base, 0);
    if (without) fprintf(stderr, "mods: %d skin%s not here: their cars look normal\n", without, without == 1 ? "" : "s");
    static char uids[LOBBY_MODS_MAX][40];
    static unsigned long long fps[LOBBY_MODS_MAX];
    for (int i = 0; i < list_n; i++) snprintf(uids[i], sizeof uids[i], "%s", list[i].uid), fps[i] = list[i].fingerprint;
    mods_online_set(uids, fps, list_n);
}

/* ---- a machine: the list, the download ---- */
static void ask_next_check(void)
{
    if (mask_any(&asked)) return;
    mods_rescan(); /* (the new ones in mods/) */
    for (int i = 0; i < list_n; i++)
        if (!have(i) && !optional(i)) {
            state = LOBBY_MODS_FAILED;
            snprintf(why, sizeof why, "%s arrived but cannot be used", list[i].name);
            return;
        }
    set_online();
    state = LOBBY_MODS_READY;
    fprintf(stderr, "mods: the server's %d mod%s ready\n", list_n, list_n == 1 ? "" : "s");
}
static void fail(const char *text)
{
    if (rx.open) mod_receive_cancel(&rx);
    state = LOBBY_MODS_FAILED;
    snprintf(why, sizeof why, "%s", text);
    fprintf(stderr, "mods: download failed: %s\n", why);
}
static int read_list(const uint8_t *d, int len, LobbyMod *out) /* an LM_LIST / LM_OFFER: its mods; how many */
{
    const uint8_t *r = d + 3, *end = d + len;
    int n = len >= 3 ? d[1] | d[2] << 8 : 0, got = 0; /* (the count: 2 bytes since v1.1.34) */
    for (int i = 0; i < n && i < LOBBY_MODS_MAX; i++) {
        LobbyMod *m = &out[got];
        if (end - r < 2 + 32 + 8 + 4) break;
        m->kind = *r++;
        m->base = *r++;
        memcpy(m->uid, r, 32);
        m->uid[32] = 0;
        r += 32;
        m->fingerprint = get64(r);
        r += 8;
        m->bytes = get32(r);
        r += 4;
        if (!(r = get_str(r, end, m->id, sizeof m->id)) || !(r = get_str(r, end, m->name, sizeof m->name)) ||
            !(r = get_str(r, end, m->version, sizeof m->version))) break;
        got++;
    }
    return got;
}
static void got_list(const uint8_t *d, int len)
{
    list_n = read_list(d, len, list);
    list_known = 1;
    mods_rescan(); /* (what is in mods/ now: a download left part way, the player gone from the server, kept the mods
                    * that had come in, unscanned, and the next join asked for all of them again; Sage's, 2026-11-29) */
    long missing = 0;
    int count = lobby_mods_missing(&missing);
    if (!count) { set_online(); state = LOBBY_MODS_READY; }
    else state = LOBBY_MODS_ASK;
    fprintf(stderr, "mods: the server uses %d mod%s, %d missing (%ld bytes)\n", list_n, list_n == 1 ? "" : "s", count, missing);
}
static void got_files(const uint8_t *d, int len)
{
    const uint8_t *r = d + 3, *end = d + len;
    if (len < 3 || d[1] >= list_n || !mask_get(&asked, d[1]) || state != LOBBY_MODS_DOWNLOADING) return;
    int i = d[1], n = d[2];
    ModFile files[MOD_FILES_MAX];
    for (int k = 0; k < n && k < MOD_FILES_MAX; k++) {
        if (!(r = get_str(r, end, files[k].name, sizeof files[k].name)) || end - r < 12) { fail("a damaged file list"); return; }
        files[k].size = (long)get32(r);
        files[k].hash = get64(r + 4);
        r += 12;
    }
    const LobbyMod *m = &list[i];
    if (!mod_receive_begin(&rx, mods_game_folder(), m->kind, m->id, m->uid, m->fingerprint, files, n, limit_bytes)) {
        char t[160];
        snprintf(t, sizeof t, "%s: %s", m->name, rx.why);
        fail(t);
        return;
    }
    rx_mod = i;
}
static void got_part(const uint8_t *d, int len)
{
    if (len < 9 || d[1] != rx_mod || !rx.open || state != LOBBY_MODS_DOWNLOADING) return;
    int file = d[2], n = d[7] | d[8] << 8;
    long off = (long)get32(d + 3);
    if (len < 9 + n || !mod_receive_chunk(&rx, file, off, d + 9, n)) {
        char t[160];
        snprintf(t, sizeof t, "%s: %s", list[rx_mod].name, rx.why);
        fail(t);
        return;
    }
    done_bytes += n;
    if (rx.done < rx.total) return;
    char where[700];
    if (!mod_receive_finish(&rx, where, sizeof where)) {
        char t[160];
        snprintf(t, sizeof t, "%s: %s", list[rx_mod].name, rx.why);
        fail(t);
        return;
    }
    fprintf(stderr, "mods: %s downloaded (%s)\n", list[rx_mod].name, where);
    mask_clr(&asked, rx_mod);
    rx_mod = -1;
    ask_next_check();
}

/* ---- the host ---- */
static void got_ask(int from, const uint8_t *d, int len, int count) /* (count: the list asked from: the server's, or the offer) */
{
    if (len < 1 + 4 * MASK_WORDS || from < 0 || from >= SES_MAX_NODES) return;
    for (int k = 0; k < MASK_WORDS; k++) {
        uint32_t want = get32(d + 1 + 4 * k);
        for (int b = 0; b < 32; b++)
            if (want >> b & 1 && 32 * k + b < count) mask_set(&serve[from].want, 32 * k + b);
    }
}
static void send_list_of(int to, int kind, const LobbyMod *L, int n)
{
    static uint8_t m[SES_APP_MAX];
    uint8_t *w = m;
    *w++ = (uint8_t)kind;
    *w++ = (uint8_t)n;
    *w++ = (uint8_t)(n >> 8);
    for (int i = 0; i < n; i++) {
        *w++ = L[i].kind;
        *w++ = L[i].base;
        memcpy(w, L[i].uid, 32);
        w += 32;
        w = put64(w, L[i].fingerprint);
        w = put32(w, L[i].bytes);
        w = put_str(w, L[i].id, 47);
        w = put_str(w, L[i].name, 63);
        w = put_str(w, L[i].version, 15);
    }
    lobby_ext_send(bound, to, m, (int)(w - m));
}
static void send_list(int to) { send_list_of(to, LM_LIST, list, list_n); }

/* ---- a dedicated server's mods from its host ---- */
static LobbyMod offer[LOBBY_MODS_MAX]; /* (a player) its mods that are on, as it joined: sent up if it hosts a dedicated server */
static int offer_n, offered;
static long up_limit;                  /* (a dedicated server) the bytes its host may send up (0: none) */
static LobbyMod up[LOBBY_MODS_MAX];    /* (a dedicated server) its host's offer */
static int up_n, up_from = -1, up_mod = -1, up_pending;
static long up_got;                    /* the bytes that came up so far */
static Mask up_want;
static ModReceive up_rx;
static char up_dirs[LOBBY_MODS_MAX][700]; /* the mods that came up (deleted when nobody is left) */
static int up_dirs_n;
static char note[200];                 /* (a player) the server's last word to it, for the chat */
static void up_record(void);           /* (below) */
static void send_note(int to, const char *text)
{
    uint8_t m[2 + 200];
    int n = (int)strlen(text);
    if (n > 199) n = 199;
    m[0] = LM_NOTE;
    memcpy(m + 1, text, (size_t)n);
    m[1 + n] = 0;
    lobby_ext_send(bound, to, m, 2 + n);
}
static void up_done(void) /* (a dedicated server) one of its host's mods in */
{
    mask_clr(&up_want, up_mod);
    up_mod = -1;
}
static void up_next(void) /* (a dedicated server) all of its host's mods asked for in: they are the list now, for everyone
                           * (sent out between matches) */
{
    if (mask_any(&up_want)) return; /* (the host sends them in order: the next comes by itself) */
    up_pending = 1;
}
static void up_fail(const char *why_text)
{
    if (up_rx.open) mod_receive_cancel(&up_rx);
    memset(&up_want, 0, sizeof up_want);
    up_mod = -1;
    up_pending = 1; /* (the ones in so far) */
    char t[200];
    snprintf(t, sizeof t, "Your mods could not all reach the server: %s.", why_text);
    if (up_from >= 0) send_note(up_from, t);
    fprintf(stderr, "mods: the upload stopped: %s\n", why_text);
}
static void got_offer(int from, const uint8_t *d, int len) /* (a dedicated server) its host's mods */
{
    if (!up_limit || from != lobby_owner(bound) || up_n) return; /* (once a session: the first host's stay until it empties) */
    up_n = read_list(d, len, up);
    up_from = from;
    memset(&up_want, 0, sizeof up_want);
    long total = 0;
    int asked_n = 0, left_out = 0;
    for (int i = 0; i < up_n; i++) {
        if (mods_find(up[i].uid, up[i].fingerprint) >= 0) continue; /* (it has it: no need) */
        if (total + (long)up[i].bytes > up_limit) { left_out++; continue; }
        total += (long)up[i].bytes;
        mask_set(&up_want, i);
        asked_n++;
    }
    fprintf(stderr, "mods: its host offers %d mod%s: %d to send up (%ld bytes), %d over the limit\n", up_n, up_n == 1 ? "" : "s",
            asked_n, total, left_out);
    char t[200];
    if (left_out) {
        snprintf(t, sizeof t, "%d of your mods %s over this server's %ld MB limit: left out.", left_out,
                 left_out == 1 ? "is" : "are", up_limit / 1048576);
        send_note(from, t);
    }
    if (!asked_n) { up_pending = 1; return; }
    snprintf(t, sizeof t, "Sending your mods to the server (%.1f MB)...", total / 1048576.0);
    send_note(from, t);
    uint8_t m[1 + 4 * MASK_WORDS];
    m[0] = LM_ASK;
    for (int k = 0; k < MASK_WORDS; k++) put32(m + 1 + 4 * k, up_want.w[k]);
    lobby_ext_send(bound, from, m, (int)sizeof m);
}
static void up_files(int from, const uint8_t *d, int len)
{
    if (from != up_from || len < 3 || d[1] >= up_n || !mask_get(&up_want, d[1])) return;
    int i = d[1], n = d[2];
    const uint8_t *r = d + 3, *end = d + len;
    ModFile files[MOD_FILES_MAX];
    if (n > MOD_FILES_MAX) { up_fail("too many files"); return; }
    for (int k = 0; k < n; k++) {
        if (!(r = get_str(r, end, files[k].name, sizeof files[k].name)) || end - r < 12) { up_fail("a damaged file list"); return; }
        files[k].size = (long)get32(r);
        files[k].hash = get64(r + 4);
        r += 12;
    }
    long left = up_limit - up_got; /* (the files' real sizes against what is left of the limit: not the offer's word) */
    if (left <= 0) { up_fail("over the server's limit"); return; }
    const LobbyMod *m = &up[i];
    if (!mod_receive_begin(&up_rx, mods_game_folder(), m->kind, m->id, m->uid, m->fingerprint, files, n, left)) {
        char t[160];
        snprintf(t, sizeof t, "%s: %s", m->name, up_rx.why);
        up_fail(t);
        return;
    }
    up_mod = i;
}
static void up_part(int from, const uint8_t *d, int len)
{
    if (from != up_from || len < 9 || d[1] != up_mod || !up_rx.open) return;
    int file = d[2], n = d[7] | d[8] << 8;
    long off = (long)get32(d + 3);
    char t[160];
    if (len < 9 + n || !mod_receive_chunk(&up_rx, file, off, d + 9, n)) {
        snprintf(t, sizeof t, "%s: %s", up[up_mod].name, up_rx.why);
        up_fail(t);
        return;
    }
    if (up_rx.done < up_rx.total) return;
    char where[700];
    if (!mod_receive_finish(&up_rx, where, sizeof where)) {
        snprintf(t, sizeof t, "%s: %s", up[up_mod].name, up_rx.why);
        up_fail(t);
        return;
    }
    fprintf(stderr, "mods: %s came up from its host (%s)\n", up[up_mod].name, where);
    if (up_dirs_n < LOBBY_MODS_MAX) snprintf(up_dirs[up_dirs_n++], sizeof up_dirs[0], "%s", where);
    up_record();
    up_got += up_rx.total;
    up_done();
    up_next();
}
static void up_list_now(void) /* (a dedicated server, between matches) its host's mods it has: its list, sent to everyone */
{
    up_pending = 0;
    mods_rescan();
    list_n = 0;
    int missing = 0;
    for (int i = 0; i < up_n && list_n < LOBBY_MODS_MAX; i++) {
        if (mods_find(up[i].uid, up[i].fingerprint) < 0) { missing++; continue; }
        list[list_n++] = up[i];
    }
    set_online();
    for (int n = 0; n < SES_MAX_NODES; n++) { serve[n].listed = 0; memset(&serve[n].want, 0, sizeof serve[n].want); serve[n].mod = -1; }
    fprintf(stderr, "mods: this server uses its host's %d mod%s now\n", list_n, list_n == 1 ? "" : "s");
    if (up_from >= 0 && list_n) {
        char t[120];
        snprintf(t, sizeof t, "Your mods are on the server (%d).", list_n);
        send_note(up_from, t);
    }
}
static int remove_tree_one(void *u, const char *dir, const char *name)
{
    (void)u;
    char p[900];
    snprintf(p, sizeof p, "%s%s", dir, name);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        char sub[905];
        snprintf(sub, sizeof sub, "%s/", p);
        SDL_EnumerateDirectory(sub, (SDL_EnumerateDirectoryCallback)remove_tree_one, NULL);
    }
    SDL_RemovePath(p);
    return SDL_ENUM_CONTINUE;
}
static void remove_mod_dir(const char *dir)
{
    char d[705];
    snprintf(d, sizeof d, "%s", dir);
    size_t L = strlen(d);
    if (L && d[L - 1] != '/' && d[L - 1] != '\\') snprintf(d + L, sizeof d - L, "/");
    SDL_EnumerateDirectory(d, (SDL_EnumerateDirectoryCallback)remove_tree_one, NULL);
    SDL_RemovePath(dir);
}
/* the folders that came up, in a file beside mods/ (a server stopped or restarted with some in: deleted at its next
 * start, never its own mods afterwards) */
static void up_record(void)
{
    char p[700];
    snprintf(p, sizeof p, "%smods_uploaded.txt", mods_game_folder());
    if (!up_dirs_n) { remove(p); return; }
    FILE *f = fopen(p, "w");
    if (!f) return;
    for (int k = 0; k < up_dirs_n; k++) fprintf(f, "%s\n", up_dirs[k]);
    fclose(f);
}
void lobby_mods_set_upload_limit(long bytes)
{
    up_limit = bytes > 0 ? bytes : 0;
    char p[700], line[720];
    snprintf(p, sizeof p, "%smods_uploaded.txt", mods_game_folder());
    FILE *f = fopen(p, "r");
    if (!f) return;
    int n = 0;
    size_t base = strlen(mods_game_folder());
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || strncmp(line, mods_game_folder(), base) || strstr(line, "..")) continue; /* (only in its own mods/) */
        remove_mod_dir(line);
        n++;
    }
    fclose(f);
    remove(p);
    if (n) { mods_rescan(); fprintf(stderr, "mods: %d mod%s a host sent up before deleted\n", n, n == 1 ? "" : "s"); }
}
void lobby_mods_uploads_clear(void) /* (a dedicated server, nobody left) the mods its host sent: gone; no list */
{
    if (up_rx.open) mod_receive_cancel(&up_rx);
    for (int k = 0; k < up_dirs_n; k++) {
        remove_mod_dir(up_dirs[k]);
        fprintf(stderr, "mods: %s deleted (its host gone)\n", up_dirs[k]);
    }
    int had = up_dirs_n || up_n;
    up_dirs_n = up_n = 0;
    up_record();
    up_got = 0;
    up_from = up_mod = -1;
    up_pending = 0;
    memset(&up_want, 0, sizeof up_want);
    if (had && bound && lobby_is_host(bound)) {
        mods_rescan();
        list_n = 0;
        set_online();
        for (int n = 0; n < SES_MAX_NODES; n++) serve[n].listed = 0;
    }
}
const char *lobby_mods_note(void) /* (a player) the server's last word, once (NULL none) */
{
    static char out[200];
    if (!note[0]) return NULL;
    snprintf(out, sizeof out, "%s", note);
    note[0] = 0;
    return out;
}

static void serve_one_of(int n, const LobbyMod *list, int list_n) /* the next piece for machine n (the server's mods; its
                                                                      * host's offer, sent up) */
{
    if (serve[n].mod < 0) {
        int i = 0;
        while (i < list_n && !mask_get(&serve[n].want, i)) i++;
        if (i >= list_n) { memset(&serve[n].want, 0, sizeof serve[n].want); return; }
        int local = mods_find(list[i].uid, list[i].fingerprint);
        uint64_t fp;
        serve[n].nfiles = local < 0 ? -1 : mod_package(mods_get(local)->dir, list[i].kind, serve[n].files, MOD_FILES_MAX, &fp);
        if (serve[n].nfiles <= 0 || fp != list[i].fingerprint) { /* (changed or gone since the server started) */
            uint8_t m[2] = {LM_FAIL, (uint8_t)i};
            lobby_ext_send(bound, n, m, 2);
            mask_clr(&serve[n].want, i);
            return;
        }
        snprintf(serve[n].dir, sizeof serve[n].dir, "%s", mods_get(local)->dir);
        static uint8_t m[SES_APP_MAX];
        uint8_t *w = m;
        *w++ = LM_FILES;
        *w++ = (uint8_t)i;
        *w++ = (uint8_t)serve[n].nfiles;
        for (int k = 0; k < serve[n].nfiles; k++) {
            w = put_str(w, serve[n].files[k].name, MOD_FILE_NAME - 1);
            w = put32(w, (uint32_t)serve[n].files[k].size);
            w = put64(w, serve[n].files[k].hash);
        }
        lobby_ext_send(bound, n, m, (int)(w - m));
        serve[n].mod = i;
        serve[n].file = 0;
        serve[n].off = 0;
        return;
    }
    int i = serve[n].mod, k = serve[n].file;
    if (k >= serve[n].nfiles) { mask_clr(&serve[n].want, i); serve[n].mod = -1; return; }
    static uint8_t m[9 + PART_BYTES];
    char path[800];
    snprintf(path, sizeof path, "%s%s", serve[n].dir, serve[n].files[k].name);
    FILE *f = fopen(path, "rb");
    long left = serve[n].files[k].size - serve[n].off;
    int len = left < PART_BYTES ? (int)left : PART_BYTES;
    if (!f || fseek(f, serve[n].off, SEEK_SET) || fread(m + 9, 1, (size_t)len, f) != (size_t)len) {
        if (f) fclose(f);
        uint8_t fm[2] = {LM_FAIL, (uint8_t)i};
        lobby_ext_send(bound, n, fm, 2);
        mask_clr(&serve[n].want, i);
        serve[n].mod = -1;
        return;
    }
    fclose(f);
    m[0] = LM_PART;
    m[1] = (uint8_t)i;
    m[2] = (uint8_t)k;
    put32(m + 3, (uint32_t)serve[n].off);
    m[7] = (uint8_t)len;
    m[8] = (uint8_t)(len >> 8);
    lobby_ext_send(bound, n, m, 9 + len);
    serve[n].off += len;
    if (serve[n].off >= serve[n].files[k].size) { serve[n].file++; serve[n].off = 0; }
}
static void serve_one(int n) { serve_one_of(n, list, list_n); } /* (host) the next piece for machine n */

static void on_ext(void *ctx, int from, const uint8_t *d, int len)
{
    (void)ctx;
    if (!bound || len < 1) return;
    int host = lobby_is_host(bound), host_node = lobby_host_node(bound);
    if (host && up_limit) { /* (a dedicated server: its host's mods coming up) */
        if (d[0] == LM_OFFER) { got_offer(from, d, len); return; }
        if (d[0] == LM_FILES) { up_files(from, d, len); return; }
        if (d[0] == LM_PART) { up_part(from, d, len); return; }
        if (d[0] == LM_FAIL && from == up_from && len >= 2 && d[1] < up_n) {
            char t[120];
            snprintf(t, sizeof t, "%s could not be sent", up[d[1]].name);
            up_fail(t);
            return;
        }
    }
    if (!host && from == host_node && d[0] == LM_ASK && lobby_is_owner(bound)) { got_ask(from, d, len, offer_n); return; } /* (its
                                                                      * dedicated server asks for its mods) */
    if (!host && from == host_node && d[0] == LM_NOTE && len >= 2) {
        snprintf(note, sizeof note, "%.*s", len - 1 < (int)sizeof note - 1 ? len - 1 : (int)sizeof note - 1, (const char *)d + 1);
        return;
    }
    if (!host && from == host_node && d[0] == LM_LIST) got_list(d, len);
    else if (!host && from == host_node && d[0] == LM_FILES) got_files(d, len);
    else if (!host && from == host_node && d[0] == LM_PART) got_part(d, len);
    else if (!host && from == host_node && d[0] == LM_FAIL && len >= 2 && d[1] < list_n) {
        if (optional(d[1])) { /* (it does not have it itself, or it changed: without it) */
            fprintf(stderr, "mods: the server could not send %s: its car looks normal\n", list[d[1]].name);
            if (mask_get(&asked, d[1])) total_bytes -= list[d[1]].bytes;
            if (rx.open && rx_mod == d[1]) { mod_receive_cancel(&rx); rx_mod = -1; }
            mask_clr(&asked, d[1]);
            if (state == LOBBY_MODS_DOWNLOADING) ask_next_check();
            return;
        }
        char t[160];
        snprintf(t, sizeof t, "the server could not send %s", list[d[1]].name);
        fail(t);
    } else if (host && d[0] == LM_ASK) got_ask(from, d, len, list_n);
}

/* ---- the UI's ---- */
static int mods_on_list(LobbyMod *out) /* this PC's skins, characters, tournaments and arenas that are on (arenas: their names offered
                                         * online and their files downloaded, as the cars'; Sage's Zion Park could not be
                                         * hosted, 2026-11-28) */
{
    int n = 0;
    for (int i = 0; i < mods_count() && n < LOBBY_MODS_MAX; i++) {
        const Mod *m = mods_get(i);
        if ((m->kind != MOD_SKIN && m->kind != MOD_CHARACTER && m->kind != MOD_ARENA && m->kind != MOD_TOURNAMENT) || !mod_on(m)) continue;
        LobbyMod *e = &out[n++];
        e->kind = (uint8_t)m->kind;
        e->base = m->base >= 0 && m->base <= 14 ? (uint8_t)m->base : 255;
        snprintf(e->id, sizeof e->id, "%s", m->id);
        snprintf(e->uid, sizeof e->uid, "%s", m->uid);
        snprintf(e->name, sizeof e->name, "%s", m->name);
        snprintf(e->version, sizeof e->version, "%s", m->version);
        e->fingerprint = m->fingerprint;
        e->bytes = (uint32_t)m->bytes;
    }
    return n;
}
int lobby_mods_cars_on_count(void)
{
    int on = 0;
    for (int i = 0; i < mods_count(); i++) {
        const Mod *m = mods_get(i);
        on += (m->kind == MOD_SKIN || m->kind == MOD_CHARACTER) && mod_on(m);
    }
    return on;
}
int lobby_mods_on_count(void)
{
    int on = 0;
    for (int i = 0; i < mods_count(); i++) {
        const Mod *m = mods_get(i);
        on += (m->kind == MOD_SKIN || m->kind == MOD_CHARACTER || m->kind == MOD_ARENA || m->kind == MOD_TOURNAMENT) && mod_on(m);
    }
    return on;
}
void lobby_mods_attach(Lobby *l)
{
    lobby_mods_detach();
    bound = l;
    lobby_on_ext(l, on_ext, NULL);
    for (int n = 0; n < SES_MAX_NODES; n++) serve[n].mod = -1;
    if (!lobby_is_host(l)) { /* (its own mods that are on, before the server's list turns them off: if it comes to host a
                              * dedicated server, they go up to it) */
        offer_n = mods_on_list(offer);
        offered = 0;
        state = LOBBY_MODS_WAITING;
        return;
    }
    list_n = mods_on_list(list);
    list_known = 1;
    set_online();
    state = LOBBY_MODS_READY;
    if (list_n) fprintf(stderr, "mods: this server uses %d mod%s\n", list_n, list_n == 1 ? "" : "s");
    int on = lobby_mods_on_count(); /* (more on than a server lists: said, not left out silently; the menus keep it from
                                     * hosting: Create server grayed) */
    if (on > list_n) fprintf(stderr, "mods: %d mods on, a server takes %d: the last %d left out\n", on, LOBBY_MODS_MAX, on - list_n);
}
void lobby_mods_detach(void)
{
    if (rx.open) mod_receive_cancel(&rx);
    if (bound) lobby_on_ext(bound, NULL, NULL);
    bound = NULL;
    list_n = list_known = 0;
    skins_choice = -1;
    rx_mod = -1;
    offer_n = offered = 0;
    note[0] = 0;
    memset(&asked, 0, sizeof asked);
    done_bytes = total_bytes = 0;
    why[0] = 0;
    state = LOBBY_MODS_NONE;
    memset(serve, 0, sizeof serve);
    if (mods_online()) mods_online_set(NULL, NULL, 0);
}
int netplay_in_match(void); /* net/game_tm2.c */
void lobby_mods_frame(void)
{
    if (!bound) return;
    if (!lobby_is_host(bound)) { /* (hosting a dedicated server: its mods sent up, asked for) */
        int hn = lobby_host_node(bound);
        if (lobby_is_owner(bound) && !offered && offer_n && list_known) {
            offered = 1;
            send_list_of(hn, LM_OFFER, offer, offer_n);
            fprintf(stderr, "mods: %d of this PC's mods offered to the dedicated server\n", offer_n);
        }
        if (hn >= 0 && hn < SES_MAX_NODES && mask_any(&serve[hn].want)) serve_one_of(hn, offer, offer_n);
        return;
    }
    if (up_pending && !netplay_in_match()) up_list_now();
    const LobbyView *v = lobby_view(bound);
    int me = lobby_node(bound);
    /* while a match is on, the files to machines coming in (a spectator's, a drop-in's) slow enough that the players never
     * feel them: MATCH_RATE in all, a few pieces on their way. In the lobby: as fast as they go */
    enum { MATCH_RATE = 64000 };
    static uint64_t last_ms;
    static int32_t have;
    static int turn;
    uint64_t now = SDL_GetTicks();
    int match = netplay_in_match();
    have += (int32_t)((now - last_ms > 250 ? 250 : now - last_ms) * MATCH_RATE / 1000);
    if (have > PART_BYTES) have = PART_BYTES;
    last_ms = now;
    for (int i = 0; i < SES_MAX_NODES; i++) {
        int n = (turn + i) % SES_MAX_NODES; /* (each in turn) */
        if (n == me || !v->m[n].present) { serve[n].listed = 0; memset(&serve[n].want, 0, sizeof serve[n].want); serve[n].mod = -1; continue; }
        if (!serve[n].listed) { send_list(n); serve[n].listed = 1; }
        if (!mask_any(&serve[n].want)) continue;
        if (match) {
            if (have < PART_BYTES || lobby_rel_pending(bound, n) > 24) continue;
            have -= PART_BYTES;
            turn = n + 1;
            i = SES_MAX_NODES; /* (one piece a frame) */
        }
        serve_one(n);
    }
}
int lobby_mods_count(void) { return list_n; }
const LobbyMod *lobby_mods_get(int i) { return i >= 0 && i < list_n ? &list[i] : NULL; }
int lobby_mods_missing(long *bytes)
{
    int n = 0;
    long b = 0;
    for (int i = 0; i < list_n; i++)
        if (wanted(i)) { n++; b += list[i].bytes; }
    if (bytes) *bytes = b;
    return n;
}
int lobby_mods_missing_one(int i) { return i >= 0 && i < list_n && wanted(i); }
int lobby_mods_tally(int kind, int *total)
{
    int n = 0, t = 0;
    for (int i = 0; i < list_n; i++)
        if (kind < 0 || list[i].kind == kind) t++, n += have(i);
    if (total) *total = t;
    return n;
}
void lobby_mods_download(long limit)
{
    if (!bound || lobby_is_host(bound) || state != LOBBY_MODS_ASK) return;
    if (!lobby_mods_missing(NULL)) { set_online(); state = LOBBY_MODS_READY; return; } /* (only skins, not wanted: in as it is) */
    memset(&asked, 0, sizeof asked);
    total_bytes = done_bytes = 0;
    for (int i = 0; i < list_n; i++)
        if (wanted(i)) { mask_set(&asked, i); total_bytes += list[i].bytes; }
    limit_bytes = limit;
    if (limit > 0 && total_bytes > limit) {
        char t[160];
        int big = -1;
        for (int i = 0; i < list_n; i++) if (wanted(i) && (big < 0 || list[i].bytes > list[big].bytes)) big = i;
        snprintf(t, sizeof t, "%.1f MB, over your download limit of %ld MB (Online Settings). The biggest: %.40s, %.1f MB",
                 total_bytes / 1048576.0, limit / 1048576, big >= 0 ? list[big].name : "", big >= 0 ? list[big].bytes / 1048576.0 : 0.0);
        fail(t);
        return;
    }
    uint8_t m[1 + 4 * MASK_WORDS];
    m[0] = LM_ASK;
    for (int k = 0; k < MASK_WORDS; k++) put32(m + 1 + 4 * k, asked.w[k]);
    lobby_ext_send(bound, lobby_host_node(bound), m, (int)sizeof m);
    state = LOBBY_MODS_DOWNLOADING;
}
int lobby_mods_state(long *done, long *total, const char **reason)
{
    if (done) *done = done_bytes;
    if (total) *total = total_bytes;
    if (reason) *reason = why;
    return state;
}
/* a player's skin across machines: the list's index of a local car number's skin, and back */
int lobby_mods_skin_index(int number)
{
    int mod_car_mod(int number); /* vplus/mod_cars.c: a skin's mod index */
    if (number == LOOK_DT2) return LOBBY_SKIN_DT2; /* (Dark Tooth's second phase: no mod, every machine's) */
    int k = mod_car_mod(number);
    const Mod *m = k >= 0 ? mods_get(k) : NULL;
    for (int i = 0; m && i < list_n; i++)
        if (!strcmp(list[i].uid, m->uid) && list[i].fingerprint == m->fingerprint) return i;
    return -1;
}
int lobby_mods_skin_number(int index)
{
    int mod_car_number_of(int mod_index); /* vplus/mod_cars.c */
    if (index == LOBBY_SKIN_DT2) return LOOK_DT2;
    if (index < 0 || index >= list_n) return -1;
    int k = mods_find(list[index].uid, list[index].fingerprint);
    return k >= 0 ? mod_car_number_of(k) : -1;
}
