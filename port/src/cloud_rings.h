#ifndef CLOUD_RINGS_H
#define CLOUD_RINGS_H

/*
 * The rings of puffs of cloud that the area overlays ST02T, ST3AT and ST49T
 * draw, as the one in the intro's sky: the port runs the game's routines,
 * then gives every corner of each puff its exact place, so that the puffs
 * move smoothly rather than a pixel at a time (see cloud_rings.c).
 */
void CloudRings_Init(void);

#endif /* CLOUD_RINGS_H */
