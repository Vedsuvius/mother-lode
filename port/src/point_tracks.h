#ifndef POINT_TRACKS_H
#define POINT_TRACKS_H

#include "common.h"

/*
 * Follows the points of a list the game draws each frame, such as the
 * middles of its effects' sprites, from one frame to the next, where
 * nothing of the game's says which point of the frame before each is.
 *
 * Points that look alike can't be told apart by where they are: a cloud of
 * puffs carried along with what gives them off moves further in a frame
 * than its puffs lie apart, so each is nearer where another was than where
 * it was itself, and puffs taken for each other stretch and jump between
 * the game's frames. But the game goes through its objects in the same
 * order each frame, so the points both frames have come in the same order
 * in both, with those gone or new left out of one. Each point is found as
 * the one of the frame before that keeps that order and was going nearest
 * it, on from where it was by as far as it last moved.
 *
 * A point found is on the track of the one it was; one not found starts a
 * track of its own. A track's number is what tells its point from the
 * others of its look in both frames (corner_match.h).
 */

/* The most points followed in a frame: those past that have no track. */
#define TRACKED_POINTS_MOST 512

/* What a point past the most has for a track's number, which no track has. */
#define NO_TRACK 0

/* Starts the list of a frame of the game's, by its count of frames: the list before it is the frame before's. */
void PointTracks_StartFrame(u16 frame);

/*
 * Adds a point to the frame's list, as the game comes to it: what it looks
 * like, which a point it is found as shares, and where it is in the world.
 * Returns its place in the list, to ask for its track by.
 */
u32 PointTracks_Add(u32 look, const float world[3]);

/* Finds the frame's points in the frame before, once all are added. */
void PointTracks_Find(void);

/* The number of the track the point at a place in the frame's list is on, once found. */
u16 PointTracks_Track(u32 place);

#endif /* POINT_TRACKS_H */
