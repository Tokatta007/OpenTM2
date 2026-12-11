/* Dark Tooth's turbo flames, placed and sized for his truck each battle frame. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "runtime/runtime.h"

static int16_t r16(uint32_t a) { return (int16_t)mem_r16(&M.cpu, a); }
static void w16(uint32_t a, int v) { mem_w16(&M.cpu, a, (uint16_t)v); }

/* Dark Tooth's turbo flames (the user's 2026-12-11: "turbo flames for the secret characters"): its truck is Sweet
 * Tooth's model at about 2.5 times the size, with Sweet Tooth's flame places (+-23, -76, -29), so the two flame sprites
 * sat inside the truck and the depth buffer hid them (the PS1's painter's order drew some over it). Moved to its back
 * bumper and made 2.5 times as big, every frame they are still at the model's place (a rollback or a new load puts the model's back); every
 * machine the same. (Sweet Tooth's and Minion's show as they are; a mod car keeps its base's.) */
static int in_ram(uint32_t a) { return a >= 0x80000000u && a < 0x81000000u; }
static void flame_grow(uint32_t anim, int num, int den) /* an animation node's frames: their point sprites num/den as big */
{
    if (!in_ram(anim) || (mem_r8(&M.cpu, anim) & 0x7F) != 3) return;
    uint32_t arrays[16];
    int na = 0;
    for (int f = 0; f < mem_r8(&M.cpu, anim + 0x0B) && f < 16; f++) {
        uint32_t mesh = mem_r32(&M.cpu, anim + 0x20 + 4u * (uint32_t)f);
        if (!in_ram(mesh) || (mem_r8(&M.cpu, mesh) & 0x7F) != 0) continue;
        uint32_t pr = mem_r32(&M.cpu, mesh + 0x0C), n = mem_r32(&M.cpu, mesh + 0x10), vx = mem_r32(&M.cpu, mesh + 0x04);
        uint8_t done[64] = {0}; /* (each vertex once, each vertex array once: the frames share one) */
        int seen = 0;
        for (int k = 0; k < na; k++) seen |= arrays[k] == vx;
        if (seen) memset(done, 1, sizeof done);
        else if (na < 16) arrays[na++] = vx;
        for (uint32_t i = 0; i < n && i < 64 && in_ram(pr); i++) {
            int kind = (int)(mem_r32(&M.cpu, pr + 0x0C) >> 16) & 7, len = mem_r8(&M.cpu, pr + 2);
            if (kind == 3 || kind == 4) { /* a triangle or a quad: its corners out from the node's middle */
                for (int k = 0; k < kind; k++) {
                    int v = r16(pr + 4 + 2u * (uint32_t)k);
                    if (v < 0 || v >= 64 || done[v] || !in_ram(vx)) continue;
                    done[v] = 1;
                    for (uint32_t c = 0; c < 3; c++) w16(vx + 8u * (uint32_t)v + 2 * c, r16(vx + 8u * (uint32_t)v + 2 * c) * num / den);
                }
            } else if (kind != 1) /* (a point sprite: +6 half width, +8 half height) */
                for (uint32_t h = 6; h <= 8; h += 2) w16(pr + h, r16(pr + h) * num / den);
            if (len <= 0) break;
            pr += 4u * (uint32_t)len;
        }
        mem_w32(&M.cpu, mesh + 0x28, mem_r32(&M.cpu, mesh + 0x28) * (uint32_t)num / (uint32_t)den); /* (its sphere) */
    }
}
void dark_tooth_flames_frame(void) /* (profile/feat_hooks.c feats_frame) */
{
    static uint32_t cg = 1;
    static int back = -1;
    if (cg == 1) cg = port_sym("portCarGroups");
    if (back < 0) back = getenv("TM2PC_FLAME_Y") ? -atoi(getenv("TM2PC_FLAME_Y")) : 190; /* (tests: another place) */
    if (!cg) return;
    for (int k = 1; k < 48; k++) {
        if (mem_r32(&M.cpu, cg + 0x300 + 4u * (uint32_t)k) != 0xF0) continue; /* (key_type) */
        uint32_t o = mem_r32(&M.cpu, cg + 0x908 + 4u * (uint32_t)k);       /* (turbo) */
        if (o < 0x80000000u || o >= 0x81000000u || mem_r8(&M.cpu, o) != 9 || mem_r8(&M.cpu, o + 6) != 2) continue;
        uint32_t q = mem_r32(&M.cpu, o + 0x14); /* step 1: an offset node, the two sprites under it */
        if (q < 0x80000000u || q >= 0x81000000u || mem_r16(&M.cpu, q) != 0xB101 || (int32_t)mem_r32(&M.cpu, q + 8) != -76) continue;
        mem_w32(&M.cpu, q + 8, (uint32_t)-back);
        uint32_t grown = 0;
        for (int ch = 0; ch < 2; ch++) {
            uint32_t r = mem_r32(&M.cpu, q + 0x18 + 4u * (uint32_t)ch);
            if (!in_ram(r) || mem_r16(&M.cpu, r) != 0xB104 || (int32_t)mem_r32(&M.cpu, r + 8) != -76) continue;
            mem_w32(&M.cpu, r + 8, (uint32_t)-back);
            /* the sprites at the truck's size too: under each place an offset node, under it the flame's animation
             * (the two places share one: grown once) */
            uint32_t off = mem_r32(&M.cpu, r + 0x14), anim = in_ram(off) ? mem_r32(&M.cpu, off + 0x18) : 0;
            if (in_ram(anim) && anim != grown) flame_grow(anim, 5, 2), grown = anim;
        }
    }
}
