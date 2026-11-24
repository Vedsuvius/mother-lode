#include "dma.h"

#include "interrupts.h"
#include "memory.h"
#include "port.h"
#include "spu.h"

/* The SPU channel's registers: its RAM address, its block size and count, and its control. */
#define SPU_ADDRESS 0x40
#define SPU_BLOCKS 0x44
#define SPU_CONTROL 0x48
/* The controller's control and interrupt registers, which only the libraries' own interrupt code reads. */
#define CONTROLLER_CONTROL 0x70
#define CONTROLLER_INTERRUPT 0x74

/* A channel's control: bit 0 sets the direction, bits 9-10 how the transfer is split, bit 24 starts it. */
#define CONTROL_FROM_RAM 0x1
#define CONTROL_SYNC_SHIFT 9
#define CONTROL_SYNC_MASK 3
#define CONTROL_START 0x1000000
#define SYNC_ALL_AT_ONCE 0
#define SYNC_BLOCKS 1
/* A block size of 0 means the most there can be. */
#define BLOCK_SIZE_MAX 0x10000

/* Every SPU transfer is of 16-bit values, two to a word. */
#define VALUES_PER_WORD 2

static u32 gSpuAddress;
static u32 gSpuBlocks;
static u32 gSpuControl;
static u32 gControllerControl;
static u32 gControllerInterrupt;

static u32 Dma_WordCount(void) {
    u32 block_size = gSpuBlocks & 0xFFFF;

    if (block_size == 0) {
        block_size = BLOCK_SIZE_MAX;
    }
    switch ((gSpuControl >> CONTROL_SYNC_SHIFT) & CONTROL_SYNC_MASK) {
    case SYNC_ALL_AT_ONCE:
        return block_size;
    case SYNC_BLOCKS:
        return block_size * (gSpuBlocks >> 16);
    default:
        Port_Fatal("SPU DMA control 0x%08X: a transfer by linked list, which only the GPU has", gSpuControl);
    }
}

static void Dma_TransferSpu(void) {
    u32 words = Dma_WordCount();
    u16 *data = Memory_HostAddress(gSpuAddress);

    if (!Memory_IsRam((uintptr_t)data) || words * sizeof(u32) > RAM_ADDRESS + RAM_SIZE - (uintptr_t)data) {
        Port_Fatal("SPU DMA of 0x%X words at 0x%08X goes outside RAM", words, gSpuAddress);
    }
    if (gSpuControl & CONTROL_FROM_RAM) {
        Spu_WriteData(data, words * VALUES_PER_WORD);
    } else {
        Spu_ReadData(data, words * VALUES_PER_WORD);
    }
    gSpuAddress += words * sizeof(u32);
    gSpuControl &= ~CONTROL_START;
    Interrupts_Request(INTERRUPT_SPU_DMA);
}

u32 Dma_ReadRegister(u32 offset) {
    switch (offset) {
    case SPU_ADDRESS:
        return gSpuAddress;
    case SPU_BLOCKS:
        return gSpuBlocks;
    case SPU_CONTROL:
        return gSpuControl;
    case CONTROLLER_CONTROL:
        return gControllerControl;
    case CONTROLLER_INTERRUPT:
        return gControllerInterrupt;
    }
    Port_Fatal("DMA register 0x%X isn't in the port", offset);
}

void Dma_WriteRegister(u32 offset, u32 value) {
    switch (offset) {
    case SPU_ADDRESS:
        gSpuAddress = value;
        break;
    case SPU_BLOCKS:
        gSpuBlocks = value;
        break;
    case SPU_CONTROL:
        gSpuControl = value;
        if (value & CONTROL_START) {
            Dma_TransferSpu();
        }
        break;
    case CONTROLLER_CONTROL:
        gControllerControl = value;
        break;
    case CONTROLLER_INTERRUPT:
        gControllerInterrupt = value;
        break;
    default:
        Port_Fatal("DMA register 0x%X isn't in the port", offset);
    }
}
