#ifndef BUTTON_PIECES_H
#define BUTTON_PIECES_H

#include "common.h"

/*
 * The game's text names the button for one of its actions with message
 * opcode 34, by the button layout chosen in its options. The port has it
 * name what the player's controls for the action are bound to.
 */

/* A message is opening: the pieces opcode 34 shows are written for the controls as they are bound now. */
void ButtonPieces_Prepare(void);

#endif /* BUTTON_PIECES_H */
