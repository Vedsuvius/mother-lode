#ifndef PLAYER_INPUT_H
#define PLAYER_INPUT_H

#include "common.h"

/*
 * The game reads the controller in two places: Mega Man's own code, and
 * everything else. The port gives each its own reading (controls.h).
 */
void PlayerInput_Init(void);

/* Whether the title's demo is playing: the game gives Mega Man a recording's controls, not the player's. */
s32 PlayerInput_DemoIsPlaying(void);

/*
 * Whether the opening after the boot logos is running hidden: skipped by
 * the Skip opening setting, it isn't shown or heard until the game leaves
 * it for the title.
 */
s32 PlayerInput_OpeningIsHidden(void);

/* The PS1 buttons the button layout chosen in the game's options gives one of its actions (controls.c). */
u16 PlayerInput_ActionButtons(u32 action);

/*
 * Whether Mega Man, on his feet with shoes that skate where he is, would
 * start skating if he stood still with the game's button for it held.
 */
s32 PlayerInput_SkatesCanStart(void);

/* Whether he is skating, on the ground or in the air off a ramp or a ledge. */
s32 PlayerInput_IsSkating(void);

/* Whether the shoes he has on skate where he is. */
s32 PlayerInput_ShoesSkateHere(void);

#endif /* PLAYER_INPUT_H */
