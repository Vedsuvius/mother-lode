#include "camera_collision.h"

#include <math.h>
#include <stdint.h>

#include "collision.h"
#include "geometry.h"
#include "gpu.h"
#include "gte.h"
#include "scratchpad.h"
#include "settings.h"
#include "symbols.h"
#include "widescreen.h"

/*
 * Following the player, the game puts the camera some 700 units back from
 * a point above him (Camera_Follow), wherever that is, through a wall and
 * out of the room if he is near one. Walls are drawn from one side, so
 * they don't hide him, and in a small room the camera outside looks down
 * into it, as the game means. But looking across the floor, as in the
 * Abandoned Mine boss's arena, it sees past the floor's edge to where
 * nothing is drawn, and a corner of the picture is black. With
 * camera_collision, where a bottom corner of the picture doesn't show the
 * floor (CameraCollision_SeesFloorAt), and the camera is behind a wall,
 * something shutting the way back to it from the point it looks at
 * (Collision_IsShut), it comes nearer, at the same angles, as far back as
 * it can be with both bottom corners showing the floor. Behind no wall,
 * the edge it sees past is the ground's own, as at the sea. With room
 * again, it goes back a little at a time rather than jump.
 */

/* How far apart the places tested along the way back from the point the camera looks at are. */
#define TEST_STEP 16

/* The nearest the camera comes: nearer, Mega Man fills the picture. */
#define NEAREST 128

/* How many times the distances it can be at are halved, to find the farthest within a few units. */
#define DISTANCE_HALVINGS 7

/* How much further back the camera goes in a frame, once there is room again: a guess. */
#define MOST_STEP_BACK 64

/* How far above the floor a bottom corner's place is tested, so that ground a little higher counts. */
#define FLOOR_LIFT 32

/* A WorldPosition's fraction, below its whole units. */
#define FIXED_FRACTION_BITS 16

#define RADIANS_PER_ANGLE (2 * M_PI / ANGLES)

typedef void (*Orbit)(VECTOR *target, s32 distance, s32 yaw, s32 pitch, s32 roll);

/* The game's Camera_Orbit, called by its address, so that the exact camera's own runs too (exact_camera.c). */
static Orbit gGameOrbit;

/* How far back the camera was placed following the player, and in which frame, if it was. */
static s32 gPlaced;
static s32 gLastDistance;
static u16 gLastFrame;

/* A coordinate of a WorldPosition, from whole units. */
static s32 CameraCollision_Fixed(double whole) {
    return (s32)((u32)lround(whole) << FIXED_FRACTION_BITS);
}

static WorldPosition CameraCollision_WorldPosition(const double place[3]) {
    WorldPosition position;

    position.x = CameraCollision_Fixed(place[0]);
    position.y = CameraCollision_Fixed(place[1]);
    position.z = CameraCollision_Fixed(place[2]);
    return position;
}

/* Where the camera is `distance` back from the point it looks at, at its angles, as Camera_Orbit puts it. */
static void CameraCollision_PlaceBack(const Camera *camera, s32 distance, double place[3]) {
    double yaw = camera->view.yaw * RADIANS_PER_ANGLE;
    double pitch = camera->view.pitch * RADIANS_PER_ANGLE;

    place[0] = camera->target.vx - distance * sin(yaw) * cos(pitch);
    place[1] = camera->target.vy - distance * sin(pitch);
    place[2] = camera->target.vz - distance * cos(yaw) * cos(pitch);
}

/*
 * Whether something shuts the way back from the point the camera looks at
 * to where it is, once it was open: a wall is in it. What shuts the point
 * itself, where Mega Man is, isn't a wall between them, as at the shore of
 * stage 17, where the point is in a shape of the ground he stands on.
 */
static s32 CameraCollision_BehindWall(const Camera *camera) {
    double place[3];
    WorldPosition position;
    s32 was_open = FALSE;
    s32 distance;

    for (distance = 0; distance <= camera->view.distance; distance += TEST_STEP) {
        CameraCollision_PlaceBack(camera, distance, place);
        position = CameraCollision_WorldPosition(place);
        if (!Collision_IsShut(&position)) {
            was_open = TRUE;
        } else if (was_open) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Whether, from `place`, the bottom corner of the picture `side` (-1 left,
 * 1 right) shows the floor `floor_y` is on, at the place it sees at that
 * height. Not if that is in a cell with no ground, which nothing draws, as
 * past the edge of the Abandoned Mine boss's arena; nor if the ground
 * there is higher than the camera: a wall's shape counts as ground, its
 * top, as a chest's does, and one above the camera, seen from it, is a
 * wall seen from behind, which isn't drawn, where a chest in a small room
 * has its top below the camera, which looks down on it. No ground at all
 * in a cell that has some, as the sea at stage 17's shore, is drawn all
 * the same. The way to the place is the corner's place in the camera's
 * view, at the screen's distance, turned into the world by the camera's
 * matrix, the same at any distance back. In widescreen the view is wider
 * by as much as the GTE projects narrower.
 */
static s32 CameraCollision_SeesFloorAt(const double place[3], s32 floor_y, s32 side) {
    const MATRIX *matrix = &D_1F800014;
    double view[3] = {side * (gGpuDisplay.width / 2.0) / Widescreen_MakingScale(), gGpuDisplay.height / 2.0,
                      (u16)Gte_ReadControl(GTE_CONTROL_H)};
    double way[3];
    double reach;
    double seen[3];
    WorldPosition position;
    s32 ground;
    u32 i;

    for (i = 0; i < 3; i++) {
        way[i] = (matrix->m[0][i] * view[0] + matrix->m[1][i] * view[1] + matrix->m[2][i] * view[2]) / ONE;
    }
    /* Looking level or up, the corner shows no floor to see past. */
    if (way[1] <= 0) {
        return TRUE;
    }
    reach = (floor_y - place[1]) / way[1];
    seen[0] = place[0] + reach * way[0];
    seen[1] = floor_y - FLOOR_LIFT;
    seen[2] = place[2] + reach * way[2];
    position = CameraCollision_WorldPosition(seen);
    if (Collision_InEmptyCell(&position)) {
        return FALSE;
    }
    ground = Collision_GroundUnder(&position);
    return ground == NO_GROUND || ground >= place[1];
}

/* Whether the camera, `distance` back, sees past the floor at a bottom corner of the picture. */
static s32 CameraCollision_SeesPastFloor(const Camera *camera, s32 distance, s32 floor_y) {
    double place[3];

    CameraCollision_PlaceBack(camera, distance, place);
    return !CameraCollision_SeesFloorAt(place, floor_y, -1) || !CameraCollision_SeesFloorAt(place, floor_y, 1);
}

/*
 * How far back the camera is to be: as the game placed it, unless it sees
 * past the floor from behind a wall; then the farthest it can be with the
 * floor at both bottom corners, or NEAREST if it can be at none.
 */
static s32 CameraCollision_Distance(const Camera *camera, const Object00 *player) {
    s32 floor_y = FIXED_WHOLE(player->object.position.y);
    s32 nearer = NEAREST;
    s32 further = camera->view.distance;
    s32 i;

    if (further <= nearer || !CameraCollision_SeesPastFloor(camera, further, floor_y)
        || !CameraCollision_BehindWall(camera)) {
        return further;
    }
    if (CameraCollision_SeesPastFloor(camera, nearer, floor_y)) {
        return nearer;
    }
    for (i = 0; i < DISTANCE_HALVINGS; i++) {
        s32 middle = (nearer + further) / 2;

        if (CameraCollision_SeesPastFloor(camera, middle, floor_y)) {
            further = middle;
        } else {
            nearer = middle;
        }
    }
    return nearer;
}

void CameraCollision_StopAtWalls(Camera *camera, const Object00 *player) {
    s32 distance;
    VECTOR previous_position;

    if (!gSettings.camera_collision || !Collision_InGame()) {
        gPlaced = FALSE;
        return;
    }
    distance = CameraCollision_Distance(camera, player);
    if (gPlaced && gFrameCount == (u16)(gLastFrame + 1)) {
        distance = MIN(distance, gLastDistance + MOST_STEP_BACK);
    }
    gPlaced = TRUE;
    gLastDistance = distance;
    gLastFrame = gFrameCount;
    if (distance >= camera->view.distance) {
        return;
    }
    /* Camera_Orbit takes where the camera was from where it is, which is where Camera_Follow just put it. */
    previous_position = camera->previous_position;
    gGameOrbit(&camera->target, distance, camera->view.yaw, camera->view.pitch, camera->view.roll);
    camera->previous_position = previous_position;
}

void CameraCollision_Init(void) {
    gGameOrbit = (Orbit)(uintptr_t)Symbols_AddressOf("Camera_Orbit");
}
