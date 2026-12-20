/* King of the Hill's chosen spots (the game type's Hill spots: Chosen): 5-8 on each arena, one in each of its areas
 * (the route's sections: the bowls, rooftops, plazas and roads the game itself tells apart), the biggest first, spread
 * at least 2500 apart; picked from the arena's route points (the places cars drive, its PTS file) and checked in the
 * game (compare_builds' tourlook: each hill seen from 2400 away). By arena (the settings' +24: 1 Los Angeles .. 8
 * Hong Kong, 11 Cyburbia, 12 Roof Tops): x, y and z (the ground's) of each hill's middle. */
#include <stdint.h>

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
        {-950, 950, 0}, /* the bowl's northwest, clear of the bridges */
        {2960, 0, 600}, /* the east bridge's end */
        {3300, 3300, 600}, /* the northeast corner */
        {0, 1400, 600}, /* on the north bridge, over the bowl: knocked off its sides */
        {-3400, -1600, 600}, /* the west side, south of the bridge's end */
    },
    { /* 3 Paris */
        {-208, 3360, 192},
        {0, -7920, 192}, /* under the Eiffel Tower */
        {3648, 5056, 768}, /* the raised walk */
        {0, -1824, 0},
        {1392, 1680, 768}, /* the statue's square */
        {-1400, 4800, 768},
        {-4800, 1536, 192},
        {4800, -288, 192},
    },
    { /* 4 Amazonia */
        {0, -5200, 200}, /* at the pyramid's foot */
        {0, 13200, 200},
        {-5920, 400, 200},
        {0, 5600, 200},
        {5200, 0, 200},
        {-5440, 9040, 120}, /* the sand */
        {-5600, -3080, 200},
        {5600, -3080, 200},
    },
    { /* 5 New York */
        {-4400, 3600, 7360},
        {6296, -3400, 6600},
        {-1200, -3400, 6400},
        {-5200, -2400, 8240},
        {6400, 0, 7400},
        {800, 2400, 7600},
        {280, -2400, 7360}, /* by the billboard */
        {-3000, 800, 7840},
    },
    { /* 6 Antarctica */
        {2424, 2712, 4800},
        {15256, -2736, 4000},
        {-200, -1040, 4800},
        {-2320, 5040, 4480}, /* the ice caves */
        {-2200, 1656, 4480},
        {-2280, -1656, 4480},
        {8672, 4896, 4800},
        {-11360, 1776, 4800},
    },
    { /* 7 Holland */
        {-560, 3920, 0},
        {3744, 3744, 0},
        {960, -5640, 0},
        {6280, -2400, 0},
        {1032, -760, 0},
        {3320, -3704, 0},
        {4240, 800, 0},
        {6280, 4000, 0}, /* inside the stone building */
    },
    { /* 8 Hong Kong */
        {0, -4800, 400}, /* the temple's statue */
        {11680, -880, -128}, /* the tunnel */
        {-11680, -3920, -128}, /* the tunnel */
        {0, 1064, 400},
        {5840, -10560, 400},
        {-2400, -10640, 400},
        {0, 0, 1776}, /* the high platform */
        {4440, -5960, 400},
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
static const int spot_count[13] = {0, 8, 6, 8, 8, 8, 8, 8, 8, 0, 0, 8, 8};

int hill_spots(int arena, const int32_t (**xyz)[3])
{
    if (arena < 1 || arena > 12 || !spot_count[arena]) return 0;
    *xyz = spots[arena];
    return spot_count[arena];
}
