#ifndef CHD_IMAGE_H
#define CHD_IMAGE_H

#include <stdio.h>

#include "common.h"

/*
 * A CHD disc image, as MAME's chdman makes them, read with libchdr. A CD's
 * CHD holds its frames, each a raw 2352-byte sector and the 96 bytes of
 * subcode after it, compressed in hunks of several frames. The port reads
 * only the first track, which on a PS1 disc is its data.
 */

/*
 * Opens a CHD from a file, which it keeps until ChdImage_Close. Returns
 * FALSE, with the reason in `problem`, if libchdr can't read it or its first
 * track isn't raw Mode 2 sectors.
 */
s32 ChdImage_Open(FILE *file, char *problem, u32 problem_size);
void ChdImage_Close(void);

/* Reads a raw 2352-byte sector of the first track. Returns FALSE if there is none so far in, or it can't be read. */
s32 ChdImage_ReadRawSector(u32 lba, u8 *buffer);

#endif /* CHD_IMAGE_H */
