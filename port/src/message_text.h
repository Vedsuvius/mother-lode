#ifndef MESSAGE_TEXT_H
#define MESSAGE_TEXT_H

#include "common.h"

/*
 * Text as the game's messages write it (message.h): a byte for each letter,
 * digit, space or mark, with opcodes between.
 */

/*
 * Writes text as messages do, a byte for each character, with no end
 * marked: letters, digits, spaces, the marks MessageText_Decode reads, a
 * colon and a full stop; anything else, which the font may not have, as a
 * question mark.
 */
void MessageText_Encode(const char *text, u8 *encoded);

/*
 * Reads the text a message starts with, up to its first opcode or end, as
 * a C string of at most `size` bytes: its letters, digits, spaces and the
 * marks the names of places use. Anything else reads as '?'.
 */
void MessageText_Decode(const u8 *message, char *text, u32 size);

#endif /* MESSAGE_TEXT_H */
