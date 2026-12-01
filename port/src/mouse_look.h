#ifndef MOUSE_LOOK_H
#define MOUSE_LOOK_H

/*
 * The mouse turns Mega Man, and tilts him and the camera up and down, by
 * its own moves, each pixel by the same angle however fast it goes,
 * rather than as the right stick, which takes him once round in no less
 * than four seconds.
 */
void MouseLook_Init(void);

/* Called as the game reads the controllers each frame: the mouse's moves until now become this frame's. */
void MouseLook_StartFrame(void);

/* The game gives Mega Man no stick this frame: the mouse's moves are dropped too. */
void MouseLook_DropFrame(void);

#endif /* MOUSE_LOOK_H */
