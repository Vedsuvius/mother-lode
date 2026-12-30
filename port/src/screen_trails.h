#ifndef SCREEN_TRAILS_H
#define SCREEN_TRAILS_H

/*
 * The trails a routine of the area overlays ST12T and ST13T, in Manda
 * Ruins, draws behind a point (a guess: an enemy's red eye, where a glow
 * is put too): a ribbon through where the point was on the screen in this
 * frame and the three before, widened across its way. Its corners are places on the screen, not in the world, so nothing
 * moved them between the game's frames. The port runs the game's routine,
 * then keeps where each corner was in the frame before (see
 * screen_trails.c), so that a trail slides along between frames.
 */
void ScreenTrails_Init(void);

#endif /* SCREEN_TRAILS_H */
