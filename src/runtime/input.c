/* Live controller input: keyboard and gamepads through SDL3 (the SDL that
 * PSY-Z links), presented to the game as PS1 digital pads.
 *
 * Gamepads (any SDL gamepad, including DualShock 4 / DualSense): the face
 * buttons, shoulders, triggers, D-pad, Start and Back/Share map to the same
 * PS1 buttons by position; the left stick also works as the D-pad. Every
 * connected gamepad is opened; two of them are players 1 and 2. Which ones
 * is chosen on the Controls page (by name, kept in tm2pc.ini: [controls]
 * player1_controller / player2_controller); "auto" takes the gamepads in the
 * order they were found. Each player's pad shows its
 * player number (DualSense player LEDs) and a light bar color: red for
 * player 1, blue for player 2 (green and yellow are kept for 3 and 4).
 *
 * Keyboard: the driving keys belong to actions (controls/bindings.c, chosen
 * on the Controls page, for either player): a key presses whatever PS1
 * button that action has. Fixed keys for the menus: the arrow keys (D-pad),
 * Enter (Start), Backspace (Select), X (Cross), C (Circle), Z (Square). */
#include <SDL3/SDL.h>
#include <string.h>
#include "runtime.h"
#include "controls/bindings.h"

/* PS1 pad bits (raw halfword, set = pressed here; inverted when stored) */
enum {
    PSX_SELECT = 1 << 0, PSX_L3 = 1 << 1, PSX_R3 = 1 << 2, PSX_START = 1 << 3,
    PSX_UP = 1 << 4, PSX_RIGHT = 1 << 5, PSX_DOWN = 1 << 6, PSX_LEFT = 1 << 7,
    PSX_L2 = 1 << 8, PSX_R2 = 1 << 9, PSX_L1 = 1 << 10, PSX_R1 = 1 << 11,
    PSX_TRIANGLE = 1 << 12, PSX_CIRCLE = 1 << 13, PSX_CROSS = 1 << 14, PSX_SQUARE = 1 << 15,
};

/* the game's button numbers (bindings.h) as PS1 pad bits */
static const uint16_t button_bits[BIND_BUTTONS_ALL + 1] = {
    0, PSX_SELECT, PSX_START, PSX_L1, PSX_L2, PSX_UP, PSX_DOWN, PSX_LEFT, PSX_RIGHT,
    PSX_R1, PSX_R2, PSX_TRIANGLE, PSX_CROSS, PSX_SQUARE, PSX_CIRCLE, PSX_L3, PSX_R3,
    0, 0, 0, 0, /* (the right stick's directions, BIND_STICK..: no PS1 bit, stick_held) */
    0, 0, 0, 0, /* (the left stick's, BIND_LSTICK..: the same) */
    0, 0, /* (the touchpad, the PS button: no PS1 bit) */
};

static const struct { SDL_Scancode key; uint16_t bits; } menu_keys[] = {
    {SDL_SCANCODE_UP, PSX_UP},           {SDL_SCANCODE_DOWN, PSX_DOWN},
    {SDL_SCANCODE_LEFT, PSX_LEFT},       {SDL_SCANCODE_RIGHT, PSX_RIGHT},
    {SDL_SCANCODE_RETURN, PSX_START},    {SDL_SCANCODE_BACKSPACE, PSX_SELECT},
    {SDL_SCANCODE_X, PSX_CROSS},         {SDL_SCANCODE_C, PSX_CIRCLE},
    {SDL_SCANCODE_Z, PSX_SQUARE},
};

/* the menus' keys held, as player 1's buttons in the game. In a battle not a key bound in Controls: it does what it is
 * bound to alone (the arrows on the weapons also drove, NakedSwoleRat's; Z, X, C also accelerated, turned, braked,
 * Joodeh's), nor X and C at all (the tight turn's and the brake's keys by default: with another key, theirs no more) */
int feats_in_battle(void); /* profile/feat_hooks.c: a match is running */
static uint16_t menu_key_bits(const bool *keys)
{
    uint16_t bits = 0;
    int battle = feats_in_battle();
    for (unsigned i = 0; keys && i < sizeof menu_keys / sizeof menu_keys[0]; i++) {
        SDL_Scancode k = menu_keys[i].key;
        if (keys[k] && !(battle && (k == SDL_SCANCODE_X || k == SDL_SCANCODE_C || bind_key_used(k)))) bits |= menu_keys[i].bits;
    }
    return bits;
}

#define STICK_DEADZONE 12000
#define STEER_DEADZONE 6554 /* a stick's left / right in a battle: 20%, the PC version's joystick (the user's 2026-12-27);
                             * menus and up / down keep STICK_DEADZONE */
#define TRIGGER_THRESHOLD 8000
#define MAX_PADS 8

static SDL_Gamepad *all[MAX_PADS];  /* every connected gamepad */
static int all_count;
#define PLAYERS 4
static SDL_Gamepad *pads[PLAYERS];  /* players 1-4 (among all) */
static char wanted[PLAYERS][128];   /* "" (auto), "none" or a gamepad's name */
static int pad_taken(SDL_Gamepad *g, int except) /* another player has it */
{
    for (int q = 0; q < PLAYERS; q++)
        if (q != except && pads[q] == g) return 1;
    return 0;
}
/* Controllers per player (Boxes's arcade cabinet, the user's 2026-12-27): 2 to 4 controllers drive one player, as one
 * big controller. A player's main controller is pads[p]; the others, extras[p], have buttons of their own in the
 * bindings (bind ids 27-104, controls/bindings.h: "2: CROSS"), none bound at first: Controls binds any action, energy
 * attack, Start or Select to a press on any of them (the user's 2026-12-27: one list). In the menus they move as the
 * main one. In order by default (2: controllers 1 + 2 player one, 3 + 4 player two); the Connected list gives a
 * controller (by its device path) to a player */
#define EXTRAS 3
static int per_player = 1;
static SDL_Gamepad *extras[PLAYERS][EXTRAS];
static struct { char path[256]; int player; } owners[MAX_PADS];
static int owner_n;
static int owner_of(SDL_Gamepad *g) /* the player the Connected list gave it, -1 none */
{
    const char *path = g ? SDL_GetGamepadPath(g) : NULL;
    for (int i = 0; path && i < owner_n; i++)
        if (!strcmp(owners[i].path, path)) return owners[i].player;
    return -1;
}
static int pad_used(SDL_Gamepad *g) /* a main or an extra of anyone */
{
    for (int q = 0; q < PLAYERS; q++) {
        if (pads[q] == g) return 1;
        for (int k = 0; k < EXTRAS; k++) if (extras[q][k] == g) return 1;
    }
    return 0;
}
/* The touchscreen (Android; Boxes's test, the user's 2026-12-28): its controls are a controller of their own, a virtual
 * gamepad named "Touchscreen": listed in Controllers, given to any player, bound in Controls, its D-pad and its sticks
 * apart (Easy Energy Attacks; before, they were added to player 1's buttons, and the D-pad always steered).
 * - Player 1 on Auto plays with whichever was used last, the touchscreen or their controller; that controller stays theirs
 *   meanwhile (touch_partner), and no Auto player but the first ever gets the touchscreen.
 * - It works the menus whoever has it, and with no controller connected it is player 1's whatever was chosen: turning it
 *   off in Controllers can't lock anyone out. */
#define TOUCH_NAME "Touchscreen"
static SDL_Gamepad *touch_pad;     /* (among all) */
static SDL_Gamepad *touch_partner; /* the controller player 1 had before the touchscreen */
static SDL_Gamepad *partner(void)
{
    if (!touch_pad || pads[0] != touch_pad || wanted[0][0] || per_player > 1) return NULL;
    for (int i = 0; i < all_count; i++) if (all[i] == touch_partner && !pad_taken(all[i], 0)) return all[i];
    for (int i = 0; i < all_count; i++) if (all[i] != touch_pad && !pad_taken(all[i], 0)) return all[i];
    return NULL;
}
static SDL_Gamepad *auto_pick(int p) /* an auto player's main controller */
{
    SDL_Gamepad *kept = p ? partner() : NULL;
    if (per_player <= 1) {
        for (int i = 0; i < all_count; i++) if (!pad_taken(all[i], p) && all[i] != touch_pad && all[i] != kept) return all[i];
        return p == 0 && !pad_taken(touch_pad, 0) ? touch_pad : NULL;
    }
    for (int i = 0; i < all_count; i++) if (!pad_taken(all[i], p) && owner_of(all[i]) == p) return all[i];
    for (int i = p * per_player; i < all_count; i++) if (!pad_taken(all[i], p) && owner_of(all[i]) < 0 && all[i] != touch_pad) return all[i];
    return p == 0 && !pad_taken(touch_pad, 0) ? touch_pad : NULL;
}
static void assign_extras(void)
{
    memset(extras, 0, sizeof extras);
    if (per_player <= 1) return;
    for (int p = 0; p < PLAYERS; p++) {
        if (!pads[p]) continue;
        int k = 0, from = 0;
        for (int i = 0; i < all_count; i++) if (all[i] == pads[p]) from = i;
        for (int pass = 0; pass < 2; pass++) /* the Connected list's first, then the next ones in its group, in order */
            for (int i = pass ? from + 1 : 0; i < all_count && k < per_player - 1; i++) {
                int o = owner_of(all[i]);
                if (pass && i >= (from / per_player + 1) * per_player && owner_of(pads[p]) < 0) break;
                if (pad_used(all[i]) || (pass ? o >= 0 || all[i] == touch_pad : o != p)) continue;
                extras[p][k++] = all[i];
            }
    }
}
static uint16_t gamepad_bits_ex(SDL_Gamepad *g, int stick_dpad);
static uint16_t extras_menu_bits(int p) /* (the menus only) a player's other controllers, as the main one */
{
    uint16_t out = 0;
    for (int k = 0; p >= 0 && p < PLAYERS && k < EXTRAS; k++) out |= extras[p][k] ? gamepad_bits_ex(extras[p][k], 1) : 0;
    return out;
}
/* the controller a bind id is on (the main one, or an extra's: ids 27-104), and the id as that controller's 1-26 */
static SDL_Gamepad *id_pad(int p, int b)
{
    int k = bind_id_pad(b);
    if (p < 0 || p >= PLAYERS || b <= 0 || b > BIND_IDS) return NULL;
    return k == 0 ? pads[p] : extras[p][k - 1];
}

static void mark_players(void)
{
    static const Uint8 color[4][3] = {{255, 0, 0}, {0, 0, 255}, {0, 255, 0}, {255, 200, 0}};
    /* the player lights: only a number that changes is sent (this runs each second, open_gamepads). A Switch controller
     * answers each one, and SDL waits for it (30 ms, up to 100 a try): sent off and on again every second, the game stood
     * still 120 ms a second and the lights blinked (DerpSchnitzel's report) */
    for (int i = 0; i < all_count; i++)
        if (!pad_used(all[i]) && SDL_GetGamepadPlayerIndex(all[i]) >= 0) SDL_SetGamepadPlayerIndex(all[i], -1);
    /* the light bar: as a controller becomes a player's only. Each second (open_gamepads) put the player's color back over
     * the health's, which vplus/rumble.c sends once as it changes (Joodeh's DualShock 4, its light always the player's) */
    void rumble_light_again(int player); /* vplus/rumble.c */
    static SDL_JoystickID lit[PLAYERS];
    for (int p = 0; p < PLAYERS; p++) {
        SDL_JoystickID id = pads[p] ? SDL_GetGamepadID(pads[p]) : 0;
        if (pads[p] && SDL_GetGamepadPlayerIndex(pads[p]) != p) SDL_SetGamepadPlayerIndex(pads[p], p);
        for (int k = 0; k < EXTRAS; k++)
            if (extras[p][k] && SDL_GetGamepadPlayerIndex(extras[p][k]) != p) SDL_SetGamepadPlayerIndex(extras[p][k], p);
        if (id && id != lit[p]) {
            int off = bind_light_bar(p) == 2;
            SDL_SetGamepadLED(pads[p], off ? 0 : color[p][0], off ? 0 : color[p][1], off ? 0 : color[p][2]);
            rumble_light_again(p);
        }
        lit[p] = id;
    }
    M.pad_connected[1] = pads[1] != 0 || bind_player_has_keys(1);
}

SDL_Gamepad *input_player_gamepad(int player) /* (vplus/rumble.c: the vibration and the light bar) */
{
    return player >= 0 && player < PLAYERS ? pads[player] : NULL;
}

static int is_open(SDL_Gamepad *g)
{
    for (int i = 0; i < all_count; i++)
        if (all[i] == g) return 1;
    return 0;
}

/* Players' gamepads from their choices: a named one if it is connected,
 * otherwise (auto) the first one not taken. */
static void assign(void)
{
    SDL_Gamepad *before[PLAYERS];
    for (int p = 0; p < PLAYERS; p++) before[p] = pads[p];
    for (int p = 0; p < PLAYERS; p++) {
        if (pads[p] && !is_open(pads[p])) pads[p] = NULL;
        if (!strcmp(wanted[p], "none")) pads[p] = NULL;
        else if (wanted[p][0] && (!pads[p] || strcmp(SDL_GetGamepadName(pads[p]), wanted[p]))) {
            pads[p] = NULL;
            for (int i = 0; i < all_count && !pads[p]; i++)
                if (!pad_taken(all[i], p) && !strcmp(SDL_GetGamepadName(all[i]), wanted[p]))
                    pads[p] = all[i];
        }
    }
    for (int p = 0; p < PLAYERS; p++)
        if (!pads[p] && !wanted[p][0]) pads[p] = auto_pick(p);
    if (!pads[0] && touch_pad && all_count == 1 && !pad_taken(touch_pad, 0)) pads[0] = touch_pad; /* (no other way to play) */
    SDL_Gamepad *extras_before[PLAYERS][EXTRAS];
    memcpy(extras_before, extras, sizeof extras);
    assign_extras();
    for (int p = 0; p < PLAYERS; p++) {
        if (pads[p] != before[p])
            fprintf(stderr, "player %d: %s\n", p + 1, pads[p] ? SDL_GetGamepadName(pads[p]) : "no controller");
        for (int k = 0; k < EXTRAS; k++)
            if (extras[p][k] != extras_before[p][k] && extras[p][k])
                fprintf(stderr, "player %d: also %s (controller %d of %d)\n", p + 1, SDL_GetGamepadName(extras[p][k]), k + 2, per_player);
    }
    mark_players();
}

/* Joysticks with no known layout, open and not used until one of their buttons is pressed: a gaming keyboard or mouse may
 * list a "joystick" of its own (a Razer keyboard's, here), which must not become a player's controller */
enum { STICKS_MAX = 8, STICK_BUTTONS = 32 };
static struct { SDL_JoystickID id; SDL_Joystick *j; uint32_t up; } sticks[STICKS_MAX]; /* up: the buttons seen up since it was opened */
static int stick_n;
static int stick_wait(SDL_JoystickID id) /* 1: waiting (or now is); 0: not a stick to map */
{
    for (int k = 0; k < stick_n; k++) if (sticks[k].id == id) return 1;
    SDL_JoystickType type = SDL_GetJoystickTypeForID(id);
    if (stick_n == STICKS_MAX || !SDL_GetJoystickProductForID(id) || type == SDL_JOYSTICK_TYPE_WHEEL || type == SDL_JOYSTICK_TYPE_THROTTLE) return 0;
    const char *path = SDL_GetJoystickPathForID(id);
    if (path && (strstr(path, "&MI_") || strstr(path, "&mi_")) && (strstr(path, "&COL") || strstr(path, "&Col") || strstr(path, "&col")))
        return 0; /* (Windows: one part of one interface of a device with several: a keyboard's or a mouse's) */
    SDL_Joystick *j = SDL_OpenJoystick(id);
    if (!j) return 0;
    if (SDL_GetNumJoystickButtons(j) < 4 || (SDL_GetNumJoystickAxes(j) < 2 && !SDL_GetNumJoystickHats(j))) { SDL_CloseJoystick(j); return 0; }
    sticks[stick_n].id = id, sticks[stick_n].j = j, sticks[stick_n++].up = 0;
    const char *name = SDL_GetJoystickName(j);
    fprintf(stderr, "controllers: %s (vendor %04X product %04X): no known layout; a press of one of its buttons starts using it\n",
            name ? name : "?", SDL_GetJoystickVendor(j), SDL_GetJoystickProduct(j));
    return 1;
}
static int sticks_waiting(void) /* (each input poll) 1: one pressed, and mapped now */
{
    int mapped = 0;
    for (int k = 0; k < stick_n;) {
        SDL_Joystick *j = sticks[k].j;
        if (SDL_IsJoystickVirtual(sticks[k].id)) /* tests: X down every other second */
            SDL_SetJoystickVirtualButton(j, 2, SDL_GetTicks() / 1000 % 2 != 0);
        int gone = !SDL_JoystickConnected(j), buttons = SDL_GetNumJoystickButtons(j), press = 0;
        for (int b = 0; b < buttons && b < STICK_BUTTONS && !gone; b++) {
            if (!SDL_GetJoystickButton(j, b)) sticks[k].up |= 1u << b;
            else if ((sticks[k].up >> b) & 1) press = 1;
        }
        if (!gone && !press) { k++; continue; }
        if (press) {
            static const char *const as[12] = {"y", "b", "a", "x", "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger",
                                               "back", "start", "leftstick", "rightstick"};
            int axes = SDL_GetNumJoystickAxes(j), hats = SDL_GetNumJoystickHats(j), at;
            char guid[64], map[640], clean[64];
            const char *name = SDL_GetJoystickName(j);
            SDL_GUIDToString(SDL_GetJoystickGUID(j), guid, (int)sizeof guid);
            snprintf(clean, sizeof clean, "%s", name && name[0] ? name : "USB Joystick");
            for (char *q = clean; *q; q++) if (*q == ',' || *q == ':') *q = ' ';
            at = snprintf(map, sizeof map, "%s,%s,", guid, clean);
            for (int b = 0; b < 12 && b < buttons; b++) at += snprintf(map + at, sizeof map - (size_t)at, "%s:b%d,", as[b], b);
            if (hats) at += snprintf(map + at, sizeof map - (size_t)at, "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,");
            else at += snprintf(map + at, sizeof map - (size_t)at, "dpleft:-a0,dpright:+a0,dpup:-a1,dpdown:+a1,");
            if (hats && axes >= 2) snprintf(map + at, sizeof map - (size_t)at, "leftx:a0,lefty:a1,");
            mapped |= SDL_AddGamepadMapping(map) >= 0;
            fprintf(stderr, "controllers: %s (%d axes, %d hats, %d buttons): the common layout used: %s\n", clean, axes, hats, buttons, map);
        }
        SDL_CloseJoystick(j);
        sticks[k] = sticks[--stick_n];
    }
    return mapped;
}

/* Controllers SDL has no gamepad mapping for on this system: a PlayStation Classic controller (Sony 054C:0CDA, SDL's
 * mapping is Linux's only: on Windows a 10-button "Controller", Kusanagi765's 2026-12-14), and any listed in
 * gamecontrollerdb.txt next to the game (SDL's format, e.g. from github.com/mdqinc/SDL_GameControllerDB). The others
 * are named in the log so a line can be found for them. */
static void add_mappings(void)
{
    static int file_done;
    if (!file_done) {
        file_done = 1;
        const char *base = SDL_GetBasePath();
        char path[1024];
        snprintf(path, sizeof path, "%sgamecontrollerdb.txt", base ? base : "");
        SDL_PathInfo info;
        if (SDL_GetPathInfo(path, &info)) {
            int n = SDL_AddGamepadMappingsFromFile(path);
            fprintf(stderr, "controllers: %d mappings from %s\n", n < 0 ? 0 : n, path);
        }
    }
    static int fake = -1; /* tests (TM2PC_TEST_JOYSTICK=axes,hats,buttons): a joystick SDL has no layout for */
    if (fake < 0) {
        int fa, fh, fb;
        fake = getenv("TM2PC_TEST_JOYSTICK") && sscanf(getenv("TM2PC_TEST_JOYSTICK"), "%d,%d,%d", &fa, &fh, &fb) == 3;
        if (fake) {
            SDL_VirtualJoystickDesc d;
            SDL_INIT_INTERFACE(&d);
            d.type = SDL_JOYSTICK_TYPE_UNKNOWN, d.vendor_id = 0x0079, d.product_id = 0x0006, d.name = "Generic   USB  Joystick";
            d.naxes = (Uint16)fa, d.nhats = (Uint16)fh, d.nbuttons = (Uint16)fb;
            if (!SDL_AttachVirtualJoystick(&d)) fprintf(stderr, "test: no virtual joystick: %s\n", SDL_GetError());
        }
    }
    static int vpads = -1; /* tests (TM2PC_TEST_GAMEPADS=N): N virtual gamepads, "Test Pad 1".. (Controllers per player) */
    if (vpads < 0) {
        vpads = getenv("TM2PC_TEST_GAMEPADS") ? atoi(getenv("TM2PC_TEST_GAMEPADS")) : 0;
        if (vpads) SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); /* (the test window has no focus) */
        static char names[4][16];
        for (int i = 0; i < vpads && i < 4; i++) {
            SDL_VirtualJoystickDesc d;
            SDL_INIT_INTERFACE(&d);
            snprintf(names[i], sizeof names[i], "Test Pad %d", i + 1);
            d.type = SDL_JOYSTICK_TYPE_GAMEPAD, d.vendor_id = 0x1209, d.product_id = (Uint16)(0x7A70 + i), d.name = names[i]; /* (an id no mapping knows) */
            d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            d.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1u, d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
            if (!SDL_AttachVirtualJoystick(&d)) fprintf(stderr, "test: no virtual gamepad: %s\n", SDL_GetError());
        }
    }
    int n = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; ids && i < n; i++) {
        if (SDL_IsGamepad(ids[i])) continue;
        Uint16 vendor = SDL_GetJoystickVendorForID(ids[i]), product = SDL_GetJoystickProductForID(ids[i]);
        char guid[64], map[512];
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[i]), guid, (int)sizeof guid);
        if (vendor == 0x054C && product == 0x0CDA) {
            snprintf(map, sizeof map, "%s,PlayStation Classic Controller,a:b2,b:b1,x:b3,y:b0,back:b8,start:b9,leftshoulder:b6,"
                     "rightshoulder:b7,lefttrigger:b4,righttrigger:b5,dpleft:-a0,dpright:+a0,dpup:-a1,dpdown:+a1,", guid);
            if (SDL_AddGamepadMapping(map) >= 0) {
                fprintf(stderr, "controllers: a PlayStation Classic controller (mapped)\n");
                continue;
            }
        }
        static SDL_JoystickID told[16];
        static int told_n;
        int seen = 0;
        for (int k = 0; k < told_n; k++) seen |= told[k] == ids[i];
        if (seen) continue;
        /* any other with a stick or a hat and four buttons: the layout of the USB boards arcade sticks and PlayStation
         * adapters are made with (DragonRise 0079:0006, "Generic USB Joystick", "Microntek USB Joystick": SDL knows it by two
         * of its names only; Enough Boxes's arcade cabinet, 2026-12-21). Buttons 1-4 Triangle, Circle, X, Square, then L1, R1,
         * L2, R2, Select, Start, L3, R3; the player changes them under Controls, or a gamecontrollerdb.txt line does. From its
         * first button press only (sticks_waiting) */
        if (stick_wait(ids[i])) continue; /* (asked again: its first press maps it) */
        if (told_n < 16) told[told_n++] = ids[i];
        const char *name = SDL_GetJoystickNameForID(ids[i]);
        fprintf(stderr, "controllers: not a known gamepad: %s (vendor %04X product %04X, %s): a gamecontrollerdb.txt line "
                "next to the game can map it\n", name ? name : "?", vendor, product, guid);
    }
    SDL_free(ids);
}

/* The touch controls' state, written by Android's screen thread (android/java/TouchPad.java; tests: TM2PC_TEST_TOUCH) */
#include <stdatomic.h>
static atomic_uint touch_held, touch_presses; /* its buttons, one bit each (touch_map's order); those pressed since last read */
static _Atomic uint64_t touch_axes;           /* LX, LY, RX, RY, signed 16 bits each */
static SDL_JoystickID touch_id;
void input_touch_buttons(int mask) /* (-1: all let go) */
{
    if (mask < 0) {
        atomic_store(&touch_axes, 0);
        atomic_store(&touch_held, 0);
        atomic_store(&touch_presses, 0);
        return;
    }
    unsigned was = atomic_exchange(&touch_held, (unsigned)mask);
    atomic_fetch_or(&touch_presses, (unsigned)mask & ~was);
}
void input_touch_axes(uint64_t axes) { atomic_store(&touch_axes, axes); }
#ifdef __ANDROID__
#include <jni.h>
JNIEXPORT void JNICALL Java_opentm2_com_GameActivity_setButtons(JNIEnv *env, jclass cls, jint mask)
{
    (void)env; (void)cls;
    input_touch_buttons(mask);
}
JNIEXPORT void JNICALL Java_opentm2_com_GameActivity_setAxes(JNIEnv *env, jclass cls, jlong axes)
{
    (void)env; (void)cls;
    input_touch_axes((uint64_t)axes);
}
static const char *touch_test(void) { return NULL; }
static int touch_wanted(void) { return 1; }
#else
static const char *touch_test(void) /* tests: TM2PC_TEST_TOUCH="V:mask:lx,.." the touch controls from VBlank V on (hex
                                    * mask); TM2PC_TEST_TOUCH_MS: from millisecond V on (the menus stop the VBlanks) */
{
    static const char *t = (const char *)1;
    if (t == (const char *)1) t = getenv("TM2PC_TEST_TOUCH");
    return t;
}
static int touch_wanted(void) { return touch_test() != NULL; }
#endif
static void touch_attach(void)
{
    if (touch_id || !touch_wanted()) return;
    if (touch_test()) SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); /* (the test window has no focus) */
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD, d.vendor_id = 0x1209, d.product_id = 0x7A60, d.name = TOUCH_NAME; /* (an id no mapping knows) */
    d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1u, d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    touch_id = SDL_AttachVirtualJoystick(&d);
    if (!touch_id) fprintf(stderr, "controllers: no touchscreen controller: %s\n", SDL_GetError());
}
/* The touch controls into their controller, and player 1's on Auto the one used last. A tap shorter than a game step is
 * held for one (60 ms). */
static void pads_update(void)
{
    static const signed char touch_map[16] = {
        SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_START,
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        -1, -1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, /* (-1: L2, R2, axes) */
        SDL_GAMEPAD_BUTTON_NORTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST};
    if (!touch_pad) { SDL_UpdateGamepads(); return; }
    if (touch_test()) { /* (tests) */
        unsigned mask = 0;
        int lx = 0;
        static int by_ms = -1;
        if (by_ms < 0) by_ms = getenv("TM2PC_TEST_TOUCH_MS") != NULL;
        uint64_t at = by_ms ? SDL_GetTicks() : M.vblanks;
        for (const char *q = touch_test(); q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL) {
            int v = 0, x = 0;
            unsigned m = 0;
            if (sscanf(q, "%d:%x:%d", &v, &m, &x) >= 2 && (uint64_t)v <= at) mask = m, lx = x;
        }
        input_touch_buttons((int)mask);
        input_touch_axes((uint16_t)lx);
    }
    static Uint64 until[16];
    Uint64 now = SDL_GetTicks();
    unsigned held = atomic_load(&touch_held), fresh = atomic_exchange(&touch_presses, 0);
    uint64_t axes = atomic_load(&touch_axes);
    SDL_Joystick *j = SDL_GetGamepadJoystick(touch_pad);
    int used = 0;
    for (int b = 0; b < 16; b++) {
        if (fresh >> b & 1) until[b] = now + 60;
        int down = (held >> b & 1) || now < until[b];
        used |= down;
        if (touch_map[b] >= 0) SDL_SetJoystickVirtualButton(j, touch_map[b], down);
        else SDL_SetJoystickVirtualAxis(j, b == 8 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, down ? 32767 : -32768);
    }
    for (int a = 0; a < 4; a++) {
        int v = (int16_t)(axes >> (16 * a));
        used |= abs(v) > STEER_DEADZONE;
        SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX + a, (Sint16)v);
    }
    SDL_UpdateGamepads();
    if (wanted[0][0] || per_player > 1 || pad_taken(touch_pad, 0)) return;
    SDL_Gamepad *to = NULL, *other = partner();
    if (used && pads[0] != touch_pad) to = touch_pad;
    else if (!used && other) {
        int busy = 0;
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) busy |= SDL_GetGamepadButton(other, (SDL_GamepadButton)b);
        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++) busy |= abs(SDL_GetGamepadAxis(other, (SDL_GamepadAxis)a)) > STICK_DEADZONE;
        if (busy) to = other;
    }
    if (!to) return;
    if (to == touch_pad) touch_partner = pads[0];
    pads[0] = to;
    fprintf(stderr, "player 1: %s (used last)\n", SDL_GetGamepadName(to));
    mark_players();
}

static void open_gamepads(void)
{
    add_mappings();
    touch_attach();
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; i < all_count;) /* drop the unplugged */
        if (!SDL_GamepadConnected(all[i])) {
            SDL_CloseGamepad(all[i]);
            all[i] = all[--all_count];
        } else {
            i++;
        }
    for (int i = 0; ids && i < n && all_count < MAX_PADS; i++) {
        /* Virtual devices (e.g. Logitech G HUB's mouse "XInput Controller",
         * vendor 046D product 0000) report no product id: skip them. */
        if (SDL_GetGamepadProductForID(ids[i]) == 0)
            continue;
        int open = 0;
        for (int k = 0; k < all_count; k++)
            if (SDL_GetGamepadID(all[k]) == ids[i]) open = 1;
        if (open) continue;
        SDL_Gamepad *g = SDL_OpenGamepad(ids[i]);
        if (g) {
            all[all_count++] = g;
            fprintf(stderr, "controller connected: %s\n", SDL_GetGamepadName(g));
        }
    }
    SDL_free(ids);
    touch_pad = NULL;
    for (int i = 0; i < all_count; i++) if (touch_id && SDL_GetGamepadID(all[i]) == touch_id) touch_pad = all[i];
    for (int i = 0; touch_pad && i + 1 < all_count; i++) /* (last in the list: the controllers' order as without it) */
        if (all[i] == touch_pad) { all[i] = all[i + 1]; all[i + 1] = touch_pad; }
    assign();
}

/* --list-controllers: what SDL sees, then exit. */
void input_list(void)
{
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    add_mappings();
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    printf("%d controller(s)\n", n);
    for (int i = 0; i < n; i++) {
        SDL_Gamepad *g = SDL_OpenGamepad(ids[i]);
        printf("  %d: %s | type %s | vendor %04X product %04X | %s\n", i + 1,
               SDL_GetGamepadNameForID(ids[i]),
               SDL_GetGamepadStringForType(SDL_GetGamepadTypeForID(ids[i])),
               SDL_GetGamepadVendorForID(ids[i]), SDL_GetGamepadProductForID(ids[i]),
               g && SDL_GetGamepadPath(g) ? SDL_GetGamepadPath(g) : "");
        if (g) SDL_CloseGamepad(g);
    }
    SDL_free(ids);
}

/* The Controllers page's Recheck: every gamepad closed and SDL's gamepad
 * system restarted, so devices it missed while running are enumerated anew. */
void input_recheck(void)
{
    for (int i = 0; i < all_count; i++) SDL_CloseGamepad(all[i]);
    all_count = 0;
    for (int p = 0; p < PLAYERS; p++) pads[p] = NULL;
    memset(extras, 0, sizeof extras);
    touch_id = 0; /* (attached again: open_gamepads) */
    touch_pad = touch_partner = NULL;
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    SDL_PumpEvents();
    open_gamepads();
    fprintf(stderr, "controllers: rechecked, %d connected\n", all_count);
}

void input_init(void)
{
    if (!SDL_WasInit(SDL_INIT_GAMEPAD))
        SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    open_gamepads();
}

int input_pads_off;  /* (ui/options.c: "QUIT OPENTM2?" open) the controllers read as nothing, but by it */
static int pads_raw; /* (input_pad_buttons_raw: the question's own read) */
static uint16_t gamepad_bits_ex(SDL_Gamepad *g, int stick_dpad)
{
    static const struct { SDL_GamepadButton b; uint16_t bits; } map[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, PSX_CROSS},         {SDL_GAMEPAD_BUTTON_EAST, PSX_CIRCLE},
        {SDL_GAMEPAD_BUTTON_WEST, PSX_SQUARE},         {SDL_GAMEPAD_BUTTON_NORTH, PSX_TRIANGLE},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PSX_L1},    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PSX_R1},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, PSX_UP},          {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PSX_DOWN},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PSX_LEFT},      {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PSX_RIGHT},
        {SDL_GAMEPAD_BUTTON_START, PSX_START},         {SDL_GAMEPAD_BUTTON_BACK, PSX_SELECT},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, PSX_L3},       {SDL_GAMEPAD_BUTTON_RIGHT_STICK, PSX_R3},
    };
    uint16_t bits = 0;
    if (!g || (input_pads_off && !pads_raw)) return 0; /* (the quit question open: the controllers are its) */
    for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++)
        if (SDL_GetGamepadButton(g, map[i].b)) bits |= map[i].bits;
    if (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_THRESHOLD) bits |= PSX_L2;
    if (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_THRESHOLD) bits |= PSX_R2;
    if (!stick_dpad) return bits;
    int x = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
    if (x < -STICK_DEADZONE) bits |= PSX_LEFT;
    if (x > STICK_DEADZONE) bits |= PSX_RIGHT;
    if (y < -STICK_DEADZONE) bits |= PSX_UP;
    if (y > STICK_DEADZONE) bits |= PSX_DOWN;
    return bits;
}
static uint16_t gamepad_bits(SDL_Gamepad *g) { return gamepad_bits_ex(g, 1); } /* (the left stick also as the D-pad) */
/* the touchpad held (BIND_TOUCHPAD): a PS4/PS5 pad's; on a pad without one, its Share (Capture) button */
static bool gamepad_touchpad(SDL_Gamepad *g)
{
    if (!g) return 0;
    return SDL_GamepadHasButton(g, SDL_GAMEPAD_BUTTON_TOUCHPAD) ? SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_TOUCHPAD)
                                                                : SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_MISC1);
}
/* the PS button (Xbox: Guide) held (BIND_GUIDE) */
static bool gamepad_guide(SDL_Gamepad *g) { return g && SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_GUIDE); }
/* the right stick tilted one way (BIND_STICK + 0 up, 1 down, 2 left, 3 right) past the deadzone */
static bool stick_held(SDL_Gamepad *g, int b)
{
    if (!g || input_pads_off || b < BIND_STICK || b > BIND_BUTTONS_ALL) return 0;
    if (b == BIND_TOUCHPAD) return gamepad_touchpad(g);
    if (b == BIND_GUIDE) return gamepad_guide(g);
    int left = b >= BIND_LSTICK, d = b - (left ? BIND_LSTICK : BIND_STICK);
    int v = SDL_GetGamepadAxis(g, d < 2 ? (left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY)
                                        : (left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX));
    int dz = d >= 2 && feats_in_battle() ? STEER_DEADZONE : STICK_DEADZONE; /* (steering: 20%) */
    return d == 0 || d == 2 ? v < -dz : v > dz;
}
/* an extra control's button (1..21) held on a pad (bits: its gamepad_bits) */
static bool extra_button_held(SDL_Gamepad *g, uint16_t bits, int b)
{
    if (b == BIND_TOUCHPAD) return gamepad_touchpad(g);
    if (b == BIND_GUIDE) return gamepad_guide(g);
    if (b >= BIND_STICK && b <= BIND_LSTICK + 3) return stick_held(g, b);
    return b > 0 && b <= BIND_BUTTONS_ALL && (bits & button_bits[b]);
}
/* a bind id held: any controller of the player's, any button or stick direction (Controllers per player's ids too) */
int input_id_held(int p, int b)
{
    SDL_Gamepad *g = id_pad(p, b);
    int base = bind_id_base(b);
    if (!g || (input_pads_off && !pads_raw)) return 0; /* (the menus read them raw: Controls' capture) */
    if (base >= BIND_STICK) {
        int off = input_pads_off, held;
        input_pads_off = 0;
        held = stick_held(g, base);
        input_pads_off = off;
        return held;
    }
    return base <= 16 && (gamepad_bits_ex(g, 0) & button_bits[base]) != 0;
}
/* Player p's right stick as buttons (bit d: BIND_STICK + d held), for the actions given them (vplus/humans.c turns
 * them into the actions' Standard buttons): their controller's stick, and their keyboard keys for those actions */
static const bool *input_keys(int *n);
int input_stick_bits(int p)
{
    if (p < 0 || p >= PLAYERS || input_pads_off) return 0;
    int m = 0;
    for (int d = 0; d < 10; d++) if (stick_held(pads[p], BIND_STICK + d)) m |= 1 << d; /* (bits 4-7: the left stick's; 8 the touchpad, 9 PS) */
    const bool *keys = p < 2 ? input_keys(NULL) : NULL;
    for (int a = 0; keys && a < BIND_ACTIONS; a++) {
        int b = bind_button(p, a), k = bind_key(p, a);
        if (b >= BIND_STICK && b <= BIND_BUTTONS_ALL && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]) m |= 1 << (b - BIND_STICK);
    }
    return m;
}
/* the actions (bit a) on another controller's button (Controllers per player) held now: vplus/humans.c turns them into
 * the actions' Standard buttons */
int input_extra_action_bits(int p)
{
    int m = 0;
    for (int a = 0; per_player > 1 && a < BIND_ACTIONS; a++) {
        int b = bind_button(p, a), c = bind_alt_button(p, a);
        if ((b > BIND_BUTTONS_ALL && input_id_held(p, b)) || (c > BIND_BUTTONS_ALL && input_id_held(p, c))) m |= 1 << a;
    }
    return m;
}

/* The actions (bit a) whose key is held while their controller button is NONE (no button to press: vplus/humans.c
 * turns them into the actions themselves) */
int input_none_action_keys(int player)
{
    const bool *keys = player >= 0 && player < 2 && !input_pads_off ? input_keys(NULL) : NULL;
    int m = 0;
    for (int a = 0; keys && a < BIND_ACTIONS; a++) {
        int k = bind_key(player, a);
        int b = bind_button(player, a);
        if ((!b || b > BIND_BUTTONS_ALL) && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]) m |= 1 << a; /* (on another
                                                                                       * controller's button: the same) */
    }
    return m;
}
/* A player's driving keys, as the PS1 buttons of their actions. */
static uint16_t action_key_bits(const bool *keys, int player)
{
    uint16_t bits = 0;
    for (int a = 0; keys && a < BIND_ACTIONS; a++) {
        int k = bind_key(player, a);
        if (k > 0 && k < SDL_SCANCODE_COUNT && keys[k] && bind_button(player, a) <= BIND_BUTTONS_ALL) bits |= button_bits[bind_button(player, a)];
    }
    return bits;
}

/* A PS1 pad cannot press opposite directions at once. Left and right both held: the newer one (the user's, 2026-11-21).
 * They cancelled out, so a keyboard player rolling from A to D, or a stick resting the other way from the D-pad, lost
 * the steering until the first came up: "it wouldn't listen, then hooks back in". Both pressed in one go: neither.
 * Per player, from the left/right held at the last call (the same answer when called again with the same buttons).
 * Up and down both held: neither, as before (they are the gas and reverse: no newer one to prefer). */
static uint16_t one_direction(int p, uint16_t b)
{
    static uint16_t was[PLAYERS], pick[PLAYERS];
    const uint16_t LR = PSX_LEFT | PSX_RIGHT;
    uint16_t lr = b & LR;
    if (p >= 0 && p < PLAYERS) {
        if (lr != LR) pick[p] = lr;
        else if (was[p] == PSX_LEFT) pick[p] = PSX_RIGHT;   /* (right pressed while left held: right) */
        else if (was[p] == PSX_RIGHT) pick[p] = PSX_LEFT;
        else if (was[p] == 0) pick[p] = 0;                  /* (both at once: neither) */
        was[p] = lr;
        b = (uint16_t)((b & ~LR) | pick[p]);
    } else if (lr == LR) b &= ~LR;
    if ((b & PSX_UP) && (b & PSX_DOWN)) b &= ~(PSX_UP | PSX_DOWN);
    return b;
}

/* The keyboard as the game and the menus see it: no key while Escape's "Quit?" is up (ui/options.c, its own keys) */
int input_keys_off;
static uint64_t wheel_until[2]; /* (input_event: the wheel's up and down keys held until then, SDL ticks) */
static int wheel_turns;         /* (and its turns, for the menus) */
_Static_assert(BIND_MOUSE + BIND_MOUSE_COUNT <= SDL_SCANCODE_COUNT && BIND_MOUSE > SDL_SCANCODE_ENDCALL, "the mouse's codes");
static const bool *input_keys(int *n)
{
    static bool none[SDL_SCANCODE_COUNT];
    const bool *k = SDL_GetKeyboardState(n);
    /* tests: TM2PC_TEST_KEYS="ms:scancode,...", each key held 150 ms from that many ms after the first read (a window
     * in the background reads no keyboard: the Controls page's keys, tests/ui) */
    static int tk_n = -1;
    static struct { uint32_t at; int key; } tk[64];
    static uint64_t tk_t0;
    static bool with[SDL_SCANCODE_COUNT];
    if (tk_n < 0) {
        tk_n = 0;
        const char *e = getenv("TM2PC_TEST_KEYS");
        for (const char *p = e; p && *p && tk_n < 64;) {
            unsigned at, key;
            if (sscanf(p, "%u:%u", &at, &key) != 2) break;
            tk[tk_n].at = at, tk[tk_n].key = (int)key, tk_n++;
            p = strchr(p, ',');
            if (p) p++;
        }
        tk_t0 = SDL_GetTicks();
    }
    if (!k) return k;
    if (input_keys_off) return none;
    /* the keyboard, and the mouse's buttons and wheel as keys (BIND_MOUSE: Joodeh's 2026-12-09, no key has their codes) */
    memcpy(with, k, sizeof with);
    uint64_t now = SDL_GetTicks();
    if (SDL_GetMouseFocus()) {
        SDL_MouseButtonFlags b = SDL_GetMouseState(NULL, NULL);
        with[BIND_MOUSE + 0] = (b & SDL_BUTTON_LMASK) != 0;
        with[BIND_MOUSE + 1] = (b & SDL_BUTTON_RMASK) != 0;
        with[BIND_MOUSE + 2] = (b & SDL_BUTTON_MMASK) != 0;
        with[BIND_MOUSE + 3] = (b & SDL_BUTTON_X1MASK) != 0;
        with[BIND_MOUSE + 4] = (b & SDL_BUTTON_X2MASK) != 0;
    }
    with[BIND_MOUSE + 5] = now < wheel_until[0];
    with[BIND_MOUSE + 6] = now < wheel_until[1];
    if (tk_n) {
        uint64_t t = now - tk_t0;
        for (int i = 0; i < tk_n; i++)
            if (t >= tk[i].at && t < tk[i].at + 150u && tk[i].key > 0 && tk[i].key < SDL_SCANCODE_COUNT) with[tk[i].key] = 1;
    }
    if (n) *n = SDL_SCANCODE_COUNT;
    return with;
}
/* The window's events (runtime/gpu_psyz.c, PSY-Z's overlay callback): a wheel turn held as its key a moment, long
 * enough for a game step (20 a second) to see it */
void input_event(const SDL_Event *e)
{
    if (e->type == SDL_EVENT_MOUSE_WHEEL) {
        float y = e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e->wheel.y : e->wheel.y;
        if (y > 0) wheel_until[0] = SDL_GetTicks() + 120;
        else if (y < 0) wheel_until[1] = SDL_GetTicks() + 120;
        wheel_turns += y > 0 ? 1 : y < 0 ? -1 : 0;
    }
}
int input_wheel_take(void) /* (the menus: the wheel's turns since the last call, up positive) */
{
    int t = wheel_turns;
    wheel_turns = 0;
    return t;
}
int input_key_down(int key) /* (the keyboard's, as the menus read it) */
{
    const bool *k = input_keys(NULL);
    return k && key > 0 && key < SDL_SCANCODE_COUNT && k[key];
}

/* a press of player 1's pad for a few VBlanks from the mouse (ui/options.c: the game's car select, its arrows) */
uint16_t input_mouse_pad;
int input_mouse_left;
/* Once per VBlank: fill M.pad_buttons (active-low) from the devices. */
static uint16_t player_pad_bits(int p);
static uint16_t start_select_bits(int p, uint16_t bits, int with_keys);
uint16_t input_key_pad_bits(int p) /* a player's PS1 buttons held on the keyboard alone (player 1: the arrows too) */
{
    const bool *keys = input_keys(0);
    uint16_t bits = action_key_bits(keys, p);
    if (p == 0) bits |= menu_key_bits(keys);
    return bits;
}
static uint16_t player_pad_bits(int p);
static void test_hold(void) /* tests: the virtual gamepads' buttons (input_poll, and the menus' capture) */
{
    static const char *vhold = (const char *)1; /* tests: TM2PC_TEST_GAMEPAD_HOLD=k:b, virtual pad k's SDL button b held from 3 s on;
                                                 * each player's buttons logged as they change */
    if (vhold == (const char *)1) vhold = getenv("TM2PC_TEST_GAMEPAD_HOLD");
    static const char *sx[2] = {(const char *)1}; /* tests: TM2PC_TEST_LX, _RX=vb:value,..: Test Pad 1's left, right stick, left / right, from each VBlank on */
    if (sx[0] == (const char *)1) sx[0] = getenv("TM2PC_TEST_LX"), sx[1] = getenv("TM2PC_TEST_RX");
    for (int k = 0; k < 2; k++)
        for (int i = 0; sx[k] && i < all_count; i++) {
            if (strcmp(SDL_GetGamepadName(all[i]), "Test Pad 1")) continue;
            int v = 0;
            for (const char *q = sx[k]; q; q = strchr(q, ',') ? strchr(q, ',') + 1 : NULL)
                if (strchr(q, ':') && (uint64_t)atoi(q) <= M.vblanks) v = atoi(strchr(q, ':') + 1);
            SDL_SetJoystickVirtualAxis(SDL_GetGamepadJoystick(all[i]), k ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX, (Sint16)v);
        }
    if (vhold && SDL_GetTicks() > (strchr(vhold, '@') ? (Uint64)atoi(strchr(vhold, '@') + 1) : 3000u)) { /* (k:b@ms: from then) */
        int k = atoi(vhold), b = strchr(vhold, ':') ? atoi(strchr(vhold, ':') + 1) : 0;
        char want[16];
        snprintf(want, sizeof want, "Test Pad %d", k);
        for (int i = 0; i < all_count; i++)
            if (!strcmp(SDL_GetGamepadName(all[i]), want)) {
                static int told;
                bool ok = SDL_SetJoystickVirtualButton(SDL_GetGamepadJoystick(all[i]), b,
                                                       !strchr(vhold, '~') || SDL_GetTicks() / 500 % 2); /* (k:b~: pressed every second) */
                if (++told == 30) fprintf(stderr, "test pads: %s button %d held (%s), reads %d, pads off %d\n", want, b, ok ? "ok" : SDL_GetError(),
                                     SDL_GetGamepadButton(all[i], (SDL_GamepadButton)b), input_pads_off);
            }
        static uint16_t was[PLAYERS];
        for (int p = 0; p < PLAYERS; p++) {
            uint16_t now = player_pad_bits(p);
            if (now != was[p]) fprintf(stderr, "test pads: player %d buttons %04X\n", p + 1, now);
            was[p] = now;
            static int acts[PLAYERS];
            int xa = input_extra_action_bits(p);
            if (xa != acts[p]) fprintf(stderr, "test pads: player %d actions on other controllers %03X\n", p + 1, xa);
            acts[p] = xa;
        }
    }
}
void input_poll(void)
{
    static int frames;
    if (sticks_waiting() || ++frames % 60 == 0)
        open_gamepads(); /* pick up controllers plugged in while running */
    pads_update();
    test_hold();
    const bool *keys = input_keys(0);
    /* next / previous song (custom music set to random or order): their keys,
     * and their buttons on player 1's controller (Page Down / Up, R3 / L3) */
    static bool song_held[BIND_SONGS];
    uint16_t pad1 = gamepad_bits(pads[0]);
    for (int i = 0; i < BIND_SONGS; i++) {
        int k = bind_extra_key(i), b = bind_extra_button(i);
        bool held = (keys && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]) || extra_button_held(pads[0], pad1, b);
        if (held && !song_held[i]) cd_audio_skip(i ? -1 : 1);
        song_held[i] = held;
    }
    uint16_t p1 = player_pad_bits(0) | action_key_bits(keys, 0);
    uint16_t p2 = player_pad_bits(1) | action_key_bits(keys, 1);
    p1 |= menu_key_bits(keys);
    if (input_mouse_left > 0) { p1 |= input_mouse_pad; input_mouse_left--; } /* (the game's car select: a click, ui/options.c) */
    if (touch_pad && pads[0] != touch_pad && !feats_in_battle()) p1 |= gamepad_bits(touch_pad); /* (the game's own screens) */
    p1 = start_select_bits(0, p1, 1); /* (in a match: Start and Select as Controls has them) */
    p2 = start_select_bits(1, p2, 0);
    M.pad_connected[1] = pads[1] != 0 || bind_player_has_keys(1); /* keys can change on the Controls page */
    M.pad_buttons[0] = (uint16_t)~one_direction(0, p1);
    M.pad_buttons[1] = M.pad_connected[1] ? (uint16_t)~one_direction(1, p2) : 0xFFFF;
}

/* Both L1 and R1, or both L2 and R2, held: the original's codes (god mode, infinite weapons: typed on the D-pad with all
 * four shoulder buttons held, L1 + L2 + R1 + R2; either pair here is enough) reach the game with energy attacks on the D-pad too, and the D-pad fires no energy
 * attack meanwhile (GitHub #57: the cheats "didn't work" with Easy Energy Attacks on) */
static int cheat_shoulders(uint16_t bits)
{
    return (bits & (PSX_L1 | PSX_R1)) == (PSX_L1 | PSX_R1) || (bits & (PSX_L2 | PSX_R2)) == (PSX_L2 | PSX_R2);
}
/* A player's controller in a battle: with energy attacks on the D-pad
 * (Controls), its D-pad is not steering (the stick is): input_easy_buttons. */
int feats_in_battle(void); /* profile/feat_hooks.c: a match is running */
/* Start and Select in a match: their bindings (Controls, the user's 2026-11-26), not the controller's own buttons nor
 * Enter / Backspace (the menus: always those). Player 1's keys with with_keys. */
static int pad_bind_held(int p, int b)
{
    if (b <= 0 || p < 0 || p >= PLAYERS || !pads[p]) return 0;
    if (b >= BIND_STICK && b <= BIND_BUTTONS_ALL) return stick_held(pads[p], b);
    if (b > BIND_BUTTONS_ALL) return input_id_held(p, b); /* (another controller's: Controllers per player) */
    return b <= 16 && (gamepad_bits_ex(pads[p], 0) & button_bits[b]) != 0;
}
static uint16_t start_select_bits(int p, uint16_t bits, int with_keys)
{
    if (!feats_in_battle() || input_pads_off) return bits;
    bits &= (uint16_t)~(PSX_START | PSX_SELECT);
    const bool *keys = with_keys && p == 0 ? input_keys(0) : NULL;
    static const uint16_t bit[BIND_PADS] = {PSX_START, PSX_SELECT};
    for (int w = 0; w < BIND_PADS; w++) {
        int k = bind_pad_key(w);
        if (pad_bind_held(p, bind_pad_button(p, w, 0)) || pad_bind_held(p, bind_pad_button(p, w, 1)) ||
            (keys && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]))
            bits |= bit[w];
    }
    return bits;
}
static uint16_t player_pad_bits_main(int p);
static uint16_t player_pad_bits(int p) { return player_pad_bits_main(p) | (feats_in_battle() ? 0 : extras_menu_bits(p)); }
static uint16_t player_pad_bits_main(int p)
{
    /* in a battle the left stick is not the D-pad's copy: its directions are bindings of their own (Controls' CONTROLLER
     * ALT column: by default Forward, Reverse, and the steering; vplus/humans.c). Before, it always drove: unbound Up /
     * Down still drove (Tegu's, 2026-11-26) */
    int own = pads[p] && feats_in_battle() ? 0xF : 0;
    uint16_t bits = gamepad_bits_ex(pads[p], 0);
    if (pads[p] && !(input_pads_off && !pads_raw)) {
        int x = SDL_GetGamepadAxis(pads[p], SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pads[p], SDL_GAMEPAD_AXIS_LEFTY);
        uint16_t stick = (uint16_t)((y < -STICK_DEADZONE && !(own & 1) ? PSX_UP : 0) | (y > STICK_DEADZONE && !(own & 2) ? PSX_DOWN : 0) |
                                    (x < -STICK_DEADZONE && !(own & 4) ? PSX_LEFT : 0) | (x > STICK_DEADZONE && !(own & 8) ? PSX_RIGHT : 0));
        if (!bind_easy_energy(p) || !feats_in_battle() || (bits & PSX_SELECT)) return bits | stick; /* (menus, car select: the
                                                     * D-pad and the stick steer them; Select held: Select + the D-pad) */
        /* energy attacks on the D-pad: the directions an attack is on (Controls; by default all four) are not steering, the
         * stick drives; a direction with no attack on it steers again (Jean Alter's: the D-pad lost all steering) */
        static const uint16_t dir[4] = {PSX_UP, PSX_DOWN, PSX_LEFT, PSX_RIGHT};
        if (cheat_shoulders(bits)) return bits | stick; /* (the original's codes: the D-pad to the game) */
        uint16_t used = 0;
        for (int i = 0; i < BIND_ENERGY; i++) {
            int e = bind_energy_button(p, i);
            if (e >= 5 && e <= 8) used |= dir[e - 5];
        }
        bits &= (uint16_t)~used;
        return bits | stick;
    }
    return bits;
}
/* Players 3 and 4 in a battle (vplus/four.c): their controller's PS1 buttons (set = held). */
uint16_t input_player_bits(int p)
{
    return p >= 0 && p < PLAYERS ? one_direction(p, start_select_bits(p, player_pad_bits(p), 0)) : 0;
}
/* How far a player steers, 0..4096 of full lock: the left stick's tilt past the deadzone (analog
 * steering on), else 4096 (the D-pad, the keyboard: full lock as the game's). */
int input_steer_amount(int p)
{
    if (p < 0 || p > 3 || !pads[p] || !bind_analog_steer(p) || input_pads_off) return 4096;
    if (SDL_GetGamepadButton(pads[p], SDL_GAMEPAD_BUTTON_DPAD_LEFT) || SDL_GetGamepadButton(pads[p], SDL_GAMEPAD_BUTTON_DPAD_RIGHT))
        return 4096;
    int x = SDL_GetGamepadAxis(pads[p], SDL_GAMEPAD_AXIS_LEFTX);
    if (x < 0) x = -x;
    if (x <= STEER_DEADZONE) return 4096; /* not the stick: no steering from it */
    int a = (int)((x - STEER_DEADZONE) * 4096L / (32767 - STEER_DEADZONE));
    return a < 400 ? 400 : a > 4096 ? 4096 : a;
}
/* 1 while player p's steering is their left stick's (input_steer_amount's tilt; not the D-pad's, nor a key's) */
int input_steer_by_stick(int p)
{
    if (p < 0 || p > 3 || !pads[p] || !bind_analog_steer(p) || input_pads_off) return 0;
    if (SDL_GetGamepadButton(pads[p], SDL_GAMEPAD_BUTTON_DPAD_LEFT) || SDL_GetGamepadButton(pads[p], SDL_GAMEPAD_BUTTON_DPAD_RIGHT))
        return 0;
    int x = SDL_GetGamepadAxis(pads[p], SDL_GAMEPAD_AXIS_LEFTX);
    return (x < 0 ? -x : x) > STEER_DEADZONE;
}
/* How far a trigger is pressed, for the analog throttle (decomp request 121, ANALOG_STEERING.md 6.4): b a button's number
 * (Controls': 4 L2, 10 R2); 1024..4096 past the trigger's press threshold (a light press still well above the game's
 * "moving at all"), full near the end. -1: not a trigger, not this controller's, or not pressed past the threshold (a
 * key or another button holds the action: full speed). */
int input_trigger_amount(int p, int b)
{
    SDL_Gamepad *g = id_pad(p, b); /* (the id's own controller: Controllers per player) */
    b = bind_id_base(b);
    if (p < 0 || p > 3 || !g || input_pads_off) return -1;
    int v, from;
    if (b == 4 || b == 10) { /* L2, R2 */
        v = SDL_GetGamepadAxis(g, b == 4 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        from = TRIGGER_THRESHOLD;
    } else if (b >= BIND_STICK && b <= BIND_LSTICK + 3) { /* a stick direction: how far it is tilted that way */
        int left = b >= BIND_LSTICK, d = b - (left ? BIND_LSTICK : BIND_STICK);
        v = SDL_GetGamepadAxis(g, d < 2 ? (left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY)
                                              : (left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX));
        v = d == 0 || d == 2 ? -v : v;
        from = d >= 2 ? STEER_DEADZONE : STICK_DEADZONE; /* (left / right: 20%, as stick_held) */
    } else {
        return -1;
    }
    if (v <= from) return -1;
    const int full = 31000;
    if (v >= full) return 4096;
    return 1024 + (int)((v - from) * 3072L / (full - from));
}
int input_steer_amount_of(int p, int b) /* button b's amount for steering (0..4096, the stick's scale: 400 at least); -1
                                         * not analog (a button, a key) */
{
    SDL_Gamepad *g = id_pad(p, b); /* (the id's own controller: Controllers per player) */
    b = bind_id_base(b);
    if (p < 0 || p > 3 || !g || input_pads_off) return -1;
    int v, from;
    if (b == 4 || b == 10) {
        v = SDL_GetGamepadAxis(g, b == 4 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        from = TRIGGER_THRESHOLD;
    } else if (b >= BIND_STICK && b <= BIND_LSTICK + 3) {
        int left = b >= BIND_LSTICK, d = b - (left ? BIND_LSTICK : BIND_STICK);
        v = SDL_GetGamepadAxis(g, d < 2 ? (left ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY)
                                              : (left ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX));
        v = d == 0 || d == 2 ? -v : v;
        from = d >= 2 ? STEER_DEADZONE : STICK_DEADZONE; /* (left / right: 20%) */
    } else {
        return -1;
    }
    if (v <= from) return -1;
    int a = (int)((v - from) * 4096L / (32767 - from));
    return a < 400 ? 400 : a > 4096 ? 4096 : a;
}
uint16_t input_easy_buttons(int p) /* the D-pad of a player with energy attacks on it (PSX_UP.. bits; 0x100 invisibility, 0x1000 jump, 0x2000 napalm, 0x4000 volley) */
{
    /* tests: TM2PC_TEST_ENERGY=I:V, player 1's energy row I (bind_energy_names) held for 6 VBlanks from VBlank V
     * (I:V:N, for N; I:V:N:P, again every P) */
    static const uint16_t as[BIND_ENERGY] = {PSX_UP, PSX_DOWN, PSX_LEFT, PSX_RIGHT, 0x100, 0x1000, 0x2000,
                                             0x4000, 0x8000, 0}; /* (0x1000 jump, 0x2000 napalm, 0x4000 volley, 0x8000 the
                                                               * freeze fired behind; weapons for health: no bit left here,
                                                               * input_easy_trade) */
    static int test_i = -2;
    static long long test_v, test_n = 6, test_p = 0;
    if (test_i == -2) {
        const char *e = getenv("TM2PC_TEST_ENERGY");
        test_i = e && sscanf(e, "%d:%lld:%lld:%lld", &test_i, &test_v, &test_n, &test_p) >= 2 && test_i >= 0 && test_i < BIND_ENERGY ? test_i : -1;
    }
    if (test_i >= 0 && p == 0 && M.vblanks >= (uint64_t)test_v && (test_p > 0 ? (M.vblanks - (uint64_t)test_v) % (uint64_t)test_p < (uint64_t)test_n : M.vblanks < (uint64_t)(test_v + test_n))) return as[test_i];
    if (p < 0 || p > 3 || !bind_easy_energy(p) || input_pads_off) return 0;
    uint16_t pad = pads[p] ? gamepad_bits(pads[p]) : 0;
    if (pad & PSX_SELECT) return 0; /* Select held: the D-pad is for Select's buttons */
    int codes = cheat_shoulders(pad); /* (the shoulders for a code: the D-pad's directions are the code's) */
    uint16_t bits = 0;
    /* each attack's button (by default the D-pad's direction: bind_energy_button) and key (Controls) */
    static const SDL_GamepadButton dpad[4] = {SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                                              SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
    const bool *keys = input_keys(0);
    for (int i = 0; i < BIND_ENERGY; i++) {
        int b = bind_energy_button(p, i), k = bind_energy_key(p, i);
        int held = b > BIND_BUTTONS_ALL ? input_id_held(p, b) /* (another controller's: Controllers per player) */
                 : b >= 5 && b <= 8 ? !codes && pads[p] && SDL_GetGamepadButton(pads[p], dpad[b - 5]) /* (the D-pad itself, not the stick) */
                 : b >= BIND_STICK && b <= BIND_BUTTONS_ALL ? stick_held(pads[p], b) /* (the sticks) */
                                    : b && (pad & button_bits[b]);
        if (held || (keys && k > 0 && k < SDL_SCANCODE_COUNT && keys[k])) bits |= as[i];
    }
    return bits;
}

/* the weapons-for-health button held (Easy Energy Attacks; its own, none by default): the throttle's input carries it
 * online (vplus/humans.c), the easy word having no bit left */
int input_easy_trade(int p)
{
    if (p < 0 || p > 3 || !bind_easy_energy(p) || input_pads_off) return 0;
    static int test_v = -2; /* tests: TM2PC_TEST_TRADE=V, player 1's held for 6 VBlanks from VBlank V */
    if (test_v == -2) test_v = getenv("TM2PC_TEST_TRADE") ? atoi(getenv("TM2PC_TEST_TRADE")) : -1;
    if (test_v >= 0 && p == 0 && M.vblanks >= (uint64_t)test_v && M.vblanks < (uint64_t)test_v + 6) return 1;
    uint16_t pad = pads[p] ? gamepad_bits(pads[p]) : 0;
    if (pad & PSX_SELECT) return 0;
    int b = bind_energy_button(p, BIND_ENERGY_TRADE), k = bind_energy_key(p, BIND_ENERGY_TRADE);
    const bool *keys = input_keys(0);
    static const SDL_GamepadButton dpad[4] = {SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                                              SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
    int held = b > BIND_BUTTONS_ALL ? input_id_held(p, b)
             : b >= 5 && b <= 8 ? pads[p] && SDL_GetGamepadButton(pads[p], dpad[b - 5]) /* (as input_easy_buttons) */
             : b >= BIND_STICK && b <= BIND_BUTTONS_ALL ? stick_held(pads[p], b)
             : b && (pad & button_bits[b]) != 0;
    return held || (keys && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]);
}

/* For the port's own menus (src/ui): the PS1 buttons held on the keyboard
 * and every gamepad (PSX_* bits as in the enum above, set = held). *menu_key
 * is set while the menu key (F1) is held; in a battle the pause menu's
 * Options is the controller's way. Called while the game is stopped, so it reads the devices itself. */
static int menu_player; /* whose controller the port's menus read */
void input_set_menu_player(int player) { menu_player = player == 1 ? 1 : 0; }
static int last_menu_pad = -1; /* the gamepad that last pressed a button in the port's menus */
int input_last_menu_controller(void) { return last_menu_pad < all_count ? last_menu_pad : -1; }

/* the key the menus take for Triangle (the battle's action on Triangle: Left Ctrl by default), 0 none */
int input_menu_triangle_key(void)
{
    for (int a = 0; a < BIND_ACTIONS; a++)
        if (bind_button(0, a) <= BIND_BUTTONS_ALL && button_bits[bind_button(0, a)] == PSX_TRIANGLE && bind_key(0, a) > 0) return bind_key(0, a);
    return 0;
}
uint16_t input_menu_buttons(int *menu_key)
{
    static int calls;
    if (sticks_waiting() || ++calls % 60 == 0) open_gamepads(); /* plugged in while a menu is up (as input_poll in the game) */
    pads_update();
    const bool *keys = input_keys(0);
    uint16_t bits = 0;
    static uint16_t held[MAX_PADS];
    *menu_key = keys && keys[SDL_SCANCODE_F1];
    for (int i = 0; i < all_count; i++) { /* only the menu player's controller (player 1's; player 2's in a pause they opened) */
        if (all[i] != pads[menu_player] && pads[menu_player] && all[i] != touch_pad) continue; /* (the touchscreen: always) */
        uint16_t g = gamepad_bits(all[i]);
        if (g & ~held[i]) last_menu_pad = i;
        held[i] = g;
        bits |= g;
    }
    for (unsigned i = 0; keys && i < sizeof menu_keys / sizeof menu_keys[0]; i++)
        if (keys[menu_keys[i].key]) bits |= menu_keys[i].bits;
    for (int a = 0; keys && a < BIND_ACTIONS; a++) { /* Triangle: the key of the action on Triangle in a battle (player 1's
                                                     * Controls; by default Left Ctrl), not a key of its own (the user's
                                                     * online playtest 2026-11-01: the lobby's car select out of reach) */
        int k = bind_key(0, a);
        if (bind_button(0, a) <= BIND_BUTTONS_ALL && button_bits[bind_button(0, a)] == PSX_TRIANGLE && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]) bits |= PSX_TRIANGLE;
    }
    return bits;
}

/* an extra control (bindings.h) held: its key, or its button on player 1's controller */
static bool input_extra_held(int i, const bool *keys, uint16_t pad1)
{
    int k = bind_extra_key(i), b = bind_extra_button(i);
    return (keys && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]) || extra_button_held(pads[0], pad1, b);
}
/* push to talk (online voice chat): held now (each frame in a battle; the menus read it themselves) */
int input_ptt_held(void)
{
    static long long test = -2; /* tests: TM2PC_TEST_PTT=V, held from VBlank V on */
    if (test == -2) test = getenv("TM2PC_TEST_PTT") ? atoll(getenv("TM2PC_TEST_PTT")) : -1;
    if (test >= 0 && M.vblanks >= (uint64_t)test) return 1;
    pads_update();
    return input_extra_held(BIND_PTT, input_keys(0), gamepad_bits(pads[0]));
}
/* The scoreboard in a battle: its key (Tab by default) or its button (the touchpad by default; player 1's Controls) held
 * on any controller (each player's view shows it). */
int input_scoreboard_held(void)
{
    static long long test = -2; /* tests: TM2PC_TEST_SCOREBOARD=V, held from VBlank V on */
    if (test == -2) test = getenv("TM2PC_TEST_SCOREBOARD") ? atoll(getenv("TM2PC_TEST_SCOREBOARD")) : -1;
    if (test >= 0 && M.vblanks >= (uint64_t)test) return 1;
    pads_update();
    const bool *keys = input_keys(0);
    int k = bind_extra_key(BIND_SCOREBOARD), b = bind_extra_button(BIND_SCOREBOARD);
    if (keys && k > 0 && k < SDL_SCANCODE_COUNT && keys[k]) return 1;
    for (int i = 0; b && i < all_count; i++)
        if (extra_button_held(all[i], b >= BIND_TOUCHPAD ? 0 : gamepad_bits_ex(all[i], 0), b)) return 1;
    return 0;
}

/* Text chat (online, in a match): its key (T by default) or its button on player 1's controller held */
int input_text_chat_held(void)
{
    static long long test = -2; /* tests: TM2PC_TEST_TEXT_CHAT=V, held for 6 VBlanks from VBlank V */
    if (test == -2) test = getenv("TM2PC_TEST_TEXT_CHAT") ? atoll(getenv("TM2PC_TEST_TEXT_CHAT")) : -1;
    if (test >= 0 && M.vblanks >= (uint64_t)test && M.vblanks < (uint64_t)test + 6) return 1;
    pads_update();
    return input_extra_held(BIND_TEXT_CHAT, input_keys(0), gamepad_bits_ex(pads[0], 0));
}

int input_pad_guide(void) /* any gamepad's PS button (Xbox: Guide) held (the Controls page's capture) */
{
    for (int i = 0; i < all_count; i++)
        if (gamepad_guide(all[i])) return 1;
    return 0;
}
/* Any gamepad's touchpad held (the Controls page's capture: not a PS1 button) */
int input_pad_touchpad(void)
{
    for (int i = 0; i < all_count; i++)
        if (gamepad_touchpad(all[i])) return 1;
    return 0;
}

/* ---- for the Controls pages ---- */

/* The PS1 buttons held on the gamepads only (no keyboard). */
uint16_t input_pad_buttons(void)
{
    pads_update();
    uint16_t bits = 0;
    for (int i = 0; i < all_count; i++) bits |= gamepad_bits(all[i]);
    return bits;
}
/* The same with the keyboard's menu keys (X, C, Enter ...): what skips a kill cam or a video (Joodeh's, 2026-12-08: the
 * keyboard never skipped one). None while a chat message is typed. */
uint16_t input_skip_buttons(void)
{
    int ui_chat_typing(void); /* ui/options.c */
    uint16_t bits = input_pad_buttons();
    const bool *keys = ui_chat_typing() ? NULL : input_keys(0);
    for (unsigned i = 0; keys && i < sizeof menu_keys / sizeof menu_keys[0]; i++)
        if (keys[menu_keys[i].key]) bits |= menu_keys[i].bits;
    return bits;
}
int input_pad_lstick_any(void) /* (the Controls page's capture) any controller's left stick: bit d, BIND_LSTICK + d tilted */
{
    pads_update();
    int m = 0;
    for (int i = 0; i < all_count; i++)
        for (int d = 0; d < 4; d++) if (stick_held(all[i], BIND_LSTICK + d)) m |= 1 << d;
    return m;
}
int input_pad_stick_any(void) /* (the Controls page's capture) any controller's right stick: bit d, BIND_STICK + d tilted */
{
    pads_update();
    int m = 0;
    for (int i = 0; i < all_count; i++)
        for (int d = 0; d < 4; d++) if (stick_held(all[i], BIND_STICK + d)) m |= 1 << d;
    return m;
}
uint16_t input_pad_buttons_raw(void) /* (the quit question) the same, while input_pads_off holds them from everything else */
{
    pads_raw = 1;
    uint16_t bits = input_pad_buttons();
    pads_raw = 0;
    return bits;
}
/* The Quit game control's button (Controls; none by default) just pressed on any controller: "QUIT OPENTM2?" */
int input_quit_button_pressed(void)
{
    static int was, last_b;
    int b = bind_extra_button(BIND_QUIT), held = 0;
    if (b != last_b) { last_b = b; was = 1; } /* (just set in Controls, by this very press: not until let go) */
    if (b) {
        pads_update();
        pads_raw = 1;
        for (int i = 0; i < all_count && !held; i++)
            held = extra_button_held(all[i], b >= BIND_TOUCHPAD ? 0 : gamepad_bits_ex(all[i], 0), b);
        pads_raw = 0;
    }
    int pressed = held && !was;
    was = held;
    return pressed;
}

/* A key pressed since the last call (its scancode), or 0. F1, Escape and
 * the F-keys do not count. */
int input_new_key(void)
{
    static bool before[SDL_SCANCODE_COUNT];
    int n = 0, found = 0;
    const bool *keys = input_keys(&n);
    for (int k = 1; keys && k < n && k < SDL_SCANCODE_COUNT; k++) {
        if (keys[k] && !before[k] && !found && k != SDL_SCANCODE_ESCAPE &&
            !(k >= SDL_SCANCODE_F1 && k <= SDL_SCANCODE_F12))
            found = k;
        before[k] = keys[k];
    }
    return found;
}

int input_controller_count(void) { return all_count; }

/* One controller's PS1 buttons (the split-screen sign-in reads each). */
uint16_t input_controller_buttons(int i)
{
    pads_update();
    return i >= 0 && i < all_count ? gamepad_bits(all[i]) : 0;
}

/* A player's controller's buttons only (no keyboard). */
/* photo mode's controller: the player's, else the one that last pressed a button in a menu (the pause menu that
 * opened photo mode), else the first */
static SDL_Gamepad *photo_pad(int player)
{
    if (player >= 0 && player < PLAYERS && pads[player]) return pads[player];
    if (last_menu_pad >= 0 && last_menu_pad < all_count) return all[last_menu_pad];
    return all_count ? all[0] : NULL;
}
void input_player_axes(int player, int ax[6]) /* photo mode: LX LY RX RY LT RT of a player's controller */
{
    static const SDL_GamepadAxis axes[6] = {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX,
                                            SDL_GAMEPAD_AXIS_RIGHTY, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER};
    /* every controller (as photo mode's buttons): each axis the one pushed furthest. Player 1's alone read nothing for
     * the user (the controller showing up twice, its sticks on the other) */
    pads_update();
    (void)photo_pad;
    for (int i = 0; i < 6; i++) {
        int best = 0;
        for (int k = 0; k < all_count; k++) {
            int v = SDL_GetGamepadAxis(all[k], axes[i]);
            if (abs(v) > abs(best)) best = v;
        }
        ax[i] = best;
    }
    (void)player;
    const char *t = getenv("TM2PC_TEST_AXES"); /* tests: "LX,LY,RX,RY" held */
    if (t) sscanf(t, "%d,%d,%d,%d", &ax[0], &ax[1], &ax[2], &ax[3]);
}
/* photo mode's buttons: the controller's real D-pad (the left stick is not folded into it: the sticks move the
 * camera) and for player 1 the keyboard's menu keys */
uint16_t input_player_dpad_buttons(int player)
{
    pads_update();
    uint16_t bits = 0;
    for (int k = 0; k < all_count; k++) bits |= gamepad_bits_ex(all[k], 0); /* (every controller, as the buttons) */
    const bool *keys = input_keys(0);
    for (unsigned i = 0; player == 0 && keys && i < sizeof menu_keys / sizeof menu_keys[0]; i++)
        if (keys[menu_keys[i].key]) bits |= menu_keys[i].bits;
    return bits;
}
uint16_t input_player_pad_buttons(int player)
{
    pads_update();
    return player >= 0 && player < PLAYERS ? gamepad_bits(pads[player]) | extras_menu_bits(player) : 0;
}

/* A player's menu buttons: their controller, and for player 1 the keyboard's
 * menu keys too. */
uint16_t input_player_menu_buttons(int player)
{
    pads_update();
    uint16_t bits = player >= 0 && player < PLAYERS ? gamepad_bits(pads[player]) | extras_menu_bits(player) : 0;
    if (player == 0 && touch_pad && pads[0] != touch_pad) bits |= gamepad_bits(touch_pad); /* (the menus: always) */
    const bool *keys = input_keys(0);
    for (unsigned i = 0; player == 0 && keys && i < sizeof menu_keys / sizeof menu_keys[0]; i++)
        if (keys[menu_keys[i].key]) bits |= menu_keys[i].bits;
    return start_select_bits(player, bits, 1); /* (in a match, the online menu's: Start and Select as Controls has them) */
}

/* What a player's controller is: 1 PlayStation, 2 Xbox, 0 other or none. */
int input_player_pad_kind(int player)
{
    if (player < 0 || player >= PLAYERS || !pads[player]) return 0;
    if (pads[player] == touch_pad) return 1; /* (its buttons are drawn as PlayStation's) */
    switch (SDL_GetGamepadType(pads[player])) {
    case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return 1;
    case SDL_GAMEPAD_TYPE_XBOX360: case SDL_GAMEPAD_TYPE_XBOXONE: return 2;
    default: return 0;
    }
}
const char *input_controller_name(int i) { return i >= 0 && i < all_count ? SDL_GetGamepadName(all[i]) : ""; }

/* Something on the gamepad is pressed (for spotting which one it is). */
int input_controller_active(int i)
{
    if (i < 0 || i >= all_count) return 0;
    if (gamepad_bits(all[i])) return 1;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(all[i], (SDL_GamepadButton)b)) return 1;
    return 0;
}

/* The player (0, 1) a gamepad is, or -1; the gamepad a player has, or -1. */
int input_controller_player(int i)
{
    for (int p = 0; p < PLAYERS; p++) {
        if (i >= 0 && i < all_count && pads[p] == all[i]) return p;
        for (int k = 0; k < EXTRAS; k++) if (i >= 0 && i < all_count && extras[p][k] == all[i]) return p;
    }
    return -1;
}
/* Controllers per player (1-4) and the Connected list's choices (the Controllers page) */
int input_per_player(void) { return per_player; }
void input_set_per_player(int n)
{
    per_player = n < 1 ? 1 : n > 4 ? 4 : n;
    if (SDL_WasInit(SDL_INIT_GAMEPAD)) assign();
}
void input_set_controller_owner(int i, int player) /* controller i to player (0-3), -1: back to the order */
{
    const char *path = i >= 0 && i < all_count ? SDL_GetGamepadPath(all[i]) : NULL;
    if (!path) return;
    for (int k = 0; k < owner_n; k++)
        if (!strcmp(owners[k].path, path)) { owners[k] = owners[--owner_n]; break; }
    if (player >= 0 && player < PLAYERS && owner_n < MAX_PADS) {
        snprintf(owners[owner_n].path, sizeof owners[0].path, "%s", path);
        owners[owner_n++].player = player;
        for (int q = 0; q < PLAYERS; q++) /* (a main of another player: that player picks again) */
            if (pads[q] == all[i] && q != player) { pads[q] = NULL; wanted[q][0] = 0; }
    }
    assign();
}
int input_extra_count(int player) /* the player's extra controllers connected */
{
    int n = 0;
    for (int k = 0; player >= 0 && player < PLAYERS && k < EXTRAS; k++) n += extras[player][k] != 0;
    return n;
}
int input_extra_new_press(int player) /* (the Controls page's capture) a button or stick direction just pressed on one of
                                       * the player's other controllers: its bind id (27-104), else 0 */
{
    static uint32_t before[PLAYERS][EXTRAS];
    int got = 0;
    test_hold();
    pads_update();
    for (int k = 0; player >= 0 && player < PLAYERS && k < EXTRAS; k++) {
        uint32_t now = 0;
        for (int base = 1; extras[player][k] && base <= BIND_BUTTONS_ALL; base++)
            if (input_id_held(player, (k + 1) * BIND_BUTTONS_ALL + base)) now |= 1u << base;
        uint32_t fresh = now & ~before[player][k];
        before[player][k] = now;
        for (int base = 1; fresh && !got && base <= BIND_BUTTONS_ALL; base++)
            if (fresh >> base & 1) got = (k + 1) * BIND_BUTTONS_ALL + base;
    }
    return got;
}
/* [controls] lines (controls/bindings.c): controllers_per_player, controller_owner = player|path */
int input_ini_key(const char *key, const char *val)
{
    if (!strcmp(key, "controllers_per_player")) { per_player = atoi(val) < 1 ? 1 : atoi(val) > 4 ? 4 : atoi(val); return 1; }
    if (!strcmp(key, "controller_owner")) {
        const char *bar = strchr(val, '|');
        if (bar && owner_n < MAX_PADS && atoi(val) >= 1 && atoi(val) <= PLAYERS) {
            snprintf(owners[owner_n].path, sizeof owners[0].path, "%s", bar + 1);
            owners[owner_n++].player = atoi(val) - 1;
        }
        return 1;
    }
    return 0;
}
void input_ini_write(FILE *f)
{
    fprintf(f, "; controllers per player (1-4: an arcade cabinet's sticks as one player); controller_owner = player|device path\n"
               "; (the Connected list's); the other controllers' buttons bind in Controls (c2_cross: controller 2's Cross)\n");
    fprintf(f, "controllers_per_player = %d\n", per_player);
    for (int i = 0; i < owner_n; i++) fprintf(f, "controller_owner = %d|%s\n", owners[i].player + 1, owners[i].path);
}

int input_player_controller(int player)
{
    if (player < 0 || player >= PLAYERS) return -1;
    for (int i = 0; i < all_count; i++)
        if (pads[player] == all[i]) return i;
    return -1;
}

/* Gives a player a gamepad (-1: none). If the other player had it, they
 * swap. */
void input_set_player_controller(int player, int i)
{
    if (player < 0 || player >= PLAYERS) return;
    SDL_Gamepad *g = i >= 0 && i < all_count ? all[i] : NULL;
    for (int q = 0; q < PLAYERS; q++)
        if (g && q != player && pads[q] == g) { /* they swap */
            pads[q] = pads[player];
            snprintf(wanted[q], sizeof wanted[0], "%s", pads[q] ? SDL_GetGamepadName(pads[q]) : "none");
        }
    pads[player] = g;
    snprintf(wanted[player], sizeof wanted[0], "%s", g ? SDL_GetGamepadName(g) : "none");
    mark_players();
}

/* [controls] player1_controller / player2_controller (settings.c): auto,
 * none or a gamepad's name. */
const char *input_wanted(int player) { return wanted[player][0] ? wanted[player] : "auto"; }
void input_set_wanted(int player, const char *name)
{
    if (player < 0 || player >= PLAYERS) return;
    snprintf(wanted[player], sizeof wanted[0], "%s", strcmp(name, "auto") ? name : "");
}
