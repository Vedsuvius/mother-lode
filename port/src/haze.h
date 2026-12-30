#ifndef HAZE_H
#define HAZE_H

#include "common.h"

/*
 * Outdoors and indoors, the game hazes what is far off with palettes: each
 * room gives a table, D_1F8000A8, of a haze level, 0 to 7, for each 128
 * units of depth, and the ground's cells, the tiles on them and the models
 * are drawn with the palette of their level, 0 their own and each after it
 * paler. The ruins and the one room like them fade into
 * darkness with the GTE's depth cueing instead (Gte_SetFog), and their
 * table is left alone.
 */
void Haze_Init(void);

/*
 * Whether, from now on, far things are hazed as the game has them, or drawn
 * at level 0 however far off. Called each frame, as the game sets the table
 * when it sets up a room; the port also sees to it as the game does.
 */
void Haze_Set(s32 haze);

#endif /* HAZE_H */
