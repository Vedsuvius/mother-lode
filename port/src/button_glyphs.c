/*
 * The font's texture page (MESSAGE_TEXTURE_PAGE, at FONT_PAGE_X and
 * FONT_PAGE_Y in video memory) holds two fonts in each 4-bit texel: the
 * Japanese one in the high two bits, and in the low two the English one,
 * whose cells from FIRST_FREE_CELL on are only boxes the game never draws.
 * The port writes its glyphs' pictures there, in the low bits, with the
 * text's colour table's three greys (TEXEL_LIGHT and on).
 *
 * Characters from FIRST_FREE_CELL on are unused too, and the port draws
 * those that are glyphs in place of Message_DrawCharacter, as it draws a
 * character: a sprite of a cell with its texture page. Where the game's
 * text uses one of the font's own PS1 buttons, the port draws the glyph of
 * the control it stands for instead, the menus' (gPlayStationCharacters),
 * unless that is bound to the very button on a PlayStation controller; the
 * port writes the font's PS1 buttons as characters of its own. Its
 * characters for a control's glyph followed by " button", or " key" for a
 * key, and for nothing, stand in for words of the game's text
 * (button_words.h). A glyph is drawn
 * from one or two cells, one over the other, each tinted as the GPU tints
 * a sprite by its colour: the font's PS1 buttons are a dark disc with a
 * coloured symbol, and so are the port's. A keycap is KEYCAP_OPEN, the
 * key's name in the font, and KEYCAP_CLOSE, which draws a box behind the
 * name: the ordering table draws what is added to an entry last first.
 */
#include "button_glyphs.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bridge.h"
#include "display.h"
#include "gpu.h"
#include "input.h"
#include "kernel_memory.h"
#include "memory.h"
#include "message.h"
#include "message_text.h"
#include "native.h"
#include "primitive.h"
#include "scratchpad.h"
#include "symbols.h"
#include "vram_writes.h"

/* MESSAGE_TEXTURE_PAGE's place in video memory, in 16-bit pixels, each 4 texels. */
#define FONT_PAGE_X 960
#define FONT_PAGE_Y 256
#define TEXELS_PER_PIXEL 4
#define TEXEL_BITS 4
#define ENGLISH_TEXEL_MASK 3
/* The font's cells, 20 to a row, as Message_DrawCharacter has them. */
#define CELL_SIZE 12
#define CELLS_PER_ROW 20
#define CELL_PIXELS (CELL_SIZE / TEXELS_PER_PIXEL)
#define FONT_PAGE_PIXELS 64
#define FIRST_FREE_CELL 0x78

/* The text's colour table (D_80078C0C[0]), and the font's PS1 buttons' widths. */
#define TEXT_COLOR_TABLE 0x80078C0C
#define CHARACTER_WIDTHS 0x8006B90C
#define GLYPH_WIDTH 12

/* A sprite's colour draws a texel as it is with 128 a channel; a pen's brightness does with 8 (message.h). */
#define TINT_UNCHANGED 128
#define BRIGHTNESS_UNCHANGED 8

/* A keycap's box: from the line above the text to the one below, its sides a pixel out, and a pixel after it. */
#define KEYCAP_PADDING 3
#define KEYCAP_GAP 1
#define KEYCAP_HEIGHT (CELL_SIZE + 3)
/* A keycap's characters: its two ends, and a letter of the name at least. */
#define KEYCAP_ENDS 2
#define KEYCAP_ROOM_LEAST (KEYCAP_ENDS + 1)
static const SDL_Color KEYCAP_EDGE = {144, 144, 152, 255};
static const SDL_Color KEYCAP_FACE = {48, 52, 64, 255};

typedef enum Cell {
    CELL_DISC,
    CELL_LETTER_A,
    CELL_LETTER_B,
    CELL_LETTER_X,
    CELL_LETTER_Y,
    CELL_LETTER_L,
    CELL_LETTER_R,
    CELL_MENU,
    CELL_VIEW,
    CELL_ARROW_LEFT,
    CELL_ARROW_RIGHT,
    CELL_MINUS,
    CELL_PLUS,
    CELL_DPAD,
    CELL_DPAD_UP,
    CELL_DPAD_DOWN,
    CELL_DPAD_LEFT,
    CELL_DPAD_RIGHT,
    CELL_MOUSE,
    CELL_MOUSE_LEFT,
    CELL_MOUSE_RIGHT,
    CELL_MOUSE_MIDDLE,
    CELL_COUNT
} Cell;

/* The rows of the font's cells the glyphs' pictures take. */
#define CELL_ROWS ((FIRST_FREE_CELL + CELL_COUNT - 1) / CELLS_PER_ROW - FIRST_FREE_CELL / CELLS_PER_ROW + 1)

/* Each cell's texels: '.' for none, and 1 to 3 for the text's light, middle and dark grey. */
static const char *const gCells[CELL_COUNT][CELL_SIZE] = {
    [CELL_DISC] = {"............", "....333.....", "..3333333...", ".333333333..", ".333333333..", "33333333333.",
                   "33333333333.", "33333333333.", ".333333333..", ".333333333..", "..3333333...", "....333....."},
    [CELL_LETTER_A] = {"............", "............", "............", "....111.....", "...1...1....", "...1...1....",
                       "...11111....", "...1...1....", "...1...1....", "...1...1....", "............", "............"},
    [CELL_LETTER_B] = {"............", "............", "............", "...1111.....", "...1...1....", "...1...1....",
                       "...1111.....", "...1...1....", "...1...1....", "...1111.....", "............", "............"},
    [CELL_LETTER_X] = {"............", "............", "............", "...1...1....", "...1...1....", "....1.1.....",
                       ".....1......", "....1.1.....", "...1...1....", "...1...1....", "............", "............"},
    [CELL_LETTER_Y] = {"............", "............", "............", "...1...1....", "...1...1....", "....1.1.....",
                       ".....1......", ".....1......", ".....1......", ".....1......", "............", "............"},
    [CELL_LETTER_L] = {"............", "............", "............", "...1........", "...1........", "...1........",
                       "...1........", "...1........", "...1........", "...11111....", "............", "............"},
    [CELL_LETTER_R] = {"............", "............", "............", "...1111.....", "...1...1....", "...1...1....",
                       "...1111.....", "...1.1......", "...1..1.....", "...1...1....", "............", "............"},
    [CELL_MENU] = {"............", "............", "............", "............", "...11111....", "............",
                   "...11111....", "............", "...11111....", "............", "............", "............"},
    [CELL_VIEW] = {"............", "............", "............", "...1111.....", "...1..1.....", "...1.1111...",
                   "...111..1...", ".....1..1...", ".....1111...", "............", "............", "............"},
    [CELL_ARROW_LEFT] = {"............", "............", "............", "......1.....", ".....11.....",
                         "....111.....", "...1111.....", "....111.....", ".....11.....", "......1.....",
                         "............", "............"},
    [CELL_ARROW_RIGHT] = {"............", "............", "............", "....1.......", "....11......",
                          "....111.....", "....1111....", "....111.....", "....11......", "....1.......",
                          "............", "............"},
    [CELL_MINUS] = {"............", "............", "............", "............", "............", "............",
                    "...11111....", "............", "............", "............", "............", "............"},
    [CELL_PLUS] = {"............", "............", "............", "............", ".....1......", ".....1......",
                   "...11111....", ".....1......", ".....1......", "............", "............", "............"},
    [CELL_DPAD] = {"............", "............", "....333.....", "....323.....", "....323.....", ".333323333..",
                   ".322222223..", ".333323333..", "....323.....", "....323.....", "....333.....", "............"},
    [CELL_DPAD_UP] = {"............", "............", "............", ".....1......", ".....1......", ".....1......",
                      "............", "............", "............", "............", "............", "............"},
    [CELL_DPAD_DOWN] = {"............", "............", "............", "............", "............", "............",
                        "............", ".....1......", ".....1......", ".....1......", "............", "............"},
    [CELL_DPAD_LEFT] = {"............", "............", "............", "............", "............", "............",
                        "..111.......", "............", "............", "............", "............", "............"},
    [CELL_DPAD_RIGHT] = {"............", "............", "............", "............", "............",
                         "............", "......111...", "............", "............", "............",
                         "............", "............"},
    [CELL_MOUSE] = {"............", "....33333...", "...3223223..", "...3223223..", "...3223223..", "...3333333..",
                    "...3222223..", "...3222223..", "...3222223..", "...3222223..", "....33333...", "............"},
    [CELL_MOUSE_LEFT] = {"............", "............", "....11......", "....11......", "....11......",
                         "............", "............", "............", "............", "............",
                         "............", "............"},
    [CELL_MOUSE_RIGHT] = {"............", "............", ".......11...", ".......11...", ".......11...",
                          "............", "............", "............", "............", "............",
                          "............", "............"},
    [CELL_MOUSE_MIDDLE] = {"............", "............", "......1.....", "......1.....", "......1.....",
                           "............", "............", "............", "............", "............",
                           "............", "............"},
};

/* How the GPU tints a sprite: each channel times this over TINT_UNCHANGED. */
typedef struct Tint {
    u8 red;
    u8 green;
    u8 blue;
} Tint;

/* Initializers rather than constants, as the glyph table's initializer can only be built from those in standard C. */
#define TINT_PLAIN {TINT_UNCHANGED, TINT_UNCHANGED, TINT_UNCHANGED}
/* The text's dark grey (72, 80, 96) as the font's PS1 buttons' discs are, (96, 88, 88). */
#define TINT_DISC {171, 141, 117}
/* The text's light grey (224, 216, 208) as an Xbox controller's buttons' colours, and a lit part's. */
#define TINT_GREEN {68, 128, 64}
#define TINT_RED {137, 66, 64}
#define TINT_BLUE {59, 90, 148}
#define TINT_YELLOW {137, 123, 59}

#define LAYERS_MOST 2

typedef struct Layer {
    Cell cell;
    Tint tint;
} Layer;

typedef struct Glyph {
    Layer layers[LAYERS_MOST];
    u32 layer_count;
} Glyph;

/* The font's own PS1 buttons, from MESSAGE_CHARACTER_CIRCLE. */
#define PLAYSTATION_CHARACTERS 8

/* The glyphs, those callers name first. */
typedef enum GlyphNumber {
    GLYPH_LEFT_STICK = BUTTON_GLYPH_LEFT_STICK,
    GLYPH_RIGHT_STICK = BUTTON_GLYPH_RIGHT_STICK,
    GLYPH_MOUSE = BUTTON_GLYPH_MOUSE,
    GLYPH_XBOX_A,
    GLYPH_XBOX_B,
    GLYPH_XBOX_X,
    GLYPH_XBOX_Y,
    GLYPH_PLAIN_A,
    GLYPH_PLAIN_B,
    GLYPH_PLAIN_X,
    GLYPH_PLAIN_Y,
    GLYPH_MENU,
    GLYPH_VIEW,
    GLYPH_BACK,
    GLYPH_START,
    GLYPH_MINUS,
    GLYPH_PLUS,
    GLYPH_DPAD_UP,
    GLYPH_DPAD_DOWN,
    GLYPH_DPAD_LEFT,
    GLYPH_DPAD_RIGHT,
    GLYPH_MOUSE_LEFT,
    GLYPH_MOUSE_RIGHT,
    GLYPH_MOUSE_MIDDLE,
    GLYPH_KEYCAP_OPEN,
    GLYPH_KEYCAP_CLOSE,
    /* The font's own PS1 buttons, as the port writes them: its characters from MESSAGE_CHARACTER_CIRCLE, in order. */
    GLYPH_PLAYSTATION_FIRST,
    GLYPH_PLAYSTATION_LAST = GLYPH_PLAYSTATION_FIRST + PLAYSTATION_CHARACTERS - 1,
    /* Drawn as nothing, taking no room. */
    GLYPH_NOTHING,
    /* A control's glyph and " button" or " key", for each control in order. */
    GLYPH_WORDS_FIRST,
    GLYPH_COUNT = GLYPH_WORDS_FIRST + CONTROL_COUNT
} GlyphNumber;

#define ON_DISC(cell, tint) {{{CELL_DISC, TINT_DISC}, {cell, tint}}, 2}
#define LIT(base, part) {{{base, TINT_PLAIN}, {part, TINT_YELLOW}}, 2}

static const Glyph gGlyphs[GLYPH_COUNT] = {
    [GLYPH_LEFT_STICK] = ON_DISC(CELL_LETTER_L, TINT_PLAIN),
    [GLYPH_RIGHT_STICK] = ON_DISC(CELL_LETTER_R, TINT_PLAIN),
    [GLYPH_MOUSE] = {{{CELL_MOUSE, TINT_PLAIN}}, 1},
    [GLYPH_XBOX_A] = ON_DISC(CELL_LETTER_A, TINT_GREEN),
    [GLYPH_XBOX_B] = ON_DISC(CELL_LETTER_B, TINT_RED),
    [GLYPH_XBOX_X] = ON_DISC(CELL_LETTER_X, TINT_BLUE),
    [GLYPH_XBOX_Y] = ON_DISC(CELL_LETTER_Y, TINT_YELLOW),
    [GLYPH_PLAIN_A] = ON_DISC(CELL_LETTER_A, TINT_PLAIN),
    [GLYPH_PLAIN_B] = ON_DISC(CELL_LETTER_B, TINT_PLAIN),
    [GLYPH_PLAIN_X] = ON_DISC(CELL_LETTER_X, TINT_PLAIN),
    [GLYPH_PLAIN_Y] = ON_DISC(CELL_LETTER_Y, TINT_PLAIN),
    [GLYPH_MENU] = ON_DISC(CELL_MENU, TINT_PLAIN),
    [GLYPH_VIEW] = ON_DISC(CELL_VIEW, TINT_PLAIN),
    [GLYPH_BACK] = ON_DISC(CELL_ARROW_LEFT, TINT_PLAIN),
    [GLYPH_START] = ON_DISC(CELL_ARROW_RIGHT, TINT_PLAIN),
    [GLYPH_MINUS] = ON_DISC(CELL_MINUS, TINT_PLAIN),
    [GLYPH_PLUS] = ON_DISC(CELL_PLUS, TINT_PLAIN),
    [GLYPH_DPAD_UP] = LIT(CELL_DPAD, CELL_DPAD_UP),
    [GLYPH_DPAD_DOWN] = LIT(CELL_DPAD, CELL_DPAD_DOWN),
    [GLYPH_DPAD_LEFT] = LIT(CELL_DPAD, CELL_DPAD_LEFT),
    [GLYPH_DPAD_RIGHT] = LIT(CELL_DPAD, CELL_DPAD_RIGHT),
    [GLYPH_MOUSE_LEFT] = LIT(CELL_MOUSE, CELL_MOUSE_LEFT),
    [GLYPH_MOUSE_RIGHT] = LIT(CELL_MOUSE, CELL_MOUSE_RIGHT),
    [GLYPH_MOUSE_MIDDLE] = LIT(CELL_MOUSE, CELL_MOUSE_MIDDLE),
};

#define BUTTON(code) {BINDING_GAMEPAD_BUTTON, code}
#define TRIGGER(axis) {BINDING_GAMEPAD_TRIGGER, axis}

/* What each of the font's PS1 buttons stands for where the game's text uses it: the menus' control, and the button. */
typedef struct PlayStationCharacter {
    Control control;
    Binding button;
} PlayStationCharacter;

static const PlayStationCharacter gPlayStationCharacters[PLAYSTATION_CHARACTERS] = {
    {CONTROL_CIRCLE, BUTTON(SDL_GAMEPAD_BUTTON_EAST)},
    {CONTROL_CANCEL, BUTTON(SDL_GAMEPAD_BUTTON_NORTH)},
    {CONTROL_CONFIRM, BUTTON(SDL_GAMEPAD_BUTTON_SOUTH)},
    {CONTROL_SQUARE, BUTTON(SDL_GAMEPAD_BUTTON_WEST)},
    {CONTROL_L1, BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)},
    {CONTROL_PREVIOUS_PAGE, TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER)},
    {CONTROL_R1, BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)},
    {CONTROL_NEXT_PAGE, TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)},
};

/* The words after a control's glyph, for a key and anything else. */
#define KEY_WORD " key"
#define BUTTON_WORD " button"
/* The most characters ButtonGlyphs_Write writes, a keycap's name and its two ends, and with a word after them. */
#define CONTROL_TEXT_MOST (BINDING_NAME_SIZE + KEYCAP_ENDS)
#define CONTROL_WITH_WORD_MOST (CONTROL_TEXT_MOST + sizeof(BUTTON_WORD))
/* A controller's face buttons, from the bottom one round to the top, as each style labels them. */
#define FACE_BUTTONS 4
static const SDL_GamepadButton gFaceButtons[FACE_BUTTONS] = {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST,
                                                             SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH};
static const u8 gPlayStationFaces[FACE_BUTTONS] = {MESSAGE_CHARACTER_CROSS, MESSAGE_CHARACTER_CIRCLE,
                                                   MESSAGE_CHARACTER_SQUARE, MESSAGE_CHARACTER_TRIANGLE};
static const GlyphNumber gXboxFaces[FACE_BUTTONS] = {GLYPH_XBOX_A, GLYPH_XBOX_B, GLYPH_XBOX_X, GLYPH_XBOX_Y};
static const GlyphNumber gSteamDeckFaces[FACE_BUTTONS] = {GLYPH_PLAIN_A, GLYPH_PLAIN_B, GLYPH_PLAIN_X,
                                                          GLYPH_PLAIN_Y};
static const GlyphNumber gNintendoFaces[FACE_BUTTONS] = {GLYPH_PLAIN_B, GLYPH_PLAIN_A, GLYPH_PLAIN_Y,
                                                         GLYPH_PLAIN_X};

/* Glyphs are characters of a single byte, below the wide ones. */
SDL_COMPILE_TIME_ASSERT(glyphs_are_characters, FIRST_FREE_CELL + GLYPH_COUNT <= MESSAGE_CHARACTER_WIDE);

typedef s32 (*DrawCharacter)(u32 pen, u32 *text, u32 flags, u32 order);

static u32 gDrawCharacterAddress;
/* The game's function is drawing a character for the port, which it isn't to take for one of the game's. */
static s32 gDrawingFontCharacter;
static u32 gCurrentDisplayBufferAddress;
/* Where the keycap being drawn starts. */
static s32 gKeycapLeft;

static u8 ButtonGlyphs_GlyphCharacter(GlyphNumber glyph) {
    return FIRST_FREE_CELL + glyph;
}

/*
 * The control one of the font's PS1 buttons stands for where the game's
 * text uses it, the menus', or CONTROL_COUNT for any other character.
 */
static Control ButtonGlyphs_ControlOf(u8 character) {
    if (character < MESSAGE_CHARACTER_CIRCLE || character > MESSAGE_CHARACTER_R2) {
        return CONTROL_COUNT;
    }
    return gPlayStationCharacters[character - MESSAGE_CHARACTER_CIRCLE].control;
}

u8 ButtonGlyphs_WordCharacter(Control control) {
    return ButtonGlyphs_GlyphCharacter(GLYPH_WORDS_FIRST + control);
}

u8 ButtonGlyphs_NothingCharacter(void) {
    return ButtonGlyphs_GlyphCharacter(GLYPH_NOTHING);
}

/* The port's character for one of the font's PS1 buttons. */
static u8 ButtonGlyphs_PlayStationGlyph(u8 character) {
    return ButtonGlyphs_GlyphCharacter(GLYPH_PLAYSTATION_FIRST + character - MESSAGE_CHARACTER_CIRCLE);
}

u8 ButtonGlyphs_Character(ButtonGlyph glyph) {
    return ButtonGlyphs_GlyphCharacter((GlyphNumber)glyph);
}

/* The glyph a character is, or GLYPH_COUNT for none. */
static GlyphNumber ButtonGlyphs_GlyphOf(u8 character) {
    if (character < FIRST_FREE_CELL || character >= FIRST_FREE_CELL + GLYPH_COUNT) {
        return GLYPH_COUNT;
    }
    return character - FIRST_FREE_CELL;
}

/* The texel a cell's picture has at a place, in the text's colour table. */
static u16 ButtonGlyphs_Texel(Cell cell, s32 u, s32 v) {
    char mark = gCells[cell][v][u];

    return mark == '.' ? 0 : mark - '0';
}

/* Where a cell is in the font's texture page, in texels. */
static s32 ButtonGlyphs_CellU(Cell cell) {
    return (FIRST_FREE_CELL + cell) % CELLS_PER_ROW * CELL_SIZE;
}

static s32 ButtonGlyphs_CellV(Cell cell) {
    return (FIRST_FREE_CELL + cell) / CELLS_PER_ROW * CELL_SIZE;
}

/*
 * The rows of cells the glyphs' pictures are in: read as they are, the
 * English font's texels set, and written back if that changed them. Some
 * screens, such as the status screen, open a message every frame, and
 * reading video memory back waits for the host's GPU to finish the frame's
 * drawing, so the rows are read only if something wrote to them since they
 * were last installed.
 */
void ButtonGlyphs_Install(void) {
    static u16 pixels[CELL_ROWS * CELL_SIZE * FONT_PAGE_PIXELS];
    static s32 installed;
    static u32 installed_after_write;
    s32 top = ButtonGlyphs_CellV(0);
    s32 changed = FALSE;
    u32 cell;

    if (installed && !VramWrites_Since(FONT_PAGE_X, FONT_PAGE_Y + top, FONT_PAGE_PIXELS, CELL_ROWS * CELL_SIZE,
                                       installed_after_write)) {
        return;
    }
    Gpu_StoreImage(FONT_PAGE_X, FONT_PAGE_Y + top, FONT_PAGE_PIXELS, CELL_ROWS * CELL_SIZE, pixels);
    for (cell = 0; cell < CELL_COUNT; cell++) {
        s32 u0 = ButtonGlyphs_CellU(cell);
        s32 v0 = ButtonGlyphs_CellV(cell) - top;
        s32 u;
        s32 v;

        for (v = 0; v < CELL_SIZE; v++) {
            for (u = 0; u < CELL_SIZE; u++) {
                u16 *pixel = &pixels[(v0 + v) * FONT_PAGE_PIXELS + (u0 + u) / TEXELS_PER_PIXEL];
                u32 shift = (u0 + u) % TEXELS_PER_PIXEL * TEXEL_BITS;
                u16 texel = ButtonGlyphs_Texel(cell, u, v);
                u16 updated = (*pixel & ~(ENGLISH_TEXEL_MASK << shift)) | texel << shift;

                changed |= updated != *pixel;
                *pixel = updated;
            }
        }
    }
    if (changed) {
        Gpu_LoadImage(FONT_PAGE_X, FONT_PAGE_Y + top, FONT_PAGE_PIXELS, CELL_ROWS * CELL_SIZE, pixels);
    }
    installed = TRUE;
    installed_after_write = VramWrites_Count();
}

/* Takes room for a primitive of `words` words from gNextPrimitive, as the game does; returns its address. */
static u32 ButtonGlyphs_NewPrimitive(u32 words) {
    u32 *primitive = gNextPrimitive;

    gNextPrimitive = primitive + words;
    return Memory_GameAddress(primitive);
}

/*
 * Links a primitive, at `address`, into an entry of the ordering table of
 * the frame being built, to be drawn before those already there: its last
 * tag goes on to them.
 */
static void ButtonGlyphs_AddToFrame(u32 order, u32 address, u32 *last_tag) {
    DisplayBuffer *buffer = Memory_HostAddress(*(const u32 *)Memory_HostAddress(gCurrentDisplayBufferAddress));
    u32 *entry = &buffer->ot[order];

    *last_tag |= *entry & PRIMITIVE_ADDRESS;
    *entry = address & PRIMITIVE_ADDRESS;
}

/* A channel of a tint, at a pen's brightness. */
static u32 ButtonGlyphs_Channel(u8 tint, u32 brightness) {
    return SDL_min(tint * brightness / BRIGHTNESS_UNCHANGED, 0xFF);
}

static u32 ButtonGlyphs_Color(Tint tint, u32 brightness) {
    return ButtonGlyphs_Channel(tint.red, brightness) | ButtonGlyphs_Channel(tint.green, brightness) << 8 |
           ButtonGlyphs_Channel(tint.blue, brightness) << 16;
}

/* Draws one of the port's cells of the font's texture page, tinted: its texture page, then a sprite. */
static void ButtonGlyphs_DrawCell(Layer layer, s32 x, s32 y, u32 brightness, u32 order) {
    u16 color_table = *(const u16 *)Memory_HostAddress(TEXT_COLOR_TABLE);
    u32 address = ButtonGlyphs_NewPrimitive(TEXTURE_PAGE_WORDS + SPRITE_WORDS);
    u32 *page = Memory_HostAddress(address);
    u32 *sprite = page + TEXTURE_PAGE_WORDS;

    page[0] = ((address + TEXTURE_PAGE_WORDS * sizeof(u32)) & PRIMITIVE_ADDRESS) | PRIMITIVE_ONE_WORD;
    page[1] = PRIMITIVE_TEXTURE_PAGE | MESSAGE_TEXTURE_PAGE;
    sprite[0] = PRIMITIVE_FOUR_WORDS;
    sprite[1] = PRIMITIVE_SPRITE | ButtonGlyphs_Color(layer.tint, brightness);
    sprite[2] = SPRITE_XY(x, y);
    sprite[3] = SPRITE_UV(ButtonGlyphs_CellU(layer.cell), ButtonGlyphs_CellV(layer.cell), color_table);
    sprite[4] = SPRITE_SIZE(CELL_SIZE, CELL_SIZE);
    ButtonGlyphs_AddToFrame(order, address, &sprite[0]);
}

/* How far one of the font's characters moves the pen on, by the game's table of their widths. */
static s32 ButtonGlyphs_CharacterWidth(u8 character) {
    const u8 *widths = Memory_HostAddress(CHARACTER_WIDTHS);

    return character < MESSAGE_WIDTHS ? widths[character] : MESSAGE_CHARACTER_WIDTH;
}

/*
 * Has the game's Message_DrawCharacter draw one of its font's characters
 * at the pen, from a copy in the PS1's RAM, where its code can reach it.
 * Returns how far that moves the pen on.
 */
static s32 ButtonGlyphs_DrawFontCharacter(u8 character, u32 pen, u32 order) {
    u32 *cursor = (u32 *)KERNEL_GLYPH_CURSOR;
    s32 width;

    *(u8 *)KERNEL_GLYPH_CHARACTER = character;
    *cursor = KERNEL_GLYPH_CHARACTER;
    gDrawingFontCharacter = TRUE;
    width = ((DrawCharacter)(uintptr_t)gDrawCharacterAddress)(pen, cursor, 0, order);
    gDrawingFontCharacter = FALSE;
    return width;
}

static void ButtonGlyphs_DrawRectangle(s32 x, s32 y, s32 width, s32 height, SDL_Color color, u32 brightness,
                                       u32 order) {
    u32 address = ButtonGlyphs_NewPrimitive(RECTANGLE_WORDS);
    u32 *rectangle = Memory_HostAddress(address);
    Tint tint = {color.r, color.g, color.b};

    rectangle[0] = PRIMITIVE_THREE_WORDS;
    rectangle[1] = PRIMITIVE_RECTANGLE | ButtonGlyphs_Color(tint, brightness);
    rectangle[2] = SPRITE_XY(x, y);
    rectangle[3] = SPRITE_SIZE(width, height);
    ButtonGlyphs_AddToFrame(order, address, &rectangle[0]);
}

/* The box behind a keycap's name, its corners left out: its face, then its edges, which are drawn first. */
static void ButtonGlyphs_DrawKeycap(s32 left, s32 right, s32 y, u32 brightness, u32 order) {
    s32 width = right - left;
    s32 top = y - 1;

    ButtonGlyphs_DrawRectangle(left + 1, top + 1, width - 2, KEYCAP_HEIGHT - 2, KEYCAP_FACE, brightness, order);
    ButtonGlyphs_DrawRectangle(left + 1, top, width - 2, 1, KEYCAP_EDGE, brightness, order);
    ButtonGlyphs_DrawRectangle(left + 1, top + KEYCAP_HEIGHT - 1, width - 2, 1, KEYCAP_EDGE, brightness, order);
    ButtonGlyphs_DrawRectangle(left, top + 1, 1, KEYCAP_HEIGHT - 2, KEYCAP_EDGE, brightness, order);
    ButtonGlyphs_DrawRectangle(right - 1, top + 1, 1, KEYCAP_HEIGHT - 2, KEYCAP_EDGE, brightness, order);
}

static s32 ButtonGlyphs_Draw(GlyphNumber glyph, u32 pen, u32 order);

/* The pen moved on across by `width`. */
static u32 ButtonGlyphs_MovePen(u32 pen, s32 width) {
    return (pen & ~MESSAGE_PEN_X_MASK) | ((MESSAGE_PEN_X(pen) + width) & MESSAGE_PEN_X_MASK);
}

/* Draws characters: the port's glyphs, and the font's own. Returns how far they move the pen on. */
static s32 ButtonGlyphs_DrawText(const u8 *text, u32 length, u32 pen, u32 order) {
    s32 width = 0;
    u32 i;

    for (i = 0; i < length; i++) {
        GlyphNumber glyph = ButtonGlyphs_GlyphOf(text[i]);
        u32 moved = ButtonGlyphs_MovePen(pen, width);

        if (glyph != GLYPH_COUNT) {
            width += ButtonGlyphs_Draw(glyph, moved, order);
        } else {
            width += ButtonGlyphs_DrawFontCharacter(text[i], moved, order);
        }
    }
    return width;
}

/*
 * Writes the characters for what a control is bound to now, and after
 * them " key" for a key or else " button" if asked. Returns how many.
 */
static u32 ButtonGlyphs_ControlText(Control control, s32 with_word, u8 text[CONTROL_WITH_WORD_MOST]) {
    Binding binding = Input_ControlBinding(control);
    u32 length = ButtonGlyphs_Write(binding, text, CONTROL_TEXT_MOST);
    const char *word = binding.kind == BINDING_KEY ? KEY_WORD : BUTTON_WORD;

    if (with_word) {
        MessageText_Encode(word, text + length);
        length += strlen(word);
    }
    return length;
}

static s32 ButtonGlyphs_DrawControl(Control control, s32 with_word, u32 pen, u32 order) {
    u8 text[CONTROL_WITH_WORD_MOST];
    u32 length = ButtonGlyphs_ControlText(control, with_word, text);

    return ButtonGlyphs_DrawText(text, length, pen, order);
}

/* Draws a glyph at the pen, as Message_DrawCharacter draws a character, and returns how far it moves the pen on. */
static s32 ButtonGlyphs_Draw(GlyphNumber glyph, u32 pen, u32 order) {
    s32 x = MESSAGE_PEN_X(pen);
    s32 y = MESSAGE_PEN_Y(pen);
    u32 brightness = pen >> MESSAGE_PEN_BRIGHTNESS_SHIFT & MESSAGE_PEN_BRIGHTNESS;
    u32 i;

    if (brightness == 0) {
        brightness = BRIGHTNESS_UNCHANGED;
    }
    if (glyph >= GLYPH_PLAYSTATION_FIRST && glyph <= GLYPH_PLAYSTATION_LAST) {
        return ButtonGlyphs_DrawFontCharacter(MESSAGE_CHARACTER_CIRCLE + glyph - GLYPH_PLAYSTATION_FIRST, pen, order);
    }
    if (glyph >= GLYPH_WORDS_FIRST) {
        return ButtonGlyphs_DrawControl(glyph - GLYPH_WORDS_FIRST, TRUE, pen, order);
    }
    switch (glyph) {
    case GLYPH_NOTHING:
        return 0;
    case GLYPH_KEYCAP_OPEN:
        gKeycapLeft = x;
        return KEYCAP_PADDING;
    case GLYPH_KEYCAP_CLOSE:
        ButtonGlyphs_DrawKeycap(gKeycapLeft, x + KEYCAP_PADDING, y, brightness, order);
        return KEYCAP_PADDING + KEYCAP_GAP;
    default:
        break;
    }
    /* The ordering table draws the last cell added first, so the top layer goes in first. */
    for (i = gGlyphs[glyph].layer_count; i-- > 0;) {
        ButtonGlyphs_DrawCell(gGlyphs[glyph].layers[i], x, y, brightness, order);
    }
    return GLYPH_WIDTH;
}

static s32 ButtonGlyphs_IsPlayStation(ControllerStyle style) {
    return style == CONTROLLER_PS3 || style == CONTROLLER_PS4 || style == CONTROLLER_PS5;
}

/* Whether one of the font's PS1 buttons shows what its control is bound to: that button, on a PlayStation pad. */
static s32 ButtonGlyphs_ShowsBinding(u8 character) {
    const PlayStationCharacter *playstation = &gPlayStationCharacters[character - MESSAGE_CHARACTER_CIRCLE];
    Binding binding = Input_ControlBinding(playstation->control);
    ControllerStyle style = Input_ControllerStyle();

    return ButtonGlyphs_IsPlayStation(style) && binding.kind == playstation->button.kind &&
           binding.code == playstation->button.code;
}

/*
 * Takes the place of the game's Message_DrawCharacter, which draws the
 * character at *text and moves *text past it: draws a glyph of the port's,
 * or for one of the font's PS1 buttons the glyph of what its control is
 * bound to, and leaves any other character to the game.
 */
static s32 ButtonGlyphs_DrawCharacter(u32 pen, u32 *text, u32 flags, u32 order) {
    const u8 *character = Memory_HostAddress(*text);
    GlyphNumber glyph = ButtonGlyphs_GlyphOf(*character);
    Control control = ButtonGlyphs_ControlOf(*character);

    if (gDrawingFontCharacter || (flags & MESSAGE_SMALL_TEXT)) {
        return Bridge_CallReplaced(gDrawCharacterAddress);
    }
    if (control != CONTROL_COUNT && !ButtonGlyphs_ShowsBinding(*character)) {
        (*text)++;
        return ButtonGlyphs_DrawControl(control, FALSE, pen, order);
    }
    if (glyph == GLYPH_COUNT) {
        return Bridge_CallReplaced(gDrawCharacterAddress);
    }
    (*text)++;
    return ButtonGlyphs_Draw(glyph, pen, order);
}

s32 ButtonGlyphs_Width(const u8 *text, u32 length) {
    s32 width = 0;
    u32 i;

    for (i = 0; i < length; i++) {
        GlyphNumber glyph = ButtonGlyphs_GlyphOf(text[i]);

        if (text[i] == MESSAGE_OPCODE_PREFIX && text[i + 1] == MESSAGE_OPCODE_MOVE_PEN) {
            width += (s8)text[i + 2];
            i += 2;
        } else if (glyph == GLYPH_COUNT) {
            width += ButtonGlyphs_CharacterWidth(text[i]);
        } else if (glyph == GLYPH_KEYCAP_OPEN) {
            width += KEYCAP_PADDING;
        } else if (glyph == GLYPH_KEYCAP_CLOSE) {
            width += KEYCAP_PADDING + KEYCAP_GAP;
        } else if (glyph >= GLYPH_PLAYSTATION_FIRST && glyph <= GLYPH_PLAYSTATION_LAST) {
            width += ButtonGlyphs_CharacterWidth(MESSAGE_CHARACTER_CIRCLE + glyph - GLYPH_PLAYSTATION_FIRST);
        } else if (glyph >= GLYPH_WORDS_FIRST) {
            u8 control_text[CONTROL_WITH_WORD_MOST];
            u32 control_length = ButtonGlyphs_ControlText(glyph - GLYPH_WORDS_FIRST, TRUE, control_text);

            width += ButtonGlyphs_Width(control_text, control_length);
        } else if (glyph != GLYPH_NOTHING) {
            width += GLYPH_WIDTH;
        }
    }
    return width;
}

/* A name on a keycap, cut short to the room there is, if there is room for a letter of it at least. */
static u32 ButtonGlyphs_WriteKeycap(const char *name, u8 *text, u32 room) {
    u32 length;

    if (room < KEYCAP_ROOM_LEAST) {
        return 0;
    }
    length = SDL_min(strlen(name), room - KEYCAP_ENDS);
    text[0] = ButtonGlyphs_GlyphCharacter(GLYPH_KEYCAP_OPEN);
    MessageText_Encode(name, text + 1);
    text[1 + length] = ButtonGlyphs_GlyphCharacter(GLYPH_KEYCAP_CLOSE);
    return length + 2;
}

static s32 ButtonGlyphs_FaceIndex(SDL_GamepadButton button) {
    s32 i;

    for (i = 0; i < FACE_BUTTONS; i++) {
        if (gFaceButtons[i] == button) {
            return i;
        }
    }
    return -1;
}

/* The character for a controller's face button, as the style labels it. */
static u8 ButtonGlyphs_FaceCharacter(s32 face, ControllerStyle style) {
    switch (style) {
    case CONTROLLER_PS3:
    case CONTROLLER_PS4:
    case CONTROLLER_PS5:
        return ButtonGlyphs_PlayStationGlyph(gPlayStationFaces[face]);
    case CONTROLLER_NINTENDO:
        return ButtonGlyphs_GlyphCharacter(gNintendoFaces[face]);
    case CONTROLLER_STEAM_DECK:
        return ButtonGlyphs_GlyphCharacter(gSteamDeckFaces[face]);
    case CONTROLLER_XBOX_360:
    case CONTROLLER_XBOX_ONE:
        break;
    }
    return ButtonGlyphs_GlyphCharacter(gXboxFaces[face]);
}

/* The character for Back or Start, or 0 for a style whose are better named (a PlayStation's Share and Options). */
static u8 ButtonGlyphs_MiddleCharacter(s32 start, ControllerStyle style) {
    switch (style) {
    case CONTROLLER_XBOX_ONE:
    case CONTROLLER_STEAM_DECK:
        return ButtonGlyphs_GlyphCharacter(start ? GLYPH_MENU : GLYPH_VIEW);
    case CONTROLLER_XBOX_360:
        return ButtonGlyphs_GlyphCharacter(start ? GLYPH_START : GLYPH_BACK);
    case CONTROLLER_NINTENDO:
        return ButtonGlyphs_GlyphCharacter(start ? GLYPH_PLUS : GLYPH_MINUS);
    case CONTROLLER_PS3:
    case CONTROLLER_PS4:
    case CONTROLLER_PS5:
        break;
    }
    return 0;
}

/* The character for a controller's button or trigger, or 0 for one that is better named on a keycap. */
static u8 ButtonGlyphs_ControllerCharacter(Binding binding, ControllerStyle style) {
    s32 shoulders_numbered = ButtonGlyphs_IsPlayStation(style) || style == CONTROLLER_STEAM_DECK;
    s32 face = ButtonGlyphs_FaceIndex(binding.code);

    if (binding.kind == BINDING_GAMEPAD_TRIGGER) {
        if (!shoulders_numbered) {
            return 0;
        }
        return ButtonGlyphs_PlayStationGlyph(binding.code == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? MESSAGE_CHARACTER_L2
                                                                                    : MESSAGE_CHARACTER_R2);
    }
    if (face >= 0) {
        return ButtonGlyphs_FaceCharacter(face, style);
    }
    switch (binding.code) {
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return shoulders_numbered ? ButtonGlyphs_PlayStationGlyph(MESSAGE_CHARACTER_L1) : 0;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return shoulders_numbered ? ButtonGlyphs_PlayStationGlyph(MESSAGE_CHARACTER_R1) : 0;
    case SDL_GAMEPAD_BUTTON_BACK:
        return ButtonGlyphs_MiddleCharacter(FALSE, style);
    case SDL_GAMEPAD_BUTTON_START:
        return ButtonGlyphs_MiddleCharacter(TRUE, style);
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return ButtonGlyphs_GlyphCharacter(GLYPH_DPAD_UP);
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return ButtonGlyphs_GlyphCharacter(GLYPH_DPAD_DOWN);
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return ButtonGlyphs_GlyphCharacter(GLYPH_DPAD_LEFT);
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return ButtonGlyphs_GlyphCharacter(GLYPH_DPAD_RIGHT);
    default:
        return 0;
    }
}

/* The character for a mouse button, or 0 for one that is better named on a keycap. */
static u8 ButtonGlyphs_MouseCharacter(Binding binding) {
    switch (binding.code) {
    case SDL_BUTTON_LEFT:
        return ButtonGlyphs_GlyphCharacter(GLYPH_MOUSE_LEFT);
    case SDL_BUTTON_RIGHT:
        return ButtonGlyphs_GlyphCharacter(GLYPH_MOUSE_RIGHT);
    case SDL_BUTTON_MIDDLE:
        return ButtonGlyphs_GlyphCharacter(GLYPH_MOUSE_MIDDLE);
    default:
        return 0;
    }
}

u32 ButtonGlyphs_Write(Binding binding, u8 *text, u32 room) {
    ControllerStyle style = Input_ControllerStyle();
    char name[BINDING_NAME_SIZE];
    u8 character = 0;

    if (binding.kind == BINDING_GAMEPAD_BUTTON || binding.kind == BINDING_GAMEPAD_TRIGGER) {
        character = ButtonGlyphs_ControllerCharacter(binding, style);
        Controls_StyledBindingName(binding, style, name, sizeof(name));
    } else {
        if (binding.kind == BINDING_MOUSE_BUTTON) {
            character = ButtonGlyphs_MouseCharacter(binding);
        }
        Controls_BindingName(binding, name, sizeof(name));
    }
    if (character == 0) {
        return ButtonGlyphs_WriteKeycap(name, text, room);
    }
    if (room == 0) {
        return 0;
    }
    text[0] = character;
    return 1;
}

void ButtonGlyphs_Init(void) {
    gDrawCharacterAddress = Symbols_AddressOf("Message_DrawCharacter");
    gCurrentDisplayBufferAddress = Symbols_AddressOf("gCurrentDisplayBuffer");
    Native_Register(gDrawCharacterAddress, NATIVE_FUNCTION(ButtonGlyphs_DrawCharacter));
}
