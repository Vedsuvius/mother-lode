#ifndef SHADOWS_H
#define SHADOWS_H

/*
 * The shadows under Mega Man and the objects: each frame func_8003B4F8
 * draws one quad on the ground for each entry of a list, its corners worked
 * out afresh about the entry's place, so a corner of a shadow that moved
 * isn't found in the frame before by the vertex the GTE was given
 * (corner_match.h), and the shadow stepped from frame to frame under what
 * casts it. The port runs the game's function as it is, then has each
 * corner found by which corner it is of a shadow of its size, and so as
 * the nearest such corner in the frame before.
 */
void Shadows_Init(void);

#endif /* SHADOWS_H */
