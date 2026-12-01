#ifndef COLLISION_H
#define COLLISION_H

#include "common.h"
#include "object.h"

/*
 * What the port asks of the game's own collision code, which runs from the
 * disc, for the camera (camera_collision.c). Each question is only for
 * while the game overlay is in, and puts back the scratchpad the game's
 * queries work in, for the game's code around it.
 */

/* What Collision_GroundUnder gives if there is no ground under the place. */
#define NO_GROUND 0x7FFF

/* Whether the game overlay is in, whose code the questions are answered by. */
s32 Collision_InGame(void);

/* Whether something would stop the player at a place, as a point. */
s32 Collision_IsShut(const WorldPosition *place);

/* Whether something would stop a shot of the buster's, as a point, moving from one place to the next. */
s32 Collision_StopsShot(const WorldPosition *from, const WorldPosition *to);

/* How high the ground is under a place for the player to stand on; y grows downwards. */
s32 Collision_GroundUnder(const WorldPosition *place);

/*
 * Whether a place is in one of the area's cells that has no ground at all
 * (CELL_HAS_GROUND), so that nothing is drawn there; FALSE off the area's
 * cells.
 */
s32 Collision_InEmptyCell(const WorldPosition *place);

#endif /* COLLISION_H */
