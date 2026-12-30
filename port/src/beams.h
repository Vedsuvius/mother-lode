#ifndef BEAMS_H
#define BEAMS_H

/*
 * The beams across the doorways of Elysium's Defense Area, drawn by a
 * routine of the area overlay ST41T that three more have. The game
 * projects points along a beam and makes each piece between two of them
 * shaded quads, whose corners it puts on the screen at a point's place or
 * a beam's width to its side. Such corners are places on the screen, not
 * in the world, so nothing moved them between the game's frames, and the
 * beams stood still, away from the glows at their ends, while the camera
 * turned. The port runs the game's routine, then keeps beside each corner
 * the point it was placed by (see beams.c), so that it moves as the point
 * does.
 */
void Beams_Init(void);

#endif /* BEAMS_H */
