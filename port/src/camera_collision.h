#ifndef CAMERA_COLLISION_H
#define CAMERA_COLLISION_H

#include "camera.h"
#include "object.h"

/* Finds the game's Camera_Orbit, which the camera is placed again with. */
void CameraCollision_Init(void);

/*
 * With the setting camera_collision, places the camera following the
 * player again, short of a wall between him and where Camera_Follow has
 * just put it, if it sees past the floor from there (see
 * camera_collision.c). exact_camera.c, which runs Camera_Follow, calls it.
 */
void CameraCollision_StopAtWalls(Camera *camera, const Object00 *player);

#endif /* CAMERA_COLLISION_H */
