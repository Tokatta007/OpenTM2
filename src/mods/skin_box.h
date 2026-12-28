/* A skin's broken collision box, found and repaired (skin_box.c). */
#ifndef SKIN_BOX_H
#define SKIN_BOX_H
#include <stdint.h>

/* the model's bytes, read and written a word at a time by offset from its start (guest RAM or a file's copy) */
typedef struct {
    void *ctx;
    uint32_t (*r32)(void *ctx, uint32_t offset);
    void (*w32)(void *ctx, uint32_t offset, uint32_t value);
} SkinBoxIO;

/* 1: the model (size bytes) has the broken box (repaired when `repair`); 0: it is fine or not a car model we know */
int skin_box_fix(const SkinBoxIO *io, uint32_t size, int repair);

#endif
