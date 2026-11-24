#ifndef BUTTON_WORDS_H
#define BUTTON_WORDS_H

#include "common.h"

/*
 * The game's text names some of the PS1 controller's buttons in words or
 * by the font's own symbols: "SELECT button", "START button", "(circle)
 * button". The port has them name what the player's controls are bound to.
 */

/* Message_Open is opening message `number` of `messages`: such words in it are replaced. */
void ButtonWords_Prepare(u32 messages, s32 number);

#endif /* BUTTON_WORDS_H */
