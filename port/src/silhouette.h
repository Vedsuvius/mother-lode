#ifndef SILHOUETTE_H
#define SILHOUETTE_H

#include "common.h"

/*
 * A trial for the owner to judge (docs/glitch-log.md, "See-through terrain
 * that shows exactly what it hides").
 *
 * So that the ground never hides Mega Man, the game draws a whole quad of a
 * tile see-through while it is nearer than he is and its bounds on the
 * screen overlap his: a slab of a block he stands behind, a wall well to
 * his side, the front of a building, which then shows it is empty inside.
 *
 * With the silhouette, the game's quads stay solid, and the renderer draws
 * what of Mega Man the ground hides over it, as a tinted shape of him
 * (Gpu_SetSilhouette): exactly the pixels hidden, and nothing behind the
 * ground shown. In a cutscene, while he leaves a room or arrives in one,
 * as through a door, and while the picture fades, there is no silhouette.
 */

/* Finds the game's camera, room change and fade. */
void Silhouette_Init(void);

/* Has the tiles' quads stay solid in front of Mega Man, or go see-through as the game has them. */
void Silhouette_Set(s32 on);

/* Mega Man's model is about to be drawn into the frame, and has been: its packets are those built between. */
void Silhouette_StartPlayer(void);
void Silhouette_EndPlayer(void);

/* Whether a GPU packet is one of Mega Man's model, in either display buffer's frame. */
s32 Silhouette_HoldsPlayer(const u32 *packet);

#endif /* SILHOUETTE_H */
