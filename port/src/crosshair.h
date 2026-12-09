#ifndef CROSSHAIR_H
#define CROSSHAIR_H

/*
 * With crosshair on (settings.h), a dot where Mega Man's shots go while he
 * fires: while the buster is held or a shot of its is still out, or while
 * a special weapon that shoots is in use or held, unless he is locked on,
 * as the lock-on reticle shows where they go then. The Lifter shows none,
 * and nor do the special weapons that put no shot out.
 *
 * A shot starts at the arm that fires it, turned as he faces and looks up
 * or down, and flies a number of frames that the weapon's range gives,
 * stopping at the first thing in its way. The dot is where it would stop:
 * the port flies one there itself, with the game's own test of what stops
 * a shot, and draws the dot about where that place is on the screen, in
 * front of the world. The buster's shot is flown with the game's own
 * steps. Of the special weapons only the Machine Gun Arm's was measured;
 * the others' are flown as its is (crosshair.c).
 */
void Crosshair_Init(void);

#endif /* CROSSHAIR_H */
