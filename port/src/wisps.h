#ifndef WISPS_H
#define WISPS_H

/*
 * The wisps that rise off Mega Man, as the yellow-green ones do while he
 * is green. The game draws a wisp as a ribbon (ribbon.h) along points it
 * works out afresh each frame, from where Mega Man has been and how long
 * ago. The port runs the game's routine, then gives the ribbon's corners
 * exact places in the world and says which each is (see wisps.c), so that
 * a wisp moves between the game's frames.
 */
void Wisps_Init(void);

#endif /* WISPS_H */
