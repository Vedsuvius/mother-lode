#ifndef MESSAGE_H
#define MESSAGE_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "psyq/libgpu.h"

#define MESSAGE_WINDOWS 5
#define MESSAGE_CHARACTER_SPACE 0x4C
#define MESSAGE_CHARACTER_CAPITAL_A 0x14
#define MESSAGE_CHARACTER_SMALL_A 0x2E
#define MESSAGE_CHARACTER_CIRCLE 0x51
#define MESSAGE_CHARACTER_TRIANGLE 0x52
#define MESSAGE_CHARACTER_CROSS 0x53
#define MESSAGE_CHARACTER_SQUARE 0x54
#define MESSAGE_CHARACTER_L1 0x55
#define MESSAGE_CHARACTER_L2 0x56
#define MESSAGE_CHARACTER_R1 0x57
#define MESSAGE_CHARACTER_R2 0x58
#define MESSAGE_CHARACTER_WIDE 0xEA
#define MESSAGE_OPCODE_PREFIX 0xFB
#define MESSAGE_OPCODE_SHORT 0xFC
#define MESSAGE_END 0xFF
#define MESSAGE_OPCODE_RETURN 31
#define MESSAGE_OPCODE_MOVE_PEN 46
#define MESSAGE_NEW_LINE MESSAGE_OPCODE_SHORT
#define MESSAGE_WIDTHS 0x6B
#define MESSAGE_CHARACTER_WIDTH 12
#define MESSAGE_TEXTURE_PAGE 0x1F
#define MESSAGE_CHOOSING 0x00000020
#define MESSAGE_BOX 0x00008000
#define MESSAGE_SMALL_TEXT 0x00100000
#define MESSAGES_PICKED_BITS 4
#define MESSAGES_PICKED_MASK 0xF
#define MESSAGE_BOX_GROW 2
#define MESSAGE_BOX_SHRINK 4

typedef union {
    RECT rect;
    s32 words[2];
} MessageBox;

typedef struct {
    u32 flags;
    u8 unk4[0x2];
    u8 index;
    s16 x;
    s16 y;
    u8 unkC[4];
    u8 unk10[0x5];
    u8 lines;
    u8 unk16[0xB];
    u8 color;
    u8 unk22[0x1];
    u8 order;
    u8 unk24[0x10];
    u8 *GAME_POINTER draw;
    u8 unk38[0x14];
    u8 unk4C;
    u8 unk4D[0x3];
    u8 box_state;
    MessageBox box;
    MessageBox frame;
    u8 unk64[0x1C];
} MessageWindow;

#define MESSAGE_PEN_X_MASK 0x3FF
#define MESSAGE_PEN_Y_MASK 0x1FF
#define MESSAGE_PEN_Y_SHIFT 10
#define MESSAGE_PEN_X(pen) ((pen) & MESSAGE_PEN_X_MASK)
#define MESSAGE_PEN_Y(pen) (((pen) >> MESSAGE_PEN_Y_SHIFT) & MESSAGE_PEN_Y_MASK)
#define MESSAGE_PEN_BRIGHTNESS_SHIFT 23
#define MESSAGE_PEN_BRIGHTNESS 0xF

#endif /* MESSAGE_H */
