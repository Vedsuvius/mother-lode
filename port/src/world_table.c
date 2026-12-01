#include "world_table.h"

#include "bridge.h"
#include "gte.h"
#include "memory.h"
#include "native.h"
#include "object.h"
#include "primitive.h"
#include "psyq/libgpu.h"
#include "scratchpad.h"
#include "symbols.h"

#define DISPLAY_BUFFERS 2

/* The game's own world table's entries. */
#define GAME_TABLE_ENTRIES 0x1000

/* D_800790A8: the player's ordering table, of PLAYER_TABLE_ENTRIES, for each display buffer. */
#define PLAYER_TABLES 0x800790A8
#define PLAYER_TABLE_ENTRIES 0x200

/* How far the player's table reaches on each side of the player's entry in the world's, and its last entry. */
#define PLAYER_TABLE_REACH 0x100
#define PLAYER_TABLE_LAST (PLAYER_TABLE_ENTRIES - 1)

/* An ordering table's entry for a depth is a quarter of it. */
#define DEPTH_TO_ENTRY_SHIFT 2

/* func_800B0314, which draws the world, and how it starts, by which GAME.BIN is there (Native_RegisterInOverlay). */
#define DRAW_WORLD 0x800B0314
static const OverlayCode gDrawWorldCode = {4, 0x7D48299E};

static u32 *gTables[DISPLAY_BUFFERS];
/* The deeper table's nearest entry as the frame started: empty, linking on to the game's own table. */
static u32 gNearestEntryAtStart;
static u32 gRunTasksAddress;

/* Has an entry of an ordering table link to another entry. */
static void WorldTable_Link(u32 *entry, const u32 *to) {
    *entry = (*entry & ~PRIMITIVE_ADDRESS) | (Memory_GameAddress(to) & PRIMITIVE_ADDRESS);
}

/* Has an entry of an ordering table link to where another links. */
static void WorldTable_CopyLink(u32 *entry, const u32 *from) {
    *entry = (*entry & ~PRIMITIVE_ADDRESS) | (*from & PRIMITIVE_ADDRESS);
}

/*
 * Task_RunAll, which runs a frame's tasks, the world's drawing among them.
 * main has just switched display buffers, cleared the game's world table
 * and set gOrderingTable to it. The deeper table takes its place, cleared,
 * linked in right after the game's table's last entry, which the world is
 * drawn from: after drawing the world, the game links its own table on to
 * the display buffer's layers (func_800B0314, in GAME.BIN), so the deeper
 * table is drawn in its place there, and then the game's own entries, with
 * nothing in them.
 */
static void WorldTable_RunTasks(void) {
    u32 *game_table = gOrderingTable;
    u32 *table = gTables[gBufferIndex];

    ClearOTagR(table, WORLD_TABLE_ENTRIES);
    WorldTable_CopyLink(&table[0], &game_table[GAME_TABLE_ENTRIES - 1]);
    gNearestEntryAtStart = table[0];
    WorldTable_Link(&game_table[GAME_TABLE_ENTRIES - 1], &table[WORLD_TABLE_ENTRIES - 1]);
    gOrderingTable = table;
    Bridge_CallReplaced(gRunTasksAddress);
}

/*
 * func_800B0314, which draws the world into the table and then, unless
 * D_1F80000A has it draw by func_800390C0 instead, links the game's own
 * table into the display buffer's. It does that by setting the link of its
 * table's nearest entry, which drops whatever the frame drew at that entry:
 * the PS1 never draws it. The game does draw there, such as the row of near
 * clouds in Barrell's room in the opening, which the deeper table drew
 * last, over the room. Its nearest entry stands in for the game's, so it is
 * emptied at the same moment.
 */
static void WorldTable_DrawWorld(void) {
    Bridge_CallReplaced(DRAW_WORLD);
    if (D_1F80000A == 0) {
        gTables[gBufferIndex][0] = gNearestEntryAtStart;
    }
}

/*
 * The entry of the world's table that entry `index` of the player's goes
 * in, the player's entry being `depth`: the one at its depth, from
 * PLAYER_TABLE_REACH before the player's, but for the first and last of
 * the player's table, which go one further on. The first so goes in the
 * same entry as the second, linked in before it, and is drawn after it.
 */
static s32 WorldTable_PlayerEntryPlace(s32 depth, s32 index) {
    s32 place = depth - PLAYER_TABLE_REACH + index;

    return index == 0 || index == PLAYER_TABLE_LAST ? place + 1 : place;
}

/*
 * As Player_PlaceOrderingTable (func_800231C4), but in the table the world
 * is drawn in rather than the game's own, which it links into by its
 * address: puts the player's table in the world's around the depth of the
 * player's first bone, each of its entries where the world's has that
 * depth (WorldTable_PlayerEntryPlace), so that what is drawn into it is
 * sorted with the rest, and keeps where it starts in D_1F8000E4_DRAW.
 * Returns 0, doing nothing, if the player is further off than things are
 * drawn.
 */
static s32 WorldTable_PlacePlayerTable(Object00 *player) {
    u32 *world = gOrderingTable;
    u32 *table = (u32 *)Memory_HostAddress(PLAYER_TABLES) + gBufferIndex * PLAYER_TABLE_ENTRIES;
    const SVECTOR *bone = &player->bone_positions[0];
    s32 depth;
    s32 index;
    s32 place;

    Gte_SetMatrix(&D_1F800014);
    Gte_LoadData(GTE_DATA_VXY0, (const u32 *)&bone->vx);
    Gte_LoadData(GTE_DATA_VZ0, (const u32 *)&bone->vz);
    Gte_Execute(GTE_RTPS);
    depth = (u16)Gte_ReadData(GTE_DATA_SZ3) >> DEPTH_TO_ENTRY_SHIFT;
    if (depth > (u16)D_1F800010) {
        return 0;
    }
    D_1F8000E4_DRAW = depth - PLAYER_TABLE_REACH;
    for (index = 0; index < PLAYER_TABLE_ENTRIES; index++) {
        place = WorldTable_PlayerEntryPlace(depth, index);
        if (place >= 0) {
            WorldTable_CopyLink(&table[index], &world[place]);
            WorldTable_Link(&world[place], &table[index]);
        }
    }
    return 1;
}

void WorldTable_Init(void) {
    u32 i;

    for (i = 0; i < DISPLAY_BUFFERS; i++) {
        gTables[i] = Memory_TakePortMemory(WORLD_TABLE_ENTRIES * sizeof(u32));
    }
    gRunTasksAddress = Symbols_AddressOf("Task_RunAll");
    Native_Register(gRunTasksAddress, NATIVE_FUNCTION(WorldTable_RunTasks));
    Native_RegisterInOverlay(DRAW_WORLD, NATIVE_FUNCTION(WorldTable_DrawWorld), gDrawWorldCode);
    Native_Register(Symbols_AddressOf("Player_PlaceOrderingTable"), NATIVE_FUNCTION(WorldTable_PlacePlayerTable));
}
