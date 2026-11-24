#ifndef FILE_H
#define FILE_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

typedef struct {
    u32 sector;
    u32 size;
    u32 check;
} FileEntry;

#endif /* FILE_H */
