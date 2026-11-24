#ifndef DRAW_DISTANCE_H
#define DRAW_DISTANCE_H

#include "common.h"

/*
 * How far off the game draws: D_1F800010, past which it leaves out the
 * ground and objects, and D_1F800012, past which it leaves out effects.
 * Each area sets them, and so do some scenes, and many are much nearer than
 * the game draws elsewhere, with no fog to hide where things start: in the
 * town, the ground and the houses come into sight barely across the square.
 */

/*
 * Whether, from now on, the game draws at least as far as it draws
 * anywhere, but no further than its fog hides things completely; or as far
 * as it sets. Called each frame, as the game sets the limits when it likes.
 */
void DrawDistance_SetExtended(s32 extended);

#endif /* DRAW_DISTANCE_H */
