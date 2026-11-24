#ifndef UNK800966D0_H
#define UNK800966D0_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

typedef struct {
    u8 unk0[0x1];
    u8 unk1;
    s32 unk4;
    s32 unk8;
    s32 unkC;
    u8 unk10[0xC];
    s16 unk1C;
    s16 unk1E;
    u8 unk20[0x10];
} Unk800966D0;

#endif /* UNK800966D0_H */
