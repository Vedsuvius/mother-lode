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
 * select pressed counts as start pressed. Nothing else sees it so. With
 * Skip opening set, the opening that follows the boot logos sees start
 * pressed until it skips; the one New Game plays doesn't. That opening
 * still has to start: GAME.BIN, run for it, sets up what the game goes on
 * using once a save is loaded, and going from the logos to the title
 * without it crashes there. So it runs unseen and unheard, from the logos
 * until the game leaves it for the title (video.c, audio.c).
 *
 * Jumping with a strafe held hops Mega Man sideways, the game's dodge, as
 * does jumping with its right stick pushed across. The game makes a
 * strafe of the left stick pushed across, so moving sideways and jumping
 * dodges; with jump_and_move_dodge off it doesn't, and only the Strafe
 * and Dodge controls (input.c) do. The mouse never does. The game looks
 * for the hop a few frames into the jump, so a Dodge control's press is
 * kept until it does.
 *
 * The game's View option starts at Normal, not Reverse as on the PS1, so
 * that moving the mouse or the stick up looks up, as PC games have it. A
 * save keeps the options it was made with.
 *
 * The title's demo plays a recording: each frame the game's func_800B0634
 * writes the recorded buttons and sticks over gPad1, after the controllers
 * are read, until start, cross or triangle is held there. While it plays,
 * Mega Man's code is left to copy gPad1 as it is, and nothing of the port's
 * changes how he takes it, so that the recording plays as it was made.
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
#include "settings.h"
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

/*
 * The game overlay's func_800CAF0C and func_800CB008, which start Mega
 * Man's side hop as he jumps, the first either way by his right stick's
 * push across or by a strafe held, the second, which func_800CA80C calls
 * in a state of his not yet known, by a strafe held among others; and how
 * each starts. The right stick across is in the first of his unk118.
 */
#define START_SIDE_HOP 0x800CAF0C
static const OverlayCode gStartSideHopCode = {7, 0xDFD56116};
#define START_OTHER_SIDE_HOP 0x800CB008
static const OverlayCode gStartOtherSideHopCode = {7, 0xEF2B1723};
#define RIGHT_STICK_ACROSS 0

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

/*
 * With which func_800C3CB4 gives Mega Man no stick, the controller's
 * buttons being given no more than a script's: either bit of his unkC2
 * (0x40 set by func_800C1148, as a script takes him over, as through a
 * door), or the first byte of D_8007CED0 at 0x40.
 */
#define CONTROLS_NONE 0x80
#define CONTROLS_SCRIPTED 0x40
#define SCRIPT_TAKES_CONTROLS 0x40

/* What the game settings' unkE is in GAME.BIN entered for the title's demo (the game's mode 3, func_80013040). */
#define ENTERED_FOR_DEMO 2

/* The game's modes of GameMode_Logos, which shows the boot logos, and of the opening it goes to (func_80013128). */
#define GAME_MODE_LOGOS 1
#define GAME_MODE_OPENING 4

static u32 gBootAddress;
static u32 gLogosAddress;
static const GameState *gGameState;
/* The opening after the boot logos is to be skipped, and hasn't been yet. */
static s32 gSkippingOpening;
/* The opening after the boot logos is skipped, and the game hasn't left it yet. */
static s32 gOpeningIsHidden;
static u32 gReadControllersAddress;
static Unk8009C7F8 *gGameSettings;
static Pad *gMenusPad;
static Pad *gFieldPad;
static const Object00 *gPlayerObject;
static const u8 *gScriptTakingControls; /* D_8007CED0's first byte */

/* As GameMode_Boot, which clears the game's options, with View then set to Normal. */
static void PlayerInput_Boot(void) {
    Bridge_CallReplaced(gBootAddress);
    gGameSettings->unk4C.bytes[VIEW_NORMAL_BYTE] = TRUE;
}

/* As GameMode_Logos: once it has started the opening, the opening is skipped if the settings say so. */
static void PlayerInput_Logos(void) {
    Bridge_CallReplaced(gLogosAddress);
    if (gGameState->mode != GAME_MODE_LOGOS) {
        gSkippingOpening = gSettings.skip_opening;
        gOpeningIsHidden = gSettings.skip_opening;
    }
}

s32 PlayerInput_OpeningIsHidden(void) {
    return gOpeningIsHidden;
}

/*
 * As Pad_ReadAll: the mouse's moves until now are this frame's, a tap of
 * Interact ends once read, and the game's pictures of its buttons show
 * what the controls are bound to now. A skipped opening is hidden until
 * the game is in another mode.
 */
static void PlayerInput_ReadControllers(void) {
    if (gGameState->mode != GAME_MODE_OPENING) {
        gOpeningIsHidden = FALSE;
    }
    MouseLook_StartFrame();
    ButtonPictures_Update();
    Bridge_CallReplaced(gReadControllersAddress);
    Input_GameReadControllers();
}

s32 PlayerInput_DemoIsPlaying(void) {
    return gGameSettings->unkE == ENTERED_FOR_DEMO;
}

/* Whether func_800C3CB4 gives Mega Man the controller's stick, rather than none. */
static s32 PlayerInput_StickIsGiven(void) {
    return !(gPlayerObject->unkC2 & (CONTROLS_NONE | CONTROLS_SCRIPTED)) &&
           *gScriptTakingControls != SCRIPT_TAKES_CONTROLS;
}

/*
 * As func_800C3CB4, with the field's reading of the controls in gPad1. Mega
 * Man is being steered. A press of the Interact button only for Skate
 * isn't one for what is in front of him. Without the stick, he has no
 * mouse either: a script walking him through a door goes on calling the
 * functions that turn him by the stick. A demo's recording is in gPad1
 * already, and has no mouse.
 */
static void PlayerInput_CopyPlayerControls(void) {
    Pad menus = *gMenusPad;

    if (PlayerInput_DemoIsPlaying()) {
        MouseLook_DropFrame();
        Bridge_CallReplaced(COPY_PLAYER_CONTROLS);
        return;
    }
    Input_NoteSteering();
    if (!PlayerInput_StickIsGiven()) {
        MouseLook_DropFrame();
    }
    *gMenusPad = *gFieldPad;
    if (Input_InteractButtonIsSkates()) {
        gMenusPad->pressed &= ~PlayerInput_ActionButtons(Controls_Value(CONTROL_INTERACT));
    }
    Bridge_CallReplaced(COPY_PLAYER_CONTROLS);
    *gFieldPad = *gMenusPad;
    *gMenusPad = menus;
}

/* As func_800C10B4, with select pressed counting as start pressed, and start pressed while the opening is skipped. */
static u32 PlayerInput_CheckCutsceneSkip(void) {
    u16 pressed = gMenusPad->pressed;
    u32 skip;

    if ((pressed & PAD_SELECT) || gSkippingOpening) {
        gMenusPad->pressed |= PAD_START;
    }
    skip = Bridge_CallReplaced(CHECK_CUTSCENE_SKIP);
    gMenusPad->pressed = pressed;
    if (skip) {
        gSkippingOpening = FALSE;
    }
    return skip;
}

/*
 * As func_800CAF0C or func_800CB008, which start a side hop, but a right
 * stick the mouse pushes is taken as at rest: turning with the mouse as he
 * jumps doesn't hop him. With jump_and_move_dodge off, a strafe is taken as
 * held only when its own control holds it, not when the game makes it of
 * the left stick pushed across (Pad_Read). A Dodge control's press,
 * however short, leaves its strafe held for the next look. A demo's
 * recording hops as the game has it.
 */
static u32 PlayerInput_StartSideHop(Object00 *player) {
    u32 address = Native_CalledAddress();
    s8 across = player->unk118[RIGHT_STICK_ACROSS];
    u16 held = player->unk10E;
    Control dodge = Input_TakeDodge();
    u32 hops;

    if (PlayerInput_DemoIsPlaying()) {
        return Bridge_CallReplaced(address);
    }
    if (Input_MousePushesRightStick()) {
        player->unk118[RIGHT_STICK_ACROSS] = 0;
    }
    if (!gSettings.jump_and_move_dodge && !Input_StrafeHeld()) {
        player->unk10E &= ~(PlayerInput_ActionButtons(Controls_Value(CONTROL_STRAFE_LEFT))
                            | PlayerInput_ActionButtons(Controls_Value(CONTROL_STRAFE_RIGHT)));
    }
    if (dodge != CONTROL_COUNT) {
        player->unk10E |= PlayerInput_ActionButtons(Controls_Value(dodge));
    }
    hops = Bridge_CallReplaced(address);
    player->unk118[RIGHT_STICK_ACROSS] = across;
    player->unk10E = held;
    return hops;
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

/* As func_800B893C, except that the button held only for Skate doesn't count as interacting, outside a demo. */
static u32 PlayerInput_CheckInteractHeld(void) {
    if (Input_InteractButtonIsSkates() && !PlayerInput_DemoIsPlaying()) {
        return FALSE;
    }
    return Bridge_CallReplaced(CHECK_INTERACT_HELD);
}

void PlayerInput_Init(void) {
    gBootAddress = Symbols_AddressOf("GameMode_Boot");
    gLogosAddress = Symbols_AddressOf("GameMode_Logos");
    gGameState = Memory_HostAddress(Symbols_AddressOf("gGameState"));
    gReadControllersAddress = Symbols_AddressOf("Pad_ReadAll");
    gGameSettings = Memory_HostAddress(Symbols_AddressOf("D_8009C7F8"));
    gMenusPad = Memory_HostAddress(Symbols_AddressOf("gPad1"));
    gFieldPad = Memory_HostAddress(Symbols_AddressOf("gPad2"));
    gPlayerObject = Memory_HostAddress(Symbols_AddressOf("gPlayer"));
    gScriptTakingControls = Memory_HostAddress(Symbols_AddressOf("D_8007CED0"));
    Native_Register(gBootAddress, NATIVE_FUNCTION(PlayerInput_Boot));
    Native_Register(gLogosAddress, NATIVE_FUNCTION(PlayerInput_Logos));
    Native_Register(gReadControllersAddress, NATIVE_FUNCTION(PlayerInput_ReadControllers));
    Native_RegisterInOverlay(COPY_PLAYER_CONTROLS, NATIVE_FUNCTION(PlayerInput_CopyPlayerControls),
                             gCopyPlayerControlsCode);
    Native_RegisterInOverlay(CHECK_CUTSCENE_SKIP, NATIVE_FUNCTION(PlayerInput_CheckCutsceneSkip),
                             gCheckCutsceneSkipCode);
    Native_RegisterInOverlay(CHECK_INTERACT_HELD, NATIVE_FUNCTION(PlayerInput_CheckInteractHeld),
                             gCheckInteractHeldCode);
    Native_RegisterInOverlay(START_SIDE_HOP, NATIVE_FUNCTION(PlayerInput_StartSideHop), gStartSideHopCode);
    Native_RegisterInOverlay(START_OTHER_SIDE_HOP, NATIVE_FUNCTION(PlayerInput_StartSideHop),
                             gStartOtherSideHopCode);
}
