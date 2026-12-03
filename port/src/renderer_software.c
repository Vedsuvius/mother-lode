/*
 * The software renderer: the GPU's drawing done pixel by pixel, as psx-spx
 * documents the hardware: triangles and rectangles, flat or gouraud-shaded,
 * textured from 4-, 8- or 15-bit texture pages, with semi-transparency,
 * dithering, a drawing area, a texture window and mask bits. Each frame, its
 * video memory is put in an OpenGL texture to be shown.
 */
#include "renderer.h"

#include "gl.h"
#include "gpu.h"

/* Colours in commands have 8 bits a channel; the GPU keeps the top 5. */
#define COLOR_8_BIT_MAX 255
#define COLOR_8_TO_5_SHIFT 3
/* A texel times a colour, over this, is the modulated texel: colour 128 leaves it as it is. */
#define MODULATION_SHIFT 7

static u16 gVram[VRAM_HEIGHT][VRAM_WIDTH];
static GLuint gTexture;

/* A texel of the style's texture page, or 0, which is never drawn. */
static u16 Software_Texel(const GpuStyle *style, u32 u, u32 v) {
    u32 y;
    u16 word;
    u32 index;

    u = ((u & 0xFF) & ~style->window_mask_x) | (style->window_offset_x & style->window_mask_x);
    v = ((v & 0xFF) & ~style->window_mask_y) | (style->window_offset_y & style->window_mask_y);
    y = (style->page_y + v) % VRAM_HEIGHT;

    switch (style->texture_depth) {
    case DEPTH_4_BIT:
        word = gVram[y][(style->page_x + u / 4) % VRAM_WIDTH];
        index = (word >> (u % 4 * 4)) & 0xF;
        break;
    case DEPTH_8_BIT:
        word = gVram[y][(style->page_x + u / 2) % VRAM_WIDTH];
        index = (word >> (u % 2 * 8)) & 0xFF;
        break;
    default:
        return gVram[y][(style->page_x + u) % VRAM_WIDTH];
    }
    return gVram[style->clut_y][(style->clut_x + index) % VRAM_WIDTH];
}

static s32 Software_Clamp(s32 value, s32 maximum) {
    if (value < 0) {
        return 0;
    }
    return value > maximum ? maximum : value;
}

static u32 Software_Channel(u16 pixel, u32 shift) {
    return (pixel >> shift) & CHANNEL_MAX;
}

/* Mixes a pixel with the one behind it, channel by channel. */
static u16 Software_Blend(u16 back, u16 front, u32 semi_mode) {
    u16 result = 0;
    u32 shift;

    for (shift = 0; shift <= BLUE_SHIFT; shift += CHANNEL_BITS) {
        s32 b = Software_Channel(back, shift);
        s32 f = Software_Channel(front, shift);
        s32 mixed;

        switch (semi_mode) {
        case SEMI_HALF:
            mixed = (b + f) / 2;
            break;
        case SEMI_ADD:
            mixed = b + f;
            break;
        case SEMI_SUBTRACT:
            mixed = b - f;
            break;
        default: /* SEMI_QUARTER, the last */
            mixed = b + f / 4;
            break;
        }
        result |= Software_Clamp(mixed, CHANNEL_MAX) << shift;
    }
    return result;
}

/* An 8-bit-per-channel value down to the GPU's 5 bits, dithered if the primitive is. */
static u32 Software_To5Bits(s32 value, const GpuStyle *style, s32 x, s32 y) {
    if (style->dithered) {
        value += gGpuDither[y & 3][x & 3];
    }
    return Software_Clamp(value, COLOR_8_BIT_MAX) >> COLOR_8_TO_5_SHIFT;
}

/* A channel of a texel modulated by a colour's: its 5 bits times the colour's 8, over 128, as an 8-bit value. */
static u32 Software_Modulate(u16 texel, u32 shift, s32 color, const GpuStyle *style, s32 x, s32 y) {
    return Software_To5Bits((Software_Channel(texel, shift) * color) >> (MODULATION_SHIFT - COLOR_8_TO_5_SHIFT), style,
                            x, y);
}

/*
 * Draws one pixel of a primitive, of colour (r, g, b) with 8 bits a channel
 * and, if it is textured, of texel (u, v).
 */
static void Software_Plot(s32 x, s32 y, s32 r, s32 g, s32 b, s32 u, s32 v, const GpuStyle *style) {
    u16 *destination = &gVram[y][x];
    u16 pixel;
    s32 blend = style->semi_transparent;

    if (style->check_mask && (*destination & PIXEL_MASK_BIT)) {
        return;
    }

    if (style->textured) {
        u16 texel = Software_Texel(style, u, v);

        if (texel == 0) {
            return;
        }
        /* A textured primitive is only semi-transparent where its texels have the mask bit set. */
        blend = blend && (texel & PIXEL_MASK_BIT);
        if (style->raw_texture) {
            pixel = texel;
        } else {
            pixel = Software_Modulate(texel, 0, r, style, x, y)
                  | Software_Modulate(texel, GREEN_SHIFT, g, style, x, y) << GREEN_SHIFT
                  | Software_Modulate(texel, BLUE_SHIFT, b, style, x, y) << BLUE_SHIFT
                  | (texel & PIXEL_MASK_BIT);
        }
    } else {
        pixel = Software_To5Bits(r, style, x, y)
              | Software_To5Bits(g, style, x, y) << GREEN_SHIFT
              | Software_To5Bits(b, style, x, y) << BLUE_SHIFT;
    }

    if (blend) {
        pixel = Software_Blend(*destination, pixel, style->semi_mode) | (pixel & PIXEL_MASK_BIT);
    }
    if (style->set_mask) {
        pixel |= PIXEL_MASK_BIT;
    }
    *destination = pixel;
}

static s32 Software_InDrawingArea(const GpuStyle *style, s32 x, s32 y) {
    return x >= style->area_left && x <= style->area_right && y >= style->area_top && y <= style->area_bottom;
}

/* Twice the signed area of the triangle a, b, p: which side of the edge a to b p is on. */
static s32 Software_Edge(const GpuVertex *a, const GpuVertex *b, s32 x, s32 y) {
    return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);
}

/*
 * Pixels exactly on an edge are drawn only for top and left edges, so that
 * triangles sharing an edge don't both draw it. With the vertices in the
 * order that makes the area positive, a top edge runs right along a row and
 * a left edge runs up.
 */
static s32 Software_EdgeBias(const GpuVertex *a, const GpuVertex *b) {
    s32 is_top = a->y == b->y && b->x > a->x;
    s32 is_left = b->y < a->y;

    return is_top || is_left ? 0 : -1;
}

/* An attribute's change per pixel across and down a triangle, from its value at each vertex. */
typedef struct Gradient {
    float start; /* at the first vertex */
    float per_x;
    float per_y;
} Gradient;

static Gradient Software_Gradient(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2, s32 a0, s32 a1, s32 a2,
                                  float area) {
    Gradient gradient;

    gradient.start = a0;
    gradient.per_x = ((a1 - a0) * (float)(v2->y - v0->y) - (a2 - a0) * (float)(v1->y - v0->y)) / area;
    gradient.per_y = ((a2 - a0) * (float)(v1->x - v0->x) - (a1 - a0) * (float)(v2->x - v0->x)) / area;
    return gradient;
}

static s32 Software_At(const Gradient *gradient, const GpuVertex *origin, s32 x, s32 y) {
    return gradient->start + gradient->per_x * (x - origin->x) + gradient->per_y * (y - origin->y);
}

/* The PS1 draws each pixel whose top left corner is inside the triangle. */
static void Software_DrawTriangle(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2,
                                  const GpuStyle *style) {
    s32 area = Software_Edge(v0, v1, v2->x, v2->y);
    GpuBounds bounds;
    s32 bias0;
    s32 bias1;
    s32 bias2;
    Gradient r, g, b, u, v;
    s32 x;
    s32 y;

    if (area == 0) {
        return;
    }
    if (area < 0) {
        const GpuVertex *swap = v1;

        v1 = v2;
        v2 = swap;
        area = -area;
    }

    bounds = Gpu_TriangleBounds(v0, v1, v2);
    bounds.left = MAX(bounds.left, style->area_left);
    bounds.right = MIN(bounds.right, style->area_right);
    bounds.top = MAX(bounds.top, style->area_top);
    bounds.bottom = MIN(bounds.bottom, style->area_bottom);

    bias0 = Software_EdgeBias(v1, v2);
    bias1 = Software_EdgeBias(v2, v0);
    bias2 = Software_EdgeBias(v0, v1);
    r = Software_Gradient(v0, v1, v2, v0->r, v1->r, v2->r, area);
    g = Software_Gradient(v0, v1, v2, v0->g, v1->g, v2->g, area);
    b = Software_Gradient(v0, v1, v2, v0->b, v1->b, v2->b, area);
    u = Software_Gradient(v0, v1, v2, v0->u, v1->u, v2->u, area);
    v = Software_Gradient(v0, v1, v2, v0->v, v1->v, v2->v, area);

    for (y = bounds.top; y <= bounds.bottom; y++) {
        for (x = bounds.left; x <= bounds.right; x++) {
            if (Software_Edge(v1, v2, x, y) + bias0 < 0 || Software_Edge(v2, v0, x, y) + bias1 < 0
                || Software_Edge(v0, v1, x, y) + bias2 < 0) {
                continue;
            }
            Software_Plot(x, y, Software_At(&r, v0, x, y), Software_At(&g, v0, x, y), Software_At(&b, v0, x, y),
                          Software_At(&u, v0, x, y), Software_At(&v, v0, x, y), style);
        }
    }
}

static void Software_DrawRectangle(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style) {
    s32 x;
    s32 y;

    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            if (Software_InDrawingArea(style, corner->x + x, corner->y + y)) {
                Software_Plot(corner->x + x, corner->y + y, corner->r, corner->g, corner->b,
                              corner->u + x, corner->v + y, style);
            }
        }
    }
}

static void Software_Fill(s32 x, s32 y, s32 width, s32 height, u16 pixel) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            gVram[(y + row) % VRAM_HEIGHT][(x + column) % VRAM_WIDTH] = pixel;
        }
    }
}

static void Software_LoadImage(s32 x, s32 y, s32 width, s32 height, const u16 *pixels) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            gVram[(y + row) % VRAM_HEIGHT][(x + column) % VRAM_WIDTH] = *pixels++;
        }
    }
}

static void Software_StoreImage(s32 x, s32 y, s32 width, s32 height, u16 *pixels) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            *pixels++ = gVram[(y + row) % VRAM_HEIGHT][(x + column) % VRAM_WIDTH];
        }
    }
}

static void Software_MoveImage(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y, s32 set_mask,
                               s32 check_mask) {
    s32 row;
    s32 column;

    for (row = 0; row < height; row++) {
        for (column = 0; column < width; column++) {
            u16 *destination = &gVram[(y + row) % VRAM_HEIGHT][(x + column) % VRAM_WIDTH];
            u16 pixel = gVram[(from_y + row) % VRAM_HEIGHT][(from_x + column) % VRAM_WIDTH];

            if (check_mask && (*destination & PIXEL_MASK_BIT)) {
                continue;
            }
            *destination = set_mask ? pixel | PIXEL_MASK_BIT : pixel;
        }
    }
}

static void Software_Init(void) {
    gTexture = Gl_CreateTexture(VRAM_WIDTH, VRAM_HEIGHT);
}

/* It draws only at the PS1's resolution. */
static u32 Software_ResolutionScale(void) {
    return 1;
}

/* All of video memory goes into the texture, which only this changes. */
static GpuFrame Software_KeepDisplay(s32 x, s32 y, s32 width, s32 height) {
    GpuFrame frame = {gTexture, Software_ResolutionScale(), x, y};

    gGl.BindTexture(GL_TEXTURE_2D, gTexture);
    gGl.PixelStorei(GL_UNPACK_ALIGNMENT, sizeof(gVram[0][0]));
    gGl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, VRAM_WIDTH, VRAM_HEIGHT, GL_RGBA, GL_UNSIGNED_SHORT_1_5_5_5_REV, gVram);
    return frame;
}

const Renderer gSoftwareRenderer = {
    "software",
    Software_Init,
    Software_DrawTriangle,
    Software_DrawRectangle,
    Software_Fill,
    Software_LoadImage,
    Software_StoreImage,
    Software_MoveImage,
    Software_ResolutionScale,
    Software_KeepDisplay,
    /* It draws only video memory, as the hardware does. */
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
};
