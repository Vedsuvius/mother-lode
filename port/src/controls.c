#include "controls.h"

#include <stdio.h>

#include <SDL3/SDL.h>

#include "pad.h"

/*
 * The game's actions, as the player's buttons array (Object00.buttons)
 * numbers them; each of the game's button layouts gives every action its
 * button or buttons. What each does, and its button in the first layout
 * for a controller with sticks, was found by trying them in the game.
 */
#define ACTION_TURN_LEFT 2      /* L1 */
#define ACTION_TURN_RIGHT 3     /* R1 */
#define ACTION_STRAFE_LEFT 4    /* left */
#define ACTION_STRAFE_RIGHT 5   /* right */
#define ACTION_INTERACT 7       /* circle */
#define ACTION_JUMP 8           /* cross */
#define ACTION_BUSTER 9         /* square */
#define ACTION_SPECIAL_WEAPON 10 /* triangle */
#define ACTION_STAND_STILL 11   /* L2 */
#define ACTION_LOCK_ON 13       /* R2 */

typedef struct ControlInfo {
    const char *name;
    const char *label;
    const char *description;
    ControlSet set;
    ControlKind kind;
    u32 value;
    Binding defaults[COLUMN_COUNT];
} ControlInfo;

#define NO_BINDING {BINDING_NONE, 0}
#define KEY(scancode) {BINDING_KEY, scancode}
#define MOUSE(button) {BINDING_MOUSE_BUTTON, button}
#define WHEEL(turn) {BINDING_MOUSE_WHEEL, turn}
#define BUTTON(button) {BINDING_GAMEPAD_BUTTON, button}
#define TRIGGER(axis) {BINDING_GAMEPAD_TRIGGER, axis}

#define MOVE_DESCRIPTION "Pushes the left stick all the way, as a controller's left stick does."
#define LOOK_DESCRIPTION "Pushes the right stick all the way, as the mouse does, tilting the camera."
#define DODGE_DESCRIPTION "Hops sideways: Jump with that side's Strafe held, the game's own dodge."
#define MENU_DIRECTION_DESCRIPTION "The d-pad, for the game's menus."
#define BUTTON_DESCRIPTION " for anything but Mega Man himself that reads it, such as the game's menus."

/*
 * The keyboard and mouse scheme's keys, with WASD and the mouse; a
 * controller's buttons do what the PS1 controller's in their places do in
 * the game's first layout. The mouse's buttons count only while the game
 * holds the mouse (input.h), not in menus, where nothing can be clicked,
 * so Confirm and Cancel have only keys.
 */
static const ControlInfo gControls[CONTROL_COUNT] = {
    [CONTROL_MOVE_FORWARD] = {"move_forward", "Move forward", MOVE_DESCRIPTION, CONTROL_SET_FIELD,
                              CONTROL_KIND_STICK, STICK_LEFT_UP,
                              {KEY(SDL_SCANCODE_W), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_DPAD_UP)}},
    [CONTROL_MOVE_BACK] = {"move_back", "Move back", MOVE_DESCRIPTION, CONTROL_SET_FIELD, CONTROL_KIND_STICK,
                           STICK_LEFT_DOWN, {KEY(SDL_SCANCODE_S), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_DPAD_DOWN)}},
    [CONTROL_MOVE_LEFT] = {"move_left", "Move left", MOVE_DESCRIPTION, CONTROL_SET_FIELD, CONTROL_KIND_STICK,
                           STICK_LEFT_LEFT, {KEY(SDL_SCANCODE_A), NO_BINDING, NO_BINDING}},
    [CONTROL_MOVE_RIGHT] = {"move_right", "Move right", MOVE_DESCRIPTION, CONTROL_SET_FIELD, CONTROL_KIND_STICK,
                            STICK_LEFT_RIGHT, {KEY(SDL_SCANCODE_D), NO_BINDING, NO_BINDING}},
    [CONTROL_WALK] = {"walk", "Walk", "Held, pushes the left stick only part of the way, so that Mega Man walks.",
                      CONTROL_SET_FIELD, CONTROL_KIND_WALK, 0, {KEY(SDL_SCANCODE_LSHIFT), NO_BINDING, NO_BINDING}},
    [CONTROL_LOOK_UP] = {"look_up", "Look up", LOOK_DESCRIPTION, CONTROL_SET_FIELD, CONTROL_KIND_STICK,
                         STICK_RIGHT_UP, {NO_BINDING, NO_BINDING, NO_BINDING}},
    [CONTROL_LOOK_DOWN] = {"look_down", "Look down", LOOK_DESCRIPTION, CONTROL_SET_FIELD, CONTROL_KIND_STICK,
                           STICK_RIGHT_DOWN, {NO_BINDING, NO_BINDING, NO_BINDING}},
    [CONTROL_TURN_LEFT] = {"turn_left", "Turn left", "Turns Mega Man where he stands (L1 in layout A).",
                           CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_TURN_LEFT,
                           {NO_BINDING, NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)}},
    [CONTROL_TURN_RIGHT] = {"turn_right", "Turn right", "Turns Mega Man where he stands (R1 in layout A).",
                            CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_TURN_RIGHT,
                            {NO_BINDING, NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)}},
    [CONTROL_STRAFE_LEFT] = {"strafe_left", "Strafe left", "Steps sideways (the d-pad in layout A).",
                             CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_STRAFE_LEFT,
                             {NO_BINDING, NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_DPAD_LEFT)}},
    [CONTROL_STRAFE_RIGHT] = {"strafe_right", "Strafe right", "Steps sideways (the d-pad in layout A).",
                              CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_STRAFE_RIGHT,
                              {NO_BINDING, NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)}},
    [CONTROL_DODGE_LEFT] = {"dodge_left", "Dodge left", DODGE_DESCRIPTION, CONTROL_SET_FIELD, CONTROL_KIND_DODGE,
                            CONTROL_STRAFE_LEFT, {NO_BINDING, NO_BINDING, NO_BINDING}},
    [CONTROL_DODGE_RIGHT] = {"dodge_right", "Dodge right", DODGE_DESCRIPTION, CONTROL_SET_FIELD,
                             CONTROL_KIND_DODGE, CONTROL_STRAFE_RIGHT, {NO_BINDING, NO_BINDING, NO_BINDING}},
    [CONTROL_INTERACT] = {"interact", "Interact",
                          "Talks, checks and opens. A tap of the game's button (circle in layout A) with Mega Man "
                          "held still, so that it never starts him walking. Held with skates on, he skates, "
                          "unless Skate is bound.",
                          CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_INTERACT,
                          {KEY(SDL_SCANCODE_E), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_EAST)}},
    [CONTROL_SKATE] = {"skate", "Skate",
                       "Held, skates with Jet Skates or Hydrojets on, in place of Interact. It can share a key with "
                       "Walk: with skates on the key skates, and otherwise it walks.",
                       CONTROL_SET_FIELD, CONTROL_KIND_SKATE, 0, {NO_BINDING, NO_BINDING, NO_BINDING}},
    [CONTROL_JUMP] = {"jump", "Jump", "Jumps (cross in layout A).", CONTROL_SET_FIELD, CONTROL_KIND_ACTION,
                      ACTION_JUMP, {KEY(SDL_SCANCODE_SPACE), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_SOUTH)}},
    [CONTROL_BUSTER] = {"buster", "Buster", "Fires the buster (square in layout A).", CONTROL_SET_FIELD,
                        CONTROL_KIND_ACTION, ACTION_BUSTER,
                        {MOUSE(SDL_BUTTON_LEFT), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_WEST)}},
    [CONTROL_SPECIAL_WEAPON] = {"special_weapon", "Special weapon", "Uses the special weapon (triangle in layout A).",
                                CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_SPECIAL_WEAPON,
                                {MOUSE(SDL_BUTTON_RIGHT), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_NORTH)}},
    [CONTROL_LOCK_ON] = {"lock_on", "Lock-on", "Held, locks on to what is near (R2 in layout A).", CONTROL_SET_FIELD,
                         CONTROL_KIND_ACTION, ACTION_LOCK_ON,
                         {KEY(SDL_SCANCODE_TAB), NO_BINDING, TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)}},
    [CONTROL_STAND_STILL] = {"stand_still", "Stand still",
                             "Held, keeps Mega Man where he is while he turns and fires (L2 in layout A).",
                             CONTROL_SET_FIELD, CONTROL_KIND_ACTION, ACTION_STAND_STILL,
                             {NO_BINDING, NO_BINDING, TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER)}},
    [CONTROL_MENU] = {"menu", "Menu",
                      "Opens and closes the game's menu, and skips cutscenes: the PS1 controller's select.",
                      CONTROL_SET_BOTH, CONTROL_KIND_BUTTON, PAD_SELECT,
                      {KEY(SDL_SCANCODE_ESCAPE), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_BACK)}},
    [CONTROL_PAUSE] = {"pause", "Pause", "Pauses the game, and skips cutscenes: the PS1 controller's start.",
                       CONTROL_SET_BOTH, CONTROL_KIND_BUTTON, PAD_START,
                       {KEY(SDL_SCANCODE_RETURN), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_START)}},
    [CONTROL_CONFIRM] = {"confirm", "Confirm", "Cross, which chooses in the game's menus and moves dialogue on.",
                         CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_CROSS,
                         {KEY(SDL_SCANCODE_E), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_SOUTH)}},
    [CONTROL_CANCEL] = {"cancel", "Cancel", "Triangle, which goes back in the game's menus and hurries dialogue.",
                        CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_TRIANGLE,
                        {KEY(SDL_SCANCODE_Q), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_NORTH)}},
    [CONTROL_CIRCLE] = {"circle", "Circle", "Circle" BUTTON_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON,
                        PAD_CIRCLE, {KEY(SDL_SCANCODE_F), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_EAST)}},
    [CONTROL_SQUARE] = {"square", "Square", "Square" BUTTON_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON,
                        PAD_SQUARE, {KEY(SDL_SCANCODE_R), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_WEST)}},
    [CONTROL_L1] = {"l1", "L1", "L1" BUTTON_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_L1,
                    {KEY(SDL_SCANCODE_1), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)}},
    [CONTROL_R1] = {"r1", "R1", "R1" BUTTON_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_R1,
                    {KEY(SDL_SCANCODE_3), NO_BINDING, BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)}},
    [CONTROL_PREVIOUS_PAGE] = {"previous_page", "Previous page", "L2, which turns back a page of the game's menu.",
                               CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_L2,
                               {KEY(SDL_SCANCODE_Z), NO_BINDING, TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER)}},
    [CONTROL_NEXT_PAGE] = {"next_page", "Next page", "R2, which turns on a page of the game's menu.",
                           CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_R2,
                           {KEY(SDL_SCANCODE_C), NO_BINDING, TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)}},
    [CONTROL_MENU_UP] = {"menu_up", "Up", MENU_DIRECTION_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON, PAD_UP,
                         {KEY(SDL_SCANCODE_UP), KEY(SDL_SCANCODE_W), BUTTON(SDL_GAMEPAD_BUTTON_DPAD_UP)}},
    [CONTROL_MENU_DOWN] = {"menu_down", "Down", MENU_DIRECTION_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON,
                           PAD_DOWN,
                           {KEY(SDL_SCANCODE_DOWN), KEY(SDL_SCANCODE_S), BUTTON(SDL_GAMEPAD_BUTTON_DPAD_DOWN)}},
    [CONTROL_MENU_LEFT] = {"menu_left", "Left", MENU_DIRECTION_DESCRIPTION, CONTROL_SET_MENUS, CONTROL_KIND_BUTTON,
                           PAD_LEFT,
                           {KEY(SDL_SCANCODE_LEFT), KEY(SDL_SCANCODE_A), BUTTON(SDL_GAMEPAD_BUTTON_DPAD_LEFT)}},
    [CONTROL_MENU_RIGHT] = {"menu_right", "Right", MENU_DIRECTION_DESCRIPTION, CONTROL_SET_MENUS,
                            CONTROL_KIND_BUTTON, PAD_RIGHT,
                            {KEY(SDL_SCANCODE_RIGHT), KEY(SDL_SCANCODE_D), BUTTON(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)}},
};

/* A control's keys in a scheme, where they differ from gControls's, which are the keyboard and mouse's. */
typedef struct SchemeKeys {
    Control control;
    Binding key;
    Binding alternate_key;
} SchemeKeys;

/*
 * Without the mouse, the arrow keys turn and look, and Right Ctrl and
 * Right Shift, beside them, fire.
 */
static const SchemeKeys gKeyboardOnlyKeys[] = {
    {CONTROL_LOOK_UP, KEY(SDL_SCANCODE_UP), NO_BINDING},
    {CONTROL_LOOK_DOWN, KEY(SDL_SCANCODE_DOWN), NO_BINDING},
    {CONTROL_TURN_LEFT, KEY(SDL_SCANCODE_LEFT), NO_BINDING},
    {CONTROL_TURN_RIGHT, KEY(SDL_SCANCODE_RIGHT), NO_BINDING},
    {CONTROL_BUSTER, KEY(SDL_SCANCODE_RCTRL), NO_BINDING},
    {CONTROL_SPECIAL_WEAPON, KEY(SDL_SCANCODE_RSHIFT), NO_BINDING},
    {CONTROL_CONFIRM, KEY(SDL_SCANCODE_RCTRL), KEY(SDL_SCANCODE_E)},
    {CONTROL_CANCEL, KEY(SDL_SCANCODE_RSHIFT), KEY(SDL_SCANCODE_Q)},
};

typedef struct Scheme {
    const char *name;
    const char *label;
    const SchemeKeys *changes;
    u32 change_count;
} Scheme;

static const Scheme gSchemes[SCHEME_COUNT] = {
    [SCHEME_KEYBOARD_AND_MOUSE] = {"keyboard_and_mouse", "Keyboard and mouse", NULL, 0},
    [SCHEME_KEYBOARD_ONLY] = {"keyboard_only", "Keyboard only", gKeyboardOnlyKeys, SDL_arraysize(gKeyboardOnlyKeys)},
};

typedef struct BindingName {
    Binding binding;
    const char *name;
} BindingName;

/* Keys named otherwise than SDL names them, as their keycaps have them; SDL's names are read too. */
static const BindingName gKeyNames[] = {
    {KEY(SDL_SCANCODE_RETURN), "Enter"},
};

/*
 * Each short enough for a column of the controls page. A mouse's buttons
 * past these are numbered: "Mouse 6" and on.
 */
static const BindingName gMouseNames[] = {
    {MOUSE(SDL_BUTTON_LEFT), "Mouse Left"}, {MOUSE(SDL_BUTTON_MIDDLE), "Mouse Mid"},
    {MOUSE(SDL_BUTTON_RIGHT), "Mouse Right"}, {MOUSE(SDL_BUTTON_X1), "Mouse Back"},
    {MOUSE(SDL_BUTTON_X2), "Mouse Fwd"}, {WHEEL(WHEEL_UP), "Wheel Up"},
    {WHEEL(WHEEL_DOWN), "Wheel Down"},
};
#define NUMBERED_MOUSE_BUTTON "Mouse %d"

/*
 * A controller's buttons, named as an Xbox 360 controller's in the same
 * place are, whatever they are labelled: the settings file's names, and
 * the menu's for a controller of that style. The paddles are an Xbox
 * Elite's back buttons, P1 to P4.
 */
static const BindingName gControllerNames[] = {
    {BUTTON(SDL_GAMEPAD_BUTTON_SOUTH), "A"},
    {BUTTON(SDL_GAMEPAD_BUTTON_EAST), "B"},
    {BUTTON(SDL_GAMEPAD_BUTTON_WEST), "X"},
    {BUTTON(SDL_GAMEPAD_BUTTON_NORTH), "Y"},
    {BUTTON(SDL_GAMEPAD_BUTTON_BACK), "Back"},
    {BUTTON(SDL_GAMEPAD_BUTTON_GUIDE), "Guide"},
    {BUTTON(SDL_GAMEPAD_BUTTON_START), "Start"},
    {BUTTON(SDL_GAMEPAD_BUTTON_LEFT_STICK), "LS"},
    {BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_STICK), "RS"},
    {BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), "LB"},
    {BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER), "RB"},
    {BUTTON(SDL_GAMEPAD_BUTTON_DPAD_UP), "D-pad Up"},
    {BUTTON(SDL_GAMEPAD_BUTTON_DPAD_DOWN), "D-pad Down"},
    {BUTTON(SDL_GAMEPAD_BUTTON_DPAD_LEFT), "D-pad Left"},
    {BUTTON(SDL_GAMEPAD_BUTTON_DPAD_RIGHT), "D-pad Right"},
    {BUTTON(SDL_GAMEPAD_BUTTON_MISC1), "Misc"},
    {BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1), "P1"},
    {BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2), "P2"},
    {BUTTON(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1), "P3"},
    {BUTTON(SDL_GAMEPAD_BUTTON_LEFT_PADDLE2), "P4"},
    {BUTTON(SDL_GAMEPAD_BUTTON_TOUCHPAD), "Touchpad"},
    {TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), "LT"},
    {TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), "RT"},
};

/* The buttons other styles of controller label otherwise, each with the styles it is for. */
typedef struct StyledName {
    u32 styles;
    Binding binding;
    const char *name;
} StyledName;

#define STYLE(style) (1u << (style))
#define PLAYSTATION (STYLE(CONTROLLER_PS3) | STYLE(CONTROLLER_PS4) | STYLE(CONTROLLER_PS5))

static const StyledName gStyledNames[] = {
    {STYLE(CONTROLLER_XBOX_ONE) | STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_BACK), "View"},
    {STYLE(CONTROLLER_XBOX_ONE) | STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_START), "Menu"},
    {STYLE(CONTROLLER_XBOX_ONE), BUTTON(SDL_GAMEPAD_BUTTON_GUIDE), "Xbox"},
    {STYLE(CONTROLLER_XBOX_ONE), BUTTON(SDL_GAMEPAD_BUTTON_MISC1), "Share"},
    {PLAYSTATION | STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), "L1"},
    {PLAYSTATION | STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER), "R1"},
    {PLAYSTATION | STYLE(CONTROLLER_STEAM_DECK), TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), "L2"},
    {PLAYSTATION | STYLE(CONTROLLER_STEAM_DECK), TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), "R2"},
    {PLAYSTATION | STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_LEFT_STICK), "L3"},
    {PLAYSTATION | STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_STICK), "R3"},
    {PLAYSTATION, BUTTON(SDL_GAMEPAD_BUTTON_GUIDE), "PS"},
    {STYLE(CONTROLLER_PS3), BUTTON(SDL_GAMEPAD_BUTTON_BACK), "Select"},
    {STYLE(CONTROLLER_PS4), BUTTON(SDL_GAMEPAD_BUTTON_BACK), "Share"},
    {STYLE(CONTROLLER_PS5), BUTTON(SDL_GAMEPAD_BUTTON_BACK), "Create"},
    {STYLE(CONTROLLER_PS4) | STYLE(CONTROLLER_PS5), BUTTON(SDL_GAMEPAD_BUTTON_START), "Options"},
    {STYLE(CONTROLLER_PS5), BUTTON(SDL_GAMEPAD_BUTTON_MISC1), "Mic"},
    {STYLE(CONTROLLER_NINTENDO), BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER), "L"},
    {STYLE(CONTROLLER_NINTENDO), BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER), "R"},
    {STYLE(CONTROLLER_NINTENDO), TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), "ZL"},
    {STYLE(CONTROLLER_NINTENDO), TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), "ZR"},
    {STYLE(CONTROLLER_NINTENDO), BUTTON(SDL_GAMEPAD_BUTTON_BACK), "Minus"},
    {STYLE(CONTROLLER_NINTENDO), BUTTON(SDL_GAMEPAD_BUTTON_START), "Plus"},
    {STYLE(CONTROLLER_NINTENDO), BUTTON(SDL_GAMEPAD_BUTTON_GUIDE), "Home"},
    {STYLE(CONTROLLER_NINTENDO), BUTTON(SDL_GAMEPAD_BUTTON_MISC1), "Capture"},
    {STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_GUIDE), "Steam"},
    {STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_MISC1), "Quick Menu"},
    {STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1), "L4"},
    {STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_LEFT_PADDLE2), "L5"},
    {STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1), "R4"},
    {STYLE(CONTROLLER_STEAM_DECK), BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2), "R5"},
};

#define NONE_NAME "none"

const char *Controls_Name(Control control) {
    return gControls[control].name;
}

const char *Controls_Label(Control control) {
    return gControls[control].label;
}

const char *Controls_Description(Control control) {
    return gControls[control].description;
}

ControlSet Controls_Set(Control control) {
    return gControls[control].set;
}

ControlKind Controls_Kind(Control control) {
    return gControls[control].kind;
}

u32 Controls_Value(Control control) {
    return gControls[control].value;
}

static s32 Controls_AreWalkAndSkate(Control first, Control second) {
    return (first == CONTROL_WALK && second == CONTROL_SKATE) || (first == CONTROL_SKATE && second == CONTROL_WALK);
}

s32 Controls_Overlap(Control first, Control second) {
    ControlSet first_set = gControls[first].set;
    ControlSet second_set = gControls[second].set;

    if (Controls_AreWalkAndSkate(first, second)) {
        return FALSE;
    }
    return first_set == second_set || first_set == CONTROL_SET_BOTH || second_set == CONTROL_SET_BOTH;
}

const char *Controls_SchemeName(ControlScheme scheme) {
    return gSchemes[scheme].name;
}

const char *Controls_SchemeLabel(ControlScheme scheme) {
    return gSchemes[scheme].label;
}

void Controls_SetKeyboardDefaults(Binding bindings[CONTROL_COUNT][COLUMN_COUNT], ControlScheme scheme) {
    const Scheme *keys = &gSchemes[scheme];
    u32 i;

    for (i = 0; i < CONTROL_COUNT; i++) {
        bindings[i][COLUMN_KEY] = gControls[i].defaults[COLUMN_KEY];
        bindings[i][COLUMN_ALTERNATE_KEY] = gControls[i].defaults[COLUMN_ALTERNATE_KEY];
    }
    for (i = 0; i < keys->change_count; i++) {
        bindings[keys->changes[i].control][COLUMN_KEY] = keys->changes[i].key;
        bindings[keys->changes[i].control][COLUMN_ALTERNATE_KEY] = keys->changes[i].alternate_key;
    }
}

void Controls_SetControllerDefaults(Binding bindings[CONTROL_COUNT][COLUMN_COUNT]) {
    u32 i;

    for (i = 0; i < CONTROL_COUNT; i++) {
        bindings[i][COLUMN_CONTROLLER] = gControls[i].defaults[COLUMN_CONTROLLER];
    }
}

static s32 Controls_SameBinding(Binding first, Binding second) {
    return first.kind == second.kind && first.code == second.code;
}

/* A binding's name in a list of them, or NULL if it isn't there. */
static const char *Controls_FindName(const BindingName *names, u32 count, Binding binding) {
    u32 i;

    for (i = 0; i < count; i++) {
        if (Controls_SameBinding(names[i].binding, binding)) {
            return names[i].name;
        }
    }
    return NULL;
}

static s32 Controls_FindBinding(const BindingName *names, u32 count, const char *name, Binding *binding) {
    u32 i;

    for (i = 0; i < count; i++) {
        if (SDL_strcasecmp(names[i].name, name) == 0) {
            *binding = names[i].binding;
            return TRUE;
        }
    }
    return FALSE;
}

void Controls_BindingName(Binding binding, char *name, u32 size) {
    const char *found = NULL;

    switch (binding.kind) {
    case BINDING_NONE:
        break;
    case BINDING_KEY:
        found = Controls_FindName(gKeyNames, SDL_arraysize(gKeyNames), binding);
        if (found == NULL) {
            found = SDL_GetScancodeName(binding.code);
        }
        break;
    case BINDING_MOUSE_BUTTON:
    case BINDING_MOUSE_WHEEL:
        found = Controls_FindName(gMouseNames, SDL_arraysize(gMouseNames), binding);
        if (found == NULL) {
            snprintf(name, size, NUMBERED_MOUSE_BUTTON, binding.code);
            return;
        }
        break;
    case BINDING_GAMEPAD_BUTTON:
    case BINDING_GAMEPAD_TRIGGER:
        found = Controls_FindName(gControllerNames, SDL_arraysize(gControllerNames), binding);
        break;
    }
    snprintf(name, size, "%s", found != NULL ? found : NONE_NAME);
}

void Controls_StyledBindingName(Binding binding, ControllerStyle style, char *name, u32 size) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gStyledNames); i++) {
        if ((gStyledNames[i].styles & STYLE(style)) && Controls_SameBinding(gStyledNames[i].binding, binding)) {
            snprintf(name, size, "%s", gStyledNames[i].name);
            return;
        }
    }
    Controls_BindingName(binding, name, size);
}

/* A mouse button past the named ones, by its number. */
static s32 Controls_ParseNumberedMouseButton(const char *name, Binding *binding) {
    s32 button;
    s32 length;

    if (SDL_sscanf(name, NUMBERED_MOUSE_BUTTON "%n", &button, &length) != 1 || name[length] != '\0' ||
        button <= SDL_BUTTON_X2 || button > MOUSE_BUTTONS_MOST) {
        return FALSE;
    }
    binding->kind = BINDING_MOUSE_BUTTON;
    binding->code = button;
    return TRUE;
}

s32 Controls_ParseKeyboardBinding(const char *name, Binding *binding) {
    SDL_Scancode scancode;

    if (SDL_strcasecmp(name, NONE_NAME) == 0) {
        binding->kind = BINDING_NONE;
        return TRUE;
    }
    if (Controls_FindBinding(gKeyNames, SDL_arraysize(gKeyNames), name, binding) ||
        Controls_FindBinding(gMouseNames, SDL_arraysize(gMouseNames), name, binding) ||
        Controls_ParseNumberedMouseButton(name, binding)) {
        return TRUE;
    }
    scancode = SDL_GetScancodeFromName(name);
    if (scancode == SDL_SCANCODE_UNKNOWN) {
        return FALSE;
    }
    binding->kind = BINDING_KEY;
    binding->code = scancode;
    return TRUE;
}

s32 Controls_ParseControllerBinding(const char *name, Binding *binding) {
    if (SDL_strcasecmp(name, NONE_NAME) == 0) {
        binding->kind = BINDING_NONE;
        return TRUE;
    }
    return Controls_FindBinding(gControllerNames, SDL_arraysize(gControllerNames), name, binding);
}
