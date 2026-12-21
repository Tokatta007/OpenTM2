/* Mod arenas: one level number for all of them, the mod chosen by the port (mod_arena.c) */
#ifndef TM2PC_MOD_ARENA_H
#define TM2PC_MOD_ARENA_H
#include <stdint.h>

#define MOD_ARENA_LEVEL 13   /* the session's level for a mod arena (retail's are 1..12) */
#define MOD_ARENA_RANDOMS 50 /* randomN lines, at most (the game's pickup slots) */
#define MOD_ARENA_PLAYS_AS 7 /* gameGetLevel's answer meanwhile: Holland, which no per-level rule singles out */

struct CPU;
int mod_arena_choose(const char *id);   /* by id or uid: 1 if found and read */
/* randomN = x, y, z, weapons | any | kinds (401..430): the pickup nearest to it comes back as another each time. The i-th
 * one's place, NULL: no more; mix: bit 0 any (health and turbo too), bits 1..30 just these kinds (400 + bit), 0 weapons */
const int32_t *mod_arena_random(int i, uint32_t *mix);
int mod_arena_on(void);                 /* the session's level is the chosen mod arena */
const char *mod_arena_name(void);
const char *mod_arena_id(void);         /* its mod's id, "" none */
const char *mod_arena_music(void);      /* its own music file, "" none */
const char *mod_arena_dir(void);        /* its folder (a slash at the end), "" none */
const char *mod_arena_uid(void);        /* its mod's uid, "" none */
int mod_arena_test_level(void);         /* tests: TM2PC_TEST_MOD_ARENA=<id>: MOD_ARENA_LEVEL, else 0 */
int mod_arena_file(struct CPU *c, uint32_t dest, const char *name);       /* (vp_FileLoad) */
void mod_arena_file_name(struct CPU *c, const char *dir, const char *ext); /* (the level's DMD / TMS names) */
/* its people (arena.ini's person, walk, and spot lines; vplus/arena_people.c) */
typedef struct {
    int walk, aim, die; /* its pictures: that many of each, in this order */
    int gun;            /* 0 none, 1 bullets, 2 missiles */
    int safe;           /* nothing hurts it */
    int jet;            /* a jetpack: first and count are spots, not walks */
    int first, count;
} ArenaPerson;
const ArenaPerson *mod_arena_person(int n); /* pedestrian number n's (0..5), NULL none */
const int *mod_arena_walk(int i);           /* x, y of its two ends, and its height */
const int *mod_arena_spot(int i);           /* x, y, z */
int mod_arena_hills(const int32_t (**xyz)[3]); /* King of the Hill's places (arena.ini's hill lines): their count, 0 none */

#endif
