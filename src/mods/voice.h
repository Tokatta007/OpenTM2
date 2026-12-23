/* Voice packs (mods/voices/<id>/, kind = voice; docs/MODDING.md): lines of speech, each named in the pack's voice.ini
 * with its file, what it is for, and what it is about. Sound on this PC only: nothing sent, nothing waits for it. */
#ifndef TM2PC_VOICE_H
#define TM2PC_VOICE_H

enum { VOICE_KIND_BOSS_INTRO }; /* the kinds this game plays (others in a pack: skipped, for a newer game) */
typedef struct { int n; char file[64], kind[24], about[48]; } VoiceLine; /* (n: its lineN) */
/* a pack's voice.ini: its lines (at most max); each problem (problem 1) or note (0) given to bad. -1 if it has none */
int voice_read(const char *dir, VoiceLine *lines, int max, void (*bad)(void *ctx, int problem, const char *text), void *ctx);

/* the lines of the packs that are on (this player's own switches, online too), of one kind */
int voice_count(int kind);
const char *voice_key(int kind, int i);   /* "<uid>:<n>": a line kept in a setting */
const char *voice_label(int kind, int i); /* "MINION, CALYPSO (TM3)": who it's about, the pack */
const char *voice_about(int kind, int i);
int voice_path(int kind, int i, char *path, int size);
int voice_find(int kind, const char *key);                    /* the line with that key: its index, -1 */
int voice_pick(int kind, const char *about, char *path, int size); /* one about it, at random: 1 and its path */
const char *voice_car_id(int car); /* the game's car (car-select number 0..14) as an id: minion, mr-grimm, dark-tooth ... */

#endif
