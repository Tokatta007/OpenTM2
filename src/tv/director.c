/* OpenTM2 TV's director: which car the cinematic camera watches (the user's 2026-12-28: no parked cars, no old wrecks; a
 * car wrecked in a shot is kept to the end of that shot, never cut from at once). Called each step with the battle's cars; reads the game,
 * never writes it. The same replay gives the same picks (no clock, no chance). */
#include <math.h>
#include <string.h>
#include "runtime/runtime.h"
#include "runtime/rebase_table.h"
#include "tv/tv.h"
#include "vplus/cars.h"

enum { N = CARS_HUMANS_MAX + CARS_MAX, HOLD = 180, PARKED = 150, TURN = 480, LONG = 1200 }; /* (VBlanks: a wreck held at least
    * (3 s, the user's 2026-12-28), standing still; a car's turn, a long one) */
static struct { int seen, alive, hp; double x, y, heat; uint64_t moved_at, watched_at; } cars[N];
static uint64_t since, died_at, leave_at, last_now;
static int was = -1;

void tv_director_reset(void) { memset(cars, 0, sizeof cars); since = died_at = last_now = 0; was = -1; }

static void car_read(int i, uint64_t now)
{
    int human = i < CARS_HUMANS_MAX;
    uint32_t r = human ? HUMAN_REC(i) : AI_REC(i - CARS_HUMANS_MAX), pos = r + (human ? 0x6FCu : 0x73Cu);
    double x = (int32_t)mem_r32(&M.cpu, pos), y = (int32_t)mem_r32(&M.cpu, pos + 4);
    int hp = (int32_t)mem_r32(&M.cpu, r + (human ? 0x1F0u : 0x5A0u));
    if (!cars[i].seen) cars[i].seen = 1, cars[i].hp = hp, cars[i].x = x, cars[i].y = y, cars[i].moved_at = now;
    if (hypot(x - cars[i].x, y - cars[i].y) > 150) cars[i].x = x, cars[i].y = y, cars[i].moved_at = now;
    if (hp < cars[i].hp) cars[i].heat += cars[i].hp - hp; /* (in a fight: what it lost, fading over a few seconds) */
    cars[i].hp = hp;
    cars[i].heat *= 0.985;
}
static double score(int i, const int *alive, uint64_t now)
{
    if (!alive[i]) return -1000;
    double near = 1e9, fight = cars[i].heat;
    for (int j = 0; j < N; j++) {
        if (j == i || !alive[j]) continue;
        double d = hypot(cars[i].x - cars[j].x, cars[i].y - cars[j].y);
        if (d < near) near = d;
        if (d < 2000) fight += cars[j].heat * 0.5; /* (likely the one hitting it) */
    }
    double s = (fight > 60 ? 60 : fight) + (near < 2500 ? 20 * (1 - near / 2500) : 0);
    if (now - cars[i].moved_at > PARKED) s -= fight > 5 ? 20 : 200;
    if (cars[i].watched_at && now - cars[i].watched_at < 900) s -= 15; /* (each driver gets a turn) */
    return s;
}
/* cur: the car watched (humans 0.., then the computer cars), alive[N], left: the VBlanks left in the shot (each its own
 * length); *hold 1: its shot kept. The car to watch now */
int tv_director(int cur, const int *alive, uint64_t now, int left, int *hold)
{
    *hold = 0;
    if (now < last_now) tv_director_reset();
    last_now = now;
    for (int i = 0; i < N; i++) if (alive[i] || i == cur) car_read(i, now);
    if (cur != was) was = cur, since = now, died_at = 0;
    if (cur < 0 || cur >= N) return cur;
    cars[cur].watched_at = now;
    int best = -1;
    double top = -1e9;
    for (int i = 0; i < N; i++) {
        if (i == cur || !alive[i]) continue;
        double s = score(i, alive, now);
        if (s > top) top = s, best = i;
    }
    if (best < 0) { *hold = !alive[cur]; return cur; }
    if (!alive[cur]) { /* wrecked: the shot on it goes on to its own end (three seconds at least), then another car: no new
                        * shot of a wreck (the user's 2026-12-28) */
        if (!died_at) {
            uint64_t end = now + (uint64_t)(left > 6 ? left - 6 : 0);
            died_at = now;
            leave_at = end > now + HOLD ? end : now + HOLD;
        }
        if (now < leave_at) { *hold = 1; return cur; }
        return best;
    }
    if (died_at) return best; /* (back in, somewhere else) */
    /* a car's change comes just before its shot's end, not after: else two cuts in a row */
    uint64_t on = now - since;
    if (left > 6) return cur;
    double mine = score(cur, alive, now) + 15; /* (without its own turn's) */
    if (mine < -50 && top > mine) return best;     /* parked */
    if (on < TURN) return top > mine + 30 ? best : cur;
    return top > mine - 25 || on >= LONG ? best : cur;
}
