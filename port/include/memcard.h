#ifndef MEMCARD_H
#define MEMCARD_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "psyq/libapi.h"

#define CARD_SAVES 5

typedef struct {
    u8 unk0;
    u8 step;
    u8 unk2[0x6];
    u8 port;
    u8 unk9[0x3];
    u8 unkC[4];
    u8 unk10[0x6];
    u16 saves;
    u8 unk18[0x18];
} __attribute__((aligned(4))) CardState;

typedef struct {
    u8 unk0[3];
    u8 place;
    s32 play_time;
} SaveSummary;

#endif /* MEMCARD_H */
