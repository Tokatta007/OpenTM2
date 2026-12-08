/* The controller's vibration and light bar (the user's 2026-12-05). TM2 had no vibration; each player's controller
 * shakes for what happens to their own car:
 *   - a hit: stronger and longer the more health it took (up to 0.4 s)
 *   - their car destroyed: both motors full for 0.6 s
 *   - a weapon fired (a pickup's or the special: its count went down): a short kick
 *   - the machine guns held: a light buzz while they fire
 *   - held by Mr. Slam's claw or caught in Twister's tornado: a steady shake while it lasts
 * at the player's strength (Controls > Vibration: off, 25 .. 100%). The light bar (a PlayStation controller's; SDL
 * leaves other controllers alone) shows the player's color (red, blue, green, yellow, as the split screen's), their
 * team's in a team game, the car's health (the HUD's colors: green, yellow, red, flashing below 13%), or nothing.
 *
 * Read only: each machine's own players' cars as they are drawn (the state after the frame), nothing written to the
 * game, so it changes nothing online. Nothing in the menus, while paused (the gameplay clock stopped), in a kill cam's
 * replay, a replay played back, or while spectating. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "controls/bindings.h"
#include "vplus.h"
#include "cars.h"

SDL_Gamepad *input_player_gamepad(int player); /* runtime/input.c: player 1-4's controller (0-3), NULL none */
int humans_of_slot(int L);                    /* vplus/humans.c: the human on this machine's slot L, -1 none */
int vp_watch_hud(int player);                 /* fixes.c: spectating */
int vp_team_of_human(int i);                  /* fixes.c: -1 teams off */
int feats_in_battle(void);                    /* profile/feat_hooks.c */
int replay_playing(void);                     /* vplus/replay.c */
uint64_t vp_gv(void);                         /* vplus/killcam.c: the gameplay clock */
extern int killcam_replaying;                 /* vplus/killcam.c */

enum { PADS = 4 };
typedef struct {
    float low, high;  /* the motors (0..1) */
    uint64_t until;   /* SDL ticks (ms) */
} Effect;
enum { FX_HIT, FX_WRECK, FX_FIRE, FX_GUNS, FX_HELD, FX_PREVIEW, FX_N };
static struct {
    SDL_Gamepad *pad;
    Effect fx[FX_N];
    int hp, ammo, alive, seen, gun_side;  /* the car last frame (seen: read since the battle began) */
    int rec;                    /* (its record: another car, the numbers read anew) */
    uint16_t low, high;         /* the motors last set */
    uint64_t sent;              /* when */
    uint32_t led;               /* the light last set (0xFF000000: none yet) */
} P[PADS];
static uint64_t last_gv;
static int log_only(void) /* tests: TM2PC_RUMBLE_LOG=1, the motors and lights logged, no controller touched */
{
    static int on = -1;
    if (on < 0) on = SDL_getenv("TM2PC_RUMBLE_LOG") != NULL;
    return on;
}

static void effect(int p, int k, float low, float high, int ms)
{
    uint64_t now = SDL_GetTicks();
    Effect *e = &P[p].fx[k];
    if (e->until > now && e->low + e->high > low + high) return; /* (a stronger one still on) */
    e->low = low;
    e->high = high;
    e->until = now + (uint64_t)ms;
}
void rumble_preview(int player) /* Controls > Vibration changed: a short pulse at the new strength */
{
    if (player >= 0 && player < PADS) effect(player, FX_PREVIEW, 0.6f, 0.6f, 250);
}
static void motors(int p, SDL_Gamepad *g)
{
    static const float scale[5] = {0, 0.25f, 0.5f, 0.75f, 1};
    uint64_t now = SDL_GetTicks();
    float low = 0, high = 0;
    for (int k = 0; k < FX_N; k++)
        if (P[p].fx[k].until > now) {
            if (P[p].fx[k].low > low) low = P[p].fx[k].low;
            if (P[p].fx[k].high > high) high = P[p].fx[k].high;
        }
    float s = scale[bind_rumble(p) % 5];
    uint16_t l = (uint16_t)(low * s * 65535), h = (uint16_t)(high * s * 65535);
    /* (each call runs 120 ms: renewed while an effect lasts, so a stopped game, or a lost window, stops the motors) */
    if (l == P[p].low && h == P[p].high && (!l && !h ? 1 : now - P[p].sent < 60)) return;
    if (log_only()) {
        if (l != P[p].low || h != P[p].high)
            fprintf(stderr, "rumble: player %d motors %u %u at VBlank %llu\n", p + 1, l, h, (unsigned long long)M.vblanks);
    } else SDL_RumbleGamepad(g, l, h, l || h ? 120 : 0);
    P[p].low = l;
    P[p].high = h;
    P[p].sent = now;
}
static uint32_t rgb(int r, int g, int b) { return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b; }
void rumble_light_again(int player) /* (runtime/input.c: the light set as the controller was given out) sent anew */
{
    if (player >= 0 && player < PADS) P[player].led = 0xFF000000u;
}
static void light(int p, SDL_Gamepad *g, uint32_t c)
{
    if (P[p].led == c) return;
    P[p].led = c;
    if (log_only()) fprintf(stderr, "rumble: player %d light %06X at VBlank %llu\n", p + 1, c, (unsigned long long)M.vblanks);
    else SDL_SetGamepadLED(g, (Uint8)(c >> 16), (Uint8)(c >> 8), (Uint8)c);
}

void rumble_vblank(void)
{
    static const uint32_t player_rgb[4] = {0xFF0000, 0x0000FF, 0x00FF00, 0xFFC800}; /* (input.c's mark_players) */
    static const uint32_t team_rgb[4] = {0xE41824, 0x326EEB, 0x32BE46, 0xF5DC28};       /* (fixes.c's team colors) */
    uint64_t gv = vp_gv();
    static int still; /* (VBlanks the gameplay clock has not moved: 3 or more, paused) */
    int running = gv != last_gv;
    still = running ? 0 : still + 1;
    last_gv = gv;
    int battle = feats_in_battle() && !killcam_replaying && !replay_playing();
    int humans = (int)mem_r32(&M.cpu, GA(0x80181014u));
    for (int p = 0; p < PADS; p++) {
        SDL_Gamepad *g = log_only() ? (p < 2 ? (SDL_Gamepad *)&P[p] : NULL) : input_player_gamepad(p);
        if (g != P[p].pad) { /* (another controller: its motors and light set anew) */
            P[p].pad = g;
            P[p].low = P[p].high = 0;
            P[p].led = 0xFF000000u;
        }
        if (!g) continue;
        int h = battle ? humans_of_slot(p) : -1;
        if (h >= humans || vp_watch_hud(p)) h = -1;
        uint32_t rec = h >= 0 ? HUMAN_REC(h) : 0;
        int hp = 0, max_hp = 0;
        if (rec) {
            hp = (int32_t)mem_r32(&M.cpu, rec + 0x1F0);
            max_hp = (int16_t)mem_r16(&M.cpu, rec + 0x186);
            int ammo = 0;
            for (int i = 0; i < 10; i++) {
                int n = (int16_t)mem_r16(&M.cpu, rec + 0x7D6 + 2u * (uint32_t)i);
                if (n > 0 && n < 1000) ammo += n;
            }
            int alive = hp > 0 && !mem_r8(&M.cpu, rec + 0x9C);
            if (P[p].seen && P[p].rec == (int)rec && running) {
                if (P[p].alive && !alive) effect(p, FX_WRECK, 1, 1, 600);
                else if (alive && P[p].alive && hp < P[p].hp) {
                    int d = P[p].hp - hp; /* (health points: a machine gun bullet 1-2, a power missile 25) */
                    float k = 0.3f + d / 30.0f;
                    if (k > 1) k = 1;
                    effect(p, FX_HIT, k, k * 0.8f, 100 + 12 * (d > 25 ? 25 : d));
                }
                if (alive && ammo < P[p].ammo) effect(p, FX_FIRE, 0.45f, 0.6f, 110);
                if (alive && mem_r8(&M.cpu, rec + 0x7CF) != P[p].gun_side) effect(p, FX_GUNS, 0, 0.22f, 90); /* (a shot: the
                                                                       * guns' muzzle side, weapons.gun_side, alternates) */
                if (alive && (mem_r8(&M.cpu, rec + 0xB9) || mem_r8(&M.cpu, rec + 0xB2))) effect(p, FX_HELD, 0.5f, 0.3f, 80);
            }
            P[p].seen = 1;
            P[p].rec = (int)rec;
            P[p].hp = hp;
            P[p].ammo = ammo;
            P[p].alive = alive;
            P[p].gun_side = mem_r8(&M.cpu, rec + 0x7CF);
        } else {
            P[p].seen = 0;
        }
        if (still >= 3 && P[p].fx[FX_PREVIEW].until <= SDL_GetTicks()) /* (paused: still) */
            for (int k = 0; k < FX_N; k++) P[p].fx[k].until = 0;
        motors(p, g);
        /* the light bar */
        int mode = bind_light_bar(p);
        uint32_t c = player_rgb[p];
        int team = h >= 0 ? vp_team_of_human(h) : -1;
        if (team >= 0 && team < 4) c = team_rgb[team];
        if (mode == 1 && rec && max_hp > 0) { /* the health, as the HUD's bar: >= 41% green, >= 13% yellow, else red, flashing */
            int pct = max_hp > 0 ? hp * 100 / max_hp : 0;
            if (pct <= 0) c = 0;
            else if (pct >= 41) c = rgb(0, 200, 30);
            else if (pct >= 13) c = rgb(230, 200, 0);
            else c = (SDL_GetTicks() / 200) & 1 ? rgb(255, 0, 0) : rgb(40, 0, 0);
        }
        if (mode == 2) c = 0;
        light(p, g, c);
    }
}
