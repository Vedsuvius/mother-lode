#ifndef SCRATCHPAD_H
#define SCRATCHPAD_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "psyq/libgte.h"

#define SCRATCHPAD_VARIABLE(type, address) (*(type *)(address))

typedef struct {
    u32 unk0;
    u8 unk4[0x4];
    u32 unk8;
} Unk1F800088;

#define CELL_HAS_GROUND 0x8000

/*
 * An entry of the list of shadows (func_8003B264): its size, how far above
 * the ground what casts it is, and its place on the ground; the angle it
 * faces, with a number in the top four bits.
 */
typedef struct {
    u16 unk0;
    s16 unk2;
    s16 x;
    s16 unk6;
    s16 z;
    u16 unkA;
} Unk80087DB0;

#define gBufferIndex SCRATCHPAD_VARIABLE(u8, 0x1F800004)
#define gFrameCount SCRATCHPAD_VARIABLE(u16, 0x1F800006)
#define D_1F80000A SCRATCHPAD_VARIABLE(u8, 0x1F80000A) /* set, func_800B0314 draws by func_800390C0, not the world */
#define D_1F80000B SCRATCHPAD_VARIABLE(u8, 0x1F80000B)
#define D_1F800010 SCRATCHPAD_VARIABLE(s16, 0x1F800010)
#define D_1F800012 SCRATCHPAD_VARIABLE(u16, 0x1F800012)
#define D_1F800014 SCRATCHPAD_VARIABLE(MATRIX, 0x1F800014)
#define D_1F800070 SCRATCHPAD_VARIABLE(Unk80087DB0 *GAME_POINTER, 0x1F800070)
#define D_1F80009B SCRATCHPAD_VARIABLE(u8, 0x1F80009B)
#define D_1F8000A8 SCRATCHPAD_VARIABLE(s32 *GAME_POINTER, 0x1F8000A8)
#define D_1F8000B5 SCRATCHPAD_VARIABLE(u8, 0x1F8000B5)
#define D_1F8000E4_DRAW SCRATCHPAD_VARIABLE(s32, 0x1F8000E4)
#define gOrderingTable SCRATCHPAD_VARIABLE(u32 *GAME_POINTER, 0x1F800048) /* the table the world is drawn in */
#define gNextPrimitive SCRATCHPAD_VARIABLE(void *GAME_POINTER, 0x1F80004C)
#define gCurrentObject60 SCRATCHPAD_VARIABLE(void *GAME_POINTER, 0x1F800060)
#define D_1F80006C SCRATCHPAD_VARIABLE(u8 *GAME_POINTER, 0x1F80006C)
#define gPacketBuffer SCRATCHPAD_VARIABLE(u8 *GAME_POINTER, 0x1F800050)

#endif /* SCRATCHPAD_H */
