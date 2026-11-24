#ifndef MESSAGE_MOTION_H
#define MESSAGE_MOTION_H

/*
 * The message windows' motion between the game's frames. A window's box
 * grows to its size over four frames as it opens, from a rect with no size,
 * and shrinks away as it closes, into one; the marker on the choice the
 * player is making slides to it and sways. The port keeps beside each
 * corner it draws where the corner was in the frame before (screen_motion.h),
 * so that frames drawn between the game's move it part of the way. A box
 * that shrank away since the frame before is drawn into the frame once
 * more, its corners gone from it, for frames drawn between the game's.
 */
void MessageMotion_Init(void);

#endif /* MESSAGE_MOTION_H */
