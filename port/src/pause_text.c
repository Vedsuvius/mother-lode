/*
 * The pause screen's text, message PAUSE_MESSAGE of the messages at
 * PAUSE_MESSAGES, which func_800AF1FC opens, reads: PAUSE, then "START
 * button: Resume Game" and "SELECT button: Exit Game". The game resumes
 * for the PS1's Start and exits for its Select, which the port's Pause and
 * Menu press (controls.h). As the message opens (message_open.h), its two
 * lines are written again with the glyphs (button_glyphs.h) of what Pause
 * and Menu are bound to on the device the player is using, such as an
 * Enter keycap before "Resume Game", the actions lined up a gap after the
 * wider glyph, and no further in than the game has them. The message can't
 * grow into the next one, so the two glyphs share the room the game's
 * words leave, and a keycap's name is cut short to its share and to the
 * room before its action.
 */
#include "pause_text.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "button_glyphs.h"
#include "controls.h"
#include "input.h"
#include "memory.h"
#include "message.h"
#include "message_text.h"
#include "port.h"

/* D_8006C758, and the pause screen's text among them. */
#define PAUSE_MESSAGES 0x8006C758
#define PAUSE_MESSAGE 7
/* The text is far shorter than this. */
#define MESSAGE_SIZE_MOST 256

/* The game's lines start with "START". */
#define LINES_START_TEXT "START"
#define LINES 2
/* The game leaves this gap between "button:" and each action; a glyph leaves it too. */
#define ACTION_GAP 12
/* A pen move is the opcode's two bytes and its operand. */
#define MOVE_PEN_SIZE 3

/* Each line: the control that presses the button the game reads for it, and what the game then does. */
typedef struct PauseLine {
    Control control;
    const char *action;
} PauseLine;

static const PauseLine gLines[LINES] = {{CONTROL_PAUSE, "Resume Game"}, {CONTROL_MENU, "Exit Game"}};

static u8 *gMessage;
/* Where the lines start in the message, and how far into a line, in pixels, the game starts the actions. */
static u32 gLinesStart;
static s32 gGameActionColumn;
/* How many characters each line's glyph has room for. */
static u32 gGlyphRoom;
/* What follows the lines, as the game has it, to the message's end. */
static u8 gEnd[MESSAGE_SIZE_MOST];
static u32 gEndLength;

/* Where text is in the message, from `from`. */
static u32 PauseText_Find(const char *text, u32 from) {
    u8 encoded[MESSAGE_SIZE_MOST];
    u32 length = strlen(text);
    u32 i;

    MessageText_Encode(text, encoded);
    for (i = from; i + length <= MESSAGE_SIZE_MOST; i++) {
        if (memcmp(gMessage + i, encoded, length) == 0) {
            return i;
        }
    }
    Port_Fatal("the pause screen's text has no \"%s\"", text);
}

/*
 * Finds where the game's lines and their actions start, keeps what
 * follows them, and shares out the room the lines take between the two
 * glyphs, less what the rest of each line needs: its pen move and its
 * action, and a new line between them.
 */
static void PauseText_Measure(void) {
    const u16 *offsets = Memory_HostAddress(PAUSE_MESSAGES);
    const char *last_action = gLines[LINES - 1].action;
    u32 rest = LINES - 1;
    u32 first_action;
    u32 end_start;
    u32 end;
    u32 i;

    gMessage = (u8 *)offsets + offsets[PAUSE_MESSAGE];
    gLinesStart = PauseText_Find(LINES_START_TEXT, 0);
    first_action = PauseText_Find(gLines[0].action, gLinesStart);
    gGameActionColumn = ButtonGlyphs_Width(gMessage + gLinesStart, first_action - gLinesStart);
    end_start = PauseText_Find(last_action, first_action) + strlen(last_action);
    for (end = end_start; gMessage[end] != MESSAGE_END; end++) {
    }
    gEndLength = end + 1 - end_start;
    memcpy(gEnd, gMessage + end_start, gEndLength);
    for (i = 0; i < LINES; i++) {
        rest += MOVE_PEN_SIZE + strlen(gLines[i].action);
    }
    gGlyphRoom = (end_start - gLinesStart - rest) / LINES;
}

/*
 * Writes the glyph of what a control is bound to, a keycap's name cut
 * short to leave ACTION_GAP before where the game has the actions.
 */
static u32 PauseText_WriteGlyph(Control control, u8 *text) {
    Binding binding = Input_ControlBinding(control);
    u32 room = gGlyphRoom;
    u32 length = ButtonGlyphs_Write(binding, text, room);

    while (length > 0 && ButtonGlyphs_Width(text, length) + ACTION_GAP > gGameActionColumn) {
        length = ButtonGlyphs_Write(binding, text, --room);
    }
    return length;
}

void PauseText_Prepare(u32 messages, s32 number) {
    u8 glyphs[LINES][MESSAGE_SIZE_MOST];
    u32 glyph_lengths[LINES];
    u8 lines[MESSAGE_SIZE_MOST];
    s32 action_column = 0;
    u32 length = 0;
    u32 i;

    if (messages != PAUSE_MESSAGES || number != PAUSE_MESSAGE) {
        return;
    }
    if (gMessage == NULL) {
        PauseText_Measure();
    }
    for (i = 0; i < LINES; i++) {
        glyph_lengths[i] = PauseText_WriteGlyph(gLines[i].control, glyphs[i]);
        action_column = SDL_max(action_column, ButtonGlyphs_Width(glyphs[i], glyph_lengths[i]) + ACTION_GAP);
    }
    for (i = 0; i < LINES; i++) {
        if (i > 0) {
            lines[length++] = MESSAGE_NEW_LINE;
        }
        memcpy(lines + length, glyphs[i], glyph_lengths[i]);
        length += glyph_lengths[i];
        lines[length++] = MESSAGE_OPCODE_PREFIX;
        lines[length++] = MESSAGE_OPCODE_MOVE_PEN;
        lines[length++] = action_column - ButtonGlyphs_Width(glyphs[i], glyph_lengths[i]);
        MessageText_Encode(gLines[i].action, lines + length);
        length += strlen(gLines[i].action);
    }
    memcpy(lines + length, gEnd, gEndLength);
    memcpy(gMessage + gLinesStart, lines, length + gEndLength);
}
