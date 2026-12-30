#ifndef PROJECTION_ORDER_H
#define PROJECTION_ORDER_H

#include "common.h"
#include "precision.h"

/*
 * Says what the points one of the game's routines projects are, for a
 * routine that works them out on its stack anew each frame: nothing about
 * such a point tells it from any other, so it is never found in the frame
 * before, and stands still between the game's frames (corner_match.h). A
 * routine that draws one object, and projects the same points of it in the
 * same order every frame, has each known by the object, where in the code
 * it is projected and its place in the order of the points projected
 * there: the only point of its frame known so.
 */

/*
 * Runs the game's routine at `routine`, as the native function standing in
 * for it was called, with each point it projects known as the next of
 * `object`'s, which is where the object it draws is in the PS1's memory:
 * what the routine returns.
 */
u32 ProjectionOrder_Call(u32 routine, u32 object);

/* The most points of a routine kept for ProjectionOrder_Points. A guess at plenty. */
#define PROJECTION_ORDER_POINTS_KEPT 64

/*
 * The points the routine last run with ProjectionOrder_Call projected, in
 * order, each as it is known, and how many: the first
 * PROJECTION_ORDER_POINTS_KEPT at most.
 */
const PreciseVertex *ProjectionOrder_Points(u32 *count);

#endif /* PROJECTION_ORDER_H */
