#ifndef WORLD_TABLE_H
#define WORLD_TABLE_H

#include "common.h"

/*
 * The world's ordering table (D_8007D130, one for each display buffer) has
 * 4096 entries, each a quarter of the GTE's depth, so nothing further off
 * than 16384 has a place in it: the game links what it draws in at its
 * depth's entry without looking, past the table's end if the depth is
 * further, so it never draws that far. Each frame the port gives the game
 * a deeper table of its own instead, in the port's memory, with an entry
 * for a quarter of any depth the GTE gives, which is 16 bits.
 */
#define WORLD_TABLE_ENTRIES 0x4000

/* Has the game draw the world in the deeper table, from the next frame on. */
void WorldTable_Init(void);

#endif /* WORLD_TABLE_H */
