/*
 * Each frame, as the game reads the controllers (player_input.c), the
 * mouse's moves since the frame before become this frame's turn and tilt. The game's
 * functions that turn and tilt the player by the right stick take the
 * mouse's instead in a frame it moved, and pass them to the game's own
 * code for turning, so that what goes with a turn still does: the
 * turning animation, and the body catching up with where the player
 * faces. In a frame it didn't move, they read the stick as before. A
 * frame's turn that nothing takes, while the player can't turn, is
 * dropped, as is one in a frame the game gives the player no stick.
 *
 * The camera keeps up: following the player, it turns after it no faster
 * than 0x80 a frame (Camera_Follow), and its pitch follows the player's
 * no faster than the stick pushes it, so each is moved on with the
 * player by the mouse's angle.
 *
 * The stick turns the player with the game's own code, its turn sped up
 * by the settings' stick_turn_speed: the game's own turn is slow, at most
 * once round in about two seconds standing and four running, and much
 * slower with the stick part of the way. The title's demo turns him at the
 * game's own speed, as its recording was made.
 */
#include "mouse_look.h"

#include <math.h>
#include <stdint.h>

#include "bridge.h"
#include "camera.h"
#include "geometry.h"
#include "input.h"
#include "memory.h"
#include "native.h"
#include "object.h"
#include "player_input.h"
#include "settings.h"
#include "symbols.h"

/* The angle each of the mouse's pixels turns by at mouse_sensitivity 1, in the game's 4096ths of a turn. */
#define ANGLE_PER_PIXEL_AT_SENSITIVITY_1 0.25f

/*
 * The game overlay's functions that turn the player by the right stick,
 * and how each starts, by which the overlay is known to be there:
 * func_800CD0E4 turns it unless its unk174 is set, func_800CD354 turns it
 * and with its fourth argument sets its animation, and func_800CD158 tilts
 * it up and down.
 */
#define TURN_BY_STICK 0x800CD0E4
static const OverlayCode gTurnByStickCode = {3, 0xB38611C3};
#define TURN_AND_ANIMATE_BY_STICK 0x800CD354
static const OverlayCode gTurnAndAnimateByStickCode = {3, 0xCA864971};
#define TILT_BY_STICK 0x800CD158
static const OverlayCode gTiltByStickCode = {3, 0x836C143E};

/*
 * What those call: func_800CD414 to turn the player and func_800CD1CC to
 * tilt it, each given how fast. func_800CD1CC returns whether the player's
 * pitch is past the camera's, which func_800CD4F8 moves on towards it.
 */
#define TURN 0x800CD414
static const OverlayCode gTurnCode = {3, 0x6577811C};
#define TILT 0x800CD1CC
static const OverlayCode gTiltCode = {3, 0x595C5789};
#define MOVE_PITCH_TOWARDS 0x800CD4F8

#define PERCENT 100

/* The right stick's axes in the player's unk118, and how far all the way is. */
#define STICK_TURN 0
#define STICK_TILT 1
#define STICK_ALL_THE_WAY 0x7F

/* What the game's turning function is to do, for what is running it. */
typedef enum TurnMode {
    TURN_AS_THE_GAME_HAS_IT,
    TURN_BY_STICK_FASTER,
    TURN_BY_MOUSE
} TurnMode;

/* A pitch moved on towards another by at most `step`, kept within the pitch the player can have. */
typedef s32 (*MovePitchFunction)(Object00 *player, s32 towards, s32 pitch, s32 step);

/* The mouse's move this frame along one axis, as an angle. */
typedef struct AxisTurn {
    s32 direction;  /* 1 or -1 for the way the mouse moved along the axis this frame, or 0 if it didn't */
    s32 angle;      /* how far that turns, in 4096ths of a turn, until it is taken */
    float leftover; /* the part of a 4096th the frames before moved by, carried on */
} AxisTurn;

/* Turning to the right, and tilting up. */
static AxisTurn gTurn;
static AxisTurn gTilt;
static TurnMode gTurnMode;
/* The mouse's angle this frame along the axis being turned, in 4096ths of a turn. */
static s32 gMouseAngle;
static Camera *gGameCamera;

static void MouseLook_SetAxis(AxisTurn *axis, float pixels) {
    float angle = axis->leftover + pixels * gSettings.mouse_sensitivity * ANGLE_PER_PIXEL_AT_SENSITIVITY_1;

    axis->direction = pixels > 0.0f ? 1 : pixels < 0.0f ? -1 : 0;
    axis->angle = (s32)truncf(angle);
    axis->leftover = angle - axis->angle;
}

void MouseLook_StartFrame(void) {
    float right;
    float down;

    Input_TakeMouseMotion(&right, &down);
    MouseLook_SetAxis(&gTurn, right);
    MouseLook_SetAxis(&gTilt, -down);
}

void MouseLook_DropFrame(void) {
    gTurn = (AxisTurn){0};
    gTilt = (AxisTurn){0};
}

/* This frame's angle along an axis, which only the first call gets; FALSE if the mouse didn't move along it. */
static s32 MouseLook_TakeAngle(AxisTurn *axis, s32 *angle) {
    *angle = axis->angle;
    axis->angle = 0;
    return axis->direction != 0;
}

/* A turn's step or most, sped up by stick_turn_speed. */
static s32 MouseLook_StickSpeed(s32 speed) {
    return (speed * (s32)gSettings.stick_turn_speed + PERCENT / 2) / PERCENT;
}

/*
 * The game's function that turns the player. With the mouse it turns by the
 * whole angle at once, as if it had been turning no other way, and a camera
 * turning after the player goes with it. With the stick it goes faster.
 */
static s32 MouseLook_RunTurn(Object00 *player, s32 step, s32 most) {
    s32 way;

    if (gTurnMode == TURN_BY_MOUSE) {
        player->object.unk4A = 0;
        gCpu->registers[REGISTER_A1] = ABS(gMouseAngle);
        gCpu->registers[REGISTER_A2] = ABS(gMouseAngle);
        way = Bridge_CallReplaced(TURN);
        if (gGameCamera->mode == CAMERA_FOLLOW && gGameCamera->turning == CAMERA_TURN_AFTER_PLAYER) {
            gGameCamera->view.yaw = (gGameCamera->view.yaw + gMouseAngle) & (ANGLES - 1);
        }
        return way;
    }
    if (gTurnMode == TURN_BY_STICK_FASTER) {
        gCpu->registers[REGISTER_A1] = MouseLook_StickSpeed(step);
        gCpu->registers[REGISTER_A2] = MouseLook_StickSpeed(most);
    }
    return Bridge_CallReplaced(TURN);
}

/* The game's function that tilts the player: with the mouse, by the whole angle at once. */
static s32 MouseLook_RunTilt(Object00 *player) {
    if (gTurnMode == TURN_BY_MOUSE) {
        player->object.unk48 = 0;
        gCpu->registers[REGISTER_A1] = ABS(gMouseAngle);
        gCpu->registers[REGISTER_A2] = ABS(gMouseAngle);
    }
    return Bridge_CallReplaced(TILT);
}

/*
 * Runs the game's function at `address`, which reads an axis of the right
 * stick. If the mouse moved along it, the stick is held all the way the
 * mouse's way while it runs, so that the game does all it does for a turn
 * and the function that turns the player is given the mouse's angle.
 */
static s32 MouseLook_RunStickFunction(u32 address, Object00 *player, u32 stick, AxisTurn *axis, s32 stick_way) {
    s8 held = player->unk118[stick];
    s32 way;

    if (MouseLook_TakeAngle(axis, &gMouseAngle)) {
        player->unk118[stick] = stick_way * axis->direction * STICK_ALL_THE_WAY;
        gTurnMode = TURN_BY_MOUSE;
        way = Bridge_CallReplaced(address);
        player->unk118[stick] = held;
    } else {
        gTurnMode = axis == &gTurn && !PlayerInput_DemoIsPlaying() ? TURN_BY_STICK_FASTER : TURN_AS_THE_GAME_HAS_IT;
        way = Bridge_CallReplaced(address);
    }
    gTurnMode = TURN_AS_THE_GAME_HAS_IT;
    return way;
}

/* The game's func_800CD0E4 and func_800CD354, by the stick or the mouse. Returns the way they turned. */
static s32 MouseLook_TurnByStick(Object00 *player) {
    return MouseLook_RunStickFunction(Native_CalledAddress(), player, STICK_TURN, &gTurn, 1);
}

/*
 * The game's func_800CD158, by the stick or the mouse. With the mouse, the
 * camera's pitch is moved on towards the player's by as much as it tilted.
 * The game takes pushing the stick up as a tilt the other way. Returns
 * whether the player's pitch is past the camera's.
 */
static s32 MouseLook_TiltByStick(Object00 *player) {
    s32 moved = gTilt.direction != 0;
    s32 past_camera = MouseLook_RunStickFunction(TILT_BY_STICK, player, STICK_TILT, &gTilt, -1);

    if (moved && past_camera) {
        gGameCamera->extra_pitch = ((MovePitchFunction)(uintptr_t)MOVE_PITCH_TOWARDS)(
            player, player->object.rotation.vx, gGameCamera->extra_pitch, ABS(gMouseAngle));
    }
    return past_camera;
}

void MouseLook_Init(void) {
    gGameCamera = Memory_HostAddress(Symbols_AddressOf("gCamera"));
    Native_RegisterInOverlay(TURN_BY_STICK, NATIVE_FUNCTION(MouseLook_TurnByStick), gTurnByStickCode);
    Native_RegisterInOverlay(TURN_AND_ANIMATE_BY_STICK, NATIVE_FUNCTION(MouseLook_TurnByStick),
                             gTurnAndAnimateByStickCode);
    Native_RegisterInOverlay(TILT_BY_STICK, NATIVE_FUNCTION(MouseLook_TiltByStick), gTiltByStickCode);
    Native_RegisterInOverlay(TURN, NATIVE_FUNCTION(MouseLook_RunTurn), gTurnCode);
    Native_RegisterInOverlay(TILT, NATIVE_FUNCTION(MouseLook_RunTilt), gTiltCode);
}
