#include "message_text.h"

#include "message.h"

#define LETTERS 26
#define DIGITS 10

/*
 * Marks, as the names of places use them: the apostrophe of "Master's
 * Room", and the hyphen of "Sulphur-Bottom", which the game's other
 * messages double for a dash.
 */
#define MESSAGE_CHARACTER_APOSTROPHE 0x0C
#define MESSAGE_CHARACTER_HYPHEN 0x61
/*
 * The colon of the pause screen's "START button:", the question mark of
 * the card's questions, and a comma and full stop.
 */
#define MESSAGE_CHARACTER_COLON 0x13
#define MESSAGE_CHARACTER_QUESTION_MARK 0x0E
#define MESSAGE_CHARACTER_COMMA 0x59
#define MESSAGE_CHARACTER_FULL_STOP 0x5B

static u8 MessageText_EncodeCharacter(char character) {
    if (character >= 'A' && character <= 'Z') {
        return MESSAGE_CHARACTER_CAPITAL_A + (character - 'A');
    }
    if (character >= 'a' && character <= 'z') {
        return MESSAGE_CHARACTER_SMALL_A + (character - 'a');
    }
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    switch (character) {
    case ' ':
        return MESSAGE_CHARACTER_SPACE;
    case '\'':
        return MESSAGE_CHARACTER_APOSTROPHE;
    case '-':
        return MESSAGE_CHARACTER_HYPHEN;
    case ':':
        return MESSAGE_CHARACTER_COLON;
    case ',':
        return MESSAGE_CHARACTER_COMMA;
    case '.':
        return MESSAGE_CHARACTER_FULL_STOP;
    default:
        return MESSAGE_CHARACTER_QUESTION_MARK;
    }
}

void MessageText_Encode(const char *text, u8 *encoded) {
    for (; *text != '\0'; text++, encoded++) {
        *encoded = MessageText_EncodeCharacter(*text);
    }
}

static char MessageText_DecodeCharacter(u8 character) {
    if (character >= MESSAGE_CHARACTER_CAPITAL_A && character < MESSAGE_CHARACTER_CAPITAL_A + LETTERS) {
        return 'A' + (character - MESSAGE_CHARACTER_CAPITAL_A);
    }
    if (character >= MESSAGE_CHARACTER_SMALL_A && character < MESSAGE_CHARACTER_SMALL_A + LETTERS) {
        return 'a' + (character - MESSAGE_CHARACTER_SMALL_A);
    }
    if (character < DIGITS) {
        return '0' + character;
    }
    switch (character) {
    case MESSAGE_CHARACTER_SPACE:
        return ' ';
    case MESSAGE_CHARACTER_APOSTROPHE:
        return '\'';
    case MESSAGE_CHARACTER_HYPHEN:
        return '-';
    default:
        return '?';
    }
}

/* From MESSAGE_CHARACTER_WIDE, characters are two bytes and opcodes begin: a name has neither. */
void MessageText_Decode(const u8 *message, char *text, u32 size) {
    u32 length = 0;

    for (; *message < MESSAGE_CHARACTER_WIDE && length + 1 < size; message++) {
        text[length++] = MessageText_DecodeCharacter(*message);
    }
    text[length] = '\0';
}
