/* Mod arenas (docs/ARENA_LOADING.md): a mod's arena plays as level 13, one number for every mod arena; the port
 * chooses which mod. The game's own code then does the rest:
 * - the level's DMD and TMS names (settingsLevelDmdFileName / TmsFileName, vplus/fixes.c) are rewritten to
 *   DMD\MODARENA.DMD and TMS\MODARENA.TMS, and fileioLoadFileIntoRam (vp_FileLoad) reads those from the mod's folder
 *   (arena.dmd, arena.tms) to the game's place, as the disc's;
 * - arenaSetup's switch has no case 13: its default, arenaLoadHolland (80119EFC), is wrapped and loads the mod's
 *   arena.pts / .grp / .rmp, its sky and its start points (arena.ini) as an arenaLoad<Name> does;
 * - gameGetLevel (80129AF8) answers 7 (Holland, the level no code switch singles out) for level 13: the AI's level
 *   formulas (3 * level, (8 - level) * 60) and every per-level rule read it, so a mod arena gets the plain rules;
 *   the level events (LA's quakes, Moscow's bridges, Paris's tower...) read their own levels and never start;
 * - worldWarpsSetup (80115310): the teleporters' pairs from arena.ini (warp1 .. warp3).
 * arena.ini ([arena]): name, sky = r, g, b, points (route points, at most 140), starts (route points, up to 15),
 * sections (GRP, at most 35), surfaces (RMP, at most 512 since v1.1.32: decomp request 140; was 225), sectionN = first,
 * last (section N's surfaces, for any past 255: the GRP's bytes hold 0..255), surfaces_extra, short_chase (0 or 1),
 * roof_chase (0 to 2: when a computer car leaves the route and drives straight at its target, vplus/secret_routes.c), and
 * warpN = x, y, z, to x, y, z, its pair (0..2), fall_limit and fall_death (the heights a car is lost and destroyed
 * at), lightningN = x, y, z, range (where the lightning weapon strikes), jumpN
 * (jump pads: jump_pads.c), and its people (personN, walkN, spotN: vplus/arena_people.c). Its music: music.wav / .mp3 / .flac / .ogg in its folder (music/music.c), else another arena's track. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "mods.h"
#include "mod_files.h"
#include "mod_arena.h"
#include "settings.h"
#include "music/music.h"
#include "ui/draw.h"
#include "vplus/cars.h"

#define SETTINGS GA(0x8016475Cu)            /* sessionSettings (+0x18 the level) */
#define ROUTE_NODES GA(0x801B1DE8u)         /* aiRouteNodes: 140 x 24 bytes */
#define ROUTE_COUNT GA(0x80180AD8u)         /* aiRouteNodeCount */
#define START_LIST GA(0x801B2B28u)          /* startNodeList: 15 s16 nodes, 15 used bytes, the count */
#define GRP_FILE GA(0x801A9848u)            /* worldSectionGrpFile: 6036 bytes */
#define SECTION_COUNT GA(0x80180AD4u)       /* terrainSectionCount */
#define SURFACE_COUNT GA(0x80180ACCu)       /* terrainSurfaceCount */
#define SURFACE_EXTRA GA(0x80180AD0u)       /* (set with the RMP: Hong Kong's 2, the rest 0) */
#define CHASE_RANGE GA(0x80181030u)         /* arenaShortChaseRange */
#define WARPS GA(0x80187934u)               /* worldWarps: 3 x 40 bytes */
#define F_VIEW_BG GA(0x8015659Cu)           /* viewSetBgColor(r, g, b) */
#define F_START_CLEAR GA(0x801019DCu)       /* startNodesClearUsed */

#define PTS_BYTES (24u * (uint32_t)mod_arena_point_limit()) /* (the game's: 0xD20, 140 points) */
#define GRP_BYTES 6036
#define RMP_BYTES 6300

uint64_t vp_gv(void); /* vplus/killcam.c: the gameplay clock */
uint32_t port_sym(const char *name); /* (the build's port symbols) */
static void lightning_ram(void);
static struct {
    char dir[600];
    char name[64];
    int fog[5]; /* near, far, r, g, b; far 0: none (the Level Editor's request 29) */
    int sky[3], points, starts[15], nstarts, sections, surfaces, extra, chase, roof_chase;
    int range[35][2], has_range[35];   /* sectionN = first, last (MOD_SURFACES.md: the 16-bit ranges) */
    int warps, warp[3][7];
    int fall_limit, fall_death, has_fall_limit, has_fall_death;
    int deaths, death[MA_DEATHS][6];   /* deathN = x, y, z, half x, half y, half z: a car whose middle comes in is destroyed */
    int floors, floor_[MA_FLOORS][5];  /* floorN = x, y, z, half x, half y: a breakable lying flat (set_pieces.c) */
    int death_break[MA_DEATHS][3], has_death_break[MA_DEATHS]; /* deathN_break = x, y, z: armed once a breakable within 400
                                       * of there is destroyed (none: from the start) */
    int heal, heal_x, heal_z;          /* health_spot = x, z (heal 1), none without it (2) */
    int exits[3][2], has_exit[3];      /* warpN_exit = spawn node, target node: a computer car leaving teleporter N */
    char music[700]; /* its own music file ("": none) */
    char music_order[64];
    int music_parts; double part_from[3], part_to[3]; /* music_parts (request 40) */
    char intro[700]; /* its intro (intro.<ext>: played once as a match starts, the music after it), "" none */
    ArenaPerson person[6];             /* personN = walking, aiming, and dying pictures, gun, safe, jetpack, first way, ways (N 1..6) */
    int walks, walk[32][5];            /* walkN = x, y, to x, y, height (N 1..32) */
    int spots, spot[32][3];            /* spotN = x, y, z */
    int hills;                         /* hillN = x, y, z: King of the Hill's places */
    int32_t hill[16][3];
    int randoms;                       /* randomN = x, y, z, what it may be (mod_arena_random) */
    int32_t random[MOD_ARENA_RANDOMS][3];
    uint32_t random_mix[MOD_ARENA_RANDOMS];
    int lightnings;                    /* lightningN = x, y, z, range */
    int lightning[MOD_ARENA_LIGHTNINGS][4];
    int lightning_power[MOD_ARENA_LIGHTNINGS];  /* lightningN_power: its damage times this (0, 1: the game's) */
    int lightning_below[MOD_ARENA_LIGHTNINGS], has_lightning_below[MOD_ARENA_LIGHTNINGS]; /* lightningN_below = z: only cars lower */
    int jumps;                         /* jumpN (MaJump) */
    MaJump jump[MOD_ARENA_JUMPS];
    int teles;                         /* teleN (MaTele) */
    MaTele tele[MOD_ARENA_TELES];
    int lights;                        /* lightN (MaLight): the highest N */
    MaLight light[MOD_ARENA_LIGHTS];
    int loops;                         /* loopN (MaLoop): the highest N */
    MaLoop loop[MOD_ARENA_LOOPS];
    int movers;                        /* moverN (MaMover): the highest N */
    int mover_roofs;                   /* the movers' roof surfaces after the file's (0: no room) */
    MaMover mover[MOD_ARENA_MOVERS];
    int spinners;                      /* spinnerN (MaSpinner): the highest N */
    MaSpinner spinner[MOD_ARENA_SPINNERS];
    int weapons;                       /* weaponN (MaWeapon): the highest N */
    MaWeapon weapon[MOD_ARENA_WEAPONS];
    int cranes;                        /* craneN (MaCrane): the highest N */
    MaCrane crane[MOD_ARENA_CRANES];
    int ice_grip;                      /* ice_grip: ice's grip, percent (5..100; 25 if not set): ice.c */
    int ice_slow;                      /* ice_slow: the speed a car coasting on ice loses each second, percent (0..100; 0) */
    int transports;                    /* transportN (MaTransport): the highest N */
    MaTransport transport[MOD_ARENA_TRANSPORTS];
    int belts;                         /* beltN (MaBelt) */
    MaBelt belt[MOD_ARENA_BELTS];
    int anims;                         /* animN (MaAnim) */
    MaAnim anim[MOD_ARENA_ANIMS];
    int events;                        /* eventN (MaEvent) */
    MaEvent event[MOD_ARENA_EVENTS];
} ma;
static int chosen; /* a mod arena is chosen (ma filled) */
static int intro_armed; /* its intro decoded at its load, not played yet this match */
static int intros_setting(void) /* Options > Sound's Arena intros (tests: TM2PC_TEST_INTROS=0/1/2 in its place) */
{
    static int test = -2;
    if (test == -2) test = getenv("TM2PC_TEST_INTROS") ? atoi(getenv("TM2PC_TEST_INTROS")) : -1;
    return test >= 0 ? test : settings_game.intros;
}
static char chosen_id[48];
static char chosen_uid[40]; /* its mod's uid (a replay's battle names it) */

static void trim(char *s)
{
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    char *b = s;
    while (*b == ' ' || *b == '\t') b++;
    if (b != s) memmove(s, b, strlen(b) + 1);
}
static int numbers(const char *v, int *out, int max)
{
    int n = 0;
    while (*v && n < max) {
        char *end;
        long x = strtol(v, &end, 10);
        if (end == v) { v++; continue; }
        out[n++] = (int)x;
        v = end;
    }
    return n;
}
static int decimals(const char *v, double *out, int max) /* numbers with fractions, in order */
{
    int n = 0;
    while (*v && n < max) {
        char *end;
        double x = SDL_strtod(v, &end);
        if (end == v) { v++; continue; }
        out[n++] = x;
        v = end;
    }
    return n;
}
/* eventN's line: "", partM, ground, links, close, show, blastM, smoke */
static int ticks_of(const char *v, int nth, int none) /* the nth number (0..) as seconds, in ticks; fractions allowed */
{
    int n = 0;
    while (*v) {
        char *end;
        double x = SDL_strtod(v, &end);
        if (end == v) { v++; continue; }
        if (n++ == nth) return x < 0 ? 0 : x > 600 ? 36000 : (int)(x * 60 + 0.5);
        v = end;
    }
    return none;
}
static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void read_event(int k, const char *what, const char *val)
{
    MaEvent *e = &ma.event[k];
    int v[48], n = numbers(val, v, 48);
    if (!*what) {
        if (k != ma.events) return; /* (1, 2, 3... in order, each before its other lines) */
        if (SDL_strcasestr(val, "break") && n >= 3) e->how = MA_EVENT_BREAK;
        else if (SDL_strcasestr(val, "bomb") && n >= 3) e->how = MA_EVENT_BOMB, e->range = n > 3 ? within(v[3], 100, 20000) : 1200;
        else if (SDL_strcasestr(val, "time") && n >= 1) e->how = MA_EVENT_TIME;
        else return;
        memcpy(e->at, v, (size_t)(n < 3 ? n : 3) * sizeof(int));
        ma.events++;
        return;
    }
    if (k >= ma.events) return;
    if (!SDL_strncasecmp(what, "_part", 5)) {
        int tip = SDL_strcasestr(val, "tip") != NULL;
        if (e->parts >= 8 || n < 5 || v[0] < 4100 || v[0] > 4109) return;
        MaPart *p = &e->part[e->parts++];
        p->id = v[0] - 4100, p->tip = tip;
        for (int i = 0; i < 3; i++) p->to[i] = within(v[1 + i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
        p->hidden = SDL_strcasestr(val, "hidden") != NULL;
        p->toward = tip && n > 4 ? ((v[4] % 360) + 360) % 360 : 0, p->degrees = tip && n > 5 ? within(v[5], 0, 180) : 90;
        p->ticks = within(ticks_of(val, tip ? 6 : 4, 180), 1, 36000), p->delay = ticks_of(val, tip ? 7 : 5, 0);
    } else if (!SDL_strncasecmp(what, "_blast", 6)) {
        if (e->blasts >= 4 || n < 4) return;
        int *b = e->blast[e->blasts++];
        memcpy(b, v, 3 * sizeof(int)), b[3] = within(v[3], 50, 10000), b[4] = n > 4 ? within(v[4], 0, 1000) : 0;
    } else if (!SDL_strcasecmp(what, "_smoke")) {
        for (int i = 0; i + 2 < n && e->smokes < 8; i += 3) memcpy(e->smoke[e->smokes++], v + i, 3 * sizeof(int));
    } else if (!SDL_strcasecmp(what, "_ground")) {
        for (int i = 0; i + 2 < n && e->grounds < 24; i += 3)
            if (v[i] >= 0 && v[i] < ma.sections && v[i + 1] >= 0 && v[i + 1] <= v[i + 2] && v[i + 2] < ma.surfaces)
                memcpy(e->ground + e->grounds, v + i, 3 * sizeof(int)), e->grounds += 3;
    } else if (!SDL_strcasecmp(what, "_links")) {
        for (int i = 0; i + 1 < n && e->links < 48; i += 2)
            if (v[i] >= 0 && v[i] < ma.points && v[i + 1] >= 0 && v[i + 1] <= 4) memcpy(e->link + e->links, v + i, 2 * sizeof(int)), e->links += 2;
    } else if (!SDL_strcasecmp(what, "_close")) {
        for (int i = 0; i < n && e->closes < 8; i++) if (v[i] >= 0 && v[i] < ma.sections) e->close[e->closes++] = v[i];
    } else if (!SDL_strcasecmp(what, "_show")) {
        for (int i = 0; i < n && e->shows < 8; i++) if (v[i] >= 4110 && v[i] < 4120) e->show[e->shows++] = v[i] - 4110;
    }
}
int mod_arena_mover_line(MaMover *mo, const char *what, const char *val)
{
    static int v[3 * MOD_ARENA_MOVER_POINTS];
    int n = numbers(val, v, 3 * MOD_ARENA_MOVER_POINTS);
    if (!*what) {
        if (n < 1) return 0;
        mo->speed = within(v[0], 0, 20000), mo->damage = n > 1 ? within(v[1], 0, 255) : 0;
        mo->loop = n > 2 ? (v[2] == 2 ? MA_MOVER_ONCE : v[2] != 0) : MA_MOVER_LOOP;
        if (mo->loop == MA_MOVER_ONCE) mo->more = 1;
    } else if (!SDL_strcasecmp(what, "_points")) {
        for (int i = 0; i + 2 < n && mo->n < MOD_ARENA_MOVER_POINTS; i += 3, mo->n++)
            for (int j = 0; j < 3; j++) mo->pt[mo->n][j] = within(v[i + j], -MOD_ARENA_FAR, MOD_ARENA_FAR);
    } else if (!SDL_strcasecmp(what, "_roof")) {
        if (n < 3) return 0;
        mo->roof[0] = within(v[0], 0, 8000), mo->roof[1] = within(v[1], 0, 8000), mo->roof[2] = within(v[2], -8000, 8000);
    } else if (!SDL_strcasecmp(what, "_regen")) {
        if (n < 1) return 0;
        mo->regen = v[0] != 0;
    } else { /* (requests 34 to 36 and 39) */
        double d[2 * MOD_ARENA_MOVER_POINTS];
        const int m = decimals(val, d, 2 * MOD_ARENA_MOVER_POINTS);
        if (!SDL_strcasecmp(what, "_end")) {
            if (!SDL_strcasestr(val, "hide") && !SDL_strcasestr(val, "stop")) return 0;
            mo->hide = SDL_strcasestr(val, "hide") != NULL;
        } else if (m < 1) return 0;
        else if (!SDL_strcasecmp(what, "_event")) mo->event = within((int)d[0], 0, MOD_ARENA_EVENTS);
        else if (!SDL_strcasecmp(what, "_trigger")) mo->trigger = within((int)d[0], 0, MOD_ARENA_MOVERS) + 1;
        else if (!SDL_strcasecmp(what, "_until")) mo->until = within((int)d[0], 0, MOD_ARENA_EVENTS), mo->until_ticks = ticks_of(val, 1, 0);
        else if (!SDL_strcasecmp(what, "_speeds")) {
            for (int i = 0; i < m && mo->speeds < 2 * MOD_ARENA_MOVER_POINTS; i++) mo->stretch[mo->speeds++] = d[i] < 1 ? 1 : d[i] > 20000 ? 20000 : (int)(d[i] + 0.5);
        } else if (!SDL_strcasecmp(what, "_wait")) {
            for (int i = 0; i + 1 < m; i += 2)
                if (d[i] >= 1 && d[i] <= MOD_ARENA_MOVER_POINTS) mo->wait[(int)d[i] - 1] = d[i + 1] <= 0 ? 0 : d[i + 1] > 600 ? 36000 : (int)(d[i + 1] * 60 + 0.5);
        } else if (!SDL_strcasecmp(what, "_level")) mo->level = d[0] != 0, mo->level_yaw = m > 1 ? (((int)(d[1] * 4096 / 360)) % 4096 + 4096) % 4096 : 0;
        else if (!SDL_strcasecmp(what, "_turn")) mo->turn = d[0] < 0 ? 0 : d[0] > 3600 ? 3600 * 4096 / 360 : (int)(d[0] * 4096 / 360 + 0.5);
        else if (!SDL_strcasecmp(what, "_facing")) mo->facing = (((int)(d[0] * 4096 / 360)) % 4096 + 4096) % 4096;
        else if (!SDL_strcasecmp(what, "_roll")) mo->roll = within((int)d[0], 0, 8000), mo->roll_rest = m > 1 ? within((int)d[1], -3600, 3600) : 0;
        else return 0;
        mo->more = 1;
    }
    return 1;
}
static int read_ini(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512], section[32] = "";
    ma.sky[0] = 0x8F, ma.sky[1] = 0x6F, ma.sky[2] = 0x50;
    ma.chase = 1;
    while (fgets(line, sizeof line, f)) {
        char *semi = strchr(line, ';');
        if (semi) *semi = 0;
        trim(line);
        if (line[0] == '[') {
            char *close = strchr(line, ']');
            if (close) *close = 0;
            snprintf(section, sizeof section, "%s", line + 1);
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq || SDL_strcasecmp(section, "arena")) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        trim(key), trim(val);
        int one[1];
        if (!SDL_strcasecmp(key, "name")) snprintf(ma.name, sizeof ma.name, "%s", val);
        else if (!SDL_strcasecmp(key, "sky")) numbers(val, ma.sky, 3);
        else if (!SDL_strcasecmp(key, "fog")) {
            int v[5];
            if (numbers(val, v, 5) == 5 && v[0] >= 0 && v[1] > v[0])
                for (int i = 0; i < 5; i++) ma.fog[i] = within(v[i], i < 2 ? 100 : 0, i < 2 ? 200000 : 255);
        }
        else if (!SDL_strcasecmp(key, "points") && numbers(val, one, 1)) ma.points = one[0];
        else if (!SDL_strcasecmp(key, "starts")) ma.nstarts = numbers(val, ma.starts, 15);
        else if (!SDL_strcasecmp(key, "sections") && numbers(val, one, 1)) ma.sections = one[0];
        else if (!SDL_strcasecmp(key, "surfaces") && numbers(val, one, 1)) ma.surfaces = one[0];
        else if (!SDL_strncasecmp(key, "section", 7) && key[7] >= '0' && key[7] <= '9' && strcmp(key + 7, "s")) {
            int k = atoi(key + 7), r[2];
            if (k < 35 && numbers(val, r, 2) == 2) ma.range[k][0] = r[0], ma.range[k][1] = r[1], ma.has_range[k] = 1;
        }
        else if (!SDL_strcasecmp(key, "surfaces_extra") && numbers(val, one, 1)) ma.extra = one[0];
        else if (!SDL_strcasecmp(key, "short_chase") && numbers(val, one, 1)) ma.chase = one[0] != 0;
        else if (!SDL_strcasecmp(key, "roof_chase") && numbers(val, one, 1)) ma.roof_chase = one[0] < 0 || one[0] > 2 ? 0 : one[0];
        else if (!SDL_strcasecmp(key, "ice_grip") && numbers(val, one, 1)) ma.ice_grip = one[0] < 5 ? 5 : one[0] > 100 ? 100 : one[0];
        else if (!SDL_strcasecmp(key, "ice_slow") && numbers(val, one, 1)) ma.ice_slow = one[0] < 0 ? 0 : one[0] > 100 ? 100 : one[0];
        else if (!SDL_strcasecmp(key, "fall_limit") && numbers(val, one, 1)) ma.fall_limit = one[0], ma.has_fall_limit = 1;
        else if (!SDL_strcasecmp(key, "fall_death") && numbers(val, one, 1)) ma.fall_death = one[0], ma.has_fall_death = 1;
        else if (!SDL_strncasecmp(key, "death", 5) && key[5] >= '1' && key[5] <= '9') {
            int k = atoi(key + 5) - 1, v[6];
            const char *rest = key + 5 + strspn(key + 5, "0123456789");
            if (k < 0 || k >= MA_DEATHS) continue;
            if (!*rest && numbers(val, v, 6) == 6 && v[3] > 0 && v[4] > 0 && v[5] > 0) {
                memcpy(ma.death[k], v, sizeof ma.death[k]);
                if (k + 1 > ma.deaths) ma.deaths = k + 1;
            } else if (!SDL_strcasecmp(rest, "_break") && numbers(val, v, 3) == 3)
                memcpy(ma.death_break[k], v, sizeof ma.death_break[k]), ma.has_death_break[k] = 1;
        }
        else if (!SDL_strncasecmp(key, "floor", 5) && key[5] >= '1' && key[5] <= '9') {
            char *end;
            int k = (int)strtol(key + 5, &end, 10) - 1, v[5];
            if (k < 0 || k >= MA_FLOORS || *end || numbers(val, v, 5) != 5 || v[3] <= 0 || v[4] <= 0) continue;
            memcpy(ma.floor_[k], v, sizeof ma.floor_[k]);
            if (k + 1 > ma.floors) ma.floors = k + 1;
        }
        else if (!SDL_strcasecmp(key, "health_spot")) { int xz[2]; if (numbers(val, xz, 2) == 2) ma.heal = 1, ma.heal_x = xz[0], ma.heal_z = xz[1]; }
        else if (!SDL_strncasecmp(key, "person", 6)) {
            int k = atoi(key + 6) - 1;
            if (k >= 0 && k < 6 && numbers(val, &ma.person[k].walk, 8) != 8) ma.person[k].count = 0;
        }
        else if (!SDL_strncasecmp(key, "walk", 4)) {
            int k = atoi(key + 4) - 1;
            if (k >= 0 && k < 32 && numbers(val, ma.walk[k], 5) == 5 && k + 1 > ma.walks) ma.walks = k + 1;
        }
        else if (!SDL_strncasecmp(key, "hill", 4)) {
            int k = atoi(key + 4) - 1, xyz[3];
            if (k == ma.hills && k < 16 && numbers(val, xyz, 3) == 3) { /* (1, 2, 3... in order) */
                for (int i = 0; i < 3; i++) ma.hill[k][i] = xyz[i];
                ma.hills++;
            }
        }
        else if (!SDL_strncasecmp(key, "spot", 4)) {
            int k = atoi(key + 4) - 1;
            if (k >= 0 && k < 32 && numbers(val, ma.spot[k], 3) == 3 && k + 1 > ma.spots) ma.spots = k + 1;
        }
        else if (!SDL_strncasecmp(key, "random", 6)) {
            int k = atoi(key + 6) - 1, v[3 + 16], n = numbers(val, v, 3 + 16);
            if (k == ma.randoms && k < MOD_ARENA_RANDOMS && n >= 3) { /* (1, 2, 3... in order) */
                uint32_t mix = 0;
                for (int i = 0; i < 3; i++) ma.random[k][i] = v[i];
                for (int i = 3; i < n; i++) if (v[i] >= 401 && v[i] <= 430) mix |= 1u << (v[i] - 400);
                if (SDL_strcasestr(val, "super")) mix |= 7u << 21; /* (421-423: vplus/super_weapons.h) */
                ma.random_mix[k] = mix ? mix : SDL_strcasestr(val, "any") ? 1u : 0u;
                ma.randoms++;
            }
        }
        else if (!SDL_strncasecmp(key, "event", 5) && key[5] >= '1' && key[5] < '1' + MOD_ARENA_EVENTS) read_event(key[5] - '1', key + 6, val);
        else if (!SDL_strncasecmp(key, "anim", 4)) {
            int k = atoi(key + 4) - 1, v[3] = {0}, n = numbers(val, v, 3);
            if (k == ma.anims && k < MOD_ARENA_ANIMS && n >= 3 && v[0] >= 1 && v[1] >= 1) { /* (1, 2, 3... in order) */
                MaAnim *t = &ma.anim[k];
                t->first = v[0], t->count = v[1] > 256 ? 256 : v[1];
                t->fps = v[2] < 1 ? 1 : v[2] > 60 ? 60 : v[2];
                ma.anims++;
            }
        }
        else if (!SDL_strncasecmp(key, "light", 5) && key[5] >= '1' && key[5] <= '9') { /* (not lightningN) */
            char *end;
            int k = (int)strtol(key + 5, &end, 10) - 1, v[8], n;
            if (k < 0 || k >= MOD_ARENA_LIGHTS || *end || (n = numbers(val, v, 8)) < 7) continue;
            MaLight *li = &ma.light[k];
            for (int i = 0; i < 3; i++) li->at[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR), li->rgb[i] = within(v[3 + i], 0, 255);
            li->size = within(v[6], 1, 20000), li->pool = n > 7 && v[7] == 1;
            if (k + 1 > ma.lights) ma.lights = k + 1;
        }
        else if (!SDL_strncasecmp(key, "loop", 4) && key[4] >= '1' && key[4] <= '9') {
            char *end;
            int k = (int)strtol(key + 4, &end, 10) - 1, v[5], n;
            if (k < 0 || k >= MOD_ARENA_LOOPS) continue;
            MaLoop *lp = &ma.loop[k];
            if (!SDL_strcasecmp(end, "_file")) {
                if (!strchr(val, '/') && !strchr(val, '\\') && !strstr(val, "..")) snprintf(lp->file, sizeof lp->file, "%s", val);
            } else if (!*end && (n = numbers(val, v, 5)) >= 4) {
                for (int i = 0; i < 3; i++) lp->at[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
                lp->range = within(v[3], 1, 60000), lp->volume = n > 4 ? within(v[4], 1, 100) : 100;
                if (k + 1 > ma.loops) ma.loops = k + 1;
            }
        }
        else if (!SDL_strcasecmp(key, "music_order")) SDL_strlcpy(ma.music_order, val, sizeof ma.music_order);
        else if (!SDL_strcasecmp(key, "music_parts")) ma.music_parts = mod_arena_parse_parts(val, ma.part_from, ma.part_to);
        else if (!SDL_strncasecmp(key, "spinner", 7) && key[7] >= '1' && key[7] <= '9' &&
                 !SDL_strcasecmp(key + 7 + strspn(key + 7, "0123456789"), "_swing")) {
            int k = atoi(key + 7) - 1;
            double d[7];
            int n = decimals(val, d, 7);
            if (k < 0 || k >= MOD_ARENA_SPINNERS || n < 6) continue;
            MaSpinner *sn = &ma.spinner[k];
            sn->from = (int)SDL_lround(d[0] * 4096 / 360), sn->to = (int)SDL_lround(d[1] * 4096 / 360);
            sn->from = within(sn->from, -4096 * 4, 4096 * 4), sn->to = within(sn->to, -4096 * 4, 4096 * 4);
            for (int i = 0; i < 4; i++) sn->t[i] = d[2 + i] < 0 ? 0 : d[2 + i] > 600 ? 36000 : (int)(d[2 + i] * 60 + 0.5);
            sn->even = n > 6 && d[6] == 1;
            sn->swing = sn->t[0] + sn->t[1] + sn->t[2] + sn->t[3] > 0;
        }
        else if (!SDL_strncasecmp(key, "spinner", 7) && key[7] >= '1' && key[7] <= '9' && !SDL_strcasecmp(key + 7 + strspn(key + 7, "0123456789"), "_hit")) {
            int k = atoi(key + 7) - 1;
            if (k >= 0 && k < MOD_ARENA_SPINNERS && numbers(val, one, 1)) ma.spinner[k].hits = 1, ma.spinner[k].damage = within(one[0], 0, 255);
        }
        else if (!SDL_strncasecmp(key, "spinner", 7) && key[7] >= '1' && key[7] <= '9') {
            int k = atoi(key + 7) - 1, v[7];
            if (k < 0 || k >= MOD_ARENA_SPINNERS || key[7 + strspn(key + 7, "0123456789")] || numbers(val, v, 7) != 7) continue;
            if (!v[3] && !v[4] && !v[5]) continue; /* (no axis) */
            MaSpinner *sn = &ma.spinner[k]; /* (its _swing line may come first) */
            for (int i = 0; i < 3; i++) sn->at[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR), sn->axis[i] = within(v[3 + i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
            sn->speed = within(v[6], -100000, 100000);
            if (k + 1 > ma.spinners) ma.spinners = k + 1;
        }
        else if (!SDL_strncasecmp(key, "weapon", 6) && key[6] >= '1' && key[6] <= '9') {
            char *end;
            int k = (int)strtol(key + 6, &end, 10) - 1, v[5], n;
            if (k < 0 || k >= MOD_ARENA_WEAPONS) continue;
            MaWeapon *w = &ma.weapon[k];
            if (!SDL_strcasecmp(end, "_wait")) w->wait = within(ticks_of(val, 0, 4 * 60), 6, 600 * 60);
            else if (!SDL_strcasecmp(end, "_beam") && numbers(val, v, 3) == 3) for (int i = 0; i < 3; i++) w->beam[i] = within(v[i], -5000, 5000);
            else if (!SDL_strcasecmp(end, "_sound")) {
                if (!strchr(val, '/') && !strchr(val, '\\') && !strstr(val, "..")) snprintf(w->sound, sizeof w->sound, "%s", val);
            }
            else if (!*end) {
                const char *s = val + strspn(val, " \t");
                const int radar = !SDL_strncasecmp(s, "radar", 5), sphinx = !SDL_strncasecmp(s, "sphinx", 6);
                if ((!radar && !sphinx) || (n = numbers(s + (radar ? 5 : 6), v, 5)) < 4) {
                    fprintf(stderr, "mod arena: weapon%d: \"%s\" is not kind, x, y, z, range (kinds: radar, sphinx)\n", k + 1, val);
                    continue;
                }
                w->kind = radar ? MA_WEAPON_RADAR : MA_WEAPON_SPHINX;
                for (int i = 0; i < 3; i++) w->at[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
                w->range = within(v[3], 1, 60000), w->tilt = n > 4 ? within(v[4], 0, 80) : 0;
                if (!w->wait) w->wait = 4 * 60;
                if (k + 1 > ma.weapons) ma.weapons = k + 1;
            }
        }
        else if (!SDL_strncasecmp(key, "mover", 5) && key[5] >= '1' && key[5] <= '9') {
            char *end;
            int k = (int)strtol(key + 5, &end, 10) - 1;
            if (k < 0 || k >= MOD_ARENA_MOVERS) continue;
            MaMover *mo = &ma.mover[k];
            if (mod_arena_mover_line(mo, end, val) && !*end && k + 1 > ma.movers) ma.movers = k + 1;
        }
        else if (!SDL_strncasecmp(key, "transport", 9) && key[9] >= '1' && key[9] <= '9') {
            char *end;
            int k = (int)strtol(key + 9, &end, 10) - 1, v[3 * MOD_ARENA_TRANSPORT_POINTS], n;
            if (k < 0 || k >= MOD_ARENA_TRANSPORTS) continue;
            MaTransport *t = &ma.transport[k];
            if (!SDL_strcasecmp(end, "_points")) {
                n = numbers(val, v, 3 * MOD_ARENA_TRANSPORT_POINTS);
                for (int i = 0; i + 2 < n && t->path.n < MOD_ARENA_TRANSPORT_POINTS; i += 3, t->path.n++)
                    for (int j = 0; j < 3; j++) t->path.pt[t->path.n][j] = within(v[i + j], -MOD_ARENA_FAR, MOD_ARENA_FAR);
            } else if ((!SDL_strcasecmp(end, "_pickup") || !SDL_strcasecmp(end, "_dropoff")) && numbers(val, v, 4) == 4) {
                int *s = !SDL_strcasecmp(end, "_pickup") ? t->pickup : t->dropoff;
                for (int i = 0; i < 3; i++) s[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
                s[3] = within(v[3], 40, 4000);
            } else if (!SDL_strcasecmp(end, "_beam") && numbers(val, v, 1) == 1) {
                t->beam = within(v[0], 60, 4000);
            } else if (!*end && (n = numbers(val, v, 2)) >= 1) {
                t->path.speed = within(v[0], 0, 20000), t->path.loop = n > 1 ? v[1] != 0 : 1;
                if (k + 1 > ma.transports) ma.transports = k + 1;
            }
        }
        else if (!SDL_strncasecmp(key, "crane", 5) && key[5] >= '1' && key[5] <= '9') {
            char *end;
            int k = (int)strtol(key + 5, &end, 10) - 1, v[7], n;
            if (k < 0 || k >= MOD_ARENA_CRANES) continue;
            MaCrane *cn = &ma.crane[k];
            if (!SDL_strcasecmp(end, "_spot") && numbers(val, v, 4) == 4) {
                for (int i = 0; i < 3; i++) cn->spot[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
                cn->spot[3] = within(v[3], 40, 2000);
            } else if (!SDL_strcasecmp(end, "_look")) { /* beam (the default: the magnet stays under the jib, TM4's pale light
                                                          * pulls), rings (the blue beam with rings running down), cable */
                cn->look = SDL_strcasestr(val, "cable") ? 2 : SDL_strcasestr(val, "ring") ? 1 : 0;
                cn->cable = cn->look == 2;
            } else if (!SDL_strcasecmp(end, "_eye") && numbers(val, v, 6) == 6) { /* the driver's eye (TM4's crane camera) */
                for (int i = 0; i < 6; i++) cn->eye[i] = within(v[i], -8000, 8000);
                cn->has_eye = 1;
            } else if (!SDL_strcasecmp(end, "_magnet") && (n = numbers(val, v, 3)) >= 1) {
                cn->pull = within(v[0], 20, 2000), cn->magnet = 1;
                cn->damage = n > 1 ? within(v[1], 0, 200) : 20;
                cn->hold = n > 2 ? within(v[2], 1, 60) : 8;
            } else if (!*end && (n = numbers(val, v, 7)) >= 6) {
                for (int i = 0; i < 3; i++) cn->at[i] = within(v[i], -MOD_ARENA_FAR, MOD_ARENA_FAR);
                cn->height = within(v[3], 100, 8000);
                cn->reach[0] = within(v[4], 0, 8000), cn->reach[1] = within(v[5], cn->reach[0], 8000);
                cn->heading = n > 6 ? ((v[6] % 360) + 360) % 360 : 0;
                if (k + 1 > ma.cranes) ma.cranes = k + 1;
            }
        }
        else if (!SDL_strncasecmp(key, "belt", 4) && SDL_strcasestr(key, "_look")) {
            int k = atoi(key + 4) - 1;
            if (k >= 0 && k < ma.belts) ma.belt[k].look = SDL_strcasestr(val, "none") == NULL;
        }
        else if (!SDL_strncasecmp(key, "belt", 4)) {
            int k = atoi(key + 4) - 1, v[7] = {0}, n = numbers(val, v, 7);
            if (k == ma.belts && k < MOD_ARENA_BELTS && n >= 7) { /* (1, 2, 3... in order) */
                MaBelt *t = &ma.belt[k];
                memcpy(t->at, v, sizeof t->at);
                t->length = v[3] < 40 ? 40 : v[3] > 16000 ? 16000 : v[3];
                t->width = v[4] < 40 ? 40 : v[4] > 8000 ? 8000 : v[4];
                t->heading = ((v[5] % 360) + 360) % 360;
                t->speed = v[6] < -3000 ? -3000 : v[6] > 3000 ? 3000 : v[6];
                t->look = 1;
                ma.belts++;
            }
        }
        else if (!SDL_strncasecmp(key, "tele", 4) && SDL_strcasestr(key, "_look")) {
            int k = atoi(key + 4) - 1;
            if (k >= 0 && k < ma.teles) ma.tele[k].look = SDL_strcasestr(val, "none") == NULL;
        }
        else if (!SDL_strncasecmp(key, "tele", 4)) {
            int k = atoi(key + 4) - 1, v[8] = {0}, n = numbers(val, v, 8);
            if (k == ma.teles && k < MOD_ARENA_TELES && n >= 7) { /* (1, 2, 3... in order) */
                MaTele *t = &ma.tele[k];
                memcpy(t->at, v, sizeof t->at), memcpy(t->to, v + 4, sizeof t->to);
                t->radius = v[3] < 60 ? 60 : v[3] > 3000 ? 3000 : v[3];
                t->heading = ((v[7] % 360) + 360) % 360;
                t->look = 1;
                ma.teles++;
            }
        }
        else if (!SDL_strncasecmp(key, "jump", 4) && SDL_strcasestr(key, "_look")) {
            int k = atoi(key + 4) - 1;
            if (k >= 0 && k < ma.jumps) ma.jump[k].look = SDL_strcasestr(val, "none") == NULL;
        }
        else if (!SDL_strncasecmp(key, "jump", 4)) {
            int k = atoi(key + 4) - 1, v[8], push = SDL_strcasestr(val, "speed") ? 2 : SDL_strcasestr(val, "push") != NULL, n = numbers(val, v, 8);
            if (push == 2) v[6] = 0, n += n == 6; /* (a speed pad: no height) */
            if (k == ma.jumps && k < MOD_ARENA_JUMPS && n >= 7) { /* (1, 2, 3... in order) */
                MaJump *j = &ma.jump[k];
                memcpy(j->at, v, sizeof j->at), memcpy(j->to, v + 4, sizeof j->to);
                j->look = 1;
                j->width = v[3] < 40 ? 40 : v[3] > 4000 ? 4000 : v[3], j->push = push;
                j->height = n > 7 ? v[7] : 300;
                j->height = j->height < 40 ? 40 : j->height > 8000 ? 8000 : j->height;
                for (int i = 0; push && i < 3; i++) j->to[i] = j->to[i] < -6000 ? -6000 : j->to[i] > 6000 ? 6000 : j->to[i];
                ma.jumps++;
            }
        }
        else if (!SDL_strncasecmp(key, "lightning", 9) && SDL_strcasestr(key, "_")) { /* lightningN_power, lightningN_below */
            char *end;
            int k = (int)strtol(key + 9, &end, 10) - 1, v[1];
            if (k < 0 || k >= MOD_ARENA_LIGHTNINGS || numbers(val, v, 1) != 1) continue;
            if (!SDL_strcasecmp(end, "_power")) ma.lightning_power[k] = within(v[0], 1, 10);
            else if (!SDL_strcasecmp(end, "_below")) ma.lightning_below[k] = v[0], ma.has_lightning_below[k] = 1;
        }
        else if (!SDL_strncasecmp(key, "lightning", 9)) {
            int k = atoi(key + 9) - 1, v[4] = {0, 0, 0, 2000}, n = numbers(val, v, 4);
            if (k == ma.lightnings && k < MOD_ARENA_LIGHTNINGS && n >= 3) { /* (1, 2, 3, 4 in order) */
                if (v[3] < 100) v[3] = 100;
                if (v[3] > 20000) v[3] = 20000;
                memcpy(ma.lightning[k], v, sizeof v);
                ma.lightnings++;
            }
        }
        else if (!SDL_strncasecmp(key, "warp", 4) && key[4] >= '1' && key[4] <= '3' && !SDL_strcasecmp(key + 5, "_exit")) {
            int k = key[4] - '1';
            if (numbers(val, ma.exits[k], 2) == 2) ma.has_exit[k] = 1;
        }
        else if (!SDL_strncasecmp(key, "warp", 4) && key[4] >= '1' && key[4] <= '3' && !key[5]) {
            int k = key[4] - '1';
            if (numbers(val, ma.warp[k], 7) == 7 && k + 1 > ma.warps) ma.warps = k + 1;
        }
    }
    fclose(f);
    if (ma.points < 1 || ma.points > mod_arena_point_limit()) ma.points = ma.points < 1 ? 1 : mod_arena_point_limit();
    if (ma.sections < 1 || ma.sections > 35) ma.sections = ma.sections < 1 ? 1 : 35;
    if (ma.surfaces < 0 || ma.surfaces > mod_arena_surface_limit()) ma.surfaces = ma.surfaces < 0 ? 0 : mod_arena_surface_limit();
    if (ma.nstarts < 1) ma.starts[0] = 0, ma.nstarts = 1;
    for (int k = 0; k < 6; k++) { /* (a person whose ways or pictures make no sense: none) */
        ArenaPerson *p = &ma.person[k];
        p->first--;
        if (p->walk < 1 || p->walk > 16 || p->aim < 0 || p->aim > 16 || p->die < 0 || p->die > 16 || p->first < 0 || p->count < 1 ||
            p->count > 32 || p->first + p->count > (p->jet ? ma.spots : ma.walks) || (!p->safe && !p->jet && !p->die)) p->count = 0;
    }
    return 1;
}

int mod_arena_choose(const char *id)
{
    chosen = 0;
    if (!id || !id[0]) return 0;
    /* (two versions of one arena, the player's and a server's: the one in use, mod_on, first; then the player's own) */
    int pick = -1;
    for (int pass = 0; pass < 2 && pick < 0; pass++)
        for (int i = 0; i < mods_count() && pick < 0; i++) {
            const Mod *m = mods_get(i);
            if (m->kind != MOD_ARENA || !m->ok || (strcmp(m->id, id) && strcmp(m->uid, id))) continue;
            if (pass == 0 ? mod_on(m) : !m->alt) pick = i;
        }
    for (int i = pick; i >= 0 && i == pick; i++) {
        const Mod *m = mods_get(i);
        memset(&ma, 0, sizeof ma);
        snprintf(ma.dir, sizeof ma.dir, "%s", m->dir);
        snprintf(ma.name, sizeof ma.name, "%s", m->name);
        char path[700];
        snprintf(path, sizeof path, "%sarena.ini", m->dir);
        if (!read_ini(path)) { fprintf(stderr, "mod arena: %s has no arena.ini\n", id); return 0; }
        for (int k = 0; k < ma.transports; k++) if (!ma.transport[k].beam) ma.transport[k].beam = 300; /* (its default) */
        if (!ma.ice_grip) ma.ice_grip = 25;
        for (int k = 0; k < ma.cranes; k++) /* (a crane without its _magnet line: the defaults) */
            if (!ma.crane[k].magnet) ma.crane[k].pull = 160, ma.crane[k].damage = 20, ma.crane[k].hold = 8;
        /* its own music and intro: music.<ext> and intro.<ext> in its folder (wav, mp3, flac, ogg; a label before the name
         * too: mods/mod_files.c) */
        if (mod_sound_file(m->dir, MOD_ARENA, "music", path, sizeof path, NULL, 0) == 1) snprintf(ma.music, sizeof ma.music, "%s", path);
        if (mod_sound_file(m->dir, MOD_ARENA, "intro", path, sizeof path, NULL, 0) == 1) snprintf(ma.intro, sizeof ma.intro, "%s", path);
        chosen = 1;
        snprintf(chosen_id, sizeof chosen_id, "%s", m->id);
        snprintf(chosen_uid, sizeof chosen_uid, "%s", m->uid);
        fprintf(stderr, "mod arena: %s (%s): %d route points, %d starts, %d sections, %d surfaces, %d teleporters\n", ma.name, m->id,
                ma.points, ma.nstarts, ma.sections, ma.surfaces, ma.warps);
        return 1;
    }
    fprintf(stderr, "mod arena: no arena mod \"%s\" (or it has problems: --check-mod)\n", id);
    return 0;
}
const ArenaPerson *mod_arena_person(int n) { return chosen && n >= 0 && n < 6 && ma.person[n].count ? &ma.person[n] : NULL; }
const int *mod_arena_walk(int i) { return ma.walk[i >= 0 && i < 32 ? i : 0]; }
const int *mod_arena_spot(int i) { return ma.spot[i >= 0 && i < 32 ? i : 0]; }
int mod_arena_hills(const int32_t (**xyz)[3])
{
    if (!mod_arena_on() || !ma.hills) return 0;
    *xyz = (const int32_t (*)[3])ma.hill;
    return ma.hills;
}
const char *mod_arena_name(void) { return chosen ? ma.name : ""; }
const char *mod_arena_id(void) { return chosen ? chosen_id : ""; }
const char *mod_arena_music(void) { return chosen ? ma.music : ""; }
int mod_arena_parse_parts(const char *val, double from[3], double to[3])
{
    int n = 0;
    for (const char *v = val; *v;) {
        while (*v == ' ' || *v == '\t' || *v == ',') v++;
        if (!*v) break;
        char *end;
        double a = SDL_strtod(v, &end), b = -1;
        if (end == v || a < 0 || n == 3) return 0;
        v = end;
        while (*v == ' ' || *v == '\t') v++;
        if (*v == '-') {
            b = SDL_strtod(v + 1, &end);
            if (end == v + 1 || b <= a) return 0;
            v = end;
        }
        from[n] = a, to[n] = b, n++;
        while (*v == ' ' || *v == '\t') v++;
        if (*v && *v != ',') return 0;
    }
    return n == 2 || n == 3 ? n : 0;
}
int mod_arena_parse_order(const char *val, int n, int order[3])
{
    static const char *const names[] = {"fights", "driving", "quiet"};
    int got = 0, seen = 0;
    for (const char *v = val; *v;) {
        while (*v == ' ' || *v == '\t' || *v == ',') v++;
        size_t len = strcspn(v, ", \t");
        if (!len) break;
        int k = 0;
        while (k < 3 && (strlen(names[k]) != len || SDL_strncasecmp(v, names[k], len))) k++;
        if (k == 3 || (n == 2 && k == 1)) return 0; /* (two parts: fights and quiet) */
        if (n == 2 && k == 2) k = 1;
        if (seen & (1 << k)) return 0;
        seen |= 1 << k, order[got++] = k;
        v += len;
    }
    return got == n;
}
int mod_arena_music_order(int n, int order[3]) { return chosen && ma.music_order[0] && mod_arena_parse_order(ma.music_order, n, order); }
int mod_arena_music_parts(double from[3], double to[3])
{
    if (!chosen || !ma.music[0]) return 0;
    for (int k = 0; k < ma.music_parts; k++) from[k] = ma.part_from[k], to[k] = ma.part_to[k];
    return ma.music_parts;
}
const char *mod_arena_intro(void) { return chosen ? ma.intro : ""; }
const int32_t *mod_arena_random(int i, uint32_t *mix)
{
    if (!mod_arena_on() || i < 0 || i >= ma.randoms) return NULL;
    *mix = ma.random_mix[i];
    return ma.random[i];
}
int mod_arena_anims(const MaAnim **out)
{
    *out = ma.anim;
    return ma.anims && mod_arena_on() ? ma.anims : 0;
}
int mod_arena_lights(const MaLight **out)
{
    *out = ma.light;
    return ma.lights && mod_arena_on() ? ma.lights : 0;
}
int mod_arena_loops(const MaLoop **out)
{
    *out = ma.loop;
    return ma.loops && mod_arena_on() ? ma.loops : 0;
}
int mod_arena_fog(const int **out) { *out = ma.fog; return mod_arena_on() && ma.fog[1] > ma.fog[0]; } /* (drawing only) */
int mod_arena_roof_chase(void) { return mod_arena_on() ? ma.roof_chase : 0; }
int mod_arena_mover_roofs(void) { return mod_arena_on() ? ma.mover_roofs : 0; }
int mod_arena_movers(const MaMover **out)
{
    *out = ma.mover;
    return ma.movers && mod_arena_on() ? ma.movers : 0;
}
int mod_arena_spinners(const MaSpinner **out)
{
    *out = ma.spinner;
    return ma.spinners && mod_arena_on() ? ma.spinners : 0;
}
int mod_arena_spinner_hits(void)
{
    int n = 0;
    for (int k = 0; k < ma.spinners && ma.movers + n < MOD_ARENA_MOVERS; k++) n += ma.spinner[k].hits;
    return mod_arena_on() ? n : 0;
}
int mod_arena_weapons(const MaWeapon **out)
{
    *out = ma.weapon;
    return ma.weapons && mod_arena_on() ? ma.weapons : 0;
}
int mod_arena_ice_grip(void) { return mod_arena_on() ? ma.ice_grip : 0; } /* (0: not a mod arena) */
int mod_arena_ice_slow(void) { return mod_arena_on() ? ma.ice_slow : 0; }
int mod_arena_transports(const MaTransport **out)
{
    *out = ma.transport;
    return ma.transports && mod_arena_on() ? ma.transports : 0;
}
int mod_arena_cranes(const MaCrane **out)
{
    *out = ma.crane;
    return ma.cranes && mod_arena_on() ? ma.cranes : 0;
}
int mod_arena_belts(const MaBelt **out)
{
    *out = ma.belt;
    return ma.belts && mod_arena_on() ? ma.belts : 0;
}
int mod_arena_teles(const MaTele **out)
{
    *out = ma.tele;
    return ma.teles && mod_arena_on() ? ma.teles : 0;
}
int mod_arena_jumps(const MaJump **out)
{
    *out = ma.jump;
    return ma.jumps && mod_arena_on() ? ma.jumps : 0;
}
int mod_arena_events(const MaEvent **out)
{
    *out = ma.event;
    return ma.events && mod_arena_on() ? ma.events : 0;
}
int mod_arena_on(void) { return chosen && mem_r8(&M.cpu, SETTINGS + 24) == MOD_ARENA_LEVEL; }

/* tests: TM2PC_TEST_MOD_ARENA=<id>: a Challenge Match's arena is that mod's (read once); --test-arena's (the level
 * editor's Test in game) the same way */
int mod_arena_test_level(void)
{
    static int state = -1;
    if (state < 0) {
        const char *id = mods_test_arena_id() ? mods_test_arena_id() : getenv("TM2PC_TEST_MOD_ARENA");
        state = id && mod_arena_choose(id);
    }
    return state ? MOD_ARENA_LEVEL : 0;
}

/* a mod file into guest RAM at `at` (at most max bytes): its size, -1 if missing */
static int load_file(const char *name, uint32_t at, int max)
{
    char path[700];
    snprintf(path, sizeof path, "%s%s", ma.dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "mod arena: %s missing\n", path); return -1; }
    int n = 0, ch;
    while ((max < 0 || n < max) && (ch = fgetc(f)) != EOF) mem_w8(&M.cpu, at + (uint32_t)n++, (uint8_t)ch);
    fclose(f);
    return n;
}
/* fileioLoadFileIntoRam's name: DMD\MODARENA.DMD or TMS\MODARENA.TMS read from the mod (vp_FileLoad): 1 if so,
 * the size in r2 */
/* the game's line-up picture for level 13 (SCREEN\SHOWOPS13.TIM, none on the disc: the game retried 5 s, decomp
 * MOD_ARENAS.md R4): the mod's lineup.bmp as the disc's are, a 16-bit 320 x 240 TIM for VRAM (640, 0) */
static int lineup_tim(CPU *c, uint32_t dest)
{
    char path[700];
    snprintf(path, sizeof path, "%slineup.bmp", ma.dir);
    Image im = image_load_bmp(path);
    const int W = 320, H = 240;
    uint32_t at = dest;
    mem_w32(&M.cpu, at, 0x10), mem_w32(&M.cpu, at + 4, 2);
    mem_w32(&M.cpu, at + 8, 12 + W * H * 2);
    mem_w16(&M.cpu, at + 12, 640), mem_w16(&M.cpu, at + 14, 0), mem_w16(&M.cpu, at + 16, W), mem_w16(&M.cpu, at + 18, H);
    at += 20;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++, at += 2) {
            uint16_t v = 0x8000; /* (black, drawn: not the see-through 0) */
            if (im.px) {
                const uint8_t *p = im.px + ((size_t)(y * im.h / H) * im.w + (size_t)(x * im.w / W)) * 3;
                v = (uint16_t)(p[0] >> 3 | (p[1] >> 3) << 5 | (p[2] >> 3) << 10);
                if (!v) v = 0x8000;
            }
            mem_w16(&M.cpu, at, v);
        }
    free(im.px);
    c->r[2] = 20 + W * H * 2;
    fprintf(stderr, "mod arena: lineup.bmp as SHOWOPS13.TIM%s\n", im.px ? "" : " (missing: black)");
    return 1;
}
const char *mod_arena_dir(void) { return chosen ? ma.dir : ""; }
const char *mod_arena_uid(void) { return chosen ? chosen_uid : ""; }
int mod_arena_file(CPU *c, uint32_t dest, const char *name)
{
    if (chosen && !SDL_strcasecmp(name, "SCREEN\\SHOWOPS13.TIM")) return lineup_tim(c, dest);
    if (!chosen || SDL_strncasecmp(name + 4, "MODARENA.", 9)) return 0;
    const char *file = !SDL_strncasecmp(name, "DMD", 3) ? "arena.dmd" : !SDL_strncasecmp(name, "TMS", 3) ? "arena.tms" : NULL;
    if (!file) return 0;
    int n = load_file(file, dest, MOD_ARENA_BIG_DMD);
    if (file[6] == 'd') set_pieces_forget();
    c->r[2] = (uint32_t)(n > 0 ? n : 0);
    fprintf(stderr, "mod arena: %s, %d bytes at %08X\n", file, n, dest);
    return 1;
}
/* fileioOpenFile's size for DMD\MODARENA.DMD or TMS\MODARENA.TMS (none on the disc: the game would search it 300
 * times): the mod's file's, -1 not one of them */
long mod_arena_file_size(const char *name)
{
    if (!chosen || SDL_strncasecmp(name + 4, "MODARENA.", 9)) return -1;
    const char *file = !SDL_strncasecmp(name, "DMD", 3) ? "arena.dmd" : !SDL_strncasecmp(name, "TMS", 3) ? "arena.tms" : NULL;
    if (!file) return -1;
    char path[700];
    snprintf(path, sizeof path, "%s%s", ma.dir, file);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}
/* A big arena.dmd (decomp request 145, BIG_LEVEL.md; the Level Editor's request 31): past 737,300 bytes it loads in the
 * build's own 2 MiB area (portLevelDmdArea, relocated as it loads), set by portLevelOptions bit 0 before the load. Only
 * then: every other arena, the disc's and a mod's that fits, loads at 0x80019C40 as before. Every machine online has the
 * same file, so the same place */
static void level_area_set(void)
{
    /* (decomp requests 143 and 149, BIG_ARENA.md: distances past 46,340 right, only in a mod arena; the game's own keep
     * its 32-bit ones, wraps and all) */
    static uint32_t big = 1;
    if (big == 1) big = port_sym("portBigArena");
    if (big) mem_w32(&M.cpu, big, (uint32_t)mod_arena_on());
    static uint32_t opt = 1;
    if (opt == 1) opt = port_sym("portLevelOptions");
    if (!opt) return;
    long n = mod_arena_on() ? mod_arena_file_size("DMD\\MODARENA.DMD") : -1;
    uint32_t was = mem_r32(&M.cpu, opt), want = (was & ~1u) | (n > MOD_ARENA_DMD_LOW ? 1u : 0u);
    if (want != was) mem_w32(&M.cpu, opt, want);
    if (want & 1) fprintf(stderr, "mod arena: arena.dmd is %ld bytes: in the big level area\n", n);
}
int mod_arena_dmd_limit(void) { return port_sym("portLevelOptions") ? MOD_ARENA_BIG_DMD : MOD_ARENA_DMD_LOW; }
/* where the level file is (portLevelDmdBase: the big area or 0x80019C40) */
uint32_t mod_arena_level_base(void)
{
    static uint32_t at = 1;
    if (at == 1) at = port_sym("portLevelDmdBase");
    uint32_t b = at ? mem_r32(&M.cpu, at) : 0;
    return b ? b : 0x80019C40u;
}

/* the level's file names (settingsLevelDmdFileName / TmsFileName, after the game's): level 13's, the mod's */
void mod_arena_file_name(CPU *c, const char *dir, const char *ext)
{
    if (ext[0] == 'D') level_area_set();
    if (!mod_arena_on()) return;
    char name[32];
    snprintf(name, sizeof name, "%s\\MODARENA.%s", dir, ext);
    for (int i = 0;; i++) {
        mem_w8(&M.cpu, c->r[2] + (uint32_t)i, (uint8_t)name[i]);
        if (!name[i]) break;
    }
}

/* The ground surfaces (decomp request 140, MOD_SURFACES.md): TM2_PORT_SURFACES moves worldSurfaces to port memory with
 * room for 512, each section's first and last surface in halfwords (portSectionFirstSurface / LastSurface); a build
 * without it: retail's 225 and the GRP's bytes */
static uint32_t surf_table, surf_first, surf_last;
static int surf_read;
static void surfaces_find(void)
{
    if (surf_read) return;
    surf_read = 1;
    surf_first = port_sym("portSectionFirstSurface"), surf_last = port_sym("portSectionLastSurface");
    if (!surf_first || !surf_last) surf_first = surf_last = 0;
    surf_table = GA(0x801B0418u); /* (the address map: the moved table, the build's) */
}
static uint32_t surface_table(void) { surfaces_find(); return surf_table; }
int mod_arena_surface_limit(void) { surfaces_find(); return surf_first ? MOD_ARENA_SURFACES : 225; }
void mod_arena_section_set(int s, int first, int last)
{
    surfaces_find();
    if (s < 0 || s >= 35) return;
    if (surf_first) {
        mem_w16(&M.cpu, surf_first + 2u * (uint32_t)s, (uint16_t)first);
        mem_w16(&M.cpu, surf_last + 2u * (uint32_t)s, (uint16_t)last);
    } else {
        mem_w8(&M.cpu, GA(0x801AAF92u) + (uint32_t)s, (uint8_t)first); /* worldSectionFirstSurface */
        mem_w8(&M.cpu, GA(0x801AAFB5u) + (uint32_t)s, (uint8_t)last);  /* worldSectionLastSurface */
    }
}

/* arenaSetup's default (no case 13): the mod's arena as an arenaLoad<Name> */
void F_80119EFC_orig(CPU *c);
void ma_ArenaLoadHolland(CPU *c)
{
    if (!mod_arena_on()) { F_80119EFC_orig(c); return; }
    mem_w32(&M.cpu, CHASE_RANGE, (uint32_t)ma.chase);
    guest_call(F_VIEW_BG, (uint32_t)ma.sky[0], (uint32_t)ma.sky[1], (uint32_t)ma.sky[2], 0);
    /* the routes: the count, the start points, the points */
    mem_w32(&M.cpu, ROUTE_COUNT, (uint32_t)ma.points);
    guest_call(F_START_CLEAR, 0, 0, 0, 0);
    mem_w8(&M.cpu, START_LIST + 0x2D, 15); /* (as every arena's: 15, the start picks wrap round the list) */
    for (int i = 0; i < 15; i++)
        mem_w16(&M.cpu, START_LIST + 2u * (uint32_t)i, (uint16_t)ma.starts[i < ma.nstarts ? i : i % ma.nstarts]);
    for (uint32_t i = 0; i < PTS_BYTES; i++) mem_w8(&M.cpu, ROUTE_NODES + i, 0);
    load_file("arena.pts", ROUTE_NODES, (int)PTS_BYTES);
    /* the sections and the surfaces */
    mem_w32(&M.cpu, SECTION_COUNT, (uint32_t)ma.sections);
    for (uint32_t i = 0; i < GRP_BYTES; i++) mem_w8(&M.cpu, GRP_FILE + i, 0);
    load_file("arena.grp", GRP_FILE, GRP_BYTES);
    mod_arena_ways_load(); /* (route_ways.c: past 140 points) */
    /* (decomp request 141: the movers' roofs are the last surfaces, mover k's at the count - (k + 1)) */
    ma.mover_roofs = ma.movers + mod_arena_spinner_hits(); /* (a hitting spinner's row has a surface too, far away) */
    if (ma.surfaces + ma.mover_roofs > mod_arena_surface_limit()) {
        fprintf(stderr, "mod arena: no room for the movers' roofs (%d surfaces and %d movers, room for %d): no riding\n", ma.surfaces, ma.movers, mod_arena_surface_limit());
        ma.mover_roofs = 0;
    }
    mem_w32(&M.cpu, SURFACE_COUNT, (uint32_t)(ma.surfaces + ma.mover_roofs));
    mem_w32(&M.cpu, SURFACE_EXTRA, (uint32_t)ma.extra);
    /* (decomp request 140: the table's room for 512 in port memory, each section's range 16 bits; the GRP's byte ranges
     * copied to them as the game's GRP loaders do, then arena.ini's sectionN lines over them) */
    uint32_t table = surface_table(), room = 28u * (uint32_t)mod_arena_surface_limit();
    for (uint32_t i = 0; i < room; i++) mem_w8(&M.cpu, table + i, 0);
    load_file("arena.rmp", table, (int)room);
    for (int s = 0; s < 35; s++)
        mod_arena_section_set(s, mem_r8(&M.cpu, GA(0x801AAF92u) + (uint32_t)s), mem_r8(&M.cpu, GA(0x801AAFB5u) + (uint32_t)s));
    for (int s = 0; s < 35; s++)
        if (ma.has_range[s] && ma.range[s][0] >= 0 && ma.range[s][1] < ma.surfaces) mod_arena_section_set(s, ma.range[s][0], ma.range[s][1]);
    lightning_ram();
    set_pieces_reset();
    music_mod_arena_loaded(); /* (its round music: its own file, or another arena's track) */
    intro_armed = ma.intro[0] && intros_setting(); /* (its intro: decoded now, played as the match's music starts) */
    cd_audio_intro_load(intro_armed ? ma.intro : "");
    fprintf(stderr, "mod arena: %s loaded (%d surfaces, room for %d)\n", ma.name, ma.surfaces, mod_arena_surface_limit());
    c->r[2] = 1;
}

/* gameGetLevel: level 13 as 7 (the plain rules); and inside a computer car's movement (vp_AiMovementUpdate) every
 * level past 8 as 7: aiMovementUpdate's two fire timers, (8 - level) * 60 + 180 and + 120 (decomp ai_steps.c 526,
 * 1451), go to 0 or below there, so on Roof Tops (12) a lined-up car cleared its cooldown and fired every frame (the
 * user's 16-car match 2026-11-17: Sweet Tooth's ~20 specials in a row, Axel's 10; Cyburbia's 11 now and then). Retail's
 * own (the secret arenas' AI); Holland's 240 / 180 frames, and nothing in that function singles out 7 */
static int ai_rank; /* (set only for the call) */
void ma_ai_rank(int on) { ai_rank = on; }
static int bombs; /* (set only for the call: a remote bomb's code; the arena has an event of one: Paris) */
static int firing_lightning; /* (set only for the call: weaponFireSelected, the lightning chosen) */
void F_80129AF8_orig(CPU *c);
void ma_GameGetLevel(CPU *c)
{
    F_80129AF8_orig(c);
    if (c->r[2] == MOD_ARENA_LEVEL && chosen) c->r[2] = firing_lightning ? 8 : bombs ? 3 : MOD_ARENA_PLAYS_AS; /* (8: Hong Kong) */
    else if (ai_rank && (int32_t)c->r[2] > 8) c->r[2] = MOD_ARENA_PLAYS_AS;
}

/* Lightning in a mod arena (arena.ini's lightningN). The game allows it on levels 1, 2, and 8 only (weaponFireSelected asks
 * gameGetLevel: 8 for that call here), and its scan (weaponLightningScan 80107B00, feat_Lightning's wrap) knows only their
 * points: here every point strikes at once, each car from the nearest point that reaches it, else exactly as the game's
 * own scan does it (Los Angeles's: the arc, the spark, the spin, the explosion, one arc of its own a point, the flash) */
#define F_ARC_FIND GA(0x80107574u)    /* weaponArcSlotFind(id) */
#define F_SPARK GA(0x80112600u)       /* fxLightningSpark(pos, 1) */
#define F_EXPLOSION48 GA(0x801116E0u) /* fxExplosion48(pos, 0) */
#define F_SHEET GA(0x800DC45Cu)       /* fxSheetStart(time, r, g, b) */
#define F_SPIN GA(0x800E5FFCu)        /* carSpinOut(car, human, kind, keep_motion) */
#define F_HUMAN_OBJECT GA(0x8011CB50u)
#define F_AI_OBJECT GA(0x8011CB70u)
#define LIGHTNING_RAM 0x80CA9300u     /* free high RAM (super_weapons.c's block): the points, x y z, the arcs' starts */
int mod_arena_lightning(void) { return mod_arena_on() ? ma.lightnings : 0; }
static uint32_t arc_at(int slot)
{
    static uint32_t at = 1;
    if (at == 1 && !(at = port_sym("weaponArcs"))) at = GA(0x801847B4u);
    return at + 20u * (uint32_t)slot;
}
static void arc_set(uint32_t arc, int target, uint32_t from, uint32_t to)
{
    mem_w16(&M.cpu, arc + 4, 40);
    mem_w16(&M.cpu, arc + 8, (uint16_t)target);
    mem_w32(&M.cpu, arc + 0x10, to);
    mem_w32(&M.cpu, arc + 0x0C, from);
    mem_w16(&M.cpu, arc + 6, 1);
}
static void lightning_ram(void)
{
    for (int k = 0; k < MOD_ARENA_LIGHTNINGS; k++)
        for (int i = 0; i < 3; i++) mem_w32(&M.cpu, LIGHTNING_RAM + 12u * (uint32_t)k + 4u * (uint32_t)i, (uint32_t)ma.lightning[k][i]);
}
void feat_damage_as(int attack); /* profile/feat_hooks.c: the next hits counted as this attack (-1: by their caller) */
int ma_lightning(CPU *c)
{
    int points = mod_arena_lightning();
    if (!points) return 0;
    lightning_ram();
    int struck = 0;
    const int caster = (c->r[5] & 0xFF) ? (int16_t)mem_r16(&M.cpu, c->r[4] + 4) : (int16_t)mem_r16(&M.cpu, c->r[4] + 6); /* (its slot) */
    int humans = (int)mem_r32(&M.cpu, GA(0x80181014u)) /* humanCarTotal */, ais = cars_ai_count();
    for (int i = 0; i < humans + ais; i++) {
        int human = i < humans, k = human ? i : i - humans;
        uint32_t rec = human ? HUMAN_REC(k) : AI_REC(k), pos = rec + (human ? 0x6FCu : 0x73Cu);
        if (!human && (int32_t)mem_r32(&M.cpu, rec + 0x5A0) <= 0) continue;
        int best = -1, best_d = 0;
        for (int p = 0; p < points; p++) {
            int d = 0;
            for (int a = 0; a < 3; a++) {
                int e = abs((int32_t)mem_r32(&M.cpu, pos + 4u * (uint32_t)a) - ma.lightning[p][a]);
                if (e > d) d = e;
            }
            if (ma.has_lightning_below[p] && (int32_t)mem_r32(&M.cpu, pos + 8) >= ma.lightning_below[p]) continue; /* (higher: safe) */
            if (d < ma.lightning[p][3] && (best < 0 || d < best_d)) best = p, best_d = d;
        }
        static int debug = -1;
        if (debug < 0) debug = getenv("TM2PC_MODS_DEBUG") != NULL;
        if (debug) fprintf(stderr, "lightning: car %d at height %d: %s\n", i, (int32_t)mem_r32(&M.cpu, pos + 8), best < 0 ? "out of reach" : "in reach");
        if (best < 0) continue;
        int slot = (int32_t)guest_call(F_ARC_FIND, (uint32_t)(human ? k : k + 100), 0, 0, 0);
        if (slot < 0) continue;
        uint32_t obj = guest_call(human ? F_HUMAN_OBJECT : F_AI_OBJECT, (uint32_t)k, 0, 0, 0);
        int id = (int32_t)mem_r32(&M.cpu, obj + 0x118);
        arc_set(arc_at(slot), id < 0 ? -1 : id, LIGHTNING_RAM + 12u * (uint32_t)best, id < 0 ? 0 : pos);
        guest_call(F_SPARK, obj + 0xA8, 1, 0, 0);
        guest_call(F_SPIN, rec, (uint32_t)human, 6, 0);
        guest_call(F_EXPLOSION48, pos, 0, 0, 0);
        if (ma.lightning_power[best] > 1 && id >= 0) { /* stronger: the arc's 2 x 10 again for each more, as the lightning's */
            feat_damage_as(10); /* (A_LIGHTNING) */
            guest_call5(GA(0x800E5628u), (uint32_t)id, (uint32_t)(20 * (ma.lightning_power[best] - 1)), 0, 2, (uint32_t)caster); /* carApplyDamage */
            feat_damage_as(-1);
        }
        struck++;
    }
    for (int p = 0; p < points; p++) {
        int slot = (int32_t)guest_call(F_ARC_FIND, (uint32_t)-1, 0, 0, 0);
        if (slot >= 0) arc_set(arc_at(slot), -1, LIGHTNING_RAM + 12u * (uint32_t)p, 0);
    }
    guest_call(F_SHEET, 5, 250, 200, 200);
    static int debug = -1; /* tests: TM2PC_MODS_DEBUG */
    if (debug < 0) debug = getenv("TM2PC_MODS_DEBUG") != NULL;
    if (debug) fprintf(stderr, "mod arena: lightning, %d of %d cars struck\n", struck, humans + ais);
    c->r[2] = 1;
    return 1;
}
/* weaponFireSelected(car, human) */
void F_80103FB8_orig(CPU *c);
void ma_FireSelected(CPU *c)
{
    uint32_t w = c->r[4] + ((c->r[5] & 0xFF) ? 0x7C8u : 0x808u);
    static int give = -1, give_at, give_slot = 7, give_for = 3; /* tests: TM2PC_TEST_LIGHTNING=N@V[:slot[+for]]: every human has N lightning (or that weapon), chosen, for a shot from gameplay VBlank V (3 VBlanks, or for) */
    if (give < 0 && (give = 0, getenv("TM2PC_TEST_LIGHTNING"))) sscanf(getenv("TM2PC_TEST_LIGHTNING"), "%d@%d:%d+%d", &give, &give_at, &give_slot, &give_for);
    if (give && (c->r[5] & 0xFF) && vp_gv() >= (uint64_t)give_at && vp_gv() < (uint64_t)(give_at + give_for)) {
        mem_w16(&M.cpu, w + 0x0E + 2u * (uint32_t)give_slot, (uint16_t)give);
        mem_w16(&M.cpu, w + 0x22, (uint16_t)(mem_r16(&M.cpu, w + 0x22) + give));
        mem_w8(&M.cpu, w + 0x0D, (uint8_t)give_slot);
    }
    firing_lightning = mod_arena_lightning() && (int8_t)mem_r8(&M.cpu, w + 0x0D) == 7;
    F_80103FB8_orig(c);
    firing_lightning = 0;
}

/* weaponDropWrite and weaponDropCheckHit (the remote bomb's explosions) */
static int bomb_events(void)
{
    const MaEvent *e;
    for (int n = mod_arena_events(&e), k = 0; k < n; k++) if (e[k].how == MA_EVENT_BOMB) return 1;
    return map_weapons_sphinx();
}
void F_801096F4_orig(CPU *c);
void ma_DropWrite(CPU *c) { bombs = bomb_events(); F_801096F4_orig(c); bombs = 0; }
void F_80109A9C_orig(CPU *c);
void ma_DropCheckHit(CPU *c) { bombs = bomb_events(); F_80109A9C_orig(c); bombs = 0; }

/* roundStartMusic(level) 80128DB4: the music mode is level + 1 (13 none at all): a mod arena's is Holland's, the
 * level it plays as; music.c then plays its own file, the Custom Music row, or another arena's track */
void F_80128DB4_orig(CPU *c);
void ma_RoundStartMusic(CPU *c)
{
    int mod = c->r[4] == MOD_ARENA_LEVEL && chosen;
    if (mod) c->r[4] = MOD_ARENA_PLAYS_AS;
    /* its intro, once a match (the level editor's request, 2026-12-22): Options > Sound's Arena intros, Tournament (as
     * Twisted Metal 3's) or Every match. This player's own: nothing sent, nobody waits. */
    int vp_game_mode(void), ui_any_tour_on(void);
    int mode = vp_game_mode(), tour = mode == 1 || mode == 2 || ui_any_tour_on();
    int intro = mod && intro_armed && (intros_setting() == 2 || (intros_setting() == 1 && tour));
    intro_armed = 0;
    /* a boss's match (a Custom Tournament's boss stage, a Versus Tournament's boss round): its boss intro, a voice pack's
     * line (ui/options.c's Boss intro row), in place of the arena's, with Arena intros (always a tournament's) */
    int ui_boss_intro(char *path, int size);
    static char boss[700];
    if (intros_setting() && ui_boss_intro(boss, sizeof boss)) {
        fprintf(stderr, "boss intro: %s\n", boss);
        cd_audio_intro_load(boss); /* (decoded now: a few ms for a WAV; cd_audio_intro_start waits for it) */
        intro = 1;
    }
    if (intro) cd_audio_intro_start();
    F_80128DB4_orig(c);
}

/* Death spots (arena.ini deathN, the level editor's request for TM3's Tokyo pit): a box; a car whose middle comes into
 * one that is armed is destroyed at once, as a fall past fall_death destroys it (its health -1 where the game checks the
 * fall, worldFallLimitZ: the kill credited as a fall's is). Armed from the start, or once the breakable over it is
 * destroyed (deathN_break, set_pieces.c ma_TargetDamage). Match state: kept with the rollback (set_pieces_keep). */
void killcam_keep(void *p, size_t n);
static uint32_t death_armed; /* a bit per spot */
void death_spots_keep(void) { killcam_keep(&death_armed, sizeof death_armed); }
void death_spots_reset(void) /* each loading of the arena */
{
    death_armed = 0;
    for (int k = 0; k < ma.deaths; k++)
        if (ma.death[k][3] > 0 && !ma.has_death_break[k]) death_armed |= 1u << k;
}
void death_spots_break(const int32_t at[3]) /* a breakable destroyed there */
{
    for (int k = 0; k < ma.deaths; k++)
        if (ma.has_death_break[k] && !(death_armed >> k & 1) && abs(at[0] - ma.death_break[k][0]) <= 400 &&
            abs(at[1] - ma.death_break[k][1]) <= 400 && abs(at[2] - ma.death_break[k][2]) <= 400) {
            death_armed |= 1u << k;
            if (getenv("TM2PC_MODS_DEBUG")) fprintf(stderr, "death spot %d armed, VBlank %llu\n", k + 1, (unsigned long long)M.vblanks);
        }
}
int mod_arena_deaths(void) { return mod_arena_on() ? ma.deaths : 0; }
int mod_arena_floors(const int (**out)[5]) { *out = ma.floor_; return mod_arena_on() ? ma.floors : 0; }
static void death_spots_check(uint32_t car, int human)
{
    const uint32_t pos = car + (human ? 0x6FCu : 0x73Cu), hp = car + (human ? 0x1F0u : 0x5A0u);
    int32_t p[3];
    for (uint32_t i = 0; i < 3; i++) p[i] = (int32_t)mem_r32(&M.cpu, pos + 4 * i);
    for (int k = 0; k < ma.deaths; k++) {
        const int *d = ma.death[k];
        if (!(death_armed >> k & 1) || abs(p[0] - d[0]) > d[3] || abs(p[1] - d[1]) > d[4] || abs(p[2] - d[2]) > d[5]) continue;
        if ((int32_t)mem_r32(&M.cpu, hp) <= 0) return;
        mem_w32(&M.cpu, hp, 0xFFFFFFFFu); /* (stats.hp, s32: -1 as a fall's) */
        if (getenv("TM2PC_MODS_DEBUG"))
            fprintf(stderr, "death spot %d: %s car at %d, %d, %d destroyed, VBlank %llu\n", k + 1, human ? "a player's" : "a computer",
                    p[0], p[1], p[2], (unsigned long long)M.vblanks);
        return;
    }
}

/* worldFallLimitZ(car, human) and worldFallDeathZ: arena.ini's fall_limit and fall_death when it has them (else
 * Holland's, as the level it plays as) */
void F_8011EC0C_orig(CPU *c);
void ma_WorldFallLimitZ(CPU *c)
{
    static long long test_arm = -2; /* tests: TM2PC_TEST_DEATH_ARM=vblank, each spot's breakable as if destroyed then */
    if (test_arm == -2) test_arm = getenv("TM2PC_TEST_DEATH_ARM") ? atoll(getenv("TM2PC_TEST_DEATH_ARM")) : -1;
    if (test_arm >= 0 && (long long)M.vblanks >= test_arm && mod_arena_on()) {
        for (int k = 0; k < ma.deaths; k++) {
            int32_t at[3] = {ma.death_break[k][0], ma.death_break[k][1], ma.death_break[k][2]};
            if (ma.has_death_break[k]) death_spots_break(at);
        }
        test_arm = -1;
    }
    if (death_armed && mod_arena_on()) death_spots_check(c->r[4], c->r[5] != 0);
    if (ma.has_fall_limit && mod_arena_on()) { c->r[2] = (uint32_t)ma.fall_limit; return; }
    F_8011EC0C_orig(c);
}
void F_8011ECC4_orig(CPU *c);
void ma_WorldFallDeathZ(CPU *c)
{
    if (ma.has_fall_death && mod_arena_on()) { c->r[2] = (uint32_t)ma.fall_death; return; }
    F_8011ECC4_orig(c);
}

/* The decomp's portArenaRules (request 114, TM2_PORT_MOD_ARENA; decomp docs/MOD_ARENAS.md): the hidden health spot
 * and the computer cars' teleporter exits as the arena's data. Written at every arena load: a mod arena's from its
 * arena.ini (no health_spot: none; a teleporter without warpN_exit: no exit for computer cars), zeros (retail's own)
 * for the game's arenas. */
static void arena_rules(int mod)
{
    static uint32_t at = 1;
    if (at == 1) at = port_sym("portArenaRules");
    if (!at) return; /* (a build without request 114: Holland's) */
    for (uint32_t i = 0; i < 0x1C; i++) mem_w8(&M.cpu, at + i, 0);
    if (!mod) return;
    mem_w32(&M.cpu, at + 0x00, ma.heal ? 1u : 2u);
    mem_w32(&M.cpu, at + 0x04, (uint32_t)ma.heal_x);
    mem_w32(&M.cpu, at + 0x08, (uint32_t)ma.heal_z);
    mem_w32(&M.cpu, at + 0x0C, 1);
    for (int k = 0; k < 3; k++) {
        mem_w16(&M.cpu, at + 0x10 + 4u * (uint32_t)k, (uint16_t)(int16_t)(ma.has_exit[k] ? ma.exits[k][0] : -1));
        mem_w16(&M.cpu, at + 0x12 + 4u * (uint32_t)k, (uint16_t)(int16_t)(ma.has_exit[k] ? ma.exits[k][1] : -1));
    }
    fprintf(stderr, "mod arena: health spot %s (%d, %d), teleporter exits %d %d %d\n", ma.heal ? "at" : "none", ma.heal_x, ma.heal_z,
            ma.has_exit[0], ma.has_exit[1], ma.has_exit[2]);
}

/* worldWarpsSetup(level): the mod's teleporters (each a pad's place, where it sends a car, its pair); every warp record
 * written (the game's resets only some of each: an unused one kept the last arena's places, decomp MOD_ARENAS.md R2) */
void F_80115310_orig(CPU *c);
void ma_WorldWarpsSetup(CPU *c)
{
    int level = (int)c->r[4];
    F_80115310_orig(c);
    int mod = level == MOD_ARENA_LEVEL && chosen;
    arena_rules(mod);
    if (!mod) return;
    for (int k = 0; k < 3; k++) {
        uint32_t w = WARPS + 40u * (uint32_t)k;
        for (int j = 0; j < 6; j++) mem_w32(&M.cpu, w + 8 + 4u * (uint32_t)j, 0);
        mem_w8(&M.cpu, w + 2, 0);
    }
    for (int k = 0; k < ma.warps; k++) {
        uint32_t w = WARPS + 40u * (uint32_t)k;
        for (int j = 0; j < 3; j++) {
            mem_w32(&M.cpu, w + 8 + 4u * (uint32_t)j, (uint32_t)ma.warp[k][j]);
            mem_w32(&M.cpu, w + 20 + 4u * (uint32_t)j, (uint32_t)ma.warp[k][3 + j]);
        }
        mem_w8(&M.cpu, w + 2, (uint8_t)ma.warp[k][6]);
    }
}
