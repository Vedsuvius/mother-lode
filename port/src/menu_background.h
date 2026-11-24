#ifndef MENU_BACKGROUND_H
#define MENU_BACKGROUND_H

#include "common.h"

/*
 * The game's menu's background: tiles that fill the TV's picture, which the
 * title's load screen and the screen that saves a cleared game draw too.
 * A frame with it is shown wide, and its picture is wider (widescreen.h),
 * so the port draws the background as Menu_DrawBackground does, with as
 * many more tiles at each side as it shows, keeping which of the
 * primitives a frame builds they are.
 */

void MenuBackground_Init(void);

/* Whether the frame of display buffer `buffer` has the background, as it is drawn. */
s32 MenuBackground_InFrame(s32 buffer);

/* Whether the primitive at `address` in the frame of display buffer `buffer` is the background's, as it is drawn. */
s32 MenuBackground_Has(s32 buffer, u32 address);

/* The frame of display buffer `buffer` is drawn: what its background took is gone. */
void MenuBackground_Forget(s32 buffer);

#endif /* MENU_BACKGROUND_H */
