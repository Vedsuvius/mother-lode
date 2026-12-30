#ifndef ORDERED_DRAWERS_H
#define ORDERED_DRAWERS_H

/*
 * The game's routines that draw one effect each, a burst of spikes or a
 * ring or a bolt, out of points they work out on their stack anew each
 * frame, the same points in the same order. The port has each point known
 * by its effect and order (see projection_order.h), so that these effects
 * grow and move between the game's frames.
 */
void OrderedDrawers_Init(void);

#endif /* ORDERED_DRAWERS_H */
