/* Car colors (the user's 2026-12-30): each player's own, picked on car select with Triangle, in games without teams. Looks
 * only: nothing of it is in the match (each PC paints the cars it draws, or not: Options > Mods > Show Others' Colors).
 * The first four are the teams' (vplus/fixes.c team_hue), so a color's number is a team's where a team's color is asked for. */
#ifndef CAR_PAINT_H
#define CAR_PAINT_H
#include <stdint.h>
enum { PAINT_RED, PAINT_BLUE, PAINT_GREEN, PAINT_YELLOW, PAINT_ORANGE, PAINT_PURPLE, PAINT_PINK, PAINT_CYAN, PAINT_WHITE, PAINT_BLACK, PAINTS };
extern const char *const paint_names[PAINTS];     /* (vplus/fixes.c) as shown, and in a profile */
extern const uint8_t paint_rgb[PAINTS][3];        /* the square on car select */
int paint_next(int paint);                        /* Triangle's order, -1 (the car's own) first and last */
int paint_from_name(const char *name);            /* -1: none of them */
int ui_human_paint(int h, int shown);             /* (ui/options.c) human h's color in this match, -1 its own look; shown: as this PC draws it */
#endif
