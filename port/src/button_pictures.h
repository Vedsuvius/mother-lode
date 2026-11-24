#ifndef BUTTON_PICTURES_H
#define BUTTON_PICTURES_H

#include "common.h"

/*
 * The game's screens show the PS1 controller's buttons in pictures in
 * their textures: Confirm and Cancel, the in-game menu's circle and its
 * L2 and R2. The port draws over them the glyphs of what those controls
 * are bound to on the device the player is using.
 */

/*
 * The pixels for video memory to load, a rectangle of 16-bit pixels: the
 * same, or a copy with the glyphs drawn over any of the game's buttons in
 * them, which are kept track of.
 */
const u16 *ButtonPictures_Loading(s32 x, s32 y, s32 width, s32 height, const u16 *pixels);

/* Draws the glyphs again where they are in video memory, if what they show has changed. Called once a frame. */
void ButtonPictures_Update(void);

#endif /* BUTTON_PICTURES_H */
