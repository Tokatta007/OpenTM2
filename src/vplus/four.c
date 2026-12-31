/* Players 3 to 16 in a battle: human records 2..15 (the decomp's TM2_PORT_HUMANS=16, HUMANS16_PLAN.md).
 *
 * In every mode (a Challenge Match, Survival, the tournaments) the settings carry the real count of humans and humans
 * 3..'s cars are in the decomp's sessionPortHumanCars; its load (sessionLoadArenaAndCars) and binding
 * (sessionBindCars) make every human, load groups 1..N, then the computer cars. The port sets the variant's switches
 * for the load (portCarOptions and the rest, below), the views on this machine (offline every player's, online this
 * machine's players'), and players 3-4's pad tables for the old per-port reads (padCheckAction through port 0 set to
 * that player's for the moment). Sound: their engine and gun loops go to the shared list. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tv/tv.h"
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "cockpit.h"
#include "vplus.h"
#include "settings.h"
#include "profile/profile.h"
#include "cars.h" /* the car records and counts */
#include "profile/battle.h"
#include "mods/mods.h"

#define SETTINGS GA(0x8016475Cu)
#define PAD_LATCHED GA(0x80180D34u) /* padButtonsLatched: port 0 the low half, port 1 the high */

static int four_n;          /* humans in the battle: 3 to 16 (0: the game's 1-2) */
static int8_t four_car[14]; /* humans 3..16's cars (car select indices; [h - 2]) */

void port_config_sync(void); /* vplus/port_config.c */
void four_setup_cars(int humans, const int8_t *cars) /* humans 3..: cars[h - 2] (NULL or -1: car select's) */
{
    four_n = humans > 2 && humans <= 16 ? humans : 0;
    for (int i = 0; i < 14; i++) four_car[i] = cars ? cars[i] : -1;
    if (cars) /* (a car number: his second phase off; car select's mod_cars_human_number sets it after) */
        for (int h = 2; h < 16; h++) mod_dt2_human(h, cars[h - 2]);
    port_config_sync(); /* (the game's C sees the count before the views are made: decomp/ overlay) */
    if (four_n) fprintf(stderr, "four players: %d humans, cars %d and %d\n", four_n, four_car[0], four_car[1]);
}
void four_setup(int humans, int car3, int car4)
{
    int8_t cars[14];
    memset(cars, -1, sizeof cars);
    cars[0] = (int8_t)car3;
    cars[1] = (int8_t)car4;
    four_setup_cars(humans, cars);
}
int four_humans(void) { return four_n; }
void four_split_now(void);
/* the views on this machine: offline every player's (3-4: four_n); online this machine's players' only (more than 2: the
 * quarters; 1-2: the game's own one or two views, none of these) */
int humans_local_count(void); /* vplus/humans.c */
int four_vn(void)
{
    int local = humans_local_count();
    return local < 0 ? four_n : local > 2 ? local : 0;
}

/* The tournament with 3-16 players: tournamentOpponentCount(settings, level) is a level's cars, the humans included
 * (the menus take the settings' humans off for the opponents: the menu's 2, then the real count once loaded; one
 * player: the count less 1 computer cars). Any number of players faces the computer cars one player has (the user's,
 * 2026-10-27: no extra cars for players 3-4; their lives per level stay as they were, vplus/fixes.c). As the arena has
 * room: its cars (cars_arena_room: the game's 8-11 today, 16 with decomp request 32 step 2), the settings' opponent
 * slots (10, more with step 2) and the 13 cars to draw from (with duplicates: no limit). */
void F_8012AFE8_orig(CPU *c);
void vp_TournamentOpponentCount(CPU *c)
{
    int level = (int)c->r[5], menu_humans = mem_r8(c, c->r[4] + 4); /* (the settings' humans: the menu's 2, then N) */
    F_8012AFE8_orig(c);
    /* 2 players' co-op tournament (mode 2): 1 player's count, as 3-4 players get, always (retail takes each human off the
     * level's cars: Moscow 5 alone, 4 in co-op, the PS1's limit; the user's 2026-11-10: not an option) */
    int n = four_n ? four_n : menu_humans == 2 && mem_r8(c, c->r[4]) == 2 ? 2 : 0;
    if (!n || level < 1 || level > 8) return;
    int computer = (int)c->r[2] - 1, most = cars_arena_room(level) - n;
    int slots = cars_ai_max() > 9 ? CARS_MAX - 2 : 10; /* (the settings' list: players 3-4 and the computer cars) */
    if (most > slots - (n - 2)) most = slots - (n - 2);
    if (!cars_duplicates() && most > 13 - n) most = 13 - n;
    if (most > cars_arena_types(level) - n) most = cars_arena_types(level) - n; /* (the game draws different cars:
                                                                                         * as many types as the arena's VRAM holds) */
    if (computer > most) computer = most;
    if (computer < 1) computer = 1;
    c->r[2] = (uint32_t)(menu_humans + computer); /* (the menus take the settings' humans off: the computer cars left) */
    fprintf(stderr, "tournament: level %d, %d players, %d computer cars\n", level, n, computer);
}
int four_car_of(int player) { return player >= 2 && player < 16 ? four_car[player - 2] : -1; }

void F_8011A268_orig(CPU *c);
void vp_HumanCarsSetCount(CPU *c) /* humanCarsSetCount(n): the session's 2 is 3 or 4 (the tournaments' way) */
{
    if (four_n && c->r[4] == 2) c->r[4] = (uint32_t)four_n;
    F_8011A268_orig(c);
}

/* The load (sessionLoadArenaAndCars(settings)): players 3-4's cars first among the opponents (the load groups come out
 * as with 4 humans), through the settings' accessors (opponent slots 9..15: the decomp's sessionPortOpponentCars, request
 * 32). The variant's switches (portCarOptions), set before the load and kept for the match: the car DMDs high (bit 1)
 * always; more than 11 cars also starts spread and the raised weapon pools (bits 2-3). */
void F_8012BAFC_orig(CPU *c);
/* after the load, "LOADING" (the game's, at the top) held a second: on the PS1 the disc kept it up a while; on PC the load
 * is instant (the user's, 2026-10-17). Online: where every machine will wait for the others to be ready. (Scripted
 * runs: none, so the tests' timings stay.) */
static void load_hold(void)
{
    if (!getenv("TM2PC_TEST_LOAD_HOLD") && (!M.live_input || getenv("TM2PC_UI_SCRIPT"))) return; /* (tests: the hold seen) */
    for (int i = 0; i < 60; i++) rt_vblank();
}
/* the computer cars: the settings' opponents (every mode counts only them: vp_TournamentOpponentCount's too) */
static int four_computer(uint32_t s)
{
    int opps = mem_r8(&M.cpu, s + 5);
    return opps < 0 ? 0 : opps;
}
int four_computer_cars(void) { return four_computer(SETTINGS); } /* (the line-up) */
void vp_SessionLoad(CPU *c)
{
    void gpu_banks_clear(void); /* runtime/gpu.c: the banks a former match left, emptied (every machine the same) */
    gpu_banks_clear();
    void vp_pickups_loading(void); /* vplus/fixes.c: the pickups' kinds read again from this load */
    vp_pickups_loading();
    uint32_t s = c->r[4], opt = port_sym("portCarOptions");
    if (getenv("TM2PC_TEST_P1_CAR")) mem_w8(c, s + 8, (uint8_t)atoi(getenv("TM2PC_TEST_P1_CAR"))); /* tests: player 1's car */
    if (getenv("TM2PC_TEST_P2_CAR")) mem_w8(c, s + 9, (uint8_t)atoi(getenv("TM2PC_TEST_P2_CAR"))); /* tests: player 2's car */
    uint32_t dtp = port_sym("portDtPlayer"); /* a player's Dark Tooth (decomp request 36, DARK_TOOTH_PLAYER.md 3): Minion's
                                              * engine (0x41; Sweet Tooth's is 0x3C), the rest the decomp's defaults (the
                                              * user's: retail balance, YOU WON only, missiles forward) */
    if (dtp) mem_w32(c, dtp + 0x0C, 0x41);
    /* 3-16 humans the decomp's way (HUMANS16_PLAN.md H4), in every mode (a Challenge Match, Survival, the tournaments):
     * the settings' humans the real count, humans 3..'s cars in sessionPortHumanCars; its load and binding make every
     * human (groups 1..N, then the computer cars) */
    int native = four_n != 0;
    if (native) {
        mem_w8(c, s + 4, (uint8_t)four_n);
        uint32_t hc = port_sym("sessionPortHumanCars");
        for (int h = 2; hc && h < four_n; h++) mem_w8(c, hc + (uint32_t)(h - 2), (uint8_t)four_car[h - 2]);
    }
    if (getenv("TM2PC_TEST_ALL_CARS")) { /* tests: every human this car (team colors: one car in each team's color) */
        uint8_t car = (uint8_t)atoi(getenv("TM2PC_TEST_ALL_CARS"));
        mem_w8(c, s + 8, car);
        mem_w8(c, s + 9, car);
        uint32_t hc = port_sym("sessionPortHumanCars");
        for (int h = 2; h < four_n && h < 16; h++) {
            four_car[h - 2] = (int8_t)car; /* (the team colors read it: car_of_group) */
            if (hc) mem_w8(c, hc + (uint32_t)(h - 2), car);
        }
    }
    int opps = four_computer(s), humans = mem_r8(c, s + 4);
    /* Dark Tooth's second phase (decomp request 118, DARK_TOOTH_PLAYER.md, portDtPlayer.phase2 +0x28, bit h): each human who chose it in car
     * select (LOOK_DT2) and drives Dark Tooth; read by the decomp at every start, restart and respawn. Game state: the
     * same on every machine (online from the lobby's skins). */
    if (dtp) {
        int mod_cars_human_car(int h); /* mod_cars.c */
        unsigned mask = 0, want = mod_dt2_mask();
        for (int h = 0; h < humans && h < 16; h++)
            if ((want >> h & 1) && mod_cars_human_car(h) == 14) mask |= 1u << h;
        mem_w32(c, dtp + 0x28, mask);
        if (mask) fprintf(stderr, "dark tooth: second phase for humans %X\n", mask);
    }
    int slots = cars_ai_max() > 9 ? CARS_MAX - humans : 10; /* (the settings' opponent slots: retail's 10) */
    int had = mem_r8(c, s + 5);
    if (opps > slots) opps = slots < 0 ? 0 : slots;
    int total = humans + opps;
    /* bit 1 (the car DMDs in the variant's portCarDmdArea) always: the host's own place for them above 2 MB
     * (vp_FileLoad) is the variant's port memory now; bits 2-3 (starts spread, raised pools) past 11 cars, else as
     * retail. (Bit 0, repeats in the game's pickers: the port picks itself.) */
    int ui_survival_boss(void); /* ui/options.c: Survival's last car is Dark Tooth */
    int vp_dt_player_offered(void); /* fixes.c: Dark Tooth in car select (bit 8) */
    /* bit 5, texture banks (decomp request 32 step 4): each car's textures and CLUTs in a bank of its own, when the
     * match needs them: more types than the arena's VRAM holds, or a type twice (each car its own paint and fade);
     * else as retail (TM2PC_TEX_BANKS=1: always, 0: never) */
    int banks = 0, dup_types = 0;
    if (cars_banks()) {
        int used[256] = {0}, types = 0, twice = 0, cars[CARS_MAX + 4], nc = 0;
        for (int i = 0; i < humans && i < 2; i++) cars[nc++] = mem_r8(c, s + 8 + (uint32_t)i);
        for (int i = 2; native && i < humans; i++) cars[nc++] = four_car[i - 2];
        for (int i = 0; i < opps && nc < CARS_MAX + 4; i++) cars[nc++] = (int)(guest_call(GA(0x8013783Cu), s, (uint32_t)i, 0, 0) & 0xFF);
        int mod_car_base(int number); /* vplus/mod_cars.c */
        for (int i = 0; i < nc; i++) {
            int t = cars[i] & 0xFF;
            /* (a computer car on a mod: its base's type, as a player's byte holds. Its own number hid that the two share
             * one engine sound: in TM1's City Park Darkside's stopped 20 times a second while Sweet Tooth TM1, the same
             * type, was out of hearing: the user's 2026-12-15) */
            if (t >= 0x20 && mod_car_base(t) >= 0) t = mod_car_base(t);
            if (used[t]++) twice = 1;
            else types++;
        }
        if (getenv("TM2PC_LOAD_DEBUG")) { /* tests: the cars loaded */
            fprintf(stderr, "cars loaded:");
            for (int i = 0; i < nc; i++) fprintf(stderr, " %d", cars[i]);
            fputc(10, stderr);
        }
        const char *e = getenv("TM2PC_TEX_BANKS");
        banks = (e && e[0] == '1') || twice || types > cars_arena_types_vram(mem_r8(c, s + 24)) ||
                ui_survival_boss(); /* (Dark Tooth's 31 images: beside him only a few types fit the VRAM) */
        for (int i = 0; i < nc; i++) banks |= (cars[i] & 0xFF) == 14; /* (a player's Dark Tooth, car 14: the same) */
        for (int i = 0; i < nc; i++) banks |= (cars[i] & 0xFF) >= 0x20; /* (a computer car on a mod: its own textures, its
                                                                           * base's type) */
        int mod_cars_human_on(int humans); /* vplus/mod_cars.c */
        banks |= mod_cars_human_on(humans); /* (a player on a mod car: its textures, any size, in their own bank) */
        if (banks) fprintf(stderr, "cars: texture banks (%d types%s)\n", types, twice ? ", a type twice" : "");
        dup_types = twice;
    }
    /* bit 6: Dark Tooth's fight (his weapons, his second stage, rows 240..255 free) on any arena: Survival with him
     * (decomp request 33-2e, CAR_GROUPS.md 11.2; it replaces the overlay's portConfig.boss_anywhere) */
    /* bit 4: each car's engine (and flame) its own voice, the far engines dropping first when the 24 voices run out
     * (decomp request 33-3): with a type twice or more than 11 cars; else retail's calls */
    int sound = port_sym("portCarSoundFrame") && (dup_types || total > 11);
    /* Gun Game's special levels (decomp request 35, GUN_GAME_SPECIALS.md 4.4-4.5): the car files of the specials whose
     * cars are not in the match loaded as spares (portCarSpecialLoad; never cleared by the C: written every load), the
     * raised pools (bit 3: every car may fire one missile special) and banks (the spares' textures, any arena) */
    unsigned vp_gun_specials(void); /* fixes.c: the game type's special levels (0: none, or not Gun Game) */
    unsigned vp_arena_options(void); /* fixes.c: hazards / destructibles off (decomp request 38, ARENA_SWITCHES.md, latched by roundStart) */
    void seams_new_arena(void); /* ground_seams.c */
    seams_new_arena();
    uint32_t arena_opt = port_sym("portArenaOptions");
    if (arena_opt) {
        mem_w32(c, arena_opt, vp_arena_options());
        if (vp_arena_options()) fprintf(stderr, "arena: hazards %s, destructibles %s\n", vp_arena_options() & 1 ? "off" : "on",
                                        vp_arena_options() & 2 ? "off" : "on");
    }
    unsigned vp_physics_word(void); /* fixes.c: the PC version's physics and shield time (decomp requests 142, 148) */
    uint32_t physics = port_sym("portBalancePC"); /* (latched by roundStart; bit 13's computer cars read it before: kept all match) */
    unsigned pc_word = vp_physics_word() | vp_pc_word(); /* (the rows' Vanilla PC rules too: vplus.c) */
    if (physics) mem_w32(c, physics, pc_word);
    if (pc_word) fprintf(stderr, "physics: %X (physics %s, shield %s, PC rules %X)%s\n", pc_word, pc_word & 1 ? "PC" : "PS1",
                         pc_word & 0x10 ? "9 s" : "3 s", pc_word & ~0x13u, physics ? "" : ", not in this build");
    uint32_t balance = port_sym("portBalance"); /* decomp requests 40-41: the balancing rules (latched by roundStart) */
    if (balance) {
        mem_w32(c, balance, vp_balance_word());
        fprintf(stderr, "balance: %05X (rules %d%s)\n", vp_balance_word(), battle_match()->rules, vp_online_rules() ? ", online" : "");
    }
    uint32_t balance2 = port_sym("portBalance2"); /* decomp request 124: the second balancing word (shots through pickups) */
    if (balance2) mem_w32(c, balance2, vp_balance_word2());
    uint32_t mine_secs = port_sym("portBalanceMineSeconds"); /* decomp request 127: the mines' 15 s (0 would be the same) */
    if (mine_secs) mem_w32(c, mine_secs, 15);
    if (balance2) {
        unsigned w2 = vp_balance_word2();
        fprintf(stderr, "balance2: %X (mines %s)\n", w2, w2 & 0x4u ? "15 s after laid" : w2 & 0x8u ? "15 s after the owner's death" : "stay");
    }
    uint32_t visual = port_sym("portVisual"); /* decomp request 42 (CUSTOM_TOURNAMENT_ANSWERS.md): the taser and the lightning by depth, the taser lower */
    if (visual) mem_w32(c, visual, vp_visual_word());
    /* bit 10: computer Dark Tooths ordinary (his first phase, no boss parts; decomp request 42, CUSTOM_TOURNAMENT_ANSWERS.md): a Challenge Match's or a
     * custom tournament's regular Dark Tooth; never with his boss fight in the match (Survival's, a stage's boss) */
    int dt_ordinary = 0, dts = 0;
    for (int i = 0; i < opps; i++) dts += (guest_call(GA(0x8013783Cu), s, (uint32_t)i, 0, 0) & 0xFF) == 14;
    dt_ordinary = dts > 0;
    /* (Challenge Match only, mode 3: the tournament's own Dark Tooth, level 8 and a 2-player game, keeps his whole
     * fight; the decomp's caveat: bit 10 makes every unmarked computer Dark Tooth ordinary) */
    dt_ordinary = dt_ordinary && !ui_survival_boss() && mem_r8(c, s) == 3;
    if (dt_ordinary) fprintf(stderr, "cars: Dark Tooth as an ordinary opponent (%d)\n", dts);
    unsigned specials = vp_gun_specials();
    uint32_t spec_load = port_sym("portCarSpecialLoad");
    int vp_super_on(void); /* vplus/super_weapons.c: Dark Tooth's cones look like Sweet Tooth's special, in his car file */
    int supers = vp_super_on();
    if (spec_load) mem_w32(c, spec_load, (specials & BATTLE_SPECIAL_FILES) | (supers ? 0x2u : 0u));
    if ((specials || supers) && cars_banks()) banks = 1;
    if (supers) fprintf(stderr, "super weapons: on\n");
    if (specials) fprintf(stderr, "gun game: special levels %04X (car files %04X)\n", specials, specials & BATTLE_SPECIAL_FILES);
    if (opt) mem_w32(c, opt, 0x2u | (total > 11 ? 0xCu : 0u) | (specials || supers || dts > 1 ? 0x8u : 0u) | (sound ? 0x10u : 0u) | (banks ? 0x20u : 0u) |
                             (ui_survival_boss() ? 0x40u : 0u) | (vp_dt_player_offered() ? 0x100u : 0u) |
                             (dt_ordinary ? 0x400u : 0u));
    if (total > 11) fprintf(stderr, "cars: %d in the match (the variant's 16-car switches on)\n", total);
    if (native && had != opps) mem_w8(c, s + 5, (uint8_t)opps); /* (the room: humans and computer cars 16 at most) */
    if (native && getenv("TM2PC_LOAD_DEBUG")) {
        uint32_t hc = port_sym("sessionPortHumanCars");
        fprintf(stderr, "load: mode %d humans %d opponents %d cars %d %d | %d %d (table %08X)\n", mem_r8(c, s), mem_r8(c, s + 4),
                mem_r8(c, s + 5), mem_r8(c, s + 8), mem_r8(c, s + 9), hc ? mem_r8(c, hc) : -1, hc ? mem_r8(c, hc + 1) : -1, hc);
    }
    int netplay_in_match(void);
    void mod_cars_load(int humans); /* vplus/mod_cars.c: the cars on mods, their files (online: the server's mods only) */
    int mods_online(void); /* mods/mods.c: a server's set in force (net/lobby_mods.c) */
    mod_cars_load(netplay_in_match() && !mods_online() ? -1 : mem_r8(c, s + 4));
    uint32_t carsel = port_sym("portCarSel"); /* car select's carousel copies: each machine's own last car select, read by
                                                * no step; emptied before an online match, as rollback hashes them */
    if (carsel && netplay_in_match()) for (uint32_t w = 0; w < 0x7E0; w += 4) mem_w32(c, carsel + w, 0);
    F_8012BAFC_orig(c);
    load_hold();
}

/* the globe between tournament levels (screenWorldGlobe 801334E8): held 2 seconds on the place it turned to, as the
 * PS1 seemed to (the disc loading the next level behind it; on PC the load is instant: the user's, 2026-10-17) */
void F_801334E8_orig(CPU *c);
void vp_GlobeScreen(CPU *c)
{
    if (tv_on()) { /* OpenTM2 TV: the globe before every match (a Challenge Match has none), turned to its place and held */
        const uint32_t map = GA(0x8016475Cu) + 37;
        uint8_t was = mem_r8(c, map), level = mem_r8(c, GA(0x8016475Cu) + 24);
        mem_w8(c, map, 1);
        tv_fade_in(50);
        F_801334E8_orig(c);
        mem_w8(c, map, was);
        uint32_t to = c->r[2];
        for (int i = 0; level < 9 && i < 90; i++) rt_vblank(); /* (the secret arenas are not on it) */
        c->r[2] = to;
        return;
    }
    F_801334E8_orig(c);
    if (!getenv("TM2PC_TEST_LOAD_HOLD") && (!M.live_input || getenv("TM2PC_UI_SCRIPT"))) return; /* (tests: as before) */
    uint32_t next = c->r[2];
    for (int i = 0; i < 120; i++) rt_vblank();
    c->r[2] = next;
}

/* ---- input ---- */
uint16_t input_player_bits(int p); /* runtime/input.c: a player's PS1 buttons (set = held) */
static int pad_as = -1; /* reading the actions of player 3 or 4 */
uint32_t killcam_input(int kind, int player, uint32_t live);
static uint32_t player_latch(int p) /* the game's latch layout (padDecode): the raw pad bytes swapped */
{
    uint16_t b = (uint16_t)killcam_input(0, p, input_player_bits(p));
    static int test_read;
    static uint16_t test_bits;
    if (!test_read) { test_read = 1; if (getenv("TM2PC_TEST_P34")) test_bits = (uint16_t)strtoul(getenv("TM2PC_TEST_P34"), 0, 16); }
    b |= test_bits;
    return (uint32_t)(uint16_t)((b >> 8) | (b << 8));
}

void F_800DE5F8_orig(CPU *c);
int mod_specials_input_begin(uint32_t rec); /* vplus/mod_specials.c: overdrive holds the turbo */
void mod_specials_input_end(uint32_t rec, int token);
void vp_HumanCarReadInput(CPU *c) /* humanCarReadInput(car) */
{
    uint32_t rec = c->r[4];
    int p = (int16_t)mem_r16(c, rec), token = mod_specials_input_begin(rec);
    void vp_slam_hold_input(uint32_t rec); /* vplus/fixes.c: the rear fire button holds Mr. Slam's arm up */
    void crane_input(uint32_t rec); /* mods/crane.c: a crane's driver */
    void mod_specials_test_input(uint32_t rec); /* (tests: TM2PC_TEST_SPECIAL_FIRE) */
    if (!four_n || p < 2 || p > 3) {
        F_800DE5F8_orig(c); mod_specials_input_end(rec, token); mod_specials_test_input(rec); vp_slam_hold_input(rec); crane_input(rec);
        return;
    }
    pad_as = p;
    F_800DE5F8_orig(c);
    pad_as = -1;
    mod_specials_input_end(rec, token);
    vp_slam_hold_input(rec);
    crane_input(rec);
}
void F_800EC180_orig(CPU *c);
void vp_AiInputFinalize(CPU *c) /* aiInputFinalize(ai): its turbo wish, flame and fire button */
{
    void mod_specials_ai_input(uint32_t rec); /* vplus/mod_specials.c */
    mod_specials_ai_input(c->r[4]);
    F_800EC180_orig(c);
}

/* Players 3-4's buttons per action: the game's table for port 0
 * (padActiveBindings[0], 128 bytes) as their layout and own buttons make it
 * (the layout apply 801206F4 with their buttons, then port 0's put back),
 * once a battle. */
#define PAD_ACTIVE GA(0x801A4BECu)       /* padActiveBindings[2][128] */
#define PAD_CONFIGURED GA(0x801A4CECu)   /* padConfiguredBindings[2][128] */
int bind_layout(int player);
void bind_apply_as(int player);
static uint8_t pad_table[4][128];
static int pad_table_made;
static void pad_tables(void)
{
    uint8_t act[128], conf[128];
    for (uint32_t i = 0; i < 128; i++) { act[i] = mem_r8(&M.cpu, PAD_ACTIVE + i); conf[i] = mem_r8(&M.cpu, PAD_CONFIGURED + i); }
    for (int p = 2; p < 4; p++) {
        bind_apply_as(p);
        guest_call(GA(0x801206F4u), (uint32_t)bind_layout(p), 0, 0, 0);
        bind_apply_as(-1);
        for (uint32_t i = 0; i < 128; i++) pad_table[p][i] = mem_r8(&M.cpu, PAD_ACTIVE + i);
    }
    for (uint32_t i = 0; i < 128; i++) { mem_w8(&M.cpu, PAD_ACTIVE + i, act[i]); mem_w8(&M.cpu, PAD_CONFIGURED + i, conf[i]); }
    pad_table_made = 1;
}

void F_80150CFC_orig(CPU *c);
void vp_PadCheckAction(CPU *c) /* padCheckAction(action, port) */
{
    if (pad_as < 0 || (int16_t)c->r[5] < 2) { F_80150CFC_orig(c); return; }
    if (!pad_table_made) pad_tables();
    uint32_t saved = mem_r32(c, PAD_LATCHED);
    uint8_t act[128];
    for (uint32_t i = 0; i < 128; i++) { act[i] = mem_r8(c, PAD_ACTIVE + i); mem_w8(c, PAD_ACTIVE + i, pad_table[pad_as][i]); }
    mem_w32(c, PAD_LATCHED, player_latch(pad_as)); /* as port 0, with this player's buttons */
    c->r[5] = 0;
    F_80150CFC_orig(c);
    mem_w32(c, PAD_LATCHED, saved);
    for (uint32_t i = 0; i < 128; i++) mem_w8(c, PAD_ACTIVE + i, act[i]);
}

/* ---- sound: players 3 and 4's loops in the shared list (as the computer cars'), instance 20 + side ---- */
void F_800D3244_orig(CPU *c);
void vp_SoundStartPlayerLoop(CPU *c) /* soundStartPlayerLoop(type, vol, pan, level, side) */
{
    int side = (int)mem_r32(c, c->r[29] + 16);
    extern int killcam_replaying;
    /* the kill cam's replay: a player's own turbo loops (0, and 32: its exhaust's flame, the burn / lava loop; full
     * volume, the player's feedback, wherever the camera is) not played: the replay started 32 every frame and it
     * looped on through every pass of the kill cam (the user's, 2026-11-06); the guns, the explosions and the other
     * cars' sounds play as they were. TM2PC_SOUND_TRACE logs the starts. */
    static int trace = -1;
    if (trace < 0) trace = getenv("TM2PC_SOUND_TRACE") != NULL;
    if (trace) fprintf(stderr, "sound %u: player loop %u side %d%s\n", (unsigned)M.vblanks, (unsigned)c->r[4], side,
                       killcam_replaying ? " (kill cam)" : "");
    if (killcam_replaying && (c->r[4] == 0 || c->r[4] == 32)) { c->r[2] = 0; return; }
    if (side < 2) { F_800D3244_orig(c); return; }
    c->r[2] = guest_call5(GA(0x800D32BCu), c->r[4], c->r[5], c->r[6], c->r[7], (uint32_t)(20 + side));
}
void F_800D328C_orig(CPU *c);
void vp_SoundStopPlayerLoop(CPU *c) /* soundStopPlayerLoop(type, side) */
{
    int side = (int)c->r[5];
    if (side < 2) { F_800D328C_orig(c); return; }
    c->r[2] = guest_call(GA(0x800D3304u), c->r[4], (uint32_t)(20 + side), 0, 0);
}

/* ---- views: one per player ----
 * 4 players: quarters. 3 players: player 1 a half (the top, or the left on
 * the arenas the game splits side by side), players 2-3 the other half's
 * quarters. The game runs as in a horizontal split (viewSplitScreenMode 2:
 * two views, their HUDs); the views are made again at the arena's setup with
 * the port's rows of the view-mode table (moved, room for 16: rows 9-12 the
 * quarters, decomp FOUR_PLAYERS.md 4.5: 160x120 with mode 1's angles, H 114).
 * Views 3-4 have their own frame records and order tables (high RAM) and are
 * drawn after view 2 in each frame (rtMainLoop's view-2 branch: ClearOTagR,
 * viewProc, the packet cursor carried on, effects, renderScene), shown after
 * HUD 2. The one packet buffer of a frame is 4 times as big (every frame
 * record's). A camera's chase offsets go by its view's shape (a quarter as
 * one view). */
#define VIEW_SPLIT GA(0x801809E4u)       /* viewSplitScreenMode */
#define VIEW0_FRAMES GA(0x8018118Cu)     /* renderView0Frames: view 1's pair, then view 2's, the mirror's (0x80 each) */
#define VIEW1_FRAMES GA(0x8018128Cu)
#define SLOT_VIEW0 GA(0x80180EE4u)       /* the frame record view 1 draws into */
#define SLOT_VIEW1 GA(0x80180EE8u)       /* renderBufferView1 */
#define PACKET_SIZE (4u * 0x17CF0u)  /* retail 0x17CF0 (these five: the same in the decomp overlay's port_hooks.h) */
#define PACKET_A 0x80D00000u         /* high RAM: over the car models' (from 0x80200000) */
#define PACKET_B 0x80D60000u
#define OT_BASE 0x80DC0000u          /* views 3-4: two order tables each (4096 entries) */
#define FRAMES_BASE 0x80DD0000u      /* views 2-4: a pair of frame records each (0x100 a view; slot 0, view 2, the C's) */
static int four_left;                /* 3 players: player 1 the left half (else the top) */
static int four_quarters;            /* 3 players: a quarter each, the last one black (Options > Video > 3 players) */
static int view_mode[4], view_shape[4]; /* each view's row; its chase offsets: 0 one view, 1 side by side, 2 top/bottom */
static uint32_t view_rec[4];         /* views 3-4: the frame record of this frame */

int port_config_on(void); /* vplus/port_config.c */
static void quarter_rows(void) /* rows 9-12: the quarters, from row 1 (one view) */
{
    static const int qx[4] = {0, 160, 0, 160}, qy[4] = {0, 0, 120, 120};
    for (int q = 0; q < 4; q++) {
        uint32_t row = RB_viewModeTable + 0x60u * (uint32_t)(9 + q), one = RB_viewModeTable + 0x60u;
        for (uint32_t k = 0; k < 0x60; k += 4) mem_w32(&M.cpu, row + k, mem_r32(&M.cpu, one + k));
        mem_w32(&M.cpu, row + 0x08, 114); /* H: mode 1's at half size */
        mem_w32(&M.cpu, row + 0x0C, 114);
        mem_w32(&M.cpu, row + 0x18, 160);
        mem_w32(&M.cpu, row + 0x1C, 120);
        mem_w32(&M.cpu, row + 0x20, (uint32_t)qx[q]);
        mem_w32(&M.cpu, row + 0x24, (uint32_t)qy[q]);
    }
}

void F_800D1A84_orig(CPU *c);
void vp_DoubleBufferInit(CPU *c) /* rtDoubleBufferInit: the frame records */
{
    F_800D1A84_orig(c);
    if (port_config_on()) return; /* the port's C does it (portViewBuffersInit, after this in shellInitMachine) */
    uint32_t v0 = c->r[2];
    for (uint32_t k = 0; k < 6; k++) { /* view 1, view 2, mirror: A then B */
        uint32_t rec = VIEW0_FRAMES + 0x80u * k, pk = (k & 1) ? PACKET_B : PACKET_A;
        mem_w32(c, rec + 4, pk);
        mem_w32(c, rec + 0xC, pk + PACKET_SIZE);
    }
    for (uint32_t v = 0; v < 2; v++) /* views 3-4: as view 2's, with their own order tables */
        for (uint32_t b = 0; b < 2; b++) {
            uint32_t rec = FRAMES_BASE + 0x100u * (v + 1) + 0x80u * b; /* (slot 0: the C's view 2, unused here) */
            for (uint32_t k = 0; k < 0x80; k += 4) mem_w32(c, rec + k, mem_r32(c, VIEW1_FRAMES + 0x80u * b + k));
            mem_w32(c, rec + 0, OT_BASE + 0x4000u * (2 * v + b));
        }
    if (RB_VIEW_ROWS > 12) quarter_rows();
    c->r[2] = v0;
}

static void four_radars(void);
static void four_views_create(void)
{
    if (four_vn() == 4 || four_quarters) { view_mode[0] = 9; view_mode[1] = 10; view_mode[2] = 11; view_mode[3] = 12; }
    else if (four_left) { view_mode[0] = 5; view_mode[1] = 10; view_mode[2] = 12; }
    else { view_mode[0] = 2; view_mode[1] = 11; view_mode[2] = 12; }
    for (int k = 0; k < four_vn(); k++) {
        view_shape[k] = view_mode[k] == 5 ? 1 : view_mode[k] == 2 ? 2 : 0;
        uint32_t env = k == 0 ? VIEW0_FRAMES : k == 1 ? VIEW1_FRAMES : FRAMES_BASE + 0x100u * (uint32_t)(k - 1);
        guest_call(GA(0x80119CA0u), env, (uint32_t)view_mode[k], (uint32_t)k, 0); /* viewCreateWithCamera */
    }
}

int four_views(void) { return four_vn() && mem_r32(&M.cpu, VIEW_SPLIT) == 2 ? four_vn() : 0; }
int four_player1_left(void) { return four_left; }
/* a player's view in the screen's 640 x 480 (3-4 players' views): 0 if not a view of its own */
int four_view_box(int p, float *x, float *y, float *w, float *h)
{
    if (!four_views() || p < 0 || p >= four_vn()) return 0;
    int m = view_mode[p];
    if (m == 2) { *x = 0; *y = 0; *w = 640; *h = 240; }      /* player 1 on top (3 players) */
    else if (m == 5) { *x = 0; *y = 0; *w = 320; *h = 480; } /* player 1 left */
    else if (m >= 9 && m <= 12) { *x = (m - 9) & 1 ? 320.0f : 0; *y = m >= 11 ? 240.0f : 0; *w = 320; *h = 240; }
    else return 0;
    return 1;
}

void F_8012BD94_orig(CPU *c);
void wide_rows_apply(void); /* vplus/wide.c */
void vp_SessionBind(CPU *c) /* sessionBindCars(settings): the arena (and its views), humans, then opponents */
{
    wide_rows_apply(); /* widescreen: the view-mode rows before the views are made */
    vp_jugg_car_unbind(); /* (every round: each car its own; the Juggernaut's car parked after) */
    if (!four_n) { F_8012BD94_orig(c); vp_jugg_car_bound(); return; }
    /* the decomp's way (every mode): its binding makes every human and computer car */
    F_8012BD94_orig(c);
    if (mem_r32(c, VIEW_SPLIT) == 2) four_views_create();
    pad_table_made = 0; /* (players 3-4's buttons: made at their first read, each match) */
    for (int i = 2; i < four_n && i < 4; i++) /* (pad configurations: players 3-4's player 1's; every human reads its word) */
        mem_w32(c, RB_padConfigs + 4u * (uint32_t)i, mem_r32(c, RB_padConfigs));
    fprintf(stderr, "players: %d humans, %d views here\n", four_n, four_views());
    vp_jugg_car_bound();
}

int four_split_mode(int level) /* the session's split (vp_ViewSetSplitMode): 2; the side-by-side arenas noted */
{
    (void)level;
    four_left = settings_video.split != 1;
    four_quarters = settings_video.split3 != 0;
    port_config_sync();
    return 2;
}

void F_80156344_orig(CPU *c);
void vp_ViewSetFollowObj(CPU *c) /* viewSetFollowObj(sky, split): view 2's copy of the sky; views 3-4's too */
{
    uint32_t sky = c->r[4];
    F_80156344_orig(c);
    for (int k = 2; k < four_vn() && !port_config_on(); k++) { /* (with the port's C: viewSetFollowObj makes them) */
        uint32_t o = guest_call(GA(0x8014952Cu), 0, 0, 0, 0); /* csAlloc */
        mem_w32(c, o, 0xFFF);
        guest_call(GA(0x801495A8u), o, mem_r32(c, sky + 0x11C), 0, 0); /* csSetModel */
        mem_w32(c, RB_viewFollowObjects + 4u * (uint32_t)k, o);
    }
}

/* streaksDraw (800D8230) draws the weapons' streaks, arcs and flames of a view, and also runs two updates
 * (weaponDropsUpdate, weaponFlameUpdate): once per view in the game, so once with one player and twice in
 * split screen. Views 3-4 draw theirs, the updates staying the game's (the decomp overlay's streaksDraw does
 * the same: one rule for every player count). */
static int streaks_draw_only;
void F_80109D58_orig(CPU *c);
void vp_WeaponDropsUpdate(CPU *c) { if (!streaks_draw_only) F_80109D58_orig(c); }
void F_8010A7A0_orig(CPU *c);
void vp_WeaponFlameUpdate(CPU *c) { if (!streaks_draw_only) F_8010A7A0_orig(c); }
void F_80152284_orig(CPU *c);
int first_person(int view); /* (below) */
static uint32_t fp_car[4]; /* view i's car while its eye is on it (0: the chase camera) */
static uint32_t crane_car[4]; /* view i's car while it works a crane (its eye there, crane_view) */
void four_streaks_draw_only(int on) { streaks_draw_only = on; } /* vplus/interp.c's redraws */
void interp_capture(int view); /* vplus/interp.c */
/* Roof Tops with the hotel's hall drawn from anywhere (portVisual bit 6, decomp request 134): two models there are the
 * original's stand-ins, drawn in place of what the eye can't see, and were drawn with it (the user's and others'
 * online night, 2026-12-14):
 *   - 8004B358, the hall as seen from the roof: a curtain over the mouth of its corridor;
 *   - 8007E1F4, a black box around the hall's block: a big black cube over the ramps to the pyramid's roof.
 * Their words (checked) name the file's own empty group for this drawing only, and are back after it. */
static int roof_tops_stand_ins(CPU *c, int on)
{
    static const uint32_t word[2] = {0x80051290u, 0x8007EB98u}, mesh[2] = {0x8004B358u, 0x8007E1F4u};
    enum { EMPTY = 0x8007EB9C };
    for (int i = 0; i < 2; i++)
        if (mem_r32(c, word[i]) != (on ? mesh[i] : (uint32_t)EMPTY)) return 0;
    if (on && (mem_r8(c, EMPTY) != 1 || mem_r8(c, EMPTY + 20) != 0 || mem_r8(c, 0x80051278u) != 1 || mem_r8(c, 0x8007EB80u) != 1)) return 0;
    for (int i = 0; i < 2; i++) mem_w32(c, word[i], on ? (uint32_t)EMPTY : mesh[i]);
    return 1;
}
void vp_RenderScene(CPU *c) /* renderScene(rec, view): after view 2's in the main loop, views 3-4 */
{
    uint32_t ra = c->r[31];
    int view = (int)c->r[5];
    if (view == 0 && ra >= GA(0x800D1318u) && ra < GA(0x800D1A08u)) interp_capture(0); /* a step's poses (view 1's) */
    else if (view >= 1) interp_capture(view); /* (the step's next view: after the world's step) */
    void wm_capture(int view); /* vplus/world_marks.c: the cars where this view draws them (the marks over it) */
    uint32_t rec0 = c->r[4];
    int mirror = rec0 == 0x80DF5000u || rec0 == GA(0x8018138Cu) || rec0 == GA(0x8018140Cu); /* (a rear-view mirror's: mirrors.c, the game's) */
    if (!mirror) wm_capture(view);
    if (view >= 2 && view < 4) view_rec[view] = c->r[4]; /* (for four_present: whoever draws view 3-4, the record) */
    void vp_shim_view(int view, int before); /* (fixes.c: the Juggernaut's own car, in its own view) */
    void vp_pickup_view(int view, int before); /* (fixes.c: Gun Game's pickups as this view's player's weapon) */
    void vp_shield_view(int view, int before); /* (fixes.c: the shields in their team's color) */
    vp_shim_view(view, 1);
    vp_pickup_view(view, 1);
    vp_shield_view(view, 1);
    void vp_skins_view(int before); /* (skin_original.c: other players' skins as their original cars) */
    vp_skins_view(1);
    static int pkt_log = -1;
    if (pkt_log < 0) pkt_log = getenv("TM2PC_PKT_LOG") != NULL;
    uint32_t pkt_from = pkt_log ? mem_r32(c, rec0 + 8) : 0;
    /* The rear-view mirror at the original's detail bands (no far LOD, near scale 1, no budget): at Far and
     * Farthest Holland's whole grass field's finest beams were drawn again in the mirror, and the frames dropped (the user's,
     * 2026-11-04; measured at 1920x1080, uncapped, Farthest, in the field: VBlanks over 19 ms in 70 s, mirror off 35,
     * on 591, these bands 33; near scale 2: 226). The main view keeps its grass; the mirror's shows near the car.
     * Now every arena's mirror (its far distance kept): at Farthest Amazonia's mirror walked the far bands at 16x as
     * the view does, and frames went over 16.7 ms (Jean Alter's 40 FPS, 2026-11-26; one copy at 60 FPS, Farthest,
     * resolution 8: VBlanks over 20 ms in 110 s, the mirror off 20, on 1,973, these bands 25). A 101 x 30 picture
     * shows no difference. TM2PC_MIRROR_FULL: tests, the view's bands */
    static int mirror_full = -1;
    if (mirror_full < 0) mirror_full = getenv("TM2PC_MIRROR_FULL") != NULL;
    uint32_t far_lod = 0, near_scale = 0, budget = 0;
    static uint32_t near_word = 1, budget_word = 1;
    if (near_word == 1) near_word = port_sym("portFarLodNearScale"), budget_word = port_sym("portFarLodBudget");
    int lod_off = mirror && !mirror_full && rc_port_far_lod;
    if (lod_off) {
        far_lod = mem_r32(c, rc_port_far_lod), mem_w32(c, rc_port_far_lod, 0);
        if (near_word) near_scale = mem_r32(c, near_word), mem_w32(c, near_word, 1);
        if (budget_word) budget = mem_r32(c, budget_word), mem_w32(c, budget_word, 0);
    }
    /* the mirror with no polygon cut by the near pass (portVisual bit 8, decomp RENDER_ANSWERS R10.1): its cut pieces'
     * whole-pixel corners beside the precise ones left cracks 360..560 behind the car, the clear color through them
     * (Amazonia's tunnel in red, the user's 2026-11-04). View 0 has that band under the car; Wobble None sets it for
     * every view (fixes.c) */
    extern int gte_precise_on; /* runtime/gte.c: 1 Smooth, 2 None */
    static uint32_t vis_word = 1;
    if (vis_word == 1) vis_word = port_sym("portVisual");
    uint32_t vis_was = vis_word ? mem_r32(c, vis_word) : 0;
    unsigned vp_visual_test_mask(void); /* vplus.c: tests */
    int whole_near = mirror && vis_word && gte_precise_on >= 1 && !(vis_was & 0x100u) && (vp_visual_test_mask() & 0x100u);
    if (whole_near) mem_w32(c, vis_word, vis_was | 0x100u);
    int stand_ins = vis_word && (mem_r32(c, vis_word) & 0x40u) && mem_r32(c, GA(0x8016475Cu) + 0x18) == 12 && roof_tops_stand_ins(c, 1);
    /* first person: the player's own car (its shadow, shots, and flames stay) not in their own view */
    uint32_t own = !mirror && first_person(view) ? car_slot_object((int16_t)mem_r16(c, fp_car[view] + 4)) : 0;
    uint32_t own_drawn = own ? mem_r32(c, own + 0x08) : 0;
    if (own) mem_w32(c, own + 0x08, 0);
    int crane_driver(uint32_t rec), killcam_showing(void), photo_open(void);
    void crane_hide(int k, int on);
    int crane_k = !mirror && view >= 0 && view < 4 && crane_car[view] && !killcam_showing() && !photo_open() ? crane_driver(crane_car[view]) : -1;
    if (crane_k >= 0) crane_hide(crane_k, 1); /* (its driver's eye inside the tower: the jib and magnet not in this view) */
    void seams_view(int view); /* (vplus/ground_seams.c) */
    seams_view(mirror ? -1 : view);
    F_80152284_orig(c);
    seams_view(-1);
    if (crane_k >= 0) crane_hide(crane_k, 0);
    if (own) mem_w32(c, own + 0x08, own_drawn);
    if (stand_ins) roof_tops_stand_ins(c, 0);
    if (whole_near) mem_w32(c, vis_word, mem_r32(c, vis_word) & ~0x100u);
    if (lod_off) {
        mem_w32(c, rc_port_far_lod, far_lod);
        if (near_word) mem_w32(c, near_word, near_scale);
        if (budget_word) mem_w32(c, budget_word, budget);
    }
    /* the C emitter's subpixel places of this view into the precise table now, the ring empty for the next view: drained
     * only as the frame was sent, the main view and the rear-view mirror together filled it (Holland's field at Farthest,
     * 12,288 beam corners a view, 16,380 entries: the rest fell back to whole pixels without depth, the dark rectangles
     * in the tall grass, worse the more grass was on screen; the user's 2026-11-03) */
    void port_precise_ring(void); /* vplus/port_config.c */
    port_precise_ring();
    if (pkt_log) /* tests: the packet space a view's world took, and what was left of its record's */
        fprintf(stderr, "pkt: %llu view %d rec %08X used %u left %d\n", (unsigned long long)M.vblanks, view, rec0,
                mem_r32(c, rec0 + 8) - pkt_from, (int)(mem_r32(c, rec0 + 0xC) - mem_r32(c, rec0 + 8)));
    vp_skins_view(0);
    vp_shield_view(view, 0);
    vp_pickup_view(view, 0);
    vp_shim_view(view, 0);
    void wm_capture_gte(int view); /* (its projection as the GTE had it) */
    if (!mirror) wm_capture_gte(view);
    void hudstyle_world_marks(int view, uint32_t rec); /* (vplus/hud_styles.c: King of the Hill's box, in its world) */
    if (!mirror) hudstyle_world_marks(view, rec0);
    if (!mirror && view >= 0 && view < 4) cockpit_draw(view, rec0, fp_car[view]); /* (first person: a mod car's cockpit) */
    if (port_config_on()) return; /* the port's C draws views 2..N (portViewsDraw) */
    if (view != 1 || ra < GA(0x800D1318u) || ra >= GA(0x800D1A08u) || four_views() < 3) return;
    four_radars(); /* after the world's step, before the HUDs */
    uint32_t prev = mem_r32(c, SLOT_VIEW1), b = mem_r32(c, SLOT_VIEW0) == VIEW0_FRAMES ? 0 : 1;
    for (int k = 2; k < four_vn(); k++) { /* as the game's view 2 */
        uint32_t rec = FRAMES_BASE + 0x100u * (uint32_t)(k - 1) + 0x80u * b;
        guest_call(GA(0x80141938u), mem_r32(c, rec), 4096, 0, 0);  /* ClearOTagR */
        guest_call(GA(0x80155E80u), (uint32_t)k, 0, 0, 0);          /* viewProc */
        mem_w32(c, rec + 8, mem_r32(c, prev + 8));              /* the frame's packets go on */
        streaks_draw_only = 1;                                  /* streaksDraw: its drawing, not its updates */
        guest_call(GA(0x800D8230u), rec, (uint32_t)k, 0, 0);
        streaks_draw_only = 0;
        guest_call(GA(0x8014B484u), rec, 0, 0, 0);                  /* debrisDraw */
        guest_call(GA(0x80110BE4u), rec, (uint32_t)k, 0, 0);        /* fxSpritesDraw */
        guest_call(GA(0x80152284u), rec, (uint32_t)k, 0, 0);        /* renderScene */
        prev = rec;
    }
}

uint32_t four_view_rec(int k) { return k >= 2 && k < 4 && four_views() > k ? view_rec[k] : 0; }
void mirrors_present(void); /* mirrors.c */
static void four_present_views(void);
void four_present(void) /* after HUD 2: views 3-4 and their HUDs on the screen, then the players' mirrors */
{
    four_present_views();
    mirrors_present();
}
/* After view who's HUD (the HUD wraps, fixes.c). The play build: after HUD 2, views 3-4 and their HUDs, then
 * the mirrors. With the port's C (portViewsPresent shows every view and its HUD): the mirrors after the last
 * view's HUD. */
void four_hud_done(int who)
{
    if (!port_config_on()) {
        if (who == 1) four_present();
        return;
    }
    if (who == (four_views() ? four_vn() - 1 : 1)) mirrors_present();
}
static void four_present_views(void)
{
    if (four_views() < 3) return;
    uint32_t first = mem_r32(&M.cpu, SLOT_VIEW0) == VIEW0_FRAMES;
    for (int k = 2; k < four_vn(); k++) {
        if (!view_rec[k]) continue;
        guest_call(GA(0x80141AA4u), view_rec[k] + 0x10, 0, 0, 0);                        /* PutDrawEnv */
        guest_call(GA(0x80141A30u), mem_r32(&M.cpu, view_rec[k]) + 4095u * 4, 0, 0, 0); /* DrawOTag */
        guest_call(GA(0x800F9D48u), (uint32_t)k, first, 0, 0);                           /* hudDrawSplitHorizontal */
    }
}

/* (A player out watches as every player does, fixes.c's watching: their wreck for the game's delay first. The copy of
 * another player's camera views 3-4 had took over at once, before it: the user's 2026-11-15 take, players 3 and 4
 * never saw their wreck.) */
int vp_player_out(int p); /* vplus/fixes.c */
int humans_of_slot(int L); /* vplus/humans.c: view -> human */

/* Far and Farthest in tight spaces (VP_CAM_TIGHT, SG's 2026-12-12): under a roof that is between the car and the view's
 * place, the camera comes in as far as it has to, at most to the normal view (2), and
 * goes back out once it has had room for a while. It is the offset that moves, eased both ways, so the camera glides
 * (a camera stopped at each wall as it came jumped in close fights: "Camera inside the arena", retired 2026-11-03).
 * This machine's picture only (the camera is in no state hash); a step run again keeps the zoom it had. 0: the view as
 * it is, 1: the normal view. */
static double tight[4], tight_want[4];
#define CAM_WORK 0x80DF6900u /* (the port's spare RAM, as killcam.c's POS_BUF: put back after) */
static double camera_room(uint32_t wall_fn, uint32_t visual, const double *look, const double *eye) /* the part of the way from look to eye that is free */
{
    const uint32_t L = CAM_WORK, E = CAM_WORK + 0x10;
    uint32_t was = mem_r32(&M.cpu, visual), keep[8];
    double full = 0, along = 0;
    for (int k = 0; k < 8; k++) keep[k] = mem_r32(&M.cpu, L + 4u * (uint32_t)k);
    for (int k = 0; k < 3; k++) {
        mem_w32(&M.cpu, L + 4u * (uint32_t)k, (uint32_t)(int32_t)look[k]);
        mem_w32(&M.cpu, E + 4u * (uint32_t)k, (uint32_t)(int32_t)eye[k]);
    }
    mem_w32(&M.cpu, visual, was | 0x20u);
    guest_call(wall_fn, L, E, 0, 0);
    mem_w32(&M.cpu, visual, was);
    for (int k = 0; k < 3; k++) {
        double d = eye[k] - look[k];
        full += d * d, along += d * ((int32_t)mem_r32(&M.cpu, E + 4u * (uint32_t)k) - look[k]);
    }
    for (int k = 0; k < 8; k++) mem_w32(&M.cpu, L + 4u * (uint32_t)k, keep[k]);
    return full > 1 ? along / full : 1;
}
static double camera_tight(uint32_t car, int i, const int32_t *far, const int32_t *near)
{
    extern int rbs_resimulating, killcam_replaying;
    static uint32_t wall_fn = 1, visual;
    static unsigned long long at[4], clear_since[4], shut_since[4];
    static int logs = -1;
    if (logs < 0) logs = getenv("TM2PC_CAM_TIGHT_LOG") != NULL;
    if (wall_fn == 1) wall_fn = port_sym("portVisualCameraWall"), visual = port_sym("portVisual");
    if (rbs_resimulating || killcam_replaying || !wall_fn || !visual) return tight[i];
    unsigned long long now = M.vblanks;
    if (now < at[i] || now - at[i] > 30) tight[i] = tight_want[i] = 0, clear_since[i] = shut_since[i] = now; /* (a new battle, or after another view) */
    double step = now > at[i] ? (double)(now - at[i]) : 0;
    at[i] = now;
    /* from over the car to the view's place behind it (the chase's: the car's heading, all of its offset) */
    int32_t pos[3];
    for (int k = 0; k < 3; k++) pos[k] = (int32_t)mem_r32(&M.cpu, car + 0x6FC + 4u * (uint32_t)k);
    double yaw = (int16_t)mem_r16(&M.cpu, car + 0x710) * (2 * M_PI / 4096), sn = sin(yaw), cs = cos(yaw);
    double look[3] = {pos[0], pos[1], pos[2] + near[2] * 0.5};
    double eye[3] = {pos[0] + far[0] * cs + far[1] * sn, pos[1] - far[0] * sn + far[1] * cs, (double)pos[2] + far[2]};
    double room = camera_room(wall_fn, visual, look, eye);
    /* only a roof over the car, lower than the view, starts it: a tunnel. Not a bridge it passed under, a pillar, or a
     * wall behind it: the game draws those from the front only, so the car shows through */
    double up[3] = {look[0], look[1], (double)pos[2] + far[2]};
    int roof = room < 1 && camera_room(wall_fn, visual, look, up) < 0.98;
    double n = sqrt((double)near[0] * near[0] + (double)near[1] * near[1] + (double)near[2] * near[2]) / sqrt((double)far[0] * far[0] + (double)far[1] * far[1] + (double)far[2] * far[2]);
    double need = n < 0.99 ? (1 - room) / (1 - n) : 0;
    need = need > 1 ? 1 : need;
    if (need > 0.2) { /* (a tunnel: in, and not out before its roof is out of the way) */
        clear_since[i] = now;
        if (now - shut_since[i] >= 8 && (roof || tight_want[i] > 0) && need > tight_want[i]) tight_want[i] = need;
    } else {
        shut_since[i] = now;
        if (now - clear_since[i] >= 45) tight_want[i] = 0;
    }
    double rate = tight_want[i] > tight[i] ? 0.10 : 0.035, before = tight[i];
    tight[i] += (tight_want[i] - tight[i]) * (1 - pow(1 - rate, step));
    if (tight[i] < 0.002 && tight_want[i] == 0) tight[i] = 0;
    if (logs && (now % 30 < step || (before == 0) != (tight[i] == 0)))
        fprintf(stderr, "cam tight: vb %llu player %d at %d %d %d room %.2f%s want %.2f zoom %.2f\n", now, i + 1, pos[0], pos[1], pos[2], room, roof ? " roof" : "", tight_want[i], tight[i]);
    return tight[i];
}

void F_80102BE8_orig(CPU *c);
static void camera_update(CPU *c);
/* The chase's distances, the one rule for every player count and layout. A car has five offsets: one view's 2, 3 and 4
 * (the distances Select + Up picks), and one a split of the PS1's, side by side and top/bottom. Which a view uses is by
 * its own shape, not by "split screen": a quarter's is one view's. Anything that reads or changes a view's distance
 * asks here (the tunnel zoom once asked only "is it split", and did nothing with 3-4 players). */
static int chase_shape(int i) /* player i's view: 0 as one view, 1 side by side, 2 top/bottom */
{
    return four_views() && i >= 0 && i < 4 ? view_shape[i] : (int)mem_r32(&M.cpu, VIEW_SPLIT);
}
static uint32_t chase_offset(uint32_t car, uint32_t view, int shape) /* the offset (x, y, z) that view reads */
{
    return car + (shape == 1 ? 0x68u : shape == 2 ? 0x74u : view == 3 ? 0x50u : view == 4 ? 0x5Cu : 0x44u);
}
void vp_watch_view(int i, int enter); /* fixes.c: the game's watched car, player i's while their camera runs */
/* The first person view (VP_FIRST_PERSON, the user's 2026-12-19): Select + Up's fourth camera. The car's record keeps view
 * 2 and its chase camera runs on as ever: only this machine's view object is put on the car, so nothing of it is state.
 * Not while destroyed, spectating, in a kill cam or a replay, or with the special's far camera on. */
#define FP_FORWARD 16   /* the eye: over the car's middle, this far ahead of it, */
#define FP_HEIGHT 0.95  /* and this much of its roof's height up */
static int far_on[4], far_block[4], far_view[4]; /* the special's far camera (VP_AUTO_FAR_CAM): set; not again until the special ends */
static int first_person_chosen(int who) { return vp_on(VP_FIRST_PERSON) && hud_of(who)->camera == 3; }
int first_person(int view) /* view's eye is on its player's car */
{
    extern int killcam_replaying;
    int killcam_showing(void), photo_open(void), podium_scene_on(void);
    return view >= 0 && view < 4 && fp_car[view] && !killcam_replaying && !killcam_showing() && !photo_open() && !podium_scene_on();
}
static void first_person_eye(CPU *c, uint32_t car, int i)
{
    extern int killcam_replaying;
    int replay_playing(void); /* vplus/replay.c */
    if (i < 0 || i >= 4) return;
    uint32_t was = fp_car[i], cam = mem_r32(c, RB_viewCameraObjects + 4u * (uint32_t)i);
    fp_car[i] = 0;
    if (!cam || !first_person_chosen(i) || far_on[i] || killcam_replaying || replay_playing() || mem_r32(c, car + 0x10C) != 2 ||
        mem_r8(c, car + 0x9C) || (int32_t)mem_r32(c, car + 0x1F0) <= 0) return;
    double eye[3] = {0, FP_FORWARD, (int16_t)mem_r16(c, car + 0x14C + 0x46) * FP_HEIGHT}; /* (stats.roof_height) */
    for (uint32_t k = 0; k < 3; k++) {
        double v = 0; /* motion.rot_m's columns: from the car to the world */
        for (uint32_t r = 0; r < 3; r++) v += (int16_t)mem_r16(c, car + 0x6DC + 0x50 + 2u * (3 * r + k)) * eye[r] / 4096.0;
        mem_w32(c, cam + 0xA8 + 4 * k, mem_r32(c, car + 0x6FC + 4 * k) + (uint32_t)(int32_t)lround(v)); /* motion.pos */
        mem_w16(c, cam + 0xA0 + 2 * k, (uint16_t)mem_r32(c, car + 0x6DC + 0x2C + 4 * k));                /* motion.rot */
    }
    fp_car[i] = car;
    if (!was) fprintf(stderr, "camera: player %d first person at VBlank %llu\n", i + 1, (unsigned long long)M.vblanks);
}
/* a crane's driver: the view from up by its jib (mods/crane.c), as the first person eye: this machine's view object only */
static void crane_view(CPU *c, uint32_t car, int i)
{
    extern int killcam_replaying;
    int crane_eye(uint32_t rec, int32_t eye[3], int16_t rot[3]);
    if (i < 0 || i >= 4 || killcam_replaying) return;
    crane_car[i] = 0;
    uint32_t cam = mem_r32(c, RB_viewCameraObjects + 4u * (uint32_t)i);
    int32_t eye[3];
    int16_t rot[3];
    if (!cam || !crane_eye(car, eye, rot)) return;
    fp_car[i] = 0, crane_car[i] = car;
    for (uint32_t k = 0; k < 3; k++) mem_w32(c, cam + 0xA8 + 4 * k, (uint32_t)eye[k]), mem_w16(c, cam + 0xA0 + 2 * k, (uint16_t)rot[k]);
}
void vp_CarCameraUpdate(CPU *c) /* viewCarCameraUpdate(car, i): the chase offsets of its view's shape */
{
    int i = (int)c->r[5];
    uint32_t car = c->r[4];
    vp_watch_view(i, 1);
    camera_update(c);
    vp_watch_view(i, 0);
    first_person_eye(c, car, i);
    crane_view(c, car, i);
}
static void camera_update(CPU *c)
{
    int i = (int)c->r[5];
    uint32_t car = c->r[4], v = mem_r32(c, car + 0x10C);
    if (i >= 2 && !mem_r32(c, RB_viewCameraObjects + 4u * (uint32_t)(i & 3))) return; /* no view (viewSetRotation has no guard) */
    int shape = chase_shape(i);
    uint32_t at = chase_offset(car, v, shape), split = mem_r32(c, VIEW_SPLIT);
    int32_t own[3], far[3], near[3];
    int moved = v == 3 || v == 4;
    if (moved) {
        /* a split has one distance, whatever the view: its view 3 or 4 is that offset, each axis grown as one view's 3
         * or 4 is from its 2; the split's own aim kept, the car in its frame (one view's aim, tried first, put it below
         * a half-height view; the user's 2026-12-09) */
        uint32_t two = chase_offset(car, 2, 0), one = chase_offset(car, v, 0);
        for (uint32_t k = 0; k < 3; k++) {
            int32_t base = (int32_t)mem_r32(c, two + 4 * k);
            own[k] = far[k] = (int32_t)mem_r32(c, at + 4 * k);
            near[k] = shape ? own[k] : base;
            if (shape && base) far[k] = (int32_t)((int64_t)own[k] * (int32_t)mem_r32(c, one + 4 * k) / base);
        }
        /* tight spaces: from there toward the normal view's */
        double z = i >= 0 && i < 4 && vp_on(VP_CAM_TIGHT) ? camera_tight(car, i, far, near) : 0;
        for (uint32_t k = 0; k < 3; k++) mem_w32(c, at + 4 * k, (uint32_t)(int32_t)lround(far[k] + (near[k] - far[k]) * z));
    }
    c->r[4] = car, c->r[5] = (uint32_t)i;
    mem_w32(c, VIEW_SPLIT, (uint32_t)shape); /* (the game picks its offset and aim by this) */
    F_80102BE8_orig(c);
    mem_w32(c, VIEW_SPLIT, split);
    if (moved)
        for (uint32_t k = 0; k < 3; k++) mem_w32(c, at + 4 * k, (uint32_t)own[k]);
}

void F_8011C530_orig(CPU *c);
void mirrors_toggle(int p); /* mirrors.c */
/* One view: the camera (Select + Up: record +0x10C, 2..4) the player chose, kept in their profile (hud_camera; the game
 * starts each map on 2: issue 123). Put back in a battle's first steps, here, where the player's own press acts. The view is this
 * machine's (not in the state's hash); for a second, as a rollback may bring the step before it back. */
/* Split screen too (the user's 2026-12-09): the view key (+0xD7) changes that player's camera, as one view's; the game's
 * own use of it there, the split's layout, only in Options > Video now. Each player's own, kept in their profile. */
static int cam_steps[4];
static uint32_t hop_car[4]; /* (below: Grasshopper's hop; each player's) */
static unsigned long long far_start[4];
void four_cam_round(void) /* (fixes.c hud_round: a round starts) */
{
    for (int k = 0; k < 4; k++) cam_steps[k] = 60, far_on[k] = 0, far_block[k] = 0, hop_car[k] = 0, fp_car[k] = 0, crane_car[k] = 0;
}

/* 1 while player h's own Twister tornado or Grasshopper leap runs: her key's special state (decomp request 33-2a: a
 * duplicate's state is selected into the game's globals and put back, nothing else changed; no rand()) */
/* a player's Grasshopper special fired (profile/feat_hooks.c, not refunded): without a target near her it is a hop alone (the
 * game's spin-out of kind 7, state.spin +0xA7 until she lands), no leap state; her car until then */
int humans_slot(int h); /* vplus/humans.c: the human's player on this machine (-1: another machine's) */
void four_special_fired(uint32_t car)
{
    int who = humans_slot((int)((car - RB_humanCars) / HUMAN_REC_SIZE));
    if (who >= 0 && who < 4 && (mem_r32(&M.cpu, car + 0x90) & 0xFF) == 0x60u && mem_r8(&M.cpu, car + 0xA7)) hop_car[who] = car;
}

/* Target picks and dead humans. (Grasshopper's leap skips them in the game's C since decomp request 139.) */
/* a human car dead, out of lives, or out of play: also from the start (Oaf 2026-12-10: "the invisible ones that stick
 * around from the beginning of the match"): a record left vacant (a spectator, a player who left: portHumanLeave) or
 * out (+0x9C) */
static int human_out_of_play(CPU *c, int i)
{
    static uint32_t vacant = 1;
    if (vacant == 1) vacant = port_sym("portHumanVacant");
    uint32_t vmask = vacant ? mem_r32(c, vacant) : 0; /* .mask: bit h, human record h vacant */
    uint32_t rec = guest_call(GA(0x8011CEE8u), (uint32_t)i, 0, 0, 0); /* humanCarGet */
    return (int32_t)mem_r32(c, rec + 0x1F0) <= 0 || mem_r8(c, rec + 0x9C) || (i < 32 && (vmask >> i) & 1); /* stats.hp */
}
static int humans_out_objects(CPU *c, uint32_t objs[16])
{
    int n = (int)guest_call(GA(0x8011CEDCu), 0, 0, 0, 0), k = 0; /* humanCarCount */
    for (int i = 0; i < n && k < 16; i++)
        if (human_out_of_play(c, i)) objs[k++] = guest_call(GA(0x8011CB50u), (uint32_t)i, 0, 0, 0); /* humanCarObject */
    return k;
}
/* a target pick (f, its first argument the picker's record, the second 1 a human's) without the human cars out of play:
 * their objects get the picker's own id meanwhile, its "not myself" test skips them; put back at once */
static void pick_without_out(CPU *c, void (*f)(CPU *), const char *what)
{
    uint32_t a0 = c->r[4], a1 = c->r[5], a2 = c->r[6], a3 = c->r[7];
    uint32_t objs[16], ids[16];
    int k = humans_out_objects(c, objs);
    if (k) { /* the picker's own object (human: .player +0; computer: .index +4) and its id */
        uint32_t so = a1 ? guest_call(GA(0x8011CB50u), (uint32_t)(int16_t)mem_r16(c, a0), 0, 0, 0)
                         : guest_call(GA(0x8011CB70u), (uint32_t)(int16_t)mem_r16(c, a0 + 4), 0, 0, 0); /* aiCarObject */
        uint32_t own = mem_r32(c, so + 0x118);
        for (int j = 0; j < k; j++) ids[j] = mem_r32(c, objs[j] + 0x118), mem_w32(c, objs[j] + 0x118, own);
        fprintf(stderr, "%s: %d human car%s out of play left out of the target pick\n", what, k, k == 1 ? "" : "s");
    }
    c->r[4] = a0, c->r[5] = a1, c->r[6] = a2, c->r[7] = a3;
    f(c);
    for (int j = 0; j < k; j++) mem_w32(c, objs[j] + 0x118, ids[j]);
}

/* weaponTaserTarget (801075C8, Outlaw 2's taser): the nearest car in range, computer cars with health only, but any
 * human, dead and invisible ones too (Enough Boxes's report). With Outlaw 2's balancing, its later ticks
 * (portBalanceTaserRetry, in weaponArcsDraw: interp.c) the same way, by place (several shooters there, one id no use):
 * the out cars' objects far away meanwhile */
void F_801075C8_orig(CPU *c);
void vp_side_locks(int on); /* fixes.c: Juggernaut, Hunted: the cars no missile locks onto, for this pick */
void vp_TaserTarget(CPU *c)
{
    vp_side_locks(1);
    if (vp_on(VP_BAL_OUTLAW2)) pick_without_out(c, F_801075C8_orig, "taser");
    else F_801075C8_orig(c);
    vp_side_locks(0);
}
/* weaponHomingLeapInit (8010EF44, Grasshopper's leap): the nearest car ahead, by the missiles' rules on who is a target
 * (Da Toasty Mane's report, 2026-12-29: in co-op she leapt at her teammates; team games had it since request 123) */
void F_8010EF44_orig(CPU *c);
void vp_LeapInit(CPU *c)
{
    vp_side_locks(1);
    F_8010EF44_orig(c);
    vp_side_locks(0);
}
static uint32_t far_objs[16], far_at[16][3];
static int far_n;
void taser_retry_hide(CPU *c)
{
    far_n = vp_on(VP_BAL_OUTLAW2) ? humans_out_objects(c, far_objs) : 0;
    for (int j = 0; j < far_n; j++)
        for (uint32_t a = 0; a < 3; a++) far_at[j][a] = mem_r32(c, far_objs[j] + 0xA8 + 4 * a), mem_w32(c, far_objs[j] + 0xA8 + 4 * a, 0x3FFFFFFF);
}
void taser_retry_show(CPU *c)
{
    for (int j = 0; j < far_n; j++)
        for (uint32_t a = 0; a < 3; a++) mem_w32(c, far_objs[j] + 0xA8 + 4 * a, far_at[j][a]);
    far_n = 0;
}

/* carCrashStart (800E6D14): Hammerhead driving up onto a car, his special (a charge each time). Onto a wreck too: the
 * special wasted on a dead car (Joodeh's report). With his balancing not onto one: 0, the ram as any other car's */
void F_800E6D14_orig(CPU *c);
void vp_CarCrashStart(CPU *c)
{
    uint32_t car = c->r[4], other = c->r[6];
    int human = (int)(c->r[5] & 0xFF), other_human = (int)(c->r[7] & 0xFF);
    if (vp_on(VP_BAL_HAMMERHEAD) && (mem_r32(c, car + (human ? 0x90u : 0x30u)) & 0xFF) == 0x20u) {
        int dead = other_human ? (int32_t)mem_r32(c, other + 0x1F0) <= 0 || mem_r8(c, other + 0x9C)
                               : (int16_t)mem_r16(c, other + 0x5A0) <= 0;
        if (dead) { c->r[2] = 0; return; }
    }
    F_800E6D14_orig(c);
}

static int special_runs(CPU *c, uint32_t car, int h, int who)
{
    uint32_t type = mem_r32(c, car + 0x90) & 0xFF;
    if (type != 0xA0u && type != 0x60u) return 0;
    int mod_specials_own(int slot); /* vplus/mod_specials.c */
    if (mod_specials_own((int16_t)mem_r16(c, car + 4))) return 0; /* (Pit Viper on Grasshopper: her venom is no leap, the user's 2026-12-17) */
    static uint32_t key_fn = 1, sel_fn, rest_fn;
    if (key_fn == 1) key_fn = port_sym("portCarKey"), sel_fn = port_sym("portCarSpecialSelect"), rest_fn = port_sym("portCarSpecialRestore");
    int slot = (int16_t)mem_r16(c, car + 4);
    uint32_t t = 0;
    if (key_fn && sel_fn && rest_fn) t = guest_call(sel_fn, guest_call(key_fn, (uint32_t)slot, type, 0, 0), 0, 0, 0);
    int r;
    if (type == 0xA0u) { /* weaponTornadoState: timer (s16), ... the firer's car object at +0x10 */
        const uint32_t ts = GA(0x80184DC0u);
        r = (int16_t)mem_r16(c, ts) > 0 && mem_r32(c, ts + 0x10) == guest_call(GA(0x8011CB50u), (uint32_t)h, 0, 0, 0); /* humanCarObject */
    } else { /* homingLeapState: active (s8), the leaping car's slot at +0x0C */
        const uint32_t ls = GA(0x80184DD4u);
        r = (int8_t)mem_r8(c, ls) != 0 && (int16_t)mem_r16(c, ls + 0x0C) == slot;
        if (hop_car[who] == car && !mem_r8(c, car + 0xA7)) hop_car[who] = 0; /* (landed) */
        r = r || hop_car[who] == car;
    }
    if (t) guest_call(rest_fn, t, 0, 0, 0);
    return r;
}
void vp_CarViewHotkeys(CPU *c) /* carViewHotkeys(car): its split toggle with 3 players flips player 1's half (top or left); none with 4 */
{
    uint32_t car = c->r[4];
    uint32_t before = mem_r32(c, VIEW_SPLIT);
    uint32_t radar = mem_r32(c, GA(0x80180A6Cu)), list = mem_r32(c, GA(0x80180A70u)); /* hudRadarVisible, hudWeaponListVisible */
    if (getenv("TM2PC_HOTKEY_DEBUG"))
        for (uint32_t k = 0xD4; k <= 0xE6; k++)
            if (mem_r8(c, car + k)) fprintf(stderr, "hotkeys %llu: player %u key +0x%X\n", (unsigned long long)M.vblanks, (car - RB_humanCars) / HUMAN_REC_SIZE, k);
    int who = humans_slot((int)((car - RB_humanCars) / HUMAN_REC_SIZE)); /* (the keys: this machine's player's screen) */
    static uint8_t rear_held[4];
    /* (online: a step run again (rollback) replays the press: only the live step's counts. Each replay toggled again,
     * and its rtToggleRearView picked the mirror's frame record against a restored flag: the mirror's order table
     * drawn into the frame on screen, garbage and a freeze (Terror, Sage, 2026-11-22). The mirror is this machine's
     * own: net/rb_state.c keeps it across a batch, mirrors_rear_pair its record) */
    extern int rbs_resimulating;
    int again = rbs_resimulating;
    if (before != 0 && who >= 0 && who < 4) { /* split screen (the game has no mirror there): the rear-view key (+0xD9), each player's own */
        uint8_t held = mem_r8(c, car + 0xD9);
        if (!again && held && !rear_held[who] && !mem_r8(c, car + 0xA7) && !mem_r8(c, car + 0x9C)) mirrors_toggle(who);
        if (!again) rear_held[who] = held;
    } else if (before == 0 && who == 0) { /* one view: the key goes Full, Small, Off (the game's own only on and off) */
        uint8_t held = mem_r8(c, car + 0xD9);
        if (again) held = rear_held[0]; /* (a re-run: nothing new) */
        if (held && !rear_held[0] && !mem_r8(c, car + 0xA7) && !mem_r8(c, car + 0x9C)) {
            int mirror_mode(int p);
            mirrors_toggle(0);
            int on = mem_r32(c, GA(0x801809DCu)) != 0, want = mirror_mode(0) != 0; /* rtRearViewActive */
            if (on != want) guest_call(GA(0x800D1BB8u), 0, 0, 0, 0); /* rtToggleRearView */
        }
        rear_held[0] = held;
    }
    /* the game's own toggle (one view): not again (the port's above), never in a re-run. The key byte only hidden from
     * it and put back after: the byte is state, the same on every machine (each derives it from the inputs; carViewHotkeys
     * runs for this machine's humans only). Cleared for good, the presser's machine parted from the others at the next
     * hash (Terror, Sage: "Connection trouble" after the mirror) */
    int rear_key = before == 0 && who == 0 ? mem_r8(c, car + 0xD9) : 0;
    if (rear_key) mem_w8(c, car + 0xD9, 0);
    /* split screen: the view key hidden from the game (its layout toggle), the camera changed below (put back after: the
     * byte is state, as the rear key's) */
    int mine = who >= 0 && who < 4 && (before != 0 || who == 0);
    int view_key = before != 0 && mine ? mem_r8(c, car + 0xD7) : 0;
    if (view_key) mem_w8(c, car + 0xD7, 0);
    uint32_t cam = mem_r32(c, car + 0x10C);
    F_8011C530_orig(c);
    extern int killcam_replaying;
    int replay_playing(void); /* vplus/replay.c */
    if (mine && !again && !killcam_replaying && !replay_playing()) {
        static uint8_t view_held[4];
        if (view_key && !view_held[who] && !mem_r8(c, car + 0xA7) && !mem_r8(c, car + 0x9C) && cam >= 2 && cam <= 4) {
            guest_call(GA(0x800E7380u), car, cam >= 4 ? 2u : cam + 1u, 0, 0); /* carSetViewMode: the next (2, 3, 4) */
            fprintf(stderr, "camera: player %d's view %u (split screen)\n", who + 1, cam >= 4 ? 2u : cam + 1u);
        }
        if (before != 0) view_held[who] = (uint8_t)view_key;
        uint32_t now = mem_r32(c, car + 0x10C);
        int chosen = hud_of(who)->camera; /* 0..2: views 2..4; 3: first person, over view 2 (view 2, without VP_FIRST_PERSON) */
        uint32_t cam_kept = chosen == 3 ? 2u : 2u + (uint32_t)chosen;
        int pressed = now != cam && now >= 2 && now <= 4;
        if (pressed) { /* (the player's press) */
            cam_steps[who] = 0;
            int next = (int)now - 2;
            if (vp_on(VP_FIRST_PERSON) && !far_on[who]) {
                if (chosen == 3) next = 0;                   /* (after it the first again: the game went from 2 to 3) */
                else if (cam == 4 && now == 2) next = 3;     /* (after the farthest) */
                if (now != (next == 3 ? 2u : 2u + (uint32_t)next)) guest_call(GA(0x800E7380u), car, 2, 0, 0), now = 2; /* carSetViewMode */
            }
            if (next != chosen) {
                hud_players[who].camera = next;
                if (profile_hud_owner(who)[0]) profile_hud_save(who);
                cam_kept = now;
            }
        }
        /* Twister's tornado and Grasshopper's leap: the far camera (view 3, or 4 for Farthest) while it runs (Gibbers's idea). A press
         * meanwhile is the player's: kept, and no far camera again until that special is over (it came back the next
         * step: the key "stopped working", Oaf 2026-12-10). At most 15 s, should the special's state stay set. This
         * machine's view only. */
        int runs = 0;
        if (vp_on(VP_AUTO_FAR_CAM) || far_on[who]) {
            int h = (int)((car - RB_humanCars) / HUMAN_REC_SIZE);
            runs = vp_on(VP_AUTO_FAR_CAM) && !mem_r8(c, car + 0x9C) && special_runs(c, car, h, who);
        }
        if (!runs) far_block[who] = 0;
        if (far_on[who] && (pressed || M.vblanks - far_start[who] > 900)) far_on[who] = 0, far_block[who] = 1;
        if (runs && !far_on[who] && !far_block[who] && now >= 2 && now <= 4) {
            far_on[who] = 1, far_start[who] = M.vblanks;
            far_view[who] = vp_value(VP_AUTO_FAR_CAM) == 1 && now < 4 ? 3 : 4; /* Far (view 3) or Farthest (4), Gibbers's; never nearer than theirs */
            if (now != (uint32_t)far_view[who]) guest_call(GA(0x800E7380u), car, (uint32_t)far_view[who], 0, 0); /* carSetViewMode */
            fprintf(stderr, "camera: player %d far for the special (view %u before) at VBlank %llu\n", who + 1, now, (unsigned long long)M.vblanks);
        } else if (!runs && far_on[who]) {
            far_on[who] = 0;
            fprintf(stderr, "camera: player %d's special over at VBlank %llu\n", who + 1, (unsigned long long)M.vblanks);
        }
        /* The player's own view, whatever the game set (Oaf 2026-12-10): a round's restart puts back the last view set
         * (the far camera's 4, had the special run over the round's end: stuck far); a start, a drop-in and the game's
         * own rule for covered ground (carUpdateContacts: views 3 and 4 become 2 under a roof, and stayed 2 after it)
         * set 2. Under a roof (the front-left wheel's ground class 1) the game's 2 stays, as in retail. Online a rollback
         * puts the record back, its view too, and replays the steps without this (`again`): the far camera's 4 came back
         * after the special was over, and stayed (Darkside's and Oaf's logs, 2026-12-10: every special "over, view 2",
         * yet stuck far). So the view wanted is set again in every live step it differs: 4 while the special's far
         * camera is on, else the player's own. */
        now = mem_r32(c, car + 0x10C);
        uint32_t want = far_on[who] ? (uint32_t)far_view[who] : cam_kept;
        if (now >= 2 && now <= 4 && now != want && !mem_r8(c, car + 0xA7) && !mem_r8(c, car + 0x9C)) {
            cam_kept = want;
            int kind = (int16_t)mem_r16(c, car + 0x5CC); /* wheels (+0x5A4) .wheel[0] (+0x18) .kind (+0x10) */
            int covered = kind >= 0 && kind < 256 && mem_r8(c, GA(0x801AAAA6u) + (uint32_t)kind) == 1; /* worldSectionGroundClass */
            static int covered_was[4];
            if (covered != covered_was[who]) {
                covered_was[who] = covered;
                fprintf(stderr, "camera: player %d %s a roof (view %u, theirs %u) at VBlank %llu\n", who + 1, covered ? "under" : "out from under", now, cam_kept, (unsigned long long)M.vblanks);
            }
            if (!covered || cam_kept == 2) {
                guest_call(GA(0x800E7380u), car, cam_kept, 0, 0); /* carSetViewMode */
                fprintf(stderr, "camera: player %d's view %u again (was %u)\n", who + 1, cam_kept, now);
                /* the mirror back (one view): the game's view 4 turns it off, and its 2 and 3 never on again (Joodeh's
                 * and Darkside's: Farthest's view 4 for Twister's and Grasshopper's specials took the mirror away) */
                if (who == 0 && !again && mem_r32(c, VIEW_SPLIT) == 0 && cam_kept != 4) {
                    int mirror_mode(int p);
                    int on = mem_r32(c, GA(0x801809DCu)) != 0, wants = mirror_mode(0) != 0; /* rtRearViewActive */
                    if (on != wants) guest_call(GA(0x800D1BB8u), 0, 0, 0, 0); /* rtToggleRearView */
                }
            }
        }
    }
    if (view_key) mem_w8(c, car + 0xD7, (uint8_t)view_key);
    { /* tests: TM2PC_TEST_SPLIT_FLIP=V, the split setting flipped at VBlank V as Options does (four_split_now) */
        static long long flip_at = -2;
        if (flip_at == -2) flip_at = getenv("TM2PC_TEST_SPLIT_FLIP") ? atoll(getenv("TM2PC_TEST_SPLIT_FLIP")) : -1;
        if (flip_at >= 0 && M.vblanks >= (uint64_t)flip_at) {
            flip_at = -1;
            settings_video.split = settings_video.split == 1 ? 2 : 1;
            if (four_vn() == 3) settings_video.split3 = !settings_video.split3; /* (3 players: the quarters too) */
            four_split_now();
        }
    }
    if (rear_key) mem_w8(c, car + 0xD9, (uint8_t)rear_key);
    if (getenv("TM2PC_HOTKEY_DEBUG") && (mem_r32(c, GA(0x80180A6Cu)) != radar || mem_r32(c, GA(0x80180A70u)) != list))
        fprintf(stderr, "hotkeys %llu: radar %08x -> %08x, list %08x -> %08x\n", (unsigned long long)M.vblanks, radar, mem_r32(c, GA(0x80180A6Cu)), list, mem_r32(c, GA(0x80180A70u)));
    if (!hud_of(who >= 0 && who < 4 ? who : 0)->buttons) { /* HUD buttons in battle off: the HUD menu's settings stay */
        mem_w32(c, GA(0x80180A6Cu), radar);
        mem_w32(c, GA(0x80180A70u), list);
        /* except: Select + Left turns the radar on and off (the game's radar key, +0xDA); Select + Down the next HUD
         * style (TM2 Icon, TM2 List, TM:Black, TM:2012; the weapon list key, +0xDB), kept. Online, not in a step run again
         * (each replayed the press: a style or several skipped, and whichever it ended on saved: Noopy's 2026-12-21); the two
         * flags stay this machine's across a batch (net/rb_state.c) and the host's state (net/game_tm2.c) */
        static uint8_t radar_held[4], list_held[4];
        if (!again && who >= 0 && who < 4 && !mem_r8(c, car + 0xA7) && !mem_r8(c, car + 0x9C)) {
            uint8_t rk = mem_r8(c, car + 0xDA), lk = mem_r8(c, car + 0xDB);
            if (rk && !radar_held[who])
                mem_w8(c, GA(0x80180A6Cu) + (uint32_t)who, (uint8_t)!mem_r8(c, GA(0x80180A6Cu) + (uint32_t)who)); /* hudRadarVisible */
            if (lk && !list_held[who]) {
                HudSettings *h = &hud_players[who];
                int i = (h->style % 3 ? h->style % 3 + 1 : h->full_weapons != 0) + 1;
                h->style = i % 4 < 2 ? 0 : i % 4 - 1;
                if (i % 4 < 2) h->full_weapons = i % 4;
                mem_w8(c, GA(0x80180A70u) + (uint32_t)who, (uint8_t)(i % 4 == 1)); /* hudWeaponListVisible */
                if (profile_hud_owner(who)[0]) profile_hud_save(who);
                fprintf(stderr, "hud: player %d style %d (VBlank %llu)\n", who + 1, i % 4, (unsigned long long)M.vblanks);
            }
            radar_held[who] = rk;
            list_held[who] = lk;
        }
    }
    if (!four_vn() || mem_r32(c, VIEW_SPLIT) == before) return;
    guest_call(GA(0x800D1C24u), before, 0, 0, 0); /* viewSetSplitMode back */
    if (four_vn() == 3 && !four_quarters) {
        four_left = !four_left;
        settings_video.split = four_left ? 2 : 1; /* (kept as the setting) */
        settings_save_section("video");
        port_config_sync();
        fprintf(stderr, "four players: player 1 %s\n", four_left ? "left" : "top");
    }
    four_views_create();
    guest_call(GA(0x800FB0B0u), 0, 0, 0, 0);      /* hudInitPanels */
}

/* Online, the host's state in place (net/game_tm2.c): this machine's own split and views again. The state brought the
 * host's (one view for its one player): a split screen PC here with 2-4 players drew one view, half of it over the menu's
 * last picture (the user's 2026-11-26). Nothing for one player here. */
/* A replay is one view, however many played on the recording PC (the user's 2026-12-30: one person watches it). But
 * offline the game's own drawing of each view runs a part of the battle: the mines' and bombs' fuses, the flames, the
 * arcs, the flash, the animations. A battle recorded with 2-4 views has them that often a step, so here the views left
 * out are drawn where the game drew them (after the world's step: hle_VSync, the frame's wait) into a list never shown.
 * (Online they are the step's own: once, whatever the views) */
static int replay_views, replay_ticked;
void four_replay_views(int n) { replay_views = n; } /* vplus/replay.c: the recording's views (0, 1: nothing left out) */
void four_replay_step(void) { replay_ticked = 0; } /* hle_SetFrameStart: a new step */
void four_replay_ticks(uint32_t ra)
{
    if (replay_views < 2 || replay_ticked || ra < GA(0x800D1318u) || ra >= GA(0x800D1A08u) || mem_r32(&M.cpu, VIEW_SPLIT)) return;
    replay_ticked = 1;
    static int off = -1; /* tests: TM2PC_TEST_REPLAY_NO_TICKS, without them (the battle must differ then) */
    if (off < 0) off = getenv("TM2PC_TEST_REPLAY_NO_TICKS") != NULL;
    if (off) return;
    void mirrors_unseen_view(void); /* vplus/mirrors.c */
    for (int k = 1; k < replay_views; k++) {
        streaks_draw_only = k >= 2; /* (views 3-4's: as vp_RenderScene draws them) */
        mirrors_unseen_view();
        streaks_draw_only = 0;
    }
}
void four_one_view_again(void) /* (net/game_tm2.c: watching, one player here: a split host's split undone) */
{
    if (humans_local_count() >= 2 || !mem_r32(&M.cpu, VIEW_SPLIT)) return;
    guest_call(GA(0x800D1C24u), 0, 0, 0, 0); /* viewSetSplitMode */
    guest_call(GA(0x800FB0B0u), 0, 0, 0, 0); /* hudInitPanels */
    fprintf(stderr, "views: one view again (watching: the host's split came with its state)\n");
}
/* (online, the host's state in place) views 3-4's own objects (each one's camera, the camera's place, the sky) at the end
 * of the game's object pool, where nothing else is: left out of the machines' hash (net/rb_state.c). Made by the game they
 * came after the battle's last object and moved its count: a PC with 3-4 players of its own in a match hosted by one with
 * fewer never had the host's state again, a re-sync every second the whole match (found 2026-12-07) */
uint32_t four_pool_end(void) { return GA(0x8019A950u) + 0x128u * 346u; } /* csObjectPool: 352 objects, the last 6 */
static void view_objects(void)
{
    if (mem_r32(&M.cpu, GA(0x801810DCu)) > 346u) return; /* (csPoolCount: the pool full, the game's own way) */
    const uint32_t of[3] = {RB_viewCameraObjects, RB_viewCameraObjectTable, RB_viewFollowObjects};
    for (uint32_t k = 2; k < (uint32_t)four_vn() && k < 4; k++)
        for (uint32_t a = 0; a < 3; a++) {
            uint32_t from = mem_r32(&M.cpu, of[a] + (a == 2 ? 4u : 0u)), to = four_pool_end() + 0x128u * (3u * (k - 2) + a);
            if (!from || mem_r32(&M.cpu, of[a] + 4u * k)) continue; /* (the host's own: its state has them) */
            for (uint32_t i = 0; i < 0x128u; i += 4) mem_w32(&M.cpu, to + i, mem_r32(&M.cpu, from + i));
            mem_w32(&M.cpu, of[a] + 4u * k, to);
        }
}
static void two_views(uint32_t mode) /* the game's own two views made again: 1 side by side, 2 top and bottom */
{
    guest_call(GA(0x800D1C24u), mode, 0, 0, 0); /* viewSetSplitMode (its hook: the setting) */
    static const uint32_t modes[3][2] = {{1, 4}, {5, 6}, {2, 3}};
    guest_call(GA(0x80119CA0u), VIEW0_FRAMES, modes[mode][0], 0, 0); /* viewCreateWithCamera */
    guest_call(GA(0x80119CA0u), VIEW1_FRAMES, modes[mode][1], 1, 0);
    guest_call(GA(0x800FB0B0u), 0, 0, 0, 0); /* hudInitPanels */
}
/* Options > Video > Split screen changed in a 2-player battle (the pause menu): the new split now, not from the next
 * match (KinggZZ's v1.1.19 report: set to side by side, still top and bottom). Offline, two views only: the game's own
 * views made again in the new shape, as four_views_again does online */
void four_split_now(void)
{
    int feats_in_battle(void); /* (every mode: ui_battle_live is a Challenge Match only, a tournament kept the old split) */
    if (!feats_in_battle() || humans_local_count() >= 0 || !mem_r32(&M.cpu, VIEW_SPLIT)) return;
    if (four_vn() == 3) { /* 3 players: player 1's half, or a quarter each */
        if (four_left == (settings_video.split != 1) && four_quarters == (settings_video.split3 != 0)) return;
        four_split_mode(0);
        four_views_create();
        guest_call(GA(0x800FB0B0u), 0, 0, 0, 0); /* hudInitPanels */
        fprintf(stderr, "views: 3 players now %s (the setting changed in the battle)\n",
                four_quarters ? "a quarter each" : four_left ? "player 1 left" : "player 1 on top");
        return;
    }
    if (four_vn()) return;
    uint32_t mode = settings_video.split == 1 ? 2u : 1u;
    if (mem_r32(&M.cpu, VIEW_SPLIT) == mode) return;
    two_views(mode);
    fprintf(stderr, "views: split now %s (the setting changed in the battle)\n", mode == 1 ? "side by side" : "top and bottom");
}
void four_views_again(void)
{
    int local = humans_local_count();
    if (local < 2 && !mem_r32(&M.cpu, VIEW_SPLIT)) return; /* (one player here, one view already) */
    /* one player here and a host with a split screen: its split came with its state, this machine's screen cut in two, its
     * bottom half another view (Vossik's 2026-12-01); one view again (the hook gives 0 for one player) */
    uint32_t mode = local < 2 ? 0u : local == 2 ? (settings_video.split == 1 ? 2u : 1u) : 2u; /* (viewSetSplitMode; its hook,
                                                                              * fixes.c, picks the rest: 3-4 players' own) */
    guest_call(GA(0x800D1C24u), mode, 0, 0, 0); /* viewSetSplitMode */
    if (four_vn()) {
        view_objects();
        four_views_create();
        for (uint32_t k = 2; k < (uint32_t)four_vn(); k++) /* viewSetParent (viewCreateWithCamera's, for a camera it makes) */
            guest_call(GA(0x801562D4u), mem_r32(&M.cpu, RB_viewCameraObjectTable + 4u * k), k, 0, 0);
    } else { /* 1-2 players here: the game's own views made again, as the level's load makes them (arenaSetup). The split mode
            * alone left the host's views: a host with one player has its mirror (mode 4) in view 2's place, and viewProc
            * puts a mirror view at view 1's camera, turned back and down, so a split screen PC's player 2 saw from their
            * partner's car, looking at the floor behind it; far off once the partner respawned elsewhere (Godslayer's
            * photo, 2026-12-05: "the camera stuck somewhere", a split screen online) */
        static const uint32_t modes[3][2] = {{1, 4}, {5, 6}, {2, 3}}; /* (one view and its mirror; side by side; top and bottom) */
        guest_call(GA(0x80119CA0u), VIEW0_FRAMES, modes[mode][0], 0, 0);                            /* viewCreateWithCamera */
        guest_call(GA(0x80119CA0u), mode ? VIEW1_FRAMES : VIEW0_FRAMES + 0x200u, modes[mode][1], 1, 0); /* (the mirror's pair) */
    }
    guest_call(GA(0x800FB0B0u), 0, 0, 0, 0);    /* hudInitPanels */
    /* the HUD records came with the host's state (snapshot, not hashed): a host with one player had only record 1's
     * weapon pictures (UAdashInitDashboardIcons fills record 2 only with a split at the level's load), so this machine's
     * player 2 to 4 got pickups and no weapons in their HUD (Godslayer's nephew, 2026-12-04). Theirs again from record 1:
     * the count, the weapon pictures and names, the digits and the lap's (the same in every record the game fills) */
    static const uint32_t icons[3][2] = {{0xFC, 0x588}, {0x620, 0x670}, {0x6B8, 0x70C}};
    for (int k = 1; k < local && k < 4; k++) {
        uint32_t to = RB_hudPlayerRecords + 1900u * (uint32_t)k;
        if ((int16_t)mem_r16(&M.cpu, to + 0xFC) > 0) continue;
        for (int r = 0; r < 3; r++)
            for (uint32_t i = icons[r][0]; i < icons[r][1]; i += 4) mem_w32(&M.cpu, to + i, mem_r32(&M.cpu, RB_hudPlayerRecords + i));
        fprintf(stderr, "views: player %d's HUD weapon pictures again (the host's state had none)\n", k + 1);
    }
    fprintf(stderr, "views: this machine's %d views again (the host's state in place)\n", local);
}

/* ---- HUDs: one per player ----
 * Each player's HUD is the horizontal split's (hudDrawSplitHorizontal, its
 * record and radar; records 3-4 copies of record 2 as the game sets it up:
 * the split HUDs use the same numbers), laid out for its view by
 * hud_layout.c. */
#define HUD_RECORD 1900u
#define HUD_RADAR rc_hud_radar_bytes /* (0x70 + 0x40 a blip: 0x370 retail, the 16-car variant's 15 blips 0x430) */
int four_hud_narrow(int player); /* a player's view is 160 wide */
int four_hud_narrow(int player)
{
    return four_views() && player >= 0 && player < four_vn() && view_shape[player] != 2;
}
void four_view_size(int player, int *w, int *h) /* a player's view, in the game's units */
{
    int m = player >= 0 && player < 4 ? view_mode[player] : 2;
    *w = m == 2 ? 320 : 160;
    *h = m == 5 ? 240 : 120;
}
int four_divider_kind(void) /* hud_layout.c's thin dividers: 4 quarters, 6 three of them, 3 player 1 on top, 5 player 1 left */
{
    return four_views() == 4 ? 4 : four_views() == 3 ? (four_quarters ? 6 : four_left ? 5 : 3) : 0;
}

static void hud_copies(void) /* records and radars 3-4: record 2's, as the game set it up */
{
    for (int k = 2; k < four_vn(); k++) {
        for (uint32_t i = 0; i < HUD_RECORD; i += 4)
            mem_w32(&M.cpu, RB_hudPlayerRecords + HUD_RECORD * (uint32_t)k + i, mem_r32(&M.cpu, RB_hudPlayerRecords + HUD_RECORD + i));
        for (uint32_t i = 0; i < HUD_RADAR; i += 4)
            mem_w32(&M.cpu, RB_hudRadars + HUD_RADAR * (uint32_t)k + i, mem_r32(&M.cpu, RB_hudRadars + HUD_RADAR + i));
        mem_w8(&M.cpu, GA(0x80180A70u) + (uint32_t)k, mem_r8(&M.cpu, GA(0x80180A71u))); /* the weapon list: as player 2's */
    }
}
/* hudRadarArrowsLoad(id, src): the radar's edge arrows, parsed for HUDs 1-2 into each direction's sprites;
 * HUDs 3-4 get the same (moved arrays, rebase_arrays.tsv; the decomp's variant parses all four itself) */
void F_800FD00C_orig(CPU *c);
void vp_HudRadarArrowsLoad(CPU *c)
{
    F_800FD00C_orig(c);
    if (rc_addrmap_count) return;
    const uint32_t arrays[4] = {RB_hudRadarArrowUpSprites, RB_hudRadarArrowDownSprites, RB_hudRadarArrowLeftSprites,
                                RB_hudRadarArrowRightSprites};
    for (int a = 0; a < 4; a++)
        for (uint32_t k = 2; k < 4; k++)
            for (uint32_t i = 0; i < 8; i += 4) mem_w32(&M.cpu, arrays[a] + 8u * k + i, mem_r32(&M.cpu, arrays[a] + i));
}
void F_800FB0B0_orig(CPU *c);
void vp_HudInitPanels(CPU *c) { F_800FB0B0_orig(c); if (four_vn()) hud_copies(); }
void F_800FAA0C_orig(CPU *c);
void vp_HudInitIcons(CPU *c) { F_800FAA0C_orig(c); if (four_vn()) hud_copies(); }
void F_800FC5C4_orig(CPU *c);
void vp_HudRadarInit(CPU *c) { F_800FC5C4_orig(c); if (four_vn()) hud_copies(); }

/* The radars with 3-4 players: the game plots player 2 on radar 1, player
 * 1 on radar 2 and the computer cars on radar 1 (and on radar 2 in the
 * challenge mode, the port's: vp_RadarPlotCar). Here the rest, once a frame
 * after the world's step: players 3-4 on every other player's radar, and on
 * radars 3-4 everyone else (no rand(): the game's stream stays as it is).
 * A quarter's radar starts hidden (it would cover half the view; the
 * radar key shows it). */
/* Players 3-4's radars (and the pairs with them): every player on every other player's radar, every computer
 * car on every player's radar but player 1's (the game's), and player 2's in co-op (the game's too). The game's
 * rule for players 1-2: a car within 400 of the radar owner's height on every frame, a higher or lower one on 1
 * frame in 5 (rand() % 5 == 0, the game's random numbers: a faint dot). In the hybrid the game's C does this
 * (src/port/port_radar.c in decomp/). Tests: TM2PC_TEST_SOLID_RADAR, every dot every frame in both builds. */
static int radar_solid(void)
{
    static int solid = -1;
    if (solid < 0) solid = getenv("TM2PC_TEST_SOLID_RADAR") != NULL;
    return solid;
}
static void plot(int type, uint32_t from_rec, uint32_t pos, int radar)
{
    const uint32_t d = 0x80DD1200u + 16u * (uint32_t)radar;
    int32_t dz = (int32_t)mem_r32(&M.cpu, pos + 8) - (int32_t)mem_r32(&M.cpu, from_rec + 0x6FC + 8);
    if ((dz < 0 ? -dz : dz) >= 400 && !radar_solid() && guest_call(GA(0x80138888u), 0, 0, 0, 0) % 5 != 0) return; /* rand */
    for (uint32_t a = 0; a < 3; a++)
        mem_w32(&M.cpu, d + 4 * a, mem_r32(&M.cpu, pos + 4 * a) - mem_r32(&M.cpu, from_rec + 0x6FC + 4 * a));
    guest_call(GA(0x800FC928u), (uint32_t)type, d, mem_r32(&M.cpu, from_rec + 0x710), (uint32_t)radar); /* hudRadarPlotCar */
}
static void four_radars(void)
{
    if (port_config_on()) return; /* the game's C does it (worldUpdate: portRadarPlot) */
    const uint32_t ai = GA(0x80188B5Cu);
    int n = (int)mem_r32(&M.cpu, GA(0x8018101Cu)), coop = mem_r32(&M.cpu, GA(0x80180FC4u)) == 2; /* gameMode */
    for (int j = 0; j < four_n; j++) { /* radar j */
        uint32_t rj = HUMAN_REC(j);
        for (int i = 0; i < four_n; i++) {
            if (i == j || (i < 2 && j < 2)) continue; /* 1 and 2: the game's */
            uint32_t ri = HUMAN_REC(i);
            if ((int32_t)mem_r32(&M.cpu, ri + 0x1F0) > 0) plot((int)mem_r32(&M.cpu, ri + 0x90), rj, ri + 0x6FC, j);
        }
        if (j == 0 || (j == 1 && coop)) continue; /* the computer cars on these: the game's */
        for (int k = 0; k < n && k < cars_ai_max(); k++) {
            uint32_t rk = ai + AI_REC_SIZE * (uint32_t)k;
            if ((int32_t)mem_r32(&M.cpu, rk + 0x5A0) > 0) plot((int)mem_r32(&M.cpu, rk + 0x30), rj, rk + 0x73C, j);
        }
    }
}
