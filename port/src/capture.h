#ifndef CAPTURE_H
#define CAPTURE_H

#include <SDL3/SDL.h>

#include "common.h"
#include "gpu.h"

/*
 * Captures, for looking into a glitch later, where the game can't easily be
 * brought back to it: CAPTURE_KEY (input.h) has the next picture the window
 * shows of the game captured, in a folder of the captures folder named for
 * the local time it was taken, to the millisecond:
 * - picture.png, the picture at the resolution it was drawn at, before
 *   widescreen stretches a scene's across, without the window's labels or
 *   the settings menu over it;
 * - in development builds only, ram.bin, the PS1's memory, RAM_SIZE bytes
 *   from RAM_ADDRESS (memory.h), and vram.bin, video memory at the PS1's
 *   resolution, VRAM_WIDTH by VRAM_HEIGHT 16-bit pixels, little-endian, row
 *   by row from the top, and triangles.txt, the triangles of the frame
 *   shown, with which corners have exact positions
 *   (Interpolation_WriteShown);
 * - settings.ini, a copy of the settings file;
 * - version.txt, the port's version.
 * For a few seconds after, a notice in the window says where it went, or
 * why it couldn't be taken.
 */

/* Captures go in `folder`, its path ending with the host's separator, made with the first, with `settings_path`'s file. */
void Capture_Init(const char *folder, const char *settings_path);

/* Has the next picture the window shows of the game captured. */
void Capture_Ask(void);

/*
 * Takes the capture asked for, if one was, with `frame` the picture of
 * `display` the window is about to show. It reads with framebuffers of its
 * own, so the window's are to be set up after.
 */
void Capture_TakeIfAsked(const GpuFrame *frame, const GpuDisplay *display);

/* The last capture's notice, as a label (MenuFont_Label), for a few seconds after it, or NULL. */
SDL_Surface *Capture_Notice(void);

#endif /* CAPTURE_H */
