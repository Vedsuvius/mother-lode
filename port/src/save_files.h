#ifndef SAVE_FILES_H
#define SAVE_FILES_H

#include <SDL3/SDL.h>

#include "common.h"
#include "memory_card.h"

/*
 * The player's saves, each in a file of its own in the saves folder,
 * holding what a save is on a memory card: its one block, the BIOS's
 * header and icon, then the game's data. They are numbered from 1, as
 * "01.sav" and on.
 */
#define SAVE_FILE_SIZE MEMORY_CARD_BLOCK_SIZE
#define SAVE_FILES_MOST 99

/* Keeps the saves in `folder`, a path ending in a separator, made if it isn't there. */
void SaveFiles_Init(const char *folder);

s32 SaveFiles_Exists(u32 number);

/* When a save was last written. */
SDL_Time SaveFiles_WrittenAt(u32 number);

/* Reads a save; returns FALSE if it is missing or shorter than a save. */
s32 SaveFiles_Read(u32 number, u8 *data);

void SaveFiles_Write(u32 number, const u8 *data);

#endif /* SAVE_FILES_H */
