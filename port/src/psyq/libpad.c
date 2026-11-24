/*
 * The port's replacements for libpad. Both ports always have a DualShock
 * in its analog mode, played with the host's controls: port 1 with the
 * menus' reading of them, port 2 with the field's (player_input.c). Each
 * vblank, as libpad does, what the controllers send is put in the buffers
 * the game gave PadInitDirect. Only port 1's motors run.
 */
#include "psyq/libpad.h"

#include "input.h"
#include "menu.h"
#include "pad.h"
#include "psyq/replacements.h"

/* A receive buffer: a status byte, the controller's ID, its buttons (a clear bit held), then its sticks. */
#define STATUS_CONNECTED 0x00
/* The ID of a DualShock in analog mode: type 7, with three halfwords of data. */
#define ID_ANALOG 0x73
#define BUFFER_STATUS 0
#define BUFFER_ID 1
#define BUFFER_BUTTONS 2
#define BUFFER_RIGHT_X 4
#define BUFFER_RIGHT_Y 5
#define BUFFER_LEFT_X 6
#define BUFFER_LEFT_Y 7

/* What PadInfoMode gives for a DualShock in analog mode: its current type and the one it can switch to. */
#define TYPE_ANALOG 7

/* PadSetAct's data: the small motor (on if not 0), then the large motor's speed. */
#define ACTUATOR_SMALL 0
#define ACTUATOR_LARGE 1
#define ACTUATOR_COUNT 2

static u8 *gPort1Buffer;
static u8 *gPort2Buffer;
static u8 *gPort1Actuators;
static s32 gStarted;

void PadInitDirect(u8 *pad1, u8 *pad2) {
    gPort1Buffer = pad1;
    gPort2Buffer = pad2;
}

void PadStartCom(void) {
    gStarted = TRUE;
}

s32 PadGetState(s32 port) {
    return PadStateStable;
}

s32 PadInfoMode(s32 port, s32 term, s32 offs) {
    return term == InfoModeCurID || term == InfoModeCurExID ? TYPE_ANALOG : 0;
}

s32 PadSetMainMode(s32 port, s32 offs, s32 lock) {
    return TRUE;
}

void PadSetAct(s32 port, u8 *data, s32 len) {
    if (port == PAD_PORT_1 && len >= ACTUATOR_COUNT) {
        gPort1Actuators = data;
    }
}

s32 PadSetActAlign(s32 port, u8 *data) {
    return TRUE;
}

static void Libpad_Send(u8 *buffer, const PadInput *pad) {
    u16 released = ~pad->buttons;

    buffer[BUFFER_STATUS] = STATUS_CONNECTED;
    buffer[BUFFER_ID] = ID_ANALOG;
    buffer[BUFFER_BUTTONS] = released;
    buffer[BUFFER_BUTTONS + 1] = released >> 8;
    buffer[BUFFER_RIGHT_X] = pad->right_x;
    buffer[BUFFER_RIGHT_Y] = pad->right_y;
    buffer[BUFFER_LEFT_X] = pad->left_x;
    buffer[BUFFER_LEFT_Y] = pad->left_y;
}

void Libpad_Update(void) {
    InputState input;

    Input_Read(&input);
    /* The settings menu has the controls while it is open, from before the game reads the controller. */
    Menu_Update(&input);
    if (!gStarted) {
        return;
    }
    Libpad_Send(gPort1Buffer, &input.menus);
    Libpad_Send(gPort2Buffer, &input.field);

    if (gPort1Actuators != NULL) {
        Input_SetRumble(gPort1Actuators[ACTUATOR_SMALL] != 0, gPort1Actuators[ACTUATOR_LARGE]);
    }
}
