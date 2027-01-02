#ifndef EFFECTS_H
#define EFFECTS_H

#include "common.h"

/*
 * The game's effects: sprites such as the buster's shots, candle flames
 * and Data, the glows about the shots and the lock-on reticle's, and
 * rings. Each frame, whatever shows one adds an entry for it at the start
 * of the frame's packet buffer, and the game's func_800390E8 turns the
 * entries into the GPU's packets in the world's ordering table. The game's
 * code runs as it is; the port watches it to keep what frames drawn between
 * the game's need to move them (interpolation.h): what each projected point
 * is, to find it in the frame before, the point each sprite's and glow's
 * corners were placed about, and, for a glow found in the frame before by
 * its shape and its middle, how its corners' places about the middle
 * changed since, as it grew, shrank or turned. The port wraps the
 * reticle's own drawing too, to give the corners of its triangles what
 * they are.
 */
/* A glow's entry, as far as the port reads it. */
typedef struct {
    u8 first_spoke;
    u8 last_spoke;
    u8 spoke_offset;
    s8 squash;
    u32 command;  /* its kind, and once drawn GLOW_DRAWN_COMMAND */
    u32 place_xy; /* in the world, or on the screen */
    u32 outer_color;
    u32 place_z;  /* with how many places its spokes' step is shifted left, in the third byte */
    u16 inner_radius;
    s16 outer_radius;
} GlowEntry;

void Effects_Init(void);

/* Whether the lock-on reticle was drawn in the frame the game last drew: whether Mega Man is locked on. */
s32 Effects_ReticleShown(void);

#endif /* EFFECTS_H */
