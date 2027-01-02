#ifndef CLEAR_TEXELS_H
#define CLEAR_TEXELS_H

#include "common.h"
#include "renderer.h"

/*
 * Which polygons have clear texels, which show what is behind them: the
 * ones cut out by their texture, such as tattered cloth or vines, rather
 * than solid all over. Found from a copy of what the game loads into video
 * memory, kept here, as reading it back from the host's GPU waits for all
 * the drawing before it to finish. What is drawn into video memory isn't in
 * the copy: the ground's textures, which this is for, are all loaded.
 */

/* Whether any texel a textured polygon's corners span is clear. One with a texture window is taken to have none. */
s32 ClearTexels_InPolygon(const GpuStyle *style, const GpuVertex *vertices, u32 count);

/* For gpu.c: a rectangle of video memory loaded, filled or moved, which may wrap around its edges. */
void ClearTexels_NoteLoad(s32 x, s32 y, s32 width, s32 height, const u16 *pixels);
void ClearTexels_NoteFill(s32 x, s32 y, s32 width, s32 height, u16 pixel);
void ClearTexels_NoteMove(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y);

#endif /* CLEAR_TEXELS_H */
