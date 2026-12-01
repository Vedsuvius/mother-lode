#include "memory.h"

#include "platform.h"
#include "port.h"

/* How much of the port's own memory has been taken (see Memory_TakePortMemory). */
static u32 gPortMemoryTaken;

void Memory_Init(void) {
    Platform_ReserveMemory(RAM_ADDRESS, RAM_SIZE);
    Platform_ReserveMemory(SCRATCHPAD_ADDRESS, SCRATCHPAD_SIZE);
    Platform_ReserveMemory(PORT_MEMORY_ADDRESS, PORT_MEMORY_SIZE);
}

s32 Memory_IsPortMemory(uintptr_t address) {
    return address - PORT_MEMORY_ADDRESS < PORT_MEMORY_SIZE;
}

void *Memory_TakePortMemory(u32 size) {
    u32 start = gPortMemoryTaken;

    size = (size + sizeof(u32) - 1) & ~(sizeof(u32) - 1);
    if (size > PORT_MEMORY_SIZE - start) {
        Port_Fatal("the port's own memory has no room for 0x%X more bytes", size);
    }
    gPortMemoryTaken += size;
    return (void *)(uintptr_t)(PORT_MEMORY_ADDRESS + start);
}

s32 Memory_Has(u32 address) {
    u32 physical = Memory_PhysicalAddress(address);

    return physical < RAM_MIRRORS_END || physical - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE
        || physical - PORT_MEMORY_PHYSICAL < PORT_MEMORY_SIZE;
}

void Memory_NotMapped(u32 address) {
    Port_Fatal("address 0x%08X is in no memory the port has", address);
}

s32 Memory_HasHostAddress(const void *host_address) {
    uintptr_t address = (uintptr_t)host_address;

    return Memory_IsRam(address) || address - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE || Memory_IsPortMemory(address);
}

u32 Memory_GameAddress(const void *host_address) {
    if (!Memory_HasHostAddress(host_address)) {
        Port_Fatal("host address %p is outside the PS1's memory", host_address);
    }
    return (uintptr_t)host_address;
}
