#ifndef SCREEN_FADE_H
#define SCREEN_FADE_H

/*
 * The screen's plain fade: each frame, just before the game draws the
 * frame it made last, func_80013610 puts the fade's rectangle over it, as
 * bright as the fade has got, which changes a step a frame. The port keeps
 * beside the rectangle how bright it was over the frame before, so that
 * frames drawn between the game's fade part of the way (screen_motion.h);
 * but only when it was drawn over that frame too, as a fade in can start
 * over a picture that something else kept dark, which fading from no fade
 * at all would flash.
 *
 * And two of the effects that take the picture away: the flood, as from
 * the title to its menu, and the ring that closes in after a save loads.
 * Each frame of one adds to or takes from the picture the frame before
 * left, which the game no longer clears: the flood a rectangle over all of
 * it, the ring a ring of quads, darkest at its outer edge. Its primitives'
 * colours are kept as none before, so that a frame drawn between the
 * game's, which starts from the picture the frame before left, adds or
 * takes part of the way.
 *
 * And the swirl of the reset (holding select and start): each frame of it
 * draws the picture the frame before left again over itself, in tiles,
 * turned and larger. Drawing those again part of the way would draw them
 * from a picture changed since, so each is kept as of a frame that does so
 * (screen_motion.h): frames drawn between the game's show that picture
 * dissolving into this frame's.
 *
 * And the three wipes, across, down and out from the middle, as into
 * Roll's development screen: the game stops clearing the display buffers
 * and draws each frame only within a strip or box that grows a step a
 * frame, over the old picture. The port keeps beside the primitive that
 * sets that drawing area where the area was in the frame before, so the
 * edge moves in frames drawn between the game's too.
 */
void ScreenFade_Init(void);

#endif /* SCREEN_FADE_H */
