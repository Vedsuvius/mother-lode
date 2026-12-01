#include "quit.h"

#include <stdint.h>
#include <stdlib.h>

#include "bridge.h"
#include "display.h"
#include "game_state.h"
#include "memory.h"
#include "menu.h"
#include "native.h"
#include "pad.h"
#include "symbols.h"

/*
 * func_800B08C8, in GAME.BIN, which GAME.BIN's task calls each frame to look
 * for the reset by select and start; and how it starts, by which GAME.BIN is
 * known to be in.
 */
#define RESET_CHECK 0x800B08C8
static const OverlayCode gResetCheckCode = {7, 0x5AA62D7F};

/* func_800C05B4, in GAME.BIN: whether a flag of the game's second set is set. */
#define FLAG_IS_SET 0x800C05B4

/* The flag with which the game forbids the reset. */
#define FLAG_NO_RESET 0x245

/* The overlay's modes, by the first byte of D_8009C7F8, in which the game resets: from 3 to 7, the field's. */
#define RESET_MODE_FIRST 3
#define RESET_MODE_LAST 7

/* How many vblanks func_800B08C8 waits for select and start to be held, counted in D_8009C7F8's unk8. */
#define RESET_HOLD_VBLANKS 0x78

/* Menu.step's values in the top of the game's menu, the one where a choice is made and the one that closes it. */
#define MENU_TOP_CHOOSE 1
#define MENU_TOP_CLOSE 2

/* The parts of the game's Menu (gMenu) used here. */
typedef struct {
    s8 mode;
    s8 step;
} GameMenu;

typedef s32 (*FlagIsSet)(s32 flag);

/* What the question offers, starting at staying: an answer that leaves the game shouldn't be one press away. */
#define CHOICE_TITLE 0
#define CHOICE_CLOSE 1
#define CHOICE_STAY 2
#define CHOICES 3
static const MenuPrompts gPrompts = {NULL, "choose", "back"};

static Unk8009C7F8 *gGame;
static Pad *gMenusPad;
static const Fade *gGameFade;
static GameMenu *gGameMenu;
static u32 gMenuTopAddress;

/* Whether the game forbade the reset by its flag when it last looked for it. */
static s32 gResetForbidden;
/* The title has been picked, and the game is yet to reset to it. */
static s32 gTitleAsked;

static s32 Quit_TitleOffered(void) {
    return Native_CodeIsInPlace(RESET_CHECK, gResetCheckCode) && !gResetForbidden;
}

/* Whether the game resets this frame, given select and start held long enough. */
static s32 Quit_GameResetsNow(void) {
    s8 mode = gGame->unk0.bytes[0];

    return mode >= RESET_MODE_FIRST && mode <= RESET_MODE_LAST && !gResetForbidden && gGameFade->direction == 0;
}

/*
 * As func_800B08C8, the reset by select and start: with the title asked
 * for, at the first frame the game would reset, they count as held long
 * enough, so that the game resets as its own reset does.
 */
static void Quit_CheckReset(void) {
    u16 held = gMenusPad->held;

    gResetForbidden = ((FlagIsSet)(uintptr_t)FLAG_IS_SET)(FLAG_NO_RESET);
    if (gTitleAsked && Quit_GameResetsNow()) {
        gTitleAsked = FALSE;
        gMenusPad->held |= PAD_SELECT | PAD_START;
        gGame->unk8.halves[1] = RESET_HOLD_VBLANKS;
    }
    Bridge_CallReplaced(RESET_CHECK);
    gMenusPad->held = held;
}

/* As Menu_ModeTop, the top of the game's menu: with the title asked for, the menu closes, as its Back closes it. */
static void Quit_MenuTop(void) {
    if (gTitleAsked && gGameMenu->step == MENU_TOP_CHOOSE) {
        gGameMenu->step = MENU_TOP_CLOSE;
    }
    Bridge_CallReplaced(gMenuTopAddress);
}

s32 Quit_Ask(const char *stay_description) {
    const MenuChoice choices[CHOICES] = {
        {"Title screen", "Goes back to the title screen. What was done since the game was last saved is lost.",
         NULL},
        {"Close the game", "Ends the game. What was done since it was last saved is lost.", NULL},
        {"Stay", stay_description, NULL},
    };
    s32 first = Quit_TitleOffered() ? CHOICE_TITLE : CHOICE_CLOSE;
    s32 picked = Menu_Pick("Quit the game?", &gPrompts, &choices[first], CHOICES - first, CHOICE_STAY - first);

    if (picked == MENU_CANCELLED) {
        return FALSE;
    }
    switch (picked + first) {
    case CHOICE_TITLE:
        gTitleAsked = TRUE;
        return TRUE;
    case CHOICE_CLOSE:
        exit(EXIT_SUCCESS);
    default:
        return FALSE;
    }
}

void Quit_Init(void) {
    gGame = Memory_HostAddress(Symbols_AddressOf("D_8009C7F8"));
    gMenusPad = Memory_HostAddress(Symbols_AddressOf("gPad1"));
    gGameFade = Memory_HostAddress(Symbols_AddressOf("gFade"));
    gGameMenu = Memory_HostAddress(Symbols_AddressOf("gMenu"));
    gMenuTopAddress = Symbols_AddressOf("Menu_ModeTop");
    Native_RegisterInOverlay(RESET_CHECK, NATIVE_FUNCTION(Quit_CheckReset), gResetCheckCode);
    Native_Register(gMenuTopAddress, NATIVE_FUNCTION(Quit_MenuTop));
}
