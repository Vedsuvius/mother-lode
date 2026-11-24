#ifndef DISC_IMAGE_H
#define DISC_IMAGE_H

#include "common.h"

/* A whole sector as the image holds it, and the data in a Mode 2 Form 1 sector, the kind that holds the disc's files. */
#define DISC_RAW_SECTOR_SIZE 2352
#define DISC_SECTOR_SIZE 2048

/*
 * Opens a disc image: a CUE sheet's first track, known by the path's
 * extension, or else, by what the file holds, a CHD or a raw image of
 * 2352-byte sectors. An ISO image, of 2048 bytes a sector, is refused: it
 * can't hold a Mode 2 Form 2 sector's 2324 bytes, which the XA audio is.
 * Returns FALSE, with the reason in `problem`, if it can't open it, or it
 * isn't an image of a CD-ROM.
 */
s32 DiscImage_Open(const char *path, char *problem, u32 problem_size);
void DiscImage_Close(void);

void DiscImage_ReadRawSector(u32 lba, u8 *buffer);
void DiscImage_ReadSector(u32 lba, void *buffer);

/* Reads a whole file from its first sector into memory. */
void DiscImage_ReadFile(u32 lba, u32 size, void *destination);

/*
 * Finds a file by its path from the root, its directories separated by
 * backslashes, as in "\DAT\ST00T.BIN;1"; the leading backslash and the ";1"
 * version suffix may be left out. Returns FALSE if there is none.
 */
s32 DiscImage_FindFile(const char *path, u32 *lba, u32 *size);

/*
 * Puts `size` bytes of `data` (from SDL_malloc, kept until DiscImage_Close
 * frees it) in place of the disc's file at `path`, as a file past the end
 * of the disc, which DiscImage_FindFile then finds instead, at any size.
 * Gives where the disc's file starts and where the new one does. Returns
 * FALSE, with the reason in `problem`, if the disc has no such file,
 * another replaces it already, or it is XA audio, whose sectors hold more.
 */
s32 DiscImage_ReplaceFile(const char *path, u8 *data, u32 size, u32 *replaced_lba, u32 *lba, char *problem,
                          u32 problem_size);

#endif /* DISC_IMAGE_H */
