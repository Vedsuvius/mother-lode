#ifndef GAME_STATE_H
#define GAME_STATE_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

typedef struct {
    s8 mode;
    s8 step;
    u8 unk2[0x2];
    s16 unk4;
    s16 unk6;
    s16 unk8;
} GameState;

typedef struct {
    union { s32 word; s8 bytes[4]; } unk0;
    s32 unk4;
    union { s32 word; s16 halves[2]; } unk8;
    u8 unkC;
    u8 unkD;
    u8 unkE; /* how the overlay was entered: 2 in GAME.BIN for the title's demo, 3 for the game itself */
    u8 unkF[0x9];
    s32 shortest_clear_time; /* in frames; -1, the most as it is compared, until a game has been finished */
    s16 hardest_cleared;     /* the most difficult game finished; until it is set, New Game offers no choice */
    s16 clear_count;
    u8 unk20[0x2A];
    s8 unk4A;
    union { s32 word; u8 bytes[4]; } unk4C;
    u8 unk50[0xC];
    u32 flags[5];
    u8 unk70[0x40];
} __attribute__((aligned(8))) Unk8009C7F8;

#define VIEW_NORMAL_BYTE 2

extern void (*gGameModes[])(GameState *state);

#endif /* GAME_STATE_H */
