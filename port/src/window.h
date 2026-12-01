#ifndef WINDOW_H
#define WINDOW_H

#include "common.h"

/*
 * Opens the window, as the settings say, with its OpenGL context current on
 * this thread and gl.h's functions loaded.
 */
void Window_Open(const char *title);

void Window_SizeInPixels(s32 *width, s32 *height);

/* How many times a second the monitor the window is on refreshes, as SDL has it, or 60 if SDL can't say. */
double Window_RefreshRate(void);

/* Sets what draws the window's picture, at the size given in pixels, whenever it needs drawing. */
void Window_SetDrawFunction(void (*draw)(s32 width, s32 height));

/*
 * Draws the window's picture and shows it at the monitor's next vblank,
 * waiting for it, then handles what has happened to the window since.
 * Closing it ends the port.
 */
void Window_Present(void);

/*
 * Presents the window's picture whenever the monitor is due a new one, as
 * often as the fps cap allows, independently of the game's vblanks, which
 * needn't keep time with the monitor's. It starts drawing a little before
 * the monitor's vblank, so that the wait for it is short.
 */
void Window_Poll(void);

/*
 * As Window_Poll, while the game waits for the clock to bring something:
 * with an unlimited fps cap, presents a new picture at once, so that
 * pictures are drawn as often as the game leaves time for, and never hold
 * it up.
 */
void Window_PollWhileWaiting(void);

/* How long until the window is next due a picture, in seconds: 0 with an unlimited fps cap, which wants one now. */
double Window_SecondsUntilDraw(void);

#endif /* WINDOW_H */
