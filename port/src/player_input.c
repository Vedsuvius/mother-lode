/*
 * The game reads both controllers once a frame (Pad_ReadAll), and Mega
 * Man's code copies what it uses from the first (func_800C3CB4), while
 * everything else reads the first itself. The port sends the menus'
 * reading of the controls to port 1, and the field's to port 2, which the
 * game otherwise reads only for its crash screen and debugging text: the
 * game's own code works each out, presses and repeats and all, into gPad1
 * and gPad2. While Mega Man's code copies its controls, gPad2 stands in
 * gPad1's place.
 *
 * A cutscene skips when start, Pause's button, is pressed. Menu's, select,
 * skips too, as Escape does on a PC: while the game checks for the skip,
 * select pressed counts as start pressed. Nothing else sees it so.
 *
 * The game's View option starts at Normal, not Reverse as on the PS1, so
 * that moving the mouse or the stick up looks up, as PC games have it. A
 * save keeps the options it was made with.
 */
#include "player_input.h"

#include <stdint.h>

#include "bridge.h"
#include "button_pictures.h"
#include "controls.h"
#include "game_state.h"
#include "input.h"
#include "memory.h"
#include "mouse_look.h"
#include "native.h"
#include "object.h"
#include "pad.h"
#include "symbols.h"

/* The game overlay's func_800C3CB4, which copies the controls Mega Man's code uses, and how it starts. */
#define COPY_PLAYER_CONTROLS 0x800C3CB4
static const OverlayCode gCopyPlayerControlsCode = {3, 0x9FD4601E};

/*
 * The game overlay's func_800C10B4, which a cutscene calls each frame: with
 * start pressed it marks the cutscene to be skipped, unless the cutscene
 * forbids that, and returns whether to skip it now. How it starts.
 */
#define CHECK_CUTSCENE_SKIP 0x800C10B4
static const OverlayCode gCheckCutsceneSkipCode = {3, 0x8F2BC45E};

/*
 * The game overlay's func_800B893C, with which what stands in a room asks
 * whether the player's Interact button is held, and how it starts.
 */
#define CHECK_INTERACT_HELD 0x800B893C
static const OverlayCode gCheckInteractHeldCode = {3, 0xA6A5A089};

/* What Mega Man has on his feet (unk1A3), numbered as the game's list of their names has them. */
#define SHOES_JET_SKATES 1
#define SHOES_HYDROJETS 2

/*
 * The first byte of his state while he is on his feet (a guess), and the
 * second while he skates, below which he stands, walks or runs, and while
 * he is in the air off a ramp or a ledge on skates. Landing from that, he
 * skates on if the button is still held (func_800C77CC).
 */
#define PLAYER_ON_FEET 1
#define PLAYER_SKATING 3
#define PLAYER_SKATING_IN_AIR 9

static u32 gBootAddress;
static u32 gReadControllersAddress;
static Unk8009C7F8 *gGameSettings;
static Pad *gMenusPad;
static Pad *gFieldPad;
static const Object00 *gPlayerObject;

/* As GameMode_Boot, which clears the game's options, with View then set to Normal. */
static void PlayerInput_Boot(void) {
    Bridge_CallReplaced(gBootAddress);
    gGameSettings->unk4C.bytes[VIEW_NORMAL_BYTE] = TRUE;
}

/*
 * As Pad_ReadAll: the mouse's moves until now are this frame's, a tap of
 * Interact ends once read, and the game's pictures of its buttons show
 * what the controls are bound to now.
 */
static void PlayerInput_ReadControllers(void) {
    MouseLook_StartFrame();
    ButtonPictures_Update();
    Bridge_CallReplaced(gReadControllersAddress);
    Input_GameReadControllers();
}

/*
 * As func_800C3CB4, with the field's reading of the controls in gPad1. Mega
 * Man is being steered. A press of the Interact button only for Skate
 * isn't one for what is in front of him.
 */
static void PlayerInput_CopyPlayerControls(void) {
    Pad menus = *gMenusPad;

    Input_NoteSteering();
    *gMenusPad = *gFieldPad;
    if (Input_InteractButtonIsSkates()) {
        gMenusPad->pressed &= ~PlayerInput_ActionButtons(Controls_Value(CONTROL_INTERACT));
    }
    Bridge_CallReplaced(COPY_PLAYER_CONTROLS);
    *gFieldPad = *gMenusPad;
    *gMenusPad = menus;
}

/* As func_800C10B4, with select pressed counting as start pressed. */
static u32 PlayerInput_CheckCutsceneSkip(void) {
    u16 pressed = gMenusPad->pressed;
    u32 skip;

    if (pressed & PAD_SELECT) {
        gMenusPad->pressed |= PAD_START;
    }
    skip = Bridge_CallReplaced(CHECK_CUTSCENE_SKIP);
    gMenusPad->pressed = pressed;
    return skip;
}

u16 PlayerInput_ActionButtons(u32 action) {
    return gPlayerObject->buttons[action];
}

/*
 * Whether his shoes skate where he is: Jet Skates out of water and
 * Hydrojets in it. That the fifth of unkBA means in water is a guess.
 */
s32 PlayerInput_ShoesSkateHere(void) {
    s32 in_water = (s8)gPlayerObject->unkBA[4] != 0;

    return gPlayerObject->unk1A3 == (in_water ? SHOES_HYDROJETS : SHOES_JET_SKATES);
}

/* Whether he might start his skates: on his feet and not on them yet, in the right shoes. The game has the last word. */
s32 PlayerInput_SkatesCanStart(void) {
    const u8 *state = gPlayerObject->object.header.unk8.bytes;

    return state[0] == PLAYER_ON_FEET && state[1] < PLAYER_SKATING && PlayerInput_ShoesSkateHere();
}

s32 PlayerInput_IsSkating(void) {
    const u8 *state = gPlayerObject->object.header.unk8.bytes;

    return state[0] == PLAYER_ON_FEET && (state[1] == PLAYER_SKATING || state[1] == PLAYER_SKATING_IN_AIR);
}

/* As func_800B893C, except that the button held only for Skate doesn't count as interacting. */
static u32 PlayerInput_CheckInteractHeld(void) {
    return Input_InteractButtonIsSkates() ? FALSE : Bridge_CallReplaced(CHECK_INTERACT_HELD);
}

void PlayerInput_Init(void) {
    gBootAddress = Symbols_AddressOf("GameMode_Boot");
    gReadControllersAddress = Symbols_AddressOf("Pad_ReadAll");
    gGameSettings = Memory_HostAddress(Symbols_AddressOf("D_8009C7F8"));
    gMenusPad = Memory_HostAddress(Symbols_AddressOf("gPad1"));
    gFieldPad = Memory_HostAddress(Symbols_AddressOf("gPad2"));
    gPlayerObject = Memory_HostAddress(Symbols_AddressOf("gPlayer"));
    Native_Register(gBootAddress, NATIVE_FUNCTION(PlayerInput_Boot));
    Native_Register(gReadControllersAddress, NATIVE_FUNCTION(PlayerInput_ReadControllers));
    Native_RegisterInOverlay(COPY_PLAYER_CONTROLS, NATIVE_FUNCTION(PlayerInput_CopyPlayerControls),
                             gCopyPlayerControlsCode);
    Native_RegisterInOverlay(CHECK_CUTSCENE_SKIP, NATIVE_FUNCTION(PlayerInput_CheckCutsceneSkip),
                             gCheckCutsceneSkipCode);
    Native_RegisterInOverlay(CHECK_INTERACT_HELD, NATIVE_FUNCTION(PlayerInput_CheckInteractHeld),
                             gCheckInteractHeldCode);
}
