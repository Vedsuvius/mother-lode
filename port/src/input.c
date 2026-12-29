/*
 * The player's controls, through SDL: the first game controller connected,
 * and the keyboard and mouse while the window has the focus, each bound
 * to the controls as the settings say (controls.h).
 */
#include "input.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "pad.h"
#include "player_input.h"
#include "port.h"
#include "settings.h"
#include "target_switch.h"

/* An SDL stick axis is 16 bits signed, down and right positive; a PS1 one 8 bits unsigned, 128 at rest. */
#define SDL_STICK_MAX 32767.0f
#define STICK_REST 128
#define STICK_REACH 127 /* from the middle to either end */
/* How far, of the way to its edge, a controller's stick pushed counts as pushed all the way (Input_ReadStick). */
#define STICK_ALL_THE_WAY 0.9f
/*
 * How far Walk pushes the left stick: past where the game takes it as
 * pushed, 0x38 of 0x7F, and short of where Mega Man runs, 0x68 (see
 * Input_ReadStick).
 */
#define WALK_PUSH 0.6f
/*
 * How long Skate holds Mega Man still and its button down waiting for the
 * game to start his skates, in vblanks, before giving up: the game takes
 * under a third of a second, and sometimes won't, for reasons of its own.
 */
#define SKATE_START_VBLANKS_MOST 30
/* How long a Dodge control's press waits for the game to look for a side hop: well over the few frames it takes. */
#define DODGE_WAIT_VBLANKS 30
/* Dodge Left and Dodge Right, which follow each other in Control. */
#define DODGE_CONTROLS 2
/*
 * The mouse turns the player by its moves themselves (mouse_look.c), and
 * pushes the right stick too: the game tilts the player only while the
 * stick is pushed (func_800C4B68), and any of its code that reads the
 * stick for something else gets the mouse as well. The game takes the
 * stick as pushed past 0x38 of 0x7F, and from there turns at a rate that
 * grows with the square of the push beyond it (func_800CD0E4); the mouse
 * pushes it past that with the square root of how far it has moved since
 * the game last read the controller, the same move the mouse turns by.
 */
#define RIGHT_STICK_DEAD_ZONE (0x38 / (float)STICK_REACH)
/* How far the mouse moves in a game frame to push the stick all the way at mouse_sensitivity 1; higher need less. */
#define MOUSE_PIXELS_AT_SENSITIVITY_1 100.0f
/* How far a trigger must be pulled to count as pressed: XInput's threshold, 30 of 255, on SDL's scale to 32767. */
#define TRIGGER_THRESHOLD 3855
/* How far the left stick must be pushed to move through the menu. */
#define MENU_STICK_THRESHOLD 16384
#define MOTOR_SPEED_MAX 0xFFFF
/* An 8-bit speed times this is a 16-bit one. */
#define MOTOR_SPEED_SCALE 257
/* Rumble is renewed every vblank, each time for a little longer than one, so it stops by itself if the port does. */
#define RUMBLE_DURATION_MS 100
/*
 * The game lets go of the mouse once Mega Man hasn't been steered for a
 * second: long enough that an area loading, which stops his code for half
 * a second with fast loading, doesn't show the pointer.
 */
#define STEERING_GRACE_VBLANKS 60
#define DIRECTION_BUTTONS (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)

typedef struct MenuKey {
    SDL_Scancode key;
    u16 button;
} MenuKey;

/*
 * The menu's own keys, with the arrow keys and WASD both moving through
 * it, Escape and Backspace going back, and Tab going to the next of its
 * tabs, as R1, or with Shift held the one before, as L1
 * (Input_ReadMenuButtons). The first for a button is the one the menu
 * names for it.
 */
static const MenuKey gMenuKeys[] = {
    {SDL_SCANCODE_UP, PAD_UP},         {SDL_SCANCODE_DOWN, PAD_DOWN},  {SDL_SCANCODE_LEFT, PAD_LEFT},
    {SDL_SCANCODE_RIGHT, PAD_RIGHT},   {SDL_SCANCODE_W, PAD_UP},       {SDL_SCANCODE_S, PAD_DOWN},
    {SDL_SCANCODE_A, PAD_LEFT},        {SDL_SCANCODE_D, PAD_RIGHT},    {SDL_SCANCODE_RETURN, PAD_CROSS},
    {SDL_SCANCODE_KP_ENTER, PAD_CROSS}, {SDL_SCANCODE_SPACE, PAD_CROSS}, {SDL_SCANCODE_ESCAPE, PAD_CIRCLE},
    {SDL_SCANCODE_BACKSPACE, PAD_CIRCLE}, {SDL_SCANCODE_TAB, PAD_R1},
};

/* The controls whose keys choose in the menu as well, as they do in the game, unless the menu's own keys have them. */
static const Control gChoosingControls[] = {CONTROL_INTERACT, CONTROL_CONFIRM};
/* Each has two keyboard bindings, before its controller's. */
#define CHOOSING_KEYS_MOST (SDL_arraysize(gChoosingControls) * (COLUMN_ALTERNATE_KEY + 1))

typedef struct MenuButton {
    SDL_GamepadButton button;
    u16 pad_button;
} MenuButton;

static const MenuButton gMenuButtons[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_UP},       {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_LEFT},   {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_RIGHT},
    {SDL_GAMEPAD_BUTTON_SOUTH, PAD_CROSS},      {SDL_GAMEPAD_BUTTON_EAST, PAD_CIRCLE},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAD_L1}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PAD_R1},
};

/* What Input_NextPressed last saw held. */
typedef struct HeldInputs {
    bool keys[SDL_SCANCODE_COUNT];
    SDL_MouseButtonFlags mouse_buttons;
    bool gamepad_buttons[SDL_GAMEPAD_BUTTON_COUNT];
    bool triggers[2];
} HeldInputs;

static const SDL_GamepadAxis gTriggers[2] = {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER};

/* What each of SDL's labels for a face button says. */
static const char *const gFaceLabels[] = {
    [SDL_GAMEPAD_BUTTON_LABEL_A] = "A",           [SDL_GAMEPAD_BUTTON_LABEL_B] = "B",
    [SDL_GAMEPAD_BUTTON_LABEL_X] = "X",           [SDL_GAMEPAD_BUTTON_LABEL_Y] = "Y",
    [SDL_GAMEPAD_BUTTON_LABEL_CROSS] = "Cross",   [SDL_GAMEPAD_BUTTON_LABEL_CIRCLE] = "Circle",
    [SDL_GAMEPAD_BUTTON_LABEL_SQUARE] = "Square", [SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE] = "Triangle",
};

static SDL_Gamepad *gGamepad;
static s32 gRumbling;
static s32 gMenuOpen;
/*
 * The player gives the game the mouse with a click in the window, and a
 * controller taking over takes it back. The game holds it, hiding the
 * pointer, only while Mega Man is steered and the menu is closed
 * (Input_MouseHeld); its moves, buttons and wheel count only then, as
 * nothing in a menu can be clicked.
 */
static s32 gMouseGiven;
/* The vblanks since Mega Man's code last read its controls, up to STEERING_GRACE_VBLANKS. */
static s32 gVblanksUnsteered = STEERING_GRACE_VBLANKS;
/* The buttons of the click that gave the game the mouse, which don't count until let go of. */
static SDL_MouseButtonFlags gMouseButtonsIgnored;
/* The mouse's moves since Input_TakeMouseMotion last took them, as the game read the controller. */
static float gMouseMotionX;
static float gMouseMotionY;
/* The last reading's right stick is the mouse's push. */
static s32 gMousePushesRightStick;
/* A strafe is held by its own control at the last reading. */
static s32 gStrafeHeld;
/*
 * The strafe the last press of a Dodge control left for the game's next
 * look for a side hop, for how many vblanks more; and whether each Dodge
 * control was held at the last reading, to tell a press.
 */
static Control gDodgeStrafe;
static u32 gDodgeVblanksLeft;
static s32 gDodgeHeld[DODGE_CONTROLS];
/*
 * Interact held at the last reading, tapping its buttons until the game
 * reads them, and pressed so as to start the skates (Input_ReadInteract).
 */
static s32 gInteractHeld;
static s32 gInteractTapping;
static s32 gInteractSkates;
/* Skate holding Interact's buttons at the last reading, and in what the game last read (Input_ReadSkates). */
static s32 gSkateHoldsButton;
static s32 gGameReadSkateButton;
/* How long the skates have been asked for without starting, in vblanks (Input_ReadSkates). */
static u32 gSkateStartVblanks;
/*
 * The wheel's steps each way not yet pressed for the game, and whether
 * each way is pressed now: a step is held for one of the game's frames
 * and let go of for the next (Input_StepWheel), so that each counts.
 */
static s32 gWheelSteps[WHEEL_TURNS];
static s32 gWheelPressed[WHEEL_TURNS];
/* The way the wheel last turned, for Input_NextPressed, or WHEEL_TURNS for none since it last looked. */
static WheelTurn gWheelTurned = WHEEL_TURNS;
static HeldInputs gHeldBefore;
/* Whether the player is using the controller rather than the keyboard and mouse (Input_NoteDevice). */
static s32 gUsingController;

void Input_Init(void) {
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        Port_Fatal("can't start SDL's game controller support (%s)", SDL_GetError());
    }
}

/* The controller takes over from the keyboard and mouse, and the game lets go of the mouse. */
static void Input_UseController(void) {
    gUsingController = TRUE;
    gMouseGiven = FALSE;
}

/*
 * Keeps hold of the first controller connected, letting go of one that
 * has been disconnected. A controller connected is taken to be in use
 * until a key or mouse button is pressed.
 */
static void Input_FindGamepad(void) {
    SDL_JoystickID *gamepads;
    int count;

    if (gGamepad != NULL && SDL_GamepadConnected(gGamepad)) {
        return;
    }
    if (gGamepad != NULL) {
        SDL_CloseGamepad(gGamepad);
        gGamepad = NULL;
        gUsingController = FALSE;
    }
    if (!SDL_HasGamepad()) {
        return;
    }
    gamepads = SDL_GetGamepads(&count);
    if (gamepads != NULL && count > 0) {
        gGamepad = SDL_OpenGamepad(gamepads[0]);
        if (gGamepad != NULL) {
            Input_UseController();
        }
    }
    SDL_free(gamepads);
}

static s32 Input_TriggerPulled(SDL_GamepadAxis trigger) {
    return gGamepad != NULL && SDL_GetGamepadAxis(gGamepad, trigger) > TRIGGER_THRESHOLD;
}

/* The game holds the mouse while it is given, Mega Man has been steered within the grace, and the menu is closed. */
static s32 Input_MouseHeld(void) {
    return gMouseGiven && !gMenuOpen && gVblanksUnsteered < STEERING_GRACE_VBLANKS;
}

/* The mouse's buttons that count: only while the game holds it, and not the click that gave it until let go of. */
static SDL_MouseButtonFlags Input_MouseButtons(void) {
    SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);

    gMouseButtonsIgnored &= buttons;
    if (!Input_MouseHeld()) {
        return 0;
    }
    return buttons & ~gMouseButtonsIgnored;
}

static s32 Input_BindingHeld(Binding binding, const bool *keys, SDL_MouseButtonFlags mouse_buttons) {
    switch (binding.kind) {
    case BINDING_NONE:
        return FALSE;
    case BINDING_KEY:
        return keys[binding.code];
    case BINDING_MOUSE_BUTTON:
        return (mouse_buttons & SDL_BUTTON_MASK(binding.code)) != 0;
    case BINDING_MOUSE_WHEEL:
        return gWheelPressed[binding.code];
    case BINDING_GAMEPAD_BUTTON:
        return gGamepad != NULL && SDL_GetGamepadButton(gGamepad, binding.code);
    case BINDING_GAMEPAD_TRIGGER:
        return Input_TriggerPulled(binding.code);
    }
    return FALSE;
}

/* SDL keeps the keyboard's state only while the window has the focus: every key is up otherwise. */
static s32 Input_ControlHeld(Control control, const bool *keys, SDL_MouseButtonFlags mouse_buttons) {
    u32 column;

    for (column = 0; column < COLUMN_COUNT; column++) {
        if (Input_BindingHeld(gSettings.bindings[control][column], keys, mouse_buttons)) {
            return TRUE;
        }
    }
    return FALSE;
}

/* -1 to 1 on a PS1 axis. */
static u8 Input_StickAxis(float value) {
    return STICK_REST + (s32)lroundf(value * STICK_REACH);
}

/*
 * Reads a controller's stick, from -1 to 1 each way, stretched from the
 * round range of today's controllers out to a square. A DualShock reaches
 * nearly to the corners of its range at the diagonals, and the game
 * expects it to: Mega Man runs only with one axis past 0x68 of 0x7F
 * (func_800C7298). A round range only reaches 0x5A on each at a diagonal,
 * so he walked there. The stretch keeps the stick's direction and how far
 * it is pushed. Pushed STICK_ALL_THE_WAY or further counts as all the way,
 * as a worn stick may stop short of its edge, short of where he runs.
 */
static void Input_ReadStick(SDL_GamepadAxis x_axis, SDL_GamepadAxis y_axis, float *x, float *y) {
    float stick_x = SDL_GetGamepadAxis(gGamepad, x_axis) / SDL_STICK_MAX;
    float stick_y = SDL_GetGamepadAxis(gGamepad, y_axis) / SDL_STICK_MAX;
    float pushed = fminf(hypotf(stick_x, stick_y) / STICK_ALL_THE_WAY, 1.0f);
    float larger_axis = fmaxf(fabsf(stick_x), fabsf(stick_y));

    if (larger_axis > 0.0f) {
        stick_x *= pushed / larger_axis;
        stick_y *= pushed / larger_axis;
    }
    *x = stick_x;
    *y = stick_y;
}

/* 1 while the second of a pair of controls is held, -1 while the first is, and 0 for both or neither. */
static float Input_Pair(const s32 *held, Control first, Control second) {
    return (float)(held[second] - held[first]);
}

/* A controller's left stick, at rest without one. */
static void Input_ReadLeftStick(float *x, float *y) {
    *x = 0.0f;
    *y = 0.0f;
    if (gGamepad != NULL) {
        Input_ReadStick(SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, x, y);
    }
}

/*
 * The field's left stick: a controller's, unless the move controls push
 * it, as far as they go or as far as Walk does.
 */
static void Input_ReadFieldLeftStick(PadInput *field, const s32 *held) {
    float x;
    float y;
    float pushed_x = Input_Pair(held, CONTROL_MOVE_LEFT, CONTROL_MOVE_RIGHT);
    float pushed_y = Input_Pair(held, CONTROL_MOVE_FORWARD, CONTROL_MOVE_BACK);

    Input_ReadLeftStick(&x, &y);
    if (pushed_x != 0.0f || pushed_y != 0.0f) {
        x = pushed_x;
        y = pushed_y;
    }
    if (held[CONTROL_WALK]) {
        x *= WALK_PUSH;
        y *= WALK_PUSH;
    }
    field->left_x = Input_StickAxis(x);
    field->left_y = Input_StickAxis(y);
}

/* How far the mouse's move this game frame pushes the right stick's axis, from -1 to 1. */
static float Input_MouseAxis(float pixels) {
    float pixels_for_fastest = MOUSE_PIXELS_AT_SENSITIVITY_1 / gSettings.mouse_sensitivity;
    float share = fminf(fabsf(pixels) / pixels_for_fastest, 1.0f);

    if (share == 0.0f) {
        return 0.0f;
    }
    return copysignf(RIGHT_STICK_DEAD_ZONE + (1.0f - RIGHT_STICK_DEAD_ZONE) * sqrtf(share), pixels);
}

/* The right stick, for both readings: the mouse's, while the game holds it and it moves, else a controller's. */
static void Input_ReadRightStick(float *x, float *y) {
    float mouse_x;
    float mouse_y;

    *x = 0.0f;
    *y = 0.0f;
    SDL_GetRelativeMouseState(&mouse_x, &mouse_y);
    if (!Input_MouseHeld()) {
        mouse_x = 0.0f;
        mouse_y = 0.0f;
    }
    if (gGamepad != NULL) {
        Input_ReadStick(SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY, x, y);
    }
    TargetSwitch_NoteStick(*x);
    gMouseMotionX += mouse_x;
    gMouseMotionY += mouse_y;
    gMousePushesRightStick = gMouseMotionX != 0.0f || gMouseMotionY != 0.0f;
    if (gMousePushesRightStick) {
        *x = Input_MouseAxis(gMouseMotionX);
        *y = Input_MouseAxis(gMouseMotionY);
    }
}

s32 Input_MousePushesRightStick(void) {
    return gMousePushesRightStick;
}

/* The PS1 buttons a control presses while held. */
static u16 Input_ControlButtons(Control control) {
    switch (Controls_Kind(control)) {
    case CONTROL_KIND_ACTION:
        return PlayerInput_ActionButtons(Controls_Value(control));
    case CONTROL_KIND_BUTTON:
        return Controls_Value(control);
    case CONTROL_KIND_STICK:
    case CONTROL_KIND_WALK:
    case CONTROL_KIND_SKATE:
    case CONTROL_KIND_DODGE:
        break;
    }
    return 0;
}

/*
 * A dodge is the game's side hop, which Jump makes with a strafe held
 * when the game looks for it, a few frames into the jump (player_input.c).
 * Dodge Left and Dodge Right hold Jump, and a press of one leaves its
 * strafe for the game to take as held when it next looks, however short
 * the press, for DODGE_WAIT_VBLANKS at most. Then whether a strafe is held
 * by its own control, rather than made by the game of the left stick
 * pushed across.
 */
static void Input_ReadDodges(s32 *held) {
    u32 i;

    gDodgeVblanksLeft = gDodgeVblanksLeft > 0 ? gDodgeVblanksLeft - 1 : 0;
    for (i = CONTROL_DODGE_LEFT; i < CONTROL_DODGE_LEFT + DODGE_CONTROLS; i++) {
        if (held[i] && !gDodgeHeld[i - CONTROL_DODGE_LEFT]) {
            gDodgeStrafe = Controls_Value(i);
            gDodgeVblanksLeft = DODGE_WAIT_VBLANKS;
        }
        gDodgeHeld[i - CONTROL_DODGE_LEFT] = held[i];
        held[CONTROL_JUMP] |= held[i];
    }
    gStrafeHeld = held[CONTROL_STRAFE_LEFT] || held[CONTROL_STRAFE_RIGHT];
}

s32 Input_StrafeHeld(void) {
    return gStrafeHeld;
}

Control Input_TakeDodge(void) {
    Control strafe = gDodgeVblanksLeft > 0 ? gDodgeStrafe : CONTROL_COUNT;

    gDodgeVblanksLeft = 0;
    return strafe;
}

/* Each reading's buttons, from the controls held for it; Interact has its own way (Input_ReadInteract). */
static void Input_ReadButtons(InputState *state, const s32 *held) {
    u32 i;

    for (i = 0; i < CONTROL_COUNT; i++) {
        if (!held[i] || i == CONTROL_INTERACT) {
            continue;
        }
        if (Controls_Set(i) != CONTROL_SET_MENUS) {
            state->field.buttons |= Input_ControlButtons(i);
        }
        if (Controls_Set(i) != CONTROL_SET_FIELD) {
            state->menus.buttons |= Input_ControlButtons(i);
        }
    }
}

static void Input_HoldStill(PadInput *field) {
    field->buttons &= ~DIRECTION_BUTTONS;
    field->left_x = STICK_REST;
    field->left_y = STICK_REST;
}

/* Whether Interact is held on a device with no binding for Skate, where it starts the skates itself. */
static s32 Input_InteractStartsSkates(const bool *keys, SDL_MouseButtonFlags mouse_buttons) {
    u32 column;

    for (column = 0; column < COLUMN_COUNT; column++) {
        if (Input_BindingHeld(gSettings.bindings[CONTROL_INTERACT][column], keys, mouse_buttons)
            && Input_DeviceBinding(CONTROL_SKATE, column == COLUMN_CONTROLLER).kind == BINDING_NONE) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Interact taps its action's buttons, as the game's button held with a
 * direction starts Mega Man walking: pressed, they stay held, with Mega
 * Man held still, until the game next reads the controllers, and are then
 * let go of however long Interact is held. A press that finds him able to
 * start his skates goes on to hold them for that (Input_ReadSkates); one
 * that closes a message doesn't, as he can't start them then.
 */
static void Input_ReadInteract(PadInput *field, s32 held, s32 starts_skates) {
    if (held && !gInteractHeld) {
        gInteractTapping = TRUE;
        gInteractSkates = starts_skates && PlayerInput_SkatesCanStart();
    }
    gInteractSkates = gInteractSkates && held;
    gInteractHeld = held;
    if (gInteractTapping) {
        field->buttons |= Input_ControlButtons(CONTROL_INTERACT);
        Input_HoldStill(field);
    }
}

/*
 * The game starts Mega Man's skates when he stands still with Interact's
 * button held for nine frames, and he skates while it stays held. So while
 * Skate, or a press of Interact that is for them, is held, that button is
 * too, with him held still until they have started.
 */
static void Input_ReadSkates(PadInput *field, s32 skate_held) {
    s32 wanted = skate_held || gInteractSkates;
    s32 skating = PlayerInput_IsSkating();
    s32 can_start = PlayerInput_SkatesCanStart() && gSkateStartVblanks < SKATE_START_VBLANKS_MOST;
    s32 holds_button = wanted && (can_start || skating);

    gSkateStartVblanks = wanted && !skating ? gSkateStartVblanks + 1 : 0;

    gSkateHoldsButton = skate_held && holds_button;
    if (holds_button) {
        field->buttons |= Input_ControlButtons(CONTROL_INTERACT);
    }
    if (holds_button && can_start) {
        Input_HoldStill(field);
    }
}

static s32 Input_IsMenuKey(SDL_Scancode key) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gMenuKeys); i++) {
        if (gMenuKeys[i].key == key) {
            return TRUE;
        }
    }
    return FALSE;
}

/* The keys bound to gChoosingControls, in their order, but for the menu's own keys; returns how many. */
static u32 Input_ChoosingKeys(SDL_Scancode keys[CHOOSING_KEYS_MOST]) {
    u32 count = 0;
    u32 i;
    u32 column;

    for (i = 0; i < SDL_arraysize(gChoosingControls); i++) {
        for (column = COLUMN_KEY; column <= COLUMN_ALTERNATE_KEY; column++) {
            Binding binding = gSettings.bindings[gChoosingControls[i]][column];

            if (binding.kind == BINDING_KEY && !Input_IsMenuKey(binding.code)) {
                keys[count++] = binding.code;
            }
        }
    }
    return count;
}

static s32 Input_ChoosingKeyHeld(const bool *held) {
    SDL_Scancode keys[CHOOSING_KEYS_MOST];
    u32 count = Input_ChoosingKeys(keys);
    u32 i;

    for (i = 0; i < count; i++) {
        if (held[keys[i]]) {
            return TRUE;
        }
    }
    return FALSE;
}

static void Input_ReadMenuButtons(InputState *state, const bool *keys) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gMenuKeys); i++) {
        if (keys[gMenuKeys[i].key]) {
            state->menu_buttons |= gMenuKeys[i].button;
        }
    }
    if (keys[SDL_SCANCODE_TAB] && (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT])) {
        state->menu_buttons = (state->menu_buttons & ~PAD_R1) | PAD_L1;
    }
    if (Input_ChoosingKeyHeld(keys)) {
        state->menu_buttons |= PAD_CROSS;
    }
    if (keys[MENU_KEY]) {
        state->menu = TRUE;
    }
    if (gGamepad == NULL) {
        return;
    }
    for (i = 0; i < SDL_arraysize(gMenuButtons); i++) {
        if (SDL_GetGamepadButton(gGamepad, gMenuButtons[i].button)) {
            state->menu_buttons |= gMenuButtons[i].pad_button;
        }
    }
    if (SDL_GetGamepadAxis(gGamepad, SDL_GAMEPAD_AXIS_LEFTY) < -MENU_STICK_THRESHOLD) {
        state->menu_buttons |= PAD_UP;
    }
    if (SDL_GetGamepadAxis(gGamepad, SDL_GAMEPAD_AXIS_LEFTY) > MENU_STICK_THRESHOLD) {
        state->menu_buttons |= PAD_DOWN;
    }
    if (SDL_GetGamepadAxis(gGamepad, SDL_GAMEPAD_AXIS_LEFTX) < -MENU_STICK_THRESHOLD) {
        state->menu_buttons |= PAD_LEFT;
    }
    if (SDL_GetGamepadAxis(gGamepad, SDL_GAMEPAD_AXIS_LEFTX) > MENU_STICK_THRESHOLD) {
        state->menu_buttons |= PAD_RIGHT;
    }
    /* The port doesn't pass the sticks' buttons on to the game, which isn't known to use them. */
    if (SDL_GetGamepadButton(gGamepad, SDL_GAMEPAD_BUTTON_LEFT_STICK) &&
        SDL_GetGamepadButton(gGamepad, SDL_GAMEPAD_BUTTON_RIGHT_STICK)) {
        state->menu = TRUE;
    }
}

/* A click in the window gives the game the mouse, if it is used; the game holds it or lets go of it. */
static void Input_TakeMouse(void) {
    SDL_Window *window = SDL_GetKeyboardFocus();
    SDL_MouseButtonFlags buttons = SDL_GetMouseState(NULL, NULL);

    if (!gSettings.use_mouse) {
        gMouseGiven = FALSE;
    }
    if (window == NULL) {
        return;
    }
    if (gSettings.use_mouse && !gMouseGiven && !gMenuOpen && buttons != 0 && SDL_GetMouseFocus() == window) {
        gMouseGiven = TRUE;
        gMouseButtonsIgnored = buttons;
    }
    if (SDL_GetWindowRelativeMouseMode(window) != Input_MouseHeld()) {
        SDL_SetWindowRelativeMouseMode(window, Input_MouseHeld());
    }
}

static void Input_SetPadAtRest(PadInput *pad) {
    pad->buttons = 0;
    pad->left_x = STICK_REST;
    pad->left_y = STICK_REST;
    pad->right_x = STICK_REST;
    pad->right_y = STICK_REST;
}

void Input_SetAtRest(InputState *state) {
    Input_SetPadAtRest(&state->field);
    Input_SetPadAtRest(&state->menus);
    state->menu = FALSE;
    state->menu_buttons = 0;
}

/* The sticks: the field's pushed by its controls too, the menus' a controller's and the mouse's alone. */
static void Input_ReadSticks(InputState *state, const s32 *held) {
    float x;
    float y;
    float look = Input_Pair(held, CONTROL_LOOK_UP, CONTROL_LOOK_DOWN);

    Input_ReadFieldLeftStick(&state->field, held);
    Input_ReadLeftStick(&x, &y);
    state->menus.left_x = Input_StickAxis(x);
    state->menus.left_y = Input_StickAxis(y);
    Input_ReadRightStick(&x, &y);
    state->field.right_x = state->menus.right_x = Input_StickAxis(x);
    state->menus.right_y = Input_StickAxis(y);
    state->field.right_y = Input_StickAxis(look != 0.0f ? look : y);
}

void Input_Read(InputState *state) {
    const bool *keys = SDL_GetKeyboardState(NULL);
    SDL_MouseButtonFlags mouse_buttons;
    s32 held[CONTROL_COUNT];
    u32 i;

    Input_SetAtRest(state);
    Input_FindGamepad();
    gVblanksUnsteered = MIN(gVblanksUnsteered + 1, STEERING_GRACE_VBLANKS);
    Input_TakeMouse();
    mouse_buttons = Input_MouseButtons();
    for (i = 0; i < CONTROL_COUNT; i++) {
        held[i] = Input_ControlHeld(i, keys, mouse_buttons);
    }
    if (held[CONTROL_SKATE] && PlayerInput_ShoesSkateHere()) {
        held[CONTROL_WALK] = FALSE;
    }
    Input_ReadDodges(held);
    Input_ReadButtons(state, held);
    Input_ReadSticks(state, held);
    Input_ReadInteract(&state->field, held[CONTROL_INTERACT], Input_InteractStartsSkates(keys, mouse_buttons));
    Input_ReadSkates(&state->field, held[CONTROL_SKATE]);
    Input_ReadMenuButtons(state, keys);
}

void Input_SetMenuOpen(s32 open) {
    gMenuOpen = open;
    SDL_zeroa(gWheelSteps);
    SDL_zeroa(gWheelPressed);
    Input_TakeMouse();
}

void Input_TurnWheel(s32 steps) {
    WheelTurn turn = steps > 0 ? WHEEL_UP : WHEEL_DOWN;

    if (steps == 0) {
        return;
    }
    gWheelTurned = turn;
    if (Input_MouseHeld()) {
        gWheelSteps[turn] += abs(steps);
    }
}

static void Input_StepWheel(WheelTurn turn) {
    if (gWheelPressed[turn]) {
        gWheelPressed[turn] = FALSE;
    } else if (gWheelSteps[turn] > 0) {
        gWheelPressed[turn] = TRUE;
        gWheelSteps[turn]--;
    }
}

void Input_TakeMouseMotion(float *right, float *down) {
    *right = gMouseMotionX;
    *down = gMouseMotionY;
    gMouseMotionX = 0.0f;
    gMouseMotionY = 0.0f;
}

void Input_GameReadControllers(void) {
    gGameReadSkateButton = gSkateHoldsButton && !gInteractTapping;
    gInteractTapping = FALSE;
    Input_StepWheel(WHEEL_UP);
    Input_StepWheel(WHEEL_DOWN);
}

s32 Input_InteractButtonIsSkates(void) {
    return gGameReadSkateButton;
}

void Input_NoteSteering(void) {
    gVblanksUnsteered = 0;
}

static void Input_ReadHeld(HeldInputs *held) {
    const bool *keys = SDL_GetKeyboardState(NULL);
    u32 i;

    SDL_memcpy(held->keys, keys, sizeof(held->keys));
    held->mouse_buttons = SDL_GetMouseState(NULL, NULL);
    for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++) {
        held->gamepad_buttons[i] = gGamepad != NULL && SDL_GetGamepadButton(gGamepad, i);
    }
    for (i = 0; i < SDL_arraysize(gTriggers); i++) {
        held->triggers[i] = Input_TriggerPulled(gTriggers[i]);
    }
}

void Input_StartListening(void) {
    Input_ReadHeld(&gHeldBefore);
    gWheelTurned = WHEEL_TURNS;
}

static s32 Input_NextKeyboardPressed(const HeldInputs *held, Binding *binding) {
    u32 i;

    for (i = 0; i < SDL_SCANCODE_COUNT; i++) {
        if (held->keys[i] && !gHeldBefore.keys[i]) {
            binding->kind = BINDING_KEY;
            binding->code = i;
            return TRUE;
        }
    }
    for (i = SDL_BUTTON_LEFT; i <= MOUSE_BUTTONS_MOST; i++) {
        if ((held->mouse_buttons & ~gHeldBefore.mouse_buttons) & SDL_BUTTON_MASK(i)) {
            binding->kind = BINDING_MOUSE_BUTTON;
            binding->code = i;
            return TRUE;
        }
    }
    if (gWheelTurned != WHEEL_TURNS) {
        binding->kind = BINDING_MOUSE_WHEEL;
        binding->code = gWheelTurned;
        gWheelTurned = WHEEL_TURNS;
        return TRUE;
    }
    return FALSE;
}

static s32 Input_NextControllerPressed(const HeldInputs *held, Binding *binding) {
    u32 i;

    for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++) {
        if (held->gamepad_buttons[i] && !gHeldBefore.gamepad_buttons[i]) {
            binding->kind = BINDING_GAMEPAD_BUTTON;
            binding->code = i;
            return TRUE;
        }
    }
    for (i = 0; i < SDL_arraysize(gTriggers); i++) {
        if (held->triggers[i] && !gHeldBefore.triggers[i]) {
            binding->kind = BINDING_GAMEPAD_TRIGGER;
            binding->code = gTriggers[i];
            return TRUE;
        }
    }
    return FALSE;
}

s32 Input_NextPressed(Binding *binding) {
    static HeldInputs held;
    s32 found;

    Input_FindGamepad();
    Input_ReadHeld(&held);
    found = Input_NextKeyboardPressed(&held, binding) || Input_NextControllerPressed(&held, binding);
    gHeldBefore = held;
    return found;
}

/*
 * How the controller connected labels its buttons. A Steam Deck's own
 * controls are, through Steam, an Xbox 360 controller to SDL.
 */
ControllerStyle Input_ControllerStyle(void) {
    switch (SDL_GetGamepadType(gGamepad)) {
    case SDL_GAMEPAD_TYPE_XBOXONE:
        return CONTROLLER_XBOX_ONE;
    case SDL_GAMEPAD_TYPE_PS3:
        return CONTROLLER_PS3;
    case SDL_GAMEPAD_TYPE_PS4:
        return CONTROLLER_PS4;
    case SDL_GAMEPAD_TYPE_PS5:
        return CONTROLLER_PS5;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    case SDL_GAMEPAD_TYPE_GAMECUBE:
        return CONTROLLER_NINTENDO;
    default:
        return Settings_IsSteamDeck() ? CONTROLLER_STEAM_DECK : CONTROLLER_XBOX_360;
    }
}

void Input_ControllerBindingName(Binding binding, char *name, u32 size) {
    SDL_GamepadButtonLabel label = SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN;

    if (gGamepad == NULL) {
        Controls_BindingName(binding, name, size);
        return;
    }
    if (binding.kind == BINDING_GAMEPAD_BUTTON) {
        label = SDL_GetGamepadButtonLabel(gGamepad, binding.code);
    }
    if (label != SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN) {
        snprintf(name, size, "%s", gFaceLabels[label]);
    } else {
        Controls_StyledBindingName(binding, Input_ControllerStyle(), name, size);
    }
}

void Input_NoteDevice(const SDL_Event *event) {
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
        gUsingController = FALSE;
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        Input_UseController();
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        /* A stick pushed, or a trigger pulled, as far as moves through the menu. */
        if (abs(event->gaxis.value) > MENU_STICK_THRESHOLD) {
            Input_UseController();
        }
        break;
    default:
        break;
    }
}

/* The key the menu names for one of its buttons: for cross, the first that chooses as Interact or Confirm does. */
static Binding Input_MenuKey(u16 button) {
    SDL_Scancode choosing_keys[CHOOSING_KEYS_MOST];
    Binding key = {BINDING_KEY, SDL_SCANCODE_UNKNOWN};
    u32 i;

    if (button == PAD_CROSS && Input_ChoosingKeys(choosing_keys) > 0) {
        key.code = choosing_keys[0];
        return key;
    }
    for (i = 0; i < SDL_arraysize(gMenuKeys); i++) {
        if (gMenuKeys[i].button == button) {
            key.code = gMenuKeys[i].key;
            break;
        }
    }
    return key;
}

static Binding Input_MenuControllerButton(u16 button) {
    Binding controller_button = {BINDING_GAMEPAD_BUTTON, SDL_GAMEPAD_BUTTON_INVALID};
    u32 i;

    for (i = 0; i < SDL_arraysize(gMenuButtons); i++) {
        if (gMenuButtons[i].pad_button == button) {
            controller_button.code = gMenuButtons[i].button;
            break;
        }
    }
    return controller_button;
}

void Input_MenuButtonName(u16 button, char *name, u32 size) {
    if (gUsingController) {
        Input_ControllerBindingName(Input_MenuControllerButton(button), name, size);
    } else {
        Controls_BindingName(Input_MenuKey(button), name, size);
    }
}

s32 Input_UsingController(void) {
    return gUsingController;
}

/* Whether pressing a binding counts: the mouse's buttons and wheel only if `mouse_counts`. */
static s32 Input_BindingCounts(Binding binding, s32 mouse_counts) {
    if (binding.kind == BINDING_MOUSE_BUTTON || binding.kind == BINDING_MOUSE_WHEEL) {
        return mouse_counts;
    }
    return binding.kind != BINDING_NONE;
}

/* As Input_DeviceBinding, with the mouse counting if `mouse_counts`. */
static Binding Input_BindingOn(Control control, s32 controller, s32 mouse_counts) {
    const Binding *bindings = gSettings.bindings[control];
    Binding key = bindings[COLUMN_KEY];
    Binding alternate_key = bindings[COLUMN_ALTERNATE_KEY];

    if (controller) {
        return bindings[COLUMN_CONTROLLER];
    }
    if (!Input_BindingCounts(key, mouse_counts) && Input_BindingCounts(alternate_key, mouse_counts)) {
        return alternate_key;
    }
    return key.kind != BINDING_NONE ? key : alternate_key;
}

/* A control's binding on the device the player is using, or with none there on the other. */
static Binding Input_BindingShown(Control control, s32 mouse_counts) {
    Binding binding = Input_BindingOn(control, gUsingController, mouse_counts);

    return binding.kind != BINDING_NONE ? binding : Input_BindingOn(control, !gUsingController, mouse_counts);
}

Binding Input_DeviceBinding(Control control, s32 controller) {
    return Input_BindingOn(control, controller, Input_MouseHeld());
}

Binding Input_ControlBinding(Control control) {
    return Input_BindingShown(control, Input_MouseHeld());
}

Binding Input_MenuControlBinding(Control control) {
    return Input_BindingShown(control, FALSE);
}

void Input_SetRumble(s32 small_motor_on, u8 large_motor_speed) {
    /* SDL's low frequency motor is the large, slow one. */
    u16 low_frequency = large_motor_speed * MOTOR_SPEED_SCALE;
    u16 high_frequency = small_motor_on ? MOTOR_SPEED_MAX : 0;

    if (gGamepad == NULL) {
        return;
    }
    if (low_frequency != 0 || high_frequency != 0 || gRumbling) {
        SDL_RumbleGamepad(gGamepad, low_frequency, high_frequency, RUMBLE_DURATION_MS);
    }
    gRumbling = low_frequency != 0 || high_frequency != 0;
}
