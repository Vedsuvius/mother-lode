#ifndef CROSSHAIR_H
#define CROSSHAIR_H

/*
 * With crosshair on (settings.h), a dot where Mega Man's buster shots go
 * while he fires: while the buster is held or a shot of his is still out,
 * unless he is locked on, as the lock-on reticle shows where they go then.
 *
 * A shot starts at his buster's arm, turned as he faces and looks up or
 * down, and flies a number of frames that his buster's range gives,
 * stopping at the first thing in its way. The dot is where it would stop:
 * the port flies one there itself, with the game's own steps and the
 * game's own test of what stops a shot, and draws the dot about where that
 * place is on the screen, in front of the world.
 */
void Crosshair_Init(void);

#endif /* CROSSHAIR_H */
