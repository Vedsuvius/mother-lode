#ifndef FPS_COUNTER_H
#define FPS_COUNTER_H

#include <SDL3/SDL.h>

#include "common.h"

/*
 * Counts the pictures the window shows, each of the game's frames and each
 * drawn between them (interpolation.h), for show_fps to show how many it
 * showed a second, counted over about a second at a time.
 */

/* Counts a picture as the window shows it. */
void FpsCounter_NotePicture(void);

/* The last count's pictures a second, as a label (MenuFont_Label), or NULL before the first count ends. */
SDL_Surface *FpsCounter_Label(void);

#endif /* FPS_COUNTER_H */
