#ifndef QUIT_H
#define QUIT_H

#include "common.h"

/*
 * Quitting, from the port's menu or the game's Options screen, asks where
 * to: back to the title screen, out of the game, or neither.
 *
 * The title is reached by the game's own reset (func_800B08C8), which
 * otherwise needs select and start held for two seconds in the field: it
 * stops the sound and the disc, plays its swirl and starts the game again
 * from the title. Asked for, the reset is made at the game's next chance:
 * the game's menu, if it is open at its top, is closed first, and the
 * reset waits for the field and for any fade to end. Where the game itself
 * forbids the reset (its flag 0x245, as in some scenes), or outside
 * GAME.BIN, as at the title, the title isn't offered.
 */
void Quit_Init(void);

/*
 * Asks whether to quit, on the menu's panel, with the game paused, starting
 * at staying. Ends the port for out of the game. Returns TRUE if the title
 * was picked, which the game then goes back to, and FALSE for staying.
 * `stay_description` says what staying goes back to.
 */
s32 Quit_Ask(const char *stay_description);

#endif /* QUIT_H */
