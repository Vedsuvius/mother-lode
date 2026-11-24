#ifndef GAUGES_H
#define GAUGES_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "object.h"

typedef struct {
    u8 unk0;
    u8 unk1;
    u8 unk2[0x2];
    u8 unk4;
    s16 unk6;
    u8 unk8[3];
    s16 unkC;
    u8 unkE[0xE];
} __attribute__((aligned(4))) Unk800E0BD8;

#define UNK800E0BD8_COUNT 6

#endif /* GAUGES_H */
