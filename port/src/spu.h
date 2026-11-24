#ifndef SPU_H
#define SPU_H

#include "common.h"

/*
 * The PS1's sound processor, emulated at its registers, which Sony's libspu
 * runs against on the interpreter. It has 512 KB of RAM
 * of ADPCM samples, and 24 voices that play them at any pitch through ADSR
 * envelopes, mixed at 44.1 kHz with the CD drive's audio and a reverb. It
 * raises an interrupt when it reads or writes a chosen place in its RAM.
 *
 * Not in yet: the capture buffers, into which the hardware records the
 * CD's audio and voices 1 and 3 at the start of its RAM.
 */

#define SPU_SAMPLE_RATE 44100

/* The registers: offsets from 0x1F801C00, 16 bits each. */
u16 Spu_ReadRegister(u32 offset);
void Spu_WriteRegister(u32 offset, u16 value);

/* DMA to and from SPU RAM, at the address the transfer address register points at. */
void Spu_WriteData(const u16 *data, u32 count);
void Spu_ReadData(u16 *data, u32 count);

/* Plays the voices for `frame_count` samples, writing left and right samples in turn. */
void Spu_Mix(s16 *samples, u32 frame_count);

#endif /* SPU_H */
