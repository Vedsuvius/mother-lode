#ifndef CD_DRIVE_H
#define CD_DRIVE_H

#include "common.h"

/*
 * The CD drive, at the level of the commands libds gives it: where its head
 * is, its mode and status, and, while it reads, a sector at a time at its
 * speed. Its results are the bytes the real drive returns, so the game's
 * callbacks read them as they would the hardware's. XA audio sectors go to
 * cd_audio.c to play.
 */

#define CD_RESULT_SIZE 8

void CdDrive_Init(void);

/* Runs a command; returns how it ended, as libds's DslComplete or DslDiskError, and its result bytes. */
u8 CdDrive_Run(u8 command, const u8 *parameters, u8 *result);

/* The status byte every result starts with. */
u8 CdDrive_Status(void);

/* Has `handler` called for each sector read for the CPU, from the drive's interrupt. */
void CdDrive_SetSectorHandler(void (*handler)(void));

/*
 * Whether the drive sends each sector's 12-byte header and subheader before
 * its data, as the mode can ask it to.
 */
s32 CdDrive_SendsHeaders(void);

/* Reads the next bytes of the last sector read, as from the drive's data FIFO. */
void CdDrive_ReadSector(void *destination, u32 size);

/* A sector number as the minutes, seconds and sectors (in BCD) a drive takes and gives. */
void CdDrive_LbaToPosition(u32 lba, u8 *position);

/*
 * For fast loading (fast_loading.h): while the drive reads data, every
 * sector for the CPU, it reads a sector only when `game_can_take` says the
 * game has room for it, and waits otherwise; with NULL it reads at its own
 * pace whatever.
 */
void CdDrive_SetDataGate(s32 (*game_can_take)(void));

/*
 * For fast loading: has the drive read its next sector of data now,
 * raising its interrupt as if the sector had arrived. Returns FALSE, and
 * reads none, if it isn't reading data, the game can't take a sector, or
 * interrupts can't be raised now.
 */
s32 CdDrive_ReadNextSectorNow(void);

#endif /* CD_DRIVE_H */
