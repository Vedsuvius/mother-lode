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

/*
 * Memory of the port's own, for what it keeps where the game's code can
 * work on it, such as pickups.c's: just past the 8 MB of physical memory
 * the RAM's mirrors fill, where the PS1 has nothing, so the game's own data
 * is never there. Reached through the same windows as RAM, it is at the
 * same address for the PS1 and the host, and its addresses fit the 24 bits
 * that GPU packets link to each other by, short of 0xFFFFFF, which ends a
 * list of them: so it can be no more than 8 MB. Most of it is room for the
 * ground's cells (ground_packets.h).
 */
#define PORT_MEMORY_ADDRESS 0x80800000
#define PORT_MEMORY_SIZE 0x700000

/* Dropping an address's top three bits gives its physical address, through any of the three windows. */
#define PHYSICAL_ADDRESS_MASK 0x1FFFFFFF
/* The 2 MB of RAM repeats four times over the first 8 MB of physical memory. */
#define RAM_MIRRORS_END 0x800000
#define PORT_MEMORY_PHYSICAL (PORT_MEMORY_ADDRESS & PHYSICAL_ADDRESS_MASK)

void Memory_Init(void);

/*
 * The functions below up to Memory_HostAddress are defined here to be
 * inlined: the interpreter calls them for nearly every load and store.
 */

/* Whether an address is in the PS1's main RAM, at the address that is the same for the PS1 and the host. */
static inline s32 Memory_IsRam(uintptr_t address) {
    return address - RAM_ADDRESS < RAM_SIZE;
}

/*
 * The CPU sees physical memory through three windows, KUSEG at 0x00000000,
 * KSEG0 at 0x80000000 and KSEG1 at 0xA0000000; this is an address's place
 * in physical memory, whichever it goes through.
 */
static inline u32 Memory_PhysicalAddress(u32 address) {
    return address & PHYSICAL_ADDRESS_MASK;
}

/* Stops the port for an address in none of the memory it has. */
__attribute__((noreturn)) void Memory_NotMapped(u32 address);

/*
 * The host address of a PS1 address in RAM, through any of its mirrors, in
 * the scratchpad or in the port's own memory. Any other address is a fatal
 * error: hardware registers go through io.h instead.
 */
static inline void *Memory_HostAddress(u32 address) {
    u32 physical = Memory_PhysicalAddress(address);

    if (physical < RAM_MIRRORS_END) {
        return (void *)(uintptr_t)(RAM_ADDRESS + physical % RAM_SIZE);
    }
    if (physical - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE) {
        return (void *)(uintptr_t)physical;
    }
    if (physical - PORT_MEMORY_PHYSICAL < PORT_MEMORY_SIZE) {
        return (void *)(uintptr_t)(PORT_MEMORY_ADDRESS + physical - PORT_MEMORY_PHYSICAL);
    }
    Memory_NotMapped(address);
}

/* Whether an address is in the port's own memory, at the address that is the same for the PS1 and the host. */
s32 Memory_IsPortMemory(uintptr_t address);

/* Takes `size` bytes of the port's own memory for good, from where the last taken ended, word-aligned. */
void *Memory_TakePortMemory(u32 size);

/* Whether a PS1 address is in RAM, through any of its mirrors, in the scratchpad or in the port's own memory. */
s32 Memory_Has(u32 address);

/* Whether a host address is in the PS1's main RAM, its scratchpad or the port's own memory. */
s32 Memory_HasHostAddress(const void *host_address);

/* The PS1 address of a host address in the PS1's memory: the same address, which fits in 32 bits. */
u32 Memory_GameAddress(const void *host_address);

#endif /* MEMORY_H */
