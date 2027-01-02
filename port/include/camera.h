#ifndef CAMERA_H
#define CAMERA_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "object.h"
#include "psyq/libgte.h"

typedef struct {
    s16 height;
    s16 distance;
    s16 yaw;
    s16 pitch;
    s16 roll;
} CameraView;

enum {
    CAMERA_FOLLOW,
    CAMERA_GAME,
    CAMERA_MOVE
};

enum {
    CAMERA_TURN_WITH_PLAYER,
    CAMERA_TURN_AFTER_PLAYER
};

typedef struct {
    u8 unk0;
    u8 unk1;
    u8 unk2[0x2];
    u8 mode;
    u8 step;
    u8 unk6[2];
    s8 frames;
    u8 unk9[0x1];
    u8 turning;
    VECTOR target;
    u8 unk1C[0x10];
    VECTOR position;
    VECTOR previous_position;
    u8 unk4C[0x30];
    SVECTOR angles;
    u8 unk84[0x10];
    CameraView view;
    u8 unk9E[0x34];
    s16 extra_pitch;
    u8 unkD4[0x10];
} Camera;

#endif /* CAMERA_H */
