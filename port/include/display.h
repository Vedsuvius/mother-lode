#ifndef DISPLAY_H
#define DISPLAY_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "psyq/libgpu.h"

#define DISPLAY_LAYERS 8
#define DISPLAY_OT_WORLD 4

typedef struct {
    DISPENV disp;
    DRAWENV draw;
    u32 ot[DISPLAY_LAYERS];
} DisplayBuffer;

#define SCREEN_WIDTH 320
#define FADE_IDLE 0 /* Fade.direction while no fade runs */
#define FADE_OUT -1

enum {
    FADE_KIND_PLAIN_SUBTRACTED,
    FADE_KIND_PLAIN_ADDED,
    FADE_KIND_FLOOD,
    FADE_KIND_SWIRL,
    FADE_KIND_RING_OUT,
    FADE_KIND_RING_IN,
    FADE_KIND_BANDS,
    FADE_KIND_WIPE_ACROSS,
    FADE_KIND_WIPE_DOWN,
    FADE_KIND_WIPE_BOX
};

enum {
    PLAIN_FADE_IN,
    PLAIN_FADE_OUT,
    PLAIN_FADE_WAIT
};

enum {
    EFFECT_STEP_BEGIN,
    EFFECT_STEP_FRAME,
    EFFECT_STEP_END
};

enum {
    EFFECT_SET_UP,
    EFFECT_RUN
};

typedef struct {
    s8 kind;
    s8 step;
    s8 stage;
    u8 unk3[0x1];
    s8 frames;
    u8 unk5[0x3];
    s8 drawn;
    s8 direction;
    u8 unkA[0x2];
    s16 speed;
    u8 unkE[0x2];
    s16 mode;
    u8 unk12[0x2];
} Fade;

#endif /* DISPLAY_H */
