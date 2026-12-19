/* Online spectators (spectate.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "lobby.h"
#include "miniz.h"
#include "spectate.h"

int netplay_in_match(void);      /* net/game_tm2.c */
struct Lobby *netplay_lobby(void);
uint16_t netplay_match_tag(void);
size_t net_spec_delta(const uint8_t *src, size_t n, const uint8_t *base, size_t bl, uint8_t **out);
void replay_live_frames(const uint8_t *chunk, size_t n); /* vplus/replay.c */
void replay_live_end(uint32_t frames);

enum { PIECE = 8000,        /* a message's bytes at most (a few packets) */
       PENDING = 48,        /* a spectator's messages on their way at most (48 KB): the rest waits here, not on the line */
       SPEC_RATE = 64000,   /* bytes a second to all the spectators while a match is on (a battle's frames: about 2,500
                             * a second each) */
       SPEC_RATE_RELAY = 32000, /* ... of which through a master's relay */
       SETUP_MAX = 65536, STATE_MAX = 32 << 20 };
/* the messages (after LOBBY_SPEC): a spectator's, then the host's */
enum { M_WANT = 'W',   /* u32 the battle it had last (0 none): the one on now, please, or the next */
       M_BASE = 'B',   /* u32 battle, u32 total, u32 offset, bytes: its state's block hashes */
       M_RESUME = 'F', /* (a new host) u16 the match, u32 + u32 a frame it has and that frame's cars, u32 the next frame it lacks */
       M_SETUP = 'S',  /* u32 battle, u16 the match, u32 raw length, the setup deflated */
       M_STATE = 'D',  /* u32 battle, u32 total, u32 offset, bytes: what differs from its base */
       M_FRAMES = 'K', /* u32 battle, a replay's 'F' chunk */
       M_END = 'E',    /* u32 battle, u32 frames */
       M_GOES_ON = 'R',/* (a new host) u32 battle: its own number of the same battle; its frames follow */
       M_GONE = 'N' }; /* that battle cannot go on here */

static uint8_t *w32(uint8_t *w, uint32_t v) { for (int i = 0; i < 4; i++) *w++ = (uint8_t)(v >> (8 * i)); return w; }
static uint32_t r32(const uint8_t *r) { return r[0] | (uint32_t)r[1] << 8 | (uint32_t)r[2] << 16 | (uint32_t)r[3] << 24; }

/* ---- the battles kept: the one on, and the one before it (a spectator watches its last seconds still) ---- */
typedef struct { uint8_t *p; uint32_t n, first, count; } Block;
typedef struct {
    uint32_t id;             /* this machine's number of it (0: none) */
    uint16_t tag;            /* the match */
    uint8_t *setup; size_t setup_n, setup_raw; /* deflated */
    uint8_t *raw; size_t raw_n;
    Block *b; int n, cap;
    int ended; uint32_t frames;
} Battle;
static Battle bt[2];
static uint32_t ids;
typedef struct { uint32_t mid; int want; uint32_t after; uint32_t id; int st; uint8_t *base; uint32_t base_n, base_got;
                 uint8_t *delta; size_t delta_n, off; int next; } Spec;
enum { ST_NONE, ST_BASE, ST_MADE_NEXT, ST_MAKING, ST_STATE, ST_FRAMES };
static Spec sp[SES_SPECTATORS_MAX];
static struct { SDL_Thread *t; SDL_AtomicInt done; int who; uint32_t mid, id; const uint8_t *raw; size_t raw_n;
                uint8_t *base; uint32_t base_n; uint8_t *out; size_t out_n; } job; /* a state made for one spectator, on a thread */

static int job_run(void *u) { (void)u; job.out_n = net_spec_delta(job.raw, job.raw_n, job.base, job.base_n, &job.out); SDL_SetAtomicInt(&job.done, 1); return 0; }
static void job_end(int wait)
{
    if (!job.t || (!wait && !SDL_GetAtomicInt(&job.done))) return;
    SDL_WaitThread(job.t, NULL);
    job.t = NULL;
    free(job.base);
    job.base = NULL;
    Spec *s = &sp[job.who];
    if (s->st == ST_MAKING && s->mid == job.mid && s->id == job.id) {
        s->delta = job.out, s->delta_n = job.out_n, s->off = 0;
        s->st = job.out_n ? ST_STATE : ST_NONE;
        if (!job.out_n) s->want = 1;
    } else free(job.out);
    job.out = NULL;
}
static void battle_free(Battle *b)
{
    if (job.t && job.raw == b->raw) job_end(1);
    for (int i = 0; i < b->n; i++) free(b->b[i].p);
    free(b->b); free(b->setup); free(b->raw);
    memset(b, 0, sizeof *b);
}
static void spec_free(Spec *s) { free(s->base); free(s->delta); memset(s, 0, sizeof *s); }
static Battle *battle_of(uint32_t id) { for (int i = 0; id && i < 2; i++) if (bt[i].id == id) return &bt[i]; return NULL; }

int spec_keep_on(void)
{
    struct Lobby *l = netplay_lobby();
    return l && netplay_in_match() && !lobby_spectator(l) && lobby_view(l)->spec_slots > 0;
}
void spec_battle_begin(const uint8_t *setup, size_t setup_n, uint8_t *raw, size_t raw_n, uint32_t frame)
{
    mz_ulong z = mz_compressBound((mz_ulong)setup_n);
    uint8_t *d = malloc(z);
    if (!d || !raw || !raw_n || mz_compress2(d, &z, setup, (mz_ulong)setup_n, 6) != MZ_OK || z > SES_APP_MAX - 16) { free(d); free(raw); return; }
    battle_free(&bt[1]);
    bt[1] = bt[0];
    memset(&bt[0], 0, sizeof bt[0]);
    bt[0] = (Battle){.id = ++ids ? ids : ++ids, .tag = netplay_match_tag(), .setup = d, .setup_n = z, .setup_raw = setup_n, .raw = raw, .raw_n = raw_n};
    fprintf(stderr, "spectators: battle %u kept from frame %u (setup %u bytes)\n", bt[0].id, frame, (unsigned)z);
}
void spec_battle_frames(uint32_t first, uint32_t hash, const uint8_t *chunk, size_t n)
{
    Battle *b = &bt[0];
    if (!b->id || b->ended || n > SES_APP_MAX - 8) return;
    if (b->n == b->cap) {
        Block *q = realloc(b->b, sizeof *q * (size_t)(b->cap + 256));
        if (!q) return;
        b->b = q, b->cap += 256;
    }
    uint8_t *p = malloc(n);
    if (!p) return;
    memcpy(p, chunk, n);
    (void)hash;
    b->b[b->n++] = (Block){p, (uint32_t)n, first, r32(chunk + 4)};
}
void spec_battle_end(uint32_t frames) { if (bt[0].id && !bt[0].ended) bt[0].ended = 1, bt[0].frames = frames; }
void spec_battle_drop(void) { if (bt[0].id) { fprintf(stderr, "spectators: battle %u not whole here\n", bt[0].id); battle_free(&bt[0]); } }

/* a frame's cars in a block (a replay's 'F' chunk: first, count, raw, then each frame deflated: its cars' hash, its
 * inputs' mask, those inputs): 1 and *hash; 0 not in it */
static int frame_hash(const uint8_t *c, size_t n, uint32_t frame, uint32_t *hash)
{
    uint32_t first = r32(c), count = r32(c + 4);
    mz_ulong raw = r32(c + 8);
    if (n <= 12 || frame < first || frame - first >= count || raw > 1u << 20) return 0;
    uint8_t *u = malloc(raw ? raw : 1);
    int ok = 0;
    if (u && mz_uncompress(u, &raw, c + 12, (mz_ulong)(n - 12)) == MZ_OK) {
        const uint8_t *q = u, *e = u + raw;
        for (uint32_t f = first; q + 12 <= e; f++) {
            if (f == frame) { *hash = r32(q); ok = 1; break; }
            uint32_t m[2] = {r32(q + 4), r32(q + 8)};
            q += 12;
            for (int k = 0; k < 2; k++) for (; m[k]; m[k] &= m[k] - 1) q += 4;
        }
    }
    free(u);
    return ok;
}

/* ---- the host: what each spectator lacks, a piece at a time ---- */
static void to(struct Lobby *l, int node, uint8_t *m, size_t n) { lobby_ext_send(l, node, m, (int)n); }
static size_t pump_one(struct Lobby *l, int k) /* the next piece for spectator k: its bytes (0: nothing now) */
{
    Spec *s = &sp[k];
    int node = SES_SPEC_FIRST + k;
    static uint8_t m[SES_APP_MAX];
    m[0] = LOBBY_SPEC;
    if (s->want && bt[0].id && !bt[0].ended && bt[0].id != s->after) { /* the battle on now */
        Battle *b = &bt[0];
        s->want = 0, s->id = b->id, s->st = ST_BASE, s->next = 0;
        s->base_got = s->base_n = 0;
        free(s->delta);
        s->delta = NULL;
        m[1] = M_SETUP;
        w32(m + 2, b->id);
        m[6] = (uint8_t)b->tag, m[7] = (uint8_t)(b->tag >> 8);
        w32(m + 8, (uint32_t)b->setup_raw);
        memcpy(m + 12, b->setup, b->setup_n);
        to(l, node, m, 12 + b->setup_n);
        fprintf(stderr, "spectators: battle %u's setup to machine %d\n", b->id, node);
        return 12 + b->setup_n;
    }
    Battle *b = battle_of(s->id);
    if (s->st != ST_NONE && !b) { /* (two battles on since: the one on now) */
        s->st = ST_NONE;
        m[1] = M_GONE;
        to(l, node, m, 2);
        return 2;
    }
    if (s->st == ST_MADE_NEXT && !job.t) {
        job.who = k, job.mid = s->mid, job.id = s->id, job.raw = b->raw, job.raw_n = b->raw_n;
        job.base = s->base, job.base_n = s->base_n, job.out = NULL, job.out_n = 0;
        s->base = NULL;
        s->st = ST_MAKING;
        SDL_SetAtomicInt(&job.done, 0);
        job.t = SDL_CreateThread(job_run, "spectator state", NULL);
        if (!job.t) { free(job.base); job.base = NULL; s->st = ST_NONE; m[1] = M_GONE; to(l, node, m, 2); }
        return 0;
    }
    if (s->st == ST_STATE) {
        size_t n = s->delta_n - s->off < PIECE ? s->delta_n - s->off : PIECE;
        m[1] = M_STATE;
        w32(w32(w32(m + 2, s->id), (uint32_t)s->delta_n), (uint32_t)s->off);
        memcpy(m + 14, s->delta + s->off, n);
        to(l, node, m, 14 + n);
        s->off += n;
        if (s->off >= s->delta_n) { free(s->delta); s->delta = NULL; s->st = ST_FRAMES; s->next = 0; }
        return 14 + n;
    }
    if (s->st == ST_FRAMES) {
        if (s->next < b->n) {
            const Block *q = &b->b[s->next++];
            m[1] = M_FRAMES;
            w32(m + 2, s->id);
            memcpy(m + 6, q->p, q->n);
            to(l, node, m, 6 + q->n);
            return 6 + q->n;
        }
        if (b->ended) {
            s->st = ST_NONE;
            m[1] = M_END;
            w32(w32(m + 2, s->id), b->frames);
            to(l, node, m, 10);
            return 10;
        }
        if (b != &bt[0]) { /* (cut short here, by a state of the host's put in: the battle goes on in the newer one) */
            s->st = ST_NONE;
            m[1] = M_GONE;
            to(l, node, m, 2);
            return 2;
        }
    }
    return 0;
}
static void host_poll(struct Lobby *l, uint32_t now)
{
    static uint32_t last;
    static int32_t have, have_relay;
    static int turn;
    uint32_t dt = now - last > 250 ? 250 : now - last;
    last = now;
    job_end(0);
    const LobbyView *v = lobby_view(l);
    int any = 0;
    for (int k = 0; k < SES_SPECTATORS_MAX; k++) {
        const LobbyMachine *mc = &v->m[SES_SPEC_FIRST + k];
        if (!mc->present || (sp[k].mid && sp[k].mid != mc->id)) { if (sp[k].mid || sp[k].st || sp[k].want) spec_free(&sp[k]); }
        if (mc->present) sp[k].mid = mc->id, any = 1;
    }
    if (!any) return;
    have += (int32_t)(SPEC_RATE / 1000 * dt), have_relay += (int32_t)(SPEC_RATE_RELAY / 1000 * dt);
    if (have > 2 * PIECE) have = 2 * PIECE; /* (no burst after a quiet moment) */
    if (have_relay > 2 * PIECE) have_relay = 2 * PIECE;
    for (int idle = 0; have > 0 && idle < SES_SPECTATORS_MAX;) { /* (each in turn: one's start does not hold another's frames) */
        int k = turn = (turn + 1) % SES_SPECTATORS_MAX, node = SES_SPEC_FIRST + k, relayed = lobby_node_relayed(l, node);
        size_t n = sp[k].mid && lobby_rel_pending(l, node) < PENDING && (!relayed || have_relay > 0) ? pump_one(l, k) : 0;
        idle = n ? 0 : idle + 1;
        have -= (int32_t)n;
        if (relayed) have_relay -= (int32_t)n;
    }
}
static void host_message(struct Lobby *l, int from, const uint8_t *d, int len)
{
    Spec *s = &sp[from - SES_SPEC_FIRST];
    if (d[0] == M_WANT && len >= 5) {
        s->want = 1, s->after = r32(d + 1);
        s->st = ST_NONE;
    } else if (d[0] == M_BASE && len > 13 && s->st == ST_BASE && r32(d + 1) == s->id) {
        uint32_t total = r32(d + 5), off = r32(d + 9), n = (uint32_t)len - 13;
        if (total > 1u << 20 || off != s->base_got || off + n > total) return;
        if (!off) { free(s->base); s->base = malloc(total); s->base_n = total; }
        if (!s->base || total != s->base_n) return;
        memcpy(s->base + off, d + 13, n);
        if ((s->base_got += n) == total) s->st = ST_MADE_NEXT, s->base_got = 0;
    } else if (d[0] == M_RESUME && len >= 15) { /* it followed the battle from the host that left */
        Battle *b = NULL;
        uint32_t next = r32(d + 11);
        for (int i = 0; i < 2 && !b; i++) /* (the same battle: the same cars at that frame) */
            for (int k = 0; bt[i].id && bt[i].tag == (d[1] | d[2] << 8) && k < bt[i].n; k++) {
                uint32_t h;
                if (!frame_hash(bt[i].b[k].p, bt[i].b[k].n, r32(d + 3), &h)) continue;
                if (h == r32(d + 7)) b = &bt[i];
                break;
            }
        uint8_t m[8] = {LOBBY_SPEC, b ? M_GOES_ON : M_GONE};
        s->st = ST_NONE, s->want = 0;
        if (b) {
            w32(m + 2, s->id = b->id);
            s->st = ST_FRAMES;
            for (s->next = 0; s->next < b->n && b->b[s->next].first + b->b[s->next].count <= next;) s->next++;
        }
        fprintf(stderr, "spectators: machine %d %s\n", from, b ? "goes on with its battle" : "was watching a battle not kept here");
        to(l, from, m, b ? 6 : 2);
    }
}

/* ---- a spectator ---- */
static struct {
    int host;             /* the host it talks to (-1: none yet) */
    uint32_t id, after;   /* the battle followed (0 none); the last one */
    uint16_t tag;
    uint8_t *setup; size_t setup_n; int ready; /* a setup come, not taken yet */
    uint8_t *state; uint32_t state_n, state_got;
    uint32_t mark, mark_hash, next; int known; /* a late frame it has and that frame's cars (a new host knows the battle by them) */
    int over, resuming, wanted;
    int old_id;           /* id is the number of a host that left: no battle of the new host's to skip */
} vw = {.host = -1};
static void up(const uint8_t *m, size_t n) { struct Lobby *l = netplay_lobby(); if (l) lobby_ext_send(l, lobby_host_node(l), m, (int)n); }
static void want(void)
{
    uint8_t m[6] = {LOBBY_SPEC, M_WANT};
    w32(m + 2, vw.after);
    up(m, 6);
    vw.wanted = 1;
}
static void viewer_poll(struct Lobby *l, uint32_t now)
{
    if (lobby_status(l) != LOBBY_IN) { if (vw.id) vw.over = 1; return; }
    int h = lobby_host_node(l);
    if (h != vw.host) {
        int had = vw.host >= 0;
        vw.host = h;
        vw.old_id = vw.id != 0;
        if (had && vw.id && !vw.over) { /* the battle goes on from the new host, if it has it */
            if (!vw.known) { vw.over = 1; return; } /* (still at its start: again, from the new host) */
            uint8_t m[16] = {LOBBY_SPEC, M_RESUME, (uint8_t)vw.tag, (uint8_t)(vw.tag >> 8)};
            w32(w32(w32(m + 4, vw.mark), vw.mark_hash), vw.next);
            up(m, 16);
            vw.resuming = 1;
            return;
        }
        vw.after = 0, vw.wanted = 0; /* (the battles' numbers are each host's own) */
    }
    static uint32_t asked; /* (a match on and nothing of it here: asked again) */
    if (!vw.id && !vw.ready && (!vw.wanted || (lobby_view(l)->match_on && now - asked > 5000))) { want(); asked = now; }
}
static void viewer_message(const uint8_t *d, int len)
{
    if (d[0] == M_SETUP && len > 11) {
        mz_ulong raw = r32(d + 7);
        if (raw > SETUP_MAX) return;
        uint8_t *u = malloc(raw ? raw : 1);
        if (!u || mz_uncompress(u, &raw, d + 11, (mz_ulong)(len - 11)) != MZ_OK) { free(u); return; }
        free(vw.setup);
        free(vw.state);
        vw.setup = u, vw.setup_n = raw, vw.ready = 1;
        vw.state = NULL, vw.state_n = vw.state_got = 0;
        vw.id = r32(d + 1);
        vw.tag = (uint16_t)(d[5] | d[6] << 8);
        vw.known = vw.over = vw.resuming = vw.wanted = vw.old_id = 0;
        vw.next = 0;
        fprintf(stderr, "spectating: battle %u's setup here\n", vw.id);
        return;
    }
    if (d[0] == M_GONE) { if (vw.id) vw.over = 1; return; }
    if (len < 5) return;
    if (d[0] == M_GOES_ON && vw.resuming) { vw.resuming = vw.old_id = 0; vw.id = r32(d + 1); fprintf(stderr, "spectating: the new host goes on with the battle\n"); return; }
    if (!vw.id || r32(d + 1) != vw.id || vw.resuming) return;
    if (d[0] == M_STATE && len > 13) {
        uint32_t total = r32(d + 5), off = r32(d + 9), n = (uint32_t)len - 13;
        if (total > STATE_MAX || off != vw.state_got || off + n > total) return;
        if (!off) { free(vw.state); vw.state = malloc(total); vw.state_n = total; }
        if (!vw.state) return;
        memcpy(vw.state + off, d + 13, n);
        vw.state_got += n;
    } else if (d[0] == M_FRAMES && len > 17) {
        uint32_t h;
        if (frame_hash(d + 5, (size_t)len - 5, r32(d + 5), &h)) vw.mark = r32(d + 5), vw.mark_hash = h, vw.known = 1;
        replay_live_frames(d + 5, (size_t)len - 5);
    } else if (d[0] == M_END && len >= 9) replay_live_end(r32(d + 5));
}
int spec_setup_ready(void) { return vw.ready; }
const uint8_t *spec_setup_take(size_t *n) { if (!vw.ready) return NULL; vw.ready = 0; *n = vw.setup_n; return vw.setup; }
void spec_base_send(const uint8_t *h, size_t n)
{
    static uint8_t m[PIECE + 16];
    m[0] = LOBBY_SPEC, m[1] = M_BASE;
    for (size_t off = 0; off < n; off += PIECE) {
        size_t k = n - off < PIECE ? n - off : PIECE;
        w32(w32(w32(m + 2, vw.id), (uint32_t)n), (uint32_t)off);
        memcpy(m + 14, h + off, k);
        up(m, 14 + k);
    }
}
const uint8_t *spec_state_got(size_t *n) { if (!vw.state || vw.state_got < vw.state_n) return NULL; *n = vw.state_n; return vw.state; }
void spec_next_frame(uint32_t frame) { vw.next = frame; }
int spec_over(void) { return vw.over; }
void spec_done(void)
{
    if (vw.ready) return; /* (the next one's setup came already) */
    vw.after = vw.old_id ? 0 : vw.id ? vw.id : vw.after;
    vw.id = 0;
    vw.old_id = 0;
    vw.over = vw.resuming = vw.wanted = 0;
    free(vw.state);
    vw.state = NULL;
}

/* ---- both ---- */
void spec_poll(struct Lobby *l, uint32_t now_ms)
{
    if (lobby_spectator(l)) viewer_poll(l, now_ms);
    else if (lobby_is_host(l)) host_poll(l, now_ms);
}
void spec_message(void *ctx, int from, const uint8_t *d, int len)
{
    struct Lobby *l = ctx;
    if (len < 2) return;
    if (lobby_is_host(l)) { if (from >= SES_SPEC_FIRST && from < SES_MAX_NODES) host_message(l, from, d + 1, len - 1); }
    else if (from == lobby_host_node(l) && lobby_spectator(l)) viewer_message(d + 1, len - 1);
}
void spec_leave(void)
{
    job_end(1);
    battle_free(&bt[0]);
    battle_free(&bt[1]);
    for (int k = 0; k < SES_SPECTATORS_MAX; k++) spec_free(&sp[k]);
    free(vw.setup);
    free(vw.state);
    memset(&vw, 0, sizeof vw);
    vw.host = -1;
}
