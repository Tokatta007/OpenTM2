/* The connection test (Options > Online, the user's 2026-12-03): CT_SECONDS of ECHOs to every master (master.h),
 * CT_RATE a second each, on a thread of its own (each answer timed as it comes, not at the menu's next frame); the
 * closest master's numbers: the ping (the median), the jitter (the mean change from one answer to the next), the loss
 * (pings never answered; the last second's not counted until the end), the lag spikes (answers 100 ms over the ping). */
#include "lobby.h"
#include "master.h"
#include "net_udp.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CT_SECONDS = 15, CT_RATE = 20, CT_PINGS = CT_SECONDS * CT_RATE };
struct ConnTest {
    NetUdp *u;
    SDL_Thread *thread;
    SDL_AtomicInt stop, sent;   /* (the thread's: stop asked; pings sent to each master) */
    int n;                      /* masters */
    char addr[MASTERS_MAX][48];
    uint16_t port[MASTERS_MAX];
    uint64_t t0;                /* the start (ns) */
    uint32_t rtt[MASTERS_MAX][CT_PINGS]; /* each ping's time (microseconds + 1; 0 none yet) */
};

static void put32(uint8_t *w, uint32_t v) { w[0] = (uint8_t)v, w[1] = (uint8_t)(v >> 8), w[2] = (uint8_t)(v >> 16), w[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *r) { return r[0] | r[1] << 8 | r[2] << 16 | (uint32_t)r[3] << 24; }
static uint32_t us_since(const ConnTest *t) { return (uint32_t)((SDL_GetTicksNS() - t->t0) / 1000); }

static int run(void *arg)
{
    ConnTest *t = arg;
    uint8_t buf[64];
    char addr[48];
    uint16_t port;
    int from, len;
    while (!SDL_GetAtomicInt(&t->stop)) {
        uint32_t now = us_since(t);
        int sent = SDL_GetAtomicInt(&t->sent);
        if (now > (CT_SECONDS + 1) * 1000000u) break; /* (a second more for the last answers) */
        if (sent < CT_PINGS && (uint32_t)sent * (1000000u / CT_RATE) <= now) {
            uint8_t p[10] = {MASTER_CHANNEL, MASTER_ECHO};
            put32(p + 2, (uint32_t)sent);
            put32(p + 6, now);
            for (int i = 0; i < t->n; i++) udp_send(t->u, i, p, sizeof p);
            SDL_SetAtomicInt(&t->sent, sent + 1);
        }
        while ((len = udp_poll(t->u, &from, addr, &port, buf, sizeof buf)) > 0) {
            if (len != 10 || buf[0] != MASTER_CHANNEL || buf[1] != MASTER_ECHOED || from < 0 || from >= t->n) continue;
            uint32_t seq = get32(buf + 2), at = get32(buf + 6), back = us_since(t);
            if (seq < CT_PINGS && !t->rtt[from][seq]) t->rtt[from][seq] = back - at + 1;
        }
        udp_wait(t->u, 1); /* (an answer: timed at once) */
    }
    return 0;
}

ConnTest *lobby_conn_test_start(const char *masters, int loopback)
{
    ConnTest *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->n = masters_parse(masters, t->addr, t->port, MASTERS_MAX);
    if (!t->n || !(t->u = udp_open(0, loopback ? UDP_LOOPBACK : 0))) { free(t); return NULL; }
    for (int i = 0; i < t->n; i++) udp_set_node(t->u, i, t->addr[i], t->port[i]); /* (each master a node: its answers by it) */
    t->t0 = SDL_GetTicksNS();
    if (!(t->thread = SDL_CreateThread(run, "conntest", t))) { udp_close(t->u); free(t); return NULL; }
    fprintf(stderr, "network: connection test (%d masters)\n", t->n);
    return t;
}

void lobby_conn_test_end(ConnTest *t)
{
    if (!t) return;
    SDL_SetAtomicInt(&t->stop, 1);
    SDL_WaitThread(t->thread, NULL);
    udp_close(t->u);
    free(t);
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

int lobby_conn_test_tick(ConnTest *t, ConnResult *r)
{
    memset(r, 0, sizeof *r);
    if (!t) return 0;
    uint32_t gone = us_since(t) / 1000;
    r->seconds_left = gone >= (CT_SECONDS + 1) * 1000u ? 0 : (int)(CT_SECONDS + 1 - gone / 1000);
    int sent = SDL_GetAtomicInt(&t->sent);
    int counted = r->seconds_left ? sent - CT_RATE : sent; /* (the last second's: still on their way) */
    r->ping = -1;
    if (counted < CT_RATE) return r->seconds_left > 0;
    static uint32_t got[CT_PINGS];
    for (int i = 0; i < t->n; i++) {
        int k = 0, lost = 0, steps = 0;
        uint64_t jit = 0;
        uint32_t prev = 0;
        for (int s = 0; s < counted; s++) {
            uint32_t v = t->rtt[i][s];
            if (!v) { lost++; continue; }
            v--;
            if (k) jit += v > prev ? v - prev : prev - v, steps++;
            got[k++] = prev = v;
        }
        if (!k) continue;
        qsort(got, (size_t)k, sizeof got[0], cmp_u32);
        int ping = (int)((got[k / 2] + 500) / 1000);
        if (r->ping >= 0 && ping >= r->ping) continue; /* (the closest master's) */
        r->ping = ping;
        r->jitter = steps ? (int)((jit / (uint64_t)steps + 500) / 1000) : 0;
        r->loss = (lost * 100 + counted / 2) / counted;
        r->spikes = 0;
        for (int s = 0; s < k; s++) r->spikes += got[s] > got[k / 2] + 100000u;
    }
    if (r->ping < 0) r->loss = 100;
    return r->seconds_left > 0;
}
