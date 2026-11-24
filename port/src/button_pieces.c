/*
 * Message opcode 34 runs a piece of script from D_800701B0, as opcode 32
 * runs one from D_8006CFCC: the piece D_8006B8B8 gives for its operand, an
 * action, in the row for the button layout chosen in the game's options,
 * such as "<circle> button" for Interact. Nothing else runs those pieces.
 *
 * The port takes the room the game's pieces take, shares it out among the
 * operands, and has every row give operand n piece n. As each message
 * opens, it writes each piece again: the glyphs (button_glyphs.h) of what
 * the action's controls are bound to on the device the player is using,
 * followed, as the game's are, by " button", or " key" for a key; a stick,
 * or the mouse, is its glyph alone.
 */
#include "button_pieces.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "button_glyphs.h"
#include "controls.h"
#include "input.h"
#include "memory.h"
#include "message.h"
#include "message_text.h"

/* D_800701B0, which starts with each piece's offset from it, and D_8006B8B8. */
#define PIECES 0x800701B0
#define LAYOUT_PIECES 0x8006B8B8
/* The game's pieces for opcode 34, and its rows: three layouts for a controller without sticks, then four with. */
#define GAME_PIECES 22
#define LAYOUTS 7
#define OPERANDS 12
#define RETURN_SIZE 2

/*
 * The operand in the one message that names the skates' button, the Jet
 * Skates' description, where the game has Interact's. The port gives it
 * an operand of its own, for what skates on the device the player is using.
 */
#define SKATES_TEXT_OPERAND 0x8006EA85
#define OPERAND_FOR_SKATES 5

typedef enum OperandKind {
    OPERAND_ACTION, /* a control's button */
    OPERAND_SKATE,  /* Skate's binding, or Interact's where it has none */
    OPERAND_MOVE,   /* the left stick, or the keys that move */
    OPERAND_TURN,   /* the buttons that turn, or the mouse */
    OPERAND_LOOK    /* the right stick, or the mouse, or the keys that look */
} OperandKind;

typedef struct Operand {
    OperandKind kind;
    Control control; /* for OPERAND_ACTION */
} Operand;

/*
 * What each operand names, as the game's pieces have it. Operands 5 and 6
 * call the left stick in the layouts with sticks too, but no text on the
 * disc uses them, so the port takes 5 for the skates. That 6 is moving too
 * is a guess.
 */
static const Operand gOperands[OPERANDS] = {
    {OPERAND_ACTION, CONTROL_SPECIAL_WEAPON},
    {OPERAND_ACTION, CONTROL_BUSTER},
    {OPERAND_ACTION, CONTROL_JUMP},
    {OPERAND_ACTION, CONTROL_INTERACT},
    {OPERAND_MOVE, CONTROL_COUNT},
    [OPERAND_FOR_SKATES] = {OPERAND_SKATE, CONTROL_COUNT},
    {OPERAND_MOVE, CONTROL_COUNT},
    {OPERAND_TURN, CONTROL_COUNT},
    {OPERAND_ACTION, CONTROL_LOCK_ON},
    {OPERAND_LOOK, CONTROL_COUNT},
    {OPERAND_ACTION, CONTROL_MENU},
    {OPERAND_ACTION, CONTROL_PAUSE},
};

/* The keys that move, in the order a keyboard has them: W, A, S and D. */
static const Control gMoveControls[] = {CONTROL_MOVE_FORWARD, CONTROL_MOVE_LEFT, CONTROL_MOVE_BACK,
                                        CONTROL_MOVE_RIGHT};
static const Control gTurnControls[] = {CONTROL_TURN_LEFT, CONTROL_TURN_RIGHT};
static const Control gLookControls[] = {CONTROL_LOOK_UP, CONTROL_LOOK_DOWN};

/* How much room each piece has, its return included, or 0 before the port has taken the pieces over. */
static u32 gPieceRoom;

/* Writes text, if there is room for all of it; returns how much it wrote. */
static u32 ButtonPieces_WriteText(const char *words, u8 *text, u32 room) {
    u32 length = strlen(words);

    if (length > room) {
        return 0;
    }
    MessageText_Encode(words, text);
    return length;
}

static u32 ButtonPieces_WriteGlyph(ButtonGlyph glyph, u8 *text, u32 room) {
    if (room == 0) {
        return 0;
    }
    text[0] = ButtonGlyphs_Character(glyph);
    return 1;
}

/*
 * Writes what controls are bound to on a device, then " key" or " button"
 * as the first is a key or not, " keys" or " buttons" for more than one.
 * Controls with nothing bound there are left out.
 */
static u32 ButtonPieces_WriteControls(const Control *controls, u32 count, s32 controller, u8 *text, u32 room) {
    u32 length = 0;
    u32 written = 0;
    s32 keys = FALSE;
    u32 i;

    for (i = 0; i < count; i++) {
        Binding binding = Input_DeviceBinding(controls[i], controller);

        if (binding.kind == BINDING_NONE) {
            continue;
        }
        keys = written == 0 ? binding.kind == BINDING_KEY : keys;
        length += ButtonGlyphs_Write(binding, text + length, room - length);
        written++;
    }
    if (keys) {
        return length + ButtonPieces_WriteText(written > 1 ? " keys" : " key", text + length, room - length);
    }
    return length + ButtonPieces_WriteText(written > 1 ? " buttons" : " button", text + length, room - length);
}

static s32 ButtonPieces_HasBinding(Control control, s32 controller) {
    return Input_DeviceBinding(control, controller).kind != BINDING_NONE;
}

/*
 * The controls for turning or looking on the device the player is using,
 * if they are bound there; otherwise a stick on a controller, or the mouse.
 */
static u32 ButtonPieces_WriteControlsOr(const Control *controls, u32 count, ButtonGlyph stick, u8 *text, u32 room) {
    s32 controller = Input_UsingController();

    if (ButtonPieces_HasBinding(controls[0], controller)) {
        return ButtonPieces_WriteControls(controls, count, controller, text, room);
    }
    return ButtonPieces_WriteGlyph(controller ? stick : BUTTON_GLYPH_MOUSE, text, room);
}

/* A control's binding on the device the player is using, or with none there on the other. */
static u32 ButtonPieces_WriteAction(Control control, u8 *text, u32 room) {
    s32 controller = Input_UsingController();

    if (!ButtonPieces_HasBinding(control, controller)) {
        controller = !controller;
    }
    return ButtonPieces_WriteControls(&control, 1, controller, text, room);
}

/* What skates on the device the player is using: Skate if it is bound there, or else Interact. */
static Control ButtonPieces_SkatingControl(void) {
    return ButtonPieces_HasBinding(CONTROL_SKATE, Input_UsingController()) ? CONTROL_SKATE : CONTROL_INTERACT;
}

static u32 ButtonPieces_WriteOperand(const Operand *operand, u8 *text, u32 room) {
    switch (operand->kind) {
    case OPERAND_ACTION:
        return ButtonPieces_WriteAction(operand->control, text, room);
    case OPERAND_SKATE:
        return ButtonPieces_WriteAction(ButtonPieces_SkatingControl(), text, room);
    case OPERAND_MOVE:
        if (Input_UsingController()) {
            return ButtonPieces_WriteGlyph(BUTTON_GLYPH_LEFT_STICK, text, room);
        }
        return ButtonPieces_WriteControls(gMoveControls, SDL_arraysize(gMoveControls), FALSE, text, room);
    case OPERAND_TURN:
        return ButtonPieces_WriteControlsOr(gTurnControls, SDL_arraysize(gTurnControls), BUTTON_GLYPH_RIGHT_STICK,
                                            text, room);
    case OPERAND_LOOK:
        if (Input_UsingController()) {
            return ButtonPieces_WriteGlyph(BUTTON_GLYPH_RIGHT_STICK, text, room);
        }
        return ButtonPieces_WriteControlsOr(gLookControls, SDL_arraysize(gLookControls), BUTTON_GLYPH_RIGHT_STICK,
                                            text, room);
    }
    return 0;
}

/*
 * Shares the room from the game's first piece to the end of its last out
 * among the operands, has every layout give each its own piece, and has
 * the Jet Skates' description name the skates' operand.
 */
static void ButtonPieces_TakeOver(void) {
    u8 *pieces = Memory_HostAddress(PIECES);
    u16 *offsets = (u16 *)pieces;
    u8 *layouts = Memory_HostAddress(LAYOUT_PIECES);
    u32 start = offsets[0];
    u32 end = offsets[GAME_PIECES - 1];
    u32 i;

    while (!(pieces[end] == MESSAGE_OPCODE_PREFIX && pieces[end + 1] == MESSAGE_OPCODE_RETURN)) {
        end++;
    }
    gPieceRoom = (end + RETURN_SIZE - start) / OPERANDS;
    for (i = 0; i < OPERANDS; i++) {
        offsets[i] = start + i * gPieceRoom;
    }
    for (i = 0; i < LAYOUTS * OPERANDS; i++) {
        layouts[i] = i % OPERANDS;
    }
    *(u8 *)Memory_HostAddress(SKATES_TEXT_OPERAND) = OPERAND_FOR_SKATES;
}

void ButtonPieces_Prepare(void) {
    u8 *pieces = Memory_HostAddress(PIECES);
    const u16 *offsets = (const u16 *)pieces;
    u32 i;

    if (gPieceRoom == 0) {
        ButtonPieces_TakeOver();
    }
    for (i = 0; i < OPERANDS; i++) {
        u8 *piece = pieces + offsets[i];
        u32 length = ButtonPieces_WriteOperand(&gOperands[i], piece, gPieceRoom - RETURN_SIZE);

        piece[length] = MESSAGE_OPCODE_PREFIX;
        piece[length + 1] = MESSAGE_OPCODE_RETURN;
    }
}
