#ifndef PART_MOTION_H
#define PART_MOTION_H

#include "common.h"
#include "gpu.h"

/*
 * How a part of a frame moved since the frame before: the packets one
 * function of the game's drew into the frame being built, from the
 * primitive it started at up to the one after its last, as a gauge of the
 * HUD is drawn (hud.h). If the frame before drew the part with the same
 * commands, which only their points tell apart, each place it holds, a
 * vertex's or a corner of the drawing area, is kept with where it was then
 * (screen_motion.h), so that frames drawn between the game's move what
 * moved part of the way, as when a gauge slides in or its bar grows, or a
 * map scrolls.
 */

/* The most words of commands a part can have to be followed: the Flutter's island map's tiles take 264. */
#define PART_WORDS_MOST 512

/* The game's frames each part's drawing is kept for: this one and the one before. */
#define PART_FRAMES_KEPT 2

/* A word of a part as drawn: what it holds, and the point it holds, if any, from the frame's corner. */
typedef struct {
    GpuWord kind;
    u32 word;
    s32 x;
    s32 y;
} PartWord;

/* A part as a frame of the game's drew it: the function that did, and its packets' commands. */
typedef struct {
    u16 frame;
    u32 drawer;
    u32 count;
    PartWord words[PART_WORDS_MOST];
} PartDrawn;

/* A part as this frame drew it and as the one before did, by the lowest bit of the frame's count. */
typedef struct {
    PartDrawn frames[PART_FRAMES_KEPT];
} PartHistory;

/* Finds the game's display buffers, whose drawing offsets parts' points are measured from. */
void PartMotion_Init(void);

/*
 * The part `drawer` drew into the frame being built, from the game's
 * address `start` up to `end`, is kept in `history` and followed from the
 * frame before.
 */
void PartMotion_Follow(PartHistory *history, u32 drawer, u32 start, u32 end);

#endif /* PART_MOTION_H */
