#ifndef VRAM_WRITES_H
#define VRAM_WRITES_H

#include "common.h"

/*
 * When each part of video memory was last written: by a fill, a transfer
 * into it, a move or drawing. What the port keeps in video memory can then
 * be checked for without reading it back from the host's GPU, which waits
 * for all the drawing before it to finish. Writes are numbered as they
 * happen, from 1.
 */

/* The number of the last write so far. */
u32 VramWrites_Count(void);

/* Whether anything has written to a rectangle of video memory since the write numbered `count`. */
s32 VramWrites_Since(s32 x, s32 y, s32 width, s32 height, u32 count);

/* For gpu.c: a rectangle written to, which may wrap around video memory's edges. */
void VramWrites_Note(s32 x, s32 y, s32 width, s32 height);

/* For gpu.c: the drawing area, inclusive, set. */
void VramWrites_SetDrawingArea(s32 left, s32 top, s32 right, s32 bottom);

/* For gpu.c: a primitive drawn, somewhere in the drawing area. */
void VramWrites_NoteDrawing(void);

#endif /* VRAM_WRITES_H */
