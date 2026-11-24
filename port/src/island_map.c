#include "island_map.h"

#include "bridge.h"
#include "memory.h"
#include "native.h"
#include "part_motion.h"
#include "scratchpad.h"

/* The overlay's func_800E8AAC, which draws the places and the cursor, and how it starts. */
#define DRAW_PLACES 0x800E8AAC
static const OverlayCode gDrawPlacesCode = {3, 0xF2936BC1};

/* Its func_800E8D50, which draws the map's tiles, and how it starts. */
#define DRAW_TILES 0x800E8D50
static const OverlayCode gDrawTilesCode = {3, 0xF69ECAFD};

static PartHistory gPlaces;
static PartHistory gTiles;

/* Runs the game's function at `address`, which draws a part of the map, and follows what it drew. */
static void IslandMap_DrawFollowed(u32 address, PartHistory *history) {
    u32 start = Memory_GameAddress(gNextPrimitive);

    Bridge_CallReplaced(address);
    PartMotion_Follow(history, address, start, Memory_GameAddress(gNextPrimitive));
}

static void IslandMap_DrawPlaces(void) {
    IslandMap_DrawFollowed(DRAW_PLACES, &gPlaces);
}

static void IslandMap_DrawTiles(void) {
    IslandMap_DrawFollowed(DRAW_TILES, &gTiles);
}

void IslandMap_Init(void) {
    Native_RegisterInOverlay(DRAW_PLACES, NATIVE_FUNCTION(IslandMap_DrawPlaces), gDrawPlacesCode);
    Native_RegisterInOverlay(DRAW_TILES, NATIVE_FUNCTION(IslandMap_DrawTiles), gDrawTilesCode);
}
