/* Marks in the 3D world over each player's view (Customize HUD: enemy markers, lock-on reticle; King of the
 * Hill's hill): where a place in the world is on a view, from the view's camera as the game has it for the
 * frame, and which car a player's missiles would home on. The drawing: vplus/hud_styles.c (hudstyle_marks).
 *
 * The camera (viewProc's, view_system.c): the eye viewEyePositions[view] (the negated eye: a place plus it is
 * the place from the eye) and the rotation viewMatrices[view] (4.12); the projection's scales and the view's
 * size from its row of viewModeTable (viewModes[view]: x +0x08, y +0x0C, w +0x18, h +0x1C), its centre the
 * middle (viewGetCentre). As the game's own effects project their sprites (car_damage_human.c). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "cars.h" /* HUMAN_REC */
#include "world_marks.h"

#define WM_RAM 0x80CA0000u /* free high RAM (0x80CA0000..0x80CEFFFF unused): a word, then the marks' packets (hud_styles.c) */

static double gte_ofs[4][3]; /* each view's screen offset x, y and H as its world was drawn (0: not yet) */
void wm_capture_gte(int view)
{
    if (view < 0 || view > 3) return;
    gte_ofs[view][0] = (int32_t)M.cpu.gte_ctrl[24] / 65536.0;
    gte_ofs[view][1] = (int32_t)M.cpu.gte_ctrl[25] / 65536.0;
    gte_ofs[view][2] = (uint16_t)M.cpu.gte_ctrl[26];
}
int wm_view(int view, WmView *v)
{
    if (view < 0 || view > 3) return 0;
    int mode = (int32_t)mem_r32(&M.cpu, RB_viewModes + 4u * (uint32_t)view);
    if (mode < 0 || mode > 15) return 0;
    uint32_t row = RB_viewModeTable + 0x60u * (uint32_t)mode, mat = RB_viewMatrices + 32u * (uint32_t)view;
    v->hx = (int32_t)mem_r32(&M.cpu, row + 0x08);
    v->hy = (int32_t)mem_r32(&M.cpu, row + 0x0C);
    v->cx = (int32_t)mem_r32(&M.cpu, row + 0x18) / 2;
    v->cy = (int32_t)mem_r32(&M.cpu, row + 0x1C) / 2;
    for (int i = 0; i < 3; i++) {
        v->eye[i] = (int32_t)mem_r32(&M.cpu, RB_viewEyePositions + 12u * (uint32_t)view + 4u * (uint32_t)i);
        for (int j = 0; j < 3; j++) v->m[i][j] = (int16_t)mem_r16(&M.cpu, mat + 2u * (uint32_t)(i * 3 + j)) / 4096.0;
    }
    if (gte_ofs[view][2] > 0) { /* (the GTE's own: its centre where the view's camera has it, not always the middle) */
        v->cx = gte_ofs[view][0];
        v->cy = gte_ofs[view][1];
    }
    return v->hx > 0 && v->hy > 0;
}

int wm_project(const WmView *v, double x, double y, double z, double *sx, double *sy, double *depth)
{
    double p[3] = {x + v->eye[0], y + v->eye[1], z + v->eye[2]}, o[3];
    for (int i = 0; i < 3; i++) o[i] = v->m[i][0] * p[0] + v->m[i][1] * p[1] + v->m[i][2] * p[2];
    *depth = o[2];
    if (o[2] < 16) return 0;
    *sx = v->cx + o[0] * v->hx / o[2];
    *sy = v->cy + o[1] * v->hy / o[2];
    return 1;
}

/* The lock: weaponFindTargetAhead (80109F94; a query, it only writes the target), as a missile fired now would
 * choose its target: the nearest car in the cone ahead, within 8000 units. Only while the chosen weapon is one
 * that homes (the special, fire or homing missiles: HUD slots 0-2) and has a shot left. */
int wm_lock_slot(int player)
{
    if (player < 0 || player > 3 || humans_view_human(player) >= (int)mem_r32(&M.cpu, GA(0x80181014u))) return -1;
    uint32_t rec = VIEW_REC(player);
    if (mem_r8(&M.cpu, rec + 0x9C)) return -1; /* (destroyed) */
    int sel = (int8_t)mem_r8(&M.cpu, rec + 0x7D5);
    if (sel < 0 || sel > 2 || (int16_t)mem_r16(&M.cpu, rec + 0x7D6 + 2u * (uint32_t)sel) <= 0) return -1;
    int mod_specials_no_lock(uint32_t rec); /* vplus/mod_specials.c (Crimson Fury's laser, Darkside's ram: the user's 2026-12-18) */
    if (!sel && mod_specials_no_lock(rec)) return -1;
    const uint32_t out = WM_RAM; /* (its answer) */
    mem_w32(&M.cpu, out, 0);
    guest_call(GA(0x80109F94u), (uint32_t)humans_view_human(player), out, 1, 0); /* (its owner: the view's human; online a
                                                                                 * joiner's view 0 is not human 0) */
    uint32_t at = mem_r32(&M.cpu, out);
    if (!at) return -1;
    double tx = (int32_t)mem_r32(&M.cpu, at), ty = (int32_t)mem_r32(&M.cpu, at + 4);
    WmCar cars[24];
    int n = vp_mark_cars(cars, 24), best = -1;
    double best_d = 400.0 * 400.0; /* (the target's object and its car's motion block: the same place, near enough) */
    for (int i = 0; i < n; i++) {
        if (cars[i].human == humans_view_human(player)) continue;
        double d = (cars[i].x - tx) * (cars[i].x - tx) + (cars[i].y - ty) * (cars[i].y - ty);
        if (d < best_d) { best_d = d; best = cars[i].slot; }
    }
    return best;
}

/* Where the cars were drawn: each view's world is drawn (renderScene) before the cars' step and its HUD after it,
 * so the marks take the cars' places as they were when the view was drawn (four.c's renderScene wrap: per view;
 * a redraw between steps, vplus/interp.c: the blended places) */
#define WM_SLOTS 64
static double drawn_pos[4][WM_SLOTS][3];
static uint64_t drawn_at[4][WM_SLOTS];
static uint64_t drawn_gen[4];
void wm_capture(int view)
{
    if (view < 0 || view > 3) return;
    WmCar cars[24];
    int n = vp_mark_cars(cars, 24);
    drawn_gen[view]++;
    for (int i = 0; i < n; i++)
        if (cars[i].slot >= 0 && cars[i].slot < WM_SLOTS) {
            drawn_pos[view][cars[i].slot][0] = cars[i].x;
            drawn_pos[view][cars[i].slot][1] = cars[i].y;
            drawn_pos[view][cars[i].slot][2] = cars[i].z;
            drawn_at[view][cars[i].slot] = drawn_gen[view];
        }
}
void wm_drawn_place(int view, WmCar *car) /* the car's place as the view was drawn (if it was there then) */
{
    if (view < 0 || view > 3 || car->slot < 0 || car->slot >= WM_SLOTS || drawn_at[view][car->slot] != drawn_gen[view]) return;
    car->x = drawn_pos[view][car->slot][0];
    car->y = drawn_pos[view][car->slot][1];
    car->z = drawn_pos[view][car->slot][2];
}

/* Who hit whom lately (feat_hooks.c's damage hook): a car's name and health over it show for a while after this
 * view's player hit it (hud_styles.c), as Black's and TM2012's. This machine's drawing only: not game state. */
uint64_t vp_gv(void); /* fixes.c */
static uint64_t hit_gv[WM_SLOTS][WM_SLOTS];
static uint64_t fight_gv[WM_SLOTS]; /* (a car's last hit, given or taken: the music's mood, below) */
void wm_note_hit(int attacker, int victim)
{
    if (attacker < 0 || attacker >= WM_SLOTS || victim < 0 || victim >= WM_SLOTS || attacker == victim) return;
    hit_gv[attacker][victim] = vp_gv() + 1; /* (0: never) */
    fight_gv[attacker] = fight_gv[victim] = vp_gv() + 1;
}
int wm_hit_lately(int attacker, int victim, uint64_t window)
{
    if (attacker < 0 || attacker >= WM_SLOTS || victim < 0 || victim >= WM_SLOTS || !hit_gv[attacker][victim]) return 0;
    uint64_t at = hit_gv[attacker][victim] - 1, now = vp_gv();
    return now >= at && now - at < window;
}
void wm_hits_clear(void) { memset(hit_gv, 0, sizeof hit_gv); memset(fight_gv, 0, sizeof fight_gv); }

/* A mod arena's music parts (cd_audio.c, the Level Editor's request 40): the moment's mood each VBlank of a battle, from
 * this machine's players (split screen: any of them): fights while one hit or was hit in the last 12 seconds, driving
 * while one has moved in the last 10, else quiet. Unhurried (the user's 2026-12-28): a song once changed to stays a
 * while, the fights' 20 seconds, the others 15 (a fight comes at once, but not within 10 seconds of the last change). This
 * machine's hearing only: not game state */
void cd_audio_music_mood(int mood); /* runtime/cd_audio.c */
int feats_in_battle(void);          /* profile/feat_hooks.c */
int four_views(void);               /* four.c */
int humans_view_human(int view);    /* humans.c */
void wm_music_tick(void)
{
    if (!feats_in_battle()) return;
    static uint64_t last, moved[4], since, held, fought[4]; /* (held: how long the song stays from since) */
    static double px[4], py[4];
    static int mood = 1, have[4];
    const uint64_t now = vp_gv(), S = 60; /* (gameplay VBlanks: a pause stops them) */
    if (now == last) return;
    if (now < last) { /* (a new round: nothing held; a kill cam's replay: its song stays) */
        memset(have, 0, sizeof have), memset(moved, 0, sizeof moved), memset(fought, 0, sizeof fought), since = now;
        if (now < 2 * S) mood = 1, held = 0;
        else held = 20 * S;
    }
    last = now;
    int views = four_views() ? four_views() : mem_r32(&M.cpu, GA(0x801809E4u)) ? 2 : 1, fight = 0, moving = 0;
    WmCar cars[24];
    int n = vp_mark_cars(cars, 24);
    for (int v = 0; v < views && v < 4; v++) {
        int h = humans_view_human(v), i = 0;
        if (fought[v] && now - (fought[v] - 1) < 12 * S) fight = 1; /* (kept by the view: wrecked in the fight, it goes on) */
        while (i < n && cars[i].human != h) i++;
        if (i == n) continue; /* (wrecked: as it was) */
        const int slot = cars[i].slot;
        if (slot >= 0 && slot < WM_SLOTS && fight_gv[slot] > fought[v]) fought[v] = fight_gv[slot];
        if (now % 30 == 0) { /* (twice a second: 150 units in half a second, a crawl, is moving) */
            double dx = cars[i].x - px[v], dy = cars[i].y - py[v];
            if (have[v] && dx * dx + dy * dy > 150.0 * 150.0) moved[v] = now + 1;
            px[v] = cars[i].x, py[v] = cars[i].y, have[v] = 1;
        }
        if (moved[v] && now - (moved[v] - 1) < 10 * S) moving = 1;
    }
    int want = fight ? 0 : moving ? 1 : 2;
    if (want != mood && now - since >= (want == 0 && held > 10 * S ? 10 * S : held)) {
        static int dbg = -1;
        if (dbg < 0) dbg = getenv("TM2PC_MUSIC_DEBUG") != NULL;
        if (dbg) fprintf(stderr, "music mood: %s at VBlank %llu\n", want == 0 ? "a fight" : want == 1 ? "driving" : "quiet",
                         (unsigned long long)M.vblanks);
        mood = want, since = now, held = (want == 0 ? 20 : 15) * S;
    }
    cd_audio_music_mood(mood);
}

#define DMG_N 64
static WmDamage dmg[DMG_N];
static int dmg_next;
void wm_note_damage(int attacker, int victim, int attack, int amount)
{
    extern int killcam_replaying, rbs_resimulating; /* (a replay, steps run again: shown once already) */
    if (killcam_replaying || rbs_resimulating || amount <= 0 || attacker < 0 || attacker == victim) return;
    int h = vp_slot_human(attacker), lane = 0;
    if (h < 0) return;
    for (int i = 0; i < DMG_N; i++)
        if (dmg[i].amount && dmg[i].victim == victim && dmg[i].human == h && M.vblanks - dmg[i].at < 24) lane++;
    WmDamage d = {victim, amount, attack, h, M.vblanks, lane % 5};
    dmg[dmg_next] = d;
    dmg_next = (dmg_next + 1) % DMG_N;
}
int wm_damage_list(const WmDamage **out) { *out = dmg; return DMG_N; }
