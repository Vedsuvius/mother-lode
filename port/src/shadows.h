#ifndef SHADOWS_H
#define SHADOWS_H

#include "common.h"

/*
 * The shadows under Mega Man and the objects: each frame func_8003B4F8
 * draws one quad on the ground for each entry of a list, its corners worked
 * out afresh about the entry's place, so a corner of a shadow that moved
 * isn't found in the frame before by the vertex the GTE was given
 * (corner_match.h), and the shadow stepped from frame to frame under what
 * casts it. The port runs the game's function as it is, then has each
 * corner found by which corner it is of which object's shadow. Shadows
 * found only by their size took each other's corners where several of a
 * size moved close together, as drops do bursting out or drawn in to Mega
 * Man, and stretched towards each other between the game's frames.
 */
void Shadows_Init(void);

/* D_80087DB0, the frame's list of shadows (scratchpad.h), and how many it has room for. */
#define SHADOW_ENTRIES 0x80087DB0
#define SHADOW_ENTRIES_MOST 64

/* Notes what casts the shadow about to be added to the frame's list: an object in the PS1's or the port's memory. */
void Shadows_NoteCaster(const void *caster);

#endif /* SHADOWS_H */
