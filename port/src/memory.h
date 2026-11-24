#ifndef MEMORY_H
#define MEMORY_H

#include <stdint.h>

#include "common.h"

/*
 * The PS1's main RAM and scratchpad, reserved at their own addresses so that
 * the game's pointers work unchanged in native code.
 */
#define RAM_ADDRESS 0x80000000
#define RAM_SIZE 0x200000
#define SCRATCHPAD_ADDRESS 0x1F800000
#define SCRATCHPAD_SIZE 0x400

void Memory_Init(void);

/* Whether an address is in the PS1's main RAM, at the address that is the same for the PS1 and the host. */
s32 Memory_IsRam(uintptr_t address);

/*
 * The CPU sees physical memory through three windows, KUSEG at 0x00000000,
 * KSEG0 at 0x80000000 and KSEG1 at 0xA0000000; this is an address's place
 * in physical memory, whichever it goes through.
 */
u32 Memory_PhysicalAddress(u32 address);

/* Whether a PS1 address is in RAM, through any of its mirrors, or in the scratchpad. */
s32 Memory_Has(u32 address);

/*
 * The host address of a PS1 address in RAM, through any of its mirrors, or
 * in the scratchpad. Any other address is a fatal error: hardware registers
 * go through io.h instead.
 */
void *Memory_HostAddress(u32 address);

/* Whether a host address is in the PS1's main RAM or its scratchpad. */
s32 Memory_HasHostAddress(const void *host_address);

/* The PS1 address of a host address in the PS1's memory: the same address, which fits in 32 bits. */
u32 Memory_GameAddress(const void *host_address);

#endif /* MEMORY_H */
