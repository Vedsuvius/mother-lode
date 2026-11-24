#ifndef GROUND_VIEW_H
#define GROUND_VIEW_H

#include "common.h"

/*
 * The game draws the ground only as far to each side as the 4:3 view goes,
 * and with it the tiles that its cells mark to be drawn. For widescreen, the
 * port rewrites the instructions that hold the view's sides, so that the
 * ground fills a wider view, and for smooth motion it draws further still,
 * so that a frame drawn between the game's, from where the camera was, has
 * the ground the camera has turned away from (interpolation.h).
 */

/* Widens the view the ground is drawn for to `widening` times as wide as the 4:3 view: 1 for that view. */
void GroundView_Widen(double widening);

/* Draws the ground `margin` further than the view each side, in radians: 0 for none. */
void GroundView_SetMargin(double margin);

/* What a copy of GROUND_VISIT_CELL multiplies a depth by for half the view's width there, in 64ths: 106 for 4:3. */
s32 GroundView_HalfWidth(void);

#endif /* GROUND_VIEW_H */
