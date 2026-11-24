#include "io.h"

#include "audio.h"
#include "dma.h"
#include "memory.h"
#include "port.h"
#include "spu.h"

/* Physical addresses of the hardware registers. */
#define IO_START 0x1F801000
#define IO_END 0x1F802000
/* The memory controller's timing settings; the port has nothing they change, so they are only kept. */
#define MEMORY_CONTROL_START 0x1F801000
#define MEMORY_CONTROL_END 0x1F801024
#define DMA_START 0x1F801080
#define DMA_END 0x1F801100
#define SPU_START 0x1F801C00
#define SPU_END 0x1F802000

#define HALFWORD_BITS 16

static u32 gMemoryControl[(MEMORY_CONTROL_END - MEMORY_CONTROL_START) / sizeof(u32)];

s32 Io_Contains(u32 address) {
    return Memory_PhysicalAddress(address) - IO_START < IO_END - IO_START;
}

__attribute__((noreturn)) static void Io_Unknown(u32 address, u32 size) {
    Port_Fatal("%u-byte access to hardware register 0x%08X, which isn't in the port", size, address);
}

/* The SPU's registers are 16 bits; a word reaches two of them. */
static u32 Io_ReadSpu(u32 offset, u32 size) {
    Audio_CatchUp();
    if (size == sizeof(u32)) {
        return Spu_ReadRegister(offset) | Spu_ReadRegister(offset + sizeof(u16)) << HALFWORD_BITS;
    }
    return Spu_ReadRegister(offset);
}

static void Io_WriteSpu(u32 offset, u32 value, u32 size) {
    Audio_CatchUp();
    Spu_WriteRegister(offset, value);
    if (size == sizeof(u32)) {
        Spu_WriteRegister(offset + sizeof(u16), value >> HALFWORD_BITS);
    }
}

u32 Io_Read(u32 address, u32 size) {
    u32 physical = Memory_PhysicalAddress(address);

    if (physical >= SPU_START && physical < SPU_END && size != sizeof(u8)) {
        return Io_ReadSpu(physical - SPU_START, size);
    }
    if (physical >= DMA_START && physical < DMA_END && size == sizeof(u32)) {
        return Dma_ReadRegister(physical - DMA_START);
    }
    if (physical >= MEMORY_CONTROL_START && physical < MEMORY_CONTROL_END && size == sizeof(u32)) {
        return gMemoryControl[(physical - MEMORY_CONTROL_START) / sizeof(u32)];
    }
    Io_Unknown(address, size);
}

void Io_Write(u32 address, u32 value, u32 size) {
    u32 physical = Memory_PhysicalAddress(address);

    if (physical >= SPU_START && physical < SPU_END && size != sizeof(u8)) {
        Io_WriteSpu(physical - SPU_START, value, size);
    } else if (physical >= DMA_START && physical < DMA_END && size == sizeof(u32)) {
        Dma_WriteRegister(physical - DMA_START, value);
    } else if (physical >= MEMORY_CONTROL_START && physical < MEMORY_CONTROL_END && size == sizeof(u32)) {
        gMemoryControl[(physical - MEMORY_CONTROL_START) / sizeof(u32)] = value;
    } else {
        Io_Unknown(address, size);
    }
}
