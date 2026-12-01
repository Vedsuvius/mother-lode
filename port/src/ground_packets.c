#include "ground_packets.h"

#include "bridge.h"
#include "memory.h"
#include "native.h"
#include "packet_areas.h"

/*
 * D_80078B90 and D_80078BA0, in the game's executable: the ground's ways
 * of drawing its cells, and its tiles, one of each for each of
 * D_1F80009B's ways of drawing the ground, which Ground_Draw picks by each
 * frame.
 */
#define CELL_DRAWERS 0x80078B90
#define TILE_DRAWERS 0x80078BA0
#define DRAWERS 4

/*
 * Room for a frame's cells' packets: for every cell of the largest room
 * there can be, as all of a room can be drawn. An area's ground is loaded
 * into 0x24000 bytes (AREA_GROUND_FIRST, capcom_8002303C.c), 12 a cell, so
 * a room has at most 12288 cells; split, a cell is drawn as four POLY_GT4s
 * of 52 bytes. In a field of 46 by 46 cells, drawn to its far edges, the
 * most a frame took as the camera turned round was 153000 bytes.
 */
#define CELLS_MOST 12288
#define SPLIT_CELL_BYTES (4 * 52)
#define CELL_PACKETS_SIZE (CELLS_MOST * SPLIT_CELL_BYTES)

/*
 * Room for a frame's tiles' packets: drawn to its far edges, the town took
 * at most 11600 bytes, and that field 21400; the game has 139000 for the
 * whole of a frame.
 */
#define TILE_PACKETS_SIZE 0x40000

static PacketAreas gCellPackets;
static PacketAreas gTilePackets;

/* Runs the drawer the game called, with its packets in an area of the port's. */
static void GroundPackets_Draw(PacketAreas *areas) {
    u32 drawer = Native_CalledAddress();

    PacketAreas_Enter(areas);
    Bridge_CallReplaced(drawer);
    PacketAreas_Leave(areas);
}

static void GroundPackets_DrawCells(void) {
    GroundPackets_Draw(&gCellPackets);
}

static void GroundPackets_DrawTiles(void) {
    GroundPackets_Draw(&gTilePackets);
}

s32 GroundPackets_Holds(const u32 *packet) {
    return PacketAreas_Holds(&gCellPackets, packet) || PacketAreas_Holds(&gTilePackets, packet);
}

void GroundPackets_Init(void) {
    const u32 *cell_drawers = Memory_HostAddress(CELL_DRAWERS);
    const u32 *tile_drawers = Memory_HostAddress(TILE_DRAWERS);
    u32 i;

    PacketAreas_Take(&gCellPackets, "the ground's cells", CELL_PACKETS_SIZE);
    PacketAreas_Take(&gTilePackets, "the ground's tiles", TILE_PACKETS_SIZE);
    for (i = 0; i < DRAWERS; i++) {
        Native_Register(cell_drawers[i], NATIVE_FUNCTION(GroundPackets_DrawCells));
        Native_Register(tile_drawers[i], NATIVE_FUNCTION(GroundPackets_DrawTiles));
    }
}
