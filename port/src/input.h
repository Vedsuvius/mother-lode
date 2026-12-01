#ifndef INPUT_H
#define INPUT_H

#include <SDL3/SDL.h>

#include "common.h"
#include "controls.h"

/* The key that opens and closes the settings menu (menu.h). Waiting for a binding, it cancels, so none can have it. */
#define MENU_KEY SDL_SCANCODE_F1
/* The key that takes a capture (capture.h), which no binding can have either. */
#define CAPTURE_KEY SDL_SCANCODE_F12

/* What a PS1 controller with sticks reports. */
typedef struct PadInput {
    u16 buttons; /* pad.h's PAD_ bits, set while a button is held */
    u8 left_x;   /* each stick axis from 0 to 255, 128 at rest; y grows downwards */
    u8 left_y;
    u8 right_x;
    u8 right_y;
} PadInput;

/* The player's controls, as the game's two readings of the controller have them (controls.h), and the port's own. */
typedef struct InputState {
    PadInput field;   /* for Mega Man's own code */
    PadInput menus;   /* for everything else */
    s32 menu;         /* held for the settings menu (menu.h): MENU_KEY, or both of a controller's sticks pressed in */
    /*
     * The menu's own, which no binding takes from it: PAD_ directions,
     * PAD_CROSS to choose, which Interact's and Confirm's keys press too,
     * and PAD_CIRCLE back.
     */
    u16 menu_buttons;
} InputState;

void Input_Init(void);

/* Controls with nothing held and the sticks centred. */
void Input_SetAtRest(InputState *state);

/*
 * Reads a game controller if one is connected, and the keyboard and mouse
 * while the window has the focus, through the settings' bindings: any of
 * them can be played with. If the mouse is used (gSettings.use_mouse), a
 * click in the window gives it to the game, until a controller takes
 * over. The game holds it, to turn with and press its buttons, while Mega
 * Man is steered (Input_NoteSteering), and lets go of it in the game's
 * menus and pause, and the port's menu, for the pointer.
 */
void Input_Read(InputState *state);

/* While the menu is open, the mouse is let go of, for the pointer. */
void Input_SetMenuOpen(s32 open);

/* The mouse's wheel turned this many whole steps, up for above 0, as SDL's events report it. */
void Input_TurnWheel(s32 steps);

/* Whether the right stick, as last read, is the mouse's push rather than a controller's. */
s32 Input_MousePushesRightStick(void);

/* Whether Strafe Left or Strafe Right was held at the last reading. */
s32 Input_StrafeHeld(void);

/*
 * The strafe a Dodge control's last press left for the game's next look
 * for a side hop, which it takes: CONTROL_STRAFE_LEFT or
 * CONTROL_STRAFE_RIGHT, or CONTROL_COUNT for none.
 */
Control Input_TakeDodge(void);

/* How far the mouse has moved, in its pixels, while the game had it, since the last call. */
void Input_TakeMouseMotion(float *right, float *down);

/*
 * The game has read the controllers for a frame: a tap of Interact, which
 * lasts one frame, ends, and the wheel's next step is pressed or let go of.
 */
void Input_GameReadControllers(void);

/*
 * Whether, in what the game last read, its Interact button is held only
 * for the Skate control, so that it starts the skates and nothing else.
 */
s32 Input_InteractButtonIsSkates(void);

/* Mega Man's code has read its controls: he is being steered, not stopped by a menu, pause or loading. */
void Input_NoteSteering(void);

/*
 * Watching for a key or button to bind: the first key, mouse button,
 * turn of the wheel, controller button or trigger pressed since the last
 * call, or since Input_StartListening.
 */
void Input_StartListening(void);
s32 Input_NextPressed(Binding *binding);

/*
 * A controller binding's name as the controller connected labels it, for
 * the menu: its face buttons as SDL reports their labels, and the rest as
 * its style of controller does (Controls_StyledBindingName); with none
 * connected, as the settings file names it.
 */
void Input_ControllerBindingName(Binding binding, char *name, u32 size);

/*
 * Notes from SDL's events whether the player is using a game controller
 * or the keyboard and mouse: whichever a key or button was last pressed
 * on, a controller's stick pushed or trigger pulled counting too, or the
 * controller once one is connected. The mouse moving doesn't count, so
 * that a nudge of it changes nothing.
 */
void Input_NoteDevice(const SDL_Event *event);

/*
 * The name of the key or controller button for one of the menu's own
 * buttons, PAD_CROSS or PAD_CIRCLE, on the device the player is using,
 * for the menu to say what its buttons do: Escape for circle, say, or a
 * PlayStation controller's Circle.
 */
void Input_MenuButtonName(u16 button, char *name, u32 size);

/* Whether the player is using a game controller, rather than the keyboard and mouse (Input_NoteDevice). */
s32 Input_UsingController(void);

/*
 * A control's binding on a game controller, or on the keyboard and mouse,
 * or BINDING_NONE: on the keyboard and mouse its first, unless only its
 * second counts now, as a key does where a mouse button doesn't, in menus.
 */
Binding Input_DeviceBinding(Control control, s32 controller);

/*
 * A control's binding on the device the player is using, or with none
 * there its binding on the other: for the game's own text to say which
 * key or button does what.
 */
Binding Input_ControlBinding(Control control);

/*
 * As Input_ControlBinding, as the game's menus and screens name it: the
 * mouse's buttons count in none of them, though the game may still hold
 * the mouse for a moment as one opens.
 */
Binding Input_MenuControlBinding(Control control);

/* How the controller connected labels its buttons, or with none how an Xbox 360 one does, or the Steam Deck. */
ControllerStyle Input_ControllerStyle(void);

/* Runs a game controller's motors: the small one on or off, the large one at a speed from 0 to 255. */
void Input_SetRumble(s32 small_motor_on, u8 large_motor_speed);

#endif /* INPUT_H */
