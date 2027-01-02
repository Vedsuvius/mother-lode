#ifndef PRIMITIVE_H
#define PRIMITIVE_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

/* A primitive's tag: how many words of GPU commands follow it, in its top 8 bits, above the next one's address. */
#define TAG_LENGTH_SHIFT 24
#define PRIMITIVE_ADDRESS 0x00FFFFFF
#define PRIMITIVE_ONE_WORD 0x01000000
#define PRIMITIVE_THREE_WORDS 0x03000000
#define PRIMITIVE_FOUR_WORDS 0x04000000
#define PRIMITIVE_FIVE_WORDS 0x05000000
#define PRIMITIVE_NINE_WORDS 0x09000000
#define PRIMITIVE_TWELVE_WORDS 0x0C000000
#define PRIMITIVE_FLAT_QUAD 0x28000000
#define PRIMITIVE_TEXTURED_QUAD 0x2C000000
#define PRIMITIVE_RECTANGLE 0x60000000
#define PRIMITIVE_SPRITE 0x64000000
#define PRIMITIVE_TEXTURE_PAGE 0xE1000000
#define SPRITE_XY(x, y) (((y) << 16) | (x))
#define SPRITE_UV(u, v, clut) (((clut) << 16) | ((v) << 8) | (u))
#define SPRITE_SIZE(width, height) (((height) << 16) | (width))
#define TEXTURE_PAGE_WORDS 2
#define SPRITE_16_WORDS 4
#define RECTANGLE_WORDS 4
#define SPRITE_WORDS 5
#define SHADED_TRIANGLE_WORDS 7
#define SHADED_QUAD_WORDS 9
#define TEXTURED_QUAD_WORDS 10
#define SHADED_TEXTURED_QUAD_WORDS 13

/* A shaded quad: its tag, then each corner's colour and point. */
typedef struct {
    u32 tag;
    struct {
        u32 color;
        u32 point;
    } corners[4];
} ShadedQuad;

#endif /* PRIMITIVE_H */
