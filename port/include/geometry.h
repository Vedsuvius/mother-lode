#ifndef GEOMETRY_H
#define GEOMETRY_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "object.h"
#include "psyq/libgte.h"

#define ANGLES 0x1000
#define COARSE_ANGLE_SHIFT 6
#define COARSE_ANGLES (ANGLES >> COARSE_ANGLE_SHIFT)

#endif /* GEOMETRY_H */
