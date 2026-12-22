/* Super weapons (a game type's, off by default; the user's 2026-12-20 design): three pickups of the port's own (Gibbers's
 * pictures and names) that give a player
 *  - Homing Napalm: the game's own "mega" napalm (30 damage; its code's, weaponFireMegaNapalm), 1 a pickup;
 *  - Mega Guns: the game's own mega guns (three times as strong), 30 shots a pickup: the guns are these while any
 *    are left, nothing to choose;
 *  - Dark Cone: Dark Tooth's cones (his boss fight's missiles, weaponFireDarkToothMissile: 5 damage each), 4 a pickup, one every 10
 *    steps while fire is held.
 * The napalm and the cones are chosen as the game's weapons are, after its last one (the game's own list has 8 places, so
 * these are counted here, by human: all of it kept with the kill cam's machine and the network states, super_keep).
 * A computer car gets the ordinary one of each kind (napalm, a homing missile, a fire missile). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "cars.h"
#include "super_weapons.h"

#define REC_NEXT 0xE7u   /* (a human record: the weapon switch's requests and latch, fire, the guns, ready to fire) */
#define REC_PREV 0xE8u
#define REC_ARMED 0xE9u
#define REC_FIRE 0xEAu
#define REC_READY 0xEDu
#define REC_GUN 0x224u   /* its stats' machine-gun place: x (the other side's negative), y ahead, z up, from the car's middle */
#define DT_GUN_X (-36)   /* Dark Tooth's for his super shots: his own (87 out, at his middle, 116 off the ground) shoots over */
#define DT_GUN_Z (-85)   /* and past every ordinary car; the others' guns are 25 to 60 up */
#define REC_WEAP 0x7C8u  /* the weapons block: rear fire +5, the guns' side +7, mega guns +8, mega napalm +9, selected +0xD, */
#define BULLETS 40u      /* bulletRecords: 60 bytes each, life +0x28, kind +0x34 (4: mega guns' and Minion's) */
#define BULLET(i) (GA(0x80181498u) + 60u * (uint32_t)(i))
extern uint8_t red_bullet[];
#define REC_AMMO 0x7D6u  /* the counts, held 0x7EA, the fire's cooldown 0x7EE */
enum { CONE_GAP = 10, SHOTS_MOST = 99, NAPALMS_MOST = 9, CONES_MOST = 40 };

static int16_t napalms[CARS_HUMANS_MAX], cones[CARS_HUMANS_MAX], shots[CARS_HUMANS_MAX], cone_wait[CARS_HUMANS_MAX];
static uint8_t sel[CARS_HUMANS_MAX];       /* what is chosen: 0 a game's weapon, 1 the napalm, 2 the cones */
static uint8_t cone_side[CARS_HUMANS_MAX]; /* the side the next cone leaves from */
static uint8_t cone_back[CARS_HUMANS_MAX]; /* this press's cones go behind (the rear fire, until fire is let go) */
void killcam_keep(void *p, size_t n);
void super_keep(void)
{
    killcam_keep(napalms, sizeof napalms), killcam_keep(cones, sizeof cones), killcam_keep(shots, sizeof shots);
    killcam_keep(cone_wait, sizeof cone_wait), killcam_keep(sel, sizeof sel), killcam_keep(cone_side, sizeof cone_side);
    killcam_keep(cone_back, sizeof cone_back);
}
static int debug(void) /* tests: TM2PC_SUPER_DEBUG */
{
    static int on = -1;
    if (on < 0) on = getenv("TM2PC_SUPER_DEBUG") != NULL;
    return on;
}
void super_clear(int h)
{
    if (h < 0 || h >= CARS_HUMANS_MAX) return;
    napalms[h] = cones[h] = shots[h] = cone_wait[h] = 0;
    sel[h] = cone_side[h] = cone_back[h] = 0;
}
void super_round(void) /* a round's start: none held (tests: TM2PC_TEST_SUPER_GIVE=napalms,cones,shots) */
{
    static int give[3] = {-1};
    if (give[0] < 0) {
        give[0] = 0;
        if (getenv("TM2PC_TEST_SUPER_GIVE")) sscanf(getenv("TM2PC_TEST_SUPER_GIVE"), "%d,%d,%d", &give[0], &give[1], &give[2]);
    }
    for (int h = 0; h < CARS_HUMANS_MAX; h++) {
        super_clear(h);
        napalms[h] = (int16_t)give[0], cones[h] = (int16_t)give[1], shots[h] = (int16_t)give[2];
    }
}
int super_held(int h, int what)
{
    if (h < 0 || h >= CARS_HUMANS_MAX) return 0;
    return what == SUPER_NAPALM ? napalms[h] : what == SUPER_CONES ? cones[h] : shots[h];
}
int super_selected(int h) { return h >= 0 && h < CARS_HUMANS_MAX && sel[h] ? sel[h] == 1 ? SUPER_NAPALM : SUPER_CONES : -1; }
static int game_weapon(uint32_t rec, int from, int dir) /* the next game weapon with ammo from `from` (not itself), -1: none that way */
{
    for (int i = from + dir; i >= 0 && i < 8; i += dir)
        if ((int16_t)mem_r16(&M.cpu, rec + REC_AMMO + 2u * (uint32_t)i) > 0) return i;
    return -1;
}
const char *super_name(int what)
{
    return what == SUPER_NAPALM ? "HOMING NAPALM" : what == SUPER_CONES ? "DARK CONE" : "MEGA GUNS"; /* (Gibbers's names) */
}
void super_give(int h, int what)
{
    if (h < 0 || h >= CARS_HUMANS_MAX) return;
    int16_t *n = what == SUPER_NAPALM ? &napalms[h] : what == SUPER_CONES ? &cones[h] : &shots[h];
    int add = what == SUPER_NAPALM ? 1 : what == SUPER_CONES ? 4 : 30;
    int most = what == SUPER_NAPALM ? NAPALMS_MOST : what == SUPER_CONES ? CONES_MOST : SHOTS_MOST;
    *n = (int16_t)(*n + add < most ? *n + add : most);
    uint32_t rec = HUMAN_REC(h);
    int s = (int8_t)mem_r8(&M.cpu, rec + REC_WEAP + 0xD);
    if (what != SUPER_GUNS && !sel[h] && (s < 0 || s > 7 || (int16_t)mem_r16(&M.cpu, rec + REC_AMMO + 2u * (uint32_t)s) <= 0))
        sel[h] = what == SUPER_NAPALM ? 1 : 2; /* (nothing else to fire: chosen, as the game does) */
    if (debug()) fprintf(stderr, "super: player %d has %d napalms, %d cones, %d shots\n", h + 1, napalms[h], cones[h], shots[h]);
}

#define VEC 0x80CA9200u /* free high RAM (vplus/world_marks.c's block): the vectors a launch is given */
static int cone_fire(CPU *c, uint32_t rec, int h)
{
    uint32_t obj = guest_call(GA(0x8011CB50u), (uint32_t)h, 0, 0, 0); /* humanCarObject */
    if (!obj) return 0;
    /* from the car's own gun muzzles, a side at a time (Dark Tooth's own leave from his sides) */
    int x = (int16_t)mem_r16(c, rec + 0x14C + 0xD8), back = cone_back[h];
    int y = (int16_t)mem_r16(c, rec + 0x14C + 0xDA), z = (int16_t)mem_r16(c, rec + 0x14C + 0xDC);
    mem_w32(c, VEC, (uint32_t)(cone_side[h] ? -x : x));
    mem_w32(c, VEC + 4, (uint32_t)(back ? -y : y));
    mem_w32(c, VEC + 8, (uint32_t)(z + 24));
    guest_call(GA(0x80154118u), rec + 0x6DC + 0x50, VEC, VEC + 0x10, 0); /* mathMulTransVec: the car's frame to the world's */
    for (uint32_t a = 0; a < 12; a += 4) mem_w32(c, VEC + 0x10 + a, mem_r32(c, VEC + 0x10 + a) + mem_r32(c, rec + 0x6FC + a));
    mem_w32(c, VEC + 0x30, 0);
    guest_call(back ? GA(0x8010A2ACu) : GA(0x80109F94u), (uint32_t)h, VEC + 0x30, 1, 0); /* weaponFindTargetBehind / Ahead */
    mem_w32(c, VEC + 0x20, 170); /* (his launch: upward, then onto the target) */
    mem_w32(c, VEC + 0x24, 0);
    mem_w32(c, VEC + 0x28, (mem_r32(c, rec + 0x710) + (back ? 0x800u : 0)) & 0xFFFu);
    int slot = (int16_t)guest_call7(GA(0x800D9D38u), mem_r32(c, obj + 0x118), mem_r32(c, VEC + 0x30), VEC + 0x20, VEC + 0x10, 5, 0, 0);
    if (slot < 0) return 0; /* (no room for another shot in the air: nothing used) */
    cone_side[h] ^= 1;
    mem_w8(c, rec + 0x9C + 9, 1); /* (state.weapon_fired, as every launch) */
    if (guest_call(GA(0x800D1C18u), 0, 0, 0, 0)) guest_call(GA(0x800D3570u), VEC + 0x10, 0xFFFFFFFFu, 0, 0); /* soundLocateForView */
    else guest_call(GA(0x800D3550u), VEC + 0x10, 0, 0, 0);                                                   /* soundLocateForView0 */
    uint32_t dist = guest_call(GA(0x800D3590u), 0, 0, 0, 0), pan = guest_call(GA(0x800D35A0u), 0, 0, 0, 0);
    guest_call7(GA(0x800D3398u), 11, dist, pan, 99, (uint32_t)slot + 1, 0, 0); /* soundPlayVariant: a homing missile's launch */
    return 1;
}

/* weaponTick (fixes.c vp_WeaponTick), a player's car: before the game's own step, and after it */
static struct { int used, napalm, ammo5, held, selected, mega_napalm, cooldown, mega_guns, side, guns, hold, dark_tooth, gun_x, gun_z; } was;
void super_tick_before(CPU *c, uint32_t rec)
{
    int h = (int16_t)mem_r16(c, rec);
    memset(&was, 0, sizeof was);
    if (h < 0 || h >= CARS_HUMANS_MAX) return;
    if (cone_wait[h] > 0) cone_wait[h]--;
    if (mem_r8(c, rec + 0x9C) || (int32_t)mem_r32(c, rec + 0x1F0) <= 0) { super_clear(h); return; } /* (a wreck keeps nothing) */
    if (!napalms[h] && !cones[h] && !shots[h]) { sel[h] = 0; return; }
    was.used = 1;
    uint32_t w = rec + REC_WEAP;
    int s = (int8_t)mem_r8(c, w + 0xD);
    /* what is chosen has run out: the other one here, else the game's */
    if (sel[h] == 1 && !napalms[h]) sel[h] = cones[h] && game_weapon(rec, -1, 1) < 0 ? 2 : 0;
    if (sel[h] == 2 && !cones[h]) sel[h] = napalms[h] && game_weapon(rec, -1, 1) < 0 ? 1 : 0;
    if (!sel[h] && (napalms[h] || cones[h]) && game_weapon(rec, -1, 1) < 0) sel[h] = napalms[h] ? 1 : 2;
    /* the weapon switch: the game's 8, then the napalm, then the cones, round (weaponHumanCycleInput does the rest) */
    int next = mem_r8(c, rec + REC_NEXT), prev = mem_r8(c, rec + REC_PREV);
    if (mem_r8(c, rec + REC_ARMED) && (next || prev) && (napalms[h] || cones[h])) {
        int to = -1; /* 0..7 a game weapon, 8 the napalm, 9 the cones */
        if (next) {
            if (!sel[h]) to = game_weapon(rec, s < 0 || s > 7 ? 8 : s, 1) >= 0 ? -1 : napalms[h] ? 8 : 9;
            else if (sel[h] == 1 && cones[h]) to = 9;
            else to = game_weapon(rec, -1, 1) >= 0 ? game_weapon(rec, -1, 1) : napalms[h] ? 8 : 9;
        } else {
            if (!sel[h]) to = game_weapon(rec, s < 0 || s > 7 ? 0 : s, -1) >= 0 ? -1 : cones[h] ? 9 : 8;
            else if (sel[h] == 2 && napalms[h]) to = 8;
            else to = game_weapon(rec, 8, -1) >= 0 ? game_weapon(rec, 8, -1) : cones[h] ? 9 : 8;
        }
        if (to >= 0) {
            sel[h] = (uint8_t)(to < 8 ? 0 : to - 7);
            if (to < 8) mem_w8(c, w + 0xD, (uint8_t)to);
            mem_w8(c, rec + REC_ARMED, 0);
            if (debug()) fprintf(stderr, "super: player %d chose %d\n", h + 1, to);
        }
        s = (int8_t)mem_r8(c, w + 0xD);
    }
    if (!mem_r8(c, rec + REC_FIRE)) cone_back[h] = 0;
    if (sel[h] == 1) {
        /* the game's own napalm fired with its mega switch on: its aim, its rear fire, its refusals */
        was.napalm = 1, was.selected = s, was.mega_napalm = mem_r8(c, w + 9);
        was.ammo5 = mem_r16(c, rec + REC_AMMO + 10), was.held = mem_r16(c, w + 0x22), was.cooldown = (int16_t)mem_r16(c, w + 0x26);
        mem_w8(c, w + 9, 1);
        mem_w8(c, w + 0xD, 5);
        mem_w16(c, rec + REC_AMMO + 10, (uint16_t)(was.ammo5 + 1));
    } else if (sel[h] == 2) {
        int fire = mem_r8(c, rec + REC_FIRE);
        static uint32_t locked = 1; /* (a Twister whose tornado runs fires nothing: portBalanceLocked) */
        if (locked == 1) locked = port_sym("portBalanceLocked");
        if (fire && !cone_wait[h] && !mem_r8(c, rec + 0xA9) && !(locked && guest_call(locked, rec, 1, 0, 0))) {
            if (mem_r8(c, w + 5)) cone_back[h] = 1, mem_w8(c, w + 5, 0);
            if (cone_fire(c, rec, h)) {
                cones[h]--, cone_wait[h] = CONE_GAP;
                if (debug()) fprintf(stderr, "super: player %d's cone%s, %d left\n", h + 1, cone_back[h] ? " behind" : "", cones[h]);
            }
        }
        was.hold = fire;
        mem_w8(c, rec + REC_FIRE, 0); /* (the game's selected weapon stays) */
    }
    if (shots[h] > 0) {
        was.guns = 1, was.mega_guns = mem_r8(c, w + 8), was.side = mem_r8(c, w + 7);
        mem_w8(c, w + 8, 1);
    }
}
/* A player's Dark Tooth: his gun button fires his cones (portCarDtPlayerGuns takes the request, by his type) and he has no
 * machine guns of his own. With super shots he fires those until they are used up, then his cones again: for the rest of
 * this step (the guns only; his swoop and energy attacks are done) the game sees an ordinary car, his guns' places
 * lower and closer in than his stats have them */
void super_guns_now(CPU *c, uint32_t rec)
{
    if (!was.guns || was.dark_tooth || mem_r32(c, rec + 0x90) != 0xF0) return;
    was.dark_tooth = 1;
    mem_w32(c, rec + 0x90, 0x80); /* (Spectre's: nothing of the guns' depends on it) */
    was.gun_x = mem_r16(c, rec + REC_GUN), was.gun_z = mem_r16(c, rec + REC_GUN + 4);
    mem_w16(c, rec + REC_GUN, (uint16_t)DT_GUN_X);
    mem_w16(c, rec + REC_GUN + 4, (uint16_t)DT_GUN_Z);
}
void super_tick_after(CPU *c, uint32_t rec)
{
    if (!was.used) return;
    if (was.dark_tooth) {
        mem_w32(c, rec + 0x90, 0xF0);
        mem_w16(c, rec + REC_GUN, (uint16_t)was.gun_x);
        mem_w16(c, rec + REC_GUN + 4, (uint16_t)was.gun_z);
    }
    int h = (int16_t)mem_r16(c, rec);
    uint32_t w = rec + REC_WEAP;
    if (was.napalm) {
        int fired = (int16_t)mem_r16(c, w + 0x26) > was.cooldown && (int16_t)mem_r16(c, w + 0x26) > 0;
        mem_w8(c, w + 9, (uint8_t)was.mega_napalm);
        mem_w8(c, w + 0xD, (uint8_t)was.selected);
        mem_w16(c, rec + REC_AMMO + 10, mem_r32(c, w) ? 1 : (uint16_t)was.ammo5); /* (infinite weapons: the game keeps each at 1) */
        mem_w16(c, w + 0x22, (uint16_t)was.held);
        if (fired) napalms[h]--;
        if (fired && debug()) fprintf(stderr, "super: player %d's napalm, %d left\n", h + 1, napalms[h]);
    }
    if (was.hold) mem_w8(c, rec + REC_READY, 0); /* (the last cone gone: nothing else until fire is let go) */
    if (was.guns) {
        mem_w8(c, w + 8, (uint8_t)was.mega_guns);
        if (mem_r8(c, w + 7) != was.side) { /* (fired) */
            for (uint32_t i = 0; i < BULLETS; i++) { /* its bullets, just made (where they started): red when drawn */
                uint32_t b = BULLET(i);
                if ((int32_t)mem_r32(c, b + 0x28) > 0 && mem_r8(c, b + 0x34) == 4 && mem_r32(c, b) == mem_r32(c, b + 0x0C) &&
                    mem_r32(c, b + 4) == mem_r32(c, b + 0x10) && mem_r32(c, b + 8) == mem_r32(c, b + 0x14))
                    red_bullet[i] = 1;
            }
            if (!--shots[h] && debug()) fprintf(stderr, "super: player %d's shots are used up\n", h + 1);
        }
    }
    was.used = 0;
}

/* Mega Guns' bullets drawn red (the user's 2026-12-21): the game draws a mega bullet (kind 4) as a white quad whose
 * colors streaksDraw works out from its life. Around it, each marked bullet's life is 31 for the draw only (no bullet
 * lives that long: its quad's colors come out as no other's), and those quads are colored red after. Drawing only:
 * the marks are made in the step and forgotten as a slot empties (a mark goes with its bullet, by its slot) */
uint8_t red_bullet[BULLETS];
void F_800D8230_orig(CPU *c);
void vp_StreaksDraw(CPU *c)
{
    uint32_t ctx = c->r[4];
    int32_t life[BULLETS];
    int any = 0;
    for (uint32_t i = 0; i < BULLETS; i++) {
        uint32_t b = BULLET(i);
        life[i] = (int32_t)mem_r32(c, b + 0x28);
        if (life[i] <= 0 || mem_r8(c, b + 0x34) != 4) red_bullet[i] = 0;
        if (red_bullet[i]) mem_w32(c, b + 0x28, 31), any = 1;
    }
    uint32_t from = mem_r32(c, ctx + 8);
    F_800D8230_orig(c);
    if (!any) return;
    uint32_t to = mem_r32(c, ctx + 8);
    for (uint32_t i = 0; i < BULLETS; i++) if (red_bullet[i]) mem_w32(c, BULLET(i) + 0x28, (uint32_t)life[i]);
    if (to <= from || to - from > 0x10000) return;
    for (uint32_t p = from; p + 24 <= to; p += 4) /* its quads: colors 254 254 254 at +4 and +12, 127 127 254 at +20 */
        if ((mem_r32(&M.cpu, p + 4) & 0xFFFFFF) == 0xFEFEFE && (mem_r32(&M.cpu, p + 12) & 0xFFFFFF) == 0xFEFEFE &&
            (mem_r32(&M.cpu, p + 20) & 0xFFFFFF) == 0xFE7F7F) {
            mem_w32(&M.cpu, p + 4, (mem_r32(&M.cpu, p + 4) & 0xFF000000u) | 0x2020FFu);   /* (r 255, g 32, b 32) */
            mem_w32(&M.cpu, p + 12, (mem_r32(&M.cpu, p + 12) & 0xFF000000u) | 0x2020FFu);
            mem_w32(&M.cpu, p + 20, (mem_r32(&M.cpu, p + 20) & 0xFF000000u) | 0x000090u); /* (its tail a darker red) */
        }
}

/* The pickups' looks: the special pickup's (decomp request 79: a card that faces the camera and a weapon pickup's hit box),
 * each with its own picture, red. In free high RAM, laid out as the drawing reads them (the primitive right after its mesh) */
#define LOOKS 0x80CA9000u /* 0x80 each: a group, its mesh, its one primitive, its centre */
#define HUD_ICON(slot) (RB_hudPlayerRecords + 0x240u + 0x14u * (uint32_t)(slot))
int hudstyle_feed_pic_at(int k, uint32_t *tpage, int uv[4]); /* hud_styles.c */
static uint32_t card_look(int k) /* k-th: SUPER_*, SUPER_COUNT the lightning; 0: none here (a level with no weapon pickup of the usual shape) */
{
    CPU *c = &M.cpu;
    static uint32_t at = 1;
    if (at == 1) at = port_sym("portPickupSpecial");
    if (!at || !mem_r32(c, at)) return 0;
    uint32_t g = LOOKS + 0x80u * (uint32_t)k, mesh = g + 0x20, prim = mesh + 0x2C, vert = prim + 0x24;
    for (uint32_t i = 0; i < 0x20; i += 4) mem_w32(c, g + i, mem_r32(c, at + 0x0C + i));
    for (uint32_t i = 0; i < 0x2C; i += 4) mem_w32(c, mesh + i, mem_r32(c, at + 0x2C + i));
    for (uint32_t i = 0; i < 0x24; i += 4) mem_w32(c, prim + i, mem_r32(c, at + 0x58 + i));
    for (uint32_t i = 0; i < 8; i += 4) mem_w32(c, vert + i, mem_r32(c, at + 0x7C + i));
    mem_w32(c, g + 0x18, mesh);
    mem_w32(c, mesh + 4, vert);
    mem_w32(c, mesh + 0x0C, prim);
    uint32_t tpage = 0, clut = 0;
    int uv[4] = {0};
    if (k == SUPER_NAPALM || k == SUPER_COUNT) { /* the HUD's napalm, its lightning */
        const uint32_t w = k == SUPER_NAPALM ? 5 : 7;
        uint32_t uvc = mem_r32(c, HUD_ICON(w) + 12), wh = mem_r32(c, HUD_ICON(w) + 16), md = RB_hudPlayerRecords + 0x240 + 0x14 * 10 + 12 * w;
        uint32_t e1 = mem_r32(c, md + 4);
        if ((e1 >> 24) != 0xE1) e1 = mem_r32(c, md + 8);
        tpage = e1 & 0x9FF, clut = uvc >> 16;
        uv[0] = (int)(uvc & 0xFF), uv[1] = (int)(uvc >> 8 & 0xFF), uv[2] = uv[0] + (int)(wh & 0xFFFF) - 1, uv[3] = uv[1] + (int)(wh >> 16) - 1;
    } else if (k == SUPER_GUNS && !hudstyle_feed_pic_at(0, &tpage, uv)) tpage = 0; /* the kill feed's machine gun */
    mem_w32(c, prim + 0x10, k == SUPER_COUNT ? 0x2C808080u : 0x2C2828FFu); /* (the super weapons red; the cones: the special's own picture) */
    if (tpage) {
        mem_w32(c, prim + 0x14, clut << 16 | (uint32_t)(uv[1] << 8 | uv[0]));
        mem_w32(c, prim + 0x18, tpage << 16 | (uint32_t)(uv[1] << 8 | uv[2]));
        mem_w32(c, prim + 0x1C, (uint32_t)(uv[3] << 8 | uv[0]));
        mem_w32(c, prim + 0x20, (uint32_t)(uv[3] << 8 | uv[2]));
    }
    return g;
}
/* With Gibbers's pictures (art/super_*.png, hud_styles.c): a weapon pickup's own look, copied from the one the special's
 * was made from (its group: the card, the blink of its name, the hit box), the card his pickup picture (as tall as the
 * weapon's card) and the blinking name his name picture (as many world units a texel as the weapon's name).
 * Drawing only: load state in high RAM no step writes, the same tree shape and hit box as a weapon pickup's. */
#define NAMED 0x80CA9400u /* to 0x80CA9A00 (0x200 each), free high RAM after set_pieces.c's EVENT_RAM */
int hudstyle_super_pic(int what, int part, uint32_t *tpage, int uv[4], int wh[2]); /* hud_styles.c */
enum { PIC_PICKUP = 2, PIC_NAME = 3 }; /* (hud_styles.c's SUP_PICKUP, SUP_NAME) */
static uint32_t named_at, named_end;
static int beam_pic(CPU *c, uint32_t q, int what, int part) /* a beam primitive (its words at q) from the picture */
{
    uint32_t tpage;
    int uv[4], wh[2];
    if (mem_r8(c, q) != 4 || mem_r8(c, q + 1) != 1 || mem_r8(c, q + 2) != 9) return 0; /* (an FT4 beam, as the weapons') */
    if (!hudstyle_super_pic(what, part, &tpage, uv, wh)) return 0;
    int u0 = 255, u1 = 0, v0 = 255, v1 = 0;
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t t = mem_r32(c, q + 0x14 + 4 * i);
        int u = (int)(t & 0xFF), v = (int)(t >> 8 & 0xFF);
        if (u < u0) u0 = u;
        if (u > u1) u1 = u;
        if (v < v0) v0 = v;
        if (v > v1) v1 = v;
    }
    uint32_t w1 = mem_r32(c, q + 4), w2 = mem_r32(c, q + 8);
    int hw = (int)(w1 >> 16), hl = (int)(w2 & 0xFFFF);
    if (u1 <= u0 || v1 <= v0 || hw <= 0 || hl <= 0) return 0;
    if (part == PIC_PICKUP) hw = hl * wh[0] / wh[1]; /* the card: as tall as the weapon's own, his picture's shape */
    else hw = hw * wh[0] / (u1 - u0 + 1), hl = hl * wh[1] / (v1 - v0 + 1); /* the name: the game's letters' size */
    mem_w32(c, q + 4, (uint32_t)hw << 16 | (w1 & 0xFFFF));
    mem_w32(c, q + 8, (w2 & 0xFFFF0000u) | (uint32_t)hl);
    mem_w32(c, q + 0x10, (mem_r32(c, q + 0x10) & 0xFF000000u) | 0x808080u); /* (its own colors) */
    mem_w32(c, q + 0x14, (uint32_t)(uv[1] << 8 | uv[0]));
    mem_w32(c, q + 0x18, tpage << 16 | (uint32_t)(uv[1] << 8 | uv[2]));
    mem_w32(c, q + 0x1C, (uint32_t)(uv[3] << 8 | uv[0]));
    mem_w32(c, q + 0x20, (uint32_t)(uv[3] << 8 | uv[2]));
    return 1;
}
static uint32_t named_clone(CPU *c, uint32_t n, int what, int part, int depth) /* n's tree, its meshes from the pictures */
{
    if (!n || depth > 4) return 0;
    int t = mem_r8(c, n);
    if (t == 8) return n; /* the hit box: shared */
    uint32_t nk = t == 1 ? mem_r8(c, n + 0x14) : t == 3 ? mem_r8(c, n + 0x0B) : 0;
    uint32_t size = t == 1 ? 0x18 + 4 * nk : t == 3 ? 0x20 + 4 * nk : t == 0 ? 44 : 0, kids = n + (t == 1 ? 0x18 : 0x20);
    if (!size || nk > 4 || named_at + size + 0x24 > named_end) return 0;
    if (t == 1 && !nk) return n; /* (the blink's empty frame) */
    uint32_t o = named_at;
    named_at += size;
    for (uint32_t i = 0; i < size; i += 4) mem_w32(c, o + i, mem_r32(c, n + i));
    for (uint32_t i = 0; i < nk; i++) {
        uint32_t k = named_clone(c, mem_r32(c, kids + 4 * i), what, t == 3 ? PIC_NAME : part, depth + 1);
        if (!k) return 0;
        mem_w32(c, o + (kids - n) + 4 * i, k);
    }
    if (t == 0) { /* one beam, copied, from the picture */
        uint32_t p = mem_r32(c, n + 0x0C);
        if (mem_r32(c, n + 0x10) != 1 || !p) return 0;
        uint32_t cp = named_at;
        named_at += 0x24;
        for (uint32_t i = 0; i < 0x24; i += 4) mem_w32(c, cp + i, mem_r32(c, p + i));
        if (!beam_pic(c, cp, what, part)) return 0;
        mem_w32(c, o + 0x0C, cp);
    }
    return o;
}
static uint32_t named_look(int k)
{
    CPU *c = &M.cpu;
    static uint32_t at = 1;
    if (at == 1) at = port_sym("portPickupSpecial");
    uint32_t donor = at && mem_r32(c, at) ? mem_r32(c, at + 8) : 0;
    if (!donor || mem_r8(c, donor) != 1) return 0;
    named_at = NAMED + 0x200u * (uint32_t)k, named_end = named_at + 0x200;
    return named_clone(c, donor, k, PIC_PICKUP, 0);
}
int super_looks(uint32_t out[SUPER_COUNT])
{
    for (int k = 0; k < SUPER_COUNT; k++) {
        out[k] = named_look(k);
        if (!out[k]) out[k] = card_look(k);
    }
    return out[0] != 0;
}
uint32_t lightning_look(void) { return card_look(SUPER_COUNT); } /* a mod arena with lightning and no model of its pickup */
