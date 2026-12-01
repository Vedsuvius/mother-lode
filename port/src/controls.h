#ifndef CONTROLS_H
#define CONTROLS_H

#include "common.h"

/*
 * What the player's keys and buttons are bound to. The game reads the
 * controller in two places (player_input.c): Mega Man's own code, and
 * everything else, its menus, dialogue and pause screen among them. Field
 * controls are for Mega Man: moving him, and the game's actions, each of
 * which presses whichever of the PS1 controller's buttons the button
 * layout chosen in the game's options gives it. Menu controls are the PS1
 * controller's own buttons, for everything else. Pause and Menu are both.
 */
typedef enum Control {
    CONTROL_MOVE_FORWARD,
    CONTROL_MOVE_BACK,
    CONTROL_MOVE_LEFT,
    CONTROL_MOVE_RIGHT,
    CONTROL_WALK,
    CONTROL_LOOK_UP,
    CONTROL_LOOK_DOWN,
    CONTROL_TURN_LEFT,
    CONTROL_TURN_RIGHT,
    CONTROL_STRAFE_LEFT,
    CONTROL_STRAFE_RIGHT,
    CONTROL_DODGE_LEFT,
    CONTROL_DODGE_RIGHT,
    CONTROL_INTERACT,
    CONTROL_SKATE,
    CONTROL_JUMP,
    CONTROL_BUSTER,
    CONTROL_SPECIAL_WEAPON,
    CONTROL_LOCK_ON,
    CONTROL_STAND_STILL,
    CONTROL_MENU,
    CONTROL_PAUSE,
    CONTROL_CONFIRM,
    CONTROL_CANCEL,
    CONTROL_CIRCLE,
    CONTROL_SQUARE,
    CONTROL_L1,
    CONTROL_R1,
    CONTROL_PREVIOUS_PAGE,
    CONTROL_NEXT_PAGE,
    CONTROL_MENU_UP,
    CONTROL_MENU_DOWN,
    CONTROL_MENU_LEFT,
    CONTROL_MENU_RIGHT,
    CONTROL_COUNT
} Control;

/* Which of the game's two readings of the controller a control is for. */
typedef enum ControlSet {
    CONTROL_SET_FIELD,
    CONTROL_SET_MENUS,
    CONTROL_SET_BOTH
} ControlSet;

/* What a control does while held. */
typedef enum ControlKind {
    CONTROL_KIND_STICK,  /* pushes a stick all the way one way: `value` is a StickPush */
    CONTROL_KIND_WALK,   /* holds the left stick back to part of the way */
    CONTROL_KIND_SKATE,  /* starts and keeps up Mega Man's skates, if he has them on (input.c) */
    CONTROL_KIND_ACTION, /* presses the buttons the game's layout gives an action: `value` is the action */
    CONTROL_KIND_BUTTON, /* presses a PS1 button: `value` is its PAD_ bit */
    CONTROL_KIND_DODGE   /* holds Jump, and leaves a strafe for the side hop (input.c): `value` is the strafe's Control */
} ControlKind;

typedef enum StickPush {
    STICK_LEFT_UP,
    STICK_LEFT_DOWN,
    STICK_LEFT_LEFT,
    STICK_LEFT_RIGHT,
    STICK_RIGHT_UP,
    STICK_RIGHT_DOWN
} StickPush;

typedef enum BindingKind {
    BINDING_NONE,
    BINDING_KEY,            /* an SDL_Scancode */
    BINDING_MOUSE_BUTTON,   /* an SDL mouse button: SDL_BUTTON_LEFT and so on, up to MOUSE_BUTTONS_MOST */
    BINDING_MOUSE_WHEEL,    /* a WheelTurn */
    BINDING_GAMEPAD_BUTTON, /* an SDL_GamepadButton */
    BINDING_GAMEPAD_TRIGGER /* an SDL_GamepadAxis, one of the two triggers */
} BindingKind;

/* SDL keeps the mouse's buttons as bits of a 32-bit word. */
#define MOUSE_BUTTONS_MOST 32

/* The ways the mouse's wheel turns, as bindings. */
typedef enum WheelTurn {
    WHEEL_UP,
    WHEEL_DOWN,
    WHEEL_TURNS
} WheelTurn;

typedef struct Binding {
    BindingKind kind;
    s32 code;
} Binding;

/* Each control has two keyboard bindings, a key or a mouse button, and one on a game controller. */
typedef enum BindingColumn {
    COLUMN_KEY,
    COLUMN_ALTERNATE_KEY,
    COLUMN_CONTROLLER,
    COLUMN_COUNT
} BindingColumn;

/* The keyboard's bindings the controls start with, for playing with the mouse or without it. */
typedef enum ControlScheme {
    SCHEME_KEYBOARD_AND_MOUSE,
    SCHEME_KEYBOARD_ONLY,
    SCHEME_COUNT
} ControlScheme;

/* The longest name a binding can have, with its terminating zero. */
#define BINDING_NAME_SIZE 32

/* A control's name in the settings file, such as "jump", and in the menu, such as "Jump". */
const char *Controls_Name(Control control);
const char *Controls_Label(Control control);
/* What the menu says the control does. */
const char *Controls_Description(Control control);

ControlSet Controls_Set(Control control);
ControlKind Controls_Kind(Control control);
u32 Controls_Value(Control control);

/*
 * Whether two controls can't share a binding: they're for the same reading
 * of the controller. Walk and Skate can, as with skates on the key skates,
 * and otherwise it walks.
 */
s32 Controls_Overlap(Control first, Control second);

/* A scheme's name in the settings file, such as "keyboard_only", and in the menu, such as "Keyboard only". */
const char *Controls_SchemeName(ControlScheme scheme);
const char *Controls_SchemeLabel(ControlScheme scheme);

/* The bindings the controls start with: the keyboard's two columns as a scheme has them, and a controller's. */
void Controls_SetKeyboardDefaults(Binding bindings[CONTROL_COUNT][COLUMN_COUNT], ControlScheme scheme);
void Controls_SetControllerDefaults(Binding bindings[CONTROL_COUNT][COLUMN_COUNT]);

/* How a kind of controller labels its buttons, as far as they differ. */
typedef enum ControllerStyle {
    CONTROLLER_XBOX_360, /* and any controller SDL doesn't know */
    CONTROLLER_XBOX_ONE,
    CONTROLLER_PS3,
    CONTROLLER_PS4,
    CONTROLLER_PS5,
    CONTROLLER_NINTENDO,
    CONTROLLER_STEAM_DECK
} ControllerStyle;

/*
 * A binding's name, as the settings file gives it: "none", a key's (SDL's,
 * such as "Left Shift", but "Enter"), a mouse button's such as "Mouse
 * Left", or a controller button's as an Xbox 360 controller's in its
 * place is named, such as "A" or "LT".
 */
void Controls_BindingName(Binding binding, char *name, u32 size);

/* A controller binding's name as a style of controller labels it (but see Input_ControllerBindingName). */
void Controls_StyledBindingName(Binding binding, ControllerStyle style, char *name, u32 size);

/* Reads a binding's name back, for a keyboard or a controller binding; FALSE if it isn't one. */
s32 Controls_ParseKeyboardBinding(const char *name, Binding *binding);
s32 Controls_ParseControllerBinding(const char *name, Binding *binding);

#endif /* CONTROLS_H */
