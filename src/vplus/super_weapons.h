/* Super weapons (vplus/super_weapons.c): the red pickups' Super Napalm, Super Machine Guns, and Dark Tooth's cones */
#pragma once
#include <stdint.h>
#include "runtime/runtime.h"
enum { SUPER_NAPALM, SUPER_GUNS, SUPER_CONES, SUPER_COUNT };
#define SUPER_WEAPONS_READY 0 /* 1: offered to players. 0 until their own icons are drawn (the user's 2026-12-21): not in the
                               * options, off in every saved game type; the tests' TM2PC_TEST_SUPER still turns them on */
#define SUPER_PICKUP 421 /* their pickups' kinds, 421..423 (the game has none there; in its pickups' range, 401..480) */
int vp_super_on(void);                 /* fixes.c: the match's game type has them */
void super_keep(void);                 /* their state kept with the machine's (rollback, replays, the kill cam) */
void super_round(void);                /* a round's start: none held */
void super_clear(int h);
void super_guns_now(CPU *c, uint32_t rec); /* weaponTick, just before its guns: Dark Tooth's super shots, not his cones */
void super_give(int h, int what);      /* a pickup's worth */
int super_held(int h, int what);       /* how many a human has: napalms, shots, cones */
int super_selected(int h);             /* SUPER_NAPALM or SUPER_CONES chosen, -1 a game's weapon */
const char *super_name(int what);
void super_tick_before(CPU *c, uint32_t rec);
void super_tick_after(CPU *c, uint32_t rec);
uint32_t lightning_look(void);         /* the lightning pickup's card, for a mod arena without its model (0 none) */
int super_looks(uint32_t out[SUPER_COUNT]);
