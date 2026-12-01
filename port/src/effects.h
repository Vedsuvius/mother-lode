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
void Effects_Init(void);

/* Whether the lock-on reticle was drawn in the frame the game last drew: whether Mega Man is locked on. */
s32 Effects_ReticleShown(void);

#endif /* EFFECTS_H */
