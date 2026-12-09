#ifndef CORNER_MATCH_H
#define CORNER_MATCH_H

#include "precision.h"

/*
 * Finds the 3D corners drawn in a frame among those drawn in the frame
 * before, to draw frames between the game's, each corner part of the way
 * from where it was to where it is (interpolation.h).
 *
 * A corner is known by the vertex the GTE projected it from, as the game
 * gave it, and where in the PS1's memory that was loaded from (see
 * precision.h). The ground's vertices are its places in the world; a
 * model's are its own, so the objects of a kind all draw the same vertices,
 * from the same memory, and a corner is taken to be the one of those in the
 * frame before that would be nearest it going on as it was going, as far
 * again as it had moved: an object moves far less in a frame than objects
 * of a kind stand apart, but an effect such as a shot can move more than
 * the space between it and the burst the shot before it ended in. A corner
 * of the frame before is one corner's only, the nearest to where it was
 * going: an object whose pose jumps to one its neighbour of the kind held
 * doesn't take the neighbour's corners for its own. One far
 * from where that one was going is new, such as a shot just fired, unless
 * that one was new in the frame before: how it is going isn't known until
 * it is found once, and a bullet flies further in a frame than that. One
 * that has moved further than anything does in a frame was put somewhere
 * new, and isn't found; but for one the port made the only corner of its
 * frame that is what it is, such as a corner of the lock-on reticle's
 * triangles, which close in from near the camera faster than anything else
 * moves (effects.c). A corner drawn again in the same frame, by each
 * polygon it is a corner of, is kept once.
 *
 * A frame's corners are all those the GTE projected for it, not only those
 * drawn: a polygon facing away is projected, then left out, and when it
 * turns to face the camera, its corners are found where it was. A model
 * whose pose jumps far in a frame, as Mega Man's does as he jumps, would
 * otherwise have such a polygon's new corners stay where they are while
 * the corners it shares with polygons drawn before move from far off. A
 * corner the port gives what it is after the GTE projected it is kept as
 * projected then too (effects.c, shadows.c), so that each frame's corners
 * are all there to tell a new one by.
 */

/* Where a corner was: in the world, and in the game camera's view (see PreciseVertex). */
typedef struct CornerPlace {
    float world[3];
    float view[3];
} CornerPlace;

/*
 * Keeps a corner the GTE projected, which has a place in the world, in the
 * frame being projected. The game projects a frame, then draws it, so the
 * first projection after a frame is drawn starts the next.
 */
void CornerMatch_Projected(const PreciseVertex *corner);

/*
 * Takes a corner drawn in this frame, which has a place in the world, and
 * finds it in the frame before: where it was then, or NULL. It is kept as
 * well, as the port can give a corner what it is after it was projected.
 */
const CornerPlace *CornerMatch_Drawn(const PreciseVertex *corner);

#ifdef DEVELOPMENT
/* How many of the last frame's corners, in percent, were found in the frame before it. */
u32 CornerMatch_FoundPercent(void);
#endif

#endif /* CORNER_MATCH_H */
