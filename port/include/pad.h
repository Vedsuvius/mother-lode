#ifndef PAD_H
#define PAD_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

#define PAD_SELECT 0x0001
#define PAD_START 0x0008
#define PAD_UP 0x0010
#define PAD_RIGHT 0x0020
#define PAD_DOWN 0x0040
#define PAD_LEFT 0x0080
#define PAD_L2 0x0100
#define PAD_R2 0x0200
#define PAD_L1 0x0400
#define PAD_R1 0x0800
#define PAD_TRIANGLE 0x1000
#define PAD_CIRCLE 0x2000
#define PAD_CROSS 0x4000
#define PAD_SQUARE 0x8000
#define PAD_PORT_1 0x00

typedef struct {
    u8 status;
    u8 unk1[0x7];
    u8 unk8[0x1C];
    u8 type;
    u8 unk25[0x3];
    u16 held;
    u8 unk2A[0x2];
    u16 pressed;
    u8 unk2E[0xA];
    s8 right_x;
    s8 right_y;
    s8 left_x;
    s8 left_y;
    u8 unk3C[0x1C];
} Pad;

#endif /* PAD_H */
