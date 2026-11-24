#ifndef DMA_H
#define DMA_H

#include "common.h"

/*
 * The DMA controller, for the one channel the interpreted libraries use:
 * channel 4, between RAM and the SPU. A transfer happens as soon as it is
 * started, then raises its interrupt. Offsets are from 0x1F801080.
 */
u32 Dma_ReadRegister(u32 offset);
void Dma_WriteRegister(u32 offset, u32 value);

#endif /* DMA_H */
