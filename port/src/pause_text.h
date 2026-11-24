#ifndef PAUSE_TEXT_H
#define PAUSE_TEXT_H

/*
 * The pause screen says which of the PS1 controller's buttons resumes the
 * game and which exits it; the port has it name the keys or controller
 * buttons that do, as the player has them bound.
 */
#include "common.h"

/* Message_Open is opening message `number` of `messages`: if it is the pause screen's, its text is set. */
void PauseText_Prepare(u32 messages, s32 number);

#endif /* PAUSE_TEXT_H */
