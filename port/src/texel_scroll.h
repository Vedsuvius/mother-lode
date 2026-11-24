#ifndef TEXEL_SCROLL_H
#define TEXEL_SCROLL_H

#include "common.h"

/*
 * Textures that scroll, as the column of light over the Abandoned Mine's
 * pedestal does: the game moves the texels of a model's polygons a little
 * each frame, so that frames drawn between the game's showed the texture
 * standing still, then jumping. The game builds each frame's packets in
 * one of two areas of RAM, in the same order, and the frame before's are
 * still in the other while a frame is drawn. A textured polygon's packet at
 * the same place there, with the same command, texture page and CLUT and
 * its corners projected from the same vertices, is the same polygon, and
 * where its corners' texels all moved the same way, its texture scrolled.
 */

/*
 * A textured polygon's corners' texels in the frame before, u and v, into
 * `before`, if its texture scrolled: the packet's command word is at
 * `command`, and the words with each of its `count` corners' position and
 * texel are `position_at` and `texel_at` words on from it.
 */
s32 TexelScroll_Before(const u32 *command, const u32 position_at[4], const u32 texel_at[4], u32 count,
                       s16 before[4][2]);

#endif /* TEXEL_SCROLL_H */
