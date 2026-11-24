#ifndef ISLAND_MAP_H
#define ISLAND_MAP_H

/*
 * The Flutter's island map, stage 01, where a place to fly to is picked.
 * Its overlay draws the map as sixty-four 64-pixel tiles of its picture,
 * placed across the screen less the map's scroll (func_800E8D50), and the
 * places on it and the cursor as sprites placed the same way
 * (func_800E8AAC). They moved only at the game's frames, so the map
 * stepped as it scrolled to a place picked. The port runs both as the game
 * does, and follows what each drew from the frame before (part_motion.h).
 */
void IslandMap_Init(void);

#endif /* ISLAND_MAP_H */
