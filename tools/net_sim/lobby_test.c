/* lobby_test: a server's lobby (src/net/lobby.c) over real UDP on 127.0.0.1 (no firewall prompt), without the game:
 * a host and three machines in one process. Joining (node numbers), the players and their choices, the host's
 * settings, chat, the match's start, a machine leaving, a kick and the kicked machine refused. Prints each check;
 * exits 1 if one fails. */
#include "../../src/net/lobby.h"
/* (lobby.c forwards its port by UPnP: net/upnp.c needs SDL, which these tests leave out; no router here) */
void upnp_start(uint16_t port) { (void)port; }
void upnp_stop(void) {}
/* (and the game's: the website-stats name switch, profile/profile.c; the desync log's rand() callers, net/rb_state.c) */
int profile_stats_name(void) { return 0; }
void rbs_rand_history(int from, int to, const char *who) { (void)from, (void)to, (void)who; }
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint32_t now_ms(void) { return (uint32_t)GetTickCount64(); }
static void nap(void) { Sleep(1); }
#else
#include <time.h>
#include <unistd.h>
static uint32_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static void nap(void) { usleep(1000); }
#endif

#include <stdint.h>
void net_desync_dump(int32_t step, int host); /* (the game's, net/game_tm2.c: a test dump; none here) */
void net_desync_dump(int32_t step, int host) { (void)step; (void)host; }

enum { PORT = 47100, N = 19 };
static Lobby *lb[N];
static int fails;

static void poll_all(void) { for (int i = 0; i < N; i++) if (lb[i]) lobby_poll(lb[i], now_ms()); }
typedef int (*Cond)(void);
static int wait_for(Cond c, int ms)
{
    uint32_t t0 = now_ms();
    while (now_ms() - t0 < (uint32_t)ms) {
        poll_all();
        if (c()) return 1;
        nap();
    }
    return c();
}
static int machines_want;
static int machines_in(void) /* machines 1..machines_want in, each knowing every other */
{
    for (int i = 1; i <= machines_want; i++) {
        if (!lb[i] || lobby_status(lb[i]) != LOBBY_IN) return 0;
        int n = 0;
        for (int k = 0; k < SES_MAX_NODES; k++) n += lobby_view(lb[i])->m[k].count;
        if (n != machines_want + lobby_view(lb[0])->m[0].count) return 0;
    }
    return 1;
}
static int last_refused(void) { return lb[machines_want + 1] && lobby_status(lb[machines_want + 1]) == LOBBY_REFUSED_FULL; }
static int many_started(void)
{
    for (int i = 1; i <= machines_want; i++)
        if (lobby_view(lb[i])->starts != 1 || memcmp(&lobby_view(lb[i])->start, &lobby_view(lb[0])->start, sizeof(LobbyStart))) return 0;
    return 1;
}
static void check(const char *what, int ok)
{
    printf("%-58s %s\n", what, ok ? "ok" : "FAILED");
    if (!ok) fails++;
}

static int all_in(void)
{
    for (int i = 1; i < 3; i++) if (!lb[i] || lobby_status(lb[i]) != LOBBY_IN) return 0;
    const LobbyView *h = lobby_view(lb[0]);
    return h->m[1].present && h->m[2].present;
}
static int same_lobby(const LobbyView *a, const LobbyView *b)
{
    if (a->settings_len != b->settings_len || memcmp(a->settings, b->settings, (size_t)a->settings_len)) return 0;
    if (strcmp(a->server, b->server)) return 0;
    for (int n = 0; n < SES_MAX_NODES; n++) {
        const LobbyMachine *x = &a->m[n], *y = &b->m[n];
        if (x->present != y->present || x->count != y->count) return 0;
        for (int i = 0; i < x->count; i++)
            if (strcmp(x->p[i].name, y->p[i].name) || x->p[i].car != y->p[i].car || x->p[i].team != y->p[i].team ||
                x->p[i].ready != y->p[i].ready)
                return 0;
    }
    return 1;
}
static int everyone_same(void)
{
    for (int i = 1; i < N; i++) if (lb[i] && lobby_status(lb[i]) == LOBBY_IN && !same_lobby(lobby_view(lb[0]), lobby_view(lb[i]))) return 0;
    return 1;
}
static int choices_in(void)
{
    const LobbyView *h = lobby_view(lb[0]);
    return h->m[1].p[1].car == 5 && h->m[1].p[1].team == 1 && h->m[1].p[1].ready && h->m[2].p[0].car == 7 &&
           h->settings_len == 7 && everyone_same();
}
static int teams_are(int a0, int a1, int b) /* (everywhere, each machine's own view of its own players too) */
{
    for (int i = 0; i < 3; i++) {
        const LobbyView *v = lobby_view(lb[i]);
        if (v->m[1].p[0].team != a0 || v->m[1].p[1].team != a1 || v->m[2].p[0].team != b) return 0;
    }
    return 1;
}
static int scrambled(void) { return teams_are(2, 3, 1); }
static int scrambled_ready(void) { return teams_are(2, 3, 1) && lobby_view(lb[0])->m[1].p[1].ready == 0 && lobby_view(lb[0])->m[2].p[0].car == 9; }
static int scrambled_watch(void) { return teams_are(2, 3, 1) && lobby_view(lb[0])->m[2].spectate; }
static int scrambled_back(void) { return teams_are(2, 3, 1) && !lobby_view(lb[0])->m[2].spectate; }
static int chosen(void) { return teams_are(2, 0, 1); }
static int chat_everywhere(void)
{
    for (int i = 0; i < 3; i++) {
        int sp, k = 0;
        const char *t = NULL;
        while (lobby_chat_lines(lb[i], k, &sp, &t)) k++;
        if (!k || !lobby_chat_lines(lb[i], k - 1, &sp, &t) || strcmp(t, "hello from B") || sp != 2) return 0;
    }
    return 1;
}
static int chat_past_full(void) /* (Tegu's: after 32 lines the newest showed nowhere) */
{
    for (int i = 0; i < 3; i++) {
        int sp, k = lobby_chat_first(lb[i]);
        const char *t = NULL;
        while (lobby_chat_lines(lb[i], k, &sp, &t)) k++;
        if (k < 41 || !lobby_chat_lines(lb[i], k - 1, &sp, &t) || strcmp(t, "line forty")) return 0;
    }
    return 1;
}
static int started_everywhere(void)
{
    for (int i = 0; i < 3; i++) if (lobby_view(lb[i])->starts != 1) return 0;
    for (int i = 1; i < 3; i++) if (memcmp(&lobby_view(lb[i])->start, &lobby_view(lb[0])->start, sizeof(LobbyStart))) return 0;
    return 1;
}
static int third_in(void) { return lb[3] && lobby_status(lb[3]) == LOBBY_IN && lobby_view(lb[0])->m[3].present && everyone_same(); }
static int vote_in(void)
{
    for (int i = 0; i < 3; i++) {
        const LobbyView *v = lobby_view(lb[i == 0 ? 0 : i + 1 < N ? i + 1 : 0]);
        if (v->m[1].p[1].vote != 2 || v->m[1].p[1].vote_round != 1 || v->m[0].p[0].vote != 0) return 0;
    }
    return 1;
}
static int a_gone(void) { return !lobby_view(lb[0])->m[1].present && everyone_same(); }
static int b_kicked(void) { return lobby_status(lb[2]) == LOBBY_KICKED; }
static int b_gone(void) { return !lobby_view(lb[0])->m[2].present; }
static int b_refused(void) { return lobby_status(lb[2]) != LOBBY_CONNECTING; }

/* host migration (lb[0] gone: lb[1] the host, lb[2] a machine, lb[3] joins later) */
static int addrs_known(void)
{
    const LobbyView *v = lobby_view(lb[2]);
    return v->m[1].addr[0] && v->m[1].port && v->m[2].addr[0];
}
static int migrated(void)
{
    return lobby_is_host(lb[1]) && lobby_host_node(lb[1]) == 1 && lobby_host_node(lb[2]) == 1 && lobby_migrated_at(lb[2], NULL) &&
           lobby_status(lb[2]) == LOBBY_IN;
}
static int moved_same(void)
{
    const LobbyView *h = lobby_view(lb[1]);
    return !h->m[0].present && h->m[1].present && h->m[2].present && h->m[2].p[0].car == 5 && same_lobby(h, lobby_view(lb[2]));
}
static int joined_moved(void)
{
    if (!lb[3] || lobby_status(lb[3]) != LOBBY_IN) return 0;
    const LobbyView *h = lobby_view(lb[1]);
    return h->m[lobby_node(lb[3])].present && same_lobby(h, lobby_view(lb[2])) && same_lobby(h, lobby_view(lb[3]));
}
static int chat_moved(void)
{
    for (int i = 1; i < 4; i++) {
        int sp, k = 0;
        const char *t = NULL;
        while (lobby_chat_lines(lb[i], k, &sp, &t)) k++;
        if (!k || !lobby_chat_lines(lb[i], k - 1, &sp, &t) || strcmp(t, "hello new host") || sp != lobby_node(lb[3])) return 0;
    }
    return 1;
}

static int moved_started(void) /* the new host's Start: on every machine, the same, every machine's players numbered */
{
    const LobbyView *h = lobby_view(lb[1]);
    if (h->starts != 1) return 0;
    for (int i = 2; i < 4; i++)
        if (!lb[i] || lobby_view(lb[i])->starts != 1 || memcmp(&lobby_view(lb[i])->start, &h->start, sizeof(LobbyStart))) return 0;
    return h->start.humans == 3 && h->start.first[1] != 0xFF && h->start.first[2] != 0xFF && h->start.first[lobby_node(lb[3])] != 0xFF;
}

/* spectators: their own nodes (17..20), the host's number of them; a full server still takes them; the next host
 * reaches them (it has their addresses, and they go on with it) */
static int spec_got; /* (the last machine's message reached a spectator) */
static void on_spec(void *ctx, int from, const uint8_t *d, int len) { (void)from; if (len >= 2 && d[1] == 77) spec_got |= 1 << *(int *)ctx; }
static int spec_names(void)
{
    for (int i = 0; i < 4; i++) {
        const char *n = lobby_node_name(lb[i], lobby_node(lb[2])), *o = lobby_node_name(lb[i], lobby_node(lb[3]));
        if (!n || !o || strcmp(n, "Watcher A") || strcmp(o, "Watcher B") || lobby_spectators(lb[i]) != 2) return 0;
    }
    return 1;
}
static int spec_in(void) { return lobby_status(lb[2]) == LOBBY_IN && lobby_status(lb[3]) == LOBBY_IN && lobby_status(lb[1]) == LOBBY_IN && spec_names(); }
static int spec_full(void) { return lobby_status(lb[4]) == LOBBY_REFUSED_SPECTATORS; }
static int spec_moved(void)
{
    for (int i = 1; i < 4; i++) if (lobby_status(lb[i]) != LOBBY_IN || lobby_host_node(lb[i]) != lobby_node(lb[1]) || lobby_spectators(lb[i]) != 2) return 0;
    return lobby_is_host(lb[1]);
}
static int spec_both(void) { return spec_got == 3; }
static int spec_alone(void) { return lobby_status(lb[2]) == LOBBY_LOST && lobby_status(lb[3]) == LOBBY_LOST; }
static int busy_in(void) { return lobby_status(lb[1]) == LOBBY_IN && lobby_view(lb[0])->m[lobby_node(lb[1])].count == 1; }
static int busy_out(void)
{
    for (int k = 0; k < SES_MAX_NODES; k++) if (k != lobby_node(lb[0]) && lobby_view(lb[0])->m[k].present) return 0;
    return 1;
}
static int sw_kind(int i, int watch) { return lobby_status(lb[i]) == LOBBY_IN && !lobby_switching(lb[i]) && lobby_spectator(lb[i]) == watch && (lobby_node(lb[i]) >= SES_SPEC_FIRST) == watch; }
static int sw_counts(int players, int watching) /* every machine's lobby the same */
{
    for (int i = 0; i < 4; i++) {
        int n = 0;
        if (!lb[i]) continue;
        for (int k = 0; k < SES_MAX_NODES; k++) n += lobby_view(lb[i])->m[k].count;
        if (n != players || lobby_spectators(lb[i]) != watching) return 0;
    }
    return 1;
}
static int sw_in(void) { return sw_kind(1, 0) && sw_kind(2, 0) && sw_counts(3, 0); }
static int sw_one(void) { return sw_kind(1, 1) && sw_kind(2, 0) && sw_counts(2, 1); }
static int sw_back(void) { return sw_kind(1, 1) && sw_kind(2, 0) && sw_counts(2, 1) && !lobby_switching(lb[2]); }
static int sw_new(void) { return sw_kind(3, 0) && sw_counts(3, 1); }
static int sw_still(void) { return sw_kind(1, 1) && sw_counts(3, 1); }
static int sw_moved(void) { return lobby_is_host(lb[2]) && sw_kind(1, 1) && sw_kind(3, 0) && sw_counts(2, 1); }
static int sw_play(void) { return sw_kind(1, 0) && sw_kind(3, 0) && sw_counts(3, 0); }
static int ow_is(int i, int node_kind) { return sw_kind(i, node_kind) && lobby_is_owner(lb[i]) && lobby_owner(lb[0]) == lobby_node(lb[i]); }
static int ow_first(void) { return ow_is(1, 0) && sw_kind(2, 0) && lobby_decider(lb[2]) == lobby_node(lb[1]); }
static int ow_watch(void) { return ow_is(1, 1) && lobby_owner(lb[2]) == lobby_node(lb[1]); }
static int ow_gone(void) { return lobby_is_owner(lb[2]) && lobby_owner(lb[0]) == lobby_node(lb[2]); }
static void owner_watches(void) /* a dedicated server's host to a spectator's place and back: its host all along */
{
    static const char names[2][1][LOBBY_NAME] = {{"One"}, {"Two"}};
    static const char hosts[1][LOBBY_NAME] = {"Server"};
    lb[0] = lobby_host(PORT + 12, 1, "Dedicated", 1, hosts);
    lobby_set_dedicated(lb[0], 1);
    lobby_set_spec_slots(lb[0], 2);
    lb[1] = lobby_join("127.0.0.1", PORT + 12, 1, 1, names[0]);
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 700;) { poll_all(); nap(); }
    lb[2] = lobby_join("127.0.0.1", PORT + 12, 1, 1, names[1]);
    check("a dedicated server: the first one in is its host", wait_for(ow_first, 5000));
    check("its host to a spectator's slot: its host still", lobby_switch(lb[1], 1) && wait_for(ow_watch, 5000));
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 4000;) { poll_all(); nap(); }
    check("and it stays so", ow_watch());
    check("a player again: its host still", lobby_switch(lb[1], 0) && wait_for(ow_first, 5000));
    check("a spectator once more", lobby_switch(lb[1], 1) && wait_for(ow_watch, 5000));
    lobby_free(lb[1]);
    lb[1] = NULL;
    check("it leaves: the player is the host", wait_for(ow_gone, 8000));
    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
}
static void switching(void) /* a player to a spectator's place and back, in the server all along */
{
    static const char names[3][1][LOBBY_NAME] = {{"One"}, {"Two"}, {"Three"}};
    static const char hosts[1][LOBBY_NAME] = {"Host"};
    lb[0] = lobby_host(PORT + 11, 1, "Switching", 1, hosts);
    lobby_set_spec_slots(lb[0], 1);
    lobby_set_max_players(lb[0], 3);
    for (int i = 1; i < 3; i++) lb[i] = lobby_join("127.0.0.1", PORT + 11, 1, 1, names[i - 1]);
    check("switching: two players in", wait_for(sw_in, 5000));
    check("the host itself cannot", !lobby_switch(lb[0], 1));
    check("a player to a spectator's slot", lobby_switch(lb[1], 1) && wait_for(sw_one, 5000));
    lobby_switch(lb[2], 1);
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 1500;) { poll_all(); nap(); }
    check("no slot left: the other one stays a player", wait_for(sw_back, 5000));
    lb[3] = lobby_join("127.0.0.1", PORT + 11, 1, 1, names[2]);
    check("the player's slot it left goes to someone else", wait_for(sw_new, 5000));
    lobby_switch(lb[1], 0);
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 1500;) { poll_all(); nap(); }
    check("no player's slot free: it stays a spectator", wait_for(sw_still, 5000));
    lobby_free(lb[0]);
    lb[0] = NULL;
    check("the host leaves", wait_for(sw_moved, 8000));
    check("the spectator a player again, with the new host", lobby_switch(lb[1], 0) && wait_for(sw_play, 5000));
    int wrong = 0;
    for (int k = 0; k < 10; k++) {
        wrong += !lobby_switch(lb[1], 1);
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 5000 && !sw_kind(1, 1);) { poll_all(); nap(); }
        wrong += !sw_kind(1, 1) || !lobby_switch(lb[1], 0) || !wait_for(sw_play, 5000);
    }
    check("10 times there and back", !wrong);
    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
}
static void spectators(void)
{
    static const char names[4][1][LOBBY_NAME] = {{"Player"}, {"Watcher A"}, {"Watcher B"}, {"Watcher C"}};
    static const char hosts[1][LOBBY_NAME] = {"Host"};
    static int which[2] = {0, 1};
    lb[0] = lobby_host(PORT + 9, 1, "Watched Server", 1, hosts);
    lobby_set_spec_slots(lb[0], 2);
    lobby_set_max_players(lb[0], 2);
    for (int i = 1; i < 4; i++) {
        lb[i] = lobby_join("127.0.0.1", PORT + 9, 1, 1, names[i - 1]);
        if (i > 1) lobby_set_spectator(lb[i]), lobby_on_spec(lb[i], on_spec, &which[i - 2]);
    }
    check("two spectators in beside two players, their names everywhere", wait_for(spec_in, 5000));
    check("each in a spectators' node", lobby_node(lb[2]) >= SES_SPEC_FIRST && lobby_node(lb[3]) >= SES_SPEC_FIRST);
    lb[4] = lobby_join("127.0.0.1", PORT + 9, 1, 1, names[3]);
    lobby_set_spectator(lb[4]);
    check("a third is refused: the spectators' slots full", wait_for(spec_full, 5000));
    lobby_free(lb[4]);
    lb[4] = NULL;
    int8_t cars[SES_MAX_NODES] = {0};
    lobby_start(lb[0], 5, 1, cars);
    check("a start with them there: two players", lobby_view(lb[0])->start.humans == 2);
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 500;) { poll_all(); nap(); }
    lobby_free(lb[0]);
    lb[0] = NULL;
    check("the host leaves: the other player takes over, the spectators with it", wait_for(spec_moved, 6000));
    uint8_t m[2] = {LOBBY_SPEC, 77};
    for (int i = 2; i < 4; i++) lobby_ext_send(lb[1], lobby_node(lb[i]), m, 2);
    check("the new host's messages reach both", wait_for(spec_both, 4000));
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 6000;) { poll_all(); nap(); } /* (longer than a silent machine's timeout) */
    check("and both are still there later", spec_moved());
    lobby_free(lb[1]);
    lb[1] = NULL;
    check("the last player leaves: no spectator becomes the host", wait_for(spec_alone, 8000));
    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
    /* a server people come to and leave, 20 times: a player never has a spectator's place */
    lb[0] = lobby_host(PORT + 10, 1, "Busy Server", 1, hosts);
    int wrong = 0;
    for (int k = 0; k < 20; k++) {
        lb[1] = lobby_join("127.0.0.1", PORT + 10, 1, 1, names[0]);
        wrong += !wait_for(busy_in, 5000) || lobby_node(lb[1]) >= SES_SPEC_FIRST;
        lobby_free(lb[1]);
        lb[1] = NULL;
        wrong += !wait_for(busy_out, 8000);
    }
    check("20 come in and leave, one after another: each in a player's place", !wrong);
    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
}
static Lobby *pr_join(int i, uint32_t machine, uint8_t profile) /* (profile 0: a guest) */
{
    static const char name[1][LOBBY_NAME] = {"Someone"};
    uint8_t id[8] = {profile, 1, 2, 3, profile};
    static const uint8_t none[8];
    lb[i] = lobby_join("127.0.0.1", PORT + 12, 1, 1, name);
    lobby_set_online_id(lb[i], 0, profile ? id : none);
    lobby_test_machine(lb[i], machine);
    return lb[i];
}
static int pr_who; /* (the one waited for) */
static int pr_in(void) { return lobby_status(lb[pr_who]) == LOBBY_IN && lobby_view(lb[0] ? lb[0] : lb[1])->m[lobby_node(lb[pr_who])].present; }
static int pr_refused(void) { return lobby_status(lb[pr_who]) == LOBBY_REFUSED_PROFILE; }
static int pr_is_in(int i, int ms) { pr_who = i; return wait_for(pr_in, ms); }
static int pr_is_refused(int i, int ms) { pr_who = i; return wait_for(pr_refused, ms); }
static int pr_host(void) { return lobby_is_host(lb[1]); }
static void profiles(void) /* one profile on two devices: one of them plays in a server at a time */
{
    static const char hosts[1][LOBBY_NAME] = {"Host"};
    const uint8_t hid[8] = {9, 1, 2, 3, 9};
    lb[0] = lobby_host(PORT + 12, 1, "Profiles", 1, hosts);
    lobby_set_online_id(lb[0], 0, hid);
    lobby_set_spec_slots(lb[0], 2);
    pr_join(1, 101, 1);
    check("profiles: the first device in", pr_is_in(1, 5000));
    pr_join(2, 102, 1), pr_join(3, 103, 9), pr_join(4, 104, 2), pr_join(5, 105, 0), pr_join(6, 106, 0);
    check("another profile and two guests in", pr_is_in(4, 5000) && pr_is_in(5, 5000) && pr_is_in(6, 5000));
    check("the same profile on a second device refused", pr_is_refused(2, 9000));
    check("the host's own profile too", pr_is_refused(3, 9000));
    check("the first device still in", pr_is_in(1, 100));
    lobby_free(lb[2]), lobby_free(lb[3]);
    lb[3] = NULL;
    pr_join(2, 102, 1);
    lobby_set_spectator(lb[2]);
    check("the second device may watch", pr_is_in(2, 5000) && lobby_node(lb[2]) >= SES_SPEC_FIRST);
    lobby_switch(lb[2], 0);
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 1500;) { poll_all(); nap(); }
    check("but not take a player's place: it watches on", pr_is_in(2, 5000) && lobby_node(lb[2]) >= SES_SPEC_FIRST && !lobby_switching(lb[2]));
    lobby_free(lb[2]);
    /* two at once, neither in yet: one of them */
    pr_join(2, 107, 3), pr_join(3, 108, 3);
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 8000;) { poll_all(); nap(); }
    check("both asking at the same moment: one in, one refused",
          (lobby_status(lb[2]) == LOBBY_IN && lobby_status(lb[3]) == LOBBY_REFUSED_PROFILE) ||
          (lobby_status(lb[3]) == LOBBY_IN && lobby_status(lb[2]) == LOBBY_REFUSED_PROFILE));
    lobby_free(lb[2]), lobby_free(lb[3]);
    lb[2] = lb[3] = NULL;
    /* a crash: the first device silent, its player back at once in a new run of the game */
    Lobby *crashed = lb[4];
    lb[4] = NULL;
    pr_join(7, 109, 2);
    check("a player whose game crashed comes back in", pr_is_in(7, 7000));
    lobby_free(crashed);
    /* the host leaves: the next one keeps the rule */
    lobby_free(lb[0]);
    lb[0] = NULL;
    check("the host leaves: the first device is the host", wait_for(pr_host, 8000));
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 1000;) { poll_all(); nap(); }
    char addr[48];
    snprintf(addr, sizeof addr, "%s", "127.0.0.1");
    static const char name[1][LOBBY_NAME] = {"Someone"};
    const uint8_t two[8] = {2, 1, 2, 3, 2};
    lb[8] = lobby_join(addr, lobby_port(lb[1]), 1, 1, name);
    lobby_set_online_id(lb[8], 0, two);
    lobby_test_machine(lb[8], 110);
    check("the new host refuses a second device too", pr_is_refused(8, 9000));
    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
}
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "profiles")) { /* (this part alone) */
        setvbuf(stdout, NULL, _IONBF, 0);
        profiles();
        printf("%s\n", fails ? "FAILED" : "all passed");
        return fails != 0;
    }
    const char host_names[1][LOBBY_NAME] = {"Host"};
    const char a_names[2][LOBBY_NAME] = {"A1", "A2"};
    setvbuf(stdout, NULL, _IONBF, 0); setvbuf(stderr, NULL, _IONBF, 0); /* (tests: every line out, a crash too) */
    const char b_names[1][LOBBY_NAME] = {"B1"};
    const char c_names[1][LOBBY_NAME] = {"C1"};
    lb[0] = lobby_host(PORT, 1, "Test Server", 1, host_names);
    check("the host's lobby open", lb[0] != NULL);
    if (!lb[0]) return 1;
    lb[1] = lobby_join("127.0.0.1", PORT, 1, 2, a_names);
    lb[2] = lobby_join("127.0.0.1", PORT, 1, 1, b_names);
    check("two machines join (nodes given, the lobby arrives)", wait_for(all_in, 5000));
    check("their node numbers 1 and 2", lobby_node(lb[1]) == 1 && lobby_node(lb[2]) == 2);
    check("everyone's lobby the host's (names, server)", wait_for(everyone_same, 3000) &&
          !strcmp(lobby_view(lb[2])->m[1].p[1].name, "A2") && !strcmp(lobby_view(lb[1])->server, "Test Server"));

    lobby_set_player(lb[1], 1, 5, 1, 1);
    lobby_set_player(lb[2], 0, 7, 0, 0);
    lobby_set_settings(lb[0], "arena=8", 7);
    check("cars, teams, ready and the host's settings everywhere", wait_for(choices_in, 3000));

    /* the host deals the teams again (Scramble): everyone sees them, and a machine's next Ready, car, or Spectate does not
     * bring its old team back (Darkside's report); a team its player chooses does go to the host */
    lobby_set_team(lb[0], 1, 0, 2), lobby_set_team(lb[0], 1, 1, 3), lobby_set_team(lb[0], 2, 0, 1);
    check("the host's new teams on every machine", wait_for(scrambled, 3000));
    lobby_set_player(lb[1], 1, 5, LOBBY_TEAM_KEEP, 0), lobby_set_player(lb[2], 0, 9, LOBBY_TEAM_KEEP, 0);
    check("a new Ready and a new car keep them", wait_for(scrambled_ready, 3000));
    lobby_set_spectate(lb[2], 1);
    check("Spectate on keeps them", wait_for(scrambled_watch, 3000));
    lobby_set_spectate(lb[2], 0);
    check("Spectate off keeps them", wait_for(scrambled_back, 3000));
    lobby_set_player(lb[1], 1, 5, 0, 1);
    check("a team a player chooses reaches everyone", wait_for(chosen, 3000));

    lobby_chat(lb[2], "hello from B");
    check("a chat line reaches every machine", wait_for(chat_everywhere, 3000));
    for (int i = 0; i < 40; i++) lobby_chat(lb[0], i == 39 ? "line forty" : "more"); /* (past the 32 kept) */
    check("chat past the 32 lines kept still reaches every machine", wait_for(chat_past_full, 3000));

    LobbyListing found[8];
    LanSearch *search = lobby_lan_search(1);
    int nf = 0;
    for (uint32_t t0 = now_ms(); now_ms() - t0 < 500;) { poll_all(); nf = lobby_lan_results(search, found, 8); nap(); }
    lobby_lan_search_free(search);
    if (nf != 1 || found[0].players != 4) printf("  (found %d%s%s, players %d, port %u, build %d)\n", nf, nf ? ": " : "", nf ? found[0].name : "",
                                                 nf ? found[0].players : 0, nf ? found[0].port : 0, nf ? found[0].same_build : 0);
    check("the LAN browser finds the server (name, players, port)",
          nf == 1 && !strcmp(found[0].name, "Test Server") && found[0].players == 4 && found[0].port == PORT && found[0].same_build &&
          !strcmp(found[0].host, "Host"));

    lobby_set_max_players(lb[0], 5); /* (host 1, A 2, B 1: room for one more player) */
    lb[3] = lobby_join("127.0.0.1", PORT, 1, 1, c_names);
    check("a third machine joins later and gets the lobby", wait_for(third_in, 5000));

    const int8_t cars[SES_MAX_NODES] = {3, 5, 9, 7, 1};
    lobby_start(lb[0], 1234, 2, cars);
    check("the start reaches everyone, the same", wait_for(started_everywhere, 3000));
    const LobbyStart *s = &lobby_view(lb[1])->start;
    check("the players numbered by machine (host 0, A 1-2, B 3, C 4)",
          s->humans == 5 && s->first[0] == 0 && s->first[1] == 1 && s->first[2] == 3 && s->first[3] == 4 && s->seed == 1234 && s->car[2] == 9);

    {   /* a machine of two players where one fits: refused (full) */
        const char d_names[2][LOBBY_NAME] = {"D1", "D2"};
        Lobby *full = lobby_join("127.0.0.1", PORT, 1, 2, d_names);
        uint32_t t0 = now_ms();
        while (now_ms() - t0 < 3000 && lobby_status(full) == LOBBY_CONNECTING) { poll_all(); lobby_poll(full, now_ms()); nap(); }
        check("a machine whose players do not fit is refused (full)", lobby_status(full) == LOBBY_REFUSED_FULL);
        lobby_free(full);
    }
    lobby_set_vote(lb[1], 1, 1, 2); /* (A's second player votes card 3 of round 1) */
    lobby_set_vote(lb[0], 0, 1, 0);
    check("the votes, a player each, in every lobby", wait_for(vote_in, 3000));

    lobby_free(lb[1]);
    lb[1] = NULL;
    check("a machine that leaves is gone from every lobby", wait_for(a_gone, 6000));

    lobby_ban(lb[0], 2); /* (a kick lets them join again at once since 2026-12-02: a ban keeps them out) */
    check("the host bans a machine: it is told", wait_for(b_kicked, 3000));
    check("and it is gone from the lobby", wait_for(b_gone, 4000));
    lobby_free(lb[2]);
    lb[2] = lobby_join("127.0.0.1", PORT, 1, 1, b_names);
    check("its address cannot join again", wait_for(b_refused, 4000) && lobby_status(lb[2]) == LOBBY_REFUSED_BANNED);

    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }

    /* host migration: the host leaves, the machine there longest carries on as the host; a new machine can join it */
    lb[0] = lobby_host(PORT + 1, 1, "Moving Server", 1, host_names);
    lb[1] = lobby_join("127.0.0.1", PORT + 1, 1, 1, a_names);
    lb[2] = lobby_join("127.0.0.1", PORT + 1, 1, 1, b_names);
    check("host migration: two machines in", wait_for(all_in, 5000) && wait_for(addrs_known, 3000));
    lobby_set_player(lb[2], 0, 5, 1, 1);
    wait_for(everyone_same, 2000);
    lobby_free(lb[0]);
    lb[0] = NULL;
    check("the host leaves: machine 1 takes over (both agree)", wait_for(migrated, 6000));
    check("the new host's lobby reaches the other (old host gone)", wait_for(moved_same, 3000));
    {
        LobbyListing found[8];
        LanSearch *search = lobby_lan_search(1);
        int nf = 0;
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 500;) { poll_all(); nf = lobby_lan_results(search, found, 8); nap(); }
        lobby_lan_search_free(search);
        check("the LAN browser finds the new host's server", nf == 1 && !strcmp(found[0].name, "Moving Server") && found[0].players == 2);
        lb[3] = nf == 1 ? lobby_join("127.0.0.1", found[0].port, 1, 1, c_names) : NULL;
        check("a new machine joins the new host", lb[3] && wait_for(joined_moved, 5000));
        check("and gets a node of its own", lb[3] && lobby_node(lb[3]) != 1 && lobby_node(lb[3]) != 2);
        lobby_chat(lb[3], "hello new host");
        check("its chat reaches the others", wait_for(chat_moved, 3000));
        int8_t cars2[SES_MAX_NODES];
        memset(cars2, 3, sizeof cars2);
        lobby_start(lb[1], 99, 2, cars2);
        check("the new host's Start reaches every machine", wait_for(moved_started, 3000));
    }

    for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }

    /* the master server (tools/master: TM2PC_TEST_MASTER=host:port, one running): listed, found, joined through it */
    const char *ms = getenv("TM2PC_TEST_MASTER");
    if (ms) {
        lb[0] = lobby_host(PORT + 2, 1, "Internet Server", 1, host_names);
        lobby_set_masters(lb[0], ms);
        LobbyListing li;
        memset(&li, 0, sizeof li);
        snprintf(li.name, sizeof li.name, "Internet Server");
        snprintf(li.host, sizeof li.host, "Host");
        lobby_set_listing(lb[0], &li);
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 500;) { poll_all(); nap(); } /* (its listing to the master) */
        LobbyListing found[8];
        LanSearch *search = lobby_master_search(ms, 1);
        int nf = 0;
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 600;) { poll_all(); nf = lobby_lan_results(search, found, 8); nap(); }
        lobby_lan_search_free(search);
        check("the masters list the server once (its name, its public port)",
              nf == 1 && !strcmp(found[0].name, "Internet Server") && found[0].port == PORT + 2 && found[0].same_build);
        lb[1] = nf == 1 ? lobby_join(found[0].addr, found[0].port, 1, 1, a_names) : NULL;
        if (lb[1]) lobby_set_masters(lb[1], ms);
        lb[2] = nf == 1 ? lobby_join(found[0].addr, found[0].port, 1, 1, b_names) : NULL;
        if (lb[2]) lobby_set_masters(lb[2], ms);
        check("two machines join through it", lb[1] && lb[2] && wait_for(all_in, 5000));
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 5000;) { poll_all(); nap(); } /* (keep-alives, introductions) */
        { /* the browser's details: the players there and the host's continent, through the master (v1.0.20) */
            LanSearch *again = lobby_master_search(ms, 1);
            int n2 = 0;
            for (uint32_t t0 = now_ms(); now_ms() - t0 < 600;) { poll_all(); n2 = lobby_lan_results(again, found, 8); nap(); }
            lobby_lan_search_free(again);
            int names = 0;
            for (const char *q = n2 == 1 ? found[0].who : ""; *q; q++) names += *q == ',';
            printf("(the listing's players: \"%s\", region \"%s\")\n", n2 == 1 ? found[0].who : "", n2 == 1 ? found[0].region : "");
            check("the master's listing names the players there and the host's continent",
                  n2 == 1 && found[0].who[0] && names + 1 == found[0].players && !strcmp(found[0].region, "NA"));
        }
        lobby_free(lb[0]);
        lb[0] = NULL;
        check("the host leaves: machine 1 takes over (internet)", wait_for(migrated, 6000));
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 4500;) { poll_all(); nap(); } /* (its first listing) */
        LanSearch *s2 = lobby_master_search(ms, 1);
        nf = 0;
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 600;) { poll_all(); nf = lobby_lan_results(s2, found, 8); nap(); }
        lobby_lan_search_free(s2);
        int listed_new = 0;
        for (int i = 0; i < nf; i++) listed_new |= found[i].port == lobby_port(lb[1]);
        check("the new host is listed by the master", listed_new);
        for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
    }
    spectators();
    switching();
    owner_watches();
    profiles();
    /* a dedicated server: 16 players' machines and the server, which has no player; a player's server: 16 machines */
    for (int ded = 1; ded >= 0; ded--) {
        lb[0] = lobby_host((uint16_t)(PORT + 5 + ded), 1, "Full Server", 1, host_names);
        if (ded) lobby_set_dedicated(lb[0], 1);
        machines_want = ded ? 16 : 15;
        for (int i = 1; i <= machines_want; i++) lb[i] = lobby_join("127.0.0.1", (uint16_t)(PORT + 5 + ded), 1, 1, a_names);
        check(ded ? "a dedicated server: 16 machines in" : "a player's server: 15 machines in with the host", wait_for(machines_in, 8000));
        lb[machines_want + 1] = lobby_join("127.0.0.1", (uint16_t)(PORT + 5 + ded), 1, 1, b_names);
        check("one more is refused: full", wait_for(last_refused, 5000));
        int8_t cars[SES_MAX_NODES] = {0};
        lobby_start(lb[0], 5, 1, cars);
        check("its Start reaches every machine: 16 players", wait_for(many_started, 5000) && lobby_view(lb[0])->start.humans == 16);
        check("the server is one of them only if it plays", (lobby_view(lb[0])->start.first[0] == 0xFF) == ded);
        for (int i = 0; i < N; i++) { lobby_free(lb[i]); lb[i] = NULL; }
    }
    printf(fails ? "%d checks failed\n" : "all checks passed\n", fails);
    return fails ? 1 : 0;
}
