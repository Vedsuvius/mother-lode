#ifndef SETTINGS_H
#define SETTINGS_H

#include "common.h"
#include "controls.h"
#include "platform.h"

/*
 * The player's settings, kept in a file that the port reads when it starts
 * and rewrites whenever one changes. Without the file, as on the first run,
 * the port starts with what suits the computer, and writes that.
 */

/* resolution_scale's value for drawing at enough times the PS1's resolution to fill the window. */
#define RESOLUTION_SCALE_AUTOMATIC 0
/* The most samples msaa can be: GPUs keep 1, 2, 4 or 8 samples of a pixel. */
#define MSAA_MAX 8
/* How fast the mouse turns, from 1 to MOUSE_SENSITIVITY_MAX (see mouse_look.c). */
#define MOUSE_SENSITIVITY_MAX 10
/*
 * How fast a controller's stick turns, as a percentage of the game's own
 * speed, from 100 to STICK_TURN_SPEED_MAX (see mouse_look.c), which the
 * menu steps through by STICK_TURN_SPEED_STEP.
 */
#define STICK_TURN_SPEED_GAME 100
#define STICK_TURN_SPEED_MAX 300
#define STICK_TURN_SPEED_STEP 25

/*
 * fps_cap's choices, in the menu's order: the game's own frames, 30 a
 * second in the field, with none drawn between them; at most 60, 144 or
 * 165 pictures a second; as many as the monitor shows; or as many as can
 * be drawn while the game waits, without vsync (see window.h). Each but
 * the first draws pictures between the game's frames (interpolation.h).
 */
typedef enum FpsCap {
    FPS_CAP_30,
    FPS_CAP_60,
    FPS_CAP_144,
    FPS_CAP_165,
    FPS_CAP_DISPLAY,
    FPS_CAP_UNLIMITED,
    FPS_CAP_COUNT
} FpsCap;

typedef struct Settings {
    char disc_image[PLATFORM_PATH_SIZE]; /* the disc image chosen to play, or empty (see disc_choice.h) */
    u32 resolution_scale;       /* how many times the PS1's resolution to draw at, or RESOLUTION_SCALE_AUTOMATIC */
    s32 true_color;             /* see Gpu_SetTrueColor */
    s32 precise_geometry;       /* see Gpu_SetPreciseGeometry */
    s32 supersampling;          /* see Gpu_SetSupersampling */
    u32 msaa;                   /* samples of each pixel: 1, 2, 4 or MSAA_MAX (see Gpu_SetMultisampling) */
    s32 bilinear_filtering;     /* see Gpu_SetBilinearFiltering */
    s32 widescreen;             /* to fill a window wider than the TV's shape, showing more of the scene (see video.c) */
    s32 full_detail_models;     /* see ModelDetail_SetFull */
    s32 extended_draw_distance; /* see DrawDistance_SetExtended */
    s32 fast_loading;           /* see fast_loading.h */
    s32 camera_collision;       /* see camera_collision.h */
    FpsCap fps_cap;             /* how many pictures to show a second, and whether between the game's frames */
    s32 show_fps;               /* to show how many pictures the window shows a second (see fps_counter.h) */
    s32 fullscreen;
    ControlScheme control_scheme; /* the keyboard's bindings, and use_mouse, that Reset controls puts back */
    Binding bindings[CONTROL_COUNT][COLUMN_COUNT];
    s32 use_mouse; /* whether a click gives the game the mouse (see Input_Read) */
    u32 mouse_sensitivity;
    u32 stick_turn_speed;
} Settings;

extern Settings gSettings;

/* Whether the computer is a Steam Deck, which the port sets itself up for. */
s32 Settings_IsSteamDeck(void);

/* Reads the settings from a file, or makes it. A setting the port doesn't have, or can't have, stops it. */
void Settings_Load(const char *path);

void Settings_Save(void);

/* Remembers the disc image chosen, and saves it with the rest. */
void Settings_SetDiscImage(const char *path);

/*
 * Changing a setting, as the settings menu does, saves them all.
 * Settings with several values step through them, a step of 1 to the next
 * and -1 to the one before, going round from the last to the first.
 */
void Settings_Toggle(s32 *setting);
void Settings_StepResolutionScale(s32 step);
void Settings_StepMsaa(s32 step);
void Settings_StepFpsCap(s32 step);
void Settings_StepMouseSensitivity(s32 step);
void Settings_StepStickTurnSpeed(s32 step);
/* Changing the control scheme puts the keyboard's bindings, and whether the mouse is used, back as it has them. */
void Settings_StepControlScheme(s32 step);

/*
 * Binds a control in a column, taking the binding from any other control
 * that had it on the same device and for the same reading of the
 * controller (Controls_Overlap), so that a key or button does one thing
 * there.
 */
void Settings_Bind(Control control, BindingColumn column, Binding binding);
void Settings_ResetControls(void);

#endif /* SETTINGS_H */
