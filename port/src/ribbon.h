#ifndef RIBBON_H
#define RIBBON_H

#include "primitive.h"
#include "psyq/libgte.h"

/*
 * A ribbon the game draws along points it projects, as Bola's strands
 * (glow_strands.h) and the wisps off Mega Man (wisps.h) are: each piece,
 * from one point to the next, is two shaded quads, one each side of the
 * middle line through the points, whose outer corners the game puts a few
 * pixels across the screen from the line's. Those have no place in the
 * world, so they don't move with the middle between the game's frames, and
 * step a pixel at a time.
 */

/*
 * Gives the outer corners of the ribbons' quads among the primitives built
 * from `primitive` up to `end` exact places in the world, as far across the
 * screen from their middle points as the game put them. `matrix` is the one
 * the game projected the middle points by, which the GTE is left with.
 */
void Ribbon_PlaceEdges(u32 *primitive, const u32 *end, const MATRIX *matrix);

/*
 * Says what each corner of one ribbon's quads is, among the primitives
 * built from `primitive` up to `end`: `ribbon`, which no other ribbon of
 * the frame has, how many points along it from the first drawn, and whether
 * the middle or an edge. For a ribbon whose points the game works out
 * afresh each frame, whose corners are found in the frame before by that
 * (corner_match.h). Call it after Ribbon_PlaceEdges, which places an edge
 * from the vertex its middle was projected from.
 */
void Ribbon_NameCorners(u32 *primitive, const u32 *end, u32 ribbon);

#endif /* RIBBON_H */
