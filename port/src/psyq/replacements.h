#ifndef REPLACEMENTS_H
#define REPLACEMENTS_H

#include "cpu.h"

/* What the port's replacements for Sony's libraries offer the rest of the port. */

/*
 * Lays out the BIOS's structures with the main thread running, and returns
 * the main thread's registers for the executable to be loaded into.
 */
Cpu *Libapi_Init(void);

/* Starts the vblank interrupt, which libetc counts and passes on to the game. */
void Libetc_Init(void);

/* Puts a memory card in port 1, and sets up the card's interrupt. */
void Libcard_Init(void);

/* Reads the controllers into the game's buffers, as libpad does each vblank, and runs their motors. */
void Libpad_Update(void);

/*
 * Replacements under names of their own, because the host's C library or
 * Windows has functions by their names, which other libraries call. Under
 * the PS1's names, on Linux, they would be called in place of the host's.
 */

/* The BIOS's memset and rand. Libc_Memset fills nothing and returns NULL for a null destination or a length of 0 or less. */
void *Libc_Memset(u8 *destination, s32 fill_byte, s32 length);
s32 Libc_Rand(void);

/* libapi's critical sections; ExitCriticalSection is renamed to go with EnterCriticalSection. */
void Libapi_EnterCriticalSection(void);
void Libapi_ExitCriticalSection(void);

/* The BIOS's files, which are the memory card's: open, read, write and close. */
s32 Libcard_Open(char *name, s32 mode);
s32 Libcard_Read(s32 fd, void *buffer, s32 size);
s32 Libcard_Write(s32 fd, void *buffer, s32 size);
s32 Libcard_Close(s32 fd);

#endif /* REPLACEMENTS_H */
