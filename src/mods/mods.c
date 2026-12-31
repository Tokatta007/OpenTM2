/* Mods (docs/MODDING.md sections 2 and 9): every folder under mods/<kind>/ with a mod.ini is a mod. At start each is
 * checked: its manifest ([mod]: id, uid, name, kind, version, author, game_version, requires), the files its kind
 * needs, the pictures' sizes, the mods it requires. A mod with a problem keeps the first one (the menus show it
 * grayed with it); `tm2pc --check-mod <folder>` prints every problem of one folder, for modders.
 *
 * Reading only: nothing here changes a match. Folders whose name starts with '_' (_TEMPLATE) are examples. */
#define _CRT_RAND_S /* (rand_s: a new mod's uid) */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "mods.h"
#include "mod_files.h"
#include "mod_arena.h" /* (MOD_ARENA_SURFACES) */
#include "voice.h"
#include "skin_box.h"
#include "vplus/cars.h" /* (targets_max) */
#include "music/decoders.h" /* (music_parts: the song's length) */

const char *const mod_kind_folders[MOD_KINDS] = {"characters", "skins", "arenas", "tournaments", "textures", "voices"};
static const char *const kind_names[MOD_KINDS] = {"character", "skin", "arena", "tournament", "textures", "voice"};
static const char *const car_names[15] = { /* car-select numbers 0..14 (profile.c's characters, then Dark Tooth) */
    "Hammerhead", "Outlaw 2", "Warthog", "Mr. Grimm", "Grasshopper", "Thumper", "Spectre",
    "Roadkill", "Twister", "Axel", "Mr. Slam", "Shadow", "Sweet Tooth", "Minion", "Dark Tooth",
};

static Mod mods[MODS_MAX];
static int count;
static int verbose; /* --check-mod: every problem printed */

static void problem(Mod *m, const char *fmt, ...)
{
    char text[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (!m->why[0]) snprintf(m->why, sizeof m->why, "%s", text);
    m->ok = 0;
    if (verbose) printf("  problem: %s\n", text);
}
static void voice_problem(void *m, int is_problem, const char *text) /* a voice pack's (mods/voice.c): a note only printed */
{
    if (is_problem) problem(m, "%s", text);
    else if (verbose) printf("  note: %s\n", text);
}

/* --check-mod: a skin whose car.dmd has the collision box some exporters wrote wrong (mods/skin_box.c): the game
 * repairs it as it loads, so it plays as its car; the note tells its maker to export it again */
static uint32_t box_r32(void *ctx, uint32_t o)
{
    const uint8_t *b = ctx;
    return (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24;
}
static void box_w32(void *ctx, uint32_t o, uint32_t v) { (void)ctx, (void)o, (void)v; }
static void skin_box_note(const Mod *m)
{
    char path[1100];
    snprintf(path, sizeof path, "%scar.dmd", m->dir); /* (dir: with its slash) */
    FILE *f = fopen(path, "rb");
    if (!f) return;
    static uint8_t buf[1 << 20];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    SkinBoxIO io = {buf, box_r32, box_w32};
    if (n == sizeof buf || !skin_box_fix(&io, (uint32_t)n, 0)) return;
    printf("  note: car.dmd's collision box was exported in the wrong format (its normals as 32-bit numbers). The game\n"
           "        repairs it as it loads, so the skin plays as its car; export it again to fix the file itself.\n");
}

/* ---- mod.ini ---- */
typedef struct { char section[32], key[32], value[400]; } IniLine;
enum { INI_MAX = 256 };
typedef struct { IniLine line[INI_MAX]; int n; } Ini;

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    size_t k = 0;
    while (s[k] && isspace((unsigned char)s[k])) k++;
    if (k) memmove(s, s + k, n - k + 1);
}
static int ini_read(const char *path, Ini *ini)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512], section[32] = "";
    ini->n = 0;
    while (fgets(line, sizeof line, f)) {
        char *c = strchr(line, ';'); /* (comments, also after a value) */
        if (c) *c = 0;
        trim(line);
        if (!line[0]) continue;
        if (line[0] == '[') {
            char *e = strchr(line, ']');
            if (e) *e = 0;
            snprintf(section, sizeof section, "%s", line + 1);
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq || ini->n >= INI_MAX) continue;
        *eq = 0;
        IniLine *l = &ini->line[ini->n++];
        snprintf(l->section, sizeof l->section, "%s", section);
        snprintf(l->key, sizeof l->key, "%s", line);
        snprintf(l->value, sizeof l->value, "%s", eq + 1);
        trim(l->key);
        trim(l->value);
    }
    fclose(f);
    return 1;
}
static const char *ini_get(const Ini *ini, const char *section, const char *key)
{
    for (int i = 0; i < ini->n; i++)
        if (!SDL_strcasecmp(ini->line[i].section, section) && !SDL_strcasecmp(ini->line[i].key, key)) return ini->line[i].value;
    return NULL;
}

/* ---- files ---- */
static long file_size(const Mod *m, const char *name)
{
    char path[700];
    snprintf(path, sizeof path, "%s%s", m->dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}
static void need_file(Mod *m, const char *name)
{
    long n = file_size(m, name);
    if (n < 0) problem(m, "missing %s", name);
    else if (n == 0) problem(m, "%s is empty", name);
    else if (n > 16L * 1024 * 1024) problem(m, "%s is over 16 MB", name);
}
/* a picture: a BMP of this size (0: any; negative: at least -w x -h, the same shape), required or not */
static int bmp_size(Mod *m, const char *name, int *w, int *h) /* 0: not a BMP (said), -1: no such file */
{
    char path[700];
    snprintf(path, sizeof path, "%s%s", m->dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char hd[26] = {0};
    size_t got = fread(hd, 1, sizeof hd, f);
    fclose(f);
    if (got < sizeof hd || hd[0] != 'B' || hd[1] != 'M') { problem(m, "%s is not a BMP picture", name); return 0; }
    *w = hd[18] | hd[19] << 8 | hd[20] << 16 | hd[21] << 24;
    *h = hd[22] | hd[23] << 8 | hd[24] << 16 | hd[25] << 24;
    if (*h < 0) *h = -*h; /* (top-down) */
    return 1;
}
static void check_bmp(Mod *m, const char *name, int w, int h, int required)
{
    int pw, ph, got = bmp_size(m, name, &pw, &ph);
    if (got < 0 && required) problem(m, "missing %s", name);
    if (got <= 0) return;
    if (w > 0 && (pw != w || ph != h)) problem(m, "%s is %d x %d, not %d x %d", name, pw, ph, w, h);
    if (w < 0 && (pw < -w || ph < -h || (long)pw * -h != (long)ph * -w))
        problem(m, "%s is %d x %d: %d x %d or larger, the same shape", name, pw, ph, -w, -h);
}
static int car_number(const char *name)
{
    if (!name) return -1;
    for (int i = 0; i < 15; i++)
        if (!SDL_strcasecmp(name, car_names[i])) return i;
    return -1;
}

/* ---- a character's numbers ([character], MODDING.md 4.2; the decomp's CAR_PROFILES.md 2.1 and CAR_STATS.md 2) ----
 * Each key a stats-block field (offset, width) within limits around the 15 cars' own values, so a mod cannot make an
 * unbeatable or broken car by accident (a mass of 100 doubles a human's damage; above it spin-outs turn around). */
static const struct { const char *key; unsigned char offset, width; short lo, hi; } stat_keys[] = {
    {"top_speed", 0x52, 2, 80, 150},    /* the cars: 92 (Sweet Tooth, Mr. Slam) .. 141 (Twister) */
    {"acceleration", 0xAC, 4, 3, 12},   /* 4 (Mr. Slam) .. 11 (Mr. Grimm) */
    {"brakes", 0x5C, 2, 1, 5},          /* 1 (Hammerhead) .. 4 (Thumper) */
    {"turning", 0x4C, 2, 60, 110},      /* the speed below which it turns less: lower turns tighter; 65 .. 105 */
    {"steering", 0x6C, 2, 2, 9},        /* the low-speed steering rate: 3 .. 8 */
    {"slide_speed", 0x56, 2, 20, 150},  /* above it the car slides: 25 (Hammerhead) .. 150 (Minion) */
    {"armor", 0x3A, 2, 50, 300},        /* max HP: 65 (Mr. Grimm) .. 300 (Dark Tooth); a player gets 20 more */
    {"mass", 0x7A, 2, 5, 90},           /* 5 (Mr. Grimm) .. 60 (Minion); Dark Tooth's 100 is his alone */
    {"track_width", 0x48, 2, 40, 180},  /* the hit box: 50 (Shadow) .. 173 (Dark Tooth) */
    {"front_axle", 0x4E, 2, 30, 230},   /*   41 .. 216 */
    {"rear_axle", 0x50, 2, 30, 280},    /*   33 .. 269 (the game's is negative: behind the middle) */
    {"ride_height", 0x42, 2, 8, 120},   /*   12 .. 116 */
    {"roof_height", 0x46, 2, 24, 110},  /*   32 .. 106 */
};
/* the base cars' track width and rollover threshold (+0x48, +0x3E): a wider character tips over as its base would */
static const short base_track[15] = {86, 52, 56, 53, 73, 52, 52, 52, 72, 116, 74, 50, 66, 108, 173};
static const short base_roll[15] = {86, 52, 56, 159, 73, 52, 52, 52, 72, 116, 74, 50, 44, 108, 173};

static int section_value(Mod *m, const Ini *ini, const char *sec, const char *key, int lo, int hi, int *out)
{
    const char *v = ini_get(ini, sec, key);
    if (!v) return 0;
    char *end;
    long n = strtol(v, &end, 10);
    if (end == v || *end || n < lo || n > hi) { problem(m, "[%s] %s = %s: %d to %d", sec, key, v, lo, hi); return 0; }
    *out = (int)n;
    return 1;
}
static int stat_value(Mod *m, const Ini *ini, const char *key, int lo, int hi, int *out)
{
    return section_value(m, ini, "character", key, lo, hi, out);
}

static void add_stat(ModStats *s, int offset, int width, int value);
/* [ai]: the computer driver (CAR_STATS.md 2, its stats-block AI numbers; the cars' own in the comments). Its mood is
 * rolled each time a mood's time is up: hunt (chase its target), attack, or else flee; the chances blend from the
 * full-health ones to the hurt ones as it loses health. Times in the game's ticks (600 most cars'). */
static const struct { const char *key; unsigned char offset; short lo, hi; } ai_keys[] = {
    {"hunt", 0x7C, 0, 100},           /* at full health: 20 (Outlaw) .. 100 (Hammerhead, Mr. Slam, Minion) */
    {"hunt_hurt", 0x7E, 0, 100},      /* at no health: 0 .. 100 */
    {"attack", 0x80, 0, 100},         /* at full health: 0 .. 80 (Outlaw); what is left of 100 is fleeing */
    {"attack_hurt", 0x82, 0, 100},    /* at no health: 0 .. 100 */
    {"hunt_time", 0x86, 150, 3600},   /* 300 .. 3600 (Hammerhead) */
    {"attack_time", 0x88, 150, 3600}, /* 300 .. 1800 (Mr. Grimm) */
    {"flee_time", 0x8A, 150, 3600},   /* 300 .. 600 */
    {"retaliate", 0x8E, 0, 100},      /* the share of its health it takes from one car before attacking it: 7 .. 100 */
    {"pass", 0x90, 0, 100},           /* its chance to try to pass a car in its way: 0 .. 90 */
    {"patience", 0x24, 10, 200},      /* how long a target may pull away before it plans a new way to it: 12 .. 180 */
};
static void check_ai(Mod *m, const Ini *ini)
{
    ModStats *s = &m->stats;
    int v, val[sizeof ai_keys / sizeof ai_keys[0]], set[sizeof ai_keys / sizeof ai_keys[0]];
    for (size_t k = 0; k < sizeof ai_keys / sizeof ai_keys[0]; k++) {
        set[k] = section_value(m, ini, "ai", ai_keys[k].key, ai_keys[k].lo, ai_keys[k].hi, &val[k]);
        if (set[k]) add_stat(s, ai_keys[k].offset, 2, val[k]);
    }
    /* hunt and attack together at most 100 (each set one with its base's other: the mod's own check only) */
    if (set[0] && set[2] && val[0] + val[2] > 100) problem(m, "[ai] hunt + attack = %d: 100 at most", val[0] + val[2]);
    if (set[1] && set[3] && val[1] + val[3] > 100) problem(m, "[ai] hunt_hurt + attack_hurt = %d: 100 at most", val[1] + val[3]);
    if (section_value(m, ini, "ai", "fire_chance", 1, 100, &v)) s->ai_fire = (unsigned char)v;
}
static void add_stat(ModStats *s, int offset, int width, int value)
{
    if (s->n >= MOD_STATS) return;
    s->offset[s->n] = (unsigned char)offset;
    s->width[s->n] = (unsigned char)width;
    s->value[s->n++] = (short)value;
}
static void check_stats(Mod *m, const Ini *ini)
{
    ModStats *s = &m->stats;
    memset(s, 0, sizeof *s);
    int v;
    for (size_t k = 0; k < sizeof stat_keys / sizeof stat_keys[0]; k++) {
        if (!stat_value(m, ini, stat_keys[k].key, stat_keys[k].lo, stat_keys[k].hi, &v)) continue;
        add_stat(s, stat_keys[k].offset, stat_keys[k].width, stat_keys[k].offset == 0x50 ? -v : v);
        if (stat_keys[k].offset == 0x48 && m->base >= 0) add_stat(s, 0x3E, 2, v * base_roll[m->base] / base_track[m->base]);
    }
    if (stat_value(m, ini, "step_height", 40, 160, &v)) s->flags |= MOD_STAT_STEP, s->step = (short)v;
    if (stat_value(m, ini, "ram_damage", 50, 200, &v)) s->ram = (short)v;
    int recharge = 0, most = 0;
    if (stat_value(m, ini, "special_recharge", 300, 2400, &recharge) | stat_value(m, ini, "special_max", 1, 6, &most)) {
        s->flags |= MOD_STAT_SPECIAL; /* (one without the other: the other the base's, 0 in the profile) */
        s->recharge = (short)recharge;
        s->max_specials = (signed char)most;
    }
    /* the special (decomp request 73, SPECIAL_TEMPLATES.md 6): another car's or a pickup weapon's, and its numbers */
    static const struct { const char *name; short type; } templates[] = {
        {"sweet_tooth", 0x10}, {"outlaw", 0x30}, {"warthog", 0x40}, {"mr_grimm", 0x50}, {"thumper", 0x70}, {"spectre", 0x80},
        {"roadkill", 0x90},    {"axel", 0xB0},   {"shadow", 0xD0},  {"minion", 0xE0},   {"fire_missile", 0x101},
        {"homing_missile", 0x102}, {"remote_bomb", 0x103}, {"power_missile", 0x104}, {"napalm", 0x105},
        {"ricochet", 0x106},   {"mega_napalm", 0x10A}, {"freeze_missile", 0x164}};
    const char *sp = ini_get(ini, "character", "special");
    /* the port's own specials (vplus/mod_specials.c): overdrive (no shot: free turbo and a heavier car for a time, the
     * base's special left unfired) and venom (a freeze missile whose hit slows the car and poisons it, no freeze)
     * and molotov (a napalm with a wider, longer ground fire and a blast that pushes cars away) */
    if (sp && !SDL_strcasecmp(sp, "overdrive")) s->port_special = MOD_PS_OVERDRIVE, sp = NULL;
    else if (sp && !SDL_strcasecmp(sp, "venom")) s->port_special = MOD_PS_VENOM, sp = "freeze_missile";
    else if (sp && !SDL_strcasecmp(sp, "molotov")) s->port_special = MOD_PS_MOLOTOV, sp = "napalm";
    s->boost_time = 50, s->boost_mass = 200, s->boost_speed = 125, s->boost_accel = 100, s->slow = 60, s->slow_time = 100, s->poison = 3;
    s->fire_radius = 200, s->fire_time = 200, s->push = s->port_special == MOD_PS_OVERDRIVE ? 0 : 600, s->blast_damage = 15;
    if (stat_value(m, ini, "special_boost_ramp", 0, 100, &v)) s->boost_ramp = (short)v;
    if (stat_value(m, ini, "special_boost_fade", 0, 60, &v)) s->boost_fade = (short)v;
    if (stat_value(m, ini, "flame_left_damaged", 0, 200, &v)) s->flame_left_damaged = (short)v;
    if (stat_value(m, ini, "special_boost_damage", 0, 50, &v)) s->boost_damage = (short)v;
    if (stat_value(m, ini, "special_boost_ram", 100, 300, &v)) s->boost_ram = (short)v;
    if (stat_value(m, ini, "special_boost_one_ram", 0, 1, &v)) s->boost_one_ram = v != 0;
    if (stat_value(m, ini, "special_fire_radius", 100, 200, &v)) s->fire_radius = (short)v;
    if (stat_value(m, ini, "special_fire_time", 100, 600, &v)) s->fire_time = (short)v;
    if (stat_value(m, ini, "special_push", 0, 1000, &v)) s->push = (short)v;
    if (s->port_special == MOD_PS_MOLOTOV && stat_value(m, ini, "special_blast_damage", 0, 8191, &v)) s->blast_damage = (short)v;
    if (stat_value(m, ini, "special_boost_time", 10, 200, &v)) s->boost_time = (short)v;
    if (stat_value(m, ini, "special_boost_mass", 100, 250, &v)) s->boost_mass = (short)v;
    if (stat_value(m, ini, "special_boost_speed", 100, 250, &v)) s->boost_speed = (short)v;
    if (stat_value(m, ini, "special_boost_accel", 100, 400, &v)) s->boost_accel = (short)v;
    s->shot_steps = 1;
    if (stat_value(m, ini, "special_steps", 1, 16, &v)) s->shot_steps = (unsigned char)v;
    if (stat_value(m, ini, "special_slow", 0, 90, &v)) s->slow = (short)v;
    if (stat_value(m, ini, "special_slow_time", 1, 400, &v)) s->slow_time = (short)v;
    if (stat_value(m, ini, "special_poison", 0, 20, &v)) s->poison = (short)v;
    if (sp && SDL_strcasecmp(sp, "own")) {
        size_t k = 0;
        while (k < sizeof templates / sizeof templates[0] && SDL_strcasecmp(sp, templates[k].name)) k++;
        if (k == sizeof templates / sizeof templates[0])
            problem(m, "[character] special = %s: own, a car's (sweet_tooth, outlaw, warthog, mr_grimm, thumper, spectre, "
                       "roadkill, axel, shadow, minion) or a weapon's (fire_missile, homing_missile, remote_bomb, "
                       "power_missile, napalm, ricochet, mega_napalm, freeze_missile) or the port's (overdrive, venom, molotov)", sp);
        else s->special = templates[k].type;
    }
    static const struct { const char *key; unsigned char field; short lo, hi; } sp_keys[] = {
        {"special_damage", 1, 0, 8191},        {"special_freeze_damage", 2, 0, 8191}, {"special_life", 3, 1, 8191},
        {"special_speed", 4, 1, 150},          {"special_turn", 5, 1, 4095},          {"special_range", 6, 1, 4000},
        {"special_height", 7, 1, 4000},        {"special_duration", 8, 40, 400},      {"special_freeze_time", 9, 1, 6000},
        {"special_burn_time", 10, 1, 2000},    {"special_blast_damage", 11, 0, 8191}, {"special_blast_radius", 12, 1, 400},
        {"special_turn_back", 13, 1, 4000}};
    for (size_t k = 0; k < sizeof sp_keys / sizeof sp_keys[0] && s->sp_n < 16; k++)
        if (stat_value(m, ini, sp_keys[k].key, sp_keys[k].lo, sp_keys[k].hi, &v)) {
            s->sp_field[s->sp_n] = sp_keys[k].field;
            s->sp_value[s->sp_n++] = (short)v;
        }
    if (s->port_special == MOD_PS_VENOM) { /* (no freeze: the slow is its hold; a freeze time of 1 tick, unless set) */
        int set = 0;
        for (int k = 0; k < s->sp_n; k++) set |= s->sp_field[k] == 9;
        if (!set && s->sp_n < 16) s->sp_field[s->sp_n] = 9, s->sp_value[s->sp_n++] = 1;
    }
    if (stat_value(m, ini, "ai_special_ahead", 1, 100, &v)) s->ai_ahead = (unsigned char)v;
    if (stat_value(m, ini, "ai_special_behind", 1, 100, &v)) s->ai_behind = (unsigned char)v;
    const char *t = ini_get(ini, "character", "special_trail");
    if (t) {
        int r, g, b;
        if (sscanf(t, "%d , %d , %d", &r, &g, &b) != 3 || r < 0 || g < 0 || b < 0 || r > 255 || g > 255 || b > 255)
            problem(m, "[character] special_trail = %s: red, green, blue (0 to 255 each)", t);
        else s->has_trail = 1, s->trail[0] = (unsigned char)r, s->trail[1] = (unsigned char)g, s->trail[2] = (unsigned char)b;
    }
    const char *c = ini_get(ini, "character", "radar_color");
    if (c) {
        int r, g, b;
        if (sscanf(c, "%d , %d , %d", &r, &g, &b) != 3 || r < 0 || g < 0 || b < 0 || r > 255 || g > 255 || b > 255)
            problem(m, "[character] radar_color = %s: red, green, blue (0 to 255 each)", c);
        else s->flags |= MOD_STAT_RADAR, s->radar[0] = (unsigned char)r, s->radar[1] = (unsigned char)g, s->radar[2] = (unsigned char)b;
    }
    check_ai(m, ini);
}

/* team_paint = 16-47, 80, 82-95: the palette entries (0..255) of car.tms's first image, its body texture, that take
 * the team's color in team games (as the game's cars, vplus/team_paint.h); without it the car keeps its own colors.
 * team_paint_2 .. team_paint_8: the same for car.tms's second to eighth pictures (TM1's Minion's wheels).
 * team_strength, team_brightness, and team_lift (percent): how they take it */
static int team_entries(Mod *m, const char *sec, const char *key, const char *v, unsigned char bits[32])
{
    char list[400];
    snprintf(list, sizeof list, "%s", v);
    for (char *t = strtok(list, ", "); t; t = strtok(NULL, ", ")) {
        char *end;
        long a = strtol(t, &end, 10), b = a;
        if (*end == '-') b = strtol(end + 1, &end, 10);
        if (end == t || *end || a < 0 || b > 255 || a > b) {
            problem(m, "[%s] %s = %s: palette entries 0 to 255, as 16-47, 80", sec, key, v);
            return 0;
        }
        for (long i = a; i <= b; i++) bits[i >> 3] |= (unsigned char)(1 << (i & 7));
    }
    return 1;
}
static void check_team(Mod *m, const Ini *ini, const char *sec)
{
    const char *v = ini_get(ini, sec, "team_paint");
    if (v && !team_entries(m, sec, "team_paint", v, m->stats.team_paint)) return;
    for (int k = 0; k < 7; k++) {
        char key[16];
        snprintf(key, sizeof key, "team_paint_%d", k + 2);
        const char *w = ini_get(ini, sec, key);
        if (!w) continue;
        if (!team_entries(m, sec, key, w, m->stats.team_paint_more[k])) return;
        m->stats.team_more |= (unsigned char)(1 << k);
    }
    if (!v && !m->stats.team_more) return;
    m->stats.has_team = 1;
    int n;
    m->stats.team_strength = section_value(m, ini, sec, "team_strength", 0, 100, &n) ? (short)n : 35;
    m->stats.team_brightness = section_value(m, ini, sec, "team_brightness", 10, 400, &n) ? (short)n : 100;
    m->stats.team_lift = section_value(m, ini, sec, "team_lift", 0, 80, &n) ? (short)n : 0;
}

/* ---- one mod ---- */
static void check_manifest(Mod *m, const Ini *ini)
{
    const char *v;
    snprintf(m->id, sizeof m->id, "%s", (v = ini_get(ini, "mod", "id")) ? v : "");
    snprintf(m->uid, sizeof m->uid, "%s", (v = ini_get(ini, "mod", "uid")) ? v : "");
    snprintf(m->name, sizeof m->name, "%s", (v = ini_get(ini, "mod", "name")) ? v : "");
    snprintf(m->version, sizeof m->version, "%s", (v = ini_get(ini, "mod", "version")) ? v : "");
    snprintf(m->author, sizeof m->author, "%s", (v = ini_get(ini, "mod", "author")) ? v : "");
    snprintf(m->requires, sizeof m->requires, "%s", (v = ini_get(ini, "mod", "requires")) ? v : "");
    snprintf(m->pack_id, sizeof m->pack_id, "%s", (v = ini_get(ini, "mod", "pack_id")) ? v : "");
    snprintf(m->pack, sizeof m->pack, "%s", (v = ini_get(ini, "mod", "pack")) ? v : "");
    for (const char *p = m->pack_id; *p; p++) /* (a pack_id not as ids are: no pack, the mod still fine) */
        if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '-')) { m->pack_id[0] = 0; break; }
    if (!m->pack_id[0]) m->pack[0] = 0;
    else if (!m->pack[0]) snprintf(m->pack, sizeof m->pack, "%s", m->pack_id);
    m->format = (v = ini_get(ini, "mod", "game_version")) ? atoi(v) : 0;
    if (!m->id[0]) problem(m, "mod.ini has no id");
    for (const char *p = m->id; *p; p++)
        if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '-')) {
            problem(m, "the id \"%s\": only lowercase letters, digits and '-'", m->id);
            break;
        }
    if (!m->name[0]) problem(m, "mod.ini has no name");
    if (strlen(m->uid) != 32 || strspn(m->uid, "0123456789abcdef") != 32)
        problem(m, "the uid is not 32 lowercase hex digits (the mod tool makes one)");
    v = ini_get(ini, "mod", "kind");
    if (!v || SDL_strcasecmp(v, kind_names[m->kind]))
        problem(m, "kind = %s in mod.ini, but it is in mods/%s", v ? v : "(none)", mod_kind_folders[m->kind]);
    m->start_off = (v = ini_get(ini, "mod", "start")) && !SDL_strcasecmp(v, "off");
    if (m->format < 1) problem(m, "mod.ini has no game_version");
    else if (m->format > MODS_FORMAT) problem(m, "made for a newer game (game_version %d; this game reads %d)", m->format, MODS_FORMAT);
}
/* an arena's files and arena.ini against the game's limits (mod_arena.c loads them; docs/ARENA_LOADING.md) */
/* arena.dmd's breakables (the level's objects 500-510 and 519-520: targetRegister's, the decomp's MANY_TARGETS.md): each
 * node with such an id (the halfword at +2) as the game's load walks it from the file's roots (dbscanHierarchy: a node
 * under two parents counts twice), the file built for 0x80019C40 as the disc's. -1: not readable */
typedef struct { const uint8_t *b; long n; long visits; } DmdWalk;
static uint32_t dmd_w32(const DmdWalk *w, uint32_t at) { return at + 4 <= (uint32_t)w->n ? (uint32_t)w->b[at] | w->b[at + 1] << 8 | w->b[at + 2] << 16 | (uint32_t)w->b[at + 3] << 24 : 0; }
static int dmd_breakables_under(DmdWalk *w, uint32_t ptr, int deep)
{
    uint32_t o = ptr - 0x80019C40u;
    if (deep > 40 || ptr < 0x80019C40u || (ptr & 3) || o + 40 > (uint32_t)w->n || ++w->visits > 2000000) return 0;
    const uint8_t *p = w->b + o;
    int id = p[2] | p[3] << 8, count = (id >= 500 && id <= 510) || id == 519 || id == 520;
    uint32_t n = 0, at = 0, more = 0;
    switch (p[0]) {
    case 1: n = p[20], at = 24; break;
    case 2: n = dmd_w32(w, o + 16), at = 20, more = 1; break;
    case 3: n = p[11], at = 32; break;
    case 4: n = p[18], at = 20; break;
    case 5: n = p[38], at = 40; break;
    case 9: n = p[6], at = 16; break;
    case 11: n = 2, at = 8; break;
    case 12: n = (uint32_t)(p[6] | p[7] << 8), at = 8; break;
    }
    for (uint32_t i = 0; i < n && i < 4096; i++) {
        uint32_t to = dmd_w32(w, o + at + 4 * i);
        if (more) to = to >= 0x80019C40u ? dmd_w32(w, to - 0x80019C40u + 8) : 0;
        count += dmd_breakables_under(w, to, deep + 1);
    }
    return count;
}
static long dmd_breakables(Mod *m)
{
    char path[700];
    snprintf(path, sizeof path, "%sarena.dmd", m->dir);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = n > 0x20 && n <= 0x400000 ? malloc((size_t)n) : NULL;
    long got = b ? (long)fread(b, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!b || got != n) { free(b); return -1; }
    DmdWalk w = {b, n, 0};
    uint32_t roots = dmd_w32(&w, 0x18);
    long count = 0;
    for (uint32_t i = 0; i < roots && i < 4096 && 0x1C + 4 * i + 4 <= (uint32_t)n; i++)
        count += dmd_breakables_under(&w, dmd_w32(&w, 0x1C + 4 * i), 0); /* (the roots: built for 0x80019C40 too) */
    free(b);
    return count;
}

static void check_arena(Mod *m)
{
    long dmd = file_size(m, "arena.dmd"), pts = file_size(m, "arena.pts"), grp = file_size(m, "arena.grp");
    long rmp = file_size(m, "arena.rmp");
    long tms = file_size(m, "arena.tms");
    long breaks = dmd > 0 ? dmd_breakables(m) : -1; /* (decomp request 146: 256 with the build's TM2_PORT_MANY_TARGETS) */
    if (breaks > targets_max())
        problem(m, "arena.dmd has %ld breakables (objects 500-510, 519-520): at most %d (the game loads the first %d)", breaks,
                targets_max(), targets_max());
    else if (breaks > 50 && verbose)
        printf("  note: arena.dmd has %ld breakables: past 50, v1.1.37 and up (older versions load the first 50)\n", breaks);
    if (dmd > mod_arena_dmd_limit())
        problem(m, "arena.dmd is %ld bytes: at most %s (the game's level memory)", dmd,
                mod_arena_dmd_limit() > MOD_ARENA_DMD_LOW ? "2,097,152" : "737,300");
    else if (dmd > MOD_ARENA_DMD_LOW && verbose)
        printf("  note: arena.dmd is %ld bytes: past 737,300 it loads in the big level area (v1.1.37 and up)\n", dmd);
    if (tms > 737300) problem(m, "arena.tms is %ld bytes: at most 737,300 (it loads to the level memory first)", tms);
    const int points_max = mod_arena_point_limit(); /* (decomp request 147: 512) */
    if (pts > 24L * points_max) problem(m, "arena.pts is %ld bytes: at most %d (%d route points)", pts, 24 * points_max, points_max);
    if (grp > 0 && grp != 6036) problem(m, "arena.grp is %ld bytes, not 6036 (the game's GRP)", grp);
    if (rmp > 0 && (rmp % 28 || rmp > 28L * MOD_ARENA_SURFACES))
        problem(m, "arena.rmp is %ld bytes: 28 a surface, at most %d surfaces", rmp, MOD_ARENA_SURFACES);
    Ini *ini = malloc(sizeof *ini);
    char path[700];
    snprintf(path, sizeof path, "%sarena.ini", m->dir);
    if (!ini || !ini_read(path, ini)) { free(ini); return; }
    const char *v;
    int points = (v = ini_get(ini, "arena", "points")) ? atoi(v) : 0;
    if (points < 1 || points > points_max) problem(m, "[arena] points = %s: 1 to %d (the route points in arena.pts)", v ? v : "(none)", points_max);
    else if (points > 140 && verbose) printf("  note: %d route points: past 140, v1.1.38 and up\n", points);
    else if (pts >= 0 && points * 24 > pts) problem(m, "[arena] points = %d, but arena.pts holds %ld", points, pts / 24);
    v = ini_get(ini, "arena", "sections");
    if (!v || atoi(v) < 1 || atoi(v) > 35) problem(m, "[arena] sections = %s: 1 to 35 (arena.grp's)", v ? v : "(none)");
    v = ini_get(ini, "arena", "surfaces");
    if (!v || atoi(v) < 0 || atoi(v) > MOD_ARENA_SURFACES || (rmp > 0 && atoi(v) > (rmp > 6300 ? rmp : 6300) / 28))
        problem(m, "[arena] surfaces = %s: 0 to %d (arena.rmp's)", v ? v : "(none)", MOD_ARENA_SURFACES);
    if (!(v = ini_get(ini, "arena", "starts"))) problem(m, "[arena] has no starts (route points 0..%d)", points > 0 ? points - 1 : 139);
    else {
        int n = 0;
        for (const char *p = v; *p;) {
            char *end;
            long s = strtol(p, &end, 10);
            if (end == p) { p++; continue; }
            if (s < 0 || (points > 0 && s >= points)) { problem(m, "[arena] starts: %ld is not a route point (0..%d)", s, points - 1); break; }
            n++, p = end;
        }
        if (n > 15) problem(m, "[arena] starts: %d, at most 15", n);
    }
    if ((v = ini_get(ini, "arena", "music_parts"))) { /* its song's parts (runtime/cd_audio.c; the Level Editor's request 40) */
        double from[3], to[3], len = -1;
        int n = mod_arena_parse_parts(v, from, to);
        char song[700], dup[100];
        int got = mod_sound_file(m->dir, MOD_ARENA, "music", song, sizeof song, dup, sizeof dup);
        if (got > 0) { /* (its length) */
            int ch = 0, rate = 0;
            size_t frames = 0;
            const char *why = NULL;
            short *pcm = music_decode(song, &ch, &rate, &frames, &why);
            if (pcm && rate > 0) len = (double)frames / rate;
            free(pcm);
            SDL_AudioSpec spec;
            Uint8 *wav = NULL;
            Uint32 bytes = 0;
            if (!pcm && !why && SDL_LoadWAV(song, &spec, &wav, &bytes) && spec.freq > 0 && spec.channels > 0)
                len = (double)bytes / (SDL_AUDIO_BYTESIZE(spec.format) * spec.channels) / spec.freq;
            SDL_free(wav);
        }
        if (got <= 0) problem(m, "[arena] music_parts, but the arena has no music file");
        else if (!n) problem(m, "[arena] music_parts = %s: from-to, from-to[, from-to] (fights, driving, quiet; seconds)", v);
        else {
            static const char *two[] = {"fights", "quiet"}, *three[] = {"fights", "driving", "quiet"};
            int bad = 0;
            for (int k = 0; k < n; k++) {
                double end = to[k];
                if (end < 0) {
                    end = len > 0 ? len : 1e9;
                    for (int j = 0; j < n; j++) if (from[j] > from[k] && from[j] < end) end = from[j];
                }
                if (len > 0 && (from[k] >= len || end > len + 0.05)) {
                    problem(m, "[arena] music_parts: the %s part (%.2f-%.2f) goes past the song's end (%.2f s)",
                            (n == 2 ? two : three)[k], from[k], end, len);
                    bad = 1;
                } else if (end < from[k] + 1) {
                    problem(m, "[arena] music_parts: the %s part is under a second", (n == 2 ? two : three)[k]);
                    bad = 1;
                }
            }
            const char *ord = ini_get(ini, "arena", "music_order");
            int order[3];
            if (ord && !mod_arena_parse_order(ord, n, order))
                problem(m, "[arena] music_order = %s: %s, each once, in any order", ord, n == 2 ? "fights and quiet" : "fights, driving, and quiet");
            if (!bad && verbose) {
                printf("  note: music: %d parts:", n);
                for (int k = 0; k < n; k++)
                    if (to[k] < 0) printf("%s %s from %.2f s", k ? "," : "", (n == 2 ? two : three)[k], from[k]);
                    else printf("%s %s %.2f-%.2f s", k ? "," : "", (n == 2 ? two : three)[k], from[k], to[k]);
                printf(n == 2 ? " (driving plays the quiet part)\n" : "\n");
            }
        }
    }
    if ((v = ini_get(ini, "arena", "fog")) != NULL) { /* (runtime/gpu_psyz.c; the Level Editor's request 29) */
        int f[5], n = 0;
        for (const char *p = v; *p && n < 5;) {
            char *end;
            const long x = strtol(p, &end, 10);
            if (end == p) { p++; continue; }
            f[n++] = (int)x, p = end;
        }
        if (n < 5 || f[0] < 0 || f[1] <= f[0]) problem(m, "[arena] fog = %s: near, far, r, g, b (far past near)", v);
        else if (verbose) printf("  note: fog from %d to %d, color %d, %d, %d\n", f[0], f[1], f[2], f[3], f[4]);
    }
    if ((v = ini_get(ini, "arena", "roof_chase")) != NULL) { /* (vplus/secret_routes.c; the Level Editor's request 43: its words) */
        char *end;
        long r = strtol(v, &end, 10);
        while (*end == ' ' || *end == '\t') end++;
        if (end == v || (*end && *end != ';') || r < 0 || r > 2) problem(m, "[arena] roof_chase = %s: 0, 1, or 2", v);
        else if (verbose && r) printf("  note: roof chase: %s\n", r == 1 ? "own section only" : "none");
    }
    for (int k = 1; k <= MOD_ARENA_SPINNERS; k++) { /* swinging spinners (mods/spinners.c; the Level Editor's request 38) */
        char key[24];
        snprintf(key, sizeof key, "spinner%d_swing", k);
        if (!(v = ini_get(ini, "arena", key))) continue;
        double d[7];
        int n = 0;
        for (const char *p = v; *p && n < 7;) {
            char *end;
            double x = SDL_strtod(p, &end);
            if (end == p) { p++; continue; }
            d[n++] = x, p = end;
        }
        snprintf(key, sizeof key, "spinner%d", k);
        if (n < 6) problem(m, "[arena] spinner%d_swing = %s: from, to, out, wait, back, wait[, 1]", k, v);
        else if (!ini_get(ini, "arena", key)) problem(m, "[arena] spinner%d_swing without a spinner%d line (its point and axis)", k, k);
        else if (d[2] + d[3] + d[4] + d[5] <= 0) problem(m, "[arena] spinner%d_swing: its seconds are all 0", k);
        else if (verbose)
            printf("  note: spinner %d swings from %g to %g degrees: out %g s, wait %g, back %g, wait %g (%s)\n", k, d[0], d[1], d[2],
                   d[3], d[4], d[5], n > 6 && d[6] == 1 ? "even speed" : "slowing at each end");
    }
    { /* movers' lines since v1.1.38 (mods/movers.c; the Level Editor's requests 34 to 36 and 39: its words), and hidden parts */
        static MaMover mo[MOD_ARENA_MOVERS];
        int has[MOD_ARENA_MOVERS] = {0}, events[MOD_ARENA_EVENTS] = {0};
        memset(mo, 0, sizeof mo);
        for (int i = 0; i < ini->n; i++) {
            const char *key = ini->line[i].key, *val = ini->line[i].value;
            if (SDL_strcasecmp(ini->line[i].section, "arena")) continue;
            char *end;
            if (!SDL_strncasecmp(key, "mover", 5) && key[5] >= '1' && key[5] <= '9') {
                const long k = strtol(key + 5, &end, 10) - 1;
                if (k >= MOD_ARENA_MOVERS) { problem(m, "[arena] %s: at most %d movers", key, MOD_ARENA_MOVERS); continue; }
                if (!mod_arena_mover_line(&mo[k], end, val)) problem(m, "[arena] %s = %s: not understood", key, val);
                else if (!*end) has[k] = 1;
            } else if (!SDL_strncasecmp(key, "event", 5) && key[5] >= '1' && key[5] <= '9') {
                const long k = strtol(key + 5, &end, 10) - 1;
                if (k < MOD_ARENA_EVENTS && !*end) events[k] = 1;
                if (k < MOD_ARENA_EVENTS && !SDL_strncasecmp(end, "_part", 5) && SDL_strcasestr(val, "hidden") && verbose)
                    printf("  note: event %ld's %s: hidden until its delay is up\n", k + 1, end + 1);
            }
        }
        int movers_n = 0, hitting = 0;
        for (int k = 0; k < MOD_ARENA_MOVERS; k++) if (has[k]) movers_n = k + 1;
        for (int k = 1; k <= MOD_ARENA_SPINNERS; k++) { /* spinners that hit (the Level Editor's request 42) */
            char key[24], *end;
            snprintf(key, sizeof key, "spinner%d_hit", k);
            const char *h = ini_get(ini, "arena", key);
            if (!h) continue;
            const long d = strtol(h, &end, 10);
            snprintf(key, sizeof key, "spinner%d", k);
            if (!ini_get(ini, "arena", key)) problem(m, "[arena] spinner%d_hit without a spinner%d line", k, k);
            if (end == h || d < 0 || d > 255) problem(m, "[arena] spinner%d_hit = %s: its damage, 0 to 255", k, h);
            else if (verbose) printf("  note: spinner %d hits: damage %ld\n", k, d);
            hitting++;
        }
        if (movers_n + hitting > MOD_ARENA_MOVERS && hitting)
            problem(m, "[arena] %d movers and %d spinners that hit: %d in all at most", movers_n, hitting, MOD_ARENA_MOVERS);
        for (int k = 0; k < MOD_ARENA_MOVERS; k++) {
            const MaMover *q = &mo[k];
            const int by = q->trigger - 1;
            if (!q->more) continue;
            if (!has[k]) { problem(m, "[arena] mover %d has lines, but no mover%d = speed, damage, ... line", k + 1, k + 1); continue; }
            if (q->n < 1) problem(m, "[arena] mover %d has no points", k + 1);
            if (q->event && !events[q->event - 1]) problem(m, "[arena] mover%d_event = %d: there is no event%d", k + 1, q->event, q->event);
            if (q->until && !events[q->until - 1]) problem(m, "[arena] mover%d_until = %d: there is no event%d", k + 1, q->until, q->until);
            if (q->trigger == 1 && (q->roof[0] <= 0 || q->roof[1] <= 0)) problem(m, "[arena] mover%d_trigger = 0 (a car on its roof), but it has no roof", k + 1);
            if (by > 0 && (by == k + 1 || !has[by - 1])) problem(m, "[arena] mover%d_trigger = %d: %s", k + 1, by, by == k + 1 ? "itself" : "no such mover");
            for (int i = q->n; i < MOD_ARENA_MOVER_POINTS; i++) if (q->wait[i]) problem(m, "[arena] mover%d_wait: point %d, but it has %d", k + 1, i + 1, q->n);
            int waits = 0;
            for (int i = 0; i < MOD_ARENA_MOVER_POINTS; i++) waits += q->wait[i] > 0;
            if (!verbose) continue;
            printf("  note: mover %d: %s", k + 1, q->loop == MA_MOVER_ONCE ? "once" : q->loop ? "a loop" : "back and forth");
            if (q->event) printf(", starts with event %d", q->event);
            if (q->trigger == 1) printf(", starts with a car on its roof");
            if (by > 0) printf(", starts with mover %d", by);
            if (q->level) printf(", level (facing %d)", (q->level_yaw * 360 + 2048) / 4096);
            if (q->roll) printf(", rolls (radius %d)", q->roll);
            if (q->facing) printf(", its front at %d degrees", (q->facing * 360 + 2048) / 4096);
            if (q->turn) printf(", turns %d degrees a second at most", (q->turn * 360 + 2048) / 4096);
            if (q->speeds) printf(", %d speed%s", q->speeds, q->speeds == 1 ? "" : "s");
            if (waits) printf(", %d wait%s", waits, waits == 1 ? "" : "s");
            if (q->until) printf(", gone %g s after event %d starts", q->until_ticks / 60.0, q->until);
            if (q->loop == MA_MOVER_ONCE) printf(q->hide ? ", ends hidden" : ", ends there");
            printf("\n");
        }
    }
    for (int k = 1; k <= MOD_ARENA_LOOPS; k++) { /* sound loops' files (mods/sound_loops.c) */
        char key[24], why[80];
        snprintf(key, sizeof key, "loop%d_file", k);
        if (!(v = ini_get(ini, "arena", key))) continue;
        if (strchr(v, '/') || strchr(v, '\\') || strstr(v, "..")) { problem(m, "[arena] %s = %s: a file in the arena's folder", key, v); continue; }
        ModWav w;
        snprintf(path, sizeof path, "%s%s", m->dir, v);
        if (!mod_wav_read(path, &w, 30, why, sizeof why)) problem(m, "[arena] %s: %s %s", key, v, why);
        mod_wav_free(&w);
    }
    free(ini);
}
/* a tournament pack's lists: names between commas (a text's lines: between |) */
static int tour_list(const char *v, const char *sep, char (*out)[TOUR_PACK_NAME], int max)
{
    int n = 0;
    while (v && *v && n < max) {
        size_t len = strcspn(v, sep);
        snprintf(out[n], TOUR_PACK_NAME, "%.*s", (int)(len < TOUR_PACK_NAME ? len : TOUR_PACK_NAME - 1), v);
        trim(out[n]);
        n += out[n][0] != 0;
        v += len;
        if (*v == sep[0]) v++;
    }
    return n;
}
static int tour_names(const char *v, char (*out)[TOUR_PACK_NAME], int max) { return tour_list(v, ",", out, max); }
static void tour_pack_parse(const Ini *ini, TourPack *t)
{
    memset(t, 0, sizeof *t);
    const char *v = ini_get(ini, "tournament", "levels");
    t->levels = v ? atoi(v) : 0;
    if (t->levels < 0 || t->levels > TOUR_PACK_LEVELS) t->levels = 0;
    t->opponents_n = tour_names(ini_get(ini, "tournament", "opponents"), t->opponents, TOUR_PACK_CARS);
    for (int k = 0; k < t->levels; k++) {
        char sec[16];
        snprintf(sec, sizeof sec, "level%d", k + 1);
        snprintf(t->level[k].arena, sizeof t->level[k].arena, "%s", (v = ini_get(ini, sec, "arena")) ? v : "");
        t->level[k].enemies = (v = ini_get(ini, sec, "enemies")) ? atoi(v) : 0;
        t->level[k].bosses = tour_names(ini_get(ini, sec, "boss"), t->level[k].boss, 2);
        t->level[k].boss_lines = tour_list(ini_get(ini, sec, "boss_text"), "|", t->level[k].boss_text, 4);
    }
    for (int i = 0; i < ini->n && t->endings_n < TOUR_PACK_CARS; i++) {
        if (SDL_strcasecmp(ini->line[i].section, "endings")) continue;
        snprintf(t->ending[t->endings_n].driver, sizeof t->ending[0].driver, "%s", ini->line[i].key);
        snprintf(t->ending[t->endings_n].file, sizeof t->ending[0].file, "%.*s", (int)sizeof t->ending[0].file - 1, ini->line[i].value);
        t->endings_n++;
    }
}
static void check_tour_pack(Mod *m, const Ini *ini)
{
    TourPack t;
    tour_pack_parse(ini, &t);
    const char *v = ini_get(ini, "tournament", "levels");
    if (t.levels < 1) problem(m, "[tournament] levels = %s: 1 to %d", v ? v : "(none)", TOUR_PACK_LEVELS);
    v = ini_get(ini, "tournament", "drivers");
    if (!v || SDL_strcasecmp(v, "any")) problem(m, "[tournament] drivers = %s: only any (every driver) for now", v ? v : "(none)");
    for (int k = 0; k < t.levels; k++) {
        if (!t.level[k].arena[0]) problem(m, "[level%d] has no arena", k + 1);
        if (t.level[k].enemies < 1 || t.level[k].enemies > 15) problem(m, "[level%d] enemies: 1 to 15", k + 1);
    }
    for (int i = 0; i < t.endings_n; i++) {
        char name[48], path[700], why[120];
        snprintf(name, sizeof name, "ending_%s.mpg", t.ending[i].file);
        if (file_size(m, name) >= 0) { /* its video (optional) */
            snprintf(path, sizeof path, "%s%s", m->dir, name);
            if (!mod_video_check(path, why, sizeof why)) problem(m, "%s %s", name, why);
            continue;
        }
        snprintf(name, sizeof name, "ending_%s.txt", t.ending[i].file);
        if (file_size(m, name) < 0) problem(m, "missing %s (%s's ending)", name, t.ending[i].driver);
    }
}
static void check_cockpit(Mod *m, const Ini *ini, const char *sec) /* (optional: vplus/cockpit.c) */
{
    m->cockpit = file_size(m, "cockpit.bmp") >= 0;
    if (!m->cockpit) return;
    check_bmp(m, "cockpit.bmp", 320, 240, 1);
    m->wheel_at[0] = 160, m->wheel_at[1] = 230;
    const char *at = ini_get(ini, sec, "wheel_at");
    int x, y;
    if (at) {
        if (sscanf(at, "%d , %d", &x, &y) == 2 && x >= 0 && x <= 320 && y >= 0 && y <= 320) m->wheel_at[0] = (short)x, m->wheel_at[1] = (short)y;
        else problem(m, "[%s] wheel_at = %s: x, y, 0 to 320", sec, at);
    }
    int w, h;
    if (file_size(m, "hole.bmp") >= 0 && bmp_size(m, "hole.bmp", &w, &h) && (w > MOD_HOLE || h > MOD_HOLE || (w & 1) || (h & 1)))
        problem(m, "hole.bmp is %d x %d: at most %d x %d, even", w, h, MOD_HOLE, MOD_HOLE);
    if (file_size(m, "wheel.bmp") < 0) return;
    if (!bmp_size(m, "wheel.bmp", &w, &h)) return;
    if (w > MOD_WHEEL_W || h > MOD_WHEEL_H || (w & 1) || (h & 1)) problem(m, "wheel.bmp is %d x %d: at most %d x %d, even", w, h, MOD_WHEEL_W, MOD_WHEEL_H);
    m->cockpit = 2;
}
static int id_chars_ok(const char *s) /* lowercase letters, digits and '-' (as ids are) */
{
    for (; *s; s++)
        if (!(islower((unsigned char)*s) || isdigit((unsigned char)*s) || *s == '-')) return 0;
    return 1;
}
static void check_kind(Mod *m, const Ini *ini)
{
    m->base = -1;
    switch (m->kind) {
    case MOD_SKIN:
    case MOD_CHARACTER: {
        { /* its sharper textures (optional): hd_0123abcd.bmp, by the key of the car texture each is for (vplus/hd_textures.c) */
            int n = 0, w, h;
            char **list = SDL_GlobDirectory(m->dir, "hd_*.bmp", 0, &n);
            for (int i = 0; list && i < n; i++) {
                const char *name = list[i];
                if (!mod_texture_name(name + 3, NULL)) { problem(m, "%s is not a texture's name (hd_0123abcd.bmp)", name); continue; }
                if (bmp_size(m, name, &w, &h) > 0 && (w > MOD_TEXTURE_SIZE || h > MOD_TEXTURE_SIZE))
                    problem(m, "%s is %d x %d: at most %d x %d", name, w, h, MOD_TEXTURE_SIZE, MOD_TEXTURE_SIZE);
            }
            if (n > 100) problem(m, "%d sharper textures (hd_0123abcd.bmp): at most 100", n);
            if (n && verbose) printf("  hd pictures: %d\n", n); /* (--check-mod: words the skin maker looks for) */
            SDL_free(list);
        }
        const char *sec = m->kind == MOD_SKIN ? "skin" : "character", *key = m->kind == MOD_SKIN ? "car" : "base";
        const char *car = ini_get(ini, sec, key);
        m->base = car_number(car);
        if (m->base < 0) problem(m, car ? "[%s] %s = %s: no such car" : "[%s] has no %s (the car it is built on)", sec, key, car);
        const char *scream = ini_get(ini, sec, "scream"); /* (RoRo's: Outlaw 2's skin screamed as her) */
        m->scream = !scream ? 0 : !SDL_strcasecmp(scream, "male") ? 1 : !SDL_strcasecmp(scream, "female") ? 2 : -1;
        if (m->scream < 0) { problem(m, "[%s] scream = %s: male or female", sec, scream); m->scream = 0; }
        const char *driver = m->kind == MOD_CHARACTER ? ini_get(ini, sec, "driver") : NULL; /* (one driver from several packs) */
        m->driver[0] = 0;
        if (driver && (!driver[0] || strlen(driver) >= sizeof m->driver || !id_chars_ok(driver)))
            problem(m, "[character] driver = %s: lowercase letters, digits, and '-', %d at most", driver, (int)sizeof m->driver - 1);
        else if (driver) snprintf(m->driver, sizeof m->driver, "%s", driver);
        need_file(m, "car.dmd");
        need_file(m, "car.tms");
        if (verbose && m->kind == MOD_SKIN) skin_box_note(m); /* (--check-mod: its collision box exported wrong) */
        if (file_size(m, "carselect.dmd") >= 0 || file_size(m, "carselect.tms") >= 0) { /* (optional, as a pair) */
            need_file(m, "carselect.dmd");
            need_file(m, "carselect.tms");
        }
        int portraits = m->kind == MOD_CHARACTER; /* (a skin may keep its car's) */
        check_bmp(m, "portrait_1.bmp", -64, -128, portraits); /* (car select: the driver; 2 once chosen) */
        check_bmp(m, "portrait_2.bmp", -64, -128, portraits);
        check_bmp(m, "carinfo.bmp", 640, 480, portraits);     /* (CAR INFO: its stats screen; a skin may keep its car's) */
        check_bmp(m, "plate.bmp", -128, -64, portraits);      /* (the line-up's and lobby's picture of the car) */
        if (m->kind == MOD_CHARACTER) check_stats(m, ini);   /* (a skin: its car's numbers, always) */
        { /* its sounds (optional: else its base's; a skin's no engine): up to five specials and five screams (three before
           * v1.1.36), one played at random each time */
            static const struct { const char *name; int seconds; } wavs[] = {{"engine", MOD_ENGINE_SECONDS}, {"special", MOD_SPECIAL_SECONDS},
                                                                     {"special_2", MOD_SPECIAL_SECONDS}, {"special_3", MOD_SPECIAL_SECONDS},
                                                                     {"special_4", MOD_SPECIAL_SECONDS}, {"special_5", MOD_SPECIAL_SECONDS},
                                                                     {"scream", MOD_SCREAM_SECONDS}, {"scream_2", MOD_SCREAM_SECONDS},
                                                                     {"scream_3", MOD_SCREAM_SECONDS}, {"scream_4", MOD_SCREAM_SECONDS},
                                                                     {"scream_5", MOD_SCREAM_SECONDS}};
            for (int k = m->kind == MOD_CHARACTER ? 0 : 1; k < (int)(sizeof wavs / sizeof wavs[0]); k++) {
                char path[700], why[80], dup[100];
                int got = mod_sound_file(m->dir, m->kind, wavs[k].name, path, sizeof path, dup, sizeof dup); /* (a label too) */
                if (got < 0) { problem(m, "two files for one sound: %s", dup); continue; }
                if (!got) continue;
                ModWav w;
                if (!mod_wav_read(path, &w, wavs[k].seconds, why, sizeof why)) problem(m, "%s %s", strrchr(path, '/') ? strrchr(path, '/') + 1 : path, why);
                mod_wav_free(&w);
            }
        }
        {
            char bio[700], dup[100]; /* its bio, read aloud on CAR INFO (optional; a label too; a skin's its own) */
            if (mod_sound_file(m->dir, m->kind, "bio", bio, sizeof bio, dup, sizeof dup) < 0) problem(m, "two files for one sound: %s", dup);
        }
        if (m->kind == MOD_CHARACTER) {
            if (file_size(m, "ending.mpg") >= 0) { /* its ending's video (optional) */
                char path[700], why[120];
                snprintf(path, sizeof path, "%sending.mpg", m->dir);
                if (!mod_video_check(path, why, sizeof why)) problem(m, "ending.mpg %s", why);
            }
        }
        check_team(m, ini, sec);
        check_cockpit(m, ini, sec);
        if (m->kind == MOD_SKIN) { /* shot_trail, shot_trail_sparkle: its special shot's kept trail in its own colors (outside team
                                    * games; the skin editor's request, 2026-12-24: Crash's gold Aku Aku) */
            static const char *const keys[2] = {"shot_trail", "shot_trail_sparkle"};
            for (int k = 0; k < 2; k++) {
                const char *t = ini_get(ini, sec, keys[k]);
                int r, g, b;
                if (!t) continue;
                if (sscanf(t, "%d , %d , %d", &r, &g, &b) != 3 || r < 0 || g < 0 || b < 0 || r > 255 || g > 255 || b > 255)
                    problem(m, "[%s] %s = %s: red, green, blue (0 to 255 each)", sec, keys[k], t);
                else
                    m->stats.shot_trail[k][0] = (unsigned char)r, m->stats.shot_trail[k][1] = (unsigned char)g,
                    m->stats.shot_trail[k][2] = (unsigned char)b, m->stats.has_shot_trail |= (unsigned char)(1 << k);
            }
            if (m->stats.has_shot_trail == 2) problem(m, "[%s] shot_trail_sparkle needs shot_trail", sec);
        }
        {
            int n;
            m->stats.carsel_far = section_value(m, ini, sec, "carsel_far", 50, 400, &n) ? (short)n : 0;
            m->stats.carsel_up = section_value(m, ini, sec, "carsel_up", -200, 200, &n) ? (short)n : 0;
            m->stats.carsel_middle = section_value(m, ini, sec, "carsel_middle", -400, 400, &n) ? (short)n : 0;
        }
        break;
    }
    case MOD_ARENA:
        need_file(m, "arena.dmd");
        need_file(m, "arena.tms");
        need_file(m, "arena.grp");
        need_file(m, "arena.rmp");
        need_file(m, "arena.pts"); /* (the computer cars' route points: at most 512, 35 sections) */
        need_file(m, "arena.ini");
        check_bmp(m, "card.bmp", 344, 260, 1);
        check_bmp(m, "wide.bmp", 512, 256, 0);
        check_bmp(m, "lineup.bmp", -320, -240, 1); /* (the line-up's picture: 320 x 240 or larger, 4:3) */
        for (int k = 0; k < 2; k++) { /* its music and intro (optional; a label before the name too) */
            char path[700], dup[100];
            int got = mod_sound_file(m->dir, MOD_ARENA, k ? "intro" : "music", path, sizeof path, dup, sizeof dup);
            if (got < 0) problem(m, "two files for one sound: %s", dup);
            FILE *f = got > 0 && verbose ? fopen(path, "rb") : NULL; /* (its size: the music sent online up to 32 MB) */
            if (f) {
                fseek(f, 0, SEEK_END);
                long n = ftell(f);
                fclose(f);
                long most = k ? 16L * 1024 * 1024 : 32L * 1024 * 1024;
                if (n > most)
                    printf("  note: %s is %.1f MB: it plays here, but a server can't send the arena (%d MB at most)\n",
                           strrchr(path, '/') ? strrchr(path, '/') + 1 : path, n / 1048576.0, (int)(most >> 20));
                else if (!k) printf("  note: music: %.1f MB (32 MB at most to send online; 16 before v1.1.37)\n", n / 1048576.0);
            }
        }
        check_arena(m);
        break;
    case MOD_TOURNAMENT:
        check_tour_pack(m, ini);
        break;
    case MOD_TEXTURES: { /* pictures by their key, and hole.bmp (a windshield's bullet hole: vplus/cockpit.c) */
        int n = 0, pictures = 0, w, h;
        char **list = SDL_GlobDirectory(m->dir, "*.bmp", 0, &n);
        for (int i = 0; list && i < n; i++) {
            int hole = !strcmp(list[i], "hole.bmp"), most = hole ? MOD_HOLE : MOD_TEXTURE_SIZE;
            if (!hole && !mod_texture_name(list[i], NULL)) { problem(m, "%s is not a texture's name (0123abcd.bmp)", list[i]); continue; }
            pictures++;
            if (bmp_size(m, list[i], &w, &h) > 0 && (w > most || h > most || (hole && ((w | h) & 1))))
                problem(m, "%s is %d x %d: at most %d x %d%s", list[i], w, h, most, most, hole ? ", even" : "");
        }
        SDL_free(list);
        if (!pictures) problem(m, "no pictures (0123abcd.bmp, or hole.bmp)");
        break;
    }
    case MOD_VOICE: { /* a voice pack: its voice.ini's lines (mods/voice.c) */
        VoiceLine lines[64];
        voice_read(m->dir, lines, 64, voice_problem, m);
        break;
    }
    }
}
int mods_tour_pack(int i, TourPack *out)
{
    memset(out, 0, sizeof *out);
    const Mod *m = mods_get(i);
    Ini *ini = m && m->kind == MOD_TOURNAMENT ? malloc(sizeof *ini) : NULL;
    if (!ini) return 0;
    char path[700];
    snprintf(path, sizeof path, "%smod.ini", m->dir);
    int ok = ini_read(path, ini);
    if (ok) tour_pack_parse(ini, out);
    free(ini);
    return ok;
}
static void check_folder(Mod *m)
{
    Ini *ini = malloc(sizeof *ini);
    if (!ini) return;
    char path[700];
    snprintf(path, sizeof path, "%smod.ini", m->dir);
    m->ok = 1;
    if (!ini_read(path, ini)) problem(m, "missing mod.ini");
    else {
        check_manifest(m, ini);
        check_kind(m, ini);
    }
    free(ini);
}

/* ---- across mods ---- */
static const Mod *find_id(const char *id, const Mod *not)
{
    for (int i = 0; i < count; i++)
        if (&mods[i] != not && !strcmp(mods[i].id, id)) return &mods[i];
    return NULL;
}
static int folder_has_tilde(const char *dir) /* its last folder's name (".../mods/arenas/<name>/") has a '~' */
{
    size_t len = strlen(dir);
    const char *end = dir + len, *p = end;
    if (p > dir) p--; /* (the slash at the end) */
    while (p > dir && p[-1] != '/' && p[-1] != '\\') p--;
    return memchr(p, '~', (size_t)(end - p)) != NULL;
}
static void check_across(void)
{
    for (int i = 0; i < count; i++) {
        Mod *m = &mods[i];
        if (!m->id[0]) continue;
        for (int k = 0; k < i; k++) {
            if (!m->ok || !m->uid[0] || strcmp(mods[k].uid, m->uid)) continue;
            /* (the uid is what a mod is: its switch, a profile's progress, online. A copied folder keeps it, a new id
             * or not: the copy needs a uid of its own, or the two are one mod to the game) */
            const char *other = mods[k].dir; /* (its folder's name: ".../mods/skins/<name>/") */
            size_t len = strlen(other);
            const char *name = other + len;
            if (name > other) name--; /* (the slash at the end) */
            while (name > other && name[-1] != '/' && name[-1] != '\\') name--;
            int name_len = (int)(other + len - name) - (len ? 1 : 0);
            if (name_len > 40) name_len = 40; /* (why: 120 letters) */
            if (!strcmp(mods[k].id, m->id) && mods[k].fingerprint == m->fingerprint)
                problem(m, "the same mod as %.*s (id and uid): keep one", name_len, name);
            else if (!strcmp(mods[k].id, m->id)) { /* another version (a server's, downloaded beside the player's own,
                                                    * Oaf's 2026-11-29): both kept; the one in a "<id>~..." folder only
                                                    * online, with a server that has exactly it */
                (folder_has_tilde(mods[k].dir) && !folder_has_tilde(m->dir) ? &mods[k] : m)->alt = 1;
            }
            else
                problem(m, "the same uid as %.*s, a copied folder? Make a new mod with OpenTM2.exe --new-mod", name_len, name);
        }
        char req[200];
        snprintf(req, sizeof req, "%s", m->requires);
        for (char *t = strtok(req, ", "); t; t = strtok(NULL, ", "))
            if (!find_id(t, m)) problem(m, "needs %s", t);
    }
    for (int pass = 0; pass < 4; pass++) /* (a mod needing one with a problem has one too) */
        for (int i = 0; i < count; i++) {
            Mod *m = &mods[i];
            if (!m->ok) continue;
            char req[200];
            snprintf(req, sizeof req, "%s", m->requires);
            for (char *t = strtok(req, ", "); t; t = strtok(NULL, ", ")) {
                const Mod *r = find_id(t, m);
                if (r && !r->ok) { problem(m, "needs %s, which has a problem", t); break; }
            }
        }
}

static int by_kind_and_name(const void *a, const void *b)
{
    const Mod *x = a, *y = b;
    if (x->kind != y->kind) return x->kind - y->kind;
    return SDL_strcasecmp(x->name[0] ? x->name : x->dir, y->name[0] ? y->name : y->dir);
}

/* one mod's folder (mods/<kind>/<mod>, or mods/<kind>/<pack>/<mod>): read and checked; a pack's name and id given */
static void scan_one(int k, const char *folder, const char *pack, const char *pack_id)
{
    if (count >= MODS_MAX) return;
    Mod *m = &mods[count];
    memset(m, 0, sizeof *m);
    m->kind = k;
    snprintf(m->dir, sizeof m->dir, "%s/", folder);
    check_folder(m);
    if (pack_id) { /* (the pack folder's pack.ini over the mod's own pack lines) */
        snprintf(m->pack_id, sizeof m->pack_id, "%s", pack_id);
        snprintf(m->pack, sizeof m->pack, "%s", pack);
    }
    ModFile files[MOD_FILES_MAX];
    m->fingerprint = 0;
    m->bytes = 0;
    uint64_t fingerprint = 0;
    int nf = mod_package(m->dir, k, files, MOD_FILES_MAX, &fingerprint);
    m->fingerprint = fingerprint;
    for (int f = 0; f < nf; f++) m->bytes += files[f].size;
    count++;
}
/* a pack: one folder (mods/<kind>/<pack>/) with a pack.ini and no mod.ini, each of its folders a mod of that kind
 * (the user's 2026-12-22: a pack is one folder, as one skin is). pack.ini: [pack] name = shown, id = groups them
 * (lowercase letters, digits, '-'; else the folder's name made so). 1 if it was a pack */
static int scan_pack(int k, const char *folder, const char *folder_name)
{
    char path[700];
    snprintf(path, sizeof path, "%s/mod.ini", folder);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(path, &info)) return 0; /* (a mod) */
    snprintf(path, sizeof path, "%s/pack.ini", folder);
    if (!SDL_GetPathInfo(path, &info)) return 0;
    Ini *ini = malloc(sizeof *ini);
    char name[64] = "", id[48] = "";
    const char *v;
    if (ini && ini_read(path, ini)) {
        if ((v = ini_get(ini, "pack", "name"))) snprintf(name, sizeof name, "%s", v);
        if ((v = ini_get(ini, "pack", "id"))) snprintf(id, sizeof id, "%s", v);
    }
    free(ini);
    for (const char *p = id; *p; p++)
        if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '-')) { id[0] = 0; break; }
    if (!id[0]) { /* (the folder's name: "Test Pack 1" -> test-pack-1) */
        size_t j = 0;
        for (const char *p = folder_name; *p && j + 1 < sizeof id; p++)
            id[j++] = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : '-';
        id[j] = 0;
    }
    if (!name[0]) snprintf(name, sizeof name, "%s", folder_name);
    int n = 0;
    char **list = SDL_GlobDirectory(folder, "*", 0, &n);
    for (int i = 0; list && i < n && count < MODS_MAX; i++) {
        if (list[i][0] == '_' || list[i][0] == '.') continue;
        char sub[640];
        snprintf(sub, sizeof sub, "%s/%s", folder, list[i]);
        if (!SDL_GetPathInfo(sub, &info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
        scan_one(k, sub, name, id);
    }
    SDL_free(list);
    return 1;
}

static char scanned_folder[600];
static int generation;
static char test_arena_dir[600]; /* --test-arena (the level editor's Test in game): one arena folder anywhere, this run only */
void mods_set_test_arena(const char *folder)
{
    size_t n = strlen(folder);
    snprintf(test_arena_dir, sizeof test_arena_dir, "%.*s", (int)(n && (folder[n - 1] == '/' || folder[n - 1] == '\\') ? n - 1 : n), folder);
}
const char *mods_test_arena_id(void)
{
    for (int i = 0; i < count; i++)
        if (mods[i].test) return mods[i].ok ? mods[i].id : NULL;
    return NULL;
}
int mods_scan(const char *game_folder)
{
    if (game_folder != scanned_folder) snprintf(scanned_folder, sizeof scanned_folder, "%s", game_folder);
    generation++; /* (the mods' indices may change: their users rebuild) */
    static Mod kept[MODS_MAX]; /* (a server's or a replay's skins that are not here: still so after it, but for one that came) */
    int nkept = 0;
    for (int i = 0; i < count; i++) if (mods[i].stand_in) kept[nkept++] = mods[i];
    count = 0;
    for (int k = 0; k < MOD_KINDS; k++) {
        char dir[600];
        snprintf(dir, sizeof dir, "%smods/%s", game_folder, mod_kind_folders[k]);
        int n = 0;
        char **list = SDL_GlobDirectory(dir, "*", 0, &n);
        for (int i = 0; list && i < n && count < MODS_MAX; i++) {
            if (list[i][0] == '_' || list[i][0] == '.') continue; /* (_TEMPLATE: an example) */
            char sub[640];
            snprintf(sub, sizeof sub, "%s/%s", dir, list[i]);
            SDL_PathInfo info;
            if (!SDL_GetPathInfo(sub, &info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
            if (scan_pack(k, sub, list[i])) continue;
            scan_one(k, sub, NULL, NULL);
        }
        SDL_free(list);
    }
    if (test_arena_dir[0] && count < MODS_MAX) { /* the test arena: an installed one with its id or uid left out (it wins) */
        scan_one(MOD_ARENA, test_arena_dir, NULL, NULL);
        Mod *t = &mods[count - 1];
        t->test = 1;
        Mod keep = *t;
        int n = 0;
        for (int i = 0; i < count - 1; i++) {
            const Mod *m = &mods[i];
            if (m->kind == MOD_ARENA && ((keep.id[0] && !strcmp(m->id, keep.id)) || (keep.uid[0] && !strcmp(m->uid, keep.uid)))) {
                fprintf(stderr, "mods: %s left out for this run: the test arena has its id or uid\n", m->dir);
                continue;
            }
            if (n != i) mods[n] = mods[i];
            n++;
        }
        mods[n++] = keep;
        count = n;
        fprintf(stderr, "mods: test arena %s (%s)%s\n", keep.dir, keep.id, keep.ok ? "" : ": has problems");
    }
    check_across();
    for (int i = 0; i < nkept && count < MODS_MAX; i++) if (mods_find(kept[i].uid, kept[i].fingerprint) < 0) mods[count++] = kept[i];
    qsort(mods, (size_t)count, sizeof mods[0], by_kind_and_name);
    int ok = 0;
    for (int i = 0; i < count; i++) {
        ok += mods[i].ok;
        if (!mods[i].ok) fprintf(stderr, "mods: %s: %s\n", mods[i].dir, mods[i].why);
    }
    if (count) fprintf(stderr, "mods: %d found, %d without problems\n", count, ok);
    return count;
}
int mods_count(void) { return count; }
int mods_rescan(void) { return scanned_folder[0] ? mods_scan(scanned_folder) : count; } /* (after a download) */
void mods_make_folders(void) /* (mods/ and each kind's, for the player to fill: no zip brings them on macOS and Linux) */
{
    for (int k = 0; k < MOD_KINDS && scanned_folder[0]; k++) {
        char dir[640];
        snprintf(dir, sizeof dir, "%smods/%s", scanned_folder, mod_kind_folders[k]);
        SDL_CreateDirectory(dir);
    }
}
const char *mods_game_folder(void) { return scanned_folder; }

void settings_save_section(const char *name); /* settings.c */

/* ---- the switches ([mods] in tm2pc.ini: uid = on / off; kept for mods not installed now) ---- */
typedef struct { char uid[40]; int on; } Switch;
static Switch switches[MODS_MAX];
static int switch_count;
static Switch *switch_of(const char *uid, int add)
{
    for (int i = 0; i < switch_count; i++)
        if (!strcmp(switches[i].uid, uid)) return &switches[i];
    if (!add || switch_count >= MODS_MAX || !uid[0]) return NULL;
    Switch *w = &switches[switch_count++];
    snprintf(w->uid, sizeof w->uid, "%s", uid);
    w->on = 1;
    return w;
}
static int use_mods = 1; /* Options > Mods, Use mods (Joodeh's, 2026-12-08): off, none is on; each one's own switch kept */
int mods_used(void) { return use_mods; }
void mods_set_used(int on)
{
    if (use_mods == on) return;
    use_mods = on;
    generation++;
    settings_save_section("mods");
}
static int cpu_characters = 1; /* random computer drivers include the characters that are on */
int mods_cpu_characters(void) { return cpu_characters; }
void mods_set_cpu_characters(int on)
{
    if (cpu_characters == on) return;
    cpu_characters = on;
    settings_save_section("mods");
}
static int cpu_skins = 0; /* random computer drivers wear the skins that are on (Joodeh's 2026-11-30) */
int mods_cpu_skins(void) { return cpu_skins; }
void mods_set_cpu_skins(int on)
{
    if (cpu_skins == on) return;
    cpu_skins = on;
    settings_save_section("mods");
}
static int skin_portraits = 1; /* car select shows a skin's own driver portrait (its portrait_1.bmp; the user's 2026-12-11) */
int mods_skin_portraits(void) { return skin_portraits; }
void mods_set_skin_portraits(int on)
{
    if (skin_portraits == on) return;
    skin_portraits = on;
    settings_save_section("mods");
}
static int colors_hidden;  /* other players' car colors not shown (vplus/car_paint.h) */
int mods_colors_hidden(void)
{
    static int test = -1; /* tests: TM2PC_TEST_HIDE_COLORS=1 */
    if (test < 0) test = getenv("TM2PC_TEST_HIDE_COLORS") != NULL;
    return test || colors_hidden;
}
void mods_set_colors_hidden(int on)
{
    if (colors_hidden == on) return;
    colors_hidden = on;
    settings_save_section("mods");
}
static int skins_original; /* other players' skins drawn as their original cars (Noopy's, 2026-12-21; off at first) */
int mods_skins_original(void) { return skins_original; }
void mods_set_skins_original(int on)
{
    if (skins_original == on) return;
    skins_original = on;
    settings_save_section("mods");
}
static int download_skins = 1; /* (off: the user's 2026-12-29, for players who want the original cars only) */
int mods_download_skins(void)
{
    static int test = -2; /* tests: TM2PC_TEST_DOWNLOAD_SKINS=0 / 1 */
    if (test == -2) test = getenv("TM2PC_TEST_DOWNLOAD_SKINS") ? atoi(getenv("TM2PC_TEST_DOWNLOAD_SKINS")) : -1;
    return test >= 0 ? test : download_skins;
}
void mods_set_download_skins(int on)
{
    if (download_skins == on) return;
    download_skins = on;
    settings_save_section("mods");
}
static int replay_colors = 1; /* (the user's 2026-12-30: a switch of the replays' own, beside Show skins) */
int mods_replay_colors(void)
{
    static int test = -1; /* tests: TM2PC_TEST_HIDE_COLORS=1, as mods_colors_hidden */
    if (test < 0) test = getenv("TM2PC_TEST_HIDE_COLORS") != NULL;
    return replay_colors && !test;
}
void mods_set_replay_colors(int on)
{
    if (replay_colors == on) return;
    replay_colors = on;
    settings_save_section("mods");
}
static int replay_skins = 1;
int mods_replay_skins(void) { return replay_skins; }
void mods_set_replay_skins(int on)
{
    if (replay_skins == on) return;
    replay_skins = on;
    settings_save_section("mods");
}
void mods_ini_key(const char *key, const char *val)
{
    if (!SDL_strcasecmp(key, "replay_colors")) { replay_colors = SDL_strcasecmp(val, "off") != 0; return; }
    if (!SDL_strcasecmp(key, "replay_skins")) { replay_skins = SDL_strcasecmp(val, "off") != 0; return; }
    if (!SDL_strcasecmp(key, "download_skins")) { download_skins = SDL_strcasecmp(val, "off") != 0; return; }
    if (!SDL_strcasecmp(key, "other_colors")) { colors_hidden = SDL_strcasecmp(val, "hidden") == 0; return; }
    if (!SDL_strcasecmp(key, "other_skins")) { skins_original = SDL_strcasecmp(val, "original") == 0; return; }
    if (!SDL_strcasecmp(key, "use_mods")) { use_mods = SDL_strcasecmp(val, "off") != 0; return; }
    if (!SDL_strcasecmp(key, "random_skins")) { cpu_skins = SDL_strcasecmp(val, "off") != 0; return; }
    if (!SDL_strcasecmp(key, "random_characters")) { cpu_characters = SDL_strcasecmp(val, "off") != 0; return; }
    if (!SDL_strcasecmp(key, "skin_portraits")) { skin_portraits = SDL_strcasecmp(val, "off") != 0; return; }
    Switch *w = switch_of(key, 1);
    if (w) w->on = SDL_strcasecmp(val, "off") != 0;
}
void mods_ini_write(FILE *f)
{
    fprintf(f, "[mods]\n; use_mods: off, no mod is used (a server's still are); each one's own switch below is kept\nuse_mods = %s\n",
            use_mods ? "on" : "off");
    fprintf(f, "; random_characters: Random computer drivers include the mod characters that are on (Challenge Match,\n"
               ";   Custom Tournament, Survival; never the game's Tournament): on or off\n");
    fprintf(f, "random_characters = %s\n", cpu_characters ? "on" : "off");
    fprintf(f, "; random_skins: Random computer drivers can wear the skins that are on (the same places): on or off\n");
    fprintf(f, "random_skins = %s\n", cpu_skins ? "on" : "off");
    fprintf(f, "; skin_portraits: car select shows a skin's own driver portrait (if it has one): on or off\n");
    fprintf(f, "skin_portraits = %s\n", skin_portraits ? "on" : "off");
    fprintf(f, "; other_skins: other players' and computer cars' skins on this PC: shown, or original (their car's own look)\n");
    fprintf(f, "other_colors = %s\n", colors_hidden ? "hidden" : "shown");
    fprintf(f, "other_skins = %s\n", skins_original ? "original" : "shown");
    fprintf(f, "; download_skins: joining a server, get the skins it uses that are not here: on, or off (their cars look normal)\n");
    fprintf(f, "download_skins = %s\n", download_skins ? "on" : "off");
    fprintf(f, "; replay_skins: replays show the match's skins that are here: on, or off (every car looks normal)\n");
    fprintf(f, "replay_skins = %s\n", replay_skins ? "on" : "off");
    fprintf(f, "; replay_colors: replays show the car colors the players picked: on, or off\n");
    fprintf(f, "replay_colors = %s\n", replay_colors ? "on" : "off");
    fprintf(f, "; each mod on or off (Options > Mods), by its uid; a mod not listed is on\n");
    for (int i = 0; i < switch_count; i++) {
        const char *name = "";
        for (int k = 0; k < count; k++)
            if (!strcmp(mods[k].uid, switches[i].uid)) name = mods[k].name;
        fprintf(f, "%s = %s%s%s\n", switches[i].uid, switches[i].on ? "on" : "off", name[0] ? " ; " : "", name);
    }
}
static char online_uids[MODS_MAX][40];
static unsigned long long online_fps[MODS_MAX];
static int online_count = -1; /* -1: no server's set */
int mods_stand_in(const char *uid, unsigned long long fingerprint, const char *name, int base, int character)
{
    if (count >= MODS_MAX || base < 0 || base > 14) return 0;
    Mod *m = &mods[count++];
    memset(m, 0, sizeof *m);
    snprintf(m->dir, sizeof m->dir, "%smods/?/", scanned_folder); /* (no such folder: each of its files is missing) */
    snprintf(m->uid, sizeof m->uid, "%s", uid);
    snprintf(m->name, sizeof m->name, "%s", name[0] ? name : uid);
    snprintf(m->id, sizeof m->id, "not-here");
    m->kind = character ? MOD_CHARACTER : MOD_SKIN;
    m->base = base;
    m->fingerprint = fingerprint;
    m->ok = m->alt = m->stand_in = 1;
    generation++;
    return 1;
}
static void stand_ins_gone(void)
{
    int n = 0;
    for (int i = 0; i < count; i++)
        if (!mods[i].stand_in && n++ != i) mods[n - 1] = mods[i];
    if (n != count) count = n, generation++;
}
void mods_online_set(const char (*uids)[40], const unsigned long long *fingerprints, int count)
{
    if (!uids) stand_ins_gone();
    online_count = uids ? (count < 0 ? 0 : count > MODS_MAX ? MODS_MAX : count) : -1;
    for (int i = 0; i < online_count; i++) {
        snprintf(online_uids[i], sizeof online_uids[i], "%s", uids[i]);
        online_fps[i] = fingerprints ? fingerprints[i] : 0;
    }
    generation++;
}
int mods_online_mod(int i) { return i >= 0 && i < online_count ? mods_find(online_uids[i], online_fps[i]) : -1; }
int mods_online(void) { return online_count >= 0; }
const char *mods_online_uid(int i) { return i >= 0 && i < online_count ? online_uids[i] : NULL; } /* (the server's order) */
int mods_find(const char *uid, unsigned long long fingerprint)
{
    for (int i = 0; i < count; i++)
        if (mods[i].ok && !strcmp(mods[i].uid, uid) && mods[i].fingerprint == fingerprint) return i;
    return -1;
}
int mod_on(const Mod *m)
{
    if (!m->ok) return 0;
    if (m->test) return online_count < 0; /* (the test arena: on for this run, whatever the switches; never online) */
    if (m->kind == MOD_TEXTURES || m->kind == MOD_VOICE) { /* (this PC's screen only: the player's own switch, in a server too) */
        const Switch *t = switch_of(m->uid, 0);
        return use_mods && !m->alt && (t ? t->on : !m->start_off);
    }
    if (online_count >= 0) { /* a server's: its mods only, exactly its versions */
        for (int i = 0; i < online_count; i++)
            if (!strcmp(online_uids[i], m->uid) && online_fps[i] == m->fingerprint) return 1;
        return 0;
    }
    if (m->alt) return 0; /* (a server's other version: offline the player's own) */
    if (!use_mods) return 0;
    const Switch *w = switch_of(m->uid, 0);
    return w ? w->on : !m->start_off;
}
int mod_texture_name(const char *name, unsigned *key)
{
    if (strspn(name, "0123456789abcdef") != 8 || strcmp(name + 8, ".bmp")) return 0;
    if (key) *key = (unsigned)strtoul(name, NULL, 16);
    return 1;
}
int mods_texture_file(const char *name, char *out, int size)
{
    for (int i = 0; i < count; i++) {
        if (mods[i].kind != MOD_TEXTURES || !mod_on(&mods[i])) continue;
        snprintf(out, (size_t)size, "%s%s", mods[i].dir, name);
        if (SDL_GetPathInfo(out, NULL)) return 1;
    }
    return 0;
}
int mod_on_here(const Mod *m)
{
    if (m->test) return m->ok;
    if (!m->ok || m->alt || !use_mods) return 0;
    const Switch *w = switch_of(m->uid, 0);
    return !w || w->on;
}
void mod_set_on(int i, int on)
{
    if (i < 0 || i >= count || !mods[i].uid[0]) return;
    Switch *w = switch_of(mods[i].uid, 1);
    if (!w || w->on == on) return;
    w->on = on;
    generation++;
    settings_save_section("mods");
}
int mods_generation(void) { return generation; }
const Mod *mods_get(int i) { return i >= 0 && i < count ? &mods[i] : NULL; }

static int checked_kind = -1;
int mods_checked_kind(void) { return checked_kind; }
int mods_check_one(const char *folder)
{
    Mod *m = &mods[0];
    memset(m, 0, sizeof *m);
    size_t n = strlen(folder);
    snprintf(m->dir, sizeof m->dir, "%s%s", folder, n && (folder[n - 1] == '/' || folder[n - 1] == '\\') ? "" : "/");
    /* its kind: the folder it is in (mods/<kind>/<mod>), else mod.ini's kind */
    m->kind = -1;
    char up[600];
    snprintf(up, sizeof up, "%s", m->dir);
    up[strlen(up) - 1] = 0;
    char *slash = strrchr(up, '/'), *back = strrchr(up, '\\');
    if (back > slash) slash = back;
    if (slash) {
        *slash = 0;
        char *s2 = strrchr(up, '/'), *b2 = strrchr(up, '\\');
        const char *parent = (b2 > s2 ? b2 : s2) ? (b2 > s2 ? b2 : s2) + 1 : up;
        for (int k = 0; k < MOD_KINDS; k++)
            if (!SDL_strcasecmp(parent, mod_kind_folders[k])) m->kind = k;
    }
    verbose = 1;
    printf("checking %s\n", m->dir);
    if (m->kind < 0) {
        Ini *ini = malloc(sizeof *ini);
        char path[700];
        snprintf(path, sizeof path, "%smod.ini", m->dir);
        const char *v = ini && ini_read(path, ini) ? ini_get(ini, "mod", "kind") : NULL;
        for (int k = 0; v && k < MOD_KINDS; k++)
            if (!SDL_strcasecmp(v, kind_names[k])) m->kind = k;
        free(ini);
        if (m->kind < 0) {
            printf("  problem: not in a mods/<kind> folder and mod.ini names no kind (character, skin, arena, tournament, textures, voice)\n");
            return 0;
        }
    }
    check_folder(m);
    checked_kind = m->kind;
    printf(m->ok ? "  OK: %s (%s)\n" : "  %s (%s): has problems (requires are checked when the game starts)\n",
           m->name[0] ? m->name : "(no name)", kind_names[m->kind]);
    verbose = 0;
    return m->ok;
}

/* ---- tm2pc --new-mod <kind> <id>: a new mod folder for modders (MODDING.md 2) ----
 * mods/<kind>s/<id>/mod.ini from the kind's _TEMPLATE, with the id and a fresh uid: 32 hex digits from the system's
 * random source (128 bits: two modders never get the same one, so no list of uids is needed). */
static void random_bytes(unsigned char *b, int n)
{
#ifdef _WIN32
    for (int i = 0; i < n; i++) { unsigned v = 0; if (rand_s(&v)) v = (unsigned)SDL_rand_bits(); b[i] = (unsigned char)v; }
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(b, 1, (size_t)n, f) != (size_t)n) for (int i = 0; i < n; i++) b[i] = (unsigned char)SDL_rand_bits();
    if (f) fclose(f);
#endif
}
int mods_new(const char *kind, const char *id)
{
    int k = -1;
    for (int i = 0; i < MOD_KINDS; i++)
        if (!SDL_strcasecmp(kind, kind_names[i]) || !SDL_strcasecmp(kind, mod_kind_folders[i])) k = i;
    if (k < 0) { printf("--new-mod: the kind is character, skin, arena, tournament, textures, or voice\n"); return 0; }
    if (!id[0] || strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(id)) {
        printf("--new-mod: the id \"%s\": only lowercase letters, digits and '-' (as crimson-fury)\n", id);
        return 0;
    }
    const char *base = SDL_GetBasePath();
    char tpl[700], dir[700], path[760];
    snprintf(tpl, sizeof tpl, "%smods/%s/_TEMPLATE/mod.ini", base ? base : "", mod_kind_folders[k]);
    snprintf(dir, sizeof dir, "%smods/%s/%s", base ? base : "", mod_kind_folders[k], id);
    char sep = base && strchr(base, '\\') ? '\\' : '/'; /* (the paths as the system writes them) */
    for (char *p = tpl; *p; p++) if (*p == '/') *p = sep;
    for (char *p = dir; *p; p++) if (*p == '/') *p = sep;
    FILE *in = fopen(tpl, "r");
    if (!in) { printf("--new-mod: no %s to start from\n", tpl); return 0; }
    SDL_PathInfo info;
    if (SDL_GetPathInfo(dir, &info)) { fclose(in); printf("--new-mod: %s is there already\n", dir); return 0; }
    if (!SDL_CreateDirectory(dir)) { fclose(in); printf("--new-mod: cannot make %s\n", dir); return 0; }
    snprintf(path, sizeof path, "%s%cmod.ini", dir, sep);
    FILE *out = fopen(path, "w");
    if (!out) { fclose(in); printf("--new-mod: cannot write %s\n", path); return 0; }
    unsigned char b[16];
    char uid[33];
    random_bytes(b, 16);
    for (int i = 0; i < 16; i++) snprintf(uid + 2 * i, 3, "%02x", b[i]);
    char line[512];
    while (fgets(line, sizeof line, in)) {
        if (!strncmp(line, "id =", 4) || !strncmp(line, "id=", 3)) fprintf(out, "id = %s\n", id);
        else if (!strncmp(line, "uid =", 5) || !strncmp(line, "uid=", 4)) fprintf(out, "uid = %s\n", uid);
        else fputs(line, out);
    }
    fclose(in);
    fclose(out);
    printf("made %s (uid %s)\nnext: edit its mod.ini (name, author...), add its files (the template's GUIDE.txt), then\n"
           "  tm2pc --check-mod \"%s\"\n", path, uid, dir);
    return 1;
}
