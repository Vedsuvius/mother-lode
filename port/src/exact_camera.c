#include "exact_camera.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "animation.h"
#include "bridge.h"
#include "camera.h"
#include "camera_collision.h"
#include "geometry.h"
#include "gte.h"
#include "memory.h"
#include "native.h"
#include "object.h"
#include "scratchpad.h"
#include "symbols.h"

/*
 * How far the game's camera can be from the exact camera aimed as the game
 * aimed it, and still be that camera, rounded: in its rotation's numbers,
 * and in the camera's units for its place. The game's sines are 4096ths,
 * and it rounds the place down twice in working it out.
 */
#define MOST_ROTATION_ROUNDING (4.0 / ONE)
#define MOST_PLACE_ROUNDING 8.0
/*
 * The least a camera's rotation's determinant can be for it to have an
 * inverse: a rotation's is 1, and the game's camera is all zeros until the
 * game sets one up. A guess at where a matrix stops being a camera's.
 */
#define LEAST_DETERMINANT (1.0 / ONE)

/* A place's whole units, which FIXED_WHOLE takes, are above its 16 bits of fraction. */
#define FIXED_FRACTION_BITS 16
#define FIXED_FRACTION_MASK 0xFFFF

/*
 * The game turns a vector by a matrix with MVMVA, which shifts its sums down
 * by this, rounding down, to 4096ths again: as its drawers combine a bone
 * with the camera, and as Object_BuildBonesFrom places a bone from the one
 * it hangs from. A combined rotation's numbers go through IR1-3, which
 * saturate to 16 bits.
 */
#define MVMVA_SHIFT 12
#define IR_MIN -0x8000
#define IR_MAX 0x7FFF

/* The player's model is in eighths of the world's units: Player_BuildBone shifts places down by this. */
#define PLAYER_EIGHTHS_SHIFT 3
#define PLAYER_EIGHTHS (1 << PLAYER_EIGHTHS_SHIFT)

/* How far an exact place can be from the game's, in whole units, for the game's to be it rounded. */
#define WHOLE_UNIT_ROUNDING 1

/*
 * How Camera_Orbit aims the camera: at what, in the world's units, from how
 * far, and at what angles, in 4096ths of a turn. The game's are whole.
 */
typedef struct Aim {
    double target[3];
    double distance;
    double yaw;
    double pitch;
    double roll;
} Aim;

/* The exact camera, and the game's camera it stands in for. */
typedef struct ExactCamera {
    s32 aimed;                 /* whether the rest is for the game's camera in `game` */
    MATRIX game;               /* the game's camera, as it put it in D_1F800014 */
    u8 shift;                  /* D_1F8000B5: the camera's units are the world's, shifted left by it */
    Aim game_aim;              /* what the game aimed the camera with */
    double game_inverse[3][3]; /* undoes the game camera's rotation */
    double rotation[3][3];     /* the exact camera's */
    double place[3];           /* where the exact camera is, in the camera's units */
    double correction[3][3];   /* turns the game camera's view of a point toward the exact camera's... */
    double offset[3];          /* ...which is this much further */
    double drawn_offset[3];    /* added to the view while an object is drawn at its exact place */
} ExactCamera;

/*
 * A part of the jointed model being drawn: its bone combined with the
 * game's camera, rounded as the game's drawers round it, by which the part
 * is found, and the same without rounding, from the bone's exact place,
 * which takes a vertex of the part to where the game's camera sees it.
 */
typedef struct Part {
    MATRIX combined;
    double rotation[3][3];
    double translation[3];
} Part;

static ExactCamera gExactCamera;
/*
 * The game's camera as ExactCamera_TakeApart last found it, taken apart
 * into the inverse of its rotation and its place, which every point
 * projected is taken back into the world with. `invertible` is FALSE until
 * the game has a camera: a rotation of all zeros has no inverse.
 */
static MATRIX gTakenApart;
static double gTakenApartInverse[3][3];
static double gTakenApartPlace[3];
static s32 gTakenApartInvertible;
/* The parts of the jointed model being drawn, while one is: one for each of its bones. */
static Part gParts[OBJECT_BONES];
static u32 gPartCount;
static u32 gOrbitAddress;
static u32 gLookAtAddress;
static u32 gFollowAddress;
static u32 gPlayerDrawAddress;
static u32 gDrawBonedAddress;
static u32 gDrawRigidAddress;
static u32 gPlayerAddress;
static u32 gBoneGroupsAddress;

static double ExactCamera_Radians(double angle) {
    return angle * 2 * M_PI / ANGLES;
}

static double ExactCamera_Angle(double radians) {
    return radians * ANGLES / (2 * M_PI);
}

static void ExactCamera_Multiply(const double a[3][3], const double b[3][3], double product[3][3]) {
    u32 row;
    u32 column;

    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            product[row][column] = a[row][0] * b[0][column] + a[row][1] * b[1][column] + a[row][2] * b[2][column];
        }
    }
}

static void ExactCamera_Apply(const double matrix[3][3], const double vector[3], double result[3]) {
    u32 row;

    for (row = 0; row < 3; row++) {
        result[row] = matrix[row][0] * vector[0] + matrix[row][1] * vector[1] + matrix[row][2] * vector[2];
    }
}

/* The inverse of a matrix, as its cofactors over its determinant. */
static void ExactCamera_Invert(const double matrix[3][3], double inverse[3][3]) {
    double determinant;
    u32 row;
    u32 column;

    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            /* The cofactor of the element at (column, row), from the rows and columns after it, wrapping round. */
            const double *a = matrix[(column + 1) % 3];
            const double *b = matrix[(column + 2) % 3];

            inverse[row][column] = a[(row + 1) % 3] * b[(row + 2) % 3] - a[(row + 2) % 3] * b[(row + 1) % 3];
        }
    }
    determinant = matrix[0][0] * inverse[0][0] + matrix[0][1] * inverse[1][0] + matrix[0][2] * inverse[2][0];
    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            inverse[row][column] /= determinant;
        }
    }
}

/*
 * The camera's rotation for an aim, as Camera_Orbit makes it: libgte's
 * RotMatrixYXZ, which turns about y by the yaw, about x by the pitch the
 * other way and about z by the roll, transposed, as the camera turns the
 * world against its own turn. The order and directions match the game's
 * matrices; with no roll seen, roll's place in the order is a guess, which
 * ExactCamera_TakeGameCamera checks.
 */
static void ExactCamera_Rotation(const Aim *aim, double rotation[3][3]) {
    double yaw = ExactCamera_Radians(aim->yaw);
    double pitch = ExactCamera_Radians(-aim->pitch);
    double roll = ExactCamera_Radians(aim->roll);
    const double about_y[3][3] = {{cos(yaw), 0, sin(yaw)}, {0, 1, 0}, {-sin(yaw), 0, cos(yaw)}};
    const double about_x[3][3] = {{1, 0, 0}, {0, cos(pitch), -sin(pitch)}, {0, sin(pitch), cos(pitch)}};
    const double about_z[3][3] = {{cos(roll), -sin(roll), 0}, {sin(roll), cos(roll), 0}, {0, 0, 1}};
    double turn[3][3];
    double camera_turn[3][3];
    u32 row;
    u32 column;

    ExactCamera_Multiply(about_y, about_x, turn);
    ExactCamera_Multiply(turn, about_z, camera_turn);
    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            rotation[row][column] = camera_turn[column][row];
        }
    }
}

/* Where the camera is for an aim, in the camera's units: back from the target, the way the yaw and pitch face. */
static void ExactCamera_Place(const Aim *aim, u8 shift, double place[3]) {
    double yaw = ExactCamera_Radians(aim->yaw);
    double pitch = ExactCamera_Radians(aim->pitch);
    double units = 1 << shift;

    place[0] = (aim->target[0] - aim->distance * sin(yaw) * cos(pitch)) * units;
    place[1] = (aim->target[1] - aim->distance * sin(pitch)) * units;
    place[2] = (aim->target[2] - aim->distance * cos(yaw) * cos(pitch)) * units;
}

static s32 ExactCamera_SameMatrix(const MATRIX *a, const MATRIX *b) {
    return memcmp(a->m, b->m, sizeof(a->m)) == 0 && memcmp(a->t, b->t, sizeof(a->t)) == 0;
}

/* Whether the game's camera is still `camera`. */
static s32 ExactCamera_GameCameraIs(const MATRIX *camera) {
    return ExactCamera_SameMatrix(&D_1F800014, camera);
}

/*
 * Where a camera of the game's is, in the camera's units, from its
 * rotation's inverse: the place it sees at its origin.
 */
static void ExactCamera_PlaceOf(const MATRIX *camera, const double inverse[3][3], double place[3]) {
    const double translation[3] = {camera->t[0], camera->t[1], camera->t[2]};
    u32 i;

    ExactCamera_Apply(inverse, translation, place);
    for (i = 0; i < 3; i++) {
        place[i] = -place[i];
    }
}

/* Where the game's camera that the exact camera stands in for is. */
static void ExactCamera_GamePlace(const ExactCamera *camera, double place[3]) {
    ExactCamera_PlaceOf(&camera->game, camera->game_inverse, place);
}

/*
 * Aims the exact camera, and works out what takes the game camera's view to
 * it. The game's camera, with rotation G at place g, sees a point w at
 * G (w - g), so a view v is of the point G^-1 v + g, which the exact camera,
 * with rotation R at place p, sees at (R G^-1) v + R (g - p).
 */
static void ExactCamera_Aim(ExactCamera *camera, const Aim *aim) {
    double game_place[3];
    double between[3];
    u32 i;

    ExactCamera_Rotation(aim, camera->rotation);
    ExactCamera_Place(aim, camera->shift, camera->place);
    ExactCamera_GamePlace(camera, game_place);
    ExactCamera_Multiply(camera->rotation, camera->game_inverse, camera->correction);
    for (i = 0; i < 3; i++) {
        between[i] = game_place[i] - camera->place[i];
    }
    ExactCamera_Apply(camera->rotation, between, camera->offset);
}

/* Whether the exact camera, aimed as the game aimed its camera, is that camera but for the game's rounding. */
static s32 ExactCamera_IsGameCamera(const ExactCamera *camera) {
    double game_place[3];
    u32 row;
    u32 column;

    ExactCamera_GamePlace(camera, game_place);
    for (row = 0; row < 3; row++) {
        if (fabs(camera->place[row] - game_place[row]) > MOST_PLACE_ROUNDING) {
            return FALSE;
        }
        for (column = 0; column < 3; column++) {
            if (fabs(camera->rotation[row][column] - camera->game.m[row][column] / (double)ONE)
                > MOST_ROTATION_ROUNDING) {
                return FALSE;
            }
        }
    }
    return TRUE;
}

/*
 * Takes the camera the game has just aimed with `aim`, and aims the exact
 * camera the same way, if the game's camera is the one that aim gives but
 * for the rounding: otherwise it isn't one the port knows how to aim, and
 * there is no exact camera.
 */
static void ExactCamera_TakeGameCamera(const Aim *aim) {
    ExactCamera *camera = &gExactCamera;
    double game_rotation[3][3];
    u32 row;
    u32 column;

    camera->game = D_1F800014;
    camera->shift = D_1F8000B5;
    camera->game_aim = *aim;
    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            game_rotation[row][column] = camera->game.m[row][column] / (double)ONE;
        }
    }
    ExactCamera_Invert(game_rotation, camera->game_inverse);
    ExactCamera_Aim(camera, aim);
    camera->aimed = ExactCamera_IsGameCamera(camera);
}

/* Whether there is an exact camera for the camera the game has now. */
static s32 ExactCamera_IsAimed(void) {
    return gExactCamera.aimed && ExactCamera_GameCameraIs(&gExactCamera.game);
}

/* Aims the exact camera with `aim`, the game's own without its rounding, if it has the game's camera still. */
static void ExactCamera_Refine(const Aim *aim) {
    if (ExactCamera_IsAimed()) {
        ExactCamera_Aim(&gExactCamera, aim);
    }
}

/* How far a place is past the whole units the game rounds it down to, in the camera's units. */
static void ExactCamera_Fraction(const WorldPosition *position, u8 shift, double fraction[3]) {
    const s32 coordinates[3] = {position->x, position->y, position->z};
    u32 i;

    for (i = 0; i < 3; i++) {
        fraction[i] = ldexp(coordinates[i] & FIXED_FRACTION_MASK, shift - FIXED_FRACTION_BITS);
    }
}

static void ExactCamera_Orbit(VECTOR *target, s32 distance, s32 yaw, s32 pitch, s32 roll) {
    const Aim aim = {{target->vx, target->vy, target->vz}, distance, yaw, pitch, roll};

    Bridge_CallReplaced(gOrbitAddress);
    ExactCamera_TakeGameCamera(&aim);
}

/*
 * Camera_LookAt aims the camera at the angles between two places, which it
 * rounds to whole 4096ths of a turn, from the distance between them along
 * the ground; the exact camera takes them as they are.
 */
static void ExactCamera_LookAt(VECTOR *target, VECTOR *eye) {
    double across = eye->vx - target->vx;
    double up = eye->vy - target->vy;
    double along = eye->vz - target->vz;
    double ground = sqrt(across * across + along * along);
    const Aim aim = {
        {target->vx, target->vy, target->vz},
        ground,
        ExactCamera_Angle(atan2(across, along)) + ANGLES / 2,
        -ExactCamera_Angle(atan2(up, ground)),
        0,
    };

    Bridge_CallReplaced(gLookAtAddress);
    ExactCamera_Refine(&aim);
}

/*
 * Camera_Follow aims the camera from the whole unit the player's place
 * rounds down to; the exact camera doesn't. The camera can be placed again
 * short of a wall first (camera_collision.h).
 */
static void ExactCamera_Follow(Camera *game_camera, Object00 *player) {
    ExactCamera *camera = &gExactCamera;
    double fraction[3];
    Aim aim;
    u32 i;

    Bridge_CallReplaced(gFollowAddress);
    CameraCollision_StopAtWalls(game_camera, player);
    aim = camera->game_aim;
    ExactCamera_Fraction(&player->object.position, 0, fraction);
    for (i = 0; i < 3; i++) {
        aim.target[i] += fraction[i];
    }
    ExactCamera_Refine(&aim);
}

static void ExactCamera_Coordinates(const SVECTOR *vector, s32 coordinates[3]) {
    coordinates[0] = vector->vx;
    coordinates[1] = vector->vy;
    coordinates[2] = vector->vz;
}

/* A row of a matrix times a vector, before MVMVA shifts the sum down. */
static s64 ExactCamera_RowTimes(const MATRIX *matrix, u32 row, const s32 vector[3]) {
    return (s64)matrix->m[row][0] * vector[0] + (s64)matrix->m[row][1] * vector[1]
         + (s64)matrix->m[row][2] * vector[2];
}

/* As ExactCamera_RowTimes, for a vector with fractions. */
static double ExactCamera_RowTimesExact(const MATRIX *matrix, u32 row, const double vector[3]) {
    return matrix->m[row][0] * vector[0] + matrix->m[row][1] * vector[1] + matrix->m[row][2] * vector[2];
}

/*
 * Adds a part to the jointed model being drawn: a bone, `matrix` at
 * `place`, which the game rounded from `exact_place`, combined with the
 * game's camera as the game's drawers combine them.
 */
static void ExactCamera_AddPart(const MATRIX *matrix, const SVECTOR *place, const double exact_place[3]) {
    const MATRIX *camera = &D_1F800014;
    Part *part = &gParts[gPartCount++];
    s32 coordinates[3];
    s32 bone_column[3];
    s64 sum;
    u32 row;
    u32 column;

    for (column = 0; column < 3; column++) {
        for (row = 0; row < 3; row++) {
            bone_column[row] = matrix->m[row][column];
        }
        for (row = 0; row < 3; row++) {
            sum = ExactCamera_RowTimes(camera, row, bone_column);
            part->combined.m[row][column] = MAX(IR_MIN, MIN(sum >> MVMVA_SHIFT, IR_MAX));
            part->rotation[row][column] = sum / ((double)ONE * ONE);
        }
    }
    ExactCamera_Coordinates(place, coordinates);
    for (row = 0; row < 3; row++) {
        sum = ExactCamera_RowTimes(camera, row, coordinates);
        part->combined.t[row] = camera->t[row] + (s32)(sum >> MVMVA_SHIFT);
        part->translation[row] = camera->t[row] + ExactCamera_RowTimesExact(camera, row, exact_place) / ONE;
    }
}

/* The groups of four bones a jointed object has, in the order Bone_GetGroup counts them. */
static void ExactCamera_BoneGroups(const Object20 *object, const BoneGroup *groups[BONE_GROUPS]) {
    const BoneGroup *pool = Memory_HostAddress(gBoneGroupsAddress);
    u32 count = 0;
    u32 group;

    for (group = 0; group < BONE_GROUPS; group++) {
        if (object->bone_groups & (1u << (BONE_GROUPS - 1 - group))) {
            groups[count++] = &pool[group];
        }
    }
}

static const MATRIX *ExactCamera_BoneMatrix(const BoneGroup *const groups[], u32 bone) {
    return &groups[bone / GROUP_BONES]->matrices[bone % GROUP_BONES];
}

static const SVECTOR *ExactCamera_BonePlace(const BoneGroup *const groups[], u32 bone) {
    return &groups[bone / GROUP_BONES]->positions[bone % GROUP_BONES];
}

/* Whether an exact place is within a unit of a place in whole units, which wrap at 16 bits, on every axis. */
static s32 ExactCamera_IsNear(const double exact[3], const s32 coordinates[3]) {
    u32 i;

    for (i = 0; i < 3; i++) {
        if (abs((s16)((s32)lround(exact[i]) - coordinates[i])) > WHOLE_UNIT_ROUNDING) {
            return FALSE;
        }
    }
    return TRUE;
}

/*
 * Where a jointed object's bones are, finer than the whole units the game
 * keeps: each is where the bone it hangs from is, plus its offset in the
 * skeleton turned by that bone. A bone that isn't near there has been moved
 * by the game, and stays where it says, as do the first and those with no
 * offset.
 */
static void ExactCamera_BonePlaces(const Object20 *object, const BoneGroup *const groups[], double places[][3]) {
    s32 coordinates[3];
    s32 parent_coordinates[3];
    s32 offset[3];
    double from_game_parent[3];
    double turned[3];
    u32 bone;
    u32 i;

    for (bone = 0; bone < object->bones; bone++) {
        ExactCamera_Coordinates(ExactCamera_BonePlace(groups, bone), coordinates);
        for (i = 0; i < 3; i++) {
            places[bone][i] = coordinates[i];
        }
    }
    for (bone = 1; bone < object->bones; bone++) {
        const Bone *entry = &object->bone_table[bone];
        s32 parent = (s8)entry->parent;

        if (entry->joint == 0) {
            continue;
        }
        ExactCamera_Coordinates(ExactCamera_BonePlace(groups, entry->index), coordinates);
        ExactCamera_Coordinates(ExactCamera_BonePlace(groups, parent), parent_coordinates);
        for (i = 0; i < 3; i++) {
            offset[i] = object->skeleton[entry->joint][i];
        }
        for (i = 0; i < 3; i++) {
            turned[i] = ExactCamera_RowTimes(ExactCamera_BoneMatrix(groups, parent), i, offset) / (double)ONE;
            from_game_parent[i] = parent_coordinates[i] + turned[i];
        }
        if (ExactCamera_IsNear(from_game_parent, coordinates)) {
            for (i = 0; i < 3; i++) {
                places[entry->index][i] = places[parent][i] + turned[i];
            }
        }
    }
}

/* Adds a jointed object's bones as parts. */
static void ExactCamera_AddBones(const Object20 *object) {
    const BoneGroup *groups[BONE_GROUPS];
    double places[OBJECT_BONES][3];
    u32 bone;

    ExactCamera_BoneGroups(object, groups);
    ExactCamera_BonePlaces(object, groups, places);
    for (bone = 0; bone < object->bones; bone++) {
        ExactCamera_AddPart(ExactCamera_BoneMatrix(groups, bone), ExactCamera_BonePlace(groups, bone),
                            places[bone]);
    }
}

/*
 * Where one of the player's bones is, finer than whole units: the game's
 * matrix for it holds its place in eighths of a unit past the player's
 * whole place. A bone not near that has been moved, and stays where it says.
 */
static void ExactCamera_PlayerBonePlace(const Object00 *player, u32 bone, double place[3]) {
    const MATRIX *matrix = &player->bone_matrices[bone];
    const s32 whole[3] = {
        FIXED_WHOLE(player->object.position.x) << D_1F8000B5,
        FIXED_WHOLE(player->object.position.y) << D_1F8000B5,
        FIXED_WHOLE(player->object.position.z) << D_1F8000B5,
    };
    s32 coordinates[3];
    u32 i;

    ExactCamera_Coordinates(&player->bone_positions[bone], coordinates);
    for (i = 0; i < 3; i++) {
        place[i] = whole[i] + (matrix->t[i] - whole[i]) / (double)PLAYER_EIGHTHS;
    }
    if (!ExactCamera_IsNear(place, coordinates)) {
        for (i = 0; i < 3; i++) {
            place[i] = coordinates[i];
        }
    }
}

/*
 * The game draws `object` from the whole units its place rounds down to:
 * until ExactCamera_DrawnAtPlace, what it draws is moved on by the rest, so
 * that the object is drawn at its place.
 */
static void ExactCamera_DrawAtPlace(const Object *object) {
    ExactCamera *camera = &gExactCamera;
    double fraction[3];

    if (ExactCamera_IsAimed()) {
        ExactCamera_Fraction(&object->position, camera->shift, fraction);
        ExactCamera_Apply(camera->rotation, fraction, camera->drawn_offset);
    }
}

/* The object is drawn: the parts added for it go with it. */
static void ExactCamera_DrawnAtPlace(void) {
    memset(gExactCamera.drawn_offset, 0, sizeof(gExactCamera.drawn_offset));
    gPartCount = 0;
}

/* Runs the game's function at `address`, which draws `object`, with the object drawn at its place. */
static void ExactCamera_RunAtPlace(u32 address, const Object *object) {
    ExactCamera_DrawAtPlace(object);
    Bridge_CallReplaced(address);
    ExactCamera_DrawnAtPlace();
}

static void ExactCamera_DrawPlayer(void) {
    const Object00 *player = Memory_HostAddress(gPlayerAddress);
    double place[3];
    u32 bone;

    for (bone = 0; bone < PLAYER_BONES; bone++) {
        ExactCamera_PlayerBonePlace(player, bone, place);
        ExactCamera_AddPart(&player->bone_matrices[bone], &player->bone_positions[bone], place);
    }
    ExactCamera_RunAtPlace(gPlayerDrawAddress, &player->object);
}

/* Runs the game's function at `address`, whose drawing of `object` is one model (Gte_StartModel). */
static void ExactCamera_RunModelAtPlace(u32 address, const Object *object) {
    Gte_StartModel();
    ExactCamera_RunAtPlace(address, object);
    Gte_EndModel();
}

static void ExactCamera_DrawBoned(Object20 *object, u8 *animation_data) {
    ExactCamera_AddBones(object);
    ExactCamera_RunModelAtPlace(gDrawBonedAddress, &object->object);
}

static void ExactCamera_DrawRigid(Object *object, u8 *animation_data) {
    ExactCamera_RunModelAtPlace(gDrawRigidAddress, object);
}

/* func_80023434, which Player_Draw calls to draw all the player's parts: they are one model. */
#define DRAW_PLAYER_PARTS 0x80023434

static void ExactCamera_DrawPlayerParts(void) {
    Gte_StartModel();
    Bridge_CallReplaced(DRAW_PLAYER_PARTS);
    Gte_EndModel();
}

void ExactCamera_Init(void) {
    gOrbitAddress = Symbols_AddressOf("Camera_Orbit");
    gLookAtAddress = Symbols_AddressOf("Camera_LookAt");
    gFollowAddress = Symbols_AddressOf("Camera_Follow");
    gPlayerDrawAddress = Symbols_AddressOf("Player_Draw");
    gDrawBonedAddress = Symbols_AddressOf("Object_DrawBoned");
    gDrawRigidAddress = Symbols_AddressOf("Object_DrawRigid");
    gPlayerAddress = Symbols_AddressOf("gPlayer");
    gBoneGroupsAddress = Symbols_AddressOf("gBoneGroups");
    Native_Register(gOrbitAddress, NATIVE_FUNCTION(ExactCamera_Orbit));
    Native_Register(gLookAtAddress, NATIVE_FUNCTION(ExactCamera_LookAt));
    Native_Register(gFollowAddress, NATIVE_FUNCTION(ExactCamera_Follow));
    Native_Register(gPlayerDrawAddress, NATIVE_FUNCTION(ExactCamera_DrawPlayer));
    Native_Register(gDrawBonedAddress, NATIVE_FUNCTION(ExactCamera_DrawBoned));
    Native_Register(gDrawRigidAddress, NATIVE_FUNCTION(ExactCamera_DrawRigid));
    Native_Register(DRAW_PLAYER_PARTS, NATIVE_FUNCTION(ExactCamera_DrawPlayerParts));
}

s32 ExactCamera_See(const double view[3], double exact_view[3]) {
    const ExactCamera *camera = &gExactCamera;
    u32 i;

    if (!ExactCamera_IsAimed()) {
        return FALSE;
    }
    ExactCamera_Apply(camera->correction, view, exact_view);
    for (i = 0; i < 3; i++) {
        exact_view[i] += camera->offset[i] + camera->drawn_offset[i];
    }
    return TRUE;
}

/* The part of the jointed model being drawn that is `combined` once the game has rounded it, or NULL. */
static const Part *ExactCamera_FindPart(const MATRIX *combined) {
    u32 i;

    for (i = 0; i < gPartCount; i++) {
        if (ExactCamera_SameMatrix(&gParts[i].combined, combined)) {
            return &gParts[i];
        }
    }
    return NULL;
}

s32 ExactCamera_SeePart(const MATRIX *combined, const s32 vertex[3], double view[3]) {
    const Part *part = ExactCamera_FindPart(combined);
    const double coordinates[3] = {vertex[0], vertex[1], vertex[2]};
    u32 i;

    if (part == NULL) {
        return FALSE;
    }
    ExactCamera_Apply(part->rotation, coordinates, view);
    for (i = 0; i < 3; i++) {
        view[i] += part->translation[i];
    }
    return TRUE;
}

/* The determinant of a matrix: 1 for a rotation, 0 for one with no inverse. */
static double ExactCamera_Determinant(const double matrix[3][3]) {
    return matrix[0][0] * (matrix[1][1] * matrix[2][2] - matrix[1][2] * matrix[2][1])
         - matrix[0][1] * (matrix[1][0] * matrix[2][2] - matrix[1][2] * matrix[2][0])
         + matrix[0][2] * (matrix[1][0] * matrix[2][1] - matrix[1][1] * matrix[2][0]);
}

/* Takes the game's camera apart, unless it is the one taken apart last (see gTakenApart). */
static void ExactCamera_TakeApart(void) {
    double rotation[3][3];
    u32 row;
    u32 column;

    if (ExactCamera_SameMatrix(&gTakenApart, &D_1F800014)) {
        return;
    }
    gTakenApart = D_1F800014;
    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            rotation[row][column] = gTakenApart.m[row][column] / (double)ONE;
        }
    }
    gTakenApartInvertible = fabs(ExactCamera_Determinant(rotation)) >= LEAST_DETERMINANT;
    if (gTakenApartInvertible) {
        ExactCamera_Invert(rotation, gTakenApartInverse);
        ExactCamera_PlaceOf(&gTakenApart, gTakenApartInverse, gTakenApartPlace);
    }
}

s32 ExactCamera_Pose(CameraPose *pose) {
    if (!ExactCamera_IsAimed()) {
        return FALSE;
    }
    memcpy(pose->rotation, gExactCamera.rotation, sizeof(pose->rotation));
    memcpy(pose->place, gExactCamera.place, sizeof(pose->place));
    return TRUE;
}

/* The game's camera sees a point w at G (w - g), so a view v is of the point G^-1 v + g. */
s32 ExactCamera_WorldFromGame(const double view[3], double world[3]) {
    u32 i;

    ExactCamera_TakeApart();
    if (!gTakenApartInvertible) {
        return FALSE;
    }
    ExactCamera_Apply(gTakenApartInverse, view, world);
    for (i = 0; i < 3; i++) {
        world[i] += gTakenApartPlace[i];
    }
    return TRUE;
}

/* The exact camera's rotation turns one way only, so its transpose undoes it. */
void ExactCamera_WorldFromExact(const double exact_view[3], double world[3]) {
    const ExactCamera *camera = &gExactCamera;
    u32 row;
    u32 column;

    for (column = 0; column < 3; column++) {
        world[column] = camera->place[column];
        for (row = 0; row < 3; row++) {
            world[column] += camera->rotation[row][column] * exact_view[row];
        }
    }
}
