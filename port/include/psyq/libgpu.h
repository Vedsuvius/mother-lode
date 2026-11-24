#ifndef PSYQ_LIBGPU_H
#define PSYQ_LIBGPU_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

typedef struct {
    s16 x, y;
    s16 w, h;
} RECT;

typedef struct {
    RECT clip;
    s16 ofs[2];
    RECT tw;
    u16 tpage;
    u8 dtd;
    u8 dfe;
    u8 isbg;
    u8 r0, g0, b0;
    u8 unk1C[0x40];
} __attribute__((aligned(4))) DRAWENV;

typedef struct {
    RECT disp;
    u8 unk8[0x9];
    u8 isrgb24;
    u8 unk12[0x2];
} DISPENV;

typedef struct {
    u8 unk0[0x4];
    u8 r0, g0, b0, code;
    u8 unk8[0x4];
    s16 w, h;
} __attribute__((aligned(4))) TILE;

s32 ResetGraph(s32 mode);

s32 DrawSync(s32 mode);

s32 LoadImage(RECT *rect, u32 *pixels);

s32 LoadImage2(RECT *rect, u32 *pixels);

s32 StoreImage2(RECT *rect, u32 *pixels);

s32 MoveImage(RECT *rect, s32 x, s32 y);

s32 MoveImage2(RECT *rect, s32 x, s32 y);

DISPENV *PutDispEnv(DISPENV *env);

void SetDispMask(s32 mask);

u32 *ClearOTagR(u32 *ot, s32 length);

s32 ClearImage(RECT *rect, u8 r, u8 g, u8 b);

s32 ClearImage2(RECT *rect, u8 r, u8 g, u8 b);

void DrawOTagEnv(u32 *ot, DRAWENV *env);

#endif /* PSYQ_LIBGPU_H */
