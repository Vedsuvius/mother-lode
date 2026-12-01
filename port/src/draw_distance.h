#ifndef DRAW_DISTANCE_H
#define DRAW_DISTANCE_H

#include "common.h"
#include "settings.h"

/*
 * How far off the game draws: D_1F800010, past which it leaves out the
 * ground and objects, and D_1F800012, past which it leaves out effects.
 * Each area sets them, and so do some scenes, and many are much nearer than
 * the game draws elsewhere, with no fog to hide where things start: in the
 * town, the ground and the houses come into sight barely across the square.
 * Ground drawn cell by cell is also looked at only so many cells about the
 * camera.
 */

/*
 * Has the game draw, from now on, at least as far as `distance` says, but
 * no further than its fog hides things completely, where there is fog.
 * Without fog or haze to hide where things stop, it draws at least as far
 * as it draws anywhere. Called each frame, as the game sets the limits when
 * it likes.
 */
void DrawDistance_Set(DrawDistance distance, s32 fog, s32 haze);

#endif /* DRAW_DISTANCE_H */
