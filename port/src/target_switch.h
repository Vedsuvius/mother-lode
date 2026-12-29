#ifndef TARGET_SWITCH_H
#define TARGET_SWITCH_H

#include "common.h"

/*
 * Switching targets while locked on. The game locks on to the nearest
 * target and keeps to it: the only way to another is to let go, lock on
 * again, which picks the nearest but the last, and hope. With this, a
 * nudge of the controller's right stick to one side while locked on moves
 * the lock to the next target on that side, as the camera sees them.
 *
 * Each frame the game lists everything that can be hit (its colliders),
 * and its func_8004356C picks the target from the list, or while locked on
 * finds the one whose owner's id the player holds. The port changes that
 * id just before, to the owner of the collider it picks itself, so the
 * game carries on with the new target as its own.
 */
void TargetSwitch_Init(void);

/* The controller's right stick is this far to the right, from -1 to 1: once each time the input is read. */
void TargetSwitch_NoteStick(float right);

#endif /* TARGET_SWITCH_H */
