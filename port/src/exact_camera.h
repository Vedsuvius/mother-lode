#ifndef EXACT_CAMERA_H
#define EXACT_CAMERA_H

#include "common.h"
#include "psyq/libgte.h"

/*
 * The game aims its camera from a place in whole units of its world, at
 * angles in whole 4096ths of a turn, and keeps its matrix in 4096ths. The
 * rounding moves the scene by up to most of a PS1 pixel, by a different
 * amount each frame as the camera moves: hidden in the PS1's own rounding
 * to whole pixels, but at higher resolutions the scene shakes. The port
 * wraps the game's functions that aim the camera: each runs as it is, and
 * then the port aims an exact camera the same way, without the rounding.
 * The GTE keeps where the exact camera sees each position it projects
 * (precision.h).
 *
 * The game draws the player and the objects with models from the whole
 * units their places round down to, and the camera follows the player from
 * there too. The exact camera follows the player from its place, and they
 * are drawn at their places.
 *
 * A jointed model's bones are placed one from another in whole units, and
 * each part of the model is drawn from its bone combined with the camera,
 * which the game rounds again: as the model moves, the parts step against
 * each other at their joints, each by its own rounding. While the player or
 * a jointed object is drawn, the GTE sees each part from where its bone is
 * without the rounding.
 */

/*
 * A camera: the rotation that turns a point of the world, from where the
 * camera is, into the camera's view, and that place, in the camera's units.
 */
typedef struct CameraPose {
    double rotation[3][3];
    double place[3];
} CameraPose;

/* Wraps the game's functions that aim the camera and draw the player and the objects. */
void ExactCamera_Init(void);

/* The exact camera now; FALSE if there is none for the game's camera now. */
s32 ExactCamera_Pose(CameraPose *pose);

/*
 * Where in the world, in the camera's units, the point is that the game's
 * camera now sees at `view`; FALSE if the game has no camera yet.
 */
s32 ExactCamera_WorldFromGame(const double view[3], double world[3]);

/* Where in the world the point is that the exact camera sees at `exact_view`, while there is an exact camera. */
void ExactCamera_WorldFromExact(const double exact_view[3], double world[3]);

/*
 * Where the exact camera sees what the game's camera sees at `view`, both
 * in the camera's space; FALSE if there is no exact camera for the camera
 * the game has now.
 */
s32 ExactCamera_See(const double view[3], double exact_view[3]);

/*
 * Where the game's camera sees `vertex` of a part of the jointed model
 * being drawn, without rounding, if the GTE's matrix `combined` is that
 * part's bone combined with the camera as the game rounds it; FALSE,
 * leaving `view` as it is, if it isn't.
 */
s32 ExactCamera_SeePart(const MATRIX *combined, const s32 vertex[3], double view[3]);

#endif /* EXACT_CAMERA_H */
