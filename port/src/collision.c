#include "collision.h"

#include <stdint.h>

#include "kernel_memory.h"
#include "native.h"
#include "scratchpad.h"

/* The game overlay's functions: the height of the ground, the test of a move, and the cell at a place. */
#define GROUND_HEIGHT 0x800B13FC
#define TEST_MOVE 0x800B18A4
#define CELL_AT 0x800B1338

/* How the move test starts, by which the game overlay is known to be in. */
static const OverlayCode gTestMoveCode = {4, 0x27DEC245};

/* The bit of the move test's result that says something stops the move. */
#define MOVE_STOPPED 0x80000000

/* The queries' bit for the player's kind of object: what stops him stops the camera. */
#define PLAYER_OBJECTS 0x1

/* The queries' bit for gObjects10's kind of object, which the buster's shots are. */
#define SHOT_OBJECTS 0x4

/* The game's queries take places by their addresses, which have to be in the PS1's RAM. */
#define gQueryPlace (*(WorldPosition *)KERNEL_COLLISION_PLACE)
#define gQueryFrom (*(WorldPosition *)KERNEL_COLLISION_FROM)

/* The part of the scratchpad the queries work in, which the game's code around them may be using. */
typedef struct {
    u8 bytes[0x70];
} QueryWork;

#define gQueryWork SCRATCHPAD_VARIABLE(QueryWork, 0x1F8000C0)

typedef s32 (*GroundHeightQuery)(const WorldPosition *place, const void *reach, s32 drop, s32 objects);
typedef u32 (*MoveQuery)(const WorldPosition *to, const WorldPosition *from, const void *reach, s32 objects);
typedef const Unk1F800088 *(*CellQuery)(s32 x, s32 z);

s32 Collision_InGame(void) {
    return Native_CodeIsInPlace(TEST_MOVE, gTestMoveCode);
}

s32 Collision_IsShut(const WorldPosition *place) {
    QueryWork kept = gQueryWork;
    u32 result;

    gQueryPlace = *place;
    result = ((MoveQuery)(uintptr_t)TEST_MOVE)(&gQueryPlace, &gQueryPlace, NULL, PLAYER_OBJECTS);
    gQueryWork = kept;
    return (result & MOVE_STOPPED) != 0;
}

s32 Collision_StopsShot(const WorldPosition *from, const WorldPosition *to) {
    QueryWork kept = gQueryWork;
    u32 result;

    gQueryFrom = *from;
    gQueryPlace = *to;
    result = ((MoveQuery)(uintptr_t)TEST_MOVE)(&gQueryPlace, &gQueryFrom, NULL, SHOT_OBJECTS);
    gQueryWork = kept;
    return (result & MOVE_STOPPED) != 0;
}

s32 Collision_GroundUnder(const WorldPosition *place) {
    QueryWork kept = gQueryWork;
    s32 height;

    gQueryPlace = *place;
    height = ((GroundHeightQuery)(uintptr_t)GROUND_HEIGHT)(&gQueryPlace, NULL, 0, PLAYER_OBJECTS);
    gQueryWork = kept;
    return height;
}

s32 Collision_InEmptyCell(const WorldPosition *place) {
    const Unk1F800088 *cell = ((CellQuery)(uintptr_t)CELL_AT)(FIXED_WHOLE(place->x), FIXED_WHOLE(place->z));

    return cell != NULL && !(cell->unk0 & CELL_HAS_GROUND);
}
