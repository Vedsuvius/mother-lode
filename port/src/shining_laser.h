#ifndef SHINING_LASER_H
#define SHINING_LASER_H

/*
 * The Shining Laser's beam, the spikes of light at its muzzle and the
 * glows where it hits, which its overlay, PL00R0B, draws. The points of the
 * beam and spikes are worked out on its stack anew each frame, so that none
 * was found in the frame before and they stood still between the game's
 * frames while the gun moved. The port runs the game's routines, telling
 * the beam's points what they are, and having the spikes move as their
 * middle does (see shining_laser.c).
 *
 * The glows stay where they were left, a new one a frame, so as the beam
 * swung the new one waited between frames where the beam was going, apart
 * from its end. The port has the new one move with the beam's end, and each
 * older one from where the one before it in the trail was.
 */
void ShiningLaser_Init(void);

/* For effects.c: says what the glows of the frame's impacts are, once all are added, before they are drawn. */
void ShiningLaser_NameImpacts(void);

#endif /* SHINING_LASER_H */
