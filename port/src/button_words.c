/*
 * The game's text names some buttons outright: "SELECT button" and "START
 * button", in the tutorial stage's lessons and the Digger's Test, and
 * "(circle) button" with the font's own symbol, in the tutorial and in a
 * hint from Roll. As a message opens, each is replaced by the port's
 * character for a control's glyph followed by " button", or " key" for a
 * key (button_glyphs.h): Menu's for SELECT, Pause's for START, and for the
 * circle the control that presses it where the player is told to.
 * The rest of the words become characters drawn as nothing, so that the
 * message keeps its length, and whatever the game finds in it by its
 * offset stays where it was.
 */
#include "button_words.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "button_glyphs.h"
#include "controls.h"
#include "memory.h"
#include "message.h"
#include "message_text.h"

#define BUTTON_WORD " button"
#define WORDS_SIZE_MOST 16

/*
 * Where the game's text says to press the circle, it means Mega Man's:
 * Interact, which is circle in every button layout. The one lesson that
 * names the Status screen means the screen's own, the menus' Circle.
 */
#define STATUS_SCREEN "Status screen"

typedef struct ButtonWords {
    const char *words;
    Control control;
} ButtonWords;

static const ButtonWords gButtonWords[] = {
    {"SELECT" BUTTON_WORD, CONTROL_MENU},
    {"START" BUTTON_WORD, CONTROL_PAUSE},
};

static s32 ButtonWords_StartsWith(const u8 *text, const char *words) {
    u8 encoded[WORDS_SIZE_MOST];

    MessageText_Encode(words, encoded);
    return memcmp(text, encoded, strlen(words)) == 0;
}

static s32 ButtonWords_Contains(const u8 *text, const char *words) {
    for (; *text != MESSAGE_END; text++) {
        if (ButtonWords_StartsWith(text, words)) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Replaces `length` characters with a control's word character, and the rest with nothing; returns `length`. */
static u32 ButtonWords_Replace(u8 *text, u32 length, Control control) {
    text[0] = ButtonGlyphs_WordCharacter(control);
    memset(text + 1, ButtonGlyphs_NothingCharacter(), length - 1);
    return length;
}

/* Replaces the words at `text`, if it starts with any; returns how many characters they were, or 0. */
static u32 ButtonWords_ReplaceAt(u8 *text, Control circle) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gButtonWords); i++) {
        if (ButtonWords_StartsWith(text, gButtonWords[i].words)) {
            return ButtonWords_Replace(text, strlen(gButtonWords[i].words), gButtonWords[i].control);
        }
    }
    if (text[0] == MESSAGE_CHARACTER_CIRCLE && ButtonWords_StartsWith(text + 1, BUTTON_WORD)) {
        return ButtonWords_Replace(text, 1 + strlen(BUTTON_WORD), circle);
    }
    return 0;
}

/* Message_Open is also called without a table of messages, as 0. */
void ButtonWords_Prepare(u32 messages, s32 number) {
    const u16 *offsets;
    u8 *text;
    Control circle;

    if (messages == 0) {
        return;
    }
    offsets = Memory_HostAddress(messages);
    text = (u8 *)offsets + offsets[number];
    circle = ButtonWords_Contains(text, STATUS_SCREEN) ? CONTROL_CIRCLE : CONTROL_INTERACT;
    while (*text != MESSAGE_END) {
        u32 replaced = ButtonWords_ReplaceAt(text, circle);

        text += replaced != 0 ? replaced : 1;
    }
}
