/* A server's mods: the list, downloading the ones a machine lacks, a player's skin across machines (lobby_mods.c). */
#ifndef TM2_NET_LOBBY_MODS_H
#define TM2_NET_LOBBY_MODS_H
#include <stdint.h>
#include "lobby.h"

enum { LOBBY_MODS_MAX = 256 }; /* a server's mods (32 until v1.1.3, 96 until v1.1.34; the list's message, 157 bytes a mod
                                * at most (173 with the version), fits SES_APP_MAX). A host with more on cannot start the server (the user's 2026-12-25) */
enum { LOBBY_CARS_MAX = 128 }; /* of them skins and vehicles: the decomp's TM2_PORT_MOD_CARS (car numbers 0x20 + m), car
                                * select's most; more on, the host cannot start the server either */
enum { LOBBY_MODS_NONE, LOBBY_MODS_WAITING /* for the host's list */, LOBBY_MODS_ASK /* some missing: ask the player */,
       LOBBY_MODS_DOWNLOADING, LOBBY_MODS_READY, LOBBY_MODS_FAILED };
typedef struct {
    uint8_t kind;            /* MOD_* (mods/mods.h) */
    uint8_t base;            /* a skin's or a vehicle's car (0..14; since v1.1.39: a skin that is not downloaded is that car) */
    char id[48], uid[40], name[64], version[16]; /* (version: its mod.ini's, words only; listed since v1.1.34) */
    uint64_t fingerprint;
    uint32_t bytes;
} LobbyMod;

void lobby_mods_attach(Lobby *l); /* after hosting or joining (the host's mods that are on become the server's) */
void lobby_mods_detach(void);     /* leaving: Options > Mods' switches again */
void lobby_mods_frame(void);      /* each frame while in a server (the host sends the list and the files) */
int lobby_mods_count(void);
int lobby_mods_on_count(void);
int lobby_mods_cars_on_count(void); /* of them the skins and vehicles */ /* this PC's mods a server of its would list (skins, vehicles, arenas, tournaments that are
                               * on): over LOBBY_MODS_MAX it cannot host (Create server grayed) */
const LobbyMod *lobby_mods_get(int i);
int lobby_mods_missing(long *bytes);  /* the server's mods this machine lacks and would get (count, their size) */
int lobby_mods_missing_one(int i);    /* mod i is one of them */
int lobby_mods_tally(int kind, int *total); /* the server's mods of a kind (MOD_*, -1 all): how many are here, of how many */
int lobby_mods_skins(void);           /* its skins are downloaded: Options > Mods > Download Skins, or the choice for this server */
void lobby_mods_set_skins(int on);    /* that choice (before the download) */
void lobby_mods_download(long limit); /* the player agreed: get them (limit: bytes, 0 none) */
int lobby_mods_state(long *done, long *total, const char **reason);
/* a dedicated server's mods from the player hosting it (their mods that are on, sent up once they host it) */
void lobby_mods_set_upload_limit(long bytes); /* (a dedicated server, at its start) bytes a host may send up (0 none);
                                               * the ones a run before left are deleted */
void lobby_mods_uploads_clear(void);          /* (a dedicated server, nobody left) the ones sent up deleted */
const char *lobby_mods_note(void);            /* (a player) the server's word about them, once (NULL none) */
int lobby_mods_skin_index(int number); /* a local car number's skin: its index in the server's list, -1 */
int lobby_mods_skin_number(int index); /* that index's skin here: a local car number, -1 */
#endif
