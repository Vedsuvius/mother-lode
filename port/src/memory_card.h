#ifndef MEMORY_CARD_H
#define MEMORY_CARD_H

#include "common.h"

/*
 * Memory cards, as images of their 128 KB in the raw format emulators use:
 * 16 blocks of 8 KB, the first a directory with an entry for each of the
 * other 15. A file takes whole blocks, chained from one entry to the next.
 * Port 1 has a card, kept in memory: the player's saves are files of their
 * own, and the card holds only the one the game is loading or saving
 * (saves.h). Port 2 is empty.
 */

#define MEMORY_CARD_PORT_1 0
#define MEMORY_CARD_PORT_2 1
#define MEMORY_CARD_FRAME_SIZE 128
#define MEMORY_CARD_BLOCK_SIZE 0x2000
#define MEMORY_CARD_NAME_SIZE 21 /* with its terminating zero */

typedef struct MemoryCardFile {
    char name[MEMORY_CARD_NAME_SIZE];
    u32 size;
    u32 first_block;
} MemoryCardFile;

/* Puts a freshly formatted card in port 1. */
void MemoryCard_Init(void);

/*
 * Puts the image in a host file in a port's card, to read files from;
 * FALSE if there is no such file, or it is shorter than a card, which
 * leaves the card's data partly overwritten.
 */
s32 MemoryCard_LoadImage(u32 port, const char *path);

s32 MemoryCard_IsPresent(u32 port);
s32 MemoryCard_IsFormatted(u32 port);
void MemoryCard_Format(u32 port);

/*
 * Finds the first file, from directory entry `*entry` on, whose name matches
 * `pattern`: "?" matches any one character and "*" the rest of the name. On
 * a match, sets `*entry` to the one after it, for the next search.
 */
s32 MemoryCard_FindFile(u32 port, const char *pattern, u32 *entry, MemoryCardFile *file);

/* Makes a file of `blocks` blocks; fails if one of that name exists or there is too little space. */
s32 MemoryCard_CreateFile(u32 port, const char *name, u32 blocks);

/* Deletes the file of that name, if there is one. */
void MemoryCard_DeleteFile(u32 port, const char *name);

/* Read and write part of a file, from `offset` on; return how many bytes they could. */
u32 MemoryCard_Read(u32 port, const MemoryCardFile *file, u32 offset, void *buffer, u32 size);
u32 MemoryCard_Write(u32 port, const MemoryCardFile *file, u32 offset, const void *buffer, u32 size);

#endif /* MEMORY_CARD_H */
