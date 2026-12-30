/* A server's lobby (docs/ONLINE_PLAN.md, docs/NETWORK_MENUS.md): the host and the machines that joined it, over one UDP
 * socket a machine. The host owns the lobby: the game's settings, every machine's players with their cars, teams and
 * ready marks; it sends the whole lobby to everyone when it changes. A machine sends only its own players' choices
 * (car, team, ready), and leaves; the host starts the match (L_START: the machines, each one's players, the seed),
 * and every machine then runs it (net/game_tm2.c).
 *
 * On the socket, the first byte of every packet is its channel: the handshake (a machine asks in and gets its node
 * number, or a refusal: another build, full, banned), the lobby's session (session.c, idle: presence, chat, vote
 * kick, the lobby's own messages through ses_app_send) and the match's session (game_tm2.c's, passed through). */
#ifndef TM2_NET_LOBBY_H
#define TM2_NET_LOBBY_H
#include <stdint.h>
#include "session.h"

enum {
    LOBBY_PORT = 27520,      /* the default port (LAN, and the port a host forwards) */
    LOBBY_LOCAL_MAX = 4,     /* players on one machine (split screen) */
    LOBBY_NAME = 17, /* (a profile name's 16 letters, PROFILE_NAME_MAX, and its end: 16 had room for 15) */
    LOBBY_SETTINGS_MAX = 8192,
    LOBBY_CHAT_LINES = 32,
};
enum { LOBBY_CONNECTING, LOBBY_IN, LOBBY_REFUSED_BUILD, LOBBY_REFUSED_FULL, LOBBY_REFUSED_BANNED, LOBBY_LOST, LOBBY_KICKED,
       LOBBY_REFUSED_PASSWORD, LOBBY_REFUSED_OWNS /* (a pool's free dedicated server: this machine hosts another one) */,
       LOBBY_REFUSED_SPECTATORS /* (asked in to spectate: no spectator slot free, or the host has none) */,
       LOBBY_REFUSED_PROFILE /* (its player's online profile plays here already, on another device) */ };

typedef struct {
    char name[LOBBY_NAME];
    int8_t car;     /* -1: not chosen (random) */
    int8_t team;    /* -1: none */
    uint8_t ready;
    int8_t vote;    /* the next match's vote: a card (-1 none) */
    uint8_t vote_round; /* of that vote (an older one's does not count) */
    uint8_t table[128]; /* their button table (action -> button: their layout and own buttons; every machine uses it) */
    uint8_t online_id[8]; /* their profile online (net/friends.h: a friend code; all 0: a guest) */
    int16_t skin;   /* their car's skin: an index in the server's mod list (net/lobby_mods.c), -1 the car's own */
    int8_t paint;   /* their car's color in a game without teams (vplus/car_paint.h), -1 its own look */
    int16_t picture; /* their profile's picture (the lobby's portrait), -1 none (their car's) */
} LobbyPlayer;
typedef struct {
    uint8_t present, count;
    LobbyPlayer p[LOBBY_LOCAL_MAX];
    char addr[16];      /* where the host hears it (a.b.c.d) and its port: every machine knows every other's, so any of */
    uint16_t port;      /* them can take over as the host (host migration) */
    uint32_t id;        /* the machine's own number (this run of the game): a machine dropped and back is known again */
    uint16_t ping;      /* its round trip to the host, ms, as the host measures it (the host: 0; 0 too: not known yet) */
    char region[3];     /* its continent, 2 letters (NA, SA, EU, AF, AS, OC; "" not known): from its Windows region */
    char plat[4];       /* its platform, up to 3 letters (PC) */
    uint8_t spectate;   /* which of its players only watch (bit i: its player i): all of them, the machine in no match's
                         * start (no car); some (split screen), each one's car parked out from every round's start
                         * (LobbyStart.spec): no team, not on the scoreboard, never back (the user's 2026-11-25) */
    uint8_t assist;     /* its High Ping Assist on (Options > Online): with a high ping, its ping shown blue */
    char spec[LOBBY_NAME]; /* a spectator's machine (node SES_SPEC_FIRST..; count 0: no player): its name */
    uint8_t spec_id[8];    /* ... its profile online (all 0: a guest) */
} LobbyMachine;
/* every one of a machine's players spectating: the machine watches, in no match's start */
static inline int lobby_machine_watches(const LobbyMachine *m)
{
    unsigned all = m->count ? (1u << m->count) - 1u : 0u;
    return m->count && (m->spectate & all) == all;
}
/* machine n of a lobby whose host is node host: watching (in no match's start). Never the host's: it is the match the
 * others follow, so a spectating host's players are parked out each round as a split screen's spectators (a car each,
 * no team, not on the scoreboard; the user's 2026-11-27) */
static inline int lobby_node_watches(const LobbyMachine *m, int n, int host) { return n != host && lobby_machine_watches(m); }
static inline int lobby_player_spectates(const LobbyMachine *m, int i) { return i >= 0 && i < 8 && ((m->spectate >> i) & 1); }
/* a match's machines in the start's order (their humans numbered in it): every present machine that plays, by node, and
 * a host whose players all spectate last. Human 1 is then a player's, not a parked spectator's (the game's own won test
 * reads human 1's record; the user's host spectating, 2026-11-28). Returns how many */
static inline int lobby_start_order(const LobbyMachine m[], int host, int order[])
{
    int n = 0, host_last = host >= 0 && host < SES_MAX_NODES && m[host].present && lobby_machine_watches(&m[host]);
    for (int k = 0; k < SES_MAX_NODES; k++)
        if (m[k].present && m[k].count && !lobby_node_watches(&m[k], k, host) && !(host_last && k == host)) order[n++] = k;
    if (host_last && m[host].count) order[n++] = host;
    return n;
}

/* this PC's continent (lobby_region: its Windows region's country, as a continent; "" not known) and platform */
const char *lobby_region(void);
const char *lobby_platform(void);
typedef struct {
    uint32_t seed;
    uint8_t delay;                       /* input delay (steps) */
    uint8_t humans;                      /* every machine's players, in node order */
    uint8_t first[SES_MAX_NODES];        /* each machine's first player's human index (0xFF: none) */
    int8_t car[SES_MAX_NODES];           /* each human's car (the host's pick for a random one) */
    int16_t skin[SES_MAX_NODES];         /* each human's skin (the server's mod list's index, -1 none) */
    uint32_t spec;                       /* the humans (bit h) who only watch: a split screen's spectators, their cars
                                          * parked out at every round's start (vplus/fixes.c spectators_frame) */
} LobbyStart;
typedef struct {
    uint32_t seq;                        /* changes with every update the host sends */
    char server[32];
    int settings_len;
    uint8_t settings[LOBBY_SETTINGS_MAX];/* the game's settings, as the UI packs them (opaque here) */
    LobbyMachine m[SES_MAX_NODES];       /* by node; node 0 the host */
    uint32_t starts;                     /* matches started: a new value = L_START arrived, `start` holds it */
    uint8_t match_on;                    /* the host is in a match (a machine waiting to come back: over, the lobby) */
    int8_t owner;                        /* a dedicated server's: the machine in charge (-1 none; lobby_set_dedicated) */
    uint8_t spec_slots;                  /* the spectators' slots (the host's setting, 0..SES_SPECTATORS_MAX) */
    LobbyStart start;
} LobbyView;

typedef struct Lobby Lobby;
/* a match on: a vote to go back to the lobby (any machine calls it; more than half the machines yes: the match ends) */
enum { LOBBY_BACK_NONE, LOBBY_BACK_RUNNING, LOBBY_BACK_PASSED, LOBBY_BACK_FAILED };
void lobby_back_vote(Lobby *l, int yes);   /* this machine's: none running, a yes calls one */
/* the vote's state (LOBBY_BACK_*); its caller (node), yes and no (machines), needed; *mine: this machine has voted */
int lobby_back_progress(const Lobby *l, int *caller, int *yes, int *no, int *needed, int *mine);
void lobby_back_clear(Lobby *l);           /* (back in the lobby) none */
int lobby_back_counts(const Lobby *l, int *total, int *secs); /* the machines that may vote; its seconds left */
/* this machine's players: spectators (watching every match, never playing) or players; and as it is now */
void lobby_set_spectate(Lobby *l, int on);
void lobby_set_spectate_player(Lobby *l, int i, int on); /* one of this machine's players (split screen) */
int lobby_spectating(const Lobby *l);      /* every one of this machine's players (the machine watches) */
int lobby_spectate_mask(const Lobby *l);   /* which of them (bit i: player i) */
/* names: count of LOBBY_NAME-byte names (this machine's players); loopback: this PC only (tests: no firewall prompt) */
Lobby *lobby_host(uint16_t port, int loopback, const char *server, int count, const char (*names)[LOBBY_NAME]);
Lobby *lobby_join(const char *host, uint16_t port, int loopback, int count, const char (*names)[LOBBY_NAME]);
void lobby_free(Lobby *l);
/* each frame (menus, and while a match waits): the packets in (the match's to its handler), the lobby's out */
void lobby_poll(Lobby *l, uint32_t now_ms);
int lobby_status(const Lobby *l);
/* Spectators (docs: net/spectate.h): a machine that only watches, on a slot of its own (not one of the players' room).
 * lobby_set_spectator: right after lobby_join, this machine asks in as one; lobby_set_spec_slots: (host) how many. */
void lobby_set_spectator(Lobby *l);
int lobby_switch(Lobby *l, int watch); /* (a machine in the server, not the host) out of its place and into a spectator's
                                        * (watch), or back: 0 if it cannot now; no such place free by then: its old kind again */
int lobby_switching(const Lobby *l);
int lobby_spectator(const Lobby *l);
void lobby_set_spec_slots(Lobby *l, int n);
int lobby_spectators(const Lobby *l); /* the spectators there now */
/* node n's name as the others see it: its first player's, or the spectator's (NULL: nobody's) */
const char *lobby_node_name(const Lobby *l, int n);
int lobby_rel_pending(const Lobby *l, int node); /* its messages not acked yet (net/spectate.c's pace) */
void lobby_set_assist(Lobby *l, int on); /* this machine's High Ping Assist setting, told to the others */
int lobby_node(const Lobby *l);          /* this machine's node (-1 before it is in) */
void lobby_ban(Lobby *l, int node);      /* (host) removed and kept out 3 hours (this server's run); lobby_kick: removed only */
void lobby_test_cut(int on);             /* tests: this machine's packets, both ways, lost */
int lobby_is_host(const Lobby *l);
uint16_t lobby_port(const Lobby *l);       /* this machine's game port (its socket's) */
int lobby_host_node(const Lobby *l);     /* the host's node (it changes when the host leaves: the machine there longest) */
/* the host left and another took over: the moment it did (0: never), the new host's node; the UI's notice */
uint32_t lobby_migrated_at(const Lobby *l, int *new_host);
const LobbyView *lobby_view(const Lobby *l);
/* this machine's players' choices (the host's go straight into the lobby) */
enum { LOBBY_TEAM_KEEP = -2 }; /* lobby_set_player's team: as the host's lobby has it (the host's is the only one; a
                                * machine sends a team only as its player chooses one) */
void lobby_set_player(Lobby *l, int local, int car, int team, int ready);
void lobby_set_paint(Lobby *l, int local, int paint); /* their car's color (vplus/car_paint.h), -1 its own look */
void lobby_set_skin(Lobby *l, int local, int skin); /* their car's skin (the server's mod list's index, -1 none) */
/* A dedicated server (docs/DEDICATED.md): one of the players is in charge of it, its owner, and runs it from their own
 * lobby as if it were their server. The host (the server) chooses the owner: the player machine there longest; when the
 * owner leaves, the next one; the owner may hand it to another (lobby_owner_ask(LOBBY_OWN_HAND)). The owner's asks go
 * to the host: the game's settings (the UI's packing) and Start, which the host's UI takes (lobby_owner_take); kicks,
 * bans and the hand-over, which the lobby does itself. Every machine sees the owner in LobbyView.owner. */
enum { LOBBY_OWN_SETTINGS = 1, LOBBY_OWN_START = 2, LOBBY_OWN_KICK = 3, LOBBY_OWN_BAN = 4, LOBBY_OWN_HAND = 5,
       LOBBY_OWN_SCRAMBLE = 6, /* (Scramble teams: the host's UI deals the teams, as its own button) */
       LOBBY_OWN_PICK = 7, /* (a match on: its choice where a host's is asked for, between a tournament's levels) */
       LOBBY_OWN_MAX = 16000 }; /* (LOBBY_OWN_MAX: the most bytes of one ask, or of the host's reply) */
void lobby_set_dedicated(Lobby *l, int on);  /* (host) a dedicated server: an owner chosen */
int lobby_owner(const Lobby *l);             /* the owner's node (-1 none) */
int lobby_is_owner(const Lobby *l);          /* this machine is the owner */
/* The owner may be a spectator (lobby_switch keeps it the owner: the user's 2026-12-20, an announcer). In a match, which it
 * is not in, the choices between a tournament's levels are then the first player's in it: the decider (else the owner) */
int lobby_decider(const Lobby *l);           /* its node (-1 none) */
int lobby_is_decider(const Lobby *l);
enum { LOBBY_PICK_BYTES = 4 };
int lobby_owner_pick(Lobby *l, uint8_t pick[LOBBY_PICK_BYTES]); /* (host) the owner's last LOBBY_OWN_PICK, taken: 1 */
void lobby_owner_ask(Lobby *l, int kind, const void *data, int len); /* (the owner) to the host; KICK/BAN/HAND: data a node byte */
int lobby_owner_take(Lobby *l, int *kind, void *data, int max); /* (host) the owner's next SETTINGS / SCRAMBLE / START ask; (the
                                                                 * owner) the host's reply (SETTINGS): its length (0: none) */
void lobby_owner_reply(Lobby *l, const void *data, int len); /* (host) to the owner: the server's settings as they are
                                                              * (the UI's packing; the owner's lobby_owner_take) */
void lobby_set_server_name(Lobby *l, const char *name); /* (host) the server's name, as every machine sees it */
/* messages of other modules (net/lobby_mods.c) on the lobby's reliable channel: first byte LOBBY_EXT_FIRST.. */
enum { LOBBY_SPEC = 48, /* (net/spectate.c's: lobby_on_spec) */ LOBBY_EXT_FIRST = 64 };
void lobby_on_spec(Lobby *l, void (*fn)(void *ctx, int from, const uint8_t *data, int len), void *ctx);
void lobby_on_ext(Lobby *l, void (*fn)(void *ctx, int from, const uint8_t *data, int len), void *ctx);
void lobby_ext_send(Lobby *l, int to, const void *data, int len);
/* (host) */
void lobby_set_settings(Lobby *l, const void *data, int len);
void lobby_set_team(Lobby *l, int node, int i, int team); /* a player's team (a joiner's: the host's balancing; it adopts it) */
void lobby_set_max_players(Lobby *l, int max); /* the players' room: a machine whose players do not fit is refused (full) */
/* this machine's player i votes for card `choice` of vote `round` (every player one vote; the tally: from the lobby) */
void lobby_set_vote(Lobby *l, int i, int round, int choice);
void lobby_set_table(Lobby *l, int i, const uint8_t table[128]); /* this machine's player i's button table */
void lobby_start(Lobby *l, uint32_t seed, int delay, const int8_t car[SES_MAX_NODES]);
/* (host) a machine back in the match on: its players the humans from `first` again (the start as it is, theirs
 * moved to its node; every machine told, that one goes in: its starts move on and lobby_rejoining is 1) */
void lobby_rejoin(Lobby *l, int node, int first);
/* (host) a machine new to the match on: in to watch it (no players of its own: its start's first stays 0xFF; it plays
 * from the next match's start, the user's 2026-11-11); lobby_rejoining is 1 there too */
void lobby_watch(Lobby *l, int node);
int lobby_rejoining(const Lobby *l);
void lobby_set_humans(Lobby *l, int humans);
void lobby_set_car(Lobby *l, int h, int car);
int lobby_node_relayed(const Lobby *l, int node); /* that machine reached through a master's relay */
/* voice chat (voice_io.c): this machine's frames out through the server's session; everyone else's in */
void lobby_on_voice(Lobby *l, SesVoiceFn fn, void *ctx);
void lobby_voice_send(Lobby *l, uint16_t seq, const uint8_t *data, int len);    /* (a machine) the start it has is a match on, to come back into */
void lobby_rejoin_done(Lobby *l);
void lobby_set_match_on(Lobby *l, int on);
void lobby_set_picture(Lobby *l, int i, int picture); /* this machine's player i's profile picture (before joining) */
void lobby_set_online_id(Lobby *l, int i, const uint8_t id[8]); /* this machine's player i's profile online (net/friends.h) */ /* (host) in a match or back in the lobby: every machine told */
uint32_t lobby_machine_id(void);        /* this run of the game's own number */
void lobby_test_machine(Lobby *l, uint32_t id); /* (tools/net_sim/lobby_test: several machines in one process, each its number) */
void lobby_kick(Lobby *l, int node);
/* chat and the vote to kick (session.c); the chat's lines kept for the UI, the newest last */
void lobby_chat(Lobby *l, const char *text);
void lobby_kick_vote(Lobby *l, int node);
/* the last kick vote's progress (SES_KICK_RUNNING / PASSED / FAILED, the votes for it and needed; at: when it was
 * last heard of); 0: none yet */
int lobby_kick_progress(const Lobby *l, int *target, int *yes, int *needed, int *state, uint32_t *at);
int lobby_chat_lines(const Lobby *l, int i, int *speaker, const char **text); /* i: of every line said (from 0); 0: not kept */
int lobby_chat_first(const Lobby *l); /* the oldest line kept (lobby_chat_lines' numbering) */
/* the match's channel: its transport, and its packets as they arrive */
NetTransport lobby_match_transport(Lobby *l);
void lobby_on_match(Lobby *l, void (*fn)(void *ctx, int from, const uint8_t *data, int len, uint32_t now_ms), void *ctx);
/* the build's identity: machines play together only with the same build (lockstep: the same code) */
uint32_t lobby_build_id(void);

/* LAN: a hosting machine answers the browser's broadcast (UDP_LAN_PORT) with its listing; the browser asks and
 * gathers the answers for wait_ms (loopback: this PC only, tests) */
typedef struct {
    char name[32], host[24], type[32];  /* the server, its host player, its game type's name */
    char addr[48];                      /* (found) where it answered from */
    uint16_t port;                      /* its game port */
    uint8_t players, max, game, arena, mode, playing;
    uint8_t mods;                       /* the server's mods (its skins and characters), how many */
    char mod_names[48];                 /* their names, ", " between, cut with "..." when longer. On a mod arena its
                                         * name first, and that name's length in the last byte (v1.1.29; an older browser
                                         * ends the names there, an older host has 0): no longer listing, so every master
                                         * and version takes it */
    char arena_name[48];                /* (found) the mod arena's name, "" not said */
    uint8_t same_build;                 /* (found) its build is this one (else it cannot be joined: an update) */
    uint8_t locked;                     /* a private server: joining needs its password (set by the lobby, lobby_set_password) */
    char region[3];                     /* the host's continent ("NA", "SA", "EU", "AF", "AS", "OC"; "" unknown) */
    char who[240];                      /* (set by the lobby) the players there, "name:team, ..." (team left out: none);
                                         * past the masters' first 160 bytes: an older master drops it */
    int ping;                           /* (found) ms */
    uint8_t ranked;                     /* (v1.1.0: set by the lobby, lobby_set_ranked) 0 not said (an older host; Co-op or
                                         * Survival with Ranked off), 1 Ranked, 2 Unranked */
    uint8_t pool;                       /* (set by the lobby, lobby_set_pool) a dedicated server of the shared pool: 2 free
                                         * (nobody on it), 1 in use; 0 any other server */
    uint8_t spectators, spec_slots;     /* (set by the lobby) the spectators there, and the slots for them */
} LobbyListing;
void lobby_set_listing(Lobby *l, const LobbyListing *info); /* (host) what the LAN browser shows; players kept by the lobby */
/* a private server's password (LOBBY_PASSWORD - 1 letters at most; "" none): the host's, needed to join it (else
 * LOBBY_REFUSED_PASSWORD); a joining machine's, sent with its hello (set right after lobby_join). Kept on every machine
 * that got in, so a new host (the old one left) asks the same. */
enum { LOBBY_PASSWORD = 24 };
void lobby_set_password(Lobby *l, const char *password);
void lobby_set_claims(Lobby *l, int (*fn)(const char *addr)); /* (a pool's) a check: that address hosts another dedicated
                                                                * server (refused when it would host this one too) */
void lobby_set_pool(Lobby *l, int on); /* (a dedicated server) one of the shared pool (docs/DEDICATED.md): in its listing */
void lobby_set_ranked(Lobby *l, int ranked); /* (host) the listing's ranked byte (LobbyListing.ranked) */
typedef struct LanSearch LanSearch;
LanSearch *lobby_lan_search(int loopback);                       /* the question sent */
int lobby_lan_results(LanSearch *s, LobbyListing *out, int max); /* each frame: the servers that answered so far */
int lobby_online_count(const LanSearch *s); /* the players online, as the masters count them (-1: none told) */
/* the internet's browser: the master server's list (net/master.h), its answers read as the LAN's (lobby_lan_results) */
LanSearch *lobby_master_search(const char *masters, int loopback); /* every master of the list ("host:port, ...") */
/* an internet server: the master server it is listed on (host) or known to (the others), introductions through it */
void lobby_set_masters(Lobby *l, const char *list); /* "host:port, host:port" (each listed on all of them) */
enum { MASTERS_MAX = 8 };
int masters_parse(const char *list, char addr[][48], uint16_t port[], int max);
/* The connection test (Options > Online): pings to every master for a while; the closest one's numbers (ping -1: none yet,
 * or no answer) */
typedef struct ConnTest ConnTest;
typedef struct { int ping, jitter, loss, spikes, seconds_left; } ConnResult;
ConnTest *lobby_conn_test_start(const char *masters, int loopback);
int lobby_conn_test_tick(ConnTest *t, ConnResult *r); /* 1: still testing */
void lobby_conn_test_end(ConnTest *t);
int lobby_handed_over(const Lobby *l); /* the last host change was a handover (Make host), not the host dropping */
void lobby_hand_over(Lobby *l, int node);                         /* (host) the server to that machine */
int lobby_handover_ready(const Lobby *l, char addr[48], uint16_t *port); /* (host) leave now, then join there */
void lobby_lan_search_free(LanSearch *s);
#endif
