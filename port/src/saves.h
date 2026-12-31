#ifndef SAVES_H
#define SAVES_H

#include "common.h"

/*
 * Saves: the game saves and loads among the player's save files
 * (save_files.h), as many as they make, and never asks for a memory card.
 *
 * The title's load screen and each save point's save screen ask which
 * memory card slot to use, then list the card's five saves to pick from,
 * both as messages with a choice (message.h). The port answers the first
 * itself, with slot 1, and in place of the list shows one of its own, of
 * every save file, on the settings menu's panel (menu.h); the slot's name
 * over the list and the summary of the save picked under it are left out.
 * The card in slot 1 (memory_card.h) then holds the save picked as the
 * game's first save file, or for a new save none, and the game is
 * answered with its first save: it loads it, or saves over it, asking
 * first as it does. Once the game has written a save, its file has it too.
 *
 * As the game starts, its logos look through the card's saves for records
 * of finished games, which unlock New Game's difficulties; the port looks
 * through every save file instead.
 */

/*
 * Keeps the saves in `folder` (save_files.h). While it has none, the saves
 * on the memory card file at `old_card_path`, which the port kept its card
 * in before, are copied to it as the game starts or a save screen opens.
 */
void Saves_Init(const char *folder, const char *old_card_path);

/*
 * Message_Open is opening message `number` of `messages` in window
 * `window`: returns TRUE if the message is one of the save screens' that
 * the port shows its own way, and so isn't opened. A question is answered
 * as if the player had answered it in the window.
 */
s32 Saves_TakeMessage(s32 window, u32 messages, s32 number);

#endif /* SAVES_H */
