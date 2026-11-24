#include "memory.h"

#include "platform.h"
#include "port.h"

/* Dropping an address's top three bits gives its physical address, through any of the three windows. */
#define PHYSICAL_ADDRESS_MASK 0x1FFFFFFF
/* The 2 MB of RAM repeats four times over the first 8 MB of physical memory. */
#define RAM_MIRRORS_END 0x800000

void Memory_Init(void) {
    Platform_ReserveMemory(RAM_ADDRESS, RAM_SIZE);
    Platform_ReserveMemory(SCRATCHPAD_ADDRESS, SCRATCHPAD_SIZE);
}

s32 Memory_IsRam(uintptr_t address) {
    return address - RAM_ADDRESS < RAM_SIZE;
}

u32 Memory_PhysicalAddress(u32 address) {
    return address & PHYSICAL_ADDRESS_MASK;
}

s32 Memory_Has(u32 address) {
    u32 physical = Memory_PhysicalAddress(address);

    return physical < RAM_MIRRORS_END || physical - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE;
}

void *Memory_HostAddress(u32 address) {
    u32 physical = Memory_PhysicalAddress(address);

    if (physical < RAM_MIRRORS_END) {
        return (void *)(uintptr_t)(RAM_ADDRESS + physical % RAM_SIZE);
    }
    if (physical - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE) {
        return (void *)(uintptr_t)physical;
    }
    Port_Fatal("address 0x%08X is in no memory the port has", address);
}

s32 Memory_HasHostAddress(const void *host_address) {
    uintptr_t address = (uintptr_t)host_address;

    return Memory_IsRam(address) || address - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE;
}

u32 Memory_GameAddress(const void *host_address) {
    if (!Memory_HasHostAddress(host_address)) {
        Port_Fatal("host address %p is outside the PS1's memory", host_address);
    }
    return (uintptr_t)host_address;
}
