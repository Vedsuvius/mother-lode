#include "haze.h"

#include <stdint.h>

#include "bridge.h"
#include "memory.h"
#include "native.h"
#include "scratchpad.h"

/*
 * How many entries a table of haze levels can be read at: the deepest a
 * depth can be over 128, and a little more, as the player's is read 0x100
 * further on.
 */
#define LEVELS_MOST 0x204

/* The levels of a room's table: one for each 128 of the 4096 entries of the game's own ordering table. */
#define ROOM_LEVELS 32

/* D_1F80009B's bit for the ways of drawing the ground that the GTE's depth cueing fogs: the ruins'. */
#define GROUND_FOGGED 0x1

/* A table of level 0 for every depth, in the port's memory, where the game's code can read it. */
static s32 *gUnhazed;

/*
 * The room's table, and its last level on at every depth past it, which
 * the game never draws to but the port's deeper ordering table lets it
 * (world_table.h).
 */
static s32 *gRoomLevels;

/* Whether far things are hazed, as Haze_Set was last told. */
static s32 gHaze = TRUE;

/* The game's routine that sets up a part of an area, its table of haze levels with it. */
#define SET_UP_AREA_PART 0x8002680C

static void Haze_TakeRoomTable(const s32 *room_table) {
    u32 i;

    for (i = 0; i < LEVELS_MOST; i++) {
        gRoomLevels[i] = room_table[MIN(i, ROOM_LEVELS - 1)];
    }
}

/*
 * Whatever D_1F8000A8 holds that isn't one of the port's tables, the game
 * has set since the port last put one there, as it sets up a room. Until
 * the game first sets up a room, it holds no table.
 */
void Haze_Set(s32 haze) {
    s32 hazes_here = haze || (D_1F80009B & GROUND_FOGGED);

    gHaze = haze;

    if (D_1F8000A8 != gUnhazed && D_1F8000A8 != gRoomLevels) {
        if (!Memory_IsRam((uintptr_t)D_1F8000A8)) {
            return;
        }
        Haze_TakeRoomTable(D_1F8000A8);
    }
    D_1F8000A8 = hazes_here ? gRoomLevels : gUnhazed;
}

/*
 * The game sets up a part of an area and draws it in the same frame: the
 * port's table goes back at once. On the train across Calinca's tundra the
 * game sets one up each time the ground starts over, and left to the next
 * vblank, the whole of the ground was hazed for a frame each time.
 */
static u32 Haze_SetUpAreaPart(void) {
    u32 result = Bridge_CallReplaced(SET_UP_AREA_PART);

    Haze_Set(gHaze);
    return result;
}

void Haze_Init(void) {
    gUnhazed = Memory_TakePortMemory(LEVELS_MOST * sizeof(s32));
    gRoomLevels = Memory_TakePortMemory(LEVELS_MOST * sizeof(s32));
    Native_Register(SET_UP_AREA_PART, NATIVE_FUNCTION(Haze_SetUpAreaPart));
}
