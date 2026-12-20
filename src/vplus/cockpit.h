/* A mod car's cockpit in the first person camera (cockpit.c) */
#pragma once
#include <stdint.h>
void cockpit_draw(int view, uint32_t rec, uint32_t car);
/* Where the HUD goes in a cockpit (Customize HUD: Cockpit HUD), in the view as seen (vw x vh), each x, y, w, h: the top
 * screen (the messages, the target), the speedometer between the hands, the dashboard's screen (weapon, health, energy,
 * turbo, lives). mode 0: the HUD as ever; 1 in a cockpit's screens; 2 a motorcycle's (a speed screen, the rest in a box);
 * 3 in boxes (Always On, no cockpit in the view). size: the HUD's size, for the boxes */
typedef struct { int mode; float top[4], speed[4], panel[4]; } CockpitHud;
void cockpit_hud(int view, float vw, float vh, float size, CockpitHud *h);
int cockpit_wheel(int view, float x[4], float y[4], int uv[4]); /* its wheel as last drawn: the corners (the view's), u0 v0 u1 v1; its texture page (0: none) */
int cockpit_shown(int view); /* the view shows a cockpit */
int cockpit_mirror_rect(int view, float vw, float vh, float r[4]); /* the cockpit's own mirror, as seen (its picture) */
int cockpit_mirror(int view); /* 1: the view shows a cockpit with a mirror of its own (the rear-view mirror goes in it) */
