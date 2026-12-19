/* A mod car's cockpit in the first person camera (cockpit.c) */
#pragma once
#include <stdint.h>
void cockpit_draw(int view, uint32_t rec, uint32_t car);
int cockpit_mirror(int view); /* 1: the view shows a cockpit with a mirror of its own (the rear-view mirror goes in it) */
