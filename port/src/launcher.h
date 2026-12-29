#ifndef LAUNCHER_H
#define LAUNCHER_H

#include <SDL3/SDL.h>

#include "common.h"

/*
 * The launcher: the screen the port starts on, before the game. It offers
 * to play, to update the port when a newer version is out (update.h), to
 * choose another disc image (disc_choice.h), the settings menu (menu.h),
 * the folder of the player's files, and to quit. It takes the menu's
 * buttons, on a controller or the keyboard, and the mouse.
 */

/*
 * Shows the launcher until the player chooses to play. `user_folder` is
 * where the player's files are kept, for it to open. Quitting ends the
 * port, and so does an update, which starts the new version.
 */
void Launcher_Run(const char *user_folder);

/*
 * The launcher's picture for a window of the given size, in
 * SDL_PIXELFORMAT_RGBA32, to show from the window's top left with each of
 * its pixels `scale` of the window's each way, covering it, or NULL while
 * the launcher is closed.
 */
SDL_Surface *Launcher_Draw(s32 window_width, s32 window_height, s32 *scale);

#endif /* LAUNCHER_H */
