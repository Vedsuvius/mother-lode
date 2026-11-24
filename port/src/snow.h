#ifndef SNOW_H
#define SNOW_H

/*
 * The falling snow of stages 08, 09, 0B (the town), 1C and 5A, which each
 * stage overlay has the same copy of. A snow object keeps up to 32 flakes
 * in a box in front of the camera, and its update moves and draws them.
 * The game's update runs as it is; the port follows each flake's quad from
 * the frame before, so that frames drawn between the game's can move it.
 */
void Snow_Init(void);

#endif /* SNOW_H */
