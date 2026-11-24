/*
 * The game's Options screen is SUBSCN.BIN's code, which loads at
 * 0x801D6800: func_801DE95C runs it each frame by its step, the list of
 * rows or a row's own (D_801E39D0, from ROW_STEPS_FIRST for the first row
 * on). Two rows have nothing to do on a PC: Controller, which picks one of
 * the PS1 controller's button layouts, and Set Screen, which moves the
 * picture on a TV. The port has Controller, renamed Controls, open its
 * menu's Controls page, and Set Screen, renamed Advanced, its whole menu
 * (menu.h), each going back to the list, as the game's rows do, once the
 * menu closes. The last row, Back, does what the buttons already do, so
 * the port makes it Quit, which asks on the menu's panel before it ends
 * the game.
 *
 * The rows' names are pictures in the screen's texture, which loads with
 * it. As the screen opens, the port draws Controls in Controller's place
 * and Advanced in Set Screen's, each in the narrow letters the name there
 * has to fit, and Quit in Back's, in the letters of the other rows; clears
 * the layouts' names from the Controls row; and rewrites two of the lines
 * the screen shows below the rows: Back's for Quit, and Vibration's, which
 * says only a DualShock vibrates, to say only a controller does. Controls
 * and Advanced get messages of their own, Advanced's also saying how the
 * menu opens at any time.
 *
 * Default puts the game's options back as they start, View at Reverse;
 * the port puts View back at Normal, as it starts it (player_input.c).
 */
#include "options_screen.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bridge.h"
#include "game_state.h"
#include "gpu.h"
#include "input.h"
#include "memory.h"
#include "menu.h"
#include "message.h"
#include "message_text.h"
#include "native.h"
#include "pad.h"
#include "symbols.h"

/* func_801DE95C, which runs the screen, and the steps of the Controller, Set Screen and Default rows. */
#define RUN_SCREEN 0x801DE95C
#define CONTROLLER_ROW 0x801DEC2C
#define SET_SCREEN_ROW 0x801DFC94
#define DEFAULT_ROW 0x801E0248
static const OverlayCode gRunScreenCode = {3, 0x1BE5A0B4};
static const OverlayCode gControllerRowCode = {3, 0x6577811C};
static const OverlayCode gSetScreenRowCode = {3, 0x12E304C6};
static const OverlayCode gDefaultRowCode = {3, 0xE8EAABB9};

/*
 * func_801DEAE4, the list's step, which moves the cursor and, with cross
 * pressed, goes to the step of the row it is on (D_801E39FC): Back's is
 * the step that closes the screen, which going back closes it with too.
 */
#define LIST_STEP 0x801DEAE4
static const OverlayCode gListStepCode = {3, 0x1BE5A0B4};
#define BACK_ROW 8

/* The question Quit asks, starting at No: an answer that ends the game shouldn't be one press away. */
#define QUIT_YES 0
#define QUIT_NO 1
#define QUIT_CHOICES 2
static const MenuChoice gQuitChoices[QUIT_CHOICES] = {
    {"Yes", "Ends the game. What was done since it was last saved is lost.", NULL},
    {"No", "Goes back to the Options screen.", NULL},
};
static const MenuPrompts gQuitPrompts = {NULL, "choose", "back"};

/*
 * func_801D82C0, which each row's step starts with, and func_801D82F0,
 * which goes back up the screen's steps by `levels`: by two from a row's
 * own to the list.
 */
#define START_ROW 0x801D82C0
#define GO_BACK 0x801D82F0
#define ROW_TO_LIST_LEVELS 2
typedef void (*StartRowFunction)(u32 screen);
typedef void (*GoBackFunction)(u32 screen, s32 levels);

/*
 * The screen's state: its step, the list's or a row's, the step within
 * that, and the row the cursor is on, which each frame copies from the row
 * kept while a row's step runs (a guess at why there are two).
 */
#define SCREEN_STEP 1
#define SCREEN_SUBSTEP 2
#define SCREEN_CURSOR 0x14
#define SCREEN_KEPT_CURSOR 0x15
#define STEP_OPENING 0
/* The Default row's step that puts the options back, once the player has said yes (D_801D69B0). */
#define DEFAULT_PUTTING_BACK 3

/*
 * The messages the screen shows below the rows, one for each, by their
 * offsets from D_801E3070, and the text the port rewrites in two of them,
 * each kept to its length. Vibration's line ends "(DUAL SHOCK only)".
 */
#define ROW_DESCRIPTIONS 0x801E3070
#define CONTROLLER_DESCRIPTION 0
#define VIBRATION_DESCRIPTION 3
#define SET_SCREEN_DESCRIPTION 6
#define BACK_DESCRIPTION 8
#define DUAL_SHOCK_TEXT "DUAL SHOCK only"
#define CONTROLLER_TEXT "Controller only"
#define BACK_TEXT "Close this screen."
#define QUIT_TEXT "Quit the game now."
SDL_COMPILE_TIME_ASSERT(vibration_same_length, sizeof(DUAL_SHOCK_TEXT) == sizeof(CONTROLLER_TEXT));
SDL_COMPILE_TIME_ASSERT(back_same_length, sizeof(BACK_TEXT) == sizeof(QUIT_TEXT));

/*
 * Controls and Advanced have new messages, of two lines, which their rows
 * point at instead: Controls' names the devices its page sets, and
 * Advanced's second line how the port's menu opens on the device the
 * player is using. They go where the first two of the Controller row's
 * descriptions of the PS1 controller's layouts were, which nothing shows
 * now, each with room for NEW_MESSAGE_MOST bytes. A description starts
 * with the opcode that sets its frame (Message_RunSetFrame), whose width
 * the game gives as half its widest line, in pixels by the font's widths
 * (D_8006B90C), and FRAME_MARGIN more: a new message's is copied from Set
 * Screen's message, then its width and lines set.
 */
#define SET_SCREEN_MESSAGE 0x801E3168
#define ADVANCED_MESSAGE 0x801E31F4
#define CONTROLS_MESSAGE 0x801E3237
#define NEW_MESSAGE_MOST 67
#define CONTROLS_LINE "Set keyboard, mouse and"
#define CONTROLS_SECOND_LINE "controller options."
#define ADVANCED_LINE "Set PC version options."
#define ADVANCED_KEYBOARD_LINE "Any time: press F1."
#define ADVANCED_CONTROLLER_LINE "Any time: press both sticks."
#define SET_FRAME_BYTES 10
#define SET_FRAME_WIDTH 8
#define SET_FRAME_LINES 9
#define FRAME_MARGIN 6
#define NEW_MESSAGE_LINES 2
#define CHARACTER_WIDTHS 0x8006B90C
SDL_COMPILE_TIME_ASSERT(controls_fits,
                        SET_FRAME_BYTES + sizeof(CONTROLS_LINE) + sizeof(CONTROLS_SECOND_LINE) <= NEW_MESSAGE_MOST);
SDL_COMPILE_TIME_ASSERT(advanced_fits,
                        SET_FRAME_BYTES + sizeof(ADVANCED_LINE) + sizeof(ADVANCED_CONTROLLER_LINE) <= NEW_MESSAGE_MOST);
/* Room for the longest of the game's texts, encoded. */
#define REWRITTEN_TEXT_MOST 32

/* The screen's texture, 4-bit, at TEXTURE_X and TEXTURE_Y in video memory, in 16-bit pixels of 4 texels each. */
#define TEXTURE_X 448
#define TEXTURE_Y 0
#define TEXELS_PER_PIXEL 4
#define TEXEL_BITS 4
#define TEXEL_MASK 0xF
/* The most 16-bit pixels an area of the texture changed at once spans. */
#define AREA_PIXELS_MOST 512

#define LABEL_HEIGHT 14
#define LABEL_TEXT_TOP 2
#define LABEL_TEXT_LINES 9
#define LABEL_BACKGROUND 3
#define LETTER_GAP 1

/* A letter of a row's name, each texel's colour as a digit or '.' for the background. */
typedef struct LabelLetter {
    char letter;
    const char *lines[LABEL_TEXT_LINES];
} LabelLetter;

/* The port's own thin letters for the rows it names, to fit their cells. */
static const LabelLetter gLabelLetters[] = {
    {'A', {".66.", "6..6", "6..6", "6..6", "6666", "6..6", "6..6", "6..6", "6..6"}},
    {'C', {".66.", "6..6", "6...", "6...", "6...", "6...", "6...", "6..6", ".66."}},
    {'Q', {".66..", "6..6.", "6..6.", "6..6.", "6..6.", "6..6.", "6.66.", "6..6.", ".66.6"}},
    {'a', {"...", "...", "...", "666", "..6", "666", "6.6", "6.6", "666"}},
    {'c', {"...", "...", "...", "666", "6..", "6..", "6..", "6..", "666"}},
    {'d', {"..6", "..6", "..6", "666", "6.6", "6.6", "6.6", "6.6", "666"}},
    {'e', {"...", "...", "...", "666", "6.6", "666", "6..", "6..", "666"}},
    {'i', {".", "6", ".", "6", "6", "6", "6", "6", "6"}},
    {'l', {"6", "6", "6", "6", "6", "6", "6", "6", "6"}},
    {'n', {"...", "...", "...", "666", "6.6", "6.6", "6.6", "6.6", "6.6"}},
    {'o', {"...", "...", "...", "666", "6.6", "6.6", "6.6", "6.6", "666"}},
    {'r', {"...", "...", "...", "666", "6..", "6..", "6..", "6..", "6.."}},
    {'s', {"...", "...", "...", "666", "6..", "666", "..6", "..6", "666"}},
    {'t', {".6.", ".6.", ".6.", "666", ".6.", ".6.", ".6.", ".6.", ".66"}},
    {'u', {"...", "...", "...", "6.6", "6.6", "6.6", "6.6", "6.6", "666"}},
    {'v', {"...", "...", "...", "6.6", "6.6", "6.6", "6.6", "6.6", ".6."}},
};

/*
 * A row's name in it: a cell of the background colour, LABEL_HEIGHT
 * high, with the letters centred on lines LABEL_TEXT_TOP on, in the text
 * colour and its shades, texels 4 to 6. The port draws Controls in
 * Controller's cell, Advanced in Set Screen's and Quit in Back's.
 */
typedef struct Label {
    s32 u;
    s32 v;
    s32 width;
    const char *text;
} Label;

static const Label gControlsLabel = {1, 65, 46, "Controls"};
static const Label gAdvancedLabel = {97, 81, 46, "Advanced"};
static const Label gQuitLabel = {193, 81, 36, "Quit"};

/*
 * The names of the PS1 controller's button layouts, A to D and Select,
 * side by side: cleared to texels of 0, which are drawn as nothing, the
 * Controls row shows none.
 */
#define LAYOUTS_U 1
#define LAYOUTS_V 97
#define LAYOUTS_WIDTH 142
#define LAYOUTS_HEIGHT 14
#define TEXEL_NONE 0

/* An area of the screen's texture, in texels, and the 16-bit pixels it spans as read, to be changed and written back. */
typedef struct TextureArea {
    s32 u;
    s32 v;
    s32 width;
    s32 height;
    s32 width_pixels;
    u16 pixels[AREA_PIXELS_MOST];
    u16 as_read[AREA_PIXELS_MOST];
} TextureArea;

static Unk8009C7F8 *gGameSettings;
/* gPad1, the controller as everything but Mega Man reads it (player_input.c). */
static const Pad *gMenusPad;

static const LabelLetter *OptionsScreen_LabelLetter(char letter) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gLabelLetters); i++) {
        if (gLabelLetters[i].letter == letter) {
            return &gLabelLetters[i];
        }
    }
    return NULL;
}

static s32 OptionsScreen_LabelWidth(const Label *label) {
    s32 width = -LETTER_GAP;
    const char *letter;

    for (letter = label->text; *letter != '\0'; letter++) {
        width += strlen(OptionsScreen_LabelLetter(*letter)->lines[0]) + LETTER_GAP;
    }
    return width;
}

static void TextureArea_Read(TextureArea *area, s32 u, s32 v, s32 width, s32 height) {
    area->u = u;
    area->v = v;
    area->width = width;
    area->height = height;
    area->width_pixels = (u + width - 1) / TEXELS_PER_PIXEL - u / TEXELS_PER_PIXEL + 1;
    SDL_assert(area->width_pixels * height <= AREA_PIXELS_MOST);
    Gpu_StoreImage(TEXTURE_X + u / TEXELS_PER_PIXEL, TEXTURE_Y + v, area->width_pixels, height, area->pixels);
    memcpy(area->as_read, area->pixels, sizeof(area->pixels));
}

/* Sets a texel of the area, from its top left. */
static void TextureArea_Set(TextureArea *area, s32 u, s32 v, u16 texel) {
    s32 texture_u = area->u + u;
    s32 pixel_u = texture_u / TEXELS_PER_PIXEL - area->u / TEXELS_PER_PIXEL;
    u16 *pixel = &area->pixels[v * area->width_pixels + pixel_u];
    u32 shift = texture_u % TEXELS_PER_PIXEL * TEXEL_BITS;

    *pixel = (*pixel & ~(TEXEL_MASK << shift)) | texel << shift;
}

static void TextureArea_Fill(TextureArea *area, u16 texel) {
    s32 u;
    s32 v;

    for (v = 0; v < area->height; v++) {
        for (u = 0; u < area->width; u++) {
            TextureArea_Set(area, u, v, texel);
        }
    }
}

/* Writes the area back, if it changed. */
static void TextureArea_Write(const TextureArea *area) {
    if (memcmp(area->as_read, area->pixels, sizeof(area->pixels)) != 0) {
        Gpu_LoadImage(TEXTURE_X + area->u / TEXELS_PER_PIXEL, TEXTURE_Y + area->v, area->width_pixels, area->height,
                      area->pixels);
    }
}

/* Draws a label's text, centred, over the name in its cell. */
static void OptionsScreen_DrawLabel(const Label *label) {
    static TextureArea area;
    s32 left = (label->width - OptionsScreen_LabelWidth(label)) / 2;
    const char *letter;
    s32 u;
    s32 v;

    TextureArea_Read(&area, label->u, label->v, label->width, LABEL_HEIGHT);
    TextureArea_Fill(&area, LABEL_BACKGROUND);
    for (letter = label->text; *letter != '\0'; letter++) {
        const LabelLetter *shape = OptionsScreen_LabelLetter(*letter);
        s32 width = strlen(shape->lines[0]);

        for (v = 0; v < LABEL_TEXT_LINES; v++) {
            for (u = 0; u < width; u++) {
                if (shape->lines[v][u] != '.') {
                    TextureArea_Set(&area, left + u, LABEL_TEXT_TOP + v, shape->lines[v][u] - '0');
                }
            }
        }
        left += width + LETTER_GAP;
    }
    TextureArea_Write(&area);
}

static void OptionsScreen_HideLayouts(void) {
    static TextureArea area;

    TextureArea_Read(&area, LAYOUTS_U, LAYOUTS_V, LAYOUTS_WIDTH, LAYOUTS_HEIGHT);
    TextureArea_Fill(&area, TEXEL_NONE);
    TextureArea_Write(&area);
}

/* Rewrites the game's text in a row's line below the rows as the port's, if the line still has the game's. */
static void OptionsScreen_RewriteDescription(s32 row, const char *game_text, const char *port_text) {
    const u16 *offsets = Memory_HostAddress(ROW_DESCRIPTIONS);
    u8 *message = (u8 *)offsets + offsets[row];
    u32 length = strlen(game_text);
    u8 encoded[REWRITTEN_TEXT_MOST];

    SDL_assert(length <= sizeof(encoded));
    MessageText_Encode(game_text, encoded);
    for (; *message != MESSAGE_END; message++) {
        if (memcmp(message, encoded, length) == 0) {
            MessageText_Encode(port_text, message);
            return;
        }
    }
}

/* A line of message text's width in pixels, as the game measures it. */
static s32 OptionsScreen_LineWidth(const u8 *line, u32 length) {
    const s8 *widths = Memory_HostAddress(CHARACTER_WIDTHS);
    s32 width = 0;
    u32 i;

    for (i = 0; i < length; i++) {
        width += line[i] < MESSAGE_WIDTHS ? widths[line[i]] : MESSAGE_CHARACTER_WIDTH;
    }
    return width;
}

/* Writes a new message of two lines at `address`, and has a row show it. */
static void OptionsScreen_WriteDescription(s32 row, u32 address, const char *first_text, const char *second_text) {
    u16 *offsets = Memory_HostAddress(ROW_DESCRIPTIONS);
    u8 *message = Memory_HostAddress(address);
    u8 *first = message + SET_FRAME_BYTES;
    u32 first_length = strlen(first_text);
    u8 *second = first + first_length + 1;
    u32 second_length = strlen(second_text);
    s32 widest;

    memcpy(message, Memory_HostAddress(SET_SCREEN_MESSAGE), SET_FRAME_BYTES);
    MessageText_Encode(first_text, first);
    first[first_length] = MESSAGE_NEW_LINE;
    MessageText_Encode(second_text, second);
    second[second_length] = MESSAGE_END;
    widest = MAX(OptionsScreen_LineWidth(first, first_length), OptionsScreen_LineWidth(second, second_length));
    message[SET_FRAME_WIDTH] = widest / 2 + FRAME_MARGIN;
    message[SET_FRAME_LINES] = NEW_MESSAGE_LINES;
    offsets[row] = address - ROW_DESCRIPTIONS;
}

/*
 * As func_801DE95C: as the screen opens, Controls, Advanced and Quit take
 * their rows' places, and Advanced's message names the menu's key on the
 * device the player is using, which can change while it is open.
 */
static u32 OptionsScreen_Run(u32 screen) {
    const u8 *state = Memory_HostAddress(screen);

    if (state[SCREEN_STEP] == STEP_OPENING) {
        OptionsScreen_DrawLabel(&gControlsLabel);
        OptionsScreen_DrawLabel(&gAdvancedLabel);
        OptionsScreen_DrawLabel(&gQuitLabel);
        OptionsScreen_HideLayouts();
        OptionsScreen_WriteDescription(CONTROLLER_DESCRIPTION, CONTROLS_MESSAGE, CONTROLS_LINE, CONTROLS_SECOND_LINE);
        OptionsScreen_RewriteDescription(VIBRATION_DESCRIPTION, DUAL_SHOCK_TEXT, CONTROLLER_TEXT);
        OptionsScreen_RewriteDescription(BACK_DESCRIPTION, BACK_TEXT, QUIT_TEXT);
    }
    OptionsScreen_WriteDescription(SET_SCREEN_DESCRIPTION, ADVANCED_MESSAGE, ADVANCED_LINE,
                                   Input_UsingController() ? ADVANCED_CONTROLLER_LINE : ADVANCED_KEYBOARD_LINE);
    return Bridge_CallReplaced(RUN_SCREEN);
}

/* As func_801DEAE4, but cross on Quit, Back's row, asks before ending the game rather than closing the screen. */
static u32 OptionsScreen_List(u32 screen) {
    const u8 *state = Memory_HostAddress(screen);

    if (state[SCREEN_CURSOR] == BACK_ROW && (gMenusPad->pressed & PAD_CROSS)) {
        if (Menu_Pick("Quit the game?", &gQuitPrompts, gQuitChoices, QUIT_CHOICES, QUIT_NO) == QUIT_YES) {
            exit(EXIT_SUCCESS);
        }
        return 0;
    }
    return Bridge_CallReplaced(LIST_STEP);
}

/* A row's step that shows the port's menu, from one of its pages, and goes back to the list as it closes. */
static void OptionsScreen_ShowMenu(u32 screen, void (*show)(void)) {
    u8 *state = Memory_HostAddress(screen);

    ((StartRowFunction)(uintptr_t)START_ROW)(screen);
    show();
    ((GoBackFunction)(uintptr_t)GO_BACK)(screen, ROW_TO_LIST_LEVELS);
    state[SCREEN_CURSOR] = state[SCREEN_KEPT_CURSOR];
}

static void OptionsScreen_Controller(u32 screen) {
    OptionsScreen_ShowMenu(screen, Menu_ShowControls);
}

static void OptionsScreen_Advanced(u32 screen) {
    OptionsScreen_ShowMenu(screen, Menu_ShowSettings);
}

/* As the Default row's step: once it has put the options back, View is Normal. */
static u32 OptionsScreen_Default(u32 screen) {
    s32 putting_back = ((const u8 *)Memory_HostAddress(screen))[SCREEN_SUBSTEP] == DEFAULT_PUTTING_BACK;
    u32 result = Bridge_CallReplaced(DEFAULT_ROW);

    if (putting_back) {
        gGameSettings->unk4C.bytes[VIEW_NORMAL_BYTE] = TRUE;
    }
    return result;
}

void OptionsScreen_Init(void) {
    gGameSettings = Memory_HostAddress(Symbols_AddressOf("D_8009C7F8"));
    gMenusPad = Memory_HostAddress(Symbols_AddressOf("gPad1"));
    Native_RegisterInOverlay(RUN_SCREEN, NATIVE_FUNCTION(OptionsScreen_Run), gRunScreenCode);
    Native_RegisterInOverlay(LIST_STEP, NATIVE_FUNCTION(OptionsScreen_List), gListStepCode);
    Native_RegisterInOverlay(CONTROLLER_ROW, NATIVE_FUNCTION(OptionsScreen_Controller), gControllerRowCode);
    Native_RegisterInOverlay(SET_SCREEN_ROW, NATIVE_FUNCTION(OptionsScreen_Advanced), gSetScreenRowCode);
    Native_RegisterInOverlay(DEFAULT_ROW, NATIVE_FUNCTION(OptionsScreen_Default), gDefaultRowCode);
}
