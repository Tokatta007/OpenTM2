/* Skins from mods/skins (docs/MODDING.md 5) and characters from mods/characters (4): each is the decomp's mod car (car_numbers.h, request 42, CUSTOM_TOURNAMENT_ANSWERS.md items 3 and 5):
 * number 0x20 + m in portModCars[m], built on its base car (the settings byte: the base's stats, special, sounds and
 * hit box), with its own model and textures handed to the load through portCarSource (CAR_GROUPS.md 7.7).
 *
 * - The table: portModCars[m] for every skin without a problem, in the scan's order (so m stays the same while the
 *   game runs); `used` follows its switch in Options > Mods. Car select offers them offline only: online every
 *   machine hashes the cars' models (rollback), so a server's skins only, the same files on every machine
 *   (net/lobby_mods.c: mods_online_set).
 * - Car select (the user's, 2026-10-25): Left / Right go from car to car; Select cycles the highlighted car's looks,
 *   the car's own and then each of its skins that is on (mod_next_look). The carousel's mod children show the base's
 *   turning car until the shown one's own model is loaded (mod_cars_carsel_frame, decomp request 71, CAR_PROFILES.md); the port's
 *   overlays show the skin's name and pictures (mod_car_name, mod_car_picture).
 * - Characters (the user's, 2026-10-26): their own cars in the Left / Right order, after every regular car (Spectre,
 *   Sweet Tooth, Minion and Dark Tooth as offered), in the scan's order; their own name, portraits and model, their own
 *   numbers from [character] (stats, size and hit box, the special's recharge and count, radar color: portCarProfile,
 *   decomp request 70 (CAR_PROFILES.md)), the base's special behavior and sounds. Select gives a character no other looks. Computer cars
 *   drive them too (ui/options.c ui_AiSelect: picked, or Random with Options > Mods' setting).
 * - The load (vplus/four.c's vp_SessionLoad): each car, human or computer, whose car number is a mod gets its car.dmd
 *   and car.tms read into high RAM and its load group pointed at them; every other group reads the disc. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "runtime/runtime.h"
#include "mods/mods.h"
#include "mods/mod_files.h"
#include "mods/skin_box.h"

#define MOD_NAMES 0x80E60000u  /* 64 bytes a name (rollback's node list ends at 0x80E60000: net/rb_state.c) */
#define MOD_TARGETS 0x80E62000u /* 32 bytes a target panel name (portCarProfile's) */
#define MOD_ENDINGS 0x80E63000u /* 32 bytes a character's ending "movie" name: the port's ending page (ui/options.c) */
#define MOD_FILES 0x80E64000u  /* the skins' files during a load */
#define MOD_FILES_END 0x81000000u
static void carsel_inplace_drop(void); /* (below: car select's big models off the carousel, their buffers free) */
enum { MOD_CARS = 128, NAME_BYTES = 64, TARGET_BYTES = 32, FIRST = 0x20, PROFILE_BYTES = 0xA0 };

static int skin_mod[MOD_CARS], skins = -1; /* mod car m: mods_get(skin_mod[m]) (a skin or a character) */
static int is_car(const Mod *m) { return (m->kind == MOD_SKIN || m->kind == MOD_CHARACTER) && m->ok && m->base >= 0; }

static void build(void)
{
    skins = 0;
    if (mods_online()) { /* a server's: its skins in its order, so every machine has the same numbers (rollback hashes
                          * portModCars and the cars' numbers: a machine's other mods must not shift them) */
        for (int k = 0; mods_online_uid(k) != NULL && skins < MOD_CARS; k++) { /* (exactly the server's version) */
            int i = mods_online_mod(k);
            if (i >= 0 && is_car(mods_get(i))) skin_mod[skins++] = i;
        }
        return;
    }
    for (int i = 0; i < mods_count() && skins < MOD_CARS; i++) {
        const Mod *m = mods_get(i);
        if (is_car(m) && !m->alt) skin_mod[skins++] = i; /* (a server's other version: online only) */
    }
}
int mod_cars_count(void)
{
    static int built = -1; /* (again after a scan: a download) */
    if (skins < 0 || built != mods_generation()) { build(); built = mods_generation(); }
    return skins;
}
static const Mod *skin_of(int number) /* a car number's skin, else NULL */
{
    int m = number - FIRST;
    return m >= 0 && m < mod_cars_count() ? mods_get(skin_mod[m]) : NULL;
}
int mod_car_index(int number) /* its mod in the mods list, -1 */
{
    int m = number - FIRST;
    return m >= 0 && m < mod_cars_count() ? skin_mod[m] : -1;
}
int vp_dt_player_offered(void); /* fixes.c: Dark Tooth in car select */
int mod_car_base(int number) /* a car number's base: itself below 0x20 (LOOK_DT2: Dark Tooth), a skin's base, else -1 */
{
    if (number == LOOK_DT2) return 14;
    if (number >= 0 && number < FIRST) return number;
    const Mod *m = skin_of(number);
    return m ? m->base : -1;
}
int mod_car_mod(int number) /* a skin's index in the mods list (mods_get), else -1 */
{
    int m = number - FIRST;
    return m >= 0 && m < mod_cars_count() ? skin_mod[m] : -1;
}
int mod_car_number_of(int mod_index) /* a skin's car number, from its index in the mods list; -1 */
{
    for (int m = 0; m < mod_cars_count(); m++)
        if (skin_mod[m] == mod_index) return FIRST + m;
    return -1;
}
int mod_car_on(int number) /* a skin that is on (offered, loadable) */
{
    if (number == LOOK_DT2) return vp_dt_player_offered();
    const Mod *m = skin_of(number);
    return m && mod_on(m);
}
int mod_car_is_character(int number) /* a character's number (on or off) */
{
    const Mod *m = skin_of(number);
    return m && m->kind == MOD_CHARACTER;
}
/* the characters that are on, in the scan's order (the server's online): how many, and the k-th one's number */
int mod_characters(void)
{
    int n = 0;
    for (int k = FIRST; k < FIRST + mod_cars_count(); k++) n += mod_car_is_character(k) && mod_car_on(k);
    return n;
}
int mod_character(int i)
{
    for (int k = FIRST; k < FIRST + mod_cars_count(); k++)
        if (mod_car_is_character(k) && mod_car_on(k) && i-- == 0) return k;
    return -1;
}
/* One driver from several packs ([character] driver = darkside: TM1's Darkside and TM3's): one car-select entry, the
 * first that is on in the scan's order; Select goes on to the others (mod_next_look). A character with no driver: its own */
static const char *driver_of(int k)
{
    const Mod *m = mod_car_is_character(k) ? skin_of(k) : NULL;
    return m && m->driver[0] ? m->driver : NULL;
}
int mod_car_lead(int number) /* the car-select entry a character is under (a skin, a game car: itself) */
{
    const char *d = driver_of(number);
    if (!d) return number;
    for (int k = FIRST; k < number; k++)
        if (mod_car_on(k) && driver_of(k) && !strcmp(driver_of(k), d)) return k;
    return number;
}
int mod_select_characters(void) /* car select's character entries: one per driver */
{
    int n = 0;
    for (int k = FIRST; k < FIRST + mod_cars_count(); k++) n += mod_car_is_character(k) && mod_car_on(k) && mod_car_lead(k) == k;
    return n;
}
int mod_select_character(int i)
{
    for (int k = FIRST; k < FIRST + mod_cars_count(); k++)
        if (mod_car_is_character(k) && mod_car_on(k) && mod_car_lead(k) == k && i-- == 0) return k;
    return -1;
}
/* the mod cars with an ending to watch (Movies > Mods): the characters that are on, and the skins that are on with an
 * ending of their own (ending.mpg or ending.txt; the user's 2026-12-17: the TM1 skins' endings there too), in order */
int mod_car_picture(int number, const char *file, char *path, int size); /* (below) */
static int has_ending(int k)
{
    char path[700];
    return mod_car_is_character(k) || mod_car_picture(k, "ending.mpg", path, sizeof path) ||
           mod_car_picture(k, "ending.txt", path, sizeof path);
}
int mod_ending_cars(void)
{
    int n = 0;
    for (int k = FIRST; k < FIRST + mod_cars_count(); k++) n += mod_car_on(k) && has_ending(k);
    return n;
}
int mod_ending_car(int i)
{
    for (int k = FIRST; k < FIRST + mod_cars_count(); k++)
        if (mod_car_on(k) && has_ending(k) && i-- == 0) return k;
    return -1;
}
/* a regular car's skins that are on (not its own look), up to max into out: how many (Random computer drivers' looks) */
int mod_skins_of(int base, int *out, int max)
{
    int n = 0;
    for (int k = FIRST; k < FIRST + mod_cars_count() && n < max; k++)
        if (mod_car_base(k) == base && !mod_car_is_character(k) && mod_car_on(k)) out[n++] = k;
    return n;
}
/* Select in car select: the next look of the highlighted car (its own, then each of its skins that is on, in order) */
int mod_next_look(int number)
{
    int base = mod_car_base(number);
    if (base >= 0 && mod_car_is_character(number)) { /* a character: the next of its driver's, round to the first (none: itself) */
        const char *d = driver_of(number);
        if (!d) return number;
        for (int k = number + 1; k < FIRST + mod_cars_count(); k++)
            if (mod_car_on(k) && driver_of(k) && !strcmp(driver_of(k), d)) return k;
        return mod_car_lead(number);
    }
    if (base < 0) return number;
    if (number == 14 && vp_dt_player_offered()) return LOOK_DT2; /* (Dark Tooth: his second phase next, then his skins) */
    for (int k = number < FIRST ? FIRST : number + 1; k < FIRST + mod_cars_count(); k++)
        if (mod_car_base(k) == base && !mod_car_is_character(k) && mod_car_on(k) && !skin_of(k)->stand_in) return k; /* (one not here: nothing to show) */
    return base;
}
int mod_car_has_looks(int car) { return mod_next_look(car) != car; } /* (the car has a skin on) */
const char *mod_car_name(int number) /* a skin's or a character's name, else NULL */
{
    if (number == LOOK_DT2) return "Dark Tooth: Phase 2";
    const Mod *m = skin_of(number);
    return m ? m->name : NULL;
}
/* a skin's picture file (portrait_1.bmp, portrait_2.bmp, portrait_hq.bmp) when it has one, else 0 */
/* a mod car's bio (bio.<ext>, a label before it too: mods/mod_files.c), read aloud on CAR INFO: 1 and its path. A skin's
 * its own only: one without keeps the menus' song (never its character's bio, the user's 2026-12-23) */
int mod_car_bio(int number, char *path, int size)
{
    const Mod *m = skin_of(number);
    return m && mod_sound_file(m->dir, m->kind, "bio", path, (size_t)size, NULL, 0) == 1;
}
int mod_car_picture(int number, const char *file, char *path, int size)
{
    const Mod *m = skin_of(number);
    if (!m) return 0;
    snprintf(path, (size_t)size, "%s%s", m->dir, file);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* portCarProfile[m] (decomp request 70, CAR_PROFILES.md 2): a character's own numbers from its mod.ini (mods.c
 * check_stats), its name on the target panel; a skin's entry empty (its car's numbers, MODDING.md 5). Match state the
 * rollback hashes: written from the mods' files only, so the same on every machine with the server's mods. */
static void write_profiles(void)
{
    static uint32_t prof = 1;
    if (prof == 1) prof = port_sym("portCarProfile");
    if (!prof) return;
    for (int m = 0; m < MOD_CARS; m++) {
        uint32_t e = prof + PROFILE_BYTES * (uint32_t)m;
        for (uint32_t w = 0; w < PROFILE_BYTES; w += 4) mem_w32(&M.cpu, e + w, 0);
        const Mod *mod = m < mod_cars_count() ? mods_get(skin_mod[m]) : NULL;
        if (!mod || mod->kind != MOD_CHARACTER) continue;
        const ModStats *s = &mod->stats;
        uint32_t target = MOD_TARGETS + TARGET_BYTES * (uint32_t)m;
        int len = 0; /* (the HUD's font: upper-case letters, digits and spaces) */
        for (const char *c = mod->name; *c && len < 15; c++) {
            char u = (char)toupper((unsigned char)*c);
            if ((u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || (u == ' ' && len && mem_r8(&M.cpu, target + (uint32_t)len - 1) != ' '))
                mem_w8(&M.cpu, target + (uint32_t)len++, (uint8_t)u);
        }
        while (len && mem_r8(&M.cpu, target + (uint32_t)len - 1) == ' ') len--;
        for (int k = len; k < TARGET_BYTES; k++) mem_w8(&M.cpu, target + (uint32_t)k, 0);
        mem_w8(&M.cpu, e, 1);
        mem_w8(&M.cpu, e + 1, (uint8_t)s->n);
        mem_w8(&M.cpu, e + 2, (uint8_t)s->flags);
        mem_w16(&M.cpu, e + 4, (uint16_t)s->step);
        mem_w16(&M.cpu, e + 6, (uint16_t)s->recharge);
        mem_w16(&M.cpu, e + 8, s->flags & MOD_STAT_SPECIAL ? 24 : 0); /* (the pickup capacity: every car's) */
        mem_w8(&M.cpu, e + 0x0A, (uint8_t)s->max_specials);
        for (int k = 0; k < 3; k++) mem_w8(&M.cpu, e + 0x0B + (uint32_t)k, s->radar[k]);
        mem_w32(&M.cpu, e + 0x10, len ? target : 0);
        for (int i = 0; i < s->n; i++) {
            mem_w8(&M.cpu, e + 0x40 + 4u * (uint32_t)i, s->offset[i]);
            mem_w8(&M.cpu, e + 0x41 + 4u * (uint32_t)i, s->width[i]);
            mem_w16(&M.cpu, e + 0x42 + 4u * (uint32_t)i, (uint16_t)s->value[i]);
        }
    }
}

/* the characters' specials (decomp request 73, SPECIAL_TEMPLATES.md, car_numbers.h TM2PortSpecialProfile, 0x48 bytes each by mod): read only
 * while the mod's portCarProfile entry is valid; match state, the same on every machine */
static void write_specials(void)
{
    static uint32_t sp = 1;
    if (sp == 1) sp = port_sym("portSpecialProfile");
    if (!sp) return;
    for (int m = 0; m < MOD_CARS; m++) {
        uint32_t e = sp + 0x48u * (uint32_t)m;
        for (uint32_t w = 0; w < 0x48; w += 4) mem_w32(&M.cpu, e + w, 0);
        const Mod *mod = m < mod_cars_count() ? mods_get(skin_mod[m]) : NULL;
        if (!mod || mod->kind != MOD_CHARACTER) continue;
        const ModStats *s = &mod->stats;
        mem_w16(&M.cpu, e, (uint16_t)s->special);
        mem_w8(&M.cpu, e + 2, (uint8_t)s->sp_n);
        mem_w8(&M.cpu, e + 3, s->ai_ahead);
        mem_w8(&M.cpu, e + 4, s->ai_behind);
        mem_w8(&M.cpu, e + 5, s->ai_fire); /* (request 87: the fire chance, in what was pad[0]) */
        for (int i = 0; i < s->sp_n; i++) {
            mem_w8(&M.cpu, e + 8 + 4u * (uint32_t)i, s->sp_field[i]);
            mem_w16(&M.cpu, e + 10 + 4u * (uint32_t)i, (uint16_t)s->sp_value[i]);
        }
    }
}

/* every frame (port_config_sync): the table and car select's offer */
void mod_cars_sync(int online)
{
    static uint32_t table = 1, sel;
    if (table == 1) { table = port_sym("portModCars"); sel = port_sym("portCarSel"); }
    if (!table || !sel) return;
    static int written = -1;
    if (written != mods_generation()) { /* (and after a switch in Options > Mods) */
        if (written < 0 && mod_cars_count())
            fprintf(stderr, "mods: %d mod car%s in car select (%d character%s)\n", mod_cars_count(),
                    mod_cars_count() == 1 ? "" : "s", mod_characters(), mod_characters() == 1 ? "" : "s");
        if (written < 0 && getenv("TM2PC_MODS_DEBUG")) /* (tests: TM2PC_TEST_P1_SKIN's numbers) */
            for (int m = 0; m < mod_cars_count(); m++) fprintf(stderr, "mods: mod car %d is %s\n", m, mods_get(skin_mod[m])->id);
        written = mods_generation();
        for (int m = 0; m < mod_cars_count(); m++) {
            const Mod *mod = mods_get(skin_mod[m]);
            uint32_t e = table + 0x20u * (uint32_t)m, name = MOD_NAMES + (uint32_t)(NAME_BYTES * m);
            /* the game's copy (carDisplayName: printed with the game's font into its fixed letter sprites, as car select's
             * menu text): MOD_NAME_MAX letters at most, as a profile's name; a longer one wrote past them (decomp request
             * 105: a 34-letter message over the lives text). The port's own screens show the whole name (drawn by it) */
            int cut = 0;
            for (int k = 0; k < NAME_BYTES; k++) {
                int keep = k < MOD_NAME_MAX && !cut && mod->name[k];
                if (!keep) cut = 1;
                mem_w8(&M.cpu, name + (uint32_t)k, keep ? (uint8_t)mod->name[k] : 0);
            }
            mem_w8(&M.cpu, e, mod_on(mod) ? 1 : 0); /* (off: carIsSelectable refuses its number) */
            mem_w8(&M.cpu, e + 1, (uint8_t)mod->base);
            mem_w32(&M.cpu, e + 4, name);
            /* car select's CAR INFO: the base's picture from the disc (carBioPictureFiles), so the game shows its
             * info screen, and over it the mod's own carinfo.bmp (ui_DisplayImage). None: the game's info went back
             * at once (the user's: CAR INFO only redrew the menu) */
            mem_w32(&M.cpu, e + 0x0C, mod->base < 14 ? mem_r32(&M.cpu, GA(0x80164868u) + 4u * (uint32_t)mod->base) : 0u);
            /* the tournament's ending (screenEnding's portCarEnding): a skin its car's movie (the winner movies' table
             * 801648C4: name, frames, wide); a character a name of the port's, which moviePlayEnding never plays: the
             * port's ending page instead (ui_MoviePlayEnding, MODDING.md 6) */
            uint32_t end = MOD_ENDINGS + 32u * (uint32_t)m;
            char mark[32];
            snprintf(mark, sizeof mark, "\\MODS\\ENDING%d", m);
            for (int k = 0; k < 32; k++) mem_w8(&M.cpu, end + (uint32_t)k, (uint8_t)(k < (int)strlen(mark) ? mark[k] : 0));
            uint32_t movie = mod->base < 14 ? GA(0x801648C4u) + 12u * (uint32_t)mod->base : 0;
            int character = mod->kind == MOD_CHARACTER;
            mem_w32(&M.cpu, e + 0x10, character ? end : movie ? mem_r32(&M.cpu, movie) : 0u);
            mem_w32(&M.cpu, e + 0x14, character ? 1u : movie ? mem_r32(&M.cpu, movie + 4) : 0u);
            mem_w32(&M.cpu, e + 0x18, character ? 0u : movie ? mem_r32(&M.cpu, movie + 8) : 0u);
        }
        for (int m = mod_cars_count(); m < MOD_CARS; m++) /* (the rest empty: the same on every machine) */
            for (uint32_t w = 0; w < 0x20; w += 4) mem_w32(&M.cpu, table + 0x20u * (uint32_t)m + w, 0);
        write_profiles();
        write_specials();
    }
    /* (online: a server's mods only; in an online match none: car select's count, read by no step, but the machines compare
     * it: a player whose mods the server used had 57 and the others 0, a desync at every check for the whole match) */
    int netplay_in_match(void); /* net/game_tm2.c */
    mem_w32(&M.cpu, sel, netplay_in_match() || (online && !mods_online()) ? 0u : (uint32_t)mod_cars_count());
    /* the carousel's mod children (the empty node until set): the base's car and labels, in all three copies */
    int count = (int)mem_r32(&M.cpu, sel + 4);
    static int shown = -1; /* tests: TM2PC_MODS_DEBUG, the carousel's children */
    if (count != shown && getenv("TM2PC_MODS_DEBUG")) fprintf(stderr, "mods: car select carousel %d children\n", count);
    shown = count;
    uint32_t blank = sel + 0x10;
    for (int copy = 0; copy < 3 && count > FIRST; copy++) {
        uint32_t node = sel + 0x30 + (uint32_t)copy * (16 + 4 * 160), kids = node + 16;
        for (int k = FIRST; k < count; k++) {
            int base = mod_car_base(k);
            if (base < 0 || mem_r32(&M.cpu, kids + 4u * (uint32_t)k) != blank) continue;
            mem_w32(&M.cpu, kids + 4u * (uint32_t)k, mem_r32(&M.cpu, kids + 4u * (uint32_t)base));
        }
    }
}

/* a character's ending name (mod_cars_sync's, moviePlayEnding's argument): its car number, else -1 */
int mod_cars_ending_number(uint32_t name)
{
    if (name < MOD_ENDINGS || name >= MOD_ENDINGS + 32u * MOD_CARS || (name - MOD_ENDINGS) % 32) return -1;
    int number = FIRST + (int)((name - MOD_ENDINGS) / 32);
    return mod_car_is_character(number) ? number : -1;
}
/* a mod car's uid (a profile's [mod_endings] key), else NULL */
const char *mod_car_uid(int number)
{
    const Mod *m = skin_of(number);
    return m ? m->uid : NULL;
}
/* human h's car number: a mod's while the settings' byte is its base (as the load reads it), else the byte */
int mod_cars_human_car(int h)
{
    static uint32_t numbers = 1, more;
    if (numbers == 1) { numbers = port_sym("portSettingsHumanCar"); more = port_sym("sessionPortHumanCars"); }
    const uint32_t S = GA(0x8016475Cu);
    int byte = h < 2 ? (int8_t)mem_r8(&M.cpu, S + 8 + (uint32_t)h) : more && h < 16 ? (int8_t)mem_r8(&M.cpu, more + (uint32_t)(h - 2)) : -1;
    if (!numbers || h < 0 || h >= 16) return byte;
    int number = (int16_t)mem_r16(&M.cpu, numbers + 2u * (uint32_t)h);
    return number >= FIRST && mod_car_base(number) == byte ? number : byte;
}

/* the same before the match's cars load: players 3..'s bytes are written only then (four.c), so until it their own car
 * `byte` (a Mod Tournament's first opponents: a computer car came on player 4's Warthog) */
int mod_cars_human_chosen(int h, int byte)
{
    static uint32_t numbers = 1;
    if (numbers == 1) numbers = port_sym("portSettingsHumanCar");
    if (h < 2) return mod_cars_human_car(h);
    if (!numbers || h >= 16) return byte;
    int number = (int16_t)mem_r16(&M.cpu, numbers + 2u * (uint32_t)h);
    return number >= FIRST && mod_car_base(number) == byte ? number : byte;
}

/* players 3..16's car numbers (the settings keep their bytes in sessionPortHumanCars, written by four.c): a skin's
 * number, or -1 (the byte's car), so a skin of an earlier match is never left over */
/* (four.c: the texture banks) a player among the first `humans` drives a mod car (a skin or a character): its own
 * textures, as large as a modder makes them (Joodeh's Darkside, 178 KB: 4 of its images found no room in a tournament
 * arena's VRAM, "Relocatable texture not loaded"); in a bank of its own they always fit */
int mod_cars_human_on(int humans)
{
    static uint32_t numbers = 1;
    if (numbers == 1) numbers = port_sym("portSettingsHumanCar");
    const uint32_t S = GA(0x8016475Cu);
    static uint32_t more = 1;
    if (more == 1) more = port_sym("sessionPortHumanCars");
    for (int h = 0; numbers && h < humans && h < 16; h++) {
        int number = (int16_t)mem_r16(&M.cpu, numbers + 2u * (uint32_t)h);
        int byte = h < 2 ? (int8_t)mem_r8(&M.cpu, S + 8 + (uint32_t)h) : more ? (int8_t)mem_r8(&M.cpu, more + (uint32_t)(h - 2)) : -1;
        if (number >= FIRST && mod_car_on(number) && byte == mod_car_base(number)) return 1;
    }
    const char *t = getenv("TM2PC_TEST_P1_SKIN"); /* (tests: player 1's skin, set at the load) */
    return t && atoi(t) >= 0 && atoi(t) < mod_cars_count() && humans > 0;
}
void mod_cars_human_number(int h, int number)
{
    static uint32_t numbers = 1;
    if (numbers == 1) numbers = port_sym("portSettingsHumanCar");
    mod_dt2_human(h, number);
    if (!numbers || h < 2 || h >= 16) return;
    mem_w16(&M.cpu, numbers + 2u * (uint32_t)h, (uint16_t)(number >= FIRST && mod_car_on(number) ? number : -1));
}

static uint32_t read_into(const char *dir, const char *name, uint32_t at, uint32_t end)
{
    char path[700];
    snprintf(path, sizeof path, "%s%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint32_t n = 0;
    int ch;
    while (at + n < end && (ch = fgetc(f)) != EOF) mem_w8(&M.cpu, at + n++, (uint8_t)ch);
    int more = fgetc(f) != EOF;
    fclose(f);
    return more ? 0 : n; /* (too big for the room left: the disc's instead) */
}

/* before sessionLoadArenaAndCars: every group's source (a car on a mod, human or computer: its files; else the disc).
 * The load groups (decomp CAR_GROUPS.md 7.7): human h is group h + 1, opponent i group humans + i + 1. A mod's files
 * are read once and handed to each of its cars (portCarLoadGroup copies them). humans -1: none (online without the
 * server's mods). */
static int group_number[33]; /* this load: each load group's mod number (0: the disc's car) */
int mod_cars_group_number(int g) { return g >= 0 && g < 33 && group_number[g] ? group_number[g] : -1; }
int mod_cars_group_file(int g) /* the same, when the group's files are the mod's too (a character's): a skin's are its car's, -1 */
{
    int number = mod_cars_group_number(g);
    return mod_car_is_character(number) ? number : -1;
}
int mod_of_slot(int slot) /* the mod a car (its object slot) drives this match: its index in the mods list, else -1 */
{
    static uint32_t groups = 1;
    if (groups == 1) groups = port_sym("portCarGroups");
    if (!groups || slot < 0 || slot >= 64) return -1; /* (TM2_CAR_SLOT_CAP) */
    return mod_car_mod(mod_cars_group_number((int)mem_r32(&M.cpu, groups + 4u * (uint32_t)slot))); /* (portCarGroups.slot_group) */
}
/* a mod car number's team paint (its body palette entries, a bit each; MODDING.md 4.2): NULL keeps its own colors */
const unsigned char *mod_car_team_paint(int number)
{
    const Mod *m = skin_of(number);
    return m && m->stats.has_team ? m->stats.team_paint : NULL;
}
const unsigned char *mod_car_team_paint_more(int number, int picture) /* (team_paint_N) its picture's, 1 the second; NULL none */
{
    const Mod *m = skin_of(number);
    return m && picture >= 1 && picture <= 7 && (m->stats.team_more >> (picture - 1) & 1) ? m->stats.team_paint_more[picture - 1] : NULL;
}
int mod_car_carsel_middle(int number) /* car select: its model's middle from its base car's, along its length (0: the same) */
{
    const Mod *m = skin_of(number);
    return m ? m->stats.carsel_middle : 0;
}
int mod_car_carsel_up(int number) /* car select: how much higher it stands (model units) */
{
    const Mod *m = skin_of(number);
    return m ? m->stats.carsel_up : 0;
}
int mod_car_carsel_far(int number) /* car select: its own distance (percent of the usual; 0: its base car's) */
{
    const Mod *m = skin_of(number);
    return m ? m->stats.carsel_far : 0;
}
void mod_car_team_look(int number, int *strength, int *brightness, int *lift) /* how its paint takes the color (percent) */
{
    const Mod *m = skin_of(number);
    if (m && m->stats.has_team) *strength = m->stats.team_strength, *brightness = m->stats.team_brightness, *lift = m->stats.team_lift;
}
void mod_cars_load(int humans)
{
    static uint32_t src = 1, numbers;
    if (src == 1) { src = port_sym("portCarSource"); numbers = port_sym("portSettingsHumanCar"); }
    memset(group_number, 0, sizeof group_number);
    if (!src) return;
    for (uint32_t g = 0; g <= 32; g++)
        for (uint32_t w = 0; w < 4; w++) mem_w32(&M.cpu, src + 16 * g + 4 * w, 0);
    if (!numbers || !mod_cars_count() || humans < 0) return;
    const uint32_t S = GA(0x8016475Cu);
    const char *t = getenv("TM2PC_TEST_P1_SKIN"); /* tests: player 1 on skin m, as car select would set it */
    if (t && atoi(t) >= 0 && atoi(t) < mod_cars_count() && humans > 0) {
        mem_w16(&M.cpu, numbers, (uint16_t)(FIRST + atoi(t)));
        mem_w8(&M.cpu, S + 8, (uint8_t)mod_car_base(FIRST + atoi(t))); /* (the settings byte: its base) */
    }
    const char *t2 = getenv("TM2PC_TEST_P2_SKIN"); /* (and player 2) */
    if (t2 && atoi(t2) >= 0 && atoi(t2) < mod_cars_count() && humans > 1) {
        mem_w16(&M.cpu, numbers + 2, (uint16_t)(FIRST + atoi(t2)));
        mem_w8(&M.cpu, S + 9, (uint8_t)mod_car_base(FIRST + atoi(t2)));
    }
    int opponents = mem_r8(&M.cpu, S + 5);
    void mod_sounds_preload(int mod); /* vplus/mod_sounds.c: their sounds read now, none mid-match (request 37) */
    struct { int m; uint32_t tms, tms_n, dmd, dmd_n; } read[16];
    int nread = 0;
    carsel_inplace_drop(); /* (car select's big models' buffers: MOD_FILES is this load's now) */
    void skin_original_drop(void); /* skin_original.c: its copies too */
    skin_original_drop();
    uint32_t at = MOD_FILES;
    for (int car = 0; car < humans + opponents && car < 32; car++) {
        int number;
        if (car < humans) {
            if (car >= 16) continue;
            number = (int16_t)mem_r16(&M.cpu, numbers + 2u * (uint32_t)car);
            static uint32_t more = 1; /* (players 3..: their bytes in sessionPortHumanCars) */
            if (more == 1) more = port_sym("sessionPortHumanCars");
            int byte = car < 2 ? (int8_t)mem_r8(&M.cpu, S + 8 + (uint32_t)car)
                               : more ? (int8_t)mem_r8(&M.cpu, more + (uint32_t)(car - 2)) : -1;
            if (byte != mod_car_base(number)) continue; /* (a number left from another match: the car the settings hold) */
        } else /* settingsGetOpponentCar: the mod's number while its byte is the base, else the byte */
            number = (int)guest_call(GA(0x8013783Cu), S, (uint32_t)(car - humans), 0, 0);
        static int all = -1; /* tests: TM2PC_TEST_ALL_SKINS=K, every car on its Kth skin (or its last; none: its own look) */
        if (all < 0) all = getenv("TM2PC_TEST_ALL_SKINS") ? atoi(getenv("TM2PC_TEST_ALL_SKINS")) : 0;
        for (int k = 0, left = all, of = number; all && of < FIRST && k < mod_cars_count() && left; k++)
            if (mods_get(skin_mod[k])->kind == MOD_SKIN && mods_get(skin_mod[k])->base == of) number = FIRST + k, left--;
        int m = number - FIRST;
        if (m < 0 || m >= mod_cars_count() || !mod_car_on(number)) continue;
        const Mod *mod = mods_get(skin_mod[m]);
        if (mod->kind == MOD_SKIN) { /* (looks only, the user's 2026-12-29: the match has the car itself, the disc's files,
                                      * the same on every machine; the skin is drawn in its place where it is wanted and here:
                                      * skin_original.c. Until v1.1.38 its model was the match's, needed by everyone) */
            group_number[car + 1] = number;
            int seen = 0;
            for (int g = 1; g <= car; g++) seen |= group_number[g] == number;
            if (!seen && !mod->stand_in) mod_sounds_preload(skin_mod[m]);
            if (car < humans) fprintf(stderr, "mods: player %d drives %s (%s's car)%s\n", car + 1, mod->name, mod->id, mod->stand_in ? ", not here: its car's own look" : "");
            else fprintf(stderr, "mods: computer car %d drives %s (%s's car)%s\n", car - humans + 1, mod->name, mod->id, mod->stand_in ? ", not here: its car's own look" : "");
            continue;
        }
        int r = 0;
        while (r < nread && read[r].m != m) r++;
        if (r == nread) {
            if (nread == 16) continue;
            uint32_t tms = at, tms_n = read_into(mod->dir, "car.tms", tms, MOD_FILES_END);
            uint32_t dmd = (tms + tms_n + 3) & ~3u, dmd_n = tms_n ? read_into(mod->dir, "car.dmd", dmd, MOD_FILES_END) : 0;
            if (!tms_n || !dmd_n) { fprintf(stderr, "mods: %s: its files did not fit (the car's own instead)\n", mod->name); continue; }
            read[nread].m = m, read[nread].tms = tms, read[nread].tms_n = tms_n, read[nread].dmd = dmd, read[nread].dmd_n = dmd_n;
            nread++;
            at = (dmd + dmd_n + 3) & ~3u;
        }
        uint32_t e = src + 16u * (uint32_t)(car + 1);
        group_number[car + 1] = number;
        mem_w32(&M.cpu, e, read[r].tms);
        mem_w32(&M.cpu, e + 4, read[r].tms_n);
        mem_w32(&M.cpu, e + 8, read[r].dmd);
        mem_w32(&M.cpu, e + 12, read[r].dmd_n);
        if (car < humans) fprintf(stderr, "mods: player %d drives %s (%s's car)\n", car + 1, mod->name, mod->id);
        else fprintf(stderr, "mods: computer car %d drives %s (%s's car)\n", car - humans + 1, mod->name, mod->id);
        /* its special's template, when that is a car's whose projectile is in its car file (Sweet Tooth, Mr. Grimm,
         * Spectre, Roadkill, Axel, Shadow: request 35's portCarSpecialLoad, a bit by type >> 4): that file loaded too */
        int tpl = mod->kind == MOD_CHARACTER ? mod->stats.special : 0;
        static uint32_t spec_load = 1;
        if (spec_load == 1) spec_load = port_sym("portCarSpecialLoad");
        if (spec_load && tpl >= 0x10 && tpl < 0x100 && (0x2B22u >> (tpl >> 4) & 1))
            mem_w32(&M.cpu, spec_load, mem_r32(&M.cpu, spec_load) | 1u << (tpl >> 4));
    }
    for (int r = 0; r < nread; r++) mod_sounds_preload(skin_mod[read[r].m]);
}

/* Car select's turning car for a mod car or Dark Tooth (decomp request 71, CAR_PROFILES.md 5-7): at each frame boundary,
 * each player's shown car that has no model of its own on the carousel gets one, through portCarSelLoad into load slot
 * p (its own VRAM bank): a mod's carselect.dmd / .tms, else its car.dmd / .tms; Dark Tooth's BB.DMD / BB.TMS from the
 * disc. The DMD goes straight into the slot's copy, the TMS through MOD_FILES (no load runs in car select). A file
 * that fails keeps the base's car (mod_cars_sync's copy). */
int carsel_shown(int p); /* ui/options.c: player p's car number in car select, -1 none */
enum { CARSEL_LOADS = 4, CARSEL_SLOT = 0x203C0, CARSEL_DMD = 0x3C0, CARSEL_DMD_BYTES = 0x20000, DARK_TOOTH = 14 };
static uint32_t read_disc(const char *path, uint32_t at, uint32_t end)
{
    uint32_t lba, size;
    uint8_t sec[2048];
    if (!cd_find_file(path, &lba, &size) || size > end - at) return 0;
    for (uint32_t n = 0; n < size; n += 2048, lba++) {
        if (!cd_read_sector(lba, sec)) return 0;
        for (uint32_t k = 0; k < 2048 && n + k < size; k++) mem_w8(&M.cpu, at + n + k, sec[k]);
    }
    return size;
}
/* A model larger than the slot's copy (128 KB; Joodeh's high-poly cars): read into a room of its own and drawn where it
 * is (decomp request 130, portCarSelLoadInPlace, CAR_PROFILES.md 5.1). The rooms are the top of MOD_FILES (1.6 MB), each
 * as big as its model, stacked down from the top (320 KB a slot until v1.0.24: Joodeh's 400 KB Warthog did not fit);
 * car select's TMS reads stay under them, a match's mod load comes after car select and drops them first
 * (carsel_inplace_drop). A room stays unchanged until its slot is loaded again or unloaded. */
enum { CARSEL_TMS_ROOM = 0x60000 }; /* (the TMS's room under the models at least: a car's textures, 384 KB) */
static int carsel_inplace[CARSEL_LOADS]; /* (slot k drawn from its room) */
static uint32_t carsel_room[CARSEL_LOADS]; /* (its room's start) */
static uint32_t carsel_lowest(int but) /* the lowest room in use (slot `but` left out: its own is about to go) */
{
    uint32_t low = MOD_FILES_END;
    for (int k = 0; k < CARSEL_LOADS; k++)
        if (k != but && carsel_inplace[k] && carsel_room[k] < low) low = carsel_room[k];
    return low;
}
static uint32_t file_bytes(const char *dir, const char *name)
{
    char path[700];
    snprintf(path, sizeof path, "%s%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n > 0 ? (uint32_t)n : 0;
}
static void carsel_inplace_drop(void) /* every slot drawn from its buffer off the carousel (its buffer free again) */
{
    static uint32_t unload = 1;
    if (unload == 1) unload = port_sym("portCarSelUnload");
    for (int k = 0; k < CARSEL_LOADS; k++)
        if (carsel_inplace[k]) {
            if (unload) guest_call(unload, (uint32_t)k, 0, 0, 0);
            carsel_inplace[k] = 0;
        }
}
static uint32_t carsel_tms_end(void) /* car select's TMS reads: under the rooms in use */
{
    return carsel_lowest(-1);
}
static int carsel_slot_team[CARSEL_LOADS] = {-1, -1, -1, -1};
/* the model player p's view draws for car `number` (Dark Tooth, a mod car): their own slot's, else the slot with it in
 * their team's color, else any with it; 0 none loaded. The carousel has one child a car, the last one loaded */
uint32_t mod_cars_carsel_model(int p, int number, int team)
{
    static uint32_t loads = 1;
    if (loads == 1) loads = port_sym("portCarSelLoads");
    uint32_t any = 0, same = 0;
    for (int k = 0; loads && k < CARSEL_LOADS; k++) {
        uint32_t slot = loads + CARSEL_SLOT * (uint32_t)k, model = mem_r32(&M.cpu, slot + 0x3B8);
        if ((int)mem_r32(&M.cpu, slot) != number || !model) continue;
        if (k == p) return model;
        if (!same && carsel_slot_team[k] == team) same = model;
        if (!any) any = model;
    }
    return same ? same : any;
}
void mod_cars_carsel_frame(void)
{
    static uint32_t loads = 1, load_fn, sel;
    if (loads == 1) { loads = port_sym("portCarSelLoads"); load_fn = port_sym("portCarSelLoad"); sel = port_sym("portCarSel"); }
    /* Dark Tooth's head (request 109's transform node over root 249, the second root under the slot's group) a little
     * back from the truck's front (+y): the user's look, 2026-11-10 */
    for (int k = 0; loads && k < CARSEL_LOADS; k++) {
        uint32_t slot = loads + CARSEL_SLOT * (uint32_t)k, group = slot + 0x390;
        if (mem_r32(&M.cpu, slot + 0x3B8) != group || mem_r32(&M.cpu, slot + 0x0C) != 2) continue;
        uint32_t node = mem_r32(&M.cpu, group + 28), head = node ? mem_r32(&M.cpu, node + 40) : 0;
        if (mem_r8(&M.cpu, node) == 5 && head && mem_r16(&M.cpu, head + 2) == 249)
            mem_w32(&M.cpu, node + 28, (uint32_t)(-40));
    }
    static int failed[CARSEL_LOADS] = {-1, -1, -1, -1}; /* (a number whose files failed: not again this car select) */
    static int slot_dt2[CARSEL_LOADS]; /* (a slot's Dark Tooth: 1 his second phase, the head alone; request 118, DARK_TOOTH_PLAYER.md) */
    int *slot_team = carsel_slot_team; /* (a slot's Dark Tooth or mod car: the team color it was loaded in, -1 its own) */
    int vp_carsel_team(int p); /* ui/options.c: player p's team color in car select, -1 no teams */
    int vp_team_dark_tooth_file(uint32_t buf, int team); /* vplus/fixes.c: his pink in the team's color */
    int vp_team_mod_file(uint32_t buf, int number, int team); /* (a mod car's paint) */
    if (!loads || !load_fn || !sel || (int)mem_r32(&M.cpu, sel + 4) <= DARK_TOOTH) { /* (not the extended carousel) */
        for (int k = 0; k < CARSEL_LOADS; k++) failed[k] = -1, slot_dt2[k] = 0, slot_team[k] = -1;
        carsel_inplace_drop();
        return;
    }
    static uint32_t inplace_fn = 1;
    if (inplace_fn == 1) inplace_fn = port_sym("portCarSelLoadInPlace");
    for (int k = 0; k < CARSEL_LOADS; k++) {
        int number = carsel_shown(k), dt2 = number == LOOK_DT2;
        if (dt2) number = DARK_TOOTH;
        int team = number == DARK_TOOTH || (number > DARK_TOOTH && mod_car_team_paint(number)) ? vp_carsel_team(k) : -1; /* (teams:
                                                                                        * it's in this player's team color) */
        if (number < DARK_TOOTH || (number > DARK_TOOTH && !mod_car_on(number)) || number >= (int)mem_r32(&M.cpu, sel + 4)) continue;
        uint32_t slot = loads + CARSEL_SLOT * (uint32_t)k;
        /* a mod car: one copy on the carousel for every player on it in the same team color, else a copy each;
         * Dark Tooth: each player's own slot (his look and
         * team color: ui/options.c points the carousel's child at it for that player's draw) */
        int shown = 0;
        for (int j = 0; j < CARSEL_LOADS; j++)
            if ((int)mem_r32(&M.cpu, loads + CARSEL_SLOT * (uint32_t)j) == number) {
                if (number != DARK_TOOTH ? slot_team[j] == team : j == k && slot_dt2[j] == dt2 && slot_team[j] == team)
                    shown = 1;
            }
        if (shown || failed[k] == number + (dt2 << 8) + ((team + 1) << 12)) continue; /* (on the carousel already) */
        uint32_t dmd = slot + CARSEL_DMD, dmd_n, tms = MOD_FILES, tms_n;
        int big = 0; /* (the DMD in slot k's own buffer: portCarSelLoadInPlace) */
        if (number == DARK_TOOTH) {
            dmd_n = read_disc("\\DMD\\BB.DMD;1", dmd, dmd + CARSEL_DMD_BYTES);
            tms_n = read_disc("\\TMS\\BB.TMS;1", tms, carsel_tms_end());
            if (tms_n && team >= 0) vp_team_dark_tooth_file(tms, team);
        } else {
            const Mod *mod = mods_get(skin_mod[number - FIRST]);
            int own = mod_car_picture(number, "carselect.dmd", (char[700]){0}, 700);
            dmd_n = read_into(mod->dir, own ? "carselect.dmd" : "car.dmd", dmd, dmd + CARSEL_DMD_BYTES);
            /* (slot k's own buffer about to be read into or replaced: off the carousel first) */
            if (carsel_inplace[k]) {
                static uint32_t unload = 1;
                if (unload == 1) unload = port_sym("portCarSelUnload");
                if (unload) guest_call(unload, (uint32_t)k, 0, 0, 0);
                carsel_inplace[k] = 0;
            }
            tms_n = read_into(mod->dir, own ? "carselect.tms" : "car.tms", tms, carsel_tms_end());
            if (tms_n && team >= 0 && !own) vp_team_mod_file(tms, number, team);
            uint32_t want = file_bytes(mod->dir, own ? "carselect.dmd" : "car.dmd");
            uint32_t at = (carsel_lowest(k) - want) & ~3u; /* (its room: under the others', as big as it is) */
            if (!dmd_n && tms_n && inplace_fn && want && want < carsel_lowest(k) - MOD_FILES &&
                at >= ((MOD_FILES + (tms_n > CARSEL_TMS_ROOM ? tms_n : CARSEL_TMS_ROOM) + 3) & ~3u)) { /* larger than the
                                                                                    * slot's copy: in place */
                dmd = carsel_room[k] = at;
                dmd_n = read_into(mod->dir, own ? "carselect.dmd" : "car.dmd", dmd, dmd + want);
                big = dmd_n != 0;
            } else if (!dmd_n && want > CARSEL_DMD_BYTES)
                fprintf(stderr, "mods: car select: car %d's model (%u bytes) does not fit the room left (%u bytes)\n", number,
                        want, carsel_lowest(k) - MOD_FILES - (tms_n > CARSEL_TMS_ROOM ? tms_n : CARSEL_TMS_ROOM));
        }
        uint32_t index = (uint32_t)number | (dt2 ? 0x10000u : 0u); /* (TM2_CARSEL_DT_PHASE2: the head alone) */
        int r = dmd_n && tms_n ? (int)guest_call7(big ? inplace_fn : load_fn, (uint32_t)k, index, dmd, dmd_n, tms, tms_n, 0) : 0;
        if (big || r == 1) carsel_inplace[k] = big && r == 1;
        if (r != 1) failed[k] = number + (dt2 << 8) + ((team + 1) << 12);
        else slot_dt2[k] = dt2, slot_team[k] = team;
        if (getenv("TM2PC_MODS_DEBUG") || r != 1)
            fprintf(stderr, "mods: car select slot %d shows car %d's own model (%u + %u bytes%s): %d\n", k, number, dmd_n, tms_n,
                    big ? ", in place" : "", r);
    }
}

/* ---- Dark Tooth's second phase (decomp request 118, DARK_TOOTH_PLAYER.md 12) ----
 * A look number of the port's (LOOK_DT2): the game is given Dark Tooth (14), and the human's bit here goes to
 * portDtPlayer.phase2 at the match's load (four.c vp_SessionLoad), only while that human's car is Dark Tooth. Set
 * wherever a human's car number is handed to the game (settingsSetHumanCar's wrap, mod_cars_human_number). */
static unsigned dt2_mask;
int mod_is_look(int number) { return number >= FIRST || number == LOOK_DT2; }
void mod_dt2_human(int h, int number)
{
    if (h < 0 || h >= 16) return;
    if (number == LOOK_DT2) dt2_mask |= 1u << h; /* (not this machine's unlock: online, every machine the same) */
    else dt2_mask &= ~(1u << h);
}
unsigned mod_dt2_mask(void)
{
    static unsigned test = ~0u; /* tests: TM2PC_TEST_DT2, these humans, as if chosen in car select (a save keeps it too) */
    if (test == ~0u) test = getenv("TM2PC_TEST_DT2") ? (unsigned)strtoul(getenv("TM2PC_TEST_DT2"), NULL, 16) : 0;
    return dt2_mask | test;
}
