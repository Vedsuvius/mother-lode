#ifndef RENDERER_H
#define RENDERER_H

#include "common.h"
#include "gpu.h"

/*
 * What the GPU's renderers draw: gpu.c decodes the GP0 commands into these
 * primitives and transfers, and the renderer drawing now draws them into
 * video memory of its own. The OpenGL renderer draws with the host's GPU.
 * A development build also has the software renderer, which follows the
 * hardware pixel by pixel; switching from one to the other hands video
 * memory over.
 *
 * Rectangles of video memory given to the transfers wrap around its right
 * and bottom edges, as the hardware's do.
 */

/* Video memory's pixels: three 5-bit channels, red lowest, and the mask bit. */
#define PIXEL_MASK_BIT 0x8000
#define CHANNEL_MAX 31
#define CHANNEL_BITS 5
#define GREEN_SHIFT 5
#define BLUE_SHIFT 10

/* Texture depths. The last, 3, is reserved, and works as 15 bits. */
#define DEPTH_4_BIT 0
#define DEPTH_8_BIT 1
#define DEPTH_15_BIT 2

/* Semi-transparency modes: how a pixel F mixes with the one behind it, B. */
#define SEMI_HALF 0     /* B/2 + F/2 */
#define SEMI_ADD 1      /* B + F */
#define SEMI_SUBTRACT 2 /* B - F */
#define SEMI_QUARTER 3  /* B + F/4 */

/* The 4 by 4 pattern of offsets the GPU adds to 8-bit colours before it drops their low 3 bits, by row. */
extern const s32 gGpuDither[4][4];

typedef struct GpuVertex {
    s32 x; /* in video memory, the drawing offset added */
    s32 y;
    s32 r; /* 8 bits a channel */
    s32 g;
    s32 b;
    s32 u; /* the texel, in the texture page */
    s32 v;
    s32 projected; /* the GTE projected it, as it does a 3D scene's corners */
    /*
     * Where the GTE really put the vertex, before rounding, or would have
     * but for its limits, if that is known (see precision.h): its depth is
     * then negative behind the camera.
     */
    s32 precise;
    float precise_x; /* in video memory, the drawing offset added */
    float precise_y;
    float depth; /* how far from the camera, as the GTE's SZ */
    s32 on_surface; /* it lies on a surface of the world, as its record has it (precision.h) */
} GpuVertex;

/* The pixels a primitive may cover, inclusive. */
typedef struct GpuBounds {
    s32 left;
    s32 top;
    s32 right;
    s32 bottom;
} GpuBounds;

/* How a primitive is drawn: everything about it but its vertices. */
typedef struct GpuStyle {
    s32 textured;
    s32 raw_texture; /* the texture isn't modulated by the colour */
    s32 semi_transparent;
    s32 dithered;
    u32 semi_mode;
    u32 texture_depth;
    u32 page_x; /* the texture page's top left, in video memory */
    u32 page_y;
    u32 clut_x; /* the CLUT's first entry, in video memory */
    u32 clut_y;
    u32 window_mask_x; /* the texture window, in pixels */
    u32 window_mask_y;
    u32 window_offset_x;
    u32 window_offset_y;
    s32 area_left; /* the drawing area, inclusive */
    s32 area_top;
    s32 area_right;
    s32 area_bottom;
    /*
     * Where the drawing area was in the frame before, for frames drawn
     * between the game's (interpolation.h): where it is, but for one that
     * moved, as the town's minimap's does as it slides in. The renderers
     * don't use it.
     */
    GpuBounds area_before;
    s32 set_mask;   /* each pixel drawn gets its mask bit set */
    s32 check_mask; /* pixels with their mask bit set aren't drawn over */
    /*
     * Positions are drawn scaled across by horizontal_scale toward
     * horizontal_middle, and the drawing area with them if squeeze_area is
     * set: 1 but for widescreen (widescreen.h). The software renderer draws
     * everything at 1. With own_middle set, horizontal_middle is the middle
     * of what is drawn, which moves with it; otherwise it is a place on the
     * screen.
     */
    float horizontal_scale;
    float horizontal_middle;
    s32 squeeze_area;
    s32 own_middle;
    /* a model's polygon, drawn over all drawn before it, the world too (Interpolation_NoteModelCopied) */
    s32 in_front;
    /* a polygon of the area's ground, its cells or tiles (ground_packets.h), but a tile's back face (gpu.c) */
    s32 of_ground;
    /* a polygon of the ground's cut out by its texture, parts of which are clear (clear_texels.h) */
    s32 cut_out;
    /* a polygon of Mega Man's model (silhouette.h) */
    s32 of_player;
} GpuStyle;

GpuBounds Gpu_TriangleBounds(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2);

/*
 * Each renderer leaves video memory in an OpenGL texture for the window to
 * show (video.c), at its size times the resolution scale, as OpenGL's
 * GL_UNSIGNED_SHORT_1_5_5_5_REV format puts pixels in one: its red, green
 * and blue hold each pixel's 5-bit channels, as fractions of 31, and its
 * alpha the mask bit. The OpenGL renderer reads its textures from it too.
 * Shaders that read it start with this: GLSL's version, video memory's size,
 * the scale, VramSquarePixel, which reads one of the square of pixels a
 * pixel at the PS1's resolution is drawn as, as its 16 bits, and
 * VramPixel, which reads the one in the middle; both wrap around video
 * memory's edges. It uses gl.h, which only files that use it include.
 */
#define GLSL_VRAM_PREAMBLE                                                         \
    "#version 330 core\n"                                                          \
    GLSL_DEFINE(VRAM_WIDTH)                                                        \
    GLSL_DEFINE(VRAM_HEIGHT)                                                       \
    "uniform int vram_scale;\n"                                                    \
    "uint VramSquarePixel(sampler2D vram, int x, int y, ivec2 in_square) {\n"      \
    "    ivec2 pixel = ivec2(x % VRAM_WIDTH, y % VRAM_HEIGHT);\n"                  \
    "    vec4 channels = texelFetch(vram, pixel * vram_scale + in_square, 0);\n"   \
    "    uvec4 fields = uvec4(round(channels * vec4(31.0, 31.0, 31.0, 1.0)));\n"   \
    "    return fields.r | fields.g << 5 | fields.b << 10 | fields.a << 15;\n"     \
    "}\n"                                                                          \
    "uint VramPixel(sampler2D vram, int x, int y) {\n"                             \
    "    return VramSquarePixel(vram, x, y, ivec2(vram_scale / 2));\n"             \
    "}\n"

/*
 * How many pictures' starts a renderer keeps (keep_picture_start): for the
 * frame shown, the one the game has flipped the display to late in a
 * field, shown from the next vblank (video.h), and the one it draws
 * straight after flipping.
 */
#define RENDERER_PICTURE_SLOTS 3

/*
 * How many sets of kept triangles a renderer has (start_keeping): one for
 * each frame the smooth motion keeps (interpolation.c) and one for what of
 * the frame before fills past the frame shown's edges, and how many
 * triangles a set holds: more than twice what the busiest view seen draws
 * (see interpolation.c's OPERATIONS_MOST).
 */
#define RENDERER_KEPT_SETS (RENDERER_PICTURE_SLOTS + 2)
#define RENDERER_KEPT_TRIANGLES 49152

/* How many of a set's triangles a kept rectangle is (keep_rectangle). */
#define RENDERER_RECTANGLE_TRIANGLES 2

/* How a corner of a kept triangle moves between the game's frames. */
typedef enum KeptMotion {
    KEPT_IN_WORLD,  /* between places in the world, as cameras see them */
    KEPT_IN_VIEW,   /* between places in a view */
    KEPT_ON_SCREEN, /* straight across the screen, or not at all */
} KeptMotion;

/*
 * A corner of a kept triangle, as it moves: in the world or a view, where
 * it is now and where it was in the frame before, the world's measured
 * from where the frame's camera is, and how far a move across its view
 * moves it on the screen (PreciseVertex.screen_scale); on the screen, how
 * far across and down it was in the frame before from where it is, as
 * `before`'s first two, which are 0 for a corner that stays.
 */
typedef struct KeptCorner {
    KeptMotion motion;
    float now[3];
    float before[3];
    float screen_scale[2];
} KeptCorner;

/*
 * A moment kept triangles are drawn at: how far along from the frame
 * before to the frame kept, and for corners in the world, the rotations of
 * the frame's camera and of the camera at the moment (CameraPose's, by
 * rows), and how far that camera is from the frame's. The triangles are
 * drawn `farther` from the camera than they are, as a part of their
 * distance: behind what is drawn at the same place.
 */
typedef struct KeptMoment {
    float fraction;
    float rotation_now[9];
    float rotation_then[9];
    float camera_step[3];
    float farther;
} KeptMoment;

typedef struct Renderer {
    const char *name;
    /* Sets it up, once the window's OpenGL context is current. */
    void (*init)(void);
    void (*draw_triangle)(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2, const GpuStyle *style);
    /* A rectangle's texels go across and down from its corner's, one a pixel. */
    void (*draw_rectangle)(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style);
    /* Fills a rectangle with one pixel, regardless of the drawing area and mask bits. */
    void (*fill)(s32 x, s32 y, s32 width, s32 height, u16 pixel);
    void (*load_image)(s32 x, s32 y, s32 width, s32 height, const u16 *pixels);
    void (*store_image)(s32 x, s32 y, s32 width, s32 height, u16 *pixels);
    void (*move_image)(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y, s32 set_mask, s32 check_mask);
    /* How many times the PS1's resolution it draws at. */
    u32 (*resolution_scale)(void);
    /*
     * A picture of a rectangle of video memory, the display's, as it is
     * now, which drawing after doesn't change: the game draws on, as into
     * the buffer it has just stopped displaying.
     */
    GpuFrame (*keep_display)(s32 x, s32 y, s32 width, s32 height);
    /*
     * Pictures drawn apart from video memory, of frames shown between the
     * game's (interpolation.h); NULL in a renderer that can't draw them.
     * keep_picture_start keeps a rectangle of video memory as it is now, as
     * where picture `slot`, of the same rectangle, starts from. Between
     * start_picture and finish_picture, primitives and fills are drawn into
     * the picture rather than video memory, at the rectangle's place in it,
     * reading textures from video memory as it is. dissolve_picture draws
     * the display, as keep_display last kept it, over the picture, blended
     * `fraction` of the way: the game may have drawn over the display
     * since, as into the one buffer its fades' effects use. finish_picture
     * returns the picture's texture, the size of the rectangle at the
     * resolution scale.
     */
    void (*keep_picture_start)(u32 slot, s32 x, s32 y, s32 width, s32 height);
    void (*start_picture)(u32 slot);
    void (*dissolve_picture)(double fraction);
    GpuFrame (*finish_picture)(void);
    /*
     * Triangles kept on the GPU with how their corners move, to draw at
     * any moment between two of the game's frames without making them
     * again (interpolation.h); NULL in a renderer that draws no pictures.
     * Between start_keeping, which empties set `set`, and finish_keeping,
     * keep_triangle adds a triangle to the set, in the order they are to be
     * drawn, its corners all moving the same way; FALSE, keeping nothing,
     * for one whose corners the renderer can't move as it would draw them
     * moved: in the world or a view, if it wouldn't draw the triangle in
     * perspective; on the screen, if it doesn't draw them at exact
     * positions. keep_rectangle adds a rectangle, which moves on the screen
     * as `motion` says, as two of the set's triangles, or FALSE likewise.
     * draw_kept draws `count` of a set's triangles from its `first`, each
     * where it is at the moment, as draw_triangle or draw_rectangle would
     * draw it there.
     */
    void (*start_keeping)(u32 set);
    s32 (*keep_triangle)(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2, const KeptCorner corners[3],
                         const GpuStyle *style);
    s32 (*keep_rectangle)(const GpuVertex *corner, s32 width, s32 height, const KeptCorner *motion,
                          const GpuStyle *style);
    void (*finish_keeping)(void);
    void (*draw_kept)(u32 set, u32 first, u32 count, const KeptMoment *moment);
} Renderer;

#ifdef DEVELOPMENT
extern const Renderer gSoftwareRenderer;
#endif
extern const Renderer gOpenGlRenderer;

/* The renderer the GPU draws with now (gpu.c). */
const Renderer *Gpu_Renderer(void);

/*
 * Draws a line as the GPU does, with `renderer`: a pixel for each step along
 * its longer side, each a rectangle of one pixel, its colour part of the way
 * from one end's to the other's, and its exact position too if both ends
 * have one.
 */
void Gpu_DrawLinePixels(const Renderer *renderer, const GpuVertex *from, const GpuVertex *to, const GpuStyle *style);

/* The OpenGL renderer draws at `scale` times the PS1's resolution, or the most its GPU's textures allow. */
void OpenGlRenderer_SetResolutionScale(u32 scale);

/* The OpenGL renderer draws in true colour (see gpu.h), or as the PS1 does. */
void OpenGlRenderer_SetTrueColor(s32 true_color);

/* The OpenGL renderer draws precise geometry (see gpu.h), or as the PS1 does. */
void OpenGlRenderer_SetPreciseGeometry(s32 precise_geometry);

/* The OpenGL renderer keeps this many samples of each pixel (see gpu.h), as far as the host's GPU can. */
void OpenGlRenderer_SetMultisampling(u32 samples);

/* The OpenGL renderer works out each of its samples on its own (see gpu.h), or not. */
void OpenGlRenderer_SetSupersampling(s32 supersampling);

/* The OpenGL renderer filters 3D polygons' texels bilinearly (see gpu.h), or not. */
void OpenGlRenderer_SetBilinearFiltering(s32 bilinear_filtering);

/* The OpenGL renderer hides shadows behind what is in front of them (see gpu.h), or not. */
void OpenGlRenderer_SetShadowsHidden(s32 shadows_hidden);

/* The OpenGL renderer draws what of Mega Man the ground hides as a silhouette over it (see gpu.h), or not. */
void OpenGlRenderer_SetSilhouette(s32 silhouette);

#endif /* RENDERER_H */
