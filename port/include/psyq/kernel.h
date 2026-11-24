#ifndef PSYQ_KERNEL_H
#define PSYQ_KERNEL_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

#define R_EPC 32
#define R_MDHI 33
#define R_MDLO 34

struct TCB {
    s32 status;
    s32 mode;
    u32 reg[40];
    u8 unkA8[0x18];
};

struct ToT {
    u32 *GAME_POINTER head;
    s32 size;
};

struct PCB {
    struct TCB *GAME_POINTER thread;
};

#define TOT_PROCESSES 1
#define TOT_THREADS 2

#endif /* PSYQ_KERNEL_H */
