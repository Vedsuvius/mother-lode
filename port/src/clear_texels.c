#include "clear_texels.h"

#include <string.h>

#include "vram_writes.h"

/* The pixel a texel is clear at, in a CLUT or a 15-bit texture. */
#define CLEAR_PIXEL 0

/* 2^32 over the golden ratio: multiplying by it spreads similar boxes across the table. */
#define FIBONACCI_HASH 2654435761u
/* A guess at plenty: a view draws the ground with some hundreds of boxes of texels at most. */
#define BOX_BITS 11
#define BOXES_KEPT (1u << BOX_BITS)

/* A box of a texture's texels, its sides inclusive, and the CLUT they are seen through. */
typedef struct {
    u16 page_x;
    u16 page_y;
    u16 clut_x;
    u16 clut_y;
    u16 depth;
    u16 left;
    u16 top;
    u16 right;
    u16 bottom;
} TexelBox;

/* What was found of a box: as of which write to video memory (vram_writes.h), and as of which change to the copy. */
typedef struct {
    TexelBox box;
    s32 has_clear;
    u32 write;
    u32 change; /* 0 if nothing is kept here */
} FoundBox;

static u16 gPixels[VRAM_HEIGHT][VRAM_WIDTH];
/* How many times the copy has changed, from 1, so that boxes needn't be looked into again until it has. */
static u32 gChanges = 1;
/* Boxes looked into, each in the one place its hash gives it. */
static FoundBox gFound[BOXES_KEPT];

static u16 *ClearTexels_Pixel(s32 x, s32 y) {
    return &gPixels[y % VRAM_HEIGHT][x % VRAM_WIDTH];
}

void ClearTexels_NoteLoad(s32 x, s32 y, s32 width, s32 height, const u16 *pixels) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            *ClearTexels_Pixel(x + column, y + row) = *pixels++;
        }
    }
    gChanges++;
}

void ClearTexels_NoteFill(s32 x, s32 y, s32 width, s32 height, u16 pixel) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            *ClearTexels_Pixel(x + column, y + row) = pixel;
        }
    }
    gChanges++;
}

void ClearTexels_NoteMove(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            *ClearTexels_Pixel(x + column, y + row) = *ClearTexels_Pixel(from_x + column, from_y + row);
        }
    }
    gChanges++;
}

/* How many texels a pixel of video memory holds, at a texture depth. */
static s32 ClearTexels_PerPixel(u32 depth) {
    if (depth == DEPTH_4_BIT) {
        return 4;
    }
    return depth == DEPTH_8_BIT ? 2 : 1;
}

static s32 ClearTexels_IsClear(const TexelBox *box, s32 u, s32 v) {
    s32 per_pixel = ClearTexels_PerPixel(box->depth);
    s32 texel_bits = 16 / per_pixel;
    u16 pixel = *ClearTexels_Pixel(box->page_x + u / per_pixel, box->page_y + v);
    u32 entry;

    if (per_pixel == 1) {
        return pixel == CLEAR_PIXEL;
    }
    entry = (pixel >> (u % per_pixel * texel_bits)) & ((1u << texel_bits) - 1);
    return *ClearTexels_Pixel(box->clut_x + entry, box->clut_y) == CLEAR_PIXEL;
}

static s32 ClearTexels_InBox(const TexelBox *box) {
    s32 u;
    s32 v;

    for (v = box->top; v <= box->bottom; v++) {
        for (u = box->left; u <= box->right; u++) {
            if (ClearTexels_IsClear(box, u, v)) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/* Whether the texels of a box, or their CLUT, were written to since the write numbered `write`. */
static s32 ClearTexels_Written(const TexelBox *box, u32 write) {
    s32 per_pixel = ClearTexels_PerPixel(box->depth);
    s32 first = box->left / per_pixel;
    s32 across = box->right / per_pixel - first + 1;

    return VramWrites_Since(box->page_x + first, box->page_y + box->top, across, box->bottom - box->top + 1, write)
        || (per_pixel > 1 && VramWrites_Since(box->clut_x, box->clut_y, 1 << (16 / per_pixel), 1, write));
}

/* Where what was found of a box is kept. */
static FoundBox *ClearTexels_Place(const TexelBox *box) {
    const u16 *fields = (const u16 *)box;
    u32 hash = 0;
    u32 i;

    for (i = 0; i < sizeof(*box) / sizeof(*fields); i++) {
        hash = (hash ^ fields[i]) * FIBONACCI_HASH;
    }
    return &gFound[hash >> (32 - BOX_BITS)];
}

static TexelBox ClearTexels_Box(const GpuStyle *style, const GpuVertex *vertices, u32 count) {
    TexelBox box = {style->page_x, style->page_y, style->clut_x, style->clut_y, style->texture_depth,
                    vertices[0].u, vertices[0].v, vertices[0].u, vertices[0].v};
    u32 i;

    for (i = 1; i < count; i++) {
        box.left = MIN(box.left, vertices[i].u);
        box.top = MIN(box.top, vertices[i].v);
        box.right = MAX(box.right, vertices[i].u);
        box.bottom = MAX(box.bottom, vertices[i].v);
    }
    return box;
}

s32 ClearTexels_InPolygon(const GpuStyle *style, const GpuVertex *vertices, u32 count) {
    TexelBox box;
    FoundBox *found;

    if (!style->textured || style->window_mask_x != 0 || style->window_mask_y != 0) {
        return FALSE;
    }
    box = ClearTexels_Box(style, vertices, count);
    found = ClearTexels_Place(&box);
    if (found->change == 0 || memcmp(&found->box, &box, sizeof(box)) != 0
        || (found->change != gChanges && ClearTexels_Written(&box, found->write))) {
        found->box = box;
        found->has_clear = ClearTexels_InBox(&box);
    }
    found->write = VramWrites_Count();
    found->change = gChanges;
    return found->has_clear;
}
