#ifndef HUD_H
#define HUD_H

#include "common.h"

/*
 * The HUD: the gauges of the player's life and weapon, and others', and
 * what the area adds, such as the town's minimap. The game overlay's
 * func_800BB390 draws it; the port draws it the same way, keeping which of
 * the primitives a frame builds are each part of it, and which side of the
 * screen a gauge is on, so that the HUD can be kept at the sides of a
 * wider picture (widescreen.h); and how each part moved since the frame
 * before, so that frames drawn between the game's move it part of the way
 * (screen_motion.h).
 */

/* Which side of the screen a primitive of the HUD is kept at. */
typedef enum {
    HUD_NONE,   /* not the HUD's */
    HUD_LEFT,
    HUD_RIGHT,
    HUD_EITHER, /* the area's part: by where it is drawn */
} HudSide;

void Hud_Init(void);

/* The side for the primitive at `address` in the frame of display buffer `buffer`, as it is drawn. */
HudSide Hud_SideOf(s32 buffer, u32 address);

/* The frame of display buffer `buffer` is drawn: what its HUD took is gone. */
void Hud_Forget(s32 buffer);

#endif /* HUD_H */
