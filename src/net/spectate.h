/* Online spectators: a machine that only watches (nodes SES_SPEC_FIRST.., net/session.h). It is in the server's lobby and
 * never in a match's session, so no player's step, window, re-sync, or vote waits for it. The match comes to it as a live
 * replay (vplus/replay.c): the battle's setup; its state at its first frame, only what differs from the spectator's own
 * load of it; then the frames' final inputs as they become known, played a moment behind the players.
 *
 * Every machine of the match keeps the battle on (in memory), so a new host goes on where the old one stopped. Only the
 * host sends, after the match's own packets, paced: SPEC_RATE bytes a second, all the spectators together. */
#ifndef TM2_NET_SPECTATE_H
#define TM2_NET_SPECTATE_H
#include <stddef.h>
#include <stdint.h>

/* ---- a match's machine (vplus/replay.c's recorder) ---- */
int spec_keep_on(void); /* a match on a server with spectator slots: its battles kept */
/* a battle's first frame: its setup (chunks, as a replay's file), the whole state (malloc'd: taken) and its frame */
void spec_battle_begin(const uint8_t *setup, size_t setup_n, uint8_t *raw, size_t raw_n, uint32_t frame);
/* frames final (a replay's 'F' chunk); hash: the first one's cars; the first block of a battle says which battle it is */
void spec_battle_frames(uint32_t first, uint32_t hash, const uint8_t *chunk, size_t n);
void spec_battle_end(uint32_t frames);
void spec_battle_drop(void); /* (frames missing here: this battle cannot be gone on with) */

/* ---- the server (net/game_tm2.c: each poll) ---- */
struct Lobby;
void spec_poll(struct Lobby *l, uint32_t now_ms);
void spec_message(void *ctx, int from, const uint8_t *d, int len); /* lobby.c's LOBBY_SPEC messages */
void spec_leave(void); /* out of the server: all of it forgotten */

/* ---- a spectator (ui/options.c, vplus/replay.c) ---- */
int spec_setup_ready(void);                          /* a battle to watch has come: its setup */
const uint8_t *spec_setup_take(size_t *n);           /* ... taken: this battle followed from here (kept until the next) */
void spec_base_send(const uint8_t *hashes, size_t n); /* this machine's own state's block hashes */
const uint8_t *spec_state_got(size_t *n);            /* what differs from it, once whole (NULL: not yet) */
void spec_next_frame(uint32_t frame);                /* the next frame this machine lacks (asked of a new host) */
int spec_over(void);                                 /* the battle followed cannot go on here (its match gone, a new host without it) */
void spec_done(void);                                /* the battle watched to its end, or left: the next one, please */
#endif
