#ifndef IO_H
#define IO_H

#include "common.h"

/*
 * The hardware registers the interpreted libraries reach: the SPU's, DMA's
 * and the memory controller's. Reaching any other is a fatal error.
 */
s32 Io_Contains(u32 address);
u32 Io_Read(u32 address, u32 size);
void Io_Write(u32 address, u32 value, u32 size);

#endif /* IO_H */
