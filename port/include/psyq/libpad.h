#ifndef PSYQ_LIBPAD_H
#define PSYQ_LIBPAD_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

#define PadStateStable 6
#define InfoModeCurID 1
#define InfoModeCurExID 2

void PadInitDirect(u8 *pad1, u8 *pad2);

void PadStartCom(void);

s32 PadGetState(s32 port);

s32 PadInfoMode(s32 port, s32 term, s32 offs);

s32 PadSetMainMode(s32 port, s32 offs, s32 lock);

void PadSetAct(s32 port, u8 *data, s32 len);

s32 PadSetActAlign(s32 port, u8 *data);

#endif /* PSYQ_LIBPAD_H */
