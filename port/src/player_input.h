#ifndef PLAYER_INPUT_H
#define PLAYER_INPUT_H

#include "common.h"

/*
 * The game reads the controller in two places: Mega Man's own code, and
 * everything else. The port gives each its own reading (controls.h).
 */
void PlayerInput_Init(void);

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
