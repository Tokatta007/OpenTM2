/* King of the Hill's chosen spots (the game type's Hill spots: Chosen): 5-8 on each arena, one in each of its areas
 * (the route's sections: the bowls, rooftops, plazas and roads the game itself tells apart), the biggest first, spread
 * at least 2500 apart; picked from the arena's route points (the places cars drive, its PTS file) and checked in the
 * game (compare_builds' tourlook: each hill seen from 2400 away). By arena (the settings' +24: 1 Los Angeles .. 8
 * Hong Kong, 11 Cyburbia, 12 Roof Tops): x, y and z (the ground's) of each hill's middle. */
#include <stdint.h>
#include "mods/mod_arena.h"

#define SPOTS_MAX 8
static const int32_t spots[13][SPOTS_MAX][3] = {
    {{0}},
    { /* 1 Los Angeles */
        {5360, 4304, 104},
        {-5280, 480, 240},
        {2750, -3850, 240}, /* in front of the fire pit, its edge at the pit's (the user's 2026-12-20: push them in) */
        {0, 0, 0}, /* the middle of the interchange: the box over the channel (the user's: chaos) */
        {-5376, 5376, 0},
        {8064, 0, 0},
        {-4800, -5432, 0}, /* the bottom straight, just before the corner (the user's 2026-12-20) */
        {6432, -2928, 240}, /* flat ground beside the southeast corner (was on its bank) */
    },
    { /* 2 Moscow (the user's 2026-12-20: no four mirrored ends, nothing through a bridge) */
        {0, 0, 0}, /* the bowl's bottom, its center, under the bridges' crossing (the user's) */
        {2960, 0, 600}, /* the east bridge's end */
        {3300, 3300, 600}, /* the northeast corner */
        {0, 1400, 600}, /* on the north bridge, over the bowl: knocked off its sides */
        {-3400, -1600, 600}, /* the west side, south of the bridge's end */
    },
    { /* 3 Paris (the user's 2026-12-20: centered on the streets and roofs; the tower, the church) */
        {0, 3355, 192}, /* the crossroads, its exact middle */
        {0, -6120, 1344}, /* the Eiffel Tower's high platform: knocked off its edges */
        {0, 8110, 192}, /* inside the church (x -768..768, y 7,296..8,924): the box fits within its walls */
        {0, -1820, 0}, /* the sunken pool's bottom */
        {0, -7500, 192}, /* behind the tower, its back edge on the hedge at the back wall */
        {3700, 5180, 752}, /* the northeast garden's roof, edge to edge */
        {1400, 1530, 752}, /* the roof of the garden southeast of the middle, edge to edge */
        {-3700, 1530, 192}, /* the street gap between the two west gardens */
    },
    { /* 4 Amazonia (the user's 2026-12-20: centered, the lava close, nothing mirrored) */
        {0, 200, 32}, /* the middle of the low bridge across the lava */
        {14, 14200, 200}, /* inside the north temple, under its roof */
        {-7011, 0, 200}, /* inside the west shrine, under its roof */
        {-11, -6900, 600}, /* the top of the south pyramid */
        {5789, 0, 200}, /* the east hub, over its small lava hole */
        {-6386, 8825, 120}, /* the sand island's middle */
        {0, 0, -600}, /* the middle of the underground tunnel (x -200..200, floor -600), under the bridge (the user's) */
        {0, 5600, 200}, /* the north hub's middle */
    },
    { /* 5 New York */
        {-7800, 7000, 7360}, /* the northwest roof's far corner, 300 from both edges */
        {7600, -705, 6360}, /* the pool inside the east building: from its floor up, its end at the deep end's wall (y 0) */
        {1600, 1200, 7120}, /* under the center building's roof, south of the hill on top */
        {-5200, -2200, 8240}, /* the tower's top */
        {9400, 3000, 7400}, /* the east roof's northeast corner, 300 from both edges */
        {1600, 2800, 7600}, /* the center building's top */
        {-1200, -3300, 6400}, /* the south street, up to its south edge, partly in the tunnel under the bridge */
        {-3000, 800, 7840}, /* the cream roof */
    },
    { /* 6 Antarctica (its floes fall in the match: hill_spot_floe) */
        {224, 128, 5200}, /* the west ice mound's top */
        {2870, 1470, 5200}, /* the east ice mound's top */
        {15035, -3100, 4000}, /* the UFO's island, its middle */
        {-2187, 1656, 4480}, /* the ice canyon's middle */
        {-4600, 1656, 4800}, /* the crashed plane, between its halves */
        {-2830, -5800, 5080}, /* the icy hill at the south end */
        {2660, -1500, 4800}, /* the open ice southeast of the mounds, among the last to fall */
        {-10576, 1656, 4800}, /* the far west floe, among the first to fall */
    },
    { /* 7 Holland (one flat field; the windmills' on the ground, so they last when a windmill is destroyed) */
        {3880, 3910, 0}, /* the north windmill, inside and around it */
        {3930, -4090, 0}, /* the south windmill */
        {2560, 0, 0}, /* the field's middle */
        {-600, 4600, 0}, /* the northwest corner */
        {6100, -5200, 0}, /* the southeast corner */
        {-700, -800, 0}, /* the west side */
        {6200, 800, 0}, /* the east side */
        {900, -3900, 0}, /* the southwest field */
    },
    { /* 8 Hong Kong */
        {0, 0, 1776}, /* the temple's top */
        {-9600, -13100, 400}, /* the southwest dead end, between the buildings */
        {7150, -11600, 0}, /* the east harbor, on the shallow water between its two docks */
        {11680, -2400, -128}, /* the train tunnel, the middle of its east curve */
        {-9600, 0, 400}, /* the west crossroads */
        {-4800, -7200, 400}, /* the street under the southwest train bridge */
        {0, -13100, 400}, /* the middle pier's end, against its fence */
        {9600, 2900, 400}, /* the northeast dead end */
    },
    {{0}}, /* 9, 10: Dark Tooth's arenas (the route's points) */
    {{0}},
    { /* 11 Cyburbia: TM1 Suburbs' (the same town, laid out the same: the user's 2026-12-20) */
        {14400, 16297, 0}, /* the overlook between the top tunnels */
        {31056, 9700, 177}, /* the canyon pass */
        {-3600, 5300, 0}, /* the highway's bend */
        {16800, 7850, 0}, /* the middle of the top canal */
        {17100, -1920, 0}, /* the bottom road between the tunnels */
        {10900, 12000, 8}, /* the burger lot */
        {21800, 12200, 8}, /* the school's lawn */
        {4800, 4800, 0}, /* a crossing between the houses */
    },
    { /* 12 Roof Tops: TM1 Rooftops' (the user's 2026-12-20) */
        {15200, 8800, 8000}, /* the main roof's northeast corner (off the slab west of it, 80 higher) */
        {10800, 5200, 7400}, /* the hotel lobby, under the glass pyramid */
        {6890, 8600, 7200}, /* the sunken corner */
        {2700, 7400, 6960}, /* the low west roof */
        {3360, 9600, 7440}, /* the ledge above it */
        {2560, 1000, 7760}, /* the U's bottom */
        {9000, 1400, 7520}, /* the south strip */
        {14600, 800, 7760}, /* the southeast roof */
    },
};
static const int spot_count[13] = {0, 8, 5, 8, 8, 8, 8, 8, 8, 0, 0, 8, 8};

/* a spot under a low ceiling: its box (and who holds it) only this high, not 600, so nobody holds it from above
 * (Amazonia's tunnel: floor -600, roof -200, the lava at 0; the user's 2026-12-20) */
int hill_spot_height(int arena, int i)
{
    if (arena == 4 && i == 6) return 390;
    if (arena == 5 && i == 2) return 460; /* New York: under the center building's roof (floor 7120, roof 7600) */
    return 600;
}

/* Antarctica: the floe (worldCollapseSections' index) a spot needs, -1 none (the two mounds, floes 29 and 30, never
 * fall). The floes fall in groups: 0-5, 6-17, 18-24, then 25-28. The island's is the one its teleporter is on
 * ((800, 2784), worldWarps 0): once it fell nobody can get there (the user's 2026-12-20) */
int hill_spot_floe(int arena, int i)
{
    static const int8_t floe[8] = {-1, -1, 28, 26, 21, 6, 25, 0};
    return arena == 6 && i >= 0 && i < 8 ? floe[i] : -1;
}

int hill_spots(int arena, const int32_t (**xyz)[3])
{
    int n = mod_arena_hills(xyz); /* (a mod arena's: its arena.ini) */
    if (n) return n;
    if (arena < 1 || arena > 12 || !spot_count[arena]) return 0;
    *xyz = spots[arena];
    return spot_count[arena];
}
