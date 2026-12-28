/* A skin's collision box, repaired (Hura's find, from his Android port; the user's 2026-12-28: skins must play the same).
 *
 * A car's model (car.dmd) holds its collision box: a kind-8 node of six planes, each a normal (three 16-bit numbers,
 * 4096 = 1) and a depth (32-bit), the planes in two halves of 32 bytes (five normals' room, then three depths). Some
 * skin exporters wrote the normals as 32-bit numbers instead. The first plane then reads as (0, 0, 0) at depth -4096,
 * which the game takes as every hit missing, so such a skin played differently from its car (a Warthog skin's battle
 * parted from the plain car's 6 seconds in). Only that exact broken record is recognized, in the standard car tree, on
 * the car types whose box is known; it is rewritten with the car's own box, in memory as the model loads (the mod's
 * file and its fingerprint stay as they are), the same on every machine. mods.c's check names the skin, so its maker
 * can export it again. */
#include "skin_box.h"

/* the car types (the model's byte 34) and their box's depths: +Z, -Z, +X, -X, +Y, -Y (Twister's last two the other
 * way round: its Y normals flipped below) */
static const struct { uint8_t type; uint8_t depth[6]; } boxes[] = {
    {0x10, {32, 58, 44, 44, 86, 58}}, {0x30, {16, 24, 30, 30, 63, 61}}, {0x40, {26, 32, 32, 32, 67, 61}},
    {0x50, {16, 42, 27, 33, 42, 54}}, {0x60, {18, 34, 39, 37, 65, 41}}, {0x70, {14, 18, 30, 30, 78, 62}},
    {0xA0, {10, 19, 44, 44, 61, 75}},
};

static uint32_t r32(const SkinBoxIO *io, uint32_t o) { return io->r32(io->ctx, o); }
static uint8_t r8(const SkinBoxIO *io, uint32_t o) { return (uint8_t)(r32(io, o & ~3u) >> (8 * (o & 3))); }

int skin_box_fix(const SkinBoxIO *io, uint32_t size, int repair)
{
    if (size < 72 + 92 + 80 || r32(io, 0) != 0x50535844u) return 0; /* (a model file: "DXSP") */
    uint32_t origin = r32(io, 12); /* (the file's pointers are as the game placed it: this, its start) */
    if (r32(io, 28) != origin + 32 || r8(io, 32) != 1) return 0;
    uint32_t off = r32(io, 68) - origin; /* the root's fourth child: two groups, one level of detail, one entry, the box */
    if (off < 72 || (off & 3) || off > size - 92 - 80) return 0;
    uint32_t g = off, p = origin + off;
    if (r8(io, g) != 1 || r32(io, g + 24) != p + 28 || r8(io, g + 28) != 1 || r32(io, g + 52) != p + 56 || r8(io, g + 56) != 2 ||
        r32(io, g + 76) != p + 80 || r32(io, g + 88) != p + 92)
        return 0;
    uint8_t type = r8(io, 34);
    for (unsigned k = 0; k < sizeof boxes / sizeof boxes[0]; k++) {
        if (boxes[k].type != type) continue;
        const uint8_t *d = boxes[k].depth;
        const int32_t broken[20] = {0xFF08, 0xFF06, 0, 0, 0, 0, 4096, 0, 0, -4096, 4096, 0, 0, d[0], d[1], d[2], -4096, 0, 0, 0};
        uint32_t box = g + 92;
        for (unsigned i = 0; i < 20; i++)
            if (r32(io, box + 4 * i) != (uint32_t)broken[i]) return 0;
        if (!repair) return 1;
        int y = type == 0xA0 ? -4096 : 4096;
        const int16_t normal[2][10] = {{0, 0, 4096, 0, 0, -4096, 4096, 0, 0, 0}, {-4096, 0, 0, 0, y, 0, 0, -y, 0, 0}};
        for (unsigned half = 0; half < 2; half++) {
            uint32_t at = box + 16 + 32 * half;
            for (unsigned i = 0; i < 10; i += 2)
                io->w32(io->ctx, at + 2 * i, (uint32_t)(uint16_t)normal[half][i] | (uint32_t)(uint16_t)normal[half][i + 1] << 16);
            for (unsigned i = 0; i < 3; i++) io->w32(io->ctx, at + 20 + 4 * i, d[3 * half + i]);
        }
        return 1;
    }
    return 0;
}
