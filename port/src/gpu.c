/*
 * The PS1's GPU, following the hardware as psx-spx documents it: its GP0
 * commands decoded into the primitives and transfers the renderers draw
 * (renderer.h), with the state the commands set: the draw mode, texture
 * window, drawing area and offset, and mask bits.
 */
#include "gpu.h"

#include <math.h>
#include <stdlib.h>

#include "clear_texels.h"
#include "ground_packets.h"
#include "interpolation.h"
#include "port.h"
#include "precision.h"
#include "renderer.h"
#include "screen_motion.h"
#include "silhouette.h"
#include "texel_scroll.h"
#include "vram_writes.h"
#include "widescreen.h"

/* A command's top byte. */
#define COMMAND_NOP 0x00
#define COMMAND_CLEAR_CACHE 0x01
#define COMMAND_FILL 0x02
/*
 * Commands a PS1's GPU does nothing for, as for COMMAND_NOP. The game sends
 * one in the scene after the credits: a draw mode's packet there says it
 * is two words long and holds one, so the tag of the packet after it, four
 * words long, goes to the GPU as command 0x04.
 */
#define COMMAND_NOTHING_FIRST 0x04
#define COMMAND_NOTHING_LAST 0x1E
#define COMMAND_POLYGONS_START 0x20
#define COMMAND_LINES_START 0x40
#define COMMAND_RECTANGLES_START 0x60
#define COMMAND_MOVE_IMAGE_START 0x80
#define COMMAND_LOAD_IMAGE_START 0xA0 /* and from 0xC0, storing them */
#define COMMAND_DRAW_MODE 0xE1
#define COMMAND_TEXTURE_WINDOW 0xE2
#define COMMAND_DRAWING_AREA_TOP_LEFT 0xE3
#define COMMAND_DRAWING_AREA_BOTTOM_RIGHT 0xE4
#define COMMAND_DRAWING_OFFSET 0xE5
#define COMMAND_MASK_BITS 0xE6

/* Bits of a polygon, line or rectangle command. */
#define PRIMITIVE_GOURAUD 0x10   /* polygons and lines: a colour at each vertex */
#define PRIMITIVE_QUAD 0x08      /* polygons: four vertices */
#define PRIMITIVE_POLYLINE 0x08  /* lines: vertices up to a terminator */
#define PRIMITIVE_TEXTURED 0x04  /* polygons and rectangles */
#define PRIMITIVE_SEMI_TRANSPARENT 0x02
#define PRIMITIVE_RAW_TEXTURE 0x01 /* the texture isn't modulated by the colour */
#define RECTANGLE_SIZE_SHIFT 3
#define RECTANGLE_SIZE_MASK 3
#define RECTANGLE_SIZE_VARIABLE 0
#define RECTANGLE_SIZE_1 1
#define RECTANGLE_SIZE_8 2
#define RECTANGLE_SIZE_16 3

/* A polyline ends at a word with these bits where its next vertex would be. */
#define POLYLINE_TERMINATOR_MASK 0xF000F000
#define POLYLINE_TERMINATOR 0x50005000

/* The draw mode, which a textured polygon's texture page also sets the bits of. */
#define DRAW_MODE_PAGE_X_MASK 0xF   /* in units of 64 pixels */
#define DRAW_MODE_PAGE_Y_BIT 0x10   /* 256 pixels down */
#define DRAW_MODE_SEMI_SHIFT 5
#define DRAW_MODE_SEMI_MASK 3
#define DRAW_MODE_DEPTH_SHIFT 7
#define DRAW_MODE_DEPTH_MASK 3
#define DRAW_MODE_DITHER 0x200
#define TEXTURE_PAGE_BITS 0x9FF     /* the bits a polygon's texture page replaces */
#define TEXTURE_PAGE_X_UNIT 64
#define TEXTURE_PAGE_Y_UNIT 256

/* A CLUT's position: x in units of 16 pixels, then y. */
#define CLUT_X_MASK 0x3F
#define CLUT_X_UNIT 16
#define CLUT_Y_SHIFT 6
#define CLUT_Y_MASK 0x1FF

/* The texture window and the mask setting are in units of 8 pixels. */
#define TEXTURE_WINDOW_UNIT 8
#define FIELD_5_BITS 0x1F
#define MASK_SET_ON_DRAW 0x1
#define MASK_CHECK_BEFORE_DRAW 0x2

/* Colours in commands have 8 bits a channel; the GPU keeps the top 5. */
#define COLOR_8_TO_5_SHIFT 3

/* The GPU doesn't draw a primitive wider or taller than this. */
#define MAX_PRIMITIVE_WIDTH 1023
#define MAX_PRIMITIVE_HEIGHT 511

/* Fills work on whole runs of 16 pixels. */
#define FILL_ALIGNMENT 16
/* A 24-bit display's pixels each take three bytes of video memory, whose own pixels are two. */
#define BYTES_PER_24_BIT_PIXEL 3
#define BYTES_PER_VRAM_PIXEL 2

const s32 gGpuDither[4][4] = {
    {-4, 0, -3, 1},
    {2, -2, 3, -1},
    {-3, 1, -4, 0},
    {3, -1, 2, -2},
};

GpuDisplay gGpuDisplay;

typedef struct DrawState {
    u32 draw_mode;
    u32 window_mask_x;  /* the texture window, in pixels */
    u32 window_mask_y;
    u32 window_offset_x;
    u32 window_offset_y;
    s32 area_left;      /* the drawing area, inclusive */
    s32 area_top;
    s32 area_right;
    s32 area_bottom;
    GpuBounds area_before; /* where the drawing area was in the frame before (GpuStyle) */
    s32 offset_x;
    s32 offset_y;
    s32 set_mask;
    s32 check_mask;
} DrawState;

static DrawState gDraw;

typedef struct GpuPolygon {
    GpuVertex vertices[4];
    CornerMotion motions[4]; /* how each vertex moves between frames, for smooth motion (interpolation.h) */
    u32 vertex_count;
    GpuStyle style;
    s32 color_changes;       /* its colours were all color_before in the frame before (screen_motion.h) */
    u32 color_before;
    s32 gone;                /* a corner is gone from the frame: only frames drawn between the game's have it */
    s32 texels_scrolled;     /* its texture scrolled since the frame before, from texels_before (texel_scroll.h) */
    s16 texels_before[4][2];
} GpuPolygon;

/*
 * 2D polygons and rectangles among the world that share edges, as an
 * effect's ring of quads does, are one shape, so they are squeezed for
 * widescreen about the shape's middle, and not at all if the shape is as
 * wide as the frame (widescreen.h), as the row of sprites the intro draws
 * its near clouds with is. An effect's polygons go into the game's ordering
 * table each at its own depth, among the world's, as the three loops of the
 * Abandoned Mine Reaverbot's wind-up do, so the shapes are found in the
 * whole table before it is drawn (Gpu_FindShapesIn), and each piece is
 * squeezed as it is drawn, in its place. A shape's pieces are the 2D
 * polygons and rectangles that share two corners: one corner alone is often
 * shared by chance, as by the copies of a sprite a trail is drawn with. The
 * most found in a table is a guess at enough.
 */
#define SHAPE_PIECES 4096
/* A quad's or rectangle's corners make six pairs, a triangle's three: a piece that shares an edge shares a pair. */
#define CORNER_PAIRS_MOST 6

typedef struct {
    const u32 *command; /* the polygon's command, where the table has it */
    s32 left;           /* its extent across, or the shape's if it is the shape's first piece */
    s32 right;
    u32 earlier_in_shape; /* an earlier piece of its shape, or itself if it is the first: they lead to the first */
} ShapePiece;

/* Two corners of a piece, each as Gpu_PackCorner packs it, the lesser first. */
typedef struct {
    u64 corners;
    u32 piece;
} CornerPair;

static ShapePiece gShapePieces[SHAPE_PIECES];
static u32 gShapePieceCount;
static CornerPair gCornerPairs[SHAPE_PIECES * CORNER_PAIRS_MOST];
static u32 gCornerPairCount;
/* Where the piece of the next 2D polygon drawn among the world is looked for first: they are drawn in order. */
static u32 gNextShapePiece;
/* The drawing offset as the table is looked through, which its commands change as drawing them would. */
static s32 gShapeOffsetX;
static s32 gShapeOffsetY;

/* The renderer drawing now: in a development build, either, with video memory handed from one to the other. */
static const Renderer *gRenderer = &gOpenGlRenderer;
/* Whether the OpenGL renderer draws precise geometry (gpu.h). */
static s32 gPreciseGeometry;
#ifdef DEVELOPMENT
static u16 gHandover[VRAM_HEIGHT][VRAM_WIDTH];
#endif

void Gpu_Init(void) {
#ifdef DEVELOPMENT
    gSoftwareRenderer.init();
#endif
    gOpenGlRenderer.init();
}

void Gpu_Reset(void) {
    DrawState reset = {0};

    gDraw = reset;
    VramWrites_SetDrawingArea(gDraw.area_left, gDraw.area_top, gDraw.area_right, gDraw.area_bottom);
    gGpuDisplay.enabled = FALSE;
}

static s32 Gpu_SignExtend11(u32 value) {
    return (s32)(value << 21) >> 21;
}

static s32 Gpu_Min3(s32 a, s32 b, s32 c) {
    return MIN(a, MIN(b, c));
}

static s32 Gpu_Max3(s32 a, s32 b, s32 c) {
    return MAX(a, MAX(b, c));
}

GpuBounds Gpu_TriangleBounds(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2) {
    GpuBounds bounds;

    bounds.left = Gpu_Min3(v0->x, v1->x, v2->x);
    bounds.right = Gpu_Max3(v0->x, v1->x, v2->x);
    bounds.top = Gpu_Min3(v0->y, v1->y, v2->y);
    bounds.bottom = Gpu_Max3(v0->y, v1->y, v2->y);
    return bounds;
}

/* The style the drawing state gives a primitive drawn now; its own command gives the rest. */
static GpuStyle Gpu_StateStyle(void) {
    GpuStyle style = {0};

    style.semi_mode = (gDraw.draw_mode >> DRAW_MODE_SEMI_SHIFT) & DRAW_MODE_SEMI_MASK;
    style.texture_depth = (gDraw.draw_mode >> DRAW_MODE_DEPTH_SHIFT) & DRAW_MODE_DEPTH_MASK;
    style.page_x = (gDraw.draw_mode & DRAW_MODE_PAGE_X_MASK) * TEXTURE_PAGE_X_UNIT;
    style.page_y = gDraw.draw_mode & DRAW_MODE_PAGE_Y_BIT ? TEXTURE_PAGE_Y_UNIT : 0;
    style.window_mask_x = gDraw.window_mask_x;
    style.window_mask_y = gDraw.window_mask_y;
    style.window_offset_x = gDraw.window_offset_x;
    style.window_offset_y = gDraw.window_offset_y;
    style.area_left = gDraw.area_left;
    style.area_top = gDraw.area_top;
    style.area_right = gDraw.area_right;
    style.area_bottom = gDraw.area_bottom;
    style.area_before = gDraw.area_before;
    style.set_mask = gDraw.set_mask;
    style.check_mask = gDraw.check_mask;
    style.horizontal_scale = 1.0f;
    style.horizontal_middle = 0.0f;
    style.squeeze_area = FALSE;
    style.in_front = FALSE;
    style.own_middle = FALSE;
    return style;
}

/*
 * The shade, each channel, that the ground's tile drawers give every corner
 * of a face that looks away from the camera, drawing it nearly black to
 * hide what is behind it (func_80033748 at 0x80034530, and the other three
 * mesh drawers alike).
 */
#define BACK_FACE_SHADE 1

/*
 * Whether a polygon of the ground's is drawn in the ground's order among
 * the ground (renderer.h): not a tile's face that looks away. The game's
 * order puts such a face in front of the tile's nearer faces at some angles,
 * as in Manda Ruins' roots, where it blacked out a wedge of each root, so
 * it is placed by depth, as a thing, behind whatever of the ground is nearer.
 */
static s32 Gpu_InGroundOrder(const u32 *packet, const GpuVertex *vertices, u32 count) {
    u32 i;

    if (!GroundPackets_Holds(packet)) {
        return FALSE;
    }
    for (i = 0; i < count; i++) {
        if (vertices[i].r != BACK_FACE_SHADE || vertices[i].g != BACK_FACE_SHADE || vertices[i].b != BACK_FACE_SHADE) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Whether the GTE projected each of a polygon's corners, which makes it part of a 3D scene. */
static s32 Gpu_IsProjected(const GpuVertex *vertices, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) {
        if (!vertices[i].projected) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Whether a primitive shows a 15-bit texture: a picture drawn into video memory, such as an earlier frame. */
static s32 Gpu_ShowsPicture(const GpuStyle *style) {
    return style->textured && style->texture_depth == DEPTH_15_BIT;
}

/* Widens an extent across, from the edge `left` to the edge `right`, to take in a polygon. */
static void Gpu_ExtendAcross(const GpuPolygon *polygon, s32 *left, s32 *right) {
    u32 i;

    for (i = 0; i < polygon->vertex_count; i++) {
        *left = MIN(*left, polygon->vertices[i].x);
        *right = MAX(*right, polygon->vertices[i].x);
    }
}

/*
 * Whether the GPU leaves a triangle out as wider or taller than it draws,
 * by its corners' whole pixels. One the OpenGL renderer draws where it
 * really is, in perspective, every corner projected and its exact place
 * known, is kept: the whole pixels of a corner far off the screen are where
 * the GTE saturated it, so a face reaching from the screen far past its
 * edge lost one of its triangles, a gap where the background showed
 * through. The renderer cuts such a triangle off near the camera.
 */
static s32 Gpu_TooLarge(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2) {
    GpuBounds bounds = Gpu_TriangleBounds(v0, v1, v2);
    s32 in_perspective = gPreciseGeometry && gRenderer == &gOpenGlRenderer
                      && v0->projected && v1->projected && v2->projected
                      && v0->precise && v1->precise && v2->precise;

    return !in_perspective
        && (bounds.right - bounds.left > MAX_PRIMITIVE_WIDTH || bounds.bottom - bounds.top > MAX_PRIMITIVE_HEIGHT);
}

/* A triangle of a polygon, given as its vertices' indices. */
static void Gpu_DrawTriangle(const GpuPolygon *polygon, u32 first, u32 second, u32 third) {
    const GpuVertex *v0 = &polygon->vertices[first];
    const GpuVertex *v1 = &polygon->vertices[second];
    const GpuVertex *v2 = &polygon->vertices[third];
    const u32 corners[3] = {first, second, third};
    TexelsBefore texels_before;
    u32 i;

    if (Gpu_TooLarge(v0, v1, v2)) {
        return;
    }
    for (i = 0; i < 3; i++) {
        texels_before.corners[i][0] = polygon->texels_before[corners[i]][0];
        texels_before.corners[i][1] = polygon->texels_before[corners[i]][1];
    }
    Interpolation_KeepTriangle(v0, v1, v2, &polygon->motions[first], &polygon->motions[second],
                               &polygon->motions[third], &polygon->style,
                               polygon->color_changes ? &polygon->color_before : NULL,
                               polygon->texels_scrolled ? &texels_before : NULL);
    if (!polygon->gone) {
        gRenderer->draw_triangle(v0, v1, v2, &polygon->style);
    }
}

/* A quad is drawn as two triangles. */
static void Gpu_DrawPolygon(const GpuPolygon *polygon) {
    Gpu_DrawTriangle(polygon, 0, 1, 2);
    if (polygon->vertex_count == 4) {
        Gpu_DrawTriangle(polygon, 1, 2, 3);
    }
}

/* The first piece of the shape that the piece at `index` is in, shortening the way there as it goes. */
static u32 Gpu_FirstOfShape(u32 index) {
    while (gShapePieces[index].earlier_in_shape != index) {
        gShapePieces[index].earlier_in_shape = gShapePieces[gShapePieces[index].earlier_in_shape].earlier_in_shape;
        index = gShapePieces[index].earlier_in_shape;
    }
    return index;
}

/* Makes the shapes of two pieces one, led by the earlier of their first pieces. */
static void Gpu_JoinShapes(u32 a, u32 b) {
    u32 first_a = Gpu_FirstOfShape(a);
    u32 first_b = Gpu_FirstOfShape(b);

    gShapePieces[MAX(first_a, first_b)].earlier_in_shape = MIN(first_a, first_b);
}

/*
 * The extent across of the shape that a 2D polygon or rectangle drawn among
 * the world is a piece of, given where its command is; or, if it was left
 * out of the pieces as one too many, its own, which `left` and `right`
 * start as.
 */
static void Gpu_ShapeAcross(const u32 *command, s32 *left, s32 *right) {
    const ShapePiece *first;
    u32 i;

    for (i = gNextShapePiece; i < gShapePieceCount; i++) {
        if (gShapePieces[i].command == command) {
            gNextShapePiece = i + 1;
            first = &gShapePieces[Gpu_FirstOfShape(i)];
            *left = first->left;
            *right = first->right;
            return;
        }
    }
}

/*
 * Whether a position the GTE projected is drawn from where the exact camera
 * saw it (exact_camera.h): the world, and what is behind it, is; what is
 * drawn in front of the world, such as a menu's models, has cameras of its
 * own.
 */
static s32 Gpu_FromExactCamera(const PreciseVertex *precise) {
    return precise->has_exact_camera_point && Widescreen_InWorldOrBehind();
}

/*
 * How far, across and down, precise geometry draws a point the GTE
 * projected from the whole pixel the GTE gave the game for it. The game
 * places some corners on the screen about such a point, as a glow's are
 * about a shot, in whole pixels: moved by this, they keep their place about
 * the point as it is drawn, rather than stepping against it as it moves a
 * fraction of a pixel at a time. FALSE, leaving `shift` as it was, if the
 * point's exact position isn't known.
 */
static s32 Gpu_AboutShift(const PreciseVertex *about, float shift[2]) {
    const ScreenPoint *point;

    if (!about->exact) {
        return FALSE;
    }
    point = Gpu_FromExactCamera(about) ? &about->exact_camera_point : &about->point;
    shift[0] = point->x - Gpu_SignExtend11(about->word);
    shift[1] = point->y - Gpu_SignExtend11(about->word >> 16);
    return TRUE;
}

/*
 * Has a 2D polygon drawn among the world squeezed for widescreen: about the
 * point the GTE projected that the game placed its corners about, if it
 * did, as a glow's are about its middle, where precise geometry draws it;
 * otherwise across the shape it is a piece of. A glow can be part of a
 * ring, as each of the lock-on reticle's four arcs is, so each arc closes
 * in round the reticle's middle, as the scene about it does, rather than
 * keeping its place and shrinking about its own.
 */
static void Gpu_SqueezeAmongScene(const u32 *command, GpuPolygon *polygon) {
    s32 shape_across;
    s32 shape_down;
    const PreciseVertex *about = ScreenMotion_About(command + 1, &shape_across, &shape_down);
    float shift[2] = {0.0f, 0.0f};
    float middle;
    s32 left;
    s32 right;

    if (about == NULL) {
        left = polygon->vertices[0].x;
        right = left;
        Gpu_ExtendAcross(polygon, &left, &right);
        Gpu_ShapeAcross(command, &left, &right);
        Widescreen_SqueezeAmongScene(&polygon->style, left, right);
        return;
    }
    Gpu_AboutShift(about, shift);
    middle = Gpu_SignExtend11(about->word) + gDraw.offset_x + shift[0];
    Widescreen_SqueezeAmongScene(&polygon->style, middle, middle);
}

/* The value `step` steps of `steps` along from `from` to `to`, to the nearest whole number. */
static s32 Gpu_Interpolate(s32 from, s32 to, s32 step, s32 steps) {
    if (steps == 0) {
        return from;
    }
    return floorf(from + (float)(to - from) * step / steps + 0.5f);
}

void Gpu_DrawLinePixels(const Renderer *renderer, const GpuVertex *from, const GpuVertex *to, const GpuStyle *style) {
    s32 steps = MAX(ABS(to->x - from->x), ABS(to->y - from->y));
    s32 precise = from->precise && to->precise;
    s32 step;

    for (step = 0; step <= steps; step++) {
        float along = steps == 0 ? 0.0f : (float)step / steps;
        GpuVertex pixel = {0};

        pixel.x = Gpu_Interpolate(from->x, to->x, step, steps);
        pixel.y = Gpu_Interpolate(from->y, to->y, step, steps);
        pixel.r = Gpu_Interpolate(from->r, to->r, step, steps);
        pixel.g = Gpu_Interpolate(from->g, to->g, step, steps);
        pixel.b = Gpu_Interpolate(from->b, to->b, step, steps);
        if (precise) {
            pixel.precise = TRUE;
            pixel.precise_x = from->precise_x + (to->precise_x - from->precise_x) * along;
            pixel.precise_y = from->precise_y + (to->precise_y - from->precise_y) * along;
        }
        renderer->draw_rectangle(&pixel, 1, 1, style);
    }
}

/* A line, kept with how its ends move between frames, if the port knows; drawn unless an end is gone from the frame. */
static void Gpu_DrawLine(const GpuVertex *from, const GpuVertex *to, const CornerMotion motions[2],
                         const GpuStyle *style, s32 gone) {
    if (ABS(to->x - from->x) > MAX_PRIMITIVE_WIDTH || ABS(to->y - from->y) > MAX_PRIMITIVE_HEIGHT) {
        return;
    }
    Interpolation_KeepLine(from, to, motions, style);
    if (!gone) {
        Gpu_DrawLinePixels(gRenderer, from, to, style);
    }
}

static void Gpu_SetColor(GpuVertex *vertex, u32 word) {
    vertex->r = word & 0xFF;
    vertex->g = (word >> 8) & 0xFF;
    vertex->b = (word >> 16) & 0xFF;
}

/* A vertex's position, with the drawing offset added. */
static void Gpu_SetPosition(GpuVertex *vertex, u32 word) {
    vertex->x = Gpu_SignExtend11(word) + gDraw.offset_x;
    vertex->y = Gpu_SignExtend11(word >> 16) + gDraw.offset_y;
}

/* How a vertex placed on the screen moves between frames: as a record beside its position word has it, if any. */
static CornerMotion Gpu_ScreenMotion(const u32 *word) {
    CornerMotion motion = {0};
    s32 before_x;
    s32 before_y;

    if (ScreenMotion_Before(word, &before_x, &before_y)) {
        motion = Interpolation_ScreenMotion(before_x - Gpu_SignExtend11(*word),
                                            before_y - Gpu_SignExtend11(*word >> 16));
    }
    return motion;
}

/*
 * Where the GTE really put a polygon's vertex, or would have but for its
 * limits, from the record beside its position word, if there is one, or
 * where it is about the point the game placed it about, as that point is
 * drawn (Gpu_AboutShift); and how it moves between frames: as its record
 * has it, or as screen_motion.h has it, if the port placed it itself or the
 * game placed it about a projected point.
 */
static void Gpu_SetPrecisePosition(GpuVertex *vertex, CornerMotion *motion, const u32 *word) {
    const PreciseVertex *precise = Precision_InMemory(word);
    const PreciseVertex *about;
    s32 shape_across;
    s32 shape_down;
    s32 from_exact_camera;
    const ScreenPoint *point;
    float shift[2];

    vertex->projected = precise != NULL;
    vertex->precise = vertex->projected && (precise->exact || precise->beyond);
    vertex->on_surface = vertex->projected && precise->on_surface;
    about = ScreenMotion_About(word, &shape_across, &shape_down);
    if (!vertex->projected) {
        *motion = about != NULL ? Interpolation_MotionAbout(about, Gpu_FromExactCamera(about), shape_across, shape_down)
                                : Gpu_ScreenMotion(word);
        if (about != NULL && Gpu_AboutShift(about, shift)) {
            vertex->precise = TRUE;
            vertex->precise_x = vertex->x + shift[0];
            vertex->precise_y = vertex->y + shift[1];
        }
        return;
    }
    from_exact_camera = Gpu_FromExactCamera(precise);
    *motion = about != NULL ? Interpolation_Motion(about, Gpu_FromExactCamera(about))
                            : Interpolation_Motion(precise, from_exact_camera);
    if (vertex->precise) {
        point = from_exact_camera ? &precise->exact_camera_point : &precise->point;
        vertex->precise_x = point->x + gDraw.offset_x;
        vertex->precise_y = point->y + gDraw.offset_y;
        vertex->depth = point->depth;
    }
}

static void Gpu_SetClut(GpuStyle *style, u32 clut) {
    style->clut_x = (clut & CLUT_X_MASK) * CLUT_X_UNIT;
    style->clut_y = (clut >> CLUT_Y_SHIFT) & CLUT_Y_MASK;
}

static void Gpu_SetTexturePage(u32 page) {
    gDraw.draw_mode = (gDraw.draw_mode & ~TEXTURE_PAGE_BITS) | (page & TEXTURE_PAGE_BITS);
}

/* Which of a polygon's vertices the GTE projected is nearest vertex `from` on the screen, or -1 if it projected none. */
static s32 Gpu_NearestProjected(const GpuPolygon *polygon, u32 from) {
    s32 nearest = -1;
    s32 nearest_distance = 0;
    u32 i;

    for (i = 0; i < polygon->vertex_count; i++) {
        s32 across = polygon->vertices[i].x - polygon->vertices[from].x;
        s32 down = polygon->vertices[i].y - polygon->vertices[from].y;
        s32 distance = across * across + down * down;

        if (polygon->vertices[i].projected && (nearest < 0 || distance < nearest_distance)) {
            nearest = i;
            nearest_distance = distance;
        }
    }
    return nearest;
}

/*
 * A vertex the game placed itself, which the port knows nothing of, in a
 * polygon with vertices the GTE projected, moves between frames as the
 * nearest of those on the screen does. The Blade Arm's blade is quads
 * about three projected points along it, each with a corner a few pixels
 * to the side of one point and another to the side of the next. Going as
 * its triangle's projected corners do on average (interpolation.h), such a
 * corner went one way with one triangle and another with the next, and
 * the blade came apart at its middle between the game's frames.
 */
static void Gpu_FollowNearestProjected(GpuPolygon *polygon, const u32 *start, const u32 position_at[4]) {
    u32 i;

    for (i = 0; i < polygon->vertex_count; i++) {
        s32 nearest = Gpu_NearestProjected(polygon, i);
        const PreciseVertex *point;

        if (polygon->vertices[i].projected || polygon->motions[i].known || nearest < 0) {
            continue;
        }
        point = Precision_InMemory(start + position_at[nearest]);
        polygon->motions[i] = Interpolation_MotionAbout(point, Gpu_FromExactCamera(point), 0, 0);
    }
}

/*
 * A polygon: the command and first colour, then for each vertex its
 * position and, if textured, its texel; the first texel word carries the
 * CLUT, the second the texture page. With gouraud shading each vertex after
 * the first has its colour before it.
 */
static void Gpu_RunPolygon(const u32 *words) {
    const u32 *start = words;
    u32 command = words[0] >> 24;
    GpuPolygon polygon = {0};
    GpuVertex *vertices = polygon.vertices;
    GpuStyle *style = &polygon.style;
    s32 left;
    s32 right;
    u32 clut = 0;
    u32 position_at[4];
    u32 texel_at[4];
    u32 i;

    polygon.vertex_count = command & PRIMITIVE_QUAD ? 4 : 3;
    for (i = 0; i < polygon.vertex_count; i++) {
        if (i == 0 || (command & PRIMITIVE_GOURAUD)) {
            Gpu_SetColor(&vertices[i], *words++);
        } else {
            vertices[i] = vertices[0];
        }
        position_at[i] = words - start;
        Gpu_SetPosition(&vertices[i], *words);
        Gpu_SetPrecisePosition(&vertices[i], &polygon.motions[i], words);
        polygon.gone |= ScreenMotion_Gone(words);
        words++;
        if (command & PRIMITIVE_TEXTURED) {
            u32 texel;

            texel_at[i] = words - start;
            texel = *words++;
            vertices[i].u = texel & 0xFF;
            vertices[i].v = (texel >> 8) & 0xFF;
            if (i == 0) {
                clut = texel >> 16;
            } else if (i == 1) {
                Gpu_SetTexturePage(texel >> 16);
            }
        }
    }

    Gpu_FollowNearestProjected(&polygon, start, position_at);
    polygon.color_changes = ScreenMotion_ColorBefore(start, &polygon.color_before);
    polygon.texels_scrolled = (command & PRIMITIVE_TEXTURED)
                           && TexelScroll_Before(start, position_at, texel_at, polygon.vertex_count,
                                                 polygon.texels_before);
    *style = Gpu_StateStyle();
    style->textured = command & PRIMITIVE_TEXTURED;
    style->raw_texture = command & PRIMITIVE_RAW_TEXTURE;
    style->semi_transparent = command & PRIMITIVE_SEMI_TRANSPARENT;
    style->dithered = (gDraw.draw_mode & DRAW_MODE_DITHER)
                   && ((command & PRIMITIVE_GOURAUD) || (style->textured && !style->raw_texture));
    Gpu_SetClut(style, clut);
    style->of_ground = Gpu_InGroundOrder(start, vertices, polygon.vertex_count);
    style->cut_out = style->of_ground && ClearTexels_InPolygon(style, vertices, polygon.vertex_count);
    style->of_player = Silhouette_HoldsPlayer(start);
    if (Gpu_IsProjected(vertices, polygon.vertex_count)) {
        Widescreen_NoteProjected();
        Widescreen_SqueezeProjected(style);
    } else if (Gpu_ShowsPicture(style)) {
        Widescreen_NotePicture(style->page_x, style->page_y);
    } else if (Widescreen_AmongScene()) {
        Gpu_SqueezeAmongScene(start, &polygon);
    } else {
        left = vertices[0].x;
        right = left;
        Gpu_ExtendAcross(&polygon, &left, &right);
        Widescreen_Squeeze(style, left, right);
    }
    Gpu_DrawPolygon(&polygon);
    if (ScreenMotion_Dissolves(start)) {
        Interpolation_NoteDissolving(style);
    }
}

/* How far a pixel's middle is from its corner, along each axis. */
#define PIXEL_MIDDLE 0.5f

/*
 * A line's end, placed as a polygon's vertex is. Where the GTE put it
 * exactly, that is the middle of its pixel, and the exact position kept is
 * the pixel's corner, as a rectangle's is: a line is drawn as its pixels.
 */
static void Gpu_SetLineEnd(GpuVertex *end, CornerMotion *motion, const u32 *word) {
    Gpu_SetPosition(end, *word);
    Gpu_SetPrecisePosition(end, motion, word);
    if (end->projected && end->precise) {
        end->precise_x -= PIXEL_MIDDLE;
        end->precise_y -= PIXEL_MIDDLE;
    }
}

static s32 Gpu_IsPolylineEnd(u32 word) {
    return (word & POLYLINE_TERMINATOR_MASK) == POLYLINE_TERMINATOR;
}

/*
 * A line or polyline: like a polygon's vertices, without texels. One the
 * GTE projected both ends of is part of a 3D scene, as the spokes behind
 * Yosyonke's statue are; any other is 2D, as the map's are.
 */
static void Gpu_RunLine(const u32 *words, const u32 *end) {
    u32 command = words[0] >> 24;
    s32 gouraud = command & PRIMITIVE_GOURAUD;
    GpuStyle style = Gpu_StateStyle();
    GpuVertex from = {0};
    GpuVertex to;
    CornerMotion motions[2];
    s32 gone[2];

    style.semi_transparent = command & PRIMITIVE_SEMI_TRANSPARENT;
    style.dithered = gouraud && (gDraw.draw_mode & DRAW_MODE_DITHER);
    Gpu_SetColor(&from, *words++);
    Gpu_SetLineEnd(&from, &motions[0], words);
    gone[0] = ScreenMotion_Gone(words);
    words++;
    while (words < end && !((command & PRIMITIVE_POLYLINE) && Gpu_IsPolylineEnd(*words))) {
        to = from;
        if (gouraud) {
            Gpu_SetColor(&to, *words++);
        }
        Gpu_SetLineEnd(&to, &motions[1], words);
        gone[1] = ScreenMotion_Gone(words);
        words++;
        if (from.projected && to.projected) {
            Widescreen_NoteProjected();
            Widescreen_SqueezeProjected(&style);
        } else {
            Widescreen_Squeeze(&style, MIN(from.x, to.x), MAX(from.x, to.x) + 1);
        }
        Gpu_DrawLine(&from, &to, motions, &style, gone[0] || gone[1]);
        from = to;
        motions[0] = motions[1];
        gone[0] = gone[1];
        if (!(command & PRIMITIVE_POLYLINE)) {
            break;
        }
    }
}

/*
 * A rectangle's size, given its command's words: the command and colour,
 * its top left, its texel if textured, and its size if that varies.
 */
static void Gpu_RectangleSize(const u32 *words, s32 *width, s32 *height) {
    static const s32 fixed_sizes[] = {
        [RECTANGLE_SIZE_1] = 1,
        [RECTANGLE_SIZE_8] = 8,
        [RECTANGLE_SIZE_16] = 16,
    };
    u32 command = words[0] >> 24;
    u32 size = (command >> RECTANGLE_SIZE_SHIFT) & RECTANGLE_SIZE_MASK;

    if (size == RECTANGLE_SIZE_VARIABLE) {
        u32 size_word = words[command & PRIMITIVE_TEXTURED ? 3 : 2];

        *width = size_word & 0xFFFF;
        *height = size_word >> 16;
    } else {
        *width = fixed_sizes[size];
        *height = fixed_sizes[size];
    }
}

/*
 * A rectangle: the command and colour, its top left, its texel if textured,
 * and its size if that varies. It moves between frames on the screen alone,
 * if the port placed it itself (screen_motion.h).
 */
static void Gpu_RunRectangle(const u32 *words) {
    const u32 *start = words;
    u32 command = words[0] >> 24;
    GpuStyle style = Gpu_StateStyle();
    GpuVertex corner = {0};
    u32 color_before;
    s32 color_changes = ScreenMotion_ColorBefore(words, &color_before);
    CornerMotion motion;
    s32 width;
    s32 height;
    s32 left;
    s32 right;

    style.textured = command & PRIMITIVE_TEXTURED;
    style.raw_texture = command & PRIMITIVE_RAW_TEXTURE;
    style.semi_transparent = command & PRIMITIVE_SEMI_TRANSPARENT;
    Gpu_SetColor(&corner, *words++);
    motion = Gpu_ScreenMotion(words);
    Gpu_SetPosition(&corner, *words++);
    if (style.textured) {
        u32 texel = *words++;

        corner.u = texel & 0xFF;
        corner.v = (texel >> 8) & 0xFF;
        Gpu_SetClut(&style, texel >> 16);
    }
    Gpu_RectangleSize(start, &width, &height);
    left = corner.x;
    right = corner.x + width;
    if (Gpu_ShowsPicture(&style)) {
        corner.x += Widescreen_ModelPictureShift(style.page_x, style.page_y, left, right);
        Widescreen_NotePicture(style.page_x, style.page_y);
    } else if (Widescreen_AmongScene()) {
        Gpu_ShapeAcross(start, &left, &right);
        Widescreen_SqueezeAmongScene(&style, left, right);
    } else {
        Widescreen_Squeeze(&style, left, right);
    }
    Interpolation_KeepRectangle(&corner, width, height, &style, color_changes ? &color_before : NULL, &motion);
    gRenderer->draw_rectangle(&corner, width, height, &style);
}

static void Gpu_SetDrawMode(u32 word) {
    gDraw.draw_mode = word & 0xFFFFFF;
}

static void Gpu_SetTextureWindow(u32 word) {
    gDraw.window_mask_x = (word & FIELD_5_BITS) * TEXTURE_WINDOW_UNIT;
    gDraw.window_mask_y = ((word >> 5) & FIELD_5_BITS) * TEXTURE_WINDOW_UNIT;
    gDraw.window_offset_x = ((word >> 10) & FIELD_5_BITS) * TEXTURE_WINDOW_UNIT;
    gDraw.window_offset_y = ((word >> 15) & FIELD_5_BITS) * TEXTURE_WINDOW_UNIT;
}

/* The drawing area's corners: x in the low 10 bits, y in the 9 above. */
static s32 Gpu_AreaX(u32 word) {
    return word & 0x3FF;
}

static s32 Gpu_AreaY(u32 word) {
    return (word >> 10) & 0x1FF;
}

/*
 * Where the corner of the drawing area a command's first word sets was in
 * the frame before: as a record beside the word has it, if the port
 * follows it (screen_motion.h), or where it is.
 */
static void Gpu_AreaCornerBefore(const u32 *word, s32 *x, s32 *y) {
    if (!ScreenMotion_Before(word, x, y)) {
        *x = Gpu_AreaX(*word);
        *y = Gpu_AreaY(*word);
    }
}

/* How many words a command takes, given the words from it to the end of what is being run. */
static u32 Gpu_CommandLength(const u32 *words, u32 remaining) {
    u32 command = words[0] >> 24;
    s32 gouraud = command & PRIMITIVE_GOURAUD;
    s32 textured = command & PRIMITIVE_TEXTURED;
    u32 length;

    if (command >= COMMAND_POLYGONS_START && command < COMMAND_LINES_START) {
        u32 vertex_count = command & PRIMITIVE_QUAD ? 4 : 3;

        return 1 + vertex_count * (textured ? 2 : 1) + (gouraud ? vertex_count - 1 : 0);
    }
    if (command >= COMMAND_LINES_START && command < COMMAND_RECTANGLES_START) {
        if (!(command & PRIMITIVE_POLYLINE)) {
            return gouraud ? 4 : 3;
        }
        for (length = 2; length < remaining && !Gpu_IsPolylineEnd(words[length]); length += gouraud ? 2 : 1) {
        }
        return length < remaining ? length + 1 : remaining;
    }
    if (command >= COMMAND_RECTANGLES_START && command < COMMAND_MOVE_IMAGE_START) {
        u32 size = (command >> RECTANGLE_SIZE_SHIFT) & RECTANGLE_SIZE_MASK;

        return 2 + (textured ? 1 : 0) + (size == RECTANGLE_SIZE_VARIABLE ? 1 : 0);
    }
    if (command >= COMMAND_MOVE_IMAGE_START && command < COMMAND_LOAD_IMAGE_START) {
        return 4;
    }
    if (command == COMMAND_FILL) {
        return 3;
    }
    return 1;
}

static void Gpu_RunCommand(const u32 *words, u32 length) {
    u32 command = words[0] >> 24;

    if (command >= COMMAND_POLYGONS_START && command < COMMAND_LINES_START) {
        VramWrites_NoteDrawing();
        Gpu_RunPolygon(words);
    } else if (command >= COMMAND_LINES_START && command < COMMAND_RECTANGLES_START) {
        VramWrites_NoteDrawing();
        Gpu_RunLine(words, words + length);
    } else if (command >= COMMAND_RECTANGLES_START && command < COMMAND_MOVE_IMAGE_START) {
        VramWrites_NoteDrawing();
        Gpu_RunRectangle(words);
    } else if (command >= COMMAND_MOVE_IMAGE_START && command < COMMAND_LOAD_IMAGE_START) {
        Gpu_MoveImage(words[1] & 0xFFFF, words[1] >> 16, words[3] & 0xFFFF, words[3] >> 16,
                      words[2] & 0xFFFF, words[2] >> 16);
    } else if (command >= COMMAND_LOAD_IMAGE_START && command < COMMAND_DRAW_MODE) {
        Port_Fatal("GPU command 0x%08X: image transfers in command lists aren't in the port", words[0]);
    } else if (command >= COMMAND_NOTHING_FIRST && command <= COMMAND_NOTHING_LAST) {
        return;
    } else {
        switch (command) {
        case COMMAND_NOP:
        case COMMAND_CLEAR_CACHE:
            break;
        case COMMAND_FILL:
            Gpu_Fill(words[1] & 0xFFFF, words[1] >> 16, words[2] & 0xFFFF, words[2] >> 16, words[0]);
            break;
        case COMMAND_DRAW_MODE:
            Gpu_SetDrawMode(words[0]);
            break;
        case COMMAND_TEXTURE_WINDOW:
            Gpu_SetTextureWindow(words[0]);
            break;
        case COMMAND_DRAWING_AREA_TOP_LEFT:
            gDraw.area_left = Gpu_AreaX(words[0]);
            gDraw.area_top = Gpu_AreaY(words[0]);
            Gpu_AreaCornerBefore(words, &gDraw.area_before.left, &gDraw.area_before.top);
            VramWrites_SetDrawingArea(gDraw.area_left, gDraw.area_top, gDraw.area_right, gDraw.area_bottom);
            break;
        case COMMAND_DRAWING_AREA_BOTTOM_RIGHT:
            gDraw.area_right = Gpu_AreaX(words[0]);
            gDraw.area_bottom = Gpu_AreaY(words[0]);
            Gpu_AreaCornerBefore(words, &gDraw.area_before.right, &gDraw.area_before.bottom);
            VramWrites_SetDrawingArea(gDraw.area_left, gDraw.area_top, gDraw.area_right, gDraw.area_bottom);
            break;
        case COMMAND_DRAWING_OFFSET:
            gDraw.offset_x = Gpu_SignExtend11(words[0]);
            gDraw.offset_y = Gpu_SignExtend11(words[0] >> 11);
            break;
        case COMMAND_MASK_BITS:
            gDraw.set_mask = words[0] & MASK_SET_ON_DRAW;
            gDraw.check_mask = words[0] & MASK_CHECK_BEFORE_DRAW;
            break;
        default:
            Port_Fatal("unknown GPU command 0x%08X", words[0]);
        }
    }
}

/* How many words a command takes, which must be among the `count` words from it. */
static u32 Gpu_WholeCommandLength(const u32 *words, u32 count) {
    u32 length = Gpu_CommandLength(words, count);

    if (length > count) {
        Port_Fatal("GPU command 0x%08X is cut short", words[0]);
    }
    return length;
}

void Gpu_RunCommands(const u32 *words, u32 count) {
    while (count > 0) {
        u32 length = Gpu_WholeCommandLength(words, count);

        Gpu_RunCommand(words, length);
        words += length;
        count -= length;
    }
}

/* Where a polygon's vertex's position is among its command's words (see Gpu_RunPolygon). */
static u32 Gpu_PositionIndex(u32 command, u32 vertex) {
    u32 per_vertex = command & PRIMITIVE_TEXTURED ? 2 : 1;

    return 1 + vertex * per_vertex + (command & PRIMITIVE_GOURAUD ? vertex : 0);
}

/* What each word of a command holds, given how many it takes. */
static void Gpu_KindsOfCommandWords(const u32 *words, u32 length, GpuWord *kinds) {
    u32 command = words[0] >> 24;
    u32 i;

    kinds[0] = GPU_WORD_COMMAND;
    for (i = 1; i < length; i++) {
        kinds[i] = GPU_WORD_OTHER;
    }
    if (command >= COMMAND_POLYGONS_START && command < COMMAND_LINES_START) {
        u32 vertex_count = command & PRIMITIVE_QUAD ? 4 : 3;

        for (i = 0; i < vertex_count; i++) {
            kinds[Gpu_PositionIndex(command, i)] = GPU_WORD_POSITION;
        }
    } else if (command >= COMMAND_LINES_START && command < COMMAND_RECTANGLES_START) {
        u32 end = command & PRIMITIVE_POLYLINE ? length - 1 : length; /* a polyline's last word is its terminator */

        for (i = 1; i < end; i += command & PRIMITIVE_GOURAUD ? 2 : 1) {
            kinds[i] = GPU_WORD_POSITION;
        }
    } else if (command >= COMMAND_RECTANGLES_START && command < COMMAND_MOVE_IMAGE_START) {
        kinds[1] = GPU_WORD_POSITION;
    } else if (command == COMMAND_DRAWING_AREA_TOP_LEFT || command == COMMAND_DRAWING_AREA_BOTTOM_RIGHT) {
        kinds[0] = GPU_WORD_AREA_CORNER;
    } else if (command == COMMAND_DRAWING_OFFSET) {
        kinds[0] = GPU_WORD_OFFSET;
    }
}

void Gpu_KindsOfWords(const u32 *words, u32 count, GpuWord *kinds) {
    while (count > 0) {
        u32 length = Gpu_WholeCommandLength(words, count);

        Gpu_KindsOfCommandWords(words, length, kinds);
        words += length;
        kinds += length;
        count -= length;
    }
}

void Gpu_PointOf(u32 word, GpuWord kind, s32 *x, s32 *y) {
    if (kind == GPU_WORD_AREA_CORNER) {
        *x = Gpu_AreaX(word);
        *y = Gpu_AreaY(word);
    } else if (kind == GPU_WORD_OFFSET) {
        *x = Gpu_SignExtend11(word);
        *y = Gpu_SignExtend11(word >> 11);
    } else {
        *x = Gpu_SignExtend11(word);
        *y = Gpu_SignExtend11(word >> 16);
    }
}

void Gpu_StartFindingShapes(void) {
    gShapePieceCount = 0;
    gCornerPairCount = 0;
    gNextShapePiece = 0;
    gShapeOffsetX = gDraw.offset_x;
    gShapeOffsetY = gDraw.offset_y;
}

/* A corner as one number, to compare. */
static u32 Gpu_PackCorner(s32 x, s32 y) {
    return (u16)x | (u32)(u16)y << 16;
}

static void Gpu_AddCornerPair(u32 a, u32 b, u32 piece) {
    CornerPair *pair = &gCornerPairs[gCornerPairCount++];

    pair->corners = a < b ? (u64)a << 32 | b : (u64)b << 32 | a;
    pair->piece = piece;
}

/*
 * Keeps a 2D primitive of the table as a piece of a shape, given its
 * command, its corners, each as Gpu_PackCorner packs it, and its extent
 * across.
 */
static void Gpu_AddShapePiece(const u32 *words, const u32 *corners, u32 corner_count, s32 left, s32 right) {
    ShapePiece *piece;
    u32 i;
    u32 j;

    if (gShapePieceCount == SHAPE_PIECES) {
        return;
    }
    piece = &gShapePieces[gShapePieceCount];
    piece->command = words;
    piece->left = left;
    piece->right = right;
    piece->earlier_in_shape = gShapePieceCount;
    for (i = 0; i < corner_count; i++) {
        for (j = i + 1; j < corner_count; j++) {
            if (corners[i] != corners[j]) {
                Gpu_AddCornerPair(corners[i], corners[j], gShapePieceCount);
            }
        }
    }
    gShapePieceCount++;
}

/* Keeps a polygon of the table as a piece of a shape if it is 2D: if the GTE didn't project all its corners. */
static void Gpu_FindPolygonPiece(const u32 *words) {
    u32 command = words[0] >> 24;
    u32 corner_count = command & PRIMITIVE_QUAD ? 4 : 3;
    u32 corners[4];
    s32 projected = TRUE;
    s32 left = 0;
    s32 right = 0;
    u32 i;

    for (i = 0; i < corner_count; i++) {
        const u32 *position = &words[Gpu_PositionIndex(command, i)];
        s32 x = Gpu_SignExtend11(*position) + gShapeOffsetX;
        s32 y = Gpu_SignExtend11(*position >> 16) + gShapeOffsetY;

        projected = projected && Precision_InMemory(position) != NULL;
        corners[i] = Gpu_PackCorner(x, y);
        left = i == 0 ? x : MIN(left, x);
        right = i == 0 ? x : MAX(right, x);
    }
    if (!projected) {
        Gpu_AddShapePiece(words, corners, corner_count, left, right);
    }
}

/* Keeps a rectangle of the table as a piece of a shape: its corners are where its edges meet. */
static void Gpu_FindRectanglePiece(const u32 *words) {
    s32 left = Gpu_SignExtend11(words[1]) + gShapeOffsetX;
    s32 top = Gpu_SignExtend11(words[1] >> 16) + gShapeOffsetY;
    s32 width;
    s32 height;
    u32 corners[4];

    Gpu_RectangleSize(words, &width, &height);
    corners[0] = Gpu_PackCorner(left, top);
    corners[1] = Gpu_PackCorner(left + width, top);
    corners[2] = Gpu_PackCorner(left, top + height);
    corners[3] = Gpu_PackCorner(left + width, top + height);
    Gpu_AddShapePiece(words, corners, 4, left, left + width);
}

void Gpu_FindShapesIn(const u32 *words, u32 count) {
    while (count > 0) {
        u32 length = Gpu_CommandLength(words, count);
        u32 command = words[0] >> 24;

        if (length > count) {
            return; /* left for drawing it to stop the port over */
        }
        if (command >= COMMAND_POLYGONS_START && command < COMMAND_LINES_START) {
            Gpu_FindPolygonPiece(words);
        } else if (command >= COMMAND_RECTANGLES_START && command < COMMAND_MOVE_IMAGE_START) {
            Gpu_FindRectanglePiece(words);
        } else if (command == COMMAND_DRAWING_OFFSET) {
            gShapeOffsetX = Gpu_SignExtend11(words[0]);
            gShapeOffsetY = Gpu_SignExtend11(words[0] >> 11);
        }
        words += length;
        count -= length;
    }
}

static int Gpu_CompareCornerPairs(const void *a, const void *b) {
    u64 first = ((const CornerPair *)a)->corners;
    u64 second = ((const CornerPair *)b)->corners;

    return first < second ? -1 : first > second;
}

/* Pieces with a pair of corners the same are one shape, which is as wide as all its pieces. */
void Gpu_FinishFindingShapes(void) {
    ShapePiece *first;
    u32 i;

    qsort(gCornerPairs, gCornerPairCount, sizeof(gCornerPairs[0]), Gpu_CompareCornerPairs);
    for (i = 1; i < gCornerPairCount; i++) {
        if (gCornerPairs[i].corners == gCornerPairs[i - 1].corners) {
            Gpu_JoinShapes(gCornerPairs[i - 1].piece, gCornerPairs[i].piece);
        }
    }
    for (i = 0; i < gShapePieceCount; i++) {
        first = &gShapePieces[Gpu_FirstOfShape(i)];
        first->left = MIN(first->left, gShapePieces[i].left);
        first->right = MAX(first->right, gShapePieces[i].right);
    }
}

static u16 Gpu_Color15(u32 color) {
    return ((color & 0xFF) >> COLOR_8_TO_5_SHIFT)
         | (((color >> 8) & 0xFF) >> COLOR_8_TO_5_SHIFT) << GREEN_SHIFT
         | (((color >> 16) & 0xFF) >> COLOR_8_TO_5_SHIFT) << BLUE_SHIFT;
}

void Gpu_Fill(s32 x, s32 y, s32 width, s32 height, u32 color) {
    x &= (VRAM_WIDTH - 1) & ~(FILL_ALIGNMENT - 1);
    y &= VRAM_HEIGHT - 1;
    width = ((width & (VRAM_WIDTH - 1)) + FILL_ALIGNMENT - 1) & ~(FILL_ALIGNMENT - 1);
    height &= VRAM_HEIGHT - 1;
    VramWrites_Note(x, y, width, height);
    ClearTexels_NoteFill(x, y, width, height, Gpu_Color15(color));
    Widescreen_NoteFill(x, y, width, height);
    Interpolation_KeepFill(x, y, width, height, Gpu_Color15(color));
    gRenderer->fill(x, y, width, height, Gpu_Color15(color));
}

void Gpu_LoadImage(s32 x, s32 y, s32 width, s32 height, const u16 *pixels) {
    VramWrites_Note(x, y, width, height);
    ClearTexels_NoteLoad(x, y, width, height, pixels);
    Widescreen_NoteLoad(x, y);
    Interpolation_NoteTransfer(TRANSFER_LOAD, x, y, width, height);
    gRenderer->load_image(x, y, width, height, pixels);
}

void Gpu_StoreImage(s32 x, s32 y, s32 width, s32 height, u16 *pixels) {
    gRenderer->store_image(x, y, width, height, pixels);
}

/*
 * The GPU keeps only as many bits of a move's places as video memory is
 * across or down, so a place past an edge is that far in from the other:
 * Saul Kada's island moves a strip from x 1360, which is x 336.
 */
static s32 Gpu_PlaceInVram(s32 place, s32 extent) {
    return place & (extent - 1);
}

/* And of its size less one, so a size of 0 is the most there is. */
static s32 Gpu_SizeInVram(s32 size, s32 extent) {
    return ((size - 1) & (extent - 1)) + 1;
}

void Gpu_MoveImage(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y) {
    from_x = Gpu_PlaceInVram(from_x, VRAM_WIDTH);
    from_y = Gpu_PlaceInVram(from_y, VRAM_HEIGHT);
    x = Gpu_PlaceInVram(x, VRAM_WIDTH);
    y = Gpu_PlaceInVram(y, VRAM_HEIGHT);
    width = Gpu_SizeInVram(width, VRAM_WIDTH);
    height = Gpu_SizeInVram(height, VRAM_HEIGHT);
    VramWrites_Note(x, y, width, height);
    ClearTexels_NoteMove(from_x, from_y, width, height, x, y);
    Widescreen_NoteMove(from_x, from_y, width, height, x, y);
    Interpolation_NoteTransfer(TRANSFER_MOVE, x, y, width, height);
    Interpolation_NoteModelCopied(from_x, from_y, width, height, x, y);
    gRenderer->move_image(from_x, from_y, width, height, x, y, gDraw.set_mask, gDraw.check_mask);
}

void Gpu_SetResolutionScale(u32 scale) {
    OpenGlRenderer_SetResolutionScale(scale);
}

void Gpu_SetTrueColor(s32 true_color) {
    OpenGlRenderer_SetTrueColor(true_color);
}

void Gpu_SetPreciseGeometry(s32 precise_geometry) {
    gPreciseGeometry = precise_geometry;
    OpenGlRenderer_SetPreciseGeometry(precise_geometry);
}

void Gpu_SetMultisampling(u32 samples) {
    OpenGlRenderer_SetMultisampling(samples);
}

void Gpu_SetSupersampling(s32 supersampling) {
    OpenGlRenderer_SetSupersampling(supersampling);
}

void Gpu_SetBilinearFiltering(s32 bilinear_filtering) {
    OpenGlRenderer_SetBilinearFiltering(bilinear_filtering);
}

void Gpu_SetShadowsHidden(s32 shadows_hidden) {
    OpenGlRenderer_SetShadowsHidden(shadows_hidden);
}

void Gpu_SetSilhouette(s32 silhouette) {
    OpenGlRenderer_SetSilhouette(silhouette);
}

u32 Gpu_ResolutionScale(void) {
    return gRenderer->resolution_scale();
}

GpuFrame Gpu_KeepDisplay(void) {
    u32 width = gGpuDisplay.width;

    if (gGpuDisplay.is_24_bit) {
        width = width * BYTES_PER_24_BIT_PIXEL / BYTES_PER_VRAM_PIXEL;
    }
    return gRenderer->keep_display(gGpuDisplay.x, gGpuDisplay.y, width, gGpuDisplay.height);
}

const Renderer *Gpu_Renderer(void) {
    return gRenderer;
}

#ifdef DEVELOPMENT
/* The frames kept to draw again were drawn by the other renderer (interpolation.h). */
void Gpu_SwitchRenderer(void) {
    Interpolation_SetOn(FALSE);
    gRenderer->store_image(0, 0, VRAM_WIDTH, VRAM_HEIGHT, &gHandover[0][0]);
    gRenderer = gRenderer == &gOpenGlRenderer ? &gSoftwareRenderer : &gOpenGlRenderer;
    gRenderer->load_image(0, 0, VRAM_WIDTH, VRAM_HEIGHT, &gHandover[0][0]);
}

const char *Gpu_RendererName(void) {
    return gRenderer->name;
}
#endif
