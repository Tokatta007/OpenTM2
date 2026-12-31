/* A server's lobby: the handshake, the lobby's session and its messages (lobby.h). */
#include "lobby.h"
#include "net_udp.h"
#include "upnp.h"
#include "master.h"
#include "friends.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#include <unistd.h>
#undef L_SET /* BSD's <unistd.h> (macOS) names lseek's SEEK_SET so; the lobby's message L_SET below */
#endif

enum { CH_HELLO = 0x48, CH_LOBBY = 0x4C, CH_MATCH = 0x4D }; /* the first byte of a packet: 'H', 'L', 'M' */
enum { HELLO = 1, WELCOME = 2, REFUSED = 3 };                 /* the handshake */
enum { RELAY_AFTER_MS = 3000 }; /* a joining machine unanswered this long: through the relay */
enum { L_INFO = 1, L_SET = 2, L_STATE = 3, L_START = 4, L_VOTE = 5, L_TABLE = 6, L_REJOIN = 7, L_PINGS = 8, L_SKIN = 9,
       L_BACK = 10, L_BACK_STATE = 11, L_OWNER = 12, L_PAINT = 13 }; /* (L_BACK: a machine's vote to go back to the lobby; L_BACK_STATE: the host's tally) */     /* the lobby's messages (ses_app_send) */
enum { HELLO_EVERY_MS = 500, HELLO_GIVE_UP_MS = 10000, PENDING_MS = 10000, STATE_EVERY_MS = 100, BANNED_MAX = 16, PINGS_EVERY_MS = 2000 };
static const uint8_t MAGIC[4] = {'T', 'M', '2', 'L'};
enum { PLAYER_BYTES = LOBBY_NAME + 5 + 128 + 8 + 1 + 2 + 1 + 1 }; /* (the skin's high byte: 256 mods a server; the car's color last) */

struct Lobby {
    struct { /* the vote to go back to the lobby (a match on): the host's tally, every machine's copy (lobby_back_progress) */
        uint8_t round, caller, yes, no, needed, state; /* state: LOBBY_BACK_* */
        uint8_t total, secs;                    /* the machines that may vote; the seconds left (the host's, sent) */
        uint8_t vote[SES_MAX_NODES];            /* (host) each machine's: 0 none, 1 yes, 2 no */
        uint32_t at, ended;                     /* (host) its start; its end (the result shown a while) */
        uint8_t mine_round;                     /* (each machine) the round this machine voted in */
    } back;
    SesVoiceFn voice;                           /* the voices as they come (voice_io.c) */
    void *voice_ctx;
    uint32_t pending_id[SES_MAX_NODES];         /* (host) the number each machine given a node said in its hello */
    uint8_t pending_oid[SES_MAX_NODES][8];      /* (host) and its player 1's online id */
    uint32_t test_machine;                      /* (tests) another number than this run's */
    uint32_t twice_ms;                          /* (a machine) refused as its profile is here already: since when (0: not) */
    int rejoin;                                 /* (a machine) its start: a match on, to come back into */
    char master[MASTERS_MAX][48];               /* the master servers (an internet server's): their addresses, ports */
    uint16_t master_port[MASTERS_MAX];
    int masters;
    uint32_t master_ms;                         /* the last REGISTER / KEEP */
    struct { int target, yes, needed, state; uint32_t at; } kick; /* the last kick vote's progress (at: when; 0 none) */
    int host, node, status;
    int loopback;                               /* this PC only (the LAN socket too, once this machine hosts) */
    int host_node;                              /* the host's node (0 until a host leaves and another takes over) */
    uint32_t migrated_ms;                       /* when another machine took over as the host (0: never) */
    int handover;                               /* (host) the server handed to machine handover - 1 (0: none) */
    uint32_t handover_ms;
    NetUdp *udp;
    Session *ses;
    LobbyView view;
    int count;                                  /* this machine's players */
    int spectate;                               /* which of this machine's players only watch (bit i; lobby_set_spectate) */
    int assist;                                 /* this machine's High Ping Assist on (lobby_set_assist) */
    LobbyPlayer mine[LOBBY_LOCAL_MAX];
    uint32_t hello_ms, hello_first_ms;          /* (a machine) the handshake's tries */
    uint32_t pending_ms[SES_MAX_NODES];         /* (host) nodes given out, not in the session yet */
    int last_node;                              /* (host) the node given out last: the next after it (join order) */
    int was_present[SES_MAX_NODES];
    int dirty;                                  /* (host) the lobby changed: everyone gets it */
    uint32_t sent_ms;
    uint32_t pings_ms;                          /* (host) the pings sent then (every PINGS_EVERY_MS) */
    struct { char addr[48]; uint32_t machine, until; uint8_t ids[LOBBY_LOCAL_MAX][8]; int nids; } ban[BANNED_MAX];
    int ban_n;                                  /* (host) banned: kept from the server 3 hours (its address, its machine's
                                                 * number, its players' online ids), while this server runs (the user's
                                                 * 2026-12-02); a kick keeps no one out */
    struct { int speaker; char text[SES_CHAT_MAX + 1]; } chat[LOBBY_CHAT_LINES];
    int chat_n, chat_total; /* (chat_total: every line ever, the kept ones its last chat_n) */
    void (*match)(void *ctx, int from, const uint8_t *data, int len, uint32_t now_ms);
    void *match_ctx;
    uint32_t now;
    NetUdp *lan;                                /* (host) the LAN browser's questions */
    int max_players;                            /* (host) the players' room */
    LobbyListing listing;
    char password[LOBBY_PASSWORD];              /* a private server's (lobby_set_password) */
    void (*ext)(void *ctx, int from, const uint8_t *data, int len); /* (net/lobby_mods.c) */
    void *ext_ctx;
    void (*spec)(void *ctx, int from, const uint8_t *data, int len); /* (net/spectate.c) */
    void *spec_ctx;
    int pool;                                   /* (host) a dedicated server of the shared pool (lobby_set_pool) */
    int (*claims)(const char *addr);            /* (host, a pool's) that address already hosts another dedicated server */
    int dedicated;                              /* (host) a dedicated server: an owner chosen (lobby_set_dedicated) */
    int spectator;                              /* this machine only watches (lobby_set_spectator) */
    int switching;                              /* (lobby_switch) 1 asking for the other kind of place, 2 for its old kind again */
    uint8_t wrong_kind[SES_MAX_NODES];          /* (host) hellos for the other kind from a machine still in: its goodbye lost */
    uint32_t joined_ms[SES_MAX_NODES];          /* (host) when each machine came in (the owner: there longest) */
    uint32_t own_left_ms, own_left_id;          /* (host) the owner's machine gone, when (0: there) and its number: it may be
                                                 * on its way to the other kind of place (lobby_switch) */
    int own_len;                                /* (host) the owner's last settings not taken yet; (the owner) the
                                                 * host's reply (0: none) */
    uint8_t own_settings[LOBBY_OWN_MAX];
    int own_starts;                             /* (host) the owner's Starts not taken yet */
    int own_scrambles;                          /* (host) the owner's Scramble teams not taken yet */
    uint8_t own_pick[LOBBY_PICK_BYTES], own_picked; /* (host) the owner's last choice between levels, not taken yet */
};
static uint16_t lan_port(void) { return getenv("TM2PC_NET_LAN_PORT") ? (uint16_t)atoi(getenv("TM2PC_NET_LAN_PORT")) : UDP_LAN_PORT; }
static const uint8_t ASK[4] = {'T', 'M', '2', 'Q'}, ANSWER[4] = {'T', 'M', '2', 'A'};
enum { LISTING_BYTES = 4 + 4 + 32 + 24 + 32 + 2 + 6, LISTING_MODS = LISTING_BYTES + 1 + 48, /* (the mods after the rest:
                                     * the masters keep 160 bytes of a listing as they are, tools/master/master.c) */
       LISTING_LOCKED = LISTING_MODS + 1, /* (then whether it needs a password: no master change) */
       LISTING_REGION = LISTING_LOCKED + 2, /* (the host's continent, 2 letters: still within the 160) */
       LISTING_WHO = LISTING_REGION + 240, /* (the players there: past the 160 an older master keeps, so it drops them
                                            * and its browsers show none; tools/master/master.c keeps LISTING_MAX) */
       LISTING_RANKED = LISTING_WHO + 1, /* (v1.1.0: Ranked or Unranked; within the masters' 400) */
       LISTING_POOL = LISTING_RANKED + 1, /* (a pool's dedicated server: within the masters' 400, so they need no change) */
       LISTING_SPEC = LISTING_POOL + 2, /* (the spectators there, their slots: the masters' 400 full) */
       LISTING_FULL = LISTING_SPEC };
typedef char listing_fits_masters[LISTING_REGION <= 160 && LISTING_FULL <= 400 ? 1 : -1];

/* ---- the build ---- */
/* Which builds play each other: the simulation id, made at build time from the game's executable, the recompiler and
 * the port's source (tools/recomp/sim_id.py), not from this executable's bytes. The same game built for Windows, macOS
 * or Linux has the same id: their simulations are equal frame for frame (tools/test/xos_state.py). Any change to the
 * source, even a local one, changes it, as a rebuilt executable did. */
#include "sim_id.h"
uint32_t lobby_build_id(void) { return TM2PC_SIM_ID; }

/* ---- the channels on the socket ---- */
static int test_cut; /* tests (net/game_tm2.c, TM2PC_NET_TEST_CUT): this machine's packets, both ways, all lost */
void lobby_test_cut(int on) { test_cut = on; }
static uint32_t ms_now(void);
static uint32_t flick_t0; /* tests (TM2PC_NET_TEST_FLICKER): from then the packets lost 1.5 s, through 1.5 s, 4 times */
void lobby_test_flicker(void) { if (!flick_t0) flick_t0 = ms_now() | 1; }
static int cut_now(void)
{
    if (test_cut) return 1;
    if (!flick_t0) return 0;
    uint32_t e = ms_now() - flick_t0;
    return e < 12000 && (e / 1500) % 2 == 0;
}
static void send_ch(Lobby *l, int ch, int to, const void *data, int len)
{
    if (cut_now()) return;
    uint8_t buf[2600];
    if (len + 1 > (int)sizeof buf) return;
    buf[0] = (uint8_t)ch;
    memcpy(buf + 1, data, (size_t)len);
    udp_send(l->udp, to, buf, len + 1);
}
/* tests: TM2PC_NET_LOBBY_LAG_MS=N,J,P: the lobby's packets (the spectators' too) N to N + J ms late, P % of them lost */
static struct { uint32_t at; int to, len; uint8_t d[1600]; } late[256];
static int late_lag = -1, late_jit, late_loss;
static int late_put(Lobby *l, int to, const void *data, int len) /* 1: taken (or lost) */
{
    if (late_lag < 0) {
        const char *e = getenv("TM2PC_NET_LOBBY_LAG_MS");
        late_lag = 0;
        if (e) sscanf(e, "%d,%d,%d", &late_lag, &late_jit, &late_loss);
    }
    if (!late_lag || len > (int)sizeof late[0].d) return 0;
    if (rand() % 100 < late_loss) return 1;
    for (int i = 0; i < 256; i++) if (!late[i].len) {
        late[i].at = l->now + (uint32_t)late_lag + (uint32_t)(late_jit ? rand() % late_jit : 0);
        late[i].to = to, late[i].len = len;
        memcpy(late[i].d, data, (size_t)len);
        return 1;
    }
    return 1;
}
static void lobby_send(void *ctx, int to, const void *data, int len) { if (!late_put(ctx, to, data, len)) send_ch(ctx, CH_LOBBY, to, data, len); }
static void late_go(Lobby *l) { for (int i = 0; late_lag > 0 && i < 256; i++) if (late[i].len && (int32_t)(l->now - late[i].at) >= 0) { send_ch(l, CH_LOBBY, late[i].to, late[i].d, late[i].len); late[i].len = 0; } }
static void match_send(void *ctx, int to, const void *data, int len) { send_ch(ctx, CH_MATCH, to, data, len); }
NetTransport lobby_match_transport(Lobby *l) { NetTransport t = {l, match_send}; return t; }
void lobby_on_match(Lobby *l, void (*fn)(void *, int, const uint8_t *, int, uint32_t), void *ctx) { l->match = fn; l->match_ctx = ctx; }

/* ---- the lobby's messages ---- */
static uint8_t *put_player(uint8_t *w, const LobbyPlayer *p)
{
    memcpy(w, p->name, LOBBY_NAME);
    w[LOBBY_NAME] = (uint8_t)p->car;
    w[LOBBY_NAME + 1] = (uint8_t)p->team;
    w[LOBBY_NAME + 2] = p->ready;
    w[LOBBY_NAME + 3] = (uint8_t)p->vote;
    w[LOBBY_NAME + 4] = p->vote_round;
    memcpy(w + LOBBY_NAME + 5, p->table, 128);
    memcpy(w + LOBBY_NAME + 5 + 128, p->online_id, 8);
    w[LOBBY_NAME + 5 + 128 + 8] = (uint8_t)p->skin;
    w[LOBBY_NAME + 5 + 128 + 9] = (uint8_t)p->picture;
    w[LOBBY_NAME + 5 + 128 + 10] = (uint8_t)((uint16_t)p->picture >> 8);
    w[LOBBY_NAME + 5 + 128 + 11] = (uint8_t)((uint16_t)p->skin >> 8);
    w[LOBBY_NAME + 5 + 128 + 12] = (uint8_t)p->paint;
    return w + PLAYER_BYTES;
}
static int banned_id(const Lobby *l, const uint8_t id[8]); /* (below, with the hello) */
static const uint8_t *get_player(const uint8_t *r, LobbyPlayer *p)
{
    memcpy(p->name, r, LOBBY_NAME);
    p->name[LOBBY_NAME - 1] = 0;
    p->car = (int8_t)r[LOBBY_NAME];
    p->team = (int8_t)r[LOBBY_NAME + 1];
    p->ready = r[LOBBY_NAME + 2] != 0;
    p->vote = (int8_t)r[LOBBY_NAME + 3];
    p->vote_round = r[LOBBY_NAME + 4];
    memcpy(p->table, r + LOBBY_NAME + 5, 128);
    memcpy(p->online_id, r + LOBBY_NAME + 5 + 128, 8);
    p->skin = (int16_t)(r[LOBBY_NAME + 5 + 128 + 8] | r[LOBBY_NAME + 5 + 128 + 11] << 8);
    p->paint = (int8_t)r[LOBBY_NAME + 5 + 128 + 12];
    p->picture = (int16_t)(r[LOBBY_NAME + 5 + 128 + 9] | r[LOBBY_NAME + 5 + 128 + 10] << 8);
    return r + PLAYER_BYTES;
}
static uint8_t *put32(uint8_t *w, uint32_t v) { w[0] = (uint8_t)v; w[1] = (uint8_t)(v >> 8); w[2] = (uint8_t)(v >> 16); w[3] = (uint8_t)(v >> 24); return w + 4; }
static uint32_t get32(const uint8_t **r) { const uint8_t *p = *r; *r += 4; return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void master_punch(Lobby *l, const char *addr, uint16_t port); /* (below) */
static void master_send(Lobby *l, const uint8_t *m, int len);         /* (below) */
static void get_where(const uint8_t *r, LobbyMachine *mc); /* (below) */
static void send_state(Lobby *l) /* (host) the whole lobby to every machine */
{
    static uint8_t m[SES_APP_MAX];
    uint8_t *w = m;
    l->view.seq++;
    *w++ = L_STATE;
    w = put32(w, l->view.seq);
    memcpy(w, l->view.server, sizeof l->view.server);
    w += sizeof l->view.server;
    w = put32(w, (uint32_t)l->view.settings_len);
    memcpy(w, l->view.settings, (size_t)l->view.settings_len);
    w += l->view.settings_len;
    for (int n = 0; n < SES_MAX_NODES; n++) {
        const LobbyMachine *mc = &l->view.m[n];
        *w++ = mc->present;
        *w++ = mc->count;
        for (int i = 0; i < mc->count; i++) w = put_player(w, &mc->p[i]);
        memcpy(w, mc->addr, 16);
        w += 16;
        *w++ = (uint8_t)mc->port;
        *w++ = (uint8_t)(mc->port >> 8);
        w = put32(w, mc->id);
        for (int i = 0; i < 2; i++) *w++ = (uint8_t)mc->region[i];
        for (int i = 0; i < 3; i++) *w++ = (uint8_t)mc->plat[i];
        *w++ = mc->spectate;
        *w++ = mc->assist;
        if (n < SES_SPEC_FIRST) continue;
        memcpy(w, mc->spec, LOBBY_NAME);
        memcpy(w + LOBBY_NAME, mc->spec_id, 8);
        w += LOBBY_NAME + 8;
    }
    *w++ = l->view.match_on;
    *w++ = (uint8_t)(l->view.owner + 1);
    *w++ = l->view.spec_slots;
    for (int n = 0; n < SES_MAX_NODES; n++)
        if (n != l->node && l->view.m[n].present) ses_app_send(l->ses, n, m, (int)(w - m));
    l->dirty = 0;
    l->sent_ms = l->now;
}
static void got_state(Lobby *l, const uint8_t *r, int len) /* (a machine) the host's lobby */
{
    const uint8_t *end = r + len;
    if (len < 4 + 32 + 4) return;
    LobbyView v = l->view; /* (starts kept) */
    v.seq = get32(&r);
    memcpy(v.server, r, sizeof v.server);
    v.server[sizeof v.server - 1] = 0;
    r += sizeof v.server;
    v.settings_len = (int)get32(&r);
    if (v.settings_len < 0 || v.settings_len > LOBBY_SETTINGS_MAX || end - r < v.settings_len) return;
    memcpy(v.settings, r, (size_t)v.settings_len);
    r += v.settings_len;
    for (int n = 0; n < SES_MAX_NODES; n++) {
        if (end - r < 2) return;
        LobbyMachine *mc = &v.m[n];
        uint16_t ping = mc->ping; /* (the pings come on their own: kept) */
        memset(mc, 0, sizeof *mc);
        mc->ping = ping;
        mc->present = *r++;
        mc->count = *r++;
        if (mc->count > LOBBY_LOCAL_MAX || end - r < mc->count * PLAYER_BYTES + 29) return;
        for (int i = 0; i < mc->count; i++) r = get_player(r, &mc->p[i]);
        memcpy(mc->addr, r, 16);
        mc->addr[15] = 0;
        r += 16;
        mc->port = (uint16_t)(r[0] | r[1] << 8);
        r += 2;
        mc->id = get32(&r);
        get_where(r, mc);
        r += 5;
        mc->spectate = *r++;
        mc->assist = *r++;
        if (n < SES_SPEC_FIRST) continue;
        if (end - r < LOBBY_NAME + 8) return;
        memcpy(mc->spec, r, LOBBY_NAME);
        mc->spec[LOBBY_NAME - 1] = 0;
        memcpy(mc->spec_id, r + LOBBY_NAME, 8);
        r += LOBBY_NAME + 8;
    }
    v.match_on = end - r >= 1 ? *r++ : 0;
    v.owner = end - r >= 1 ? (int8_t)(*r++ - 1) : -1;
    v.spec_slots = end - r >= 1 ? *r++ : 0;
    if (v.owner != l->view.owner && getenv("TM2PC_NET_DEBUG")) fprintf(stderr, "lobby: the owner: machine %d\n", v.owner);
    if (getenv("TM2PC_NET_DEBUG") && v.match_on != l->view.match_on) fprintf(stderr, "lobby: the host in a match: %d (%d bytes left)\n", v.match_on, (int)(end - r));
    for (int n = 0; n < SES_MAX_NODES; n++) { /* (a place given up, or another machine's now: not the old address) */
        const LobbyMachine *was = &l->view.m[n], *is = &v.m[n];
        if (n != l->node && n != l->host_node && udp_node_known(l->udp, n) &&
            (!is->present || (was->addr[0] && is->addr[0] && (strcmp(was->addr, is->addr) || was->port != is->port)))) udp_forget_node(l->udp, n);
    }
    for (int n = 0; n < SES_MAX_NODES; n++) /* (every other machine's address: any may become the host; a spectator never does,
                                              * but the next host must reach it) */
        if (n != l->node && n != l->host_node && (n < SES_SPEC_FIRST || l->node < SES_SPEC_FIRST) && v.m[n].present && v.m[n].addr[0] && !udp_node_known(l->udp, n)) {
            udp_set_node(l->udp, n, v.m[n].addr, v.m[n].port);
            master_punch(l, v.m[n].addr, v.m[n].port);
        }
    l->view = v;
    if (l->status == LOBBY_CONNECTING) l->status = LOBBY_IN;
}
/* ---- where a machine plays from: a continent, never more (the lobby cards, the user's 2026-11-25) ----
 * The country of Windows' region setting (GetUserGeoID: what the player chose, no network lookup), as its continent. */
static const char *const continents[6][2] = {
    {"NA", "US CA MX GT BZ SV HN NI CR PA CU JM HT DO BS BB TT AG DM GD KN LC VC PR VI VG AI MS KY TC BM GL PM AW CW SX BQ "
           "MQ GP BL MF UM"},
    {"SA", "BR AR CL PE CO VE EC BO PY UY GY SR GF FK GS"},
    {"EU", "GB IE FR DE NL BE LU CH AT IT ES PT AD MC SM VA MT DK NO SE FI IS FO AX PL CZ SK HU SI HR BA RS ME MK AL GR BG "
           "RO MD UA BY LT LV EE RU XK LI GI GG JE IM SJ"},
    {"AF", "EG LY TN DZ MA EH SD SS ET ER DJ SO KE UG TZ RW BI CD CG CF CM TD NE NG BJ TG GH CI LR SL GN GW SN GM ML BF MR "
           "CV ST GQ GA AO ZM ZW MW MZ MG MU SC KM YT RE NA BW ZA LS SZ SH IO"},
    {"AS", "CN JP KR KP TW HK MO MN IN PK BD LK NP BT MV AF IR IQ SY LB JO IL PS SA YE OM AE QA BH KW TR CY GE AM AZ KZ UZ "
           "TM KG TJ TH VN LA KH MM MY SG ID PH BN TL"},
    {"OC", "AU NZ PG FJ SB VU NC PF WS TO TV KI NR MH FM PW CK NU TK WF AS GU MP NF PN CC CX HM"},
};
const char *lobby_region(void)
{
    static char got[3];
    static int done;
    if (done) return got;
    done = 1;
    const char *test = getenv("TM2PC_TEST_REGION"); /* tests: a country's 2 letters */
    char iso[8] = "";
#ifdef _WIN32
    if (test) snprintf(iso, sizeof iso, "%s", test);
    else {
        GEOID g = GetUserGeoID(GEOCLASS_NATION);
        if (g != GEOID_NOT_AVAILABLE) GetGeoInfoA(g, GEO_ISO2, iso, (int)sizeof iso, 0);
    }
#else
    if (test) snprintf(iso, sizeof iso, "%s", test);
#endif
    if (strlen(iso) != 2) return got;
    for (int c = 0; c < 6; c++)
        for (const char *s = continents[c][1]; *s; s += s[2] ? 3 : 2)
            if (s[0] == iso[0] && s[1] == iso[1]) { memcpy(got, continents[c][0], 3); return got; }
    return got;
}
/* WIN, MAC, LNX (the user's 2026-12-09; before, every system "PC", which an older version still sends), AND (an Android
 * phone or tablet: Hura's port, the user's 2026-12-28; its compiler says Linux too, so asked first) */
const char *lobby_platform(void)
{
#if defined(__APPLE__)
    return "MAC";
#elif defined(__ANDROID__)
    return "AND";
#elif defined(__linux__)
    return "LNX";
#else
    return "WIN";
#endif
}
static uint8_t *put_where(uint8_t *w) /* (2 bytes the continent, 3 the platform) */
{
    const char *rg = lobby_region(), *pl = lobby_platform();
    for (int i = 0; i < 2; i++) *w++ = (uint8_t)rg[i < (int)strlen(rg) ? i : 2];
    for (int i = 0; i < 3; i++) *w++ = (uint8_t)(i < (int)strlen(pl) ? pl[i] : 0);
    return w;
}
static void get_where(const uint8_t *r, LobbyMachine *mc)
{
    for (int i = 0; i < 2; i++) mc->region[i] = (r[i] >= 'A' && r[i] <= 'Z') ? (char)r[i] : 0;
    mc->region[2] = 0;
    if (!mc->region[0] || !mc->region[1]) mc->region[0] = 0;
    for (int i = 0; i < 3; i++) mc->plat[i] = (r[2 + i] >= 'A' && r[2 + i] <= 'Z') ? (char)r[2 + i] : 0;
    mc->plat[3] = 0;
}
static void send_info(Lobby *l) /* (a machine) its players, once in */
{
    uint8_t m[2 + LOBBY_LOCAL_MAX * PLAYER_BYTES + 7 + LOBBY_NAME + 8], *w = m;
    *w++ = L_INFO;
    *w++ = (uint8_t)(l->spectator ? 0 : l->count);
    for (int i = 0; i < l->count && !l->spectator; i++) w = put_player(w, &l->mine[i]);
    w = put_where(w); /* (where it plays from) */
    *w++ = (uint8_t)l->spectate; /* (which of its players only watch) */
    *w++ = (uint8_t)l->assist; /* (High Ping Assist on: its ping blue in the lobby) */
    if (l->spectator) { /* (its name; no players of its own) */
        memcpy(w, l->mine[0].name, LOBBY_NAME);
        memcpy(w + LOBBY_NAME, l->mine[0].online_id, 8);
        w += LOBBY_NAME + 8;
    }
    ses_app_send(l->ses, l->host_node, m, (int)(w - m));
}
/* ---- the vote to go back to the lobby (a match on; the user's 2026-11-25) ----
 * Any machine calls it (its players' vote: yes); every other machine yes or no; more than half the match's machines
 * yes: passed (the host's game ends the match at one step on every machine: net/game_tm2.c); half or more no, or 30 s:
 * failed. The result shown a few seconds, then none. One vote a machine (as the kick vote's). */
enum { BACK_SECS = 30, BACK_SHOWN_MS = 3000 };
static void back_send(Lobby *l)
{
    uint8_t m[9] = {L_BACK_STATE, l->back.round, l->back.caller, l->back.yes, l->back.no, l->back.needed, l->back.state,
                    l->back.total, l->back.secs};
    for (int n = 0; n < SES_MAX_NODES; n++)
        if (n != l->node && l->view.m[n].present) ses_app_send(l->ses, n, m, (int)sizeof m);
}
static void back_tally(Lobby *l)
{
    int total = 0, yes = 0, no = 0;
    for (int n = 0; n < SES_MAX_NODES; n++) {
        if (!l->view.m[n].present || !l->view.m[n].count) continue;
        total++;
        yes += l->back.vote[n] == 1, no += l->back.vote[n] == 2;
    }
    l->back.yes = (uint8_t)yes, l->back.no = (uint8_t)no, l->back.needed = (uint8_t)(total / 2 + 1), l->back.total = (uint8_t)total;
    uint32_t gone = l->now - l->back.at;
    l->back.secs = (uint8_t)(gone >= BACK_SECS * 1000u ? 0 : (BACK_SECS * 1000u - gone + 999) / 1000);
    if (l->back.state == LOBBY_BACK_RUNNING) {
        if (yes >= l->back.needed) l->back.state = LOBBY_BACK_PASSED;
        else if (no * 2 >= total || l->now - l->back.at >= BACK_SECS * 1000u) l->back.state = LOBBY_BACK_FAILED;
        if (l->back.state != LOBBY_BACK_RUNNING) {
            l->back.ended = l->now ? l->now : 1;
            fprintf(stderr, "lobby: the vote to go back to the lobby %s (%d yes, %d no of %d)\n",
                    l->back.state == LOBBY_BACK_PASSED ? "passed" : "failed", yes, no, total);
        }
    }
    back_send(l);
}
static void back_take(Lobby *l, int node, int round, int choice) /* (host) a machine's call or vote */
{
    if (node < 0 || node >= SES_MAX_NODES || (choice != 1 && choice != 2)) return;
    if (l->back.state != LOBBY_BACK_RUNNING) { /* (none running: a yes calls one) */
        if (choice != 1 || (l->back.state != LOBBY_BACK_NONE && l->back.state != LOBBY_BACK_FAILED)) return;
        memset(l->back.vote, 0, sizeof l->back.vote);
        l->back.round++;
        if (!l->back.round) l->back.round = 1;
        l->back.caller = (uint8_t)node;
        l->back.state = LOBBY_BACK_RUNNING;
        l->back.at = l->now ? l->now : 1;
        fprintf(stderr, "lobby: machine %d called a vote to go back to the lobby\n", node);
    } else if (round != l->back.round || l->back.vote[node]) return; /* (another round's, or voted already) */
    l->back.vote[node] = (uint8_t)choice;
    back_tally(l);
}
void lobby_back_vote(Lobby *l, int yes)
{
    if (!l || l->node < 0) return;
    int round = l->back.state == LOBBY_BACK_RUNNING ? l->back.round : 0;
    l->back.mine_round = l->back.state == LOBBY_BACK_RUNNING ? l->back.round : 0; /* (a call: the caller's, below) */
    if (l->host) back_take(l, l->node, round, yes ? 1 : 2);
    else {
        uint8_t m[3] = {L_BACK, (uint8_t)round, (uint8_t)(yes ? 1 : 2)};
        ses_app_send(l->ses, l->host_node, m, (int)sizeof m);
    }
}
int lobby_back_counts(const Lobby *l, int *total, int *secs)
{
    if (!l || l->back.state == LOBBY_BACK_NONE) return 0;
    if (total) *total = l->back.total;
    if (secs) *secs = l->back.secs;
    return 1;
}
int lobby_back_progress(const Lobby *l, int *caller, int *yes, int *no, int *needed, int *mine)
{
    if (!l || l->back.state == LOBBY_BACK_NONE) return LOBBY_BACK_NONE;
    if (caller) *caller = l->back.caller;
    if (yes) *yes = l->back.yes;
    if (no) *no = l->back.no;
    if (needed) *needed = l->back.needed;
    if (mine) *mine = l->back.mine_round == l->back.round || l->back.caller == l->node;
    return l->back.state;
}
void lobby_back_clear(Lobby *l) /* (the match over, back in the lobby: none) */
{
    if (!l) return;
    l->back.state = LOBBY_BACK_NONE;
    memset(l->back.vote, 0, sizeof l->back.vote);
    if (l->host) back_send(l);
}
static void back_tick(Lobby *l) /* (host) its time out; a result shown a while, then none */
{
    if (!l->host) return;
    if (l->back.state == LOBBY_BACK_RUNNING) {
        uint32_t gone = l->now - l->back.at; /* (each second: its countdown to every machine) */
        uint8_t secs = (uint8_t)(gone >= BACK_SECS * 1000u ? 0 : (BACK_SECS * 1000u - gone + 999) / 1000);
        if (gone >= BACK_SECS * 1000u || secs != l->back.secs) back_tally(l);
    } else if (l->back.state == LOBBY_BACK_FAILED && l->now - l->back.ended >= BACK_SHOWN_MS) {
        l->back.state = LOBBY_BACK_NONE;
        back_send(l);
    }
}
/* ---- a dedicated server's owner (lobby.h) ---- */
void lobby_set_dedicated(Lobby *l, int on) /* (no player of its own in the lobby or the match: its room is all the players') */
{
    if (!l || !l->host) return;
    l->dedicated = on != 0;
    l->view.m[l->node].count = (uint8_t)(on ? 0 : l->count);
    ses_set_no_player(l->ses, l->dedicated);
    l->dirty = 1;
}
void lobby_set_pool(Lobby *l, int on) { if (l && l->host) l->pool = on != 0; }
void lobby_set_claims(Lobby *l, int (*fn)(const char *addr)) { if (l && l->host) l->claims = fn; }
int lobby_owner(const Lobby *l) { return l ? l->view.owner : -1; }
int lobby_is_owner(const Lobby *l) { return l && !l->host && l->node >= 0 && l->view.owner == l->node; }
static int owner_can_be(const Lobby *l, int n)
{
    return n >= 0 && n < SES_MAX_NODES && n != l->node && l->view.m[n].present && l->view.m[n].count;
}
int lobby_decider(const Lobby *l)
{
    int o = lobby_owner(l);
    if (o < 0 || (o < SES_SPEC_FIRST && l->view.m[o].present && l->view.m[o].count)) return o;
    for (int n = 0; n < SES_SPEC_FIRST; n++)
        if (l->view.m[n].present && l->view.m[n].count && l->view.start.first[n] != 0xFF) return n;
    return -1;
}
int lobby_is_decider(const Lobby *l) { return l && !l->host && l->node >= 0 && lobby_decider(l) == l->node; }
enum { OWNER_HOLD_MS = 3000 }; /* (the owner gone: this long for it to come back as a spectator, or a player) */
static void owner_choose(Lobby *l) /* (host, each poll) the owner kept while it is there; else the machine there longest */
{
    int was = l->view.owner, now = -1;
    if (l->dedicated && (owner_can_be(l, was) || (was >= SES_SPEC_FIRST && l->view.m[was].present)) &&
        (!l->own_left_ms || l->view.m[was].id == l->own_left_id)) now = was, l->own_left_ms = 0; /* (not whoever has its old place) */
    if (l->dedicated && now < 0 && was >= 0 && l->own_left_ms) {
        for (int n = 0; n < SES_MAX_NODES && now < 0; n++) /* (the same machine, in its new place) */
            if (n != l->node && l->view.m[n].present && l->view.m[n].id == l->own_left_id &&
                (n >= SES_SPEC_FIRST) != (was >= SES_SPEC_FIRST) && (int32_t)(l->joined_ms[n] - l->own_left_ms) >= 0) now = n;
        if (now < 0 && l->now - l->own_left_ms < OWNER_HOLD_MS) return;
        l->own_left_ms = 0;
    }
    for (int n = 0; l->dedicated && now < 0 && n < SES_MAX_NODES; n++) {
        if (!owner_can_be(l, n) || !l->joined_ms[n]) continue;
        int best = 1;
        for (int k = 0; k < SES_MAX_NODES && best; k++)
            if (k != n && owner_can_be(l, k) && l->joined_ms[k] && (int32_t)(l->joined_ms[k] - l->joined_ms[n]) < 0) best = 0;
        if (best) now = n;
    }
    if (now == was) return;
    l->view.owner = (int8_t)now;
    l->dirty = 1;
    fprintf(stderr, "lobby: the owner: machine %d%s\n", now, now < 0 ? " (none)" : "");
}
static void owner_asked(Lobby *l, int from, int kind, const uint8_t *d, int len) /* (host) the owner's ask */
{
    if (kind == LOBBY_OWN_SETTINGS && len > 0 && len <= LOBBY_OWN_MAX) memcpy(l->own_settings, d, (size_t)len), l->own_len = len;
    else if (kind == LOBBY_OWN_START) l->own_starts++;
    else if (kind == LOBBY_OWN_SCRAMBLE) l->own_scrambles++;
    else if (kind == LOBBY_OWN_PICK && len == LOBBY_PICK_BYTES) memcpy(l->own_pick, d, LOBBY_PICK_BYTES), l->own_picked = 1;
    else if ((kind == LOBBY_OWN_KICK || kind == LOBBY_OWN_BAN) && len >= 1 && d[0] != from && d[0] != l->node) {
        fprintf(stderr, "lobby: the owner (machine %d) %s machine %d\n", from, kind == LOBBY_OWN_BAN ? "bans" : "kicks", d[0]);
        if (kind == LOBBY_OWN_BAN) lobby_ban(l, d[0]);
        else lobby_kick(l, d[0]);
    } else if (kind == LOBBY_OWN_HAND && len >= 1 && owner_can_be(l, d[0]) && d[0] != from) {
        fprintf(stderr, "lobby: the owner (machine %d) hands the server to machine %d\n", from, d[0]);
        l->view.owner = (int8_t)d[0];
        l->dirty = 1;
    }
}
void lobby_owner_ask(Lobby *l, int kind, const void *data, int len)
{
    if (!(lobby_is_owner(l) || (kind == LOBBY_OWN_PICK && lobby_is_decider(l))) || len < 0 || len > LOBBY_OWN_MAX) return;
    static uint8_t m[2 + LOBBY_OWN_MAX];
    m[0] = L_OWNER;
    m[1] = (uint8_t)kind;
    if (len) memcpy(m + 2, data, (size_t)len);
    ses_app_send(l->ses, l->host_node, m, 2 + len);
}
void lobby_owner_reply(Lobby *l, const void *data, int len)
{
    if (!l || !l->host || l->view.owner < 0 || l->view.owner == l->node || len <= 0 || len > LOBBY_OWN_MAX) return;
    static uint8_t m[2 + LOBBY_OWN_MAX];
    m[0] = L_OWNER;
    m[1] = LOBBY_OWN_SETTINGS;
    memcpy(m + 2, data, (size_t)len);
    ses_app_send(l->ses, l->view.owner, m, 2 + len);
}
void lobby_set_server_name(Lobby *l, const char *name)
{
    if (!l || !l->host || !name || !name[0] || !strcmp(l->view.server, name)) return;
    snprintf(l->view.server, sizeof l->view.server, "%s", name);
    l->dirty = 1;
}
int lobby_owner_pick(Lobby *l, uint8_t pick[LOBBY_PICK_BYTES])
{
    if (!l || !l->own_picked) return 0;
    memcpy(pick, l->own_pick, LOBBY_PICK_BYTES);
    l->own_picked = 0;
    return 1;
}
int lobby_owner_take(Lobby *l, int *kind, void *data, int max)
{
    if (!l) return 0;
    if (l->own_len && l->own_len <= max) {
        int n = l->own_len;
        memcpy(data, l->own_settings, (size_t)n);
        l->own_len = 0;
        *kind = LOBBY_OWN_SETTINGS;
        return n;
    }
    if (l->own_scrambles) { l->own_scrambles--; *kind = LOBBY_OWN_SCRAMBLE; return 1; } /* (before a Start: the teams as asked) */
    if (l->own_starts) { l->own_starts--; *kind = LOBBY_OWN_START; return 1; }
    return 0;
}
static void on_app(void *ctx, int from, const uint8_t *d, int len)
{
    Lobby *l = ctx;
    if (len < 1) return;
    const uint8_t *r = d + 1;
    if (l->host && d[0] == L_INFO && len >= 2 && from != l->node && from < SES_MAX_NODES) {
        int count = from >= SES_SPEC_FIRST ? 0 : d[1] > LOBBY_LOCAL_MAX ? LOBBY_LOCAL_MAX : d[1];
        if (len < 2 + count * PLAYER_BYTES) return;
        LobbyMachine *mc = &l->view.m[from];
        int8_t team[LOBBY_LOCAL_MAX]; /* (in already, its spectate or assist changed: the teams stay the host's; its own may
                                       * be from before a Scramble) */
        int had = mc->present ? mc->count : 0;
        for (int i = 0; i < had && i < LOBBY_LOCAL_MAX; i++) team[i] = mc->p[i].team;
        uint32_t id = mc->id; /* (its number came with its hello: kept, or a spectator's battle stopped here, spectate.c) */
        memset(mc, 0, sizeof *mc);
        mc->id = id;
        mc->present = 1;
        mc->count = (uint8_t)count;
        r = d + 2;
        for (int i = 0; i < count; i++) r = get_player(r, &mc->p[i]);
        for (int i = 0; i < count && i < had; i++) mc->p[i].team = team[i];
        if (len >= 2 + count * PLAYER_BYTES + 5) get_where(r, mc);
        if (len >= 2 + count * PLAYER_BYTES + 6) mc->spectate = r[5];
        if (len >= 2 + count * PLAYER_BYTES + 7) mc->assist = r[6];
        if (from >= SES_SPEC_FIRST && d[1] == 0 && len >= 2 + 7 + LOBBY_NAME + 8) { /* a spectator's */
            memcpy(mc->spec, r + 7, LOBBY_NAME);
            mc->spec[LOBBY_NAME - 1] = 0;
            memcpy(mc->spec_id, r + 7 + LOBBY_NAME, 8);
            mc->spectate = 0;
            if (banned_id(l, mc->spec_id)) ses_kick(l->ses, from, l->now);
        }
        l->dirty = 1;
        for (int i = 0; i < count; i++)
            if (banned_id(l, mc->p[i].online_id)) { /* (a banned player, from another address: out again) */
                fprintf(stderr, "lobby: machine %d has a banned player (%s): removed\n", from, mc->p[i].name);
                ses_kick(l->ses, from, l->now);
                break;
            }
    } else if (l->host && d[0] == L_SET && len >= 5 && from != l->node && from < SES_MAX_NODES) {
        LobbyMachine *mc = &l->view.m[from];
        int i = d[1];
        if (i >= mc->count) return;
        mc->p[i].car = (int8_t)d[2];
        if ((int8_t)d[3] != LOBBY_TEAM_KEEP) mc->p[i].team = (int8_t)d[3];
        mc->p[i].ready = d[4] != 0;
        l->dirty = 1;
    } else if (l->host && d[0] == L_SKIN && len >= 4 && from != l->node && from < SES_MAX_NODES) {
        LobbyMachine *mc = &l->view.m[from];
        if (d[1] >= mc->count) return;
        mc->p[d[1]].skin = (int16_t)(d[2] | d[3] << 8);
        l->dirty = 1;
    } else if (l->host && d[0] == L_PAINT && len >= 3 && from != l->node && from < SES_MAX_NODES) {
        LobbyMachine *mc = &l->view.m[from];
        if (d[1] >= mc->count) return;
        mc->p[d[1]].paint = (int8_t)d[2];
        l->dirty = 1;
    } else if (l->host && d[0] == L_BACK && len >= 3 && from != l->node && from < SES_MAX_NODES) {
        back_take(l, from, d[1], d[2]);
    } else if (!l->host && from == l->host_node && d[0] == L_BACK_STATE && len >= 7) {
        l->back.round = d[1], l->back.caller = d[2], l->back.yes = d[3], l->back.no = d[4], l->back.needed = d[5];
        l->back.state = d[6];
        if (len >= 9) l->back.total = d[7], l->back.secs = d[8];
    } else if (l->host && d[0] == L_OWNER && len >= 2 && from != l->node &&
               (from == l->view.owner || (d[1] == LOBBY_OWN_PICK && from == lobby_decider(l)))) {
        owner_asked(l, from, d[1], d + 2, len - 2);
    } else if (!l->host && d[0] == L_OWNER && from == l->host_node && len > 2 && d[1] == LOBBY_OWN_SETTINGS &&
               len - 2 <= LOBBY_OWN_MAX) { /* (the owner) the host's reply: the server's settings as they are */
        memcpy(l->own_settings, d + 2, (size_t)(len - 2));
        l->own_len = len - 2;
    } else if (d[0] == LOBBY_SPEC) {
        if (l->spec) l->spec(l->spec_ctx, from, d, len);
    } else if (d[0] >= LOBBY_EXT_FIRST) {
        if (l->ext) l->ext(l->ext_ctx, from, d, len);
    } else if (l->host && d[0] == L_TABLE && len >= 2 + 128 && from != l->node && from < SES_MAX_NODES) {
        LobbyMachine *mc = &l->view.m[from];
        if (d[1] >= mc->count) return;
        memcpy(mc->p[d[1]].table, d + 2, 128);
        l->dirty = 1;
    } else if (l->host && d[0] == L_VOTE && len >= 4 && from != l->node && from < SES_MAX_NODES) {
        LobbyMachine *mc = &l->view.m[from];
        int i = d[1];
        if (i >= mc->count) return;
        mc->p[i].vote_round = d[2];
        mc->p[i].vote = (int8_t)d[3];
        l->dirty = 1;
    } else if (!l->host && from == l->host_node && d[0] == L_STATE) {
        got_state(l, r, len - 1);
    } else if (!l->host && from == l->host_node && d[0] == L_PINGS && len >= 1 + 2 * SES_MAX_NODES) {
        for (int n = 0; n < SES_MAX_NODES; n++) l->view.m[n].ping = (uint16_t)(r[2 * n] | r[2 * n + 1] << 8);
    } else if (!l->host && from == l->host_node && d[0] == L_REJOIN && len >= 2 + 4 + 2 + 4 * SES_MAX_NODES) {
        int target = *r++; /* (the start with a machine back in it: everyone's; that machine's to go in) */
        LobbyStart s;
        s.seed = get32(&r);
        s.delay = *r++;
        s.humans = *r++;
        memcpy(s.first, r, SES_MAX_NODES);
        memcpy(s.car, r + SES_MAX_NODES, SES_MAX_NODES);
        for (int n = 0; n < SES_MAX_NODES; n++) s.skin[n] = (int16_t)(r[2 * SES_MAX_NODES + 2 * n] | r[2 * SES_MAX_NODES + 2 * n + 1] << 8);
        r += 4 * SES_MAX_NODES;
        s.spec = len >= 2 + 4 + 2 + 4 * SES_MAX_NODES + 4 ? get32(&r) : 0;
        l->view.start = s;
        if (target == l->node) { l->rejoin = 1; l->view.starts++; }
    } else if (!l->host && from == l->host_node && d[0] == L_START && len >= 1 + 4 + 2 + 4 * SES_MAX_NODES) {
        LobbyStart s;
        s.seed = get32(&r);
        s.delay = *r++;
        s.humans = *r++;
        memcpy(s.first, r, SES_MAX_NODES);
        memcpy(s.car, r + SES_MAX_NODES, SES_MAX_NODES);
        for (int n = 0; n < SES_MAX_NODES; n++) s.skin[n] = (int16_t)(r[2 * SES_MAX_NODES + 2 * n] | r[2 * SES_MAX_NODES + 2 * n + 1] << 8);
        r += 4 * SES_MAX_NODES;
        s.spec = len >= 1 + 4 + 2 + 4 * SES_MAX_NODES + 4 ? get32(&r) : 0;
        l->view.start = s;
        l->rejoin = 0; /* (asked into the match before, not gone in yet: that one is over) */
        l->view.starts++;
    }
}
static void on_chat(void *ctx, int speaker, const char *text)
{
    Lobby *l = ctx;
    if (l->chat_n == LOBBY_CHAT_LINES) { memmove(&l->chat[0], &l->chat[1], sizeof l->chat[0] * (LOBBY_CHAT_LINES - 1)); l->chat_n--; }
    l->chat[l->chat_n].speaker = speaker;
    snprintf(l->chat[l->chat_n].text, sizeof l->chat[0].text, "%s", text);
    l->chat_n++;
    l->chat_total++;
}
static void on_kicked(void *ctx) { ((Lobby *)ctx)->status = LOBBY_KICKED; }
static void on_voice(void *ctx, int speaker, uint16_t seq, const uint8_t *data, int len)
{
    Lobby *l = ctx;
    if (l->voice) l->voice(l->voice_ctx, speaker, seq, data, len);
}
static void on_kick(void *ctx, int target, int yes, int needed, int state)
{
    Lobby *l = ctx;
    l->kick.target = target;
    l->kick.yes = yes;
    l->kick.needed = needed;
    l->kick.state = state;
    l->kick.at = l->now ? l->now : 1;
}

/* the lobby's session keeps no game state (idle: no steps) */
static void nop_step(void *ctx, int32_t f) { (void)ctx; (void)f; }
static void nop_advance(void *ctx, const RbInput *in) { (void)ctx; (void)in; }
static uint32_t nop_sum(void *ctx) { (void)ctx; return 0; }
static int nop_ser(void *ctx, int32_t f, uint8_t *o, int cap) { (void)ctx; (void)f; (void)o; (void)cap; return 0; }
static void nop_des(void *ctx, const uint8_t *in, int len) { (void)ctx; (void)in; (void)len; }
static Session *make_session(Lobby *l, uint32_t now_ms)
{
    NetTransport t = {l, lobby_send};
    NetGame g;
    memset(&g, 0, sizeof g);
    g.rb.ctx = l;
    g.rb.save = nop_step;
    g.rb.load = nop_step;
    g.rb.advance = nop_advance;
    g.rb.checksum = nop_sum;
    g.serialize = nop_ser;
    g.deserialize = nop_des;
    g.state_max = 64;
    Session *s;
    if (l->host) {
        uint32_t slots[SES_MAX_NODES] = {1u};
        s = ses_new(0, 0, 1u, slots, &t, &g, 2);
        if (s) ses_host_offer_slots(s, ~1u); /* (a slot each: the lobby's session only counts machines) */
    } else {
        s = ses_join(l->node, l->host_node, &t, &g, 2, now_ms);
    }
    if (!s) return NULL;
    ses_set_idle(s, 1);
    SesEvents ev;
    memset(&ev, 0, sizeof ev);
    ev.ctx = l;
    ev.chat = on_chat;
    ev.kicked = on_kicked;
    ev.kick = on_kick;
    ses_on_voice(s, on_voice, l);
    ev.app = on_app;
    ses_on_events(s, &ev);
    return s;
}

static Lobby *make(int host, int count, const char (*names)[LOBBY_NAME])
{
    Lobby *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->host = host;
    l->view.owner = -1;
    l->count = count < 1 ? 1 : count > LOBBY_LOCAL_MAX ? LOBBY_LOCAL_MAX : count;
    for (int i = 0; i < l->count; i++) {
        snprintf(l->mine[i].name, LOBBY_NAME, "%s", names ? names[i] : "Player");
        l->mine[i].car = -1;
        l->mine[i].team = -1;
        l->mine[i].vote = -1;
        l->mine[i].skin = -1;
        l->mine[i].paint = -1;
        l->mine[i].picture = -1;
    }
    return l;
}

Lobby *lobby_host(uint16_t port, int loopback, const char *server, int count, const char (*names)[LOBBY_NAME])
{
    Lobby *l = make(1, count, names);
    if (!l) return NULL;
    l->loopback = loopback;
    l->udp = udp_open(port, loopback ? UDP_LOOPBACK : 0);
    if (!l->udp || !(l->ses = make_session(l, 0))) { lobby_free(l); return NULL; }
    l->node = 0;
    l->status = LOBBY_IN;
    snprintf(l->view.server, sizeof l->view.server, "%s", server ? server : "");
    l->view.m[0].present = 1;
    l->view.m[0].count = (uint8_t)l->count;
    if (getenv("TM2PC_TEST_SPECTATE")) { /* tests: the host's players spectators from the start, as a joiner's (1: all) */
        l->spectate = (int)strtol(getenv("TM2PC_TEST_SPECTATE"), NULL, 0);
        if (l->spectate == 1) l->spectate = 0xFF;
        l->view.m[0].spectate = (uint8_t)l->spectate;
    }
    l->lan = udp_open(lan_port(), loopback ? UDP_LOOPBACK : 0); /* (taken: another server on this PC answers; no listing) */
    l->listing.port = port;
    snprintf(l->listing.name, sizeof l->listing.name, "%s", server ? server : "");
    snprintf(l->listing.host, sizeof l->listing.host, "%s", l->mine[0].name);
    memcpy(l->view.m[0].p, l->mine, sizeof l->mine);
    l->was_present[0] = 1;
    return l;
}

Lobby *lobby_join(const char *host, uint16_t port, int loopback, int count, const char (*names)[LOBBY_NAME])
{
    Lobby *l = make(0, count, names);
    if (!l) return NULL;
    l->node = -1;
    l->loopback = loopback;
    l->status = LOBBY_CONNECTING;
    l->spectate = getenv("TM2PC_TEST_SPECTATE") ? (int)strtol(getenv("TM2PC_TEST_SPECTATE"), NULL, 0) : 0; /* tests: this
                                    * machine's players spectators from the start (1: all of them; a mask: 2 player 2's) */
    if (getenv("TM2PC_TEST_SPECTATE") && l->spectate == 1) l->spectate = 0xFF;
    l->udp = udp_open(0, loopback ? UDP_LOOPBACK : 0);
    if (!l->udp || !udp_set_node(l->udp, 0, host, port)) { lobby_free(l); return NULL; }
    return l;
}

void lobby_free(Lobby *l)
{
    if (!l) return;
    static const uint8_t bye[2] = {MASTER_CHANNEL, MASTER_BYE};
    if (l->udp) master_send(l, bye, 2); /* (off the master's list at once) */
    if (l->masters && !l->loopback) upnp_stop(); /* (the forward removed: this server is over for this machine) */
    ses_bye(l->ses); /* (the server's machines: this one gone now) */
    ses_free(l->ses);
    udp_close(l->udp);
    udp_close(l->lan);
    free(l);
}

int lobby_status(const Lobby *l) { return l->status; }
void lobby_set_spectator(Lobby *l) { if (l && !l->host && l->node < 0) l->spectator = 1; }
int lobby_spectator(const Lobby *l) { return l && l->spectator; }
/* A player's place for a spectator's, or back, in the server all along: the goodbye for the old place, then the same hello
 * as a machine coming in, asking for the other kind (a spectator's machine has a node of its own kind: session.h) */
static void ask_in(Lobby *l, int watch)
{
    l->spectator = watch;
    l->status = LOBBY_CONNECTING;
    l->hello_ms = l->hello_first_ms = 0;
}
int lobby_switch(Lobby *l, int watch)
{
    if (!l || l->host || l->node < 0 || l->status != LOBBY_IN || l->switching || l->spectator == (watch != 0)) return 0;
    if (l->host_node != 0) { /* (the hello goes to node 0: client_hello puts the host under its own again) */
        char a[48];
        if (!udp_node_addr(l->udp, l->host_node, a)) return 0;
        uint16_t p = udp_node_port(l->udp, l->host_node);
        udp_forget_node(l->udp, l->host_node);
        udp_set_node(l->udp, 0, a, p);
    }
    ses_bye(l->ses);
    ses_free(l->ses);
    l->ses = NULL;
    memset(&l->view.m[l->node], 0, sizeof l->view.m[0]);
    l->node = -1;
    l->rejoin = 0;
    l->spectate = 0;
    for (int i = 0; i < l->count; i++) l->mine[i].ready = 0;
    l->switching = 1;
    fprintf(stderr, "lobby: asking for a %s's place\n", watch ? "spectator" : "player");
    ask_in(l, watch != 0);
    return 1;
}
int lobby_switching(const Lobby *l) { return l && l->switching; }
void lobby_set_spec_slots(Lobby *l, int n)
{
    n = n < 0 ? 0 : n > SES_SPECTATORS_MAX ? SES_SPECTATORS_MAX : n;
    if (!l || !l->host || l->view.spec_slots == n) return;
    l->view.spec_slots = (uint8_t)n;
    l->dirty = 1;
}
int lobby_spectators(const Lobby *l)
{
    int n = 0;
    for (int k = SES_SPEC_FIRST; l && k < SES_MAX_NODES; k++) n += l->view.m[k].present;
    return n;
}
const char *lobby_node_name(const Lobby *l, int n)
{
    if (!l || n < 0 || n >= SES_MAX_NODES) return NULL;
    const LobbyMachine *m = &l->view.m[n];
    return m->count ? m->p[0].name : m->spec[0] ? m->spec : NULL;
}
int lobby_rel_pending(const Lobby *l, int node) { return l->ses ? ses_rel_pending(l->ses, node, NULL) : 0; }
int lobby_node(const Lobby *l) { return l->node; }
int lobby_is_host(const Lobby *l) { return l->host; }
uint16_t lobby_port(const Lobby *l) { return udp_port(l->udp); }
int lobby_host_node(const Lobby *l) { return l->host_node; }
/* (host) the server to machine node (the user's "Make host"): every machine told who takes over; lobby_handover_ready
 * says when this machine may leave (every machine has the word, or 2 s gone) and where to join again */
void lobby_hand_over(Lobby *l, int node)
{
    if (!l || !l->host || !l->ses || node < 0 || node >= SES_SPEC_FIRST || !l->view.m[node].present) return;
    ses_hand_over(l->ses, node);
    l->handover = node + 1;
    l->handover_ms = l->now ? l->now : 1;
    fprintf(stderr, "lobby: handing the server to machine %d\n", node);
}
int lobby_handover_ready(const Lobby *l, char addr[48], uint16_t *port)
{
    if (!l || !l->handover) return 0;
    int pending = 0;
    for (int n = 0; n < SES_MAX_NODES; n++)
        if (n != l->node && l->view.m[n].present) pending += ses_rel_pending(l->ses, n, NULL);
    if (pending && l->now - l->handover_ms < 2000) return 0;
    const LobbyMachine *m = &l->view.m[l->handover - 1];
    if (!m->addr[0]) return 0;
    snprintf(addr, 48, "%s", m->addr);
    *port = m->port;
    return 1;
}
int lobby_handed_over(const Lobby *l) { return l && l->ses && ses_handed_over(l->ses); }
uint32_t lobby_migrated_at(const Lobby *l, int *new_host)
{
    if (new_host) *new_host = l->host_node;
    return l->migrated_ms;
}
const LobbyView *lobby_view(const Lobby *l) { return &l->view; }

/* ---- the handshake ---- */
static void hello_send(Lobby *l)
{
    uint8_t m[14 + LOBBY_PASSWORD + 1 + 8];
    memcpy(m, MAGIC, 4);
    m[4] = HELLO;
    put32(m + 5, lobby_build_id());
    m[9] = (uint8_t)l->count;
    put32(m + 10, l->test_machine ? l->test_machine : lobby_machine_id()); /* (this machine's own number: known again if it drops and comes back) */
    memcpy(m + 14, l->password, LOBBY_PASSWORD); /* (a private server's: the one typed) */
    m[14 + LOBBY_PASSWORD] = (uint8_t)l->spectator; /* (in to watch: a spectator's slot) */
    memcpy(m + 14 + LOBBY_PASSWORD + 1, l->mine[0].online_id, 8); /* (one profile, one device: profile_here) */
    send_ch(l, CH_HELLO, 0, m, (int)sizeof m);
}
enum { BAN_MS = 3u * 60u * 60u * 1000u };
static int banned(const Lobby *l, const char *addr, uint32_t machine)
{
    for (int i = 0; i < l->ban_n; i++)
        if ((int32_t)(l->ban[i].until - l->now) > 0 && ((addr && addr[0] && !strcmp(l->ban[i].addr, addr)) || (machine && l->ban[i].machine == machine)))
            return 1;
    return 0;
}
static int banned_id(const Lobby *l, const uint8_t id[8])
{
    static const uint8_t none[8];
    if (!memcmp(id, none, 8)) return 0;
    for (int i = 0; i < l->ban_n; i++)
        if ((int32_t)(l->ban[i].until - l->now) > 0)
            for (int k = 0; k < l->ban[i].nids; k++) if (!memcmp(l->ban[i].ids[k], id, 8)) return 1;
    return 0;
}
/* A profile copied to another device keeps its online id: one of them plays in a server at a time (the user's
 * 2026-12-28; both in a Ranked match counted twice for the one player). The newcomer is refused, never the one there:
 * online ids are public (friend codes). A machine silent TWICE_QUIET_MS is one that crashed or lost its connection, its
 * player coming back: let in as before; so is the same run of the game (its number). Spectators may be anyone. */
enum { TWICE_QUIET_MS = 4000, TWICE_ASK_MS = 6000 }; /* (asking goes on that long: longer than a crash stays unnoticed) */
static int profile_here(const Lobby *l, int from, uint32_t machine, const uint8_t id[8])
{
    static const uint8_t none[8];
    if (!memcmp(id, none, 8)) return 0;
    for (int n = 0; n < SES_SPEC_FIRST; n++) {
        const LobbyMachine *mc = &l->view.m[n];
        if (n == from) continue;
        if (l->pending_ms[n] && l->pending_id[n] != machine && !memcmp(l->pending_oid[n], id, 8)) return 1;
        if (!mc->present || (n != l->node && (mc->id == machine || !ses_present(l->ses, n) || ses_quiet_ms(l->ses, n, l->now) >= TWICE_QUIET_MS)))
            continue;
        for (int i = 0; i < mc->count && i < LOBBY_LOCAL_MAX; i++) if (!memcmp(mc->p[i].online_id, id, 8)) return 1;
    }
    return 0;
}
static void host_hello(Lobby *l, int from, const char *addr, uint16_t port, const uint8_t *d, int len)
{
    if (len < 10 || memcmp(d, MAGIC, 4) || d[4] != HELLO) return;
    const uint8_t *r = d + 5;
    uint32_t id = get32(&r);
    uint8_t reply[8];
    memcpy(reply, MAGIC, 4);
    int node = from;
    int wrong_password = l->password[0] && (len < 14 + LOBBY_PASSWORD || strncmp((const char *)d + 14, l->password, LOBBY_PASSWORD));
    uint32_t machine = 0;
    if (len >= 14) { const uint8_t *rm = d + 10; machine = get32(&rm); }
    int is_banned = banned(l, addr, machine);
    if (from >= 0 && from != l->node && l->was_present[from]) { /* (from a machine in the lobby: another kind of place, lobby_switch) */
        int wants = len >= 14 + LOBBY_PASSWORD + 1 && d[14 + LOBBY_PASSWORD];
        if (!ses_present(l->ses, from)) return; /* (out of the old one: cleared this poll; its next hello finds the new) */
        if (wants != (from >= SES_SPEC_FIRST)) { /* (its goodbye lost; not one hello come late) */
            if (++l->wrong_kind[from] >= 3) ses_drop(l->ses, from, l->now);
            return;
        }
    }
    int owns_one = 0; /* (a pool's server nobody is on: this machine would host it, and it already hosts another one) */
    int spec = len >= 14 + LOBBY_PASSWORD + 1 && d[14 + LOBBY_PASSWORD]; /* (it asks in to watch) */
    if (node < 0 && !spec && l->pool && l->dedicated && l->claims && addr && addr[0]) {
        int empty = 1;
        for (int k = 0; k < SES_SPEC_FIRST; k++) empty &= k == l->node || (!l->view.m[k].present && !l->pending_ms[k]);
        owns_one = empty && l->claims(addr);
    }
    const uint8_t *oid = len >= 14 + LOBBY_PASSWORD + 1 + 8 ? d + 14 + LOBBY_PASSWORD + 1 : NULL;
    int twice = oid && !spec && from < 0 && profile_here(l, from, machine, oid);
    if (id != lobby_build_id() || is_banned || wrong_password || owns_one || twice) {
        reply[4] = REFUSED;
        reply[5] = id != lobby_build_id() ? 1 : is_banned ? 3 : wrong_password ? 4 : owns_one ? 5 : 7;
    } else if (spec) { /* a spectator: the first of its slots free; never one of the players' */
        int there = 0;
        for (int k = SES_SPEC_FIRST; k < SES_MAX_NODES; k++) there += ses_present(l->ses, k) || l->pending_ms[k];
        for (int k = SES_SPEC_FIRST; k < SES_MAX_NODES && node < 0 && there < l->view.spec_slots; k++)
            if (!ses_present(l->ses, k) && !l->pending_ms[k]) {
                node = k;
                udp_set_node(l->udp, node, addr, port);
                l->pending_ms[node] = l->now ? l->now : 1;
                l->pending_id[node] = machine;
                memset(l->pending_oid[node], 0, 8);
            }
        reply[4] = node >= SES_SPEC_FIRST ? WELCOME : REFUSED;
        reply[5] = node >= SES_SPEC_FIRST ? (uint8_t)node : 6;
    } else {
        int players = 0, asking = d[9] ? d[9] : 1;
        for (int k = 0; k < SES_MAX_NODES; k++) if (l->view.m[k].present && k != from) players += l->view.m[k].count;
        if (node < 0 && l->max_players && players + asking > l->max_players) node = -2; /* (full: each player one of the room) */
        if (node == -1) { /* a new machine: the next node free after the one given last, so the nodes (the lobby's order,
                           * the match's players) follow the order the machines came in (the user's: a newcomer had the
                           * place of one who left, in the middle); round to 1 at the end, node 0 last (its host's) */
            int nodes = l->dedicated ? SES_SPEC_FIRST : SES_SPEC_FIRST - 1; /* (16 machines; with a dedicated server 17;
                                                                              * never a spectator's) */
            for (int k = 1; k <= nodes && node < 0; k++) {
                int n = (l->last_node + k) % nodes;
                if (n == 0) continue;
                if (n != l->node && !ses_present(l->ses, n) && !l->pending_ms[n]) node = n;
            }
            if (node < 0 && l->node != 0 && !ses_present(l->ses, 0) && !l->pending_ms[0]) node = 0;
            if (node >= 0) l->last_node = node;
            if (node >= 0) {
                udp_set_node(l->udp, node, addr, port);
                l->pending_ms[node] = l->now ? l->now : 1;
                const uint8_t *ri = d + 10;
                l->pending_id[node] = len >= 14 ? get32(&ri) : 0; /* (its number: the machine's when it comes in) */
                memset(l->pending_oid[node], 0, 8);
                if (oid) memcpy(l->pending_oid[node], oid, 8);
            }
        }
        if (node < -1) node = -1;
        reply[4] = node >= 0 ? WELCOME : REFUSED;
        reply[5] = node >= 0 ? (uint8_t)node : 2;
    }
    reply[6] = (uint8_t)l->node; /* (the host's node: another than 0 once a host left) */
    /* (to that address: a refused machine has no node) */
    uint8_t buf[9];
    buf[0] = CH_HELLO;
    memcpy(buf + 1, reply, 7);
    udp_send_to(l->udp, addr, port, buf, 8);
}
static void client_hello(Lobby *l, const uint8_t *d, int len)
{
    if (len < 6 || memcmp(d, MAGIC, 4) || l->node >= 0 || l->status != LOBBY_CONNECTING) return;
    if (d[4] == REFUSED && l->switching == 1) { /* (no place of that kind: its old kind again) */
        l->switching = 2;
        ask_in(l, !l->spectator);
        return;
    }
    if (d[4] == REFUSED && d[5] == 7) { /* (its profile there already: perhaps this player's own, just crashed or cut off,
                                         * not missed there yet: asked again a while before it is told) */
        if (!l->twice_ms) l->twice_ms = l->now ? l->now : 1;
        l->hello_first_ms = l->now ? l->now : 1; /* (answered: no giving up, no relay) */
        if (l->now - l->twice_ms >= TWICE_ASK_MS) l->status = LOBBY_REFUSED_PROFILE;
        return;
    }
    if (d[4] == REFUSED) {
        l->status = d[5] == 1 ? LOBBY_REFUSED_BUILD : d[5] == 3 ? LOBBY_REFUSED_BANNED : d[5] == 4 ? LOBBY_REFUSED_PASSWORD
                  : d[5] == 5 ? LOBBY_REFUSED_OWNS : d[5] == 6 ? LOBBY_REFUSED_SPECTATORS : LOBBY_REFUSED_FULL;
        return;
    }
    int hn = len >= 7 ? d[6] : 0;
    if (d[4] != WELCOME || d[5] == hn || d[5] >= SES_MAX_NODES || hn >= SES_MAX_NODES) return;
    if (hn != 0) { /* (the host there is another node than 0: a host left before; its address under its node) */
        char a[48];
        if (!udp_node_addr(l->udp, 0, a)) return;
        uint16_t p = udp_node_port(l->udp, 0);
        udp_forget_node(l->udp, 0);
        udp_set_node(l->udp, hn, a, p);
    }
    l->host_node = hn;
    l->node = d[5];
    l->switching = 0;
    if (!(l->ses = make_session(l, l->now))) { l->status = LOBBY_LOST; return; }
    send_info(l);
}

/* ---- LAN: the browser's question, the host's listing ---- */
static int put_listing(uint8_t *w, const LobbyListing *s)
{
    uint8_t *w0 = w;
    memcpy(w, ANSWER, 4); w += 4;
    w = put32(w, lobby_build_id());
    memcpy(w, s->name, 32); w += 32;
    memcpy(w, s->host, 24); w += 24;
    memcpy(w, s->type, 32); w += 32;
    *w++ = (uint8_t)s->port; *w++ = (uint8_t)(s->port >> 8);
    *w++ = s->players; *w++ = s->max; *w++ = s->game; *w++ = s->arena; *w++ = s->mode; *w++ = s->playing;
    *w++ = s->mods;
    memcpy(w, s->mod_names, 48); w += 48;
    *w++ = s->locked;
    memcpy(w, s->region, 2); w += 2;
    memcpy(w, s->who, 240); w += 240;
    *w++ = s->ranked;
    *w++ = s->pool;
    *w++ = s->spectators;
    *w++ = s->spec_slots;
    return (int)(w - w0);
}
static int get_listing(const uint8_t *r, int len, LobbyListing *s)
{
    if (len < LISTING_BYTES || memcmp(r, ANSWER, 4)) return 0;
    r += 4;
    s->same_build = get32(&r) == lobby_build_id();
    memcpy(s->name, r, 32); s->name[31] = 0; r += 32;
    memcpy(s->host, r, 24); s->host[23] = 0; r += 24;
    memcpy(s->type, r, 32); s->type[31] = 0; r += 32;
    s->port = (uint16_t)(r[0] | r[1] << 8); r += 2;
    s->players = *r++; s->max = *r++; s->game = *r++; s->arena = *r++; s->mode = *r++; s->playing = *r++;
    if (len >= LISTING_MODS) { s->mods = *r++; memcpy(s->mod_names, r, 48); s->mod_names[47] = 0; r += 48; }
    if (len >= LISTING_MODS && s->arena >= 100 && r[-1] > 0 && r[-1] < 47) snprintf(s->arena_name, sizeof s->arena_name, "%.*s", r[-1], s->mod_names);
    if (len >= LISTING_LOCKED) s->locked = *r++;
    if (len >= LISTING_REGION) { memcpy(s->region, r, 2); s->region[2] = 0; r += 2; }
    if (len >= LISTING_WHO) { memcpy(s->who, r, 240); s->who[239] = 0; r += 240; }
    s->ranked = len >= LISTING_RANKED ? *r++ : 0;
    s->pool = len >= LISTING_POOL ? *r++ : 0;
    s->spectators = len >= LISTING_SPEC ? *r++ : 0;
    s->spec_slots = len >= LISTING_SPEC ? *r++ : 0;
    return 1;
}
void lobby_set_password(Lobby *l, const char *password)
{
    if (!l) return;
    memset(l->password, 0, sizeof l->password);
    snprintf(l->password, sizeof l->password, "%s", password ? password : "");
}
void lobby_set_listing(Lobby *l, const LobbyListing *info)
{
    uint16_t port = l->listing.port;
    uint8_t ranked = l->listing.ranked;
    l->listing = *info;
    l->listing.port = port;
    l->listing.ranked = ranked;
}
void lobby_set_ranked(Lobby *l, int ranked) { if (l) l->listing.ranked = (uint8_t)ranked; }
static int listing_now(const Lobby *l, uint8_t *out) /* (host) the listing, its players as they are now */
{
    LobbyListing s = l->listing;
    int players = 0;
    for (int k = 0; k < SES_MAX_NODES; k++) if (l->view.m[k].present) players += l->view.m[k].count;
    s.players = (uint8_t)players;
    int others = 0; /* (a pool's server: free while nobody else is on it, or on their way in) */
    for (int k = 0; k < SES_SPEC_FIRST; k++) others += k != l->node && (l->view.m[k].present || l->pending_ms[k]);
    s.pool = (uint8_t)(!l->pool ? 0 : others || s.playing ? 1 : 2);
    s.locked = l->password[0] != 0;
    s.spectators = (uint8_t)lobby_spectators(l);
    s.spec_slots = l->view.spec_slots;
    snprintf(s.region, sizeof s.region, "%s", lobby_region());
    /* the players there (the browser's details): "name:team", ", " between; a name cut to fit, the rest left out */
    memset(s.who, 0, sizeof s.who);
    size_t at = 0;
    for (int k = 0; k < SES_MAX_NODES; k++) {
        if (!l->view.m[k].present) continue;
        for (int i = 0; i < l->view.m[k].count; i++) {
            char one[48], name[24];
            snprintf(name, sizeof name, "%s", l->view.m[k].p[i].name);
            for (char *q = name; *q; q++) if (*q == ',' || *q == ':') *q = ' ';
            int team = l->view.m[k].p[i].team;
            if (team >= 0) snprintf(one, sizeof one, "%s%s:%d", at ? ", " : "", name, team);
            else snprintf(one, sizeof one, "%s%s", at ? ", " : "", name);
            if (at + strlen(one) >= sizeof s.who) break;
            memcpy(s.who + at, one, strlen(one) + 1);
            at += strlen(one);
        }
    }
    /* then the spectators, "name:s" (the user's 2026-12-27: the Discord list's Spectators row; an older game reads them as
     * players on the first team) */
    for (int k = SES_SPEC_FIRST; k < SES_MAX_NODES; k++) {
        const char *nm = l->view.m[k].present ? lobby_node_name(l, k) : NULL;
        if (!nm || !nm[0]) continue;
        char one[48], name[24];
        snprintf(name, sizeof name, "%s", nm);
        for (char *q = name; *q; q++) if (*q == ',' || *q == ':') *q = ' ';
        snprintf(one, sizeof one, "%s%s:s", at ? ", " : "", name);
        if (at + strlen(one) >= sizeof s.who) break;
        memcpy(s.who + at, one, strlen(one) + 1);
        at += strlen(one);
    }
    static int log_who = -1; /* tests: TM2PC_LISTING_LOG=1, the names as listed whenever they change */
    static char logged[sizeof s.who];
    if (log_who < 0) log_who = getenv("TM2PC_LISTING_LOG") != NULL;
    if (log_who && strcmp(logged, s.who)) memcpy(logged, s.who, sizeof logged), fprintf(stderr, "listing: who \"%s\"\n", s.who);
    return put_listing(out, &s);
}
static void master_send(Lobby *l, const uint8_t *m, int len) /* to every master (each keeps the list on its own) */
{
    for (int i = 0; i < l->masters; i++) udp_send_to(l->udp, l->master[i], l->master_port[i], m, len);
}
static void master_punch(Lobby *l, const char *addr, uint16_t port) /* the master: introduce this machine and that one */
{
    uint8_t m[2 + MASTER_ADDR_BYTES] = {MASTER_CHANNEL, MASTER_PUNCH};
    master_put_addr(m + 2, addr, port);
    master_send(l, m, (int)sizeof m);
}
int masters_parse(const char *list, char addr[][48], uint16_t port[], int max) /* "host:port, host" -> each */
{
    int n = 0;
    for (const char *p = list ? list : ""; *p && n < max;) {
        while (*p == ' ' || *p == ',' || *p == ';') p++;
        size_t len = strcspn(p, ",; ");
        if (!len) break;
        char one[64];
        snprintf(one, sizeof one, "%.*s", (int)(len < sizeof one ? len : sizeof one - 1), p);
        p += len;
        char *colon = strrchr(one, ':');
        port[n] = MASTER_PORT;
        if (colon) { *colon = 0; port[n] = (uint16_t)atoi(colon + 1); }
        if (one[0]) snprintf(addr[n++], 48, "%s", one);
    }
    return n;
}
void lobby_set_masters(Lobby *l, const char *list)
{
    l->masters = masters_parse(list, l->master, l->master_port, MASTERS_MAX);
    l->master_ms = 0;
    for (int i = 0; i < l->masters; i++) udp_add_relay(l->udp, l->master[i], l->master_port[i]); /* (their relayed packets) */
    /* an internet server: this machine's router asked to forward the lobby's port to it (upnp.c), so the others reach it
     * directly, not through the relay (the router then mostly keeps that port for its packets out too: the master's view
     * of this machine, which it gives the others, is the forwarded one) */
    if (l->masters && !l->loopback) upnp_start(udp_port(l->udp));
    if (l->masters && !l->host && getenv("TM2PC_NET_FORCE_RELAY")) { /* tests: through the relay from the start */
        char a[48];
        if (udp_node_addr(l->udp, 0, a)) udp_relay_to(l->udp, a, udp_node_port(l->udp, 0));
    }
}
static void master_tick(Lobby *l) /* (an internet server) the host's listing, the others' keep-alive, now and then */
{
    if (!l->masters || (l->master_ms && l->now - l->master_ms < MASTER_REGISTER_MS)) return;
    l->master_ms = l->now ? l->now : 1;
    uint8_t m[2 + LISTING_FULL] = {MASTER_CHANNEL, MASTER_REGISTER};
    if (l->host) master_send(l, m, 2 + listing_now(l, m + 2));
    else if (l->status == LOBBY_IN) { m[1] = MASTER_KEEP; master_send(l, m, 2); }
    /* this machine's profile online, where it is (friends see the server): from this socket, the master's view of it */
    uint8_t id[128];
    char host[48] = "";
    if (!l->host) udp_node_addr(l->udp, l->host_node, host);
    int len = friends_id_packet(id, l->host ? 1 : 2, host, l->host ? 0 : udp_node_port(l->udp, l->host_node));
    if (len && (l->host || l->status == LOBBY_IN)) master_send(l, id, len);
}
static void master_packet(Lobby *l, const uint8_t *d, int len) /* the master's INTRO: a few PROBEs open the way */
{
    if (len >= 2 && d[1] == MASTER_FRIENDS) { friends_packet(d, len); return; } /* (the friends page's, also in a server) */
    if (len < 2 + MASTER_ADDR_BYTES || d[1] != MASTER_INTRO) return; /* (a PROBE: nothing to do) */
    char addr[16];
    uint16_t port;
    master_get_addr(d + 2, addr, &port);
    static const uint8_t probe[2] = {MASTER_CHANNEL, MASTER_PROBE};
    for (int i = 0; i < 3; i++) udp_send_to(l->udp, addr, port, probe, 2);
}
static void lan_answer(Lobby *l)
{
    uint8_t buf[64], out[LISTING_FULL];
    char addr[48];
    uint16_t port;
    int from, n;
    while (l->lan && (n = udp_poll(l->lan, &from, addr, &port, buf, sizeof buf)) > 0) {
        if (n < 4 || memcmp(buf, ASK, 4)) continue;
        udp_send_to(l->lan, addr, port, out, listing_now(l, out));
    }
}
struct LanSearch {
    NetUdp *u;
#ifdef __ANDROID__
    char retry_addr[MASTERS_MAX][48];
    uint16_t retry_port[MASTERS_MAX];
    int retry_count;
#endif
    uint32_t t0;
    int lan, asks; /* a LAN search (2 this PC only): asked again a few times */
    int n;
    LobbyListing found[32];
    int online; /* the players online, as the masters count them (the most of theirs); -1 none told (an older master) */
};
int lobby_online_count(const LanSearch *s) { return s ? s->online : -1; }
static uint32_t ms_now(void)
{
#ifdef _WIN32
    return (uint32_t)GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
#endif
}
static void lan_ask(LanSearch *s)
{
    uint8_t ask[8];
    memcpy(ask, ASK, 4);
    put32(ask + 4, lobby_build_id());
    s->t0 = ms_now();
    s->asks++;
    if (s->lan == 1) udp_broadcast(s->u, lan_port(), ask, 8);
    udp_send_to(s->u, "127.0.0.1", lan_port(), ask, 8); /* (a server on this PC: the broadcast may not come back to it) */
}
LanSearch *lobby_lan_search(int loopback)
{
    LanSearch *s = calloc(1, sizeof *s);
    if (s) s->online = -1;
    if (!s || !(s->u = udp_open(0, loopback ? UDP_LOOPBACK : UDP_BROADCAST))) { free(s); return NULL; }
    s->lan = loopback ? 2 : 1;
    lan_ask(s);
    return s;
}
LanSearch *lobby_master_search(const char *masters, int loopback)
{
    char addr[MASTERS_MAX][48];
    uint16_t port[MASTERS_MAX];
    int n = masters_parse(masters, addr, port, MASTERS_MAX);
    if (!n) return NULL;
    LanSearch *s = calloc(1, sizeof *s);
    if (s) s->online = -1;
    if (!s || !(s->u = udp_open(0, loopback ? UDP_LOOPBACK : 0))) { free(s); return NULL; }
    uint8_t ask[6] = {MASTER_CHANNEL, MASTER_LIST};
    put32(ask + 2, lobby_build_id());
    s->t0 = ms_now();
    int sent = 0;
    for (int i = 0; i < n; i++) sent += udp_send_to(s->u, addr[i], port[i], ask, 6);
#ifdef __ANDROID__
    fprintf(stderr, "network: Android build %08X, list request sent to %d/%d masters\n", lobby_build_id(), sent, n);
    s->retry_count = n;
    memcpy(s->retry_addr, addr, (size_t)n * sizeof addr[0]);
    memcpy(s->retry_port, port, (size_t)n * sizeof port[0]);
#else
    (void)sent;
#endif
    return s;
}
static int addr_private(const char *a) /* a private network's address (10/8, 172.16/12, 192.168/16, 127/8) */
{
    unsigned b0 = 0, b1 = 0;
    if (sscanf(a, "%u.%u", &b0, &b1) != 2) return 0;
    return b0 == 10 || b0 == 127 || (b0 == 172 && b1 >= 16 && b1 <= 31) || (b0 == 192 && b1 == 168);
}
int lobby_lan_results(LanSearch *s, LobbyListing *out, int max)
{
    if (!s) return 0;
    uint8_t buf[2 + MASTER_ADDR_BYTES + LISTING_FULL + 16];
    char addr[48];
    uint16_t port;
    int from, len;
    while ((len = udp_poll(s->u, &from, addr, &port, buf, sizeof buf)) > 0) {
        LobbyListing f;
        memset(&f, 0, sizeof f);
        if (len >= 4 && buf[0] == MASTER_CHANNEL && buf[1] == MASTER_ONLINE) { /* (a master's count: the same players on each) */
            int c = buf[2] | buf[3] << 8;
            if (c > s->online) {
                static int told = -1;
                if (c != told) fprintf(stderr, "network: %d players online (the masters' count)\n", told = c);
                s->online = c;
            }
            continue;
        }
        if (len > 2 + MASTER_ADDR_BYTES && buf[0] == MASTER_CHANNEL && buf[1] == MASTER_ENTRY) { /* the master's: its public address */
            char at[16];
            uint16_t at_port;
            master_get_addr(buf + 2, at, &at_port);
            if (!get_listing(buf + 2 + MASTER_ADDR_BYTES, len - 2 - MASTER_ADDR_BYTES, &f)) continue;
            snprintf(f.addr, sizeof f.addr, "%s", at);
            f.port = at_port;
        } else {
            if (!get_listing(buf, len, &f)) continue;
            snprintf(f.addr, sizeof f.addr, "%s", addr);
        }
        f.ping = (int)(ms_now() - s->t0);
        int dup = 0; /* (a server heard twice: by the broadcast and on this PC, or from two masters) */
        for (int i = 0; i < s->n; i++) {
            LobbyListing *e = &s->found[i];
            if (e->port != f.port || strcmp(e->name, f.name) || strcmp(e->host, f.host)) continue;
            dup = 1;
            /* two masters' addresses: the public one. A master on the host's own network (the user's NAS) sees the host
             * through the router's loopback, as 192.168.0.1, and answered first: joining that, the router, failed */
            if (addr_private(e->addr) && !addr_private(f.addr)) {
                char who[sizeof e->who];
                memcpy(who, e->who, sizeof who);
                int ping = e->ping;
                *e = f;
                e->ping = ping;
                if (!e->who[0]) memcpy(e->who, who, sizeof who);
            }
            /* the players from whichever master kept them (an older master cuts a listing before its names) */
            if (!e->who[0] && f.who[0]) memcpy(e->who, f.who, sizeof e->who);
        }
        if (!dup && s->n < 32) s->found[s->n++] = f;
    }
    /* a broadcast lost on Wi-Fi is not sent again by it: asked again each 0.7 s, 5 times in all (a server heard before is
     * known: its first answer's kept) */
    if (s->lan && s->asks < 5 && ms_now() - s->t0 >= 700) lan_ask(s);
#ifdef __ANDROID__
    if (s->retry_count && s->online < 0 && !s->n && ms_now() - s->t0 >= 1400) {
        uint8_t ask[6] = {MASTER_CHANNEL, MASTER_LIST};
        put32(ask + 2, lobby_build_id());
        s->t0 = ms_now();
        for (int i = 0; i < s->retry_count; i++)
            udp_send_to(s->u, s->retry_addr[i], s->retry_port[i], ask, 6);
        s->retry_count = 0;
        fprintf(stderr, "network: no master reply yet, retried list request\n");
    }
#endif
    int n = s->n < max ? s->n : max < 0 ? 0 : max;
    if (out && n > 0) memcpy(out, s->found, sizeof *out * (size_t)n);
    return n;
}
void lobby_lan_search_free(LanSearch *s)
{
    if (!s) return;
    udp_close(s->u);
    free(s);
}

/* ---- each frame ---- */
void lobby_poll(Lobby *l, uint32_t now_ms)
{
    l->now = now_ms;
    late_go(l);
    back_tick(l);
    if (l->host) lan_answer(l);
    uint8_t buf[2600];
    char addr[48];
    uint16_t port;
    int from, n;
    while ((n = udp_poll(l->udp, &from, addr, &port, buf, sizeof buf)) > 0) {
        if (cut_now()) continue;
        if (buf[0] == MASTER_CHANNEL) {
            master_packet(l, buf, n);
        } else if (buf[0] == CH_HELLO) {
            if (l->host) host_hello(l, from, addr, port, buf + 1, n - 1);
            else if (from == 0 && l->node < 0) client_hello(l, buf + 1, n - 1);
        } else if (from >= 0 && buf[0] == CH_LOBBY && l->ses) {
            ses_receive(l->ses, from, buf + 1, n - 1, now_ms);
        } else if (from >= 0 && buf[0] == CH_MATCH && l->match) {
            l->match(l->match_ctx, from, buf + 1, n - 1, now_ms);
        }
    }
    if (!l->host && l->status == LOBBY_CONNECTING && l->node < 0) { /* asking in */
        if (!l->hello_first_ms) l->hello_first_ms = now_ms ? now_ms : 1;
        if (now_ms - l->hello_first_ms > HELLO_GIVE_UP_MS) { l->status = LOBBY_LOST; return; }
        if (!l->hello_ms || now_ms - l->hello_ms >= HELLO_EVERY_MS) {
            l->hello_ms = now_ms ? now_ms : 1;
            char a[48];
            /* no answer a while (introductions too): the host's router lets nothing through; through the relay */
            if (l->masters && now_ms - l->hello_first_ms > RELAY_AFTER_MS && !udp_relayed(l->udp, 0) && udp_node_addr(l->udp, 0, a)) {
                udp_relay_to(l->udp, a, udp_node_port(l->udp, 0));
                fprintf(stderr, "lobby: no answer from %s directly: through the master's relay\n", a);
            }
            if (l->masters && udp_node_addr(l->udp, 0, a)) master_punch(l, a, udp_node_port(l->udp, 0)); /* (behind a router) */
            hello_send(l);
        }
        return;
    }
    master_tick(l);
    if (!l->ses) return;
    RbInput none[RB_MAX_SLOTS];
    memset(none, 0, sizeof none);
    ses_set_patient(l->ses, l->view.match_on); /* (a match on: its loads silent for seconds; its own session times the players) */
    ses_step(l->ses, none, now_ms); /* (idle: who is there) */
    if (l->host) {
        if (l->node >= 0 && l->node < SES_MAX_NODES && !l->view.m[l->node].plat[0]) { /* (the host's own: where it plays) */
            uint8_t wb[5];
            put_where(wb);
            get_where(wb, &l->view.m[l->node]);
            l->dirty = 1;
        }
        for (int n2 = 0; n2 < SES_MAX_NODES; n2++) {
            if (n2 == l->node) continue;
            int present = ses_present(l->ses, n2);
            if (present && !l->view.m[n2].addr[0]) { /* (its address for every machine: host migration) */
                if (udp_node_addr(l->udp, n2, l->view.m[n2].addr)) { l->view.m[n2].port = udp_node_port(l->udp, n2); l->dirty = 1; }
            }
            if (present && l->pending_ms[n2]) { l->view.m[n2].id = l->pending_id[n2]; l->dirty = 1; }
            if (present) l->pending_ms[n2] = 0;
            else if (l->pending_ms[n2] && now_ms - l->pending_ms[n2] > PENDING_MS) { /* given out, never came */
                l->pending_ms[n2] = 0;
                udp_forget_node(l->udp, n2);
            }
            if (!l->was_present[n2] && present) l->joined_ms[n2] = now_ms ? now_ms : 1;
            if (l->was_present[n2] && !present) { /* left */
                if (l->dedicated && n2 == l->view.owner) l->own_left_ms = now_ms ? now_ms : 1, l->own_left_id = l->view.m[n2].id;
                memset(&l->view.m[n2], 0, sizeof l->view.m[n2]);
                l->joined_ms[n2] = 0;
                udp_forget_node(l->udp, n2);
                l->dirty = 1;
            }
            if (present != l->was_present[n2]) l->wrong_kind[n2] = 0;
            l->was_present[n2] = present;
        }
        owner_choose(l);
        if (l->dirty && now_ms - l->sent_ms >= STATE_EVERY_MS) send_state(l);
        if (now_ms - l->pings_ms >= PINGS_EVERY_MS) { /* each machine's round trip to the host (the host's own: 0) */
            l->pings_ms = now_ms;
            uint8_t m[1 + 2 * SES_MAX_NODES];
            m[0] = L_PINGS;
            for (int n2 = 0; n2 < SES_MAX_NODES; n2++) {
                int ms = n2 == l->node ? 0 : ses_rtt(l->ses, n2);
                l->view.m[n2].ping = (uint16_t)(ms > 0xFFFF ? 0xFFFF : ms);
                m[1 + 2 * n2] = (uint8_t)l->view.m[n2].ping;
                m[2 + 2 * n2] = (uint8_t)(l->view.m[n2].ping >> 8);
            }
            for (int n2 = 0; n2 < SES_MAX_NODES; n2++)
                if (n2 != l->node && l->view.m[n2].present) ses_app_send(l->ses, n2, m, (int)sizeof m);
        }
    } else if (l->status == LOBBY_IN || l->status == LOBBY_CONNECTING) {
        uint32_t watchers = 0; /* (the spectators' machines: the next host only if no player's is left, session.c) */
        for (int n2 = 0; n2 < SES_MAX_NODES; n2++)
            if (l->view.m[n2].present && lobby_node_watches(&l->view.m[n2], n2, lobby_host_node(l))) watchers |= 1u << n2;
        ses_set_watchers(l->ses, watchers);
        int h = ses_host(l->ses);
        if (h != l->host_node) { /* the host left: the machine there longest carries on as the host (session.c) */
            int old = l->host_node;
            memset(&l->view.m[old], 0, sizeof l->view.m[old]);
            l->host_node = h;
            l->migrated_ms = now_ms ? now_ms : 1;
            if (h >= SES_SPEC_FIRST) { l->status = LOBBY_LOST; return; } /* (only spectators left: the server is over) */
            fprintf(stderr, "lobby: the host (machine %d) left; machine %d is the host now%s\n", old, h, h == l->node ? " (this one)" : "");
            if (h == l->node) { /* this machine: the host now */
                l->host = 1;
                l->view.m[l->node].present = 1;
                ses_host_offer_slots(l->ses, ~1u); /* (machines joining from now on: a slot each, as the first host's) */
                if (!l->lan) l->lan = udp_open(lan_port(), l->loopback ? UDP_LOOPBACK : 0);
                l->listing.port = udp_port(l->udp);
                snprintf(l->listing.name, sizeof l->listing.name, "%s", l->view.server);
                snprintf(l->listing.host, sizeof l->listing.host, "%s", l->mine[0].name);
                for (int n = 0; n < SES_MAX_NODES; n++) l->was_present[n] = l->view.m[n].present;
                l->dirty = 1;
            }
        }
    }
    ses_send(l->ses, now_ms);
}

/* ---- this machine's choices; the host's ---- */
static void spectate_changed(Lobby *l);
void lobby_set_spectate(Lobby *l, int on) { l->spectate = on ? 0xFF : 0; spectate_changed(l); }
void lobby_set_spectate_player(Lobby *l, int i, int on)
{
    if (i < 0 || i >= LOBBY_LOCAL_MAX) return;
    if (on) l->spectate |= 1 << i;
    else l->spectate &= ~(1 << i);
    spectate_changed(l);
}
void lobby_set_assist(Lobby *l, int on)
{
    if (l->assist == (on != 0)) return;
    l->assist = on != 0;
    if (l->node >= 0 && l->node < SES_MAX_NODES) l->view.m[l->node].assist = (uint8_t)l->assist; /* (shown at once) */
    if (l->host) l->dirty = 1;
    else if (l->ses && l->node >= 0) send_info(l);
}
int lobby_spectate_mask(const Lobby *l) { return l->spectate & ((1 << l->count) - 1); }
static void spectate_changed(Lobby *l)
{
    if (l->host) {
        if (l->node >= 0 && l->node < SES_MAX_NODES) l->view.m[l->node].spectate = (uint8_t)l->spectate;
        l->dirty = 1;
    } else if (l->ses && l->node >= 0) {
        if (l->node < SES_MAX_NODES) l->view.m[l->node].spectate = (uint8_t)l->spectate; /* (shown at once) */
        send_info(l);
    }
}
int lobby_spectating(const Lobby *l) { return l->count && (l->spectate & ((1 << l->count) - 1)) == (1 << l->count) - 1; }
void lobby_set_player(Lobby *l, int i, int car, int team, int ready)
{
    if (i < 0 || i >= l->count) return;
    LobbyPlayer *p = &l->mine[i];
    p->car = (int8_t)car;
    if (team != LOBBY_TEAM_KEEP) p->team = (int8_t)team;
    else if (l->node >= 0 && l->node < SES_MAX_NODES) p->team = l->view.m[l->node].p[i].team;
    p->ready = ready != 0;
    if (l->host) {
        l->view.m[l->node].p[i] = *p;
        l->dirty = 1;
    } else if (l->ses && l->node >= 0) {
        uint8_t m[5] = {L_SET, (uint8_t)i, (uint8_t)car, (uint8_t)team, (uint8_t)(ready != 0)};
        ses_app_send(l->ses, l->host_node, m, 5);
        l->view.m[l->node].p[i] = *p; /* (shown at once; the host's lobby confirms it) */
    }
}

void lobby_set_paint(Lobby *l, int i, int paint)
{
    if (i < 0 || i >= l->count || l->mine[i].paint == (int8_t)paint) return;
    l->mine[i].paint = (int8_t)paint;
    if (l->node >= 0 && l->node < SES_MAX_NODES) l->view.m[l->node].p[i].paint = (int8_t)paint;
    if (l->host) l->dirty = 1;
    else if (l->ses && l->node >= 0) {
        uint8_t m[3] = {L_PAINT, (uint8_t)i, (uint8_t)paint};
        ses_app_send(l->ses, l->host_node, m, 3);
    }
}
void lobby_set_skin(Lobby *l, int i, int skin)
{
    if (i < 0 || i >= l->count || l->mine[i].skin == (int16_t)skin) return;
    l->mine[i].skin = (int16_t)skin;
    if (l->node >= 0 && l->node < SES_MAX_NODES) l->view.m[l->node].p[i].skin = (int16_t)skin;
    if (l->host) l->dirty = 1;
    else if (l->ses && l->node >= 0) {
        uint8_t m[4] = {L_SKIN, (uint8_t)i, (uint8_t)skin, (uint8_t)((uint16_t)skin >> 8)};
        ses_app_send(l->ses, l->host_node, m, 4);
    }
}
void lobby_on_ext(Lobby *l, void (*fn)(void *, int, const uint8_t *, int), void *ctx) { l->ext = fn; l->ext_ctx = ctx; }
void lobby_on_spec(Lobby *l, void (*fn)(void *, int, const uint8_t *, int), void *ctx) { l->spec = fn; l->spec_ctx = ctx; }
void lobby_ext_send(Lobby *l, int to, const void *data, int len) { if (l->ses && to >= 0 && to != l->node) ses_app_send(l->ses, to, data, len); }

void lobby_set_max_players(Lobby *l, int max) { l->max_players = max; }
void lobby_set_picture(Lobby *l, int i, int picture) /* (before joining: it goes with this machine's players) */
{
    if (!l || i < 0 || i >= l->count) return;
    l->mine[i].picture = (int16_t)picture;
    if (l->node >= 0 && l->node < SES_MAX_NODES) l->view.m[l->node].p[i].picture = (int16_t)picture;
    if (l->host) l->dirty = 1;
}
void lobby_set_online_id(Lobby *l, int i, const uint8_t id[8]) /* (before joining: it goes with this machine's players) */
{
    if (!l || i < 0 || i >= l->count) return;
    memcpy(l->mine[i].online_id, id, 8);
    if (l->node >= 0 && l->node < SES_MAX_NODES) memcpy(l->view.m[l->node].p[i].online_id, id, 8);
    if (l->host) l->dirty = 1;
}
void lobby_set_table(Lobby *l, int i, const uint8_t table[128])
{
    if (i < 0 || i >= l->count || !memcmp(l->mine[i].table, table, 128)) return;
    memcpy(l->mine[i].table, table, 128);
    int me = l->node;
    if (me >= 0 && me < SES_MAX_NODES) memcpy(l->view.m[me].p[i].table, table, 128);
    if (l->host) l->dirty = 1;
    else if (l->ses && l->node >= 0) {
        uint8_t m[2 + 128] = {L_TABLE, (uint8_t)i};
        memcpy(m + 2, table, 128);
        ses_app_send(l->ses, l->host_node, m, (int)sizeof m);
    }
}
void lobby_set_vote(Lobby *l, int i, int round, int choice)
{
    if (i < 0 || i >= l->count) return;
    l->mine[i].vote = (int8_t)choice;
    l->mine[i].vote_round = (uint8_t)round;
    int me = l->node;
    if (me >= 0 && me < SES_MAX_NODES) { l->view.m[me].p[i].vote = (int8_t)choice; l->view.m[me].p[i].vote_round = (uint8_t)round; }
    if (l->host) l->dirty = 1;
    else if (l->ses && l->node >= 0) {
        uint8_t m[4] = {L_VOTE, (uint8_t)i, (uint8_t)round, (uint8_t)choice};
        ses_app_send(l->ses, l->host_node, m, 4);
    }
}
void lobby_set_team(Lobby *l, int node, int i, int team)
{
    if (!l->host || node < 0 || node >= SES_MAX_NODES || i < 0 || i >= l->view.m[node].count) return;
    l->view.m[node].p[i].team = (int8_t)team;
    if (node == l->node) l->mine[i].team = (int8_t)team;
    l->dirty = 1;
}

void lobby_set_settings(Lobby *l, const void *data, int len)
{
    if (!l->host || len < 0 || len > LOBBY_SETTINGS_MAX) return;
    if (len == l->view.settings_len && !memcmp(l->view.settings, data, (size_t)len)) return;
    memcpy(l->view.settings, data, (size_t)len);
    l->view.settings_len = len;
    l->dirty = 1;
}

void lobby_start(Lobby *l, uint32_t seed, int delay, const int8_t car[SES_MAX_NODES])
{
    if (!l->host) return;
    if (l->dirty) send_state(l); /* (the lobby as it starts: everyone the same) */
    LobbyStart s;
    memset(&s, 0, sizeof s);
    s.seed = seed;
    s.delay = (uint8_t)delay;
    memset(s.first, 0xFF, sizeof s.first);
    int h = 0, order[SES_MAX_NODES], no = lobby_start_order(l->view.m, lobby_host_node(l), order);
    for (int k = 0; k < no; k++) { /* (a spectators' machine: none of the start's players; it watches. A spectating host's
                                    * last: lobby_start_order) */
        int n = order[k];
        for (int i = 0; i < l->view.m[n].count; i++) /* (a split screen's spectators: a car each, parked out) */
            if (lobby_player_spectates(&l->view.m[n], i) && h + i < 32) s.spec |= 1u << (h + i);
        s.first[n] = (uint8_t)h;
        h += l->view.m[n].count;
    }
    s.humans = (uint8_t)h;
    memcpy(s.car, car, SES_MAX_NODES);
    memset(s.skin, -1, sizeof s.skin);
    for (int n = 0; n < SES_MAX_NODES; n++) /* (each human's skin: their choice, kept only with their own car) */
        for (int i = 0; s.first[n] != 0xFF && i < l->view.m[n].count && s.first[n] + i < SES_MAX_NODES; i++)
            if (l->view.m[n].p[i].car >= 0 && l->view.m[n].p[i].car == car[s.first[n] + i]) s.skin[s.first[n] + i] = l->view.m[n].p[i].skin;
    uint8_t m[1 + 4 + 2 + 4 * SES_MAX_NODES + 4], *w = m;
    *w++ = L_START;
    w = put32(w, s.seed);
    *w++ = s.delay;
    *w++ = s.humans;
    memcpy(w, s.first, SES_MAX_NODES);
    w += SES_MAX_NODES;
    memcpy(w, s.car, SES_MAX_NODES);
    w += SES_MAX_NODES;
    for (int n = 0; n < SES_MAX_NODES; n++) *w++ = (uint8_t)s.skin[n], *w++ = (uint8_t)((uint16_t)s.skin[n] >> 8);
    w = put32(w, s.spec);
    for (int n = 0; n < SES_MAX_NODES; n++)
        if (n != l->node && l->view.m[n].present) ses_app_send(l->ses, n, m, (int)(w - m));
    l->view.start = s;
    l->view.starts++;
}

void lobby_rejoin(Lobby *l, int node, int first)
{
    if (!l->host || node < 0 || node >= SES_MAX_NODES || node == l->node) return;
    LobbyStart *s = &l->view.start;
    for (int n = 0; n < SES_MAX_NODES; n++) if (s->first[n] == (uint8_t)first) s->first[n] = 0xFF; /* (its old node's) */
    s->first[node] = (uint8_t)first;
    uint8_t m[2 + 4 + 2 + 4 * SES_MAX_NODES + 4], *w = m;
    *w++ = L_REJOIN;
    *w++ = (uint8_t)node;
    w = put32(w, s->seed);
    *w++ = s->delay;
    *w++ = s->humans;
    memcpy(w, s->first, SES_MAX_NODES);
    w += SES_MAX_NODES;
    memcpy(w, s->car, SES_MAX_NODES);
    w += SES_MAX_NODES;
    for (int n = 0; n < SES_MAX_NODES; n++) *w++ = (uint8_t)s->skin[n], *w++ = (uint8_t)((uint16_t)s->skin[n] >> 8);
    w = put32(w, s->spec);
    for (int n = 0; n < SES_MAX_NODES; n++)
        if (n != l->node && l->view.m[n].present) ses_app_send(l->ses, n, m, (int)(w - m));
}
void lobby_watch(Lobby *l, int node) { lobby_rejoin(l, node, 0xFF); } /* (first 0xFF: none of the start's players) */
int lobby_rejoining(const Lobby *l) { return l->rejoin; }
void lobby_set_humans(Lobby *l, int humans) /* (host) the match's players, more of them (one dropping in): sent with
                                             * lobby_rejoin */
{
    if (l->host && humans > 0 && humans <= SES_MAX_NODES) l->view.start.humans = (uint8_t)humans;
}
void lobby_set_car(Lobby *l, int h, int car) /* (host) human h's car in the match's start (one dropping in) */
{
    if (l->host && h >= 0 && h < SES_MAX_NODES) l->view.start.car[h] = (int8_t)car, l->view.start.skin[h] = -1;
}
int lobby_node_relayed(const Lobby *l, int node) { return udp_relayed(l->udp, node); }
void lobby_on_voice(Lobby *l, SesVoiceFn fn, void *ctx) { l->voice = fn; l->voice_ctx = ctx; }
void lobby_voice_send(Lobby *l, uint16_t seq, const uint8_t *data, int len) { if (l->ses) ses_send_voice(l->ses, seq, data, len, l->now); }
void lobby_rejoin_done(Lobby *l) { l->rejoin = 0; }
void lobby_set_match_on(Lobby *l, int on)
{
    if (!l || l->view.match_on == (on != 0)) return;
    l->view.match_on = on != 0;
    l->dirty = 1;
    if (getenv("TM2PC_NET_DEBUG")) fprintf(stderr, "lobby: the host in a match: %d\n", on);
}
void lobby_test_machine(Lobby *l, uint32_t id) { l->test_machine = id; }
uint32_t lobby_machine_id(void)
{
    static uint32_t id;
    if (!id) id = ((uint32_t)ms_now() * 2654435761u) ^ (uint32_t)(uintptr_t)&id ^ 0x9E3779B9u;
    return id ? id : 1;
}
void lobby_kick(Lobby *l, int node) /* (host) removed now; they may join again at once (the user's 2026-12-02) */
{
    if (!l->host || node < 0 || node == l->node || node >= SES_MAX_NODES || !ses_present(l->ses, node)) return;
    ses_kick(l->ses, node, l->now);
}
void lobby_ban(Lobby *l, int node) /* (host) removed, and kept out of this server for 3 hours (while it runs) */
{
    if (!l->host || node < 0 || node == l->node || node >= SES_MAX_NODES || !ses_present(l->ses, node)) return;
    int k = l->ban_n < BANNED_MAX ? l->ban_n++ : 0; /* (full: the oldest replaced) */
    memset(&l->ban[k], 0, sizeof l->ban[k]);
    udp_node_addr(l->udp, node, l->ban[k].addr);
    l->ban[k].machine = l->view.m[node].id;
    for (int i = 0; i < l->view.m[node].count && i < LOBBY_LOCAL_MAX; i++) memcpy(l->ban[k].ids[l->ban[k].nids++], l->view.m[node].p[i].online_id, 8);
    l->ban[k].until = (l->now ? l->now : 1) + BAN_MS;
    fprintf(stderr, "lobby: machine %d banned for 3 hours\n", node);
    ses_kick(l->ses, node, l->now);
}

void lobby_chat(Lobby *l, const char *text)
{
    if (!l->ses) return;
    ses_chat(l->ses, text);
    on_chat(l, l->node, text); /* (the session sends it to the others: this machine's own line shown here) */
}
void lobby_kick_vote(Lobby *l, int node) { if (l->ses) ses_kick_vote(l->ses, node, l->now); }
int lobby_kick_progress(const Lobby *l, int *target, int *yes, int *needed, int *state, uint32_t *at)
{
    if (!l->kick.at) return 0;
    if (target) *target = l->kick.target;
    if (yes) *yes = l->kick.yes;
    if (needed) *needed = l->kick.needed;
    if (state) *state = l->kick.state;
    if (at) *at = l->kick.at;
    return 1;
}
/* line i of every line ever said (0 the first): kept only the last LOBBY_CHAT_LINES (lobby_chat_first). By position in
 * the kept ones, a full list gave nothing new: after 32 lines no one's chat showed (Tegu's, 2026-11-23: the countdown
 * alone says 6 a match) */
int lobby_chat_lines(const Lobby *l, int i, int *speaker, const char **text)
{
    int k = i - (l->chat_total - l->chat_n);
    if (k < 0 || k >= l->chat_n) return 0;
    if (speaker) *speaker = l->chat[k].speaker;
    if (text) *text = l->chat[k].text;
    return 1;
}
int lobby_chat_first(const Lobby *l) { return l->chat_total - l->chat_n; } /* (the oldest line kept) */
