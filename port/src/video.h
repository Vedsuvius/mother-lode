#ifndef VIDEO_H
#define VIDEO_H

/* Sets up showing the picture, once the window is open. */
void Video_Init(void);

/*
 * At each vblank: takes the picture the GPU is displaying, which the window
 * shows whenever the monitor is due one until the next vblank (window.h).
 * The PS1 sends it to the TV all the time.
 */
void Video_VBlank(void);

/*
 * After the game sets the display (PutDispEnv): moved soon after a vblank,
 * as the game moves it to show a frame it has finished, the window takes
 * it as from that vblank, as the PS1 shows a display moved in its vertical
 * blank from the field straight after.
 */
void Video_DisplaySet(void);

#endif /* VIDEO_H */
