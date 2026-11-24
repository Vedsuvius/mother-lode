#ifndef PSYQ_LIBETC_H
#define PSYQ_LIBETC_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

s32 VSync(s32 mode);

s32 VSyncCallback(void (*callback)(void));

void *DMACallback(s32 channel, void (*callback)(void));

void *InterruptCallback(s32 line, void (*callback)(void));

s32 ResetCallback(void);

s32 StopCallback(void);

#endif /* PSYQ_LIBETC_H */
