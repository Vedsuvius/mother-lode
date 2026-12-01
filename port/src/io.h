#ifndef IO_H
#define IO_H

#include "common.h"
#include "memory.h"

/*
 * The hardware registers the interpreted libraries reach: the SPU's, DMA's
 * and the memory controller's. Reaching any other is a fatal error.
 */

/* Physical addresses of the hardware registers. */
#define IO_START 0x1F801000
#define IO_END 0x1F802000

/* Whether an address is a hardware register's. Defined here to be inlined: the interpreter asks for every load and store. */
static inline s32 Io_Contains(u32 address) {
    return Memory_PhysicalAddress(address) - IO_START < IO_END - IO_START;
}

u32 Io_Read(u32 address, u32 size);
void Io_Write(u32 address, u32 value, u32 size);

#endif /* IO_H */
