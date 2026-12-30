#ifndef PROJECTION_ORDER_H
#define PROJECTION_ORDER_H

#include "common.h"

/*
 * Says what the points one of the game's routines projects are, for a
 * routine that works them out on its stack anew each frame: nothing about
 * such a point tells it from any other, so it is never found in the frame
 * before, and stands still between the game's frames (corner_match.h). A
 * routine that draws one object, and projects the same points of it in the
 * same order every frame, has each known by the object and its place in
 * that order.
 */

/*
 * Runs the game's routine at `routine`, as the native function standing in
 * for it was called, with each point it projects known as the next of
 * `object`'s, which is where the object it draws is in the PS1's memory:
 * what the routine returns.
 */
u32 ProjectionOrder_Call(u32 routine, u32 object);

#endif /* PROJECTION_ORDER_H */
