/*
 * The OpenGL renderer: the GPU's drawing done by the host's GPU, into a
 * texture that holds video memory at a whole number of times its size, the
 * resolution scale. Pixels sent from and to RAM are at the PS1's
 * resolution, each drawn as a square of the scale's size.
 *
 * Primitives are gathered into batches, each drawn with one call, or two
 * for the world's (see OpenGl_DrawGroundBatch and OpenGl_DrawThingBatch).
 * A texture can't be read while it is drawn into, so textured primitives
 * read a copy of video memory instead, brought up to date whenever one is
 * about to read a part drawn into since.
 *
 * Primitives and fills can also be drawn into a picture of a rectangle of
 * video memory, apart from it, to show a frame between the game's
 * (interpolation.h): the picture starts as the rectangle was kept, and
 * everything drawn is moved by the rectangle's corner.
 *
 * What the game hasn't been seen to do stops the port, as not in yet:
 * drawing that tests mask bits, MoveImage with mask bits, and transfers that
 * wrap around video memory's edges.
 */
#include "renderer.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "gl.h"
#include "gpu.h"
#include "gte.h"
#include "port.h"

/* How many vertices a batch holds: a frame's primitives usually take one or a few. */
#define BATCH_CAPACITY 0x6000

/*
 * The PS1 draws a pixel if its top left corner is inside a primitive, and
 * OpenGL if its centre is; so does this renderer, at any scale. The vertex
 * shader moves vertices right and down by half a pixel of the framebuffer,
 * so that OpenGL tests the same points, less EDGE_NUDGE, the finest step
 * GPUs place vertices at: points exactly on an edge along a row or column
 * then fall inside a primitive's top and left edges and outside its others,
 * as on the PS1. The fragment shader takes the nudge back out of the colours
 * and texels it is given. With multisample anti-aliasing, OpenGL tests
 * points spread over each pixel, which stand for its whole square, and
 * vertices are left where they are.
 */
#define PIXEL_CENTER 0.5f
#define EDGE_NUDGE (1.0f / 256)

/* The bits of a vertex's flags. */
#define VERTEX_TEXTURED 0x1
#define VERTEX_RAW_TEXTURE 0x2
#define VERTEX_DITHERED 0x4
#define VERTEX_SET_MASK 0x8
/* Its triangle is to be drawn bigger than it is (see EXPANSION); the geometry shader clears it if it can't be. */
#define VERTEX_EXPANDED 0x10
#define VERTEX_FILTERED 0x20 /* its triangle's texels are filtered bilinearly */
#define VERTEX_TEXELS_KEPT 0x40 /* its primitive's texels are kept to those its corners span (see InTexelRange) */
#define VERTEX_IN_PERSPECTIVE 0x80 /* its triangle is drawn in perspective, and cut off near the camera */
#define VERTEX_CUT_OUT 0x100 /* its triangle is the ground's, cut out by its texture (see CUT_OUT_PULL) */

/*
 * How a flat primitive's vertices say it is blended (see BLENDED_BY_VERTEX):
 * not at all, or 1 more than its semi-transparency mode.
 */
#define BLEND_NONE 0
#define BLEND_FIRST_MODE 1

/*
 * How a vertex's `motion` has the vertex shader move it: not at all, as
 * every vertex drawn as it is given; or, a kept triangle's (see
 * KeptVertex), as cameras in the world see its places there, between its
 * places in a view, or straight across the screen.
 */
#define MOTION_NONE 0
#define MOTION_IN_WORLD 1
#define MOTION_IN_VIEW 2
#define MOTION_ON_SCREEN 3

/*
 * How far, in the PS1's pixels, each edge of a solid triangle of a model in
 * precise geometry is moved out. Where a corner of one part of a model sits on an
 * edge of another, a little to one side, there is a crack between them, up
 * to about half a pixel wide in the game's models. The PS1 rounds most of
 * them closed and hides the rest between its pixels, but at higher scales
 * they show. Moving the edges on both sides out closes them, and makes
 * models a little bigger, by less than the PS1 moves corners rounding them.
 * Semi-transparent triangles keep their size, as where they overlapped they
 * would be blended twice. The geometry shader moves them, which sees a
 * triangle's three corners together.
 */
#define EXPANSION 0.3f
/* How far a corner can move, in EXPANSIONs: a sharp corner's edges meet far out, which would lengthen a spike. */
#define MITER_LIMIT 2.0f
/*
 * A triangle is moved out by no more than it is thick, from its longest
 * edge to the corner across, so that a thin one, such as a face seen edge
 * on, which the PS1 draws as a few scattered pixels, doesn't become a solid
 * line. One thinner than this, in the PS1's pixels, such as half of a quad
 * with two corners at the same point, is left as it is: its area is lost in
 * float rounding, and with it where its texels would carry out to.
 */
#define LEAST_EXPANDED_THICKNESS (1.0f / 256)
/*
 * How much farther from the camera than it is, as a part of its distance,
 * the strip a triangle is moved out by is put. The strip is there to fill
 * cracks, and is to lose to any face really there: at the same depth, it
 * would fight the neighbour it overlaps. It is also kept no nearer than the
 * triangle's nearest corner: carried on past a face seen almost edge on,
 * whose depth changes a lot in a fraction of a pixel, it would come out well
 * in front of the face beside it. A guess: enough for the neighbour's own
 * slope within the strip, and little enough that the strip stays in front
 * of what is behind a crack.
 */
#define EXPANSION_PUSH (1.0f / 1024)

/*
 * Which texels a batch draws. A semi-transparent textured primitive is only
 * semi-transparent where its texels have the mask bit set, and OpenGL
 * blends all of a draw or none of it, so such a primitive of the world, or
 * one that subtracts, is drawn twice: its other texels without blending,
 * then those with it. A flat one is drawn once (see BLENDED_BY_VERTEX).
 */
#define TEXELS_ALL 0
#define TEXELS_OPAQUE 1
#define TEXELS_SEMI_TRANSPARENT 2

/* An image drawn over what is there all of the way, as it is (OpenGl_DrawImage). */
#define FULL_OPACITY 1.0f

/*
 * A pixel's stencil value says what drew it last: anything flat, drawn in
 * the game's order; one of the world's things (see OpenGl_DrawThingBatch);
 * or the world's ground (see OpenGl_DrawGroundBatch). A thing's is greater
 * than a flat pixel's, and the ground's than a thing's.
 */
#define STENCIL_FLAT 0
#define STENCIL_THING 1
#define STENCIL_GROUND 2
#define STENCIL_MASK 0xFF

/*
 * How much nearer the camera, as a part of its distance, what lies on a
 * surface writes its depth (see OpenGl_DrawOnSurfaceBatch): enough that the
 * surface, drawn again after it at the same place, stays behind it, and
 * little enough that what stands on the surface, as feet do, still shows in
 * front of it. A guess, judged by eye.
 */
#define ON_SURFACE_PULL (1.0f / 256)

/*
 * With shadows hidden by depth (OpenGl_DrawHiddenOnSurfaceBatch), how much
 * farther from the camera than what is there, as a part of its distance,
 * what lies on a surface may be and still be drawn. Over the ground, more
 * than a flat shadow sinks under a slope or a bump, and less than the floor
 * is behind the top of a block that stands on it. Over a thing, little
 * enough that a foot on the shadow hides it, and enough for the shadow of
 * another thing to lie over one already drawn. Guesses, not yet judged by
 * the owner.
 */
#define OVER_GROUND_SLACK (1.0f / 16)
#define OVER_THING_SLACK (1.0f / 128)
/* The bit of a pixel's stencil value that only a pixel marked has: marking inverts the value. */
#define STENCIL_MARKED_BIT 0x80

/*
 * The silhouette (see OpenGl_DrawSilhouette): its colour, how much of a pixel
 * it makes, and how much farther from the camera than the ground there, as
 * a part of his distance, Mega Man is before it is drawn, so that a foot
 * sunk a little into a slope doesn't show as one. Guesses, not yet judged
 * by the owner.
 */
#define SILHOUETTE_COLOR vec3(0.45, 0.7, 1.0)
#define SILHOUETTE_SHARE 0.5
#define SILHOUETTE_SLACK (1.0f / 64)
/*
 * The most vertices a frame draws itself that have a part drawn once the
 * world is (see LaterRun), and the most runs of them and of kept triangles.
 */
#define LATER_VERTICES_MOST 8192
#define LATER_RUNS_MOST 256

/*
 * How much farther than the nearest of the ground at a pixel, as a part of
 * its distance, a piece of the ground can be and still be drawn there in
 * the game's order (see OpenGl_DrawGroundBatch). It has to cover pieces
 * that meet along an edge and overlap there by a sliver, the same surface
 * give or take float noise, or a corner the game worked out from whole
 * numbers that is only nearly on its neighbour's edge. A guess: with every
 * corner's distance nudged by a millionth each picture, seams that flicker
 * by depth alone hold still with this. Little enough that a pillar clearly
 * in front of the wall it stands against always hides it: at a 256th, the
 * wall came out over the pillar's edge by turns.
 */
#define GROUND_TIE (1.0f / 1024)

/*
 * How much nearer the camera than it is, as a part of its distance, a piece
 * of the ground cut out by its texture is put. The tattered cloth of Saul
 * Kada's stalls hangs in the same place as the faces of their poles, and in
 * the game's order either came out on top, by the camera's angle, so the
 * cloth over the poles came and went. Put nearer by a little more than
 * GROUND_TIE, it is always on top. A guess at how much more: enough for
 * corners rounded to whole numbers, and little enough that a pole in front
 * of the cloth stays there.
 */
#define CUT_OUT_PULL (GROUND_TIE + 1.0f / 1024)

/*
 * The same for the world's things (see OpenGl_DrawThingBatch), only as wide
 * as float rounding: enough for faces in one place, as the front and back
 * of the Shining Laser's scope are, and far too narrow for the faces that
 * swap places at Mega Man's neck and elbows by the game's order.
 */
#define THING_TIE (1.0f / 65536)

/*
 * SZ, the GTE's depth, has 16 bits. A face's depth buffer value is the
 * base 2 logarithm of its distance over this many, from 0 to 1: the depth
 * buffer's 24 bits then tell apart distances less than a millionth of
 * themselves apart, near the camera or far from it.
 */
#define DEPTH_BITS 16

/*
 * How near the camera, in the GTE's depth, a triangle in perspective is
 * drawn: what is nearer is cut off. The GTE projects nothing exactly nearer
 * than half its distance to the screen (192 in this game), but a polygon
 * from there to here is drawn where it is (precision.h). A guess: nearer
 * than this, the camera is grazing what it draws, as it does the walls of
 * the Abandoned Mine's corridors, which would cover the screen; in the
 * areas toured, nothing else drawn comes this near.
 */
#define NEAREST_DRAWN 32.0f

/* How much of video memory a texture page covers, at each depth, and a CLUT. */
#define PAGE_WIDTH_4_BIT 64
#define PAGE_WIDTH_8_BIT 128
#define PAGE_WIDTH_15_BIT 256
#define PAGE_HEIGHT 256
#define CLUT_WIDTH_4_BIT 16
#define CLUT_WIDTH_8_BIT 256

/* A vertex as the shaders take it: its primitive's style goes with each. */
typedef struct OpenGlVertex {
    float x; /* in video memory, at the PS1's resolution */
    float y;
    /*
     * Its distance from the camera, which OpenGL uses to put colours and
     * texels across a primitive in perspective, or 1 for every vertex of a
     * primitive drawn as the PS1 draws it, straight across the screen.
     */
    float w;
    float u; /* the texel, in the texture page */
    float v;
    u16 texture_page[2]; /* x and y in video memory */
    u16 clut[2];
    u8 texture_window[4]; /* mask x and y, offset x and y, in pixels */
    u8 color[3];
    u8 texture_depth;
    u16 flags;
    u8 blend; /* BLEND_NONE, or BLEND_FIRST_MODE more than a semi-transparency mode (see BLENDED_BY_VERTEX) */
    /*
     * An expanded or filtered triangle's texels, or a rectangle's: the least
     * u and v of its corners, then the most, which for a rectangle can be
     * past the texture page's 255, where it wraps round.
     */
    u16 texel_range[4];
} OpenGlVertex;

typedef struct VertexInput {
    const char *name;
    GLint size;
    GLenum type;
    s32 integer; /* given to the shader as integers, not converted to floats */
    size_t offset;
} VertexInput;

static const VertexInput gVertexInputs[] = {
    {"position", 2, GL_FLOAT, FALSE, offsetof(OpenGlVertex, x)},
    {"w", 1, GL_FLOAT, FALSE, offsetof(OpenGlVertex, w)},
    {"texel", 2, GL_FLOAT, FALSE, offsetof(OpenGlVertex, u)},
    {"texture_page", 2, GL_UNSIGNED_SHORT, TRUE, offsetof(OpenGlVertex, texture_page)},
    {"clut", 2, GL_UNSIGNED_SHORT, TRUE, offsetof(OpenGlVertex, clut)},
    {"texture_window", 4, GL_UNSIGNED_BYTE, TRUE, offsetof(OpenGlVertex, texture_window)},
    {"color", 3, GL_UNSIGNED_BYTE, FALSE, offsetof(OpenGlVertex, color)},
    {"texture_depth", 1, GL_UNSIGNED_BYTE, TRUE, offsetof(OpenGlVertex, texture_depth)},
    {"flags", 1, GL_UNSIGNED_SHORT, TRUE, offsetof(OpenGlVertex, flags)},
    {"blend", 1, GL_UNSIGNED_BYTE, TRUE, offsetof(OpenGlVertex, blend)},
    {"texel_range", 4, GL_UNSIGNED_SHORT, TRUE, offsetof(OpenGlVertex, texel_range)},
};

/*
 * A vertex of a triangle kept on the GPU (Renderer.keep_triangle): the
 * vertex as its frame drew it, and how the vertex shader moves it for a
 * moment between that frame and the one before (see KeptCorner). A
 * triangle scaled across for widescreen moves across by as much less. One
 * that moves on the screen has how far across and down it was drawn in the
 * frame before, from where it is drawn, as place_before's first two.
 */
typedef struct KeptVertex {
    OpenGlVertex vertex;
    float place_now[3];
    float place_before[3];
    float screen_scale[2];
    u8 motion; /* MOTION_IN_WORLD, MOTION_IN_VIEW or MOTION_ON_SCREEN */
} KeptVertex;

/* What a kept vertex has besides a vertex's own inputs, which every other vertex leaves at 0: MOTION_NONE. */
static const VertexInput gMotionInputs[] = {
    {"place_now", 3, GL_FLOAT, FALSE, offsetof(KeptVertex, place_now)},
    {"place_before", 3, GL_FLOAT, FALSE, offsetof(KeptVertex, place_before)},
    {"screen_scale", 2, GL_FLOAT, FALSE, offsetof(KeptVertex, screen_scale)},
    {"motion", 1, GL_UNSIGNED_BYTE, TRUE, offsetof(KeptVertex, motion)},
};

/* A semi-transparency mode: the front pixel and the back one, each times a factor, added or subtracted. */
typedef struct BlendMode {
    GLenum equation;
    GLenum front_factor;
    GLenum back_factor;
    float constant; /* GL_CONSTANT_COLOR's value */
} BlendMode;

/*
 * A batch's blending in place of a semi-transparency mode: each pixel says
 * itself how much of the one behind it stays, as the fragment shader's
 * second output, and comes already times its own share. Flat primitives,
 * which the PS1's order alone places, are all blended so, each as its
 * vertices' `blend` says, an opaque one keeping nothing of what is behind:
 * opaque and semi-transparent ones then share a batch, and a textured one
 * is drawn once, its texels without the mask bit keeping nothing either.
 * Drawn each as OpenGL blends, a snowfall's flakes or a screen of text took
 * two batches a primitive, some thousand of a frame's. A mode that
 * subtracts can't leave an opaque texel as it is, and the world's
 * semi-transparent primitives leave the depth as it was, which a batch
 * does for all of itself or none: those keep OpenGL's blending.
 */
#define BLENDED_BY_VERTEX 4

static const BlendMode gBlendModes[] = {
    [SEMI_HALF] = {GL_FUNC_ADD, GL_CONSTANT_COLOR, GL_CONSTANT_COLOR, 0.5f},
    [SEMI_ADD] = {GL_FUNC_ADD, GL_ONE, GL_ONE, 0.0f},
    [SEMI_SUBTRACT] = {GL_FUNC_REVERSE_SUBTRACT, GL_ONE, GL_ONE, 0.0f},
    [SEMI_QUARTER] = {GL_FUNC_ADD, GL_CONSTANT_COLOR, GL_ONE, 0.25f},
    [BLENDED_BY_VERTEX] = {GL_FUNC_ADD, GL_ONE, GL_SRC1_COLOR, 0.0f},
};

/* A rectangle of video memory, its right and bottom exclusive. */
typedef struct VramRect {
    s32 left;
    s32 top;
    s32 right;
    s32 bottom;
} VramRect;

/*
 * How a primitive is placed among the others: flat, in the game's order,
 * as the PS1 draws everything; or as part of the world, the triangles the
 * GTE projected whose corners' exact positions are known, drawn in
 * perspective. The world is its ground, the area's cells and tiles, in the
 * game's order among themselves (see OpenGl_DrawGroundBatch); its things,
 * such as characters, objects and drops, hiding and hidden by the rest of
 * the world by depth (see OpenGl_DrawThingBatch); and what lies on a
 * surface of the world, as a shadow on the ground does, in the game's order
 * but not covered by the surface drawn after it (see
 * OpenGl_DrawOnSurfaceBatch).
 */
typedef enum Placement {
    PLACED_FLAT,
    PLACED_GROUND,
    PLACED_THING,
    PLACED_ON_SURFACE,
    /* A thing that is Mega Man's, while what the ground hides of him is drawn as a silhouette (see OpenGl_DrawSilhouette). */
    PLACED_PLAYER,
    /* A thing drawn over all that was drawn before it, the world too, as in a box in front of the world. */
    PLACED_IN_FRONT,
} Placement;

/*
 * What a batch's primitives share: how they are blended, which texels they
 * draw, their drawing area, and how they are placed.
 */
typedef struct BatchState {
    s32 blended;
    u32 semi_mode; /* 0 if not blended; BLENDED_BY_VERTEX for flat primitives */
    s32 texels_drawn;
    VramRect area; /* in pixels of the scaled video memory */
    Placement placement;
} BatchState;

/* No part of video memory: whatever is added to it with MIN and MAX is what it becomes. */
static const VramRect gNothing = {VRAM_WIDTH, VRAM_HEIGHT, 0, 0};

/* What the vertex shader hands on of a corner, and the geometry shader of a triangle's to the fragment shader. */
#define GLSL_CORNER_FIELDS                \
    "    vec2 texel;\n"                   \
    "    vec3 color;\n"                   \
    "    flat uvec2 texture_page;\n"      \
    "    flat uvec2 clut;\n"              \
    "    flat uvec4 texture_window;\n"    \
    "    flat uint texture_depth;\n"      \
    "    flat uint flags;\n"              \
    "    flat uint blend;\n"              \
    "    flat uvec4 texel_range;\n"

/*
 * What else the geometry shader hands on: how much of each of the triangle's
 * own corners a point is made of, negative in the strip it was moved out by,
 * and how far from the camera the nearest of them is.
 */
#define GLSL_PRIMITIVE_FIELDS                 \
    GLSL_CORNER_FIELDS                        \
    "    noperspective vec3 corner_shares;\n" \
    "    flat float nearest_corner;\n"

/*
 * Each corner goes on to the geometry shader as it is given, but a kept
 * triangle's, which is first moved to where it is at the moment: by how
 * far its place at the moment, part of the way from where it was in the
 * frame before, is projected from where the frame drew it, as
 * Interpolation_MoveTriangle moves a corner in the world; or, one that
 * moves on the screen, by what is left of its way from where the frame
 * before drew it. Its places are
 * measured from the frame's camera, so `camera_step` is where the camera
 * of the moment is. The depth is kept off the camera's plane, as the GTE's
 * is beyond its limits (Gte_DepthBeyond). A triangle is drawn `farther`
 * from the camera, as a part of its distance, where it is on the screen:
 * w times as much at each corner changes its depth alone.
 */
static const char gVertexShader[] =
    "#version 330 core\n"
    GLSL_DEFINE(MOTION_NONE)
    GLSL_DEFINE(MOTION_IN_WORLD)
    GLSL_DEFINE(MOTION_ON_SCREEN)
    GLSL_DEFINE(GTE_LEAST_DEPTH)
    "uniform float fraction;\n"
    "uniform mat3 camera_now;\n"
    "uniform mat3 camera_then;\n"
    "uniform vec3 camera_step;\n"
    "uniform float farther;\n"
    "in vec3 place_now;\n"
    "in vec3 place_before;\n"
    "in vec2 screen_scale;\n"
    "in uint motion;\n"
    "in vec2 position;\n"
    "in float w;\n"
    "in vec2 texel;\n"
    "in uvec2 texture_page;\n"
    "in uvec2 clut;\n"
    "in uvec4 texture_window;\n"
    "in vec3 color;\n"
    "in uint texture_depth;\n"
    "in uint flags;\n"
    "in uint blend;\n"
    "in uvec4 texel_range;\n"
    "out Corner {\n"
    /* In video memory, at the PS1's resolution, and how far from the camera (see OpenGlVertex). */
    "    vec2 position;\n"
    "    float w;\n"
    GLSL_CORNER_FIELDS
    "} corner;\n"
    "float DepthBeyond(float depth) {\n"
    "    return abs(depth) < GTE_LEAST_DEPTH ? (depth < 0.0 ? -GTE_LEAST_DEPTH : GTE_LEAST_DEPTH) : depth;\n"
    "}\n"
    "void main() {\n"
    "    corner.position = position;\n"
    "    corner.w = w;\n"
    "    if (motion == uint(MOTION_ON_SCREEN)) {\n"
    "        corner.position += place_before.xy * (1.0 - fraction);\n"
    "    } else if (motion != uint(MOTION_NONE)) {\n"
    /* Not mix(): a corner that stands still has the same place at every moment, to the last bit. */
    "        vec3 view_now = place_now;\n"
    "        vec3 view_then = place_before + (place_now - place_before) * fraction;\n"
    "        if (motion == uint(MOTION_IN_WORLD)) {\n"
    "            view_now = camera_now * place_now;\n"
    "            view_then = camera_then * (view_then - camera_step);\n"
    "        }\n"
    "        float depth_now = DepthBeyond(view_now.z);\n"
    "        float depth_then = DepthBeyond(view_then.z);\n"
    "        corner.position += screen_scale * (view_then.xy / depth_then - view_now.xy / depth_now);\n"
    "        corner.w = (corner.w + depth_then - depth_now) * (1.0 + farther);\n"
    "    }\n"
    "    corner.texel = texel;\n"
    "    corner.color = color;\n"
    "    corner.texture_page = texture_page;\n"
    "    corner.clut = clut;\n"
    "    corner.texture_window = texture_window;\n"
    "    corner.texture_depth = texture_depth;\n"
    "    corner.flags = flags;\n"
    "    corner.blend = blend;\n"
    "    corner.texel_range = texel_range;\n"
    "}\n";

/*
 * Takes a triangle's three corners together: moves its edges out if it is
 * to be drawn bigger than it is (see EXPANSION), and puts each corner where
 * OpenGL draws it.
 */
static const char gGeometryShader[] =
    "#version 330 core\n"
    GLSL_DEFINE(PIXEL_CENTER)
    GLSL_DEFINE(EDGE_NUDGE)
    GLSL_DEFINE(NEAREST_DRAWN)
    GLSL_DEFINE(VERTEX_IN_PERSPECTIVE)
    GLSL_DEFINE(VERTEX_EXPANDED)
    GLSL_DEFINE(EXPANSION)
    GLSL_DEFINE(MITER_LIMIT)
    GLSL_DEFINE(LEAST_EXPANDED_THICKNESS)
    "layout(triangles) in;\n"
    "layout(triangle_strip, max_vertices = 3) out;\n"
    "uniform int vram_scale;\n"
    "uniform bool multisampled;\n"
    /* The rectangle of video memory drawn into, at the PS1's resolution: all of it, or a picture's. */
    "uniform ivec2 target_origin;\n"
    "uniform ivec2 target_size;\n"
    "in Corner {\n"
    "    vec2 position;\n"
    "    float w;\n"
    GLSL_CORNER_FIELDS
    "} corners[];\n"
    "out Primitive {\n"
    GLSL_PRIMITIVE_FIELDS
    "} primitive;\n"
    /*
     * A triangle's corners as they are drawn: where, how far from the camera,
     * the texel and colour there, and how much of each corner given it is.
     */
    "struct Drawn {\n"
    "    vec2 position;\n"
    "    float w;\n"
    "    vec2 texel;\n"
    "    vec3 color;\n"
    "    vec3 corner_shares;\n"
    "};\n"
    /* Twice the area of the triangle from a to b to a point: positive if it turns one way, negative the other. */
    "float TwiceArea(vec2 a, vec2 b, vec2 point) {\n"
    "    return (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);\n"
    "}\n"
    /* The unit vector at right angles to a triangle's edge from a to b, away from the triangle. */
    "vec2 OutwardNormal(vec2 a, vec2 b, float twice_area) {\n"
    "    vec2 along = b - a;\n"
    /* (along.y, -along.x) is on the side of the edge where TwiceArea is negative. */
    "    float outward = twice_area > 0.0 ? 1.0 : -1.0;\n"
    "    return outward * vec2(along.y, -along.x) / length(along);\n"
    "}\n"
    /*
     * How far a corner moves to put the edges either side of it `expansion`
     * further out: along the sum of their outward normals, to where the
     * moved edges meet, or MITER_LIMIT times `expansion` at most. The sum is
     * twice the cosine of half the angle between the normals long, and the
     * moved edges meet `expansion` over that cosine out.
     */
    "vec2 CornerOffset(vec2 normal_before, vec2 normal_after, float expansion) {\n"
    "    vec2 sum = normal_before + normal_after;\n"
    "    float sum_length = length(sum);\n"
    "    return sum / sum_length * min(2.0 / sum_length, MITER_LIMIT) * expansion;\n"
    "}\n"
    /* How thick a triangle is, from its longest edge to the corner across: twice its area over that edge's length. */
    "float Thickness(Drawn triangle[3], float twice_area) {\n"
    "    float longest = max(distance(triangle[0].position, triangle[1].position),\n"
    "                        max(distance(triangle[1].position, triangle[2].position),\n"
    "                            distance(triangle[2].position, triangle[0].position)));\n"
    "    return longest > 0.0 ? abs(twice_area) / longest : 0.0;\n"
    "}\n"
    /*
     * The corner a triangle would have at a point of its plane, outside it
     * or in it: the texel and colour OpenGL would put there, across the
     * triangle in perspective, where a value over w and 1 over w go
     * straight across the screen, not the value. FALSE for a point on or
     * beyond the plane's horizon, which has none. A colour carried out past
     * the corners is kept to what a channel holds.
     */
    "bool Extrapolate(Drawn triangle[3], float twice_area, vec2 point, out Drawn corner) {\n"
    "    float inverse_w = 0.0;\n"
    "    vec2 texel = vec2(0.0);\n"
    "    vec3 color = vec3(0.0);\n"
    "    vec3 shares;\n"
    "    for (int i = 0; i < 3; i++) {\n"
    /* The point's barycentric coordinates: how much of each corner it is made of, negative for one it is beyond. */
    "        shares[i] = TwiceArea(triangle[(i + 1) % 3].position, triangle[(i + 2) % 3].position, point)\n"
    "                  / twice_area;\n"
    "        inverse_w += shares[i] / triangle[i].w;\n"
    "        texel += shares[i] * triangle[i].texel / triangle[i].w;\n"
    "        color += shares[i] * triangle[i].color / triangle[i].w;\n"
    "    }\n"
    /* Not `inverse_w <= 0.0`: a sum that isn't a number has no corner either. */
    "    if (!(inverse_w > 0.0)) {\n"
    "        return false;\n"
    "    }\n"
    "    corner = Drawn(point, 1.0 / inverse_w, texel / inverse_w, clamp(color / inverse_w, 0.0, 255.0),\n"
    "                   shares);\n"
    "    return true;\n"
    "}\n"
    /*
     * A triangle moved out at each edge by EXPANSION, or by its thickness
     * if it is thinner, its texels and colours carried out with them. FALSE,
     * leaving it as it is, if it is cut off near the camera, where its
     * edges lead off anywhere, is thinner than LEAST_EXPANDED_THICKNESS, or
     * a corner would move past the horizon.
     */
    "bool Expand(inout Drawn triangle[3]) {\n"
    "    if (min(triangle[0].w, min(triangle[1].w, triangle[2].w)) < NEAREST_DRAWN) {\n"
    "        return false;\n"
    "    }\n"
    "    float twice_area = TwiceArea(triangle[0].position, triangle[1].position, triangle[2].position);\n"
    "    float thickness = Thickness(triangle, twice_area);\n"
    "    if (thickness < LEAST_EXPANDED_THICKNESS) {\n"
    "        return false;\n"
    "    }\n"
    /* Edge i runs from corner i to the next, so corner i is between edges i - 1 and i. */
    "    vec2 normals[3];\n"
    "    for (int i = 0; i < 3; i++) {\n"
    "        normals[i] = OutwardNormal(triangle[i].position, triangle[(i + 1) % 3].position, twice_area);\n"
    "    }\n"
    "    Drawn expanded[3];\n"
    "    for (int i = 0; i < 3; i++) {\n"
    "        vec2 offset = CornerOffset(normals[(i + 2) % 3], normals[i], min(EXPANSION, thickness));\n"
    "        if (!Extrapolate(triangle, twice_area, triangle[i].position + offset, expanded[i])) {\n"
    "            return false;\n"
    "        }\n"
    "    }\n"
    "    triangle = expanded;\n"
    "    return true;\n"
    "}\n"
    "void main() {\n"
    "    vec2 framebuffer_size = vec2(target_size) * float(vram_scale);\n"
    "    float nudge = multisampled ? 0.0 : PIXEL_CENTER - EDGE_NUDGE;\n"
    "    uint flags = corners[0].flags;\n"
    "    Drawn triangle[3];\n"
    "    for (int i = 0; i < 3; i++) {\n"
    "        vec3 shares = vec3(0.0);\n"
    "        shares[i] = 1.0;\n"
    "        triangle[i] = Drawn(corners[i].position, corners[i].w, corners[i].texel, corners[i].color, shares);\n"
    "    }\n"
    "    float nearest_corner = min(triangle[0].w, min(triangle[1].w, triangle[2].w));\n"
    "    if ((flags & uint(VERTEX_EXPANDED)) != 0u && !Expand(triangle)) {\n"
    "        flags &= ~uint(VERTEX_EXPANDED);\n"
    "    }\n"
    "    for (int i = 0; i < 3; i++) {\n"
    "        vec2 in_framebuffer = (triangle[i].position - vec2(target_origin)) * float(vram_scale) + nudge;\n"
    /*
     * To OpenGL's -1 to 1 across the framebuffer, whose first row is the
     * target's, times w, which OpenGL undoes. OpenGL draws only where z is
     * no less than -w: a triangle in perspective is cut off where it passes
     * NEAREST_DRAWN from the camera, and a corner behind it, at a negative w,
     * is where the triangle's edges lead.
     */
    "        float nearest = (flags & uint(VERTEX_IN_PERSPECTIVE)) != 0u ? NEAREST_DRAWN : 0.0;\n"
    "        gl_Position = vec4((in_framebuffer / framebuffer_size * 2.0 - 1.0) * triangle[i].w, -nearest,\n"
    "                           triangle[i].w);\n"
    "        primitive.texel = triangle[i].texel;\n"
    "        primitive.color = triangle[i].color;\n"
    "        primitive.texture_page = corners[i].texture_page;\n"
    "        primitive.clut = corners[i].clut;\n"
    "        primitive.texture_window = corners[i].texture_window;\n"
    "        primitive.texture_depth = corners[i].texture_depth;\n"
    "        primitive.flags = flags;\n"
    "        primitive.blend = corners[i].blend;\n"
    "        primitive.texel_range = corners[i].texel_range;\n"
    "        primitive.corner_shares = triangle[i].corner_shares;\n"
    "        primitive.nearest_corner = nearest_corner;\n"
    "        EmitVertex();\n"
    "    }\n"
    "    EndPrimitive();\n"
    "}\n";

static const char gFragmentShader[] =
    GLSL_VRAM_PREAMBLE
    GLSL_DEFINE(DEPTH_4_BIT)
    GLSL_DEFINE(DEPTH_8_BIT)
    GLSL_DEFINE(EDGE_NUDGE)
    GLSL_DEFINE(VERTEX_TEXTURED)
    GLSL_DEFINE(VERTEX_RAW_TEXTURE)
    GLSL_DEFINE(VERTEX_DITHERED)
    GLSL_DEFINE(VERTEX_SET_MASK)
    GLSL_DEFINE(VERTEX_EXPANDED)
    GLSL_DEFINE(EXPANSION_PUSH)
    GLSL_DEFINE(VERTEX_CUT_OUT)
    GLSL_DEFINE(CUT_OUT_PULL)
    GLSL_DEFINE(VERTEX_FILTERED)
    GLSL_DEFINE(VERTEX_TEXELS_KEPT)
    GLSL_DEFINE(SILHOUETTE_COLOR)
    GLSL_DEFINE(SILHOUETTE_SHARE)
    GLSL_DEFINE(TEXELS_OPAQUE)
    GLSL_DEFINE(TEXELS_SEMI_TRANSPARENT)
    GLSL_DEFINE(BLEND_NONE)
    GLSL_DEFINE(BLEND_FIRST_MODE)
    GLSL_DEFINE(DEPTH_BITS)
    /* How far OpenGL's interpolation can be from exact: added before rounding down, so whole numbers stay whole. */
    "#define INTERPOLATION_ERROR (1.0 / 1024.0)\n"
    "uniform sampler2D vram;\n"
    "uniform int dither[16];\n"
    "uniform int texels_drawn;\n"
    /* True colour: colours keep their 8 bits a channel, with nothing dithered, rather than the GPU's 5. */
    "uniform bool true_color;\n"
    "uniform bool multisampled;\n"
    "uniform ivec2 target_origin;\n"
    /* The world's primitives taking the pixels they cover for it (see OpenGl_TakePixels). */
    "uniform bool taking_pixels;\n"
    /* What the ground hides of Mega Man drawn over it, as his shape alone (see OpenGl_DrawSilhouette). */
    "uniform bool silhouette;\n"
    /*
     * How much nearer the camera the depth is put, as a part of the
     * distance (see OpenGl_DrawOnSurfaceBatch, OpenGl_DrawGroundBatch and
     * OpenGl_DrawThingBatch).
     */
    "uniform float pull;\n"
    "uniform bool without_strips;\n"
    "in Primitive {\n"
    GLSL_PRIMITIVE_FIELDS
    "} primitive;\n"
    "layout(location = 0, index = 0) out vec4 pixel;\n"
    /* How much of the pixel behind stays, where the batch is blended by vertex (see BLENDED_BY_VERTEX). */
    "layout(location = 0, index = 1) out vec4 behind_kept;\n"
    /* Each semi-transparency mode's share of the front pixel and of the one behind; the subtracting mode's aren't used. */
    "const float FRONT_SHARES[4] = float[4](0.5, 1.0, 1.0, 0.25);\n"
    "const float BEHIND_SHARES[4] = float[4](0.5, 1.0, 1.0, 1.0);\n"
    /* An attribute's value at the PS1's sample point: unless multisampled, EDGE_NUDGE up and left of OpenGL's. */
    "vec2 AtSamplePoint(vec2 value) {\n"
    "    return multisampled ? value : value - EDGE_NUDGE * (dFdx(value) + dFdy(value));\n"
    "}\n"
    "vec3 AtSamplePoint(vec3 value) {\n"
    "    return multisampled ? value : value - EDGE_NUDGE * (dFdx(value) + dFdy(value));\n"
    "}\n"
    /*
     * A texel position kept to the texels a primitive's corners span. The
     * strip an expanded triangle is expanded by repeats those along its
     * edges, not their neighbours in the texture page. A rectangle squeezed
     * for widescreen has edges that fall between the framebuffer's pixels,
     * so a sample just short of its far edge would be rounded up past it by
     * INTERPOLATION_ERROR, or, multisampled without supersampling, be read
     * at a pixel's middle beyond it: a seam between sprites drawn side by
     * side, as the minimap's squares are. So has a triangle placed on the
     * screen that smooth motion moves, as the blizzard's tiles are. The last
     * row and column are left out: a triangle in precise geometry shows
     * those only where an edge passes exactly through a pixel's sample
     * point, and a rectangle never.
     */
    "vec2 InTexelRange(vec2 position) {\n"
    "    vec2 first = vec2(primitive.texel_range.xy);\n"
    "    vec2 last = max(vec2(primitive.texel_range.zw) - INTERPOLATION_ERROR, first);\n"
    "    return clamp(position, first, last);\n"
    "}\n"
    /*
     * A texel of the primitive's texture page, through its CLUT unless it
     * is 15-bit. The texture window repeats part of the page: the bits of
     * the texel's position in its mask come from its offset instead. A
     * 15-bit texel is a pixel of video memory itself, which may have been
     * drawn at the resolution scale, as when the game draws its own picture
     * as a texture: it is read from the pixel of its square that the
     * position is in.
     */
    "uint Texel(vec2 position) {\n"
    "    uvec2 window_mask = primitive.texture_window.xy;\n"
    "    uvec2 window_offset = primitive.texture_window.zw;\n"
    "    uvec2 uv = (uvec2(position) & 0xFFu & ~window_mask) | (window_offset & window_mask);\n"
    "    ivec2 in_square = ivec2(fract(position) * float(vram_scale));\n"
    "    ivec2 page = ivec2(primitive.texture_page);\n"
    "    ivec2 clut = ivec2(primitive.clut);\n"
    "    int y = page.y + int(uv.y);\n"
    "    uint index;\n"
    "    switch (int(primitive.texture_depth)) {\n"
    "    case DEPTH_4_BIT:\n"
    "        index = (VramPixel(vram, page.x + int(uv.x / 4u), y) >> (uv.x % 4u * 4u)) & 0xFu;\n"
    "        break;\n"
    "    case DEPTH_8_BIT:\n"
    "        index = (VramPixel(vram, page.x + int(uv.x / 2u), y) >> (uv.x % 2u * 8u)) & 0xFFu;\n"
    "        break;\n"
    "    default:\n"
    "        return VramSquarePixel(vram, page.x + int(uv.x), y, in_square);\n"
    "    }\n"
    "    return VramPixel(vram, clut.x + int(index), clut.y);\n"
    "}\n"
    /* A texel looked up: its colour's 5-bit channels, its mask bit, and whether it is transparent, as 0 is. */
    "struct Sample {\n"
    "    vec3 channels;\n"
    "    uint mask_bit;\n"
    "    bool transparent;\n"
    "};\n"
    "Sample Nearest(vec2 position) {\n"
    "    uint texel = Texel(position);\n"
    "    return Sample(vec3(uvec3(texel, texel >> 5, texel >> 10) & 31u), texel >> 15, texel == 0u);\n"
    "}\n"
    /*
     * Bilinear filtering: the four texels around a position, each weighted
     * by how near its middle is, kept to the texels the triangle's corners
     * span (see InTexelRange), so that its neighbours in the texture page
     * don't bleed in. Transparent texels count for nothing: the others'
     * colours are averaged, and the position is transparent where they weigh
     * less than half. The mask bit is the heaviest opaque texel's.
     */
    "Sample Bilinear(vec2 position) {\n"
    "    vec2 corner = position - 0.5;\n"
    "    ivec2 first_texel = ivec2(floor(corner));\n"
    "    vec2 toward_next = fract(corner);\n"
    "    ivec2 least = ivec2(primitive.texel_range.xy);\n"
    "    ivec2 most = max(ivec2(primitive.texel_range.zw) - 1, least);\n"
    "    vec3 sum = vec3(0.0);\n"
    "    float opaque_weight = 0.0;\n"
    "    float heaviest = 0.0;\n"
    "    uint mask_bit = 0u;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        ivec2 offset = ivec2(i & 1, i >> 1);\n"
    "        vec2 weights = mix(1.0 - toward_next, toward_next, vec2(offset));\n"
    "        float weight = weights.x * weights.y;\n"
    "        Sample texel = Nearest(vec2(clamp(first_texel + offset, least, most)) + 0.5);\n"
    "        if (!texel.transparent) {\n"
    "            sum += texel.channels * weight;\n"
    "            opaque_weight += weight;\n"
    "            if (weight > heaviest) {\n"
    "                heaviest = weight;\n"
    "                mask_bit = texel.mask_bit;\n"
    "            }\n"
    "        }\n"
    "    }\n"
    "    vec3 channels = opaque_weight > 0.0 ? sum / opaque_weight : vec3(0.0);\n"
    "    return Sample(channels, mask_bit, opaque_weight < 0.5);\n"
    "}\n"
    /* Whether the pixel is in the strip its triangle was moved out by (see EXPANSION). */
    "bool InStrip() {\n"
    "    vec3 shares = primitive.corner_shares;\n"
    "    return (primitive.flags & uint(VERTEX_EXPANDED)) != 0u && min(shares.x, min(shares.y, shares.z)) < 0.0;\n"
    "}\n"
    /*
     * How far from the camera the pixel is. In perspective, gl_FragCoord.w is
     * 1 over that. The strip an expanded triangle is moved out by is put
     * farther (see EXPANSION_PUSH), and the rest of what is cut out nearer
     * (see CUT_OUT_PULL).
     */
    "float DistanceFromCamera() {\n"
    "    float distance = 1.0 / gl_FragCoord.w;\n"
    "    if (InStrip()) {\n"
    "        distance = max(distance, primitive.nearest_corner) * (1.0 + EXPANSION_PUSH);\n"
    "    } else if ((primitive.flags & uint(VERTEX_CUT_OUT)) != 0u) {\n"
    "        distance *= 1.0 - CUT_OUT_PULL;\n"
    "    }\n"
    "    return distance;\n"
    "}\n"
    /* An 8-bit-per-channel colour down to the GPU's 5 bits, after adding the dither offset. */
    "uvec3 To5Bits(ivec3 color, int dither_offset) {\n"
    "    return uvec3(clamp(color + dither_offset, 0, 255) >> 3);\n"
    "}\n"
    "void main() {\n"
    /* Taking pixels for the world gives them the farthest depth alone. */
    "    if (taking_pixels) {\n"
    "        gl_FragDepth = 1.0;\n"
    "        return;\n"
    "    }\n"
    "    if (without_strips && InStrip()) {\n"
    "        discard;\n"
    "    }\n"
    "    int flags = int(primitive.flags);\n"
    /* The pixel of video memory, at the PS1's resolution, that this is part of. */
    "    ivec2 position = ivec2(gl_FragCoord.xy) / vram_scale + target_origin;\n"
    "    vec3 exact_color = AtSamplePoint(primitive.color);\n"
    "    ivec3 color = ivec3(exact_color + INTERPOLATION_ERROR);\n"
    "    vec2 texel_position = AtSamplePoint(primitive.texel) + INTERPOLATION_ERROR;\n"
    "    if ((flags & (VERTEX_EXPANDED | VERTEX_TEXELS_KEPT)) != 0) {\n"
    "        texel_position = InTexelRange(texel_position);\n"
    "    }\n"
    "    int dither_offset = (flags & VERTEX_DITHERED) != 0 ? dither[position.y % 4 * 4 + position.x % 4] : 0;\n"
    "    uint mask_bit = (flags & VERTEX_SET_MASK) != 0 ? 1u : 0u;\n"
    /* A semi-transparent primitive is so all over, or, textured, where its texels have the mask bit. */
    "    bool semi_transparent = true;\n"
    "    vec3 drawn;\n"
    "    if ((flags & VERTEX_TEXTURED) != 0) {\n"
    "        Sample texel = (flags & VERTEX_FILTERED) != 0 ? Bilinear(texel_position) : Nearest(texel_position);\n"
    "        if (texel.transparent || (texels_drawn == TEXELS_OPAQUE && texel.mask_bit == 1u)\n"
    "            || (texels_drawn == TEXELS_SEMI_TRANSPARENT && texel.mask_bit == 0u)) {\n"
    "            discard;\n"
    "        }\n"
    "        mask_bit |= texel.mask_bit;\n"
    "        semi_transparent = texel.mask_bit == 1u;\n"
    /*
     * Modulated, the texel is times the colour over 128: in the GPU's way,
     * its 5 bits times the colour's 8, over 16, as an 8-bit value.
     */
    "        if ((flags & VERTEX_RAW_TEXTURE) != 0) {\n"
    "            drawn = texel.channels / 31.0;\n"
    "        } else if (true_color) {\n"
    "            drawn = texel.channels / 31.0 * exact_color / 128.0;\n"
    "        } else {\n"
    "            drawn = vec3(To5Bits(ivec3(round(texel.channels)) * color >> 4, dither_offset)) / 31.0;\n"
    "        }\n"
    "    } else if (true_color) {\n"
    "        drawn = exact_color / 255.0;\n"
    "    } else {\n"
    "        drawn = vec3(To5Bits(color, dither_offset)) / 31.0;\n"
    "    }\n"
    "    float front_share = 1.0;\n"
    "    float behind_share = 0.0;\n"
    "    if (primitive.blend != uint(BLEND_NONE) && semi_transparent) {\n"
    "        front_share = FRONT_SHARES[primitive.blend - uint(BLEND_FIRST_MODE)];\n"
    "        behind_share = BEHIND_SHARES[primitive.blend - uint(BLEND_FIRST_MODE)];\n"
    "    }\n"
    /*
     * A channel is kept to 0 to 1, as the framebuffer keeps it, before its
     * share is taken: a texel times a bright colour can be more than 1.
     * Alpha, the mask bit, is never blended.
     */
    "    pixel = vec4(clamp(drawn, 0.0, 1.0) * front_share, float(mask_bit));\n"
    "    behind_kept = vec4(behind_share);\n"
    "    if (silhouette) {\n"
    "        pixel = vec4(SILHOUETTE_COLOR * SILHOUETTE_SHARE, 0.0);\n"
    "        behind_kept = vec4(1.0 - SILHOUETTE_SHARE);\n"
    "    }\n"
    "    float from_camera = (1.0 - pull) * DistanceFromCamera();\n"
    "    gl_FragDepth = clamp(log2(from_camera) / float(DEPTH_BITS), 0.0, 1.0);\n"
    "}\n";

/*
 * Draws a rectangle of an image, a framebuffer's texture at its own scale,
 * into video memory at its scale: how pixels sent from RAM, or moved
 * within video memory, reach it, as nothing can be blitted into a
 * multisampled framebuffer. The viewport is the rectangle, and one triangle
 * covers it. Each pixel drawn is read from where its middle falls in the
 * image.
 */
static const char gImageVertexShader[] =
    "#version 330 core\n"
    "void main() {\n"
    "    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0;\n"
    "    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char gImageFragmentShader[] =
    "#version 330 core\n"
    "uniform sampler2D image;\n"
    "uniform int image_scale;\n"
    "uniform int vram_scale;\n"
    /* The rectangle's corner in the image and in the framebuffer, each in its own pixels. */
    "uniform ivec2 image_origin;\n"
    "uniform ivec2 drawn_origin;\n"
    "out vec4 pixel;\n"
    "void main() {\n"
    "    ivec2 in_rectangle = ivec2(gl_FragCoord.xy) - drawn_origin;\n"
    "    pixel = texelFetch(image, image_origin + (in_rectangle * 2 + 1) * image_scale / (vram_scale * 2), 0);\n"
    "}\n";

static u32 gScale = 1;
/* The most the scale can be, for the widest texture the GPU has. */
static u32 gMaxScale;
/* How many samples the canvas and a picture keep of each pixel: more than 1 for multisample anti-aliasing. */
static u32 gSamples = 1;
static u32 gMaxSamples;
static s32 gSupersampling;
static s32 gTrueColor;
static s32 gPreciseGeometry;
static s32 gBilinearFiltering;
static s32 gShadowsHidden;
static s32 gSilhouette;
/* Video memory, a sample a pixel and no depth: primitives are drawn into the canvas over it (gCanvas). */
static GlFramebuffer gVram;
/* The copy of video memory textured primitives read, transfers to RAM come from, and the window shows. */
static GlFramebuffer gCopy;
static GlFramebuffer gTransfer; /* pixels sent from and to RAM, at the PS1's resolution */
static GLuint gProgram;
static GLint gScaleLocation;
static GLint gTexelsDrawnLocation;
static GLint gTrueColorLocation;
static GLint gMultisampledLocation;
static GLint gTargetOriginLocation;
static GLint gTargetSizeLocation;
static GLint gTakingPixelsLocation;
static GLint gSilhouetteLocation;
static GLint gPullLocation;
static GLint gWithoutStripsLocation;
static GLint gFractionLocation;
static GLint gCameraNowLocation;
static GLint gCameraThenLocation;
static GLint gCameraStepLocation;
static GLint gFartherLocation;
static GLuint gImageProgram;
static GLint gImageScaleLocation;
static GLint gImageVramScaleLocation;
static GLint gImageOriginLocation;
static GLint gImageDrawnOriginLocation;
static GLuint gVertexArray;
static GLuint gVertexBuffer;

static OpenGlVertex gBatch[BATCH_CAPACITY];
static u32 gBatchLength;
static BatchState gBatchState;

/* A kept triangle's batches: one, or for a semi-transparent textured one of the world, two (see TEXELS_OPAQUE). */
#define KEPT_STATES_MOST 2

typedef struct KeptTriangle {
    BatchState states[KEPT_STATES_MOST];
    u32 state_count;
} KeptTriangle;

/* A set of kept triangles: their vertices in a buffer of its own, and how each is drawn. */
typedef struct KeptSet {
    GLuint vertex_array;
    GLuint vertex_buffer;
    u32 scale; /* the resolution scale its batches' drawing areas are at */
    u32 count;
    KeptTriangle triangles[RENDERER_KEPT_TRIANGLES];
} KeptSet;

static KeptSet gKeptSets[RENDERER_KEPT_SETS];
/* The set being filled, between start_keeping and finish_keeping, and its vertices until they are sent to it. */
static KeptSet *gKeeping;
static KeptVertex gKeptVertices[RENDERER_KEPT_TRIANGLES * 3];

/*
 * What has been drawn into since the copy was last brought up to date: a
 * rectangle round all of it, and which rows of video memory. The rows tell
 * apart the strips of a wavering picture, which each read a row of the
 * frame and draw over it (see OpenGl_IsStale).
 */
static VramRect gStale;
static u8 gStaleRows[VRAM_HEIGHT];

/* Where primitives, fills and images are drawn: video memory, or a picture of a rectangle of it. */
typedef struct Target {
    const GlFramebuffer *framebuffer;
    s32 left; /* the rectangle of video memory it holds, at the PS1's resolution */
    s32 top;
    s32 width;
    s32 height;
} Target;

static Target gTarget;

/*
 * A run of triangles to draw once the world is drawn (OpenGl_FinishWorld):
 * Mega Man's, again, as his silhouette, or a shadow's, which waits until
 * then. `count` vertices from `first`, of a kept set as drawn at a moment,
 * or of gLaterVertices, as a batch in `state`.
 */
typedef struct LaterRun {
    const KeptSet *set; /* NULL for gLaterVertices' */
    KeptMoment moment;
    u32 first;
    u32 count;
    BatchState state;
} LaterRun;

static OpenGlVertex gLaterVertices[LATER_VERTICES_MOST];
static u32 gLaterVertexCount;
static LaterRun gLaterRuns[LATER_RUNS_MOST];
static u32 gLaterRunCount;

/* A rectangle of video memory kept as it was, at the scale then. */
typedef struct KeptRectangle {
    GlFramebuffer framebuffer;
    s32 x;
    s32 y;
    s32 width;
    s32 height;
    u32 scale;
} KeptRectangle;

/* Where each picture starts from (keep_picture_start). */
static KeptRectangle gPictureStarts[RENDERER_PICTURE_SLOTS];
/* The display as it was when the window last took it (keep_display). */
static KeptRectangle gDisplayed;
/*
 * The picture drawn into, with the samples asked for, and, with more than
 * one, the picture finish_picture returns, its samples averaged; with what
 * they were made for.
 */
static GlFramebuffer gPicture;
static GlFramebuffer gPictureShown;
static s32 gPictureWidth;
static s32 gPictureHeight;
static u32 gPictureScale;
static u32 gPictureSamples;

/*
 * The part of video memory whose copy holds the picture's pixels rather
 * than its own, for the picture's primitives that read them as texels
 * (OpenGl_ReadPicture): all the picture is of or none, and out of date once
 * the picture is finished. And the rows of video memory the picture was
 * drawn into since the copy was given them, where the copy is behind the
 * picture: by row, as a wavering picture's strips are drawn from two rows
 * far apart in turn.
 */
static VramRect gPictureRead;
static u8 gPictureRowsDrawn[VRAM_HEIGHT];

/*
 * The canvas: the part of video memory that primitives are drawn into, the
 * one framebuffer of it with the samples asked for, a depth and a stencil.
 * The rest of video memory, textures for the most part, has no use for them,
 * and at a high scale they took a few gigabytes for all of it. The canvas
 * is seated over the drawing area of the primitives drawn last, and is ahead
 * of video memory while it holds anything video memory has yet to be given.
 */
#define CANVAS_ROOM_TO_SPARE 2

typedef struct Canvas {
    GlFramebuffer framebuffer;
    s32 room_width; /* how much of video memory it has room for, at the PS1's resolution */
    s32 room_height;
    s32 seated;
    VramRect over; /* the rectangle of video memory it is seated over, at the PS1's resolution */
    s32 ahead;
} Canvas;

static Canvas gCanvas;

/* Whether what is drawn is meant for video memory, whether into the canvas or under it, rather than for a picture. */
static s32 OpenGl_DrawingVram(void) {
    return gTarget.framebuffer != &gPicture;
}

/* Draws into a target from now on: what is batched for the last must be drawn first. */
static void OpenGl_SetTarget(const GlFramebuffer *framebuffer, s32 left, s32 top, s32 width, s32 height) {
    Target target = {framebuffer, left, top, width, height};

    gTarget = target;
    gGl.UseProgram(gProgram);
    gGl.Uniform2i(gTargetOriginLocation, left, top);
    gGl.Uniform2i(gTargetSizeLocation, width, height);
}

/* OpenGL's scissor test keeps drawing inside a rectangle of the scaled video memory, in the target. */
static void OpenGl_Scissor(VramRect rect) {
    s32 left = rect.left - gTarget.left * (s32)gScale;
    s32 top = rect.top - gTarget.top * (s32)gScale;

    gGl.Enable(GL_SCISSOR_TEST);
    gGl.Scissor(left, top, MAX(rect.right - rect.left, 0), MAX(rect.bottom - rect.top, 0));
}

/* Copies a rectangle of video memory from one framebuffer to another, each at its own scale. */
static void OpenGl_Blit(const GlFramebuffer *from, u32 from_scale, s32 from_x, s32 from_y, const GlFramebuffer *to,
                        u32 to_scale, s32 x, s32 y, s32 width, s32 height) {
    gGl.BindFramebuffer(GL_READ_FRAMEBUFFER, from->framebuffer);
    gGl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, to->framebuffer);
    gGl.Disable(GL_SCISSOR_TEST);
    gGl.BlitFramebuffer(from_x * from_scale, from_y * from_scale, (from_x + width) * from_scale,
                        (from_y + height) * from_scale, x * to_scale, y * to_scale, (x + width) * to_scale,
                        (y + height) * to_scale, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

/*
 * Draws a rectangle of a framebuffer's texture, at its own scale, into
 * video memory at (x, y), in the target (see gImageFragmentShader), blended
 * `opacity` of the way over what is there: FULL_OPACITY to draw it as it is.
 */
static void OpenGl_DrawImage(const GlFramebuffer *from, u32 from_scale, s32 from_x, s32 from_y, s32 x, s32 y,
                             s32 width, s32 height, float opacity) {
    s32 drawn_x = (x - gTarget.left) * gScale;
    s32 drawn_y = (y - gTarget.top) * gScale;

    gGl.BindFramebuffer(GL_FRAMEBUFFER, gTarget.framebuffer->framebuffer);
    gGl.Viewport(drawn_x, drawn_y, width * gScale, height * gScale);
    gGl.Disable(GL_SCISSOR_TEST);
    if (opacity < FULL_OPACITY) {
        gGl.Enable(GL_BLEND);
        gGl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        gGl.BlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ONE, GL_ZERO);
        gGl.BlendColor(0.0f, 0.0f, 0.0f, opacity);
    } else {
        gGl.Disable(GL_BLEND);
    }
    gGl.UseProgram(gImageProgram);
    gGl.BindVertexArray(gVertexArray);
    gGl.BindTexture(GL_TEXTURE_2D, from->texture);
    gGl.Uniform1i(gImageScaleLocation, from_scale);
    gGl.Uniform1i(gImageVramScaleLocation, gScale);
    gGl.Uniform2i(gImageOriginLocation, from_x * from_scale, from_y * from_scale);
    gGl.Uniform2i(gImageDrawnOriginLocation, drawn_x, drawn_y);
    gGl.DrawArrays(GL_TRIANGLES, 0, 3);
}

static void OpenGl_SetBlending(const BatchState *state) {
    const BlendMode *mode = &gBlendModes[state->semi_mode];

    if (!state->blended) {
        gGl.Disable(GL_BLEND);
        return;
    }
    gGl.Enable(GL_BLEND);
    /* Alpha, the mask bit, is the front pixel's, as the PS1 keeps it when blending. */
    gGl.BlendEquationSeparate(mode->equation, GL_FUNC_ADD);
    gGl.BlendFuncSeparate(mode->front_factor, mode->back_factor, GL_ONE, GL_ZERO);
    gGl.BlendColor(mode->constant, mode->constant, mode->constant, 0.0f);
}

/*
 * What the stencil of a pixel a batch draws over becomes: the value the
 * batch's stencil test compares with, or, for a semi-transparent batch, what
 * it was, as what is behind it shows through.
 */
static GLenum OpenGl_DrawnStencil(const BatchState *state) {
    return state->blended ? GL_KEEP : GL_REPLACE;
}

/* After drawing the world, everything is drawn flat again, without a depth test, until the next of the world. */
static void OpenGl_EndWorldBatch(void) {
    gGl.DepthMask(GL_TRUE);
    gGl.Disable(GL_DEPTH_TEST);
    gGl.StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    gGl.StencilFunc(GL_ALWAYS, STENCIL_FLAT, STENCIL_MASK);
}

/*
 * The batch, of the world's primitives, takes the pixels it covers that
 * something flat drew last, as a thing's, at the farthest depth, drawing
 * nothing and reading no texels: a pixel taken where a texel is see-through
 * is left as it was, and the world's primitives after draw over it as they
 * would have. Flat is how the PS1 draws everything, in the game's order, so
 * the world is drawn over it whatever depth was left there. One in front of
 * everything takes the world's pixels so too.
 */
static void OpenGl_TakePixels(GLint first, GLsizei count, s32 from_world) {
    gGl.Enable(GL_DEPTH_TEST);
    gGl.DepthFunc(GL_ALWAYS);
    gGl.ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    gGl.Uniform1i(gTakingPixelsLocation, TRUE);
    /* A thing's stencil value is greater than a flat pixel's alone. */
    gGl.StencilFunc(from_world ? GL_ALWAYS : GL_GREATER, STENCIL_THING, STENCIL_MASK);
    gGl.StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    gGl.DrawArrays(GL_TRIANGLES, first, count);
    gGl.Uniform1i(gTakingPixelsLocation, FALSE);
    gGl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gGl.DepthFunc(GL_LEQUAL);
}

/*
 * Draws a batch of the world's things, which hide each other and the
 * ground by depth, nearest in front, as a depth buffer has them, but are
 * drawn over anything flat in the game's order, as on the PS1. The game
 * sorts all it draws by the average depth of each polygon's corners, which
 * puts a large polygon, such as a fence, a floor slab or an elevator's
 * floor, in front of or behind a small thing near it by the camera's angle
 * rather than by where they meet; and, where two parts of a model meet, as
 * at Mega Man's neck and elbows, faces of nearly the same depth swap places
 * as it moves.
 *
 * They are drawn where they are nearer than what the world drew there
 * before. Between faces in the same place, as the front and back of a flat
 * part are, rounding would pick one pixel by pixel, anew as they move, so
 * the game's order decides: an opaque batch first finds the nearest at each
 * pixel, then all within THING_TIE of it are drawn in that order, the last
 * on top. A semi-transparent one leaves the depth as it was, as what is
 * behind it shows through.
 */
static void OpenGl_DrawThingBatch(const BatchState *state, GLint first, GLsizei count) {
    OpenGl_TakePixels(first, count, state->placement == PLACED_IN_FRONT);
    /* Where a thing or the ground drew last. */
    gGl.StencilFunc(GL_LEQUAL, STENCIL_THING, STENCIL_MASK);
    gGl.StencilOp(GL_KEEP, GL_KEEP, OpenGl_DrawnStencil(state));
    if (!state->blended) {
        /* Depth alone: the nearest. */
        gGl.ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gGl.DrawArrays(GL_TRIANGLES, first, count);
        gGl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    gGl.DepthMask(GL_FALSE);
    gGl.Uniform1f(gPullLocation, THING_TIE);
    gGl.DrawArrays(GL_TRIANGLES, first, count);
    gGl.Uniform1f(gPullLocation, 0.0f);
    OpenGl_EndWorldBatch();
}

/*
 * Draws a batch of the ground's primitives, its cells and tiles. Where a
 * thing drew last, the ground is drawn only where nearer than it, as a
 * thing would be. Over the ground itself, the game's order decides between
 * pieces at nearly the same depth, and depth between the rest.
 *
 * The ground's pieces meet along shared edges, where they overlap by a
 * sliver: solid triangles are moved out at their edges to close seams, and
 * a cell split in four meets a whole neighbour at points that are only
 * nearly on its edge. By depth alone, whichever piece is a hair nearer at
 * each pixel of a sliver wins it, which the least change of a corner
 * between pictures turns over: edges flickered with the camera still. By
 * the game's order alone, a wall drawn after the top of a block in front of
 * it, as its average depth can put it, covers that top.
 *
 * An opaque batch is first drawn as a depth buffer has it, the nearest of
 * the ground at each pixel, marking the pixels where that is nearer than a
 * thing drawn there as the ground's. Then every piece of the ground within
 * GROUND_TIE of the nearest is drawn there, in the game's order, the last
 * on top; the depth stays the nearest. The strips triangles are moved out by
 * (see EXPANSION) are left out of that, so one shows only where no piece
 * really there is as near. In the game's order, which changes with the
 * camera, a strip and the piece it overlaps came out on top by turns, and
 * the edges of doors and pillars flickered. A semi-transparent batch leaves the
 * depth as it was, as what is behind it shows through.
 */
static void OpenGl_DrawGroundBatch(const BatchState *state, GLint first, GLsizei count) {
    OpenGl_TakePixels(first, count, FALSE);
    if (state->blended) {
        /* Over a thing, where nearer than it. */
        gGl.DepthMask(GL_FALSE);
        gGl.StencilFunc(GL_EQUAL, STENCIL_THING, STENCIL_MASK);
        gGl.StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        gGl.DrawArrays(GL_TRIANGLES, first, count);
    } else {
        /* The nearest, marked as the ground's where the batch is it. */
        gGl.StencilFunc(GL_ALWAYS, STENCIL_GROUND, STENCIL_MASK);
        gGl.StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        gGl.DrawArrays(GL_TRIANGLES, first, count);
        gGl.DepthMask(GL_FALSE);
    }
    /* Over the ground, each piece within GROUND_TIE of the nearest but for strips, in the game's order. */
    gGl.Uniform1i(gWithoutStripsLocation, TRUE);
    gGl.Uniform1f(gPullLocation, GROUND_TIE);
    gGl.StencilFunc(GL_EQUAL, STENCIL_GROUND, STENCIL_MASK);
    gGl.StencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    gGl.DrawArrays(GL_TRIANGLES, first, count);
    gGl.Uniform1f(gPullLocation, 0.0f);
    gGl.Uniform1i(gWithoutStripsLocation, FALSE);
    OpenGl_EndWorldBatch();
}

/*
 * Draws a batch of primitives lying on a surface of the world, as a shadow
 * lies on the ground. They are drawn over whatever is there in the game's
 * order, as on the PS1, and become things of the world, a little nearer
 * the camera than they are: the surface under them would hide them by
 * depth if they were tested against it, where the game makes them flat but
 * the ground isn't, and so would the surface drawn again after them at the
 * same place, as the floor's slabs are at their seams.
 */
static void OpenGl_DrawOnSurfaceBatch(GLint first, GLsizei count) {
    gGl.Enable(GL_DEPTH_TEST);
    gGl.DepthFunc(GL_ALWAYS);
    gGl.Uniform1f(gPullLocation, ON_SURFACE_PULL);
    gGl.StencilFunc(GL_ALWAYS, STENCIL_THING, STENCIL_MASK);
    gGl.DrawArrays(GL_TRIANGLES, first, count);
    gGl.Uniform1f(gPullLocation, 0.0f);
    OpenGl_EndWorldBatch();
}

/*
 * Marks the pixels the batch covers where `drawn_last` drew last and the
 * batch is no more than `slack` behind what is there.
 */
static void OpenGl_MarkNotBehind(GLint first, GLsizei count, GLint drawn_last, float slack) {
    gGl.Uniform1f(gPullLocation, slack);
    gGl.StencilFunc(GL_EQUAL, drawn_last, STENCIL_MASK);
    gGl.DrawArrays(GL_TRIANGLES, first, count);
}

/*
 * As OpenGl_DrawOnSurfaceBatch, but hidden by what is clearly in front, and
 * drawn once the world is (OpenGl_FinishWorld). In the game's order alone, a
 * shadow on the floor behind a block was drawn over the block's top when
 * the order had it later, and over the foot that stood on it; and one the
 * order had before its own floor was drawn on what showed there then, as
 * the deck below a grating, and kept the floor from being drawn over it.
 * The batch is drawn only where it is no more than a slack behind what the
 * world drew there: a wide one over the ground, which a flat shadow sinks
 * into, and a narrow one over a thing. It leaves the depth and what drew
 * each pixel last as they were, for Mega Man's silhouette after it.
 */
static void OpenGl_DrawHiddenOnSurfaceBatch(GLint first, GLsizei count) {
    gGl.Enable(GL_DEPTH_TEST);
    gGl.DepthFunc(GL_LEQUAL);
    gGl.DepthMask(GL_FALSE);
    gGl.ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    gGl.StencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
    OpenGl_MarkNotBehind(first, count, STENCIL_GROUND, OVER_GROUND_SLACK);
    OpenGl_MarkNotBehind(first, count, STENCIL_THING, OVER_THING_SLACK);
    gGl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gGl.DepthFunc(GL_ALWAYS);
    gGl.Uniform1f(gPullLocation, 0.0f);
    /* Where marked, which no value given is; inverting the pixel again unmarks it. */
    gGl.StencilFunc(GL_NOTEQUAL, STENCIL_FLAT, STENCIL_MARKED_BIT);
    gGl.DrawArrays(GL_TRIANGLES, first, count);
    gGl.DepthFunc(GL_LEQUAL);
    OpenGl_EndWorldBatch();
}

/* Whether a batch in `state` has a part drawn once the world is (see LaterRun). */
static s32 OpenGl_HasLaterPart(const BatchState *state) {
    return state->placement == PLACED_PLAYER || (state->placement == PLACED_ON_SURFACE && gShadowsHidden);
}

/* Draws `count` vertices from `first` of the vertex array bound, as a batch in `state`, into the target. */
static void OpenGl_DrawBatch(const BatchState *state, GLint first, GLsizei count) {
    gGl.BindFramebuffer(GL_FRAMEBUFFER, gTarget.framebuffer->framebuffer);
    gGl.Viewport(0, 0, gTarget.width * gScale, gTarget.height * gScale);
    gGl.UseProgram(gProgram);
    gGl.BindTexture(GL_TEXTURE_2D, gCopy.texture);
    gGl.Uniform1i(gTexelsDrawnLocation, state->texels_drawn);
    OpenGl_Scissor(state->area);
    OpenGl_SetBlending(state);
    switch (state->placement) {
    case PLACED_FLAT:
        /*
         * A semi-transparent one leaves what drew each pixel last as it was,
         * as what is behind it shows through: a snowstorm blended over the
         * whole frame took every pixel from the world otherwise, and the
         * shadows and silhouette drawn once the world is found none of it.
         */
        gGl.StencilOp(GL_KEEP, GL_KEEP, OpenGl_DrawnStencil(state));
        gGl.DrawArrays(GL_TRIANGLES, first, count);
        gGl.StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        break;
    case PLACED_GROUND:
        OpenGl_DrawGroundBatch(state, first, count);
        break;
    case PLACED_THING:
    case PLACED_PLAYER:
    case PLACED_IN_FRONT:
        OpenGl_DrawThingBatch(state, first, count);
        break;
    case PLACED_ON_SURFACE:
        if (gShadowsHidden) {
            /* Drawn once the world is; what is flat under it now, as a floor that is a picture, is the world's by then. */
            OpenGl_TakePixels(first, count, FALSE);
            OpenGl_EndWorldBatch();
        } else {
            OpenGl_DrawOnSurfaceBatch(first, count);
        }
        break;
    }
}

/* Notes a run of triangles for once the world is drawn. More than a picture has room for are left out. */
static void OpenGl_NoteLater(const KeptSet *set, const KeptMoment *moment, u32 first, u32 count, const BatchState *state) {
    LaterRun *run = &gLaterRuns[gLaterRunCount];

    if (gLaterRunCount == LATER_RUNS_MOST) {
        return;
    }
    run->set = set;
    if (moment != NULL) {
        run->moment = *moment;
    }
    run->first = first;
    run->count = count;
    run->state = *state;
    gLaterRunCount++;
}

/* Notes the batch's triangles for once the world is drawn: they are kept, as the batch is emptied. */
static void OpenGl_NoteBatchLater(void) {
    if (gLaterVertexCount + gBatchLength > LATER_VERTICES_MOST) {
        return;
    }
    memcpy(&gLaterVertices[gLaterVertexCount], gBatch, gBatchLength * sizeof(gBatch[0]));
    OpenGl_NoteLater(NULL, NULL, gLaterVertexCount, gBatchLength, &gBatchState);
    gLaterVertexCount += gBatchLength;
}

/* Tells the vertex shader the moment kept triangles are drawn at. */
static void OpenGl_SetMoment(const KeptMoment *moment) {
    gGl.Uniform1f(gFractionLocation, moment->fraction);
    /* By rows, which OpenGL is told to turn into its columns. */
    gGl.UniformMatrix3fv(gCameraNowLocation, 1, GL_TRUE, moment->rotation_now);
    gGl.UniformMatrix3fv(gCameraThenLocation, 1, GL_TRUE, moment->rotation_then);
    gGl.Uniform3fv(gCameraStepLocation, 1, moment->camera_step);
    gGl.Uniform1f(gFartherLocation, moment->farther);
}

/* Marks the rows of video memory from `top` to before `bottom` as drawn into. */
static void OpenGl_MarkRows(u8 rows[VRAM_HEIGHT], s32 top, s32 bottom) {
    top = MAX(top, 0);
    bottom = MIN(bottom, VRAM_HEIGHT);
    if (bottom > top) {
        memset(&rows[top], TRUE, bottom - top);
    }
}

/* Whether any of the rows of video memory from `top` to before `bottom` is marked as drawn into. */
static s32 OpenGl_AnyRowMarked(const u8 rows[VRAM_HEIGHT], s32 top, s32 bottom) {
    s32 row;

    for (row = MAX(top, 0); row < MIN(bottom, VRAM_HEIGHT); row++) {
        if (rows[row]) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Adds a part of video memory, its right and bottom exclusive, to what the copy is out of date for. */
static void OpenGl_MarkStale(s32 left, s32 top, s32 right, s32 bottom) {
    if (right <= left || bottom <= top) {
        return;
    }
    gStale.left = MIN(gStale.left, left);
    gStale.top = MIN(gStale.top, top);
    gStale.right = MAX(gStale.right, right);
    gStale.bottom = MAX(gStale.bottom, bottom);
    OpenGl_MarkRows(gStaleRows, top, bottom);
}

/*
 * Whether the copy is out of date for a part of video memory, which may
 * wrap around its right edge: whether it is in the rectangle drawn into,
 * in a row drawn into. By the rectangle alone, each of the 480 strips of a
 * wavering picture had the copy given the whole frame again, which tripled
 * the GPU's work in a hot desert.
 */
static s32 OpenGl_IsStale(s32 x, s32 y, s32 width, s32 height) {
    if (x + width > VRAM_WIDTH) {
        return OpenGl_IsStale(x, y, VRAM_WIDTH - x, height) || OpenGl_IsStale(0, y, x + width - VRAM_WIDTH, height);
    }
    return x < gStale.right && x + width > gStale.left && y < gStale.bottom && y + height > gStale.top
        && OpenGl_AnyRowMarked(gStaleRows, y, y + height);
}

/* Binds the vertices of a run noted for once the world is drawn, at its moment, and sets its drawing area. */
static void OpenGl_BindLaterRun(const LaterRun *run) {
    if (run->set != NULL) {
        gGl.BindVertexArray(run->set->vertex_array);
        OpenGl_SetMoment(&run->moment);
    } else {
        gGl.BindVertexArray(gVertexArray);
    }
    OpenGl_Scissor(run->state.area);
    if (OpenGl_DrawingVram()) {
        OpenGl_MarkStale(run->state.area.left / (s32)gScale, run->state.area.top / (s32)gScale,
                         run->state.area.right / (s32)gScale, run->state.area.bottom / (s32)gScale);
    }
}

/* Draws the shadows noted since the last time, over the world now drawn (see OpenGl_DrawHiddenOnSurfaceBatch). */
static void OpenGl_DrawShadowsLater(void) {
    u32 i;

    for (i = 0; i < gLaterRunCount; i++) {
        const LaterRun *run = &gLaterRuns[i];

        if (run->state.placement == PLACED_ON_SURFACE) {
            OpenGl_BindLaterRun(run);
            gGl.Uniform1i(gTexelsDrawnLocation, run->state.texels_drawn);
            OpenGl_SetBlending(&run->state);
            OpenGl_DrawHiddenOnSurfaceBatch(run->first, run->count);
        }
    }
}

/*
 * Draws what the ground hides of Mega Man over it: the triangles of his
 * noted since the last time, again, as a tint alone, where they are more
 * than SILHOUETTE_SLACK behind what is there and the ground drew it. A
 * pixel tinted becomes a thing's, so that another triangle of his behind
 * the same ground doesn't tint it twice. The ground that hides him is
 * nearer than he is, so the game draws it after him: this waits until the
 * world is drawn.
 */
static void OpenGl_DrawSilhouette(void) {
    BatchState blending = {TRUE, BLENDED_BY_VERTEX, TEXELS_ALL, gNothing, PLACED_PLAYER};
    u32 i;

    gGl.Uniform1i(gTexelsDrawnLocation, TEXELS_ALL);
    gGl.Uniform1i(gSilhouetteLocation, TRUE);
    gGl.Uniform1f(gPullLocation, SILHOUETTE_SLACK);
    OpenGl_SetBlending(&blending);
    gGl.Enable(GL_DEPTH_TEST);
    gGl.DepthFunc(GL_GREATER);
    gGl.DepthMask(GL_FALSE);
    gGl.StencilFunc(GL_EQUAL, STENCIL_GROUND, STENCIL_MASK);
    /* The ground's value less one is a thing's. */
    gGl.StencilOp(GL_KEEP, GL_KEEP, GL_DECR);
    for (i = 0; i < gLaterRunCount; i++) {
        const LaterRun *run = &gLaterRuns[i];

        if (run->state.placement == PLACED_PLAYER) {
            OpenGl_BindLaterRun(run);
            gGl.DrawArrays(GL_TRIANGLES, run->first, run->count);
        }
    }
    gGl.Uniform1i(gSilhouetteLocation, FALSE);
    gGl.Uniform1f(gPullLocation, 0.0f);
    gGl.DepthFunc(GL_LEQUAL);
    OpenGl_EndWorldBatch();
}

static void OpenGl_TargetVram(void) {
    if (gTarget.framebuffer != &gVram) {
        OpenGl_SetTarget(&gVram, 0, 0, VRAM_WIDTH, VRAM_HEIGHT);
    }
}

static void OpenGl_TargetCanvas(void) {
    if (gTarget.framebuffer != &gCanvas.framebuffer) {
        OpenGl_SetTarget(&gCanvas.framebuffer, gCanvas.over.left, gCanvas.over.top,
                         gCanvas.over.right - gCanvas.over.left, gCanvas.over.bottom - gCanvas.over.top);
    }
}

/*
 * Draws what was noted for once the world is drawn: the shadows, and Mega
 * Man's silhouette over them. What was noted for video memory was drawn
 * into the canvas, which is still seated where it was then.
 */
static void OpenGl_DrawLater(void) {
    if (gLaterRunCount > 0) {
        if (OpenGl_DrawingVram()) {
            OpenGl_TargetCanvas();
        }
        gGl.BindFramebuffer(GL_FRAMEBUFFER, gTarget.framebuffer->framebuffer);
        gGl.Viewport(0, 0, gTarget.width * gScale, gTarget.height * gScale);
        gGl.UseProgram(gProgram);
        gGl.BindTexture(GL_TEXTURE_2D, gCopy.texture);
        gGl.BindBuffer(GL_ARRAY_BUFFER, gVertexBuffer);
        gGl.BufferData(GL_ARRAY_BUFFER, gLaterVertexCount * sizeof(gLaterVertices[0]), gLaterVertices, GL_STREAM_DRAW);
        OpenGl_DrawShadowsLater();
        OpenGl_DrawSilhouette();
    }
    gLaterRunCount = 0;
    gLaterVertexCount = 0;
}

/* Gives video memory what the canvas holds that it lacks, the samples of each pixel averaged. */
static void OpenGl_SettleCanvas(void) {
    if (!gCanvas.ahead) {
        return;
    }
    OpenGl_Blit(&gCanvas.framebuffer, gScale, 0, 0, &gVram, gScale, gCanvas.over.left, gCanvas.over.top,
                gCanvas.over.right - gCanvas.over.left, gCanvas.over.bottom - gCanvas.over.top);
    gCanvas.ahead = FALSE;
}

/*
 * Takes the canvas off video memory, which gets all it held: what was noted
 * for once the world is drawn is drawn first, while its depths are there.
 */
static void OpenGl_LiftCanvas(void) {
    if (!gCanvas.seated) {
        return;
    }
    OpenGl_DrawLater();
    OpenGl_SettleCanvas();
    gCanvas.seated = FALSE;
    OpenGl_TargetVram();
}

/* A framebuffer primitives are drawn into: with the samples asked for, a depth and a stencil. */
static GlFramebuffer OpenGl_CreateDrawnFramebuffer(s32 width, s32 height) {
    GlFramebuffer framebuffer;

    if (gSamples > 1) {
        framebuffer = Gl_CreateMultisampledFramebuffer(width, height, gSamples);
    } else {
        framebuffer = Gl_CreateFramebuffer(width, height);
    }
    Gl_AddDepthStencil(&framebuffer, width, height, gSamples);
    return framebuffer;
}

/*
 * Seats the canvas over a rectangle of video memory, holding what video
 * memory has there, as something flat drew it: nothing of the world drawn
 * there before hides what is drawn next. The canvas is made again for more
 * room than it has, or for CANVAS_ROOM_TO_SPARE times less, and otherwise
 * kept: the game's two frames take turns under it, and a drawing area
 * squeezed for widescreen is a little narrower than the frame, but the logos
 * the game starts with are four times the size of its frames after.
 */
static void OpenGl_SeatCanvas(VramRect over) {
    s32 width = over.right - over.left;
    s32 height = over.bottom - over.top;

    OpenGl_LiftCanvas();
    if (width > gCanvas.room_width || height > gCanvas.room_height
        || gCanvas.room_width * gCanvas.room_height >= CANVAS_ROOM_TO_SPARE * width * height) {
        Gl_DeleteFramebuffer(&gCanvas.framebuffer);
        gCanvas.room_width = width;
        gCanvas.room_height = height;
        gCanvas.framebuffer = OpenGl_CreateDrawnFramebuffer(gCanvas.room_width * gScale, gCanvas.room_height * gScale);
    }
    gCanvas.over = over;
    gCanvas.seated = TRUE;
    OpenGl_TargetCanvas();
    /* An image drawn gives its pixels STENCIL_FLAT, as everything but the world's primitives does. */
    OpenGl_DrawImage(&gVram, gScale, over.left, over.top, over.left, over.top, width, height, FULL_OPACITY);
}

static s32 OpenGl_IsInside(VramRect inner, VramRect outer) {
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right
        && inner.bottom <= outer.bottom;
}

static s32 OpenGl_Overlap(VramRect a, VramRect b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

/* A batch's drawing area, which is in scaled pixels, at the PS1's resolution: every pixel it has any of, in video memory. */
static VramRect OpenGl_AreaInVram(const BatchState *state) {
    s32 scale = gScale;
    VramRect area;

    area.left = MAX(state->area.left / scale, 0);
    area.top = MAX(state->area.top / scale, 0);
    area.right = MIN((state->area.right + scale - 1) / scale, VRAM_WIDTH);
    area.bottom = MIN((state->area.bottom + scale - 1) / scale, VRAM_HEIGHT);
    return area;
}

/*
 * Has a batch meant for video memory drawn into the canvas, seated over its
 * drawing area. The canvas stays where it is if it holds the area already,
 * as it does a part of the frame squeezed for widescreen after the whole;
 * it grows to hold both if the area overlaps it, the whole after a part;
 * and it moves for an area apart from it, as the game's other frame is.
 */
static void OpenGl_AimBatch(const BatchState *state) {
    VramRect area = OpenGl_AreaInVram(state);

    if (!OpenGl_DrawingVram() || area.right <= area.left || area.bottom <= area.top) {
        return;
    }
    if (gCanvas.seated && OpenGl_Overlap(area, gCanvas.over) && !OpenGl_IsInside(area, gCanvas.over)) {
        area.left = MIN(area.left, gCanvas.over.left);
        area.top = MIN(area.top, gCanvas.over.top);
        area.right = MAX(area.right, gCanvas.over.right);
        area.bottom = MAX(area.bottom, gCanvas.over.bottom);
    }
    if (!gCanvas.seated || !OpenGl_IsInside(area, gCanvas.over)) {
        OpenGl_SeatCanvas(area);
    }
    OpenGl_TargetCanvas();
    gCanvas.ahead = TRUE;
}

/*
 * Has a fill of a rectangle of video memory, or an image drawn into it, go
 * where that rectangle is: into the canvas if it holds all of it, as the
 * game's clearing of its frame is, or into video memory under it, with the
 * canvas lifted off if it holds a part.
 */
static void OpenGl_AimAt(s32 x, s32 y, s32 width, s32 height) {
    VramRect rect = {x, y, x + width, y + height};

    if (!OpenGl_DrawingVram()) {
        return;
    }
    if (gCanvas.seated && OpenGl_IsInside(rect, gCanvas.over)) {
        OpenGl_TargetCanvas();
        gCanvas.ahead = TRUE;
        return;
    }
    if (gCanvas.seated && OpenGl_Overlap(rect, gCanvas.over)) {
        OpenGl_LiftCanvas();
    }
    OpenGl_TargetVram();
}

/* Draws the batch, and empties it. */
static void OpenGl_Flush(void) {
    if (gBatchLength == 0) {
        return;
    }
    OpenGl_AimBatch(&gBatchState);
    gGl.BindVertexArray(gVertexArray);
    gGl.BindBuffer(GL_ARRAY_BUFFER, gVertexBuffer);
    gGl.BufferData(GL_ARRAY_BUFFER, gBatchLength * sizeof(gBatch[0]), gBatch, GL_STREAM_DRAW);
    OpenGl_DrawBatch(&gBatchState, 0, gBatchLength);
    if (OpenGl_HasLaterPart(&gBatchState)) {
        OpenGl_NoteBatchLater();
    }
    gBatchLength = 0;
}

/*
 * Draws all that was given for the world: what the batch holds, then what
 * was noted for after it.
 */
static void OpenGl_FinishWorld(void) {
    OpenGl_Flush();
    OpenGl_DrawLater();
}

/* Brings the copy up to date if it is out of date for a part of video memory. */
static void OpenGl_FreshenCopy(s32 x, s32 y, s32 width, s32 height) {
    if (!OpenGl_IsStale(x, y, width, height)) {
        return;
    }
    OpenGl_Flush();
    OpenGl_SettleCanvas();
    OpenGl_Blit(&gVram, gScale, gStale.left, gStale.top, &gCopy, gScale, gStale.left, gStale.top,
                gStale.right - gStale.left, gStale.bottom - gStale.top);
    gStale = gNothing;
    memset(gStaleRows, FALSE, sizeof(gStaleRows));
}

/*
 * The part of video memory a primitive's vertices read 15-bit texels from:
 * the whole texels between the least and the most of them, the most
 * exclusive, each way, and at least one. A strip one row high reads that
 * row and no part of the next.
 */
static VramRect OpenGl_TexelsRead(const OpenGlVertex *vertices, u32 count, const GpuStyle *style) {
    float left = vertices[0].u;
    float top = vertices[0].v;
    float right = vertices[0].u;
    float bottom = vertices[0].v;
    VramRect read;
    u32 i;

    for (i = 1; i < count; i++) {
        left = MIN(left, vertices[i].u);
        top = MIN(top, vertices[i].v);
        right = MAX(right, vertices[i].u);
        bottom = MAX(bottom, vertices[i].v);
    }
    read.left = style->page_x + (s32)floorf(left);
    read.top = style->page_y + (s32)floorf(top);
    read.right = style->page_x + MAX((s32)ceilf(right), (s32)floorf(left) + 1);
    read.bottom = style->page_y + MAX((s32)ceilf(bottom), (s32)floorf(top) + 1);
    return read;
}

/*
 * Brings the copy up to date where a textured primitive reads: its texture
 * page, and its CLUT if it has one; or of a 15-bit texture, which the frame
 * itself can be, only the texels its corners span, unless a texture window
 * moves them.
 */
static void OpenGl_FreshenTexture(const OpenGlVertex *vertices, u32 count, const GpuStyle *style) {
    VramRect read;

    switch (style->texture_depth) {
    case DEPTH_4_BIT:
        OpenGl_FreshenCopy(style->page_x, style->page_y, PAGE_WIDTH_4_BIT, PAGE_HEIGHT);
        OpenGl_FreshenCopy(style->clut_x, style->clut_y, CLUT_WIDTH_4_BIT, 1);
        break;
    case DEPTH_8_BIT:
        OpenGl_FreshenCopy(style->page_x, style->page_y, PAGE_WIDTH_8_BIT, PAGE_HEIGHT);
        OpenGl_FreshenCopy(style->clut_x, style->clut_y, CLUT_WIDTH_8_BIT, 1);
        break;
    default:
        if (style->window_mask_x != 0 || style->window_mask_y != 0) {
            OpenGl_FreshenCopy(style->page_x, style->page_y, PAGE_WIDTH_15_BIT, PAGE_HEIGHT);
            break;
        }
        read = OpenGl_TexelsRead(vertices, count, style);
        OpenGl_FreshenCopy(read.left, read.top, read.right - read.left, read.bottom - read.top);
        break;
    }
}

/* An x in video memory scaled across as the style says (see GpuStyle). */
static float OpenGl_ScaledX(float x, const GpuStyle *style) {
    return style->horizontal_middle + (x - style->horizontal_middle) * style->horizontal_scale;
}

/* Where the style's drawing area starts and ends across, scaled if it says. */
static void OpenGl_AreaAcross(const GpuStyle *style, float *left, float *right) {
    *left = style->area_left;
    *right = style->area_right + 1;
    if (style->squeeze_area) {
        *left = OpenGl_ScaledX(*left, style);
        *right = OpenGl_ScaledX(*right, style);
    }
}

static BatchState OpenGl_BatchState(const GpuStyle *style, s32 blended, s32 texels_drawn, Placement placement) {
    BatchState state;
    float left;
    float right;

    state.blended = blended;
    state.semi_mode = blended ? style->semi_mode : 0;
    state.texels_drawn = texels_drawn;
    state.area.left = style->area_left * gScale;
    state.area.top = style->area_top * gScale;
    state.area.right = (style->area_right + 1) * gScale;
    state.area.bottom = (style->area_bottom + 1) * gScale;
    /* Only a squeezed area has parts of a pixel to round: this is worked out for every primitive drawn or kept. */
    if (style->squeeze_area) {
        OpenGl_AreaAcross(style, &left, &right);
        state.area.left = lroundf(left * gScale);
        state.area.right = lroundf(right * gScale);
    }
    state.placement = placement;
    return state;
}

/* Whether a primitive is blended by its vertices: a flat one, unless it subtracts (see BLENDED_BY_VERTEX). */
static s32 OpenGl_BlendsByVertex(const GpuStyle *style, s32 flat) {
    return flat && !(style->semi_transparent && style->semi_mode == SEMI_SUBTRACT);
}

/* The state of the batch that flat primitives blended by their vertices share, whatever their blending. */
static BatchState OpenGl_FlatBatchState(const GpuStyle *style) {
    BatchState state = OpenGl_BatchState(style, TRUE, TEXELS_ALL, PLACED_FLAT);

    state.semi_mode = BLENDED_BY_VERTEX;
    return state;
}

static s32 OpenGl_SameBatchState(const BatchState *a, const BatchState *b) {
    return a->blended == b->blended && a->semi_mode == b->semi_mode && a->texels_drawn == b->texels_drawn
        && a->area.left == b->area.left && a->area.top == b->area.top && a->area.right == b->area.right
        && a->area.bottom == b->area.bottom && a->placement == b->placement;
}

/* Adds triangles' vertices to the batch, drawing what is in it first if it is drawn differently or full. */
static void OpenGl_Add(const OpenGlVertex *vertices, u32 count, BatchState state) {
    if (gBatchLength > 0 && (!OpenGl_SameBatchState(&state, &gBatchState) || gBatchLength + count > BATCH_CAPACITY)) {
        OpenGl_Flush();
    }
    gBatchState = state;
    memcpy(&gBatch[gBatchLength], vertices, count * sizeof(vertices[0]));
    gBatchLength += count;
}

/* Whether a primitive is cut off near the camera: a vertex in perspective is nearer than NEAREST_DRAWN, or behind. */
static s32 OpenGl_CutNearCamera(const OpenGlVertex *vertices, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) {
        if ((vertices[i].flags & VERTEX_IN_PERSPECTIVE) && vertices[i].w < NEAREST_DRAWN) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * The pixels a primitive's triangles may cover, from where their vertices
 * are drawn, which needn't be whole pixels, and as far past them as a
 * triangle to be expanded can reach; or, cut off near the camera, where
 * the triangles' edges may lead off anywhere, all of video memory.
 */
static GpuBounds OpenGl_Bounds(const OpenGlVertex *vertices, u32 count) {
    static const GpuBounds everywhere = {0, 0, VRAM_WIDTH - 1, VRAM_HEIGHT - 1};
    float reach = (vertices[0].flags & VERTEX_EXPANDED) ? EXPANSION * MITER_LIMIT : 0.0f;
    GpuBounds bounds;
    u32 i;

    if (OpenGl_CutNearCamera(vertices, count)) {
        return everywhere;
    }
    bounds.left = floorf(vertices[0].x - reach);
    bounds.right = ceilf(vertices[0].x + reach);
    bounds.top = floorf(vertices[0].y - reach);
    bounds.bottom = ceilf(vertices[0].y + reach);
    for (i = 1; i < count; i++) {
        bounds.left = MIN(bounds.left, floorf(vertices[i].x - reach));
        bounds.right = MAX(bounds.right, ceilf(vertices[i].x + reach));
        bounds.top = MIN(bounds.top, floorf(vertices[i].y - reach));
        bounds.bottom = MAX(bounds.bottom, ceilf(vertices[i].y + reach));
    }
    return bounds;
}

/*
 * The batches a primitive's triangles are drawn in, placed as asked, in
 * order, into `states`: how many.
 */
static u32 OpenGl_PrimitiveStates(const GpuStyle *style, Placement placement, BatchState states[KEPT_STATES_MOST]) {
    if (style->check_mask) {
        Port_Fatal("drawing that tests mask bits isn't in the OpenGL renderer");
    }
    if (OpenGl_BlendsByVertex(style, placement == PLACED_FLAT)) {
        states[0] = OpenGl_FlatBatchState(style);
        return 1;
    }
    if (style->textured && style->semi_transparent) {
        states[0] = OpenGl_BatchState(style, FALSE, TEXELS_OPAQUE, placement);
        states[1] = OpenGl_BatchState(style, TRUE, TEXELS_SEMI_TRANSPARENT, placement);
        return 2;
    }
    states[0] = OpenGl_BatchState(style, style->semi_transparent, TEXELS_ALL, placement);
    return 1;
}

/* Notes the rows a primitive is drawn into the picture over, where the copy of the picture's pixels is behind now. */
static void OpenGl_NotePictureDrawn(const OpenGlVertex *vertices, u32 count) {
    GpuBounds bounds = OpenGl_Bounds(vertices, count);

    OpenGl_MarkRows(gPictureRowsDrawn, bounds.top, MAX(bounds.bottom, bounds.top + 1));
}

/*
 * A primitive drawn into a picture reads its texels from the picture
 * itself, as drawn so far, if they are in the part of video memory the
 * picture is of: the game drew it from the frame it was drawing, as the
 * strips of a hot desert's wavering picture are. The copy is given the
 * picture's pixels, after the batch has drawn all it holds into the
 * picture; video memory's own come back once the picture is finished. Only
 * for pixels read as they are, 15-bit texels, which is all a picture can
 * be read as.
 *
 * The copy is given all of the picture at once, and again only for a
 * primitive that reads rows the picture was drawn into since. The 480
 * strips of a wavering picture each read their own row and draw over it,
 * so they share one copy and one batch: given a copy each, a picture took
 * 40 times as long to draw.
 */
static void OpenGl_ReadPicture(const OpenGlVertex *vertices, u32 count, const GpuStyle *style) {
    VramRect picture = {gTarget.left, gTarget.top, gTarget.left + gTarget.width, gTarget.top + gTarget.height};
    VramRect read;

    if (style->texture_depth != DEPTH_15_BIT) {
        return;
    }
    read = OpenGl_TexelsRead(vertices, count, style);
    if (!OpenGl_Overlap(read, picture)) {
        return;
    }
    if (OpenGl_Overlap(gPictureRead, picture) && !OpenGl_AnyRowMarked(gPictureRowsDrawn, read.top, read.bottom)) {
        return;
    }
    OpenGl_Flush();
    OpenGl_Blit(&gPicture, gPictureScale, 0, 0, &gCopy, gScale, picture.left, picture.top, gTarget.width,
                gTarget.height);
    gPictureRead = picture;
    memset(gPictureRowsDrawn, FALSE, sizeof(gPictureRowsDrawn));
}

/*
 * Draws a primitive's triangles, placed as asked. A picture's are no part
 * of video memory, which the copy is of.
 */
static void OpenGl_DrawPrimitive(const OpenGlVertex *vertices, u32 count, const GpuStyle *style, Placement placement) {
    GpuBounds bounds;
    float area_left;
    float area_right;

    BatchState states[KEPT_STATES_MOST];
    u32 state_count = OpenGl_PrimitiveStates(style, placement, states);
    u32 i;

    if (style->textured) {
        OpenGl_FreshenTexture(vertices, count, style);
    }
    if (style->textured && !OpenGl_DrawingVram()) {
        OpenGl_ReadPicture(vertices, count, style);
    }
    for (i = 0; i < state_count; i++) {
        OpenGl_Add(vertices, count, states[i]);
    }
    if (!OpenGl_DrawingVram()) {
        OpenGl_NotePictureDrawn(vertices, count);
        return;
    }
    bounds = OpenGl_Bounds(vertices, count);
    OpenGl_AreaAcross(style, &area_left, &area_right);
    OpenGl_MarkStale(MAX(bounds.left, (s32)floorf(area_left)), MAX(bounds.top, style->area_top),
                     MIN(bounds.right + 1, (s32)ceilf(area_right)),
                     MIN(MAX(bounds.bottom, bounds.top + 1), style->area_bottom + 1));
}

/*
 * A vertex, at its exact position if it has one and geometry is drawn
 * precisely, scaled across as its style says, and in perspective if asked.
 */
static OpenGlVertex OpenGl_Vertex(const GpuVertex *vertex, const GpuStyle *style, s32 in_perspective) {
    OpenGlVertex result = {0};

    if (gPreciseGeometry && vertex->precise) {
        result.x = OpenGl_ScaledX(vertex->precise_x, style);
        result.y = vertex->precise_y;
    } else {
        result.x = OpenGl_ScaledX(vertex->x, style);
        result.y = vertex->y;
    }
    result.w = in_perspective ? vertex->depth : 1.0f;
    result.u = vertex->u;
    result.v = vertex->v;
    result.texture_page[0] = style->page_x;
    result.texture_page[1] = style->page_y;
    result.clut[0] = style->clut_x;
    result.clut[1] = style->clut_y;
    result.texture_window[0] = style->window_mask_x;
    result.texture_window[1] = style->window_mask_y;
    result.texture_window[2] = style->window_offset_x;
    result.texture_window[3] = style->window_offset_y;
    result.color[0] = vertex->r;
    result.color[1] = vertex->g;
    result.color[2] = vertex->b;
    result.texture_depth = style->texture_depth;
    result.flags = (style->textured ? VERTEX_TEXTURED : 0) | (style->raw_texture ? VERTEX_RAW_TEXTURE : 0)
                 | (style->dithered ? VERTEX_DITHERED : 0) | (style->set_mask ? VERTEX_SET_MASK : 0)
                 | (in_perspective ? VERTEX_IN_PERSPECTIVE : 0);
    /* A primitive not in perspective is placed flat (see OpenGl_TrianglePlacement). */
    if (OpenGl_BlendsByVertex(style, !in_perspective) && style->semi_transparent) {
        result.blend = BLEND_FIRST_MODE + style->semi_mode;
    }
    return result;
}

/* The texels a triangle's corners span, for the shader to keep what it draws to (see InTexelRange and Bilinear). */
static void OpenGl_SetTexelRange(OpenGlVertex vertices[3]) {
    u16 range[4];
    u32 i;

    range[0] = MIN(vertices[0].u, MIN(vertices[1].u, vertices[2].u));
    range[1] = MIN(vertices[0].v, MIN(vertices[1].v, vertices[2].v));
    range[2] = MAX(vertices[0].u, MAX(vertices[1].u, vertices[2].u));
    range[3] = MAX(vertices[0].v, MAX(vertices[1].v, vertices[2].v));
    for (i = 0; i < 3; i++) {
        memcpy(vertices[i].texel_range, range, sizeof(range));
    }
}

/*
 * How a triangle with these corners and style, drawn in perspective or
 * not, is placed among the others (see Placement).
 */
static Placement OpenGl_TrianglePlacement(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2,
                                          const GpuStyle *style, s32 in_perspective) {
    if (!in_perspective) {
        return PLACED_FLAT;
    }
    if (style->in_front) {
        return PLACED_IN_FRONT;
    }
    if (style->of_ground) {
        return PLACED_GROUND;
    }
    if (v0->on_surface && v1->on_surface && v2->on_surface) {
        return PLACED_ON_SURFACE;
    }
    return gSilhouette && style->of_player ? PLACED_PLAYER : PLACED_THING;
}

/*
 * A triangle's vertices, into `vertices`, and how it is placed. One whose
 * three corners the GTE projected is part of a 3D model or scene: with bilinear filtering its texels are filtered, and in
 * precise geometry, if their positions are known, it is drawn in
 * perspective, to be expanded if solid, as part of the world (see
 * Placement). Others, such as text and menus, are drawn
 * flat, even where smooth motion places their corners at exact positions,
 * and keep their sharp texels, and there only those their corners span.
 */
static Placement OpenGl_TriangleVertices(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2,
                                         const GpuStyle *style, OpenGlVertex vertices[3]) {
    s32 projected = v0->projected && v1->projected && v2->projected;
    s32 exact = gPreciseGeometry && v0->precise && v1->precise && v2->precise;
    s32 in_perspective = projected && exact;
    u32 i;

    vertices[0] = OpenGl_Vertex(v0, style, in_perspective);
    vertices[1] = OpenGl_Vertex(v1, style, in_perspective);
    vertices[2] = OpenGl_Vertex(v2, style, in_perspective);
    OpenGl_SetTexelRange(vertices);
    if (gBilinearFiltering && projected) {
        for (i = 0; i < 3; i++) {
            vertices[i].flags |= VERTEX_FILTERED;
        }
    }
    if (exact && !projected) {
        for (i = 0; i < 3; i++) {
            vertices[i].flags |= VERTEX_TEXELS_KEPT;
        }
    }
    if (in_perspective && !style->semi_transparent) {
        for (i = 0; i < 3; i++) {
            vertices[i].flags |= VERTEX_EXPANDED | (style->cut_out ? VERTEX_CUT_OUT : 0);
        }
    }
    return OpenGl_TrianglePlacement(v0, v1, v2, style, in_perspective);
}

static void OpenGl_DrawTriangle(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2, const GpuStyle *style) {
    OpenGlVertex vertices[3];
    Placement placement = OpenGl_TriangleVertices(v0, v1, v2, style, vertices);

    OpenGl_DrawPrimitive(vertices, 3, style, placement);
}

/* A vertex moved across and down, its texel with it. */
static GpuVertex OpenGl_Moved(const GpuVertex *vertex, s32 across, s32 down) {
    GpuVertex moved = *vertex;

    moved.x += across;
    moved.precise_x += across;
    moved.u += across;
    moved.y += down;
    moved.precise_y += down;
    moved.v += down;
    return moved;
}

/* How many vertices a rectangle is drawn with: its triangles'. */
#define RECTANGLE_VERTICES (RENDERER_RECTANGLE_TRIANGLES * 3)

/* A rectangle's vertices, as two triangles, its texels kept to those it spans: FALSE for one with no pixels. */
static s32 OpenGl_RectangleVertices(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style,
                                    OpenGlVertex vertices[RECTANGLE_VERTICES]) {
    GpuVertex top_right = OpenGl_Moved(corner, width, 0);
    GpuVertex bottom_left = OpenGl_Moved(corner, 0, height);
    GpuVertex bottom_right = OpenGl_Moved(corner, width, height);
    u32 i;

    if (width <= 0 || height <= 0) {
        return FALSE;
    }
    vertices[0] = OpenGl_Vertex(corner, style, FALSE);
    vertices[1] = OpenGl_Vertex(&top_right, style, FALSE);
    vertices[2] = OpenGl_Vertex(&bottom_left, style, FALSE);
    vertices[3] = vertices[1];
    vertices[4] = vertices[2];
    vertices[5] = OpenGl_Vertex(&bottom_right, style, FALSE);
    OpenGl_SetTexelRange(&vertices[0]);
    OpenGl_SetTexelRange(&vertices[3]);
    for (i = 0; i < RECTANGLE_VERTICES; i++) {
        vertices[i].flags |= VERTEX_TEXELS_KEPT;
    }
    return TRUE;
}

static void OpenGl_DrawRectangle(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style) {
    OpenGlVertex vertices[RECTANGLE_VERTICES];

    if (OpenGl_RectangleVertices(corner, width, height, style, vertices)) {
        OpenGl_DrawPrimitive(vertices, RECTANGLE_VERTICES, style, PLACED_FLAT);
    }
}

/* Transfers that wrap around video memory's edges aren't in this renderer yet. */
static void OpenGl_CheckInsideVram(const char *transfer, s32 x, s32 y, s32 width, s32 height) {
    if (x < 0 || y < 0 || x + width > VRAM_WIDTH || y + height > VRAM_HEIGHT) {
        Port_Fatal("%s %dx%d at (%d, %d) wraps around video memory's edges, which the OpenGL renderer can't do yet",
                   transfer, width, height, x, y);
    }
}

/* A channel of a pixel, as OpenGL takes it: a fraction of the most it can be. */
static float OpenGl_Channel(u16 pixel, u32 shift) {
    return (float)((pixel >> shift) & CHANNEL_MAX) / CHANNEL_MAX;
}

static void OpenGl_Fill(s32 x, s32 y, s32 width, s32 height, u16 pixel) {
    VramRect scaled = {x * gScale, y * gScale, (x + width) * gScale, (y + height) * gScale};

    OpenGl_CheckInsideVram("a fill of", x, y, width, height);
    OpenGl_Flush();
    OpenGl_AimAt(x, y, width, height);
    gGl.BindFramebuffer(GL_FRAMEBUFFER, gTarget.framebuffer->framebuffer);
    OpenGl_Scissor(scaled);
    gGl.ClearColor(OpenGl_Channel(pixel, 0), OpenGl_Channel(pixel, GREEN_SHIFT), OpenGl_Channel(pixel, BLUE_SHIFT),
                   pixel & PIXEL_MASK_BIT ? 1.0f : 0.0f);
    /* The stencil, where there is one, is cleared to STENCIL_FLAT. */
    gGl.Clear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (OpenGl_DrawingVram()) {
        OpenGl_MarkStale(x, y, x + width, y + height);
    }
}

static void OpenGl_LoadImage(s32 x, s32 y, s32 width, s32 height, const u16 *pixels) {
    OpenGl_CheckInsideVram("an image of", x, y, width, height);
    OpenGl_Flush();
    gGl.BindTexture(GL_TEXTURE_2D, gTransfer.texture);
    gGl.PixelStorei(GL_UNPACK_ALIGNMENT, sizeof(pixels[0]));
    gGl.TexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, GL_RGBA, GL_UNSIGNED_SHORT_1_5_5_5_REV, pixels);
    OpenGl_AimAt(x, y, width, height);
    OpenGl_DrawImage(&gTransfer, 1, x, y, x, y, width, height, FULL_OPACITY);
    OpenGl_MarkStale(x, y, x + width, y + height);
}

/* Each pixel is read from the copy, at the middle of the square it is drawn as, as the shaders read them. */
static void OpenGl_StoreImage(s32 x, s32 y, s32 width, s32 height, u16 *pixels) {
    OpenGl_CheckInsideVram("an image of", x, y, width, height);
    OpenGl_FreshenCopy(x, y, width, height);
    OpenGl_Blit(&gCopy, gScale, x, y, &gTransfer, 1, x, y, width, height);
    gGl.BindFramebuffer(GL_READ_FRAMEBUFFER, gTransfer.framebuffer);
    gGl.PixelStorei(GL_PACK_ALIGNMENT, sizeof(pixels[0]));
    gGl.ReadPixels(x, y, width, height, GL_RGBA, GL_UNSIGNED_SHORT_1_5_5_5_REV, pixels);
}

static void OpenGl_MoveImage(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y, s32 set_mask,
                             s32 check_mask) {
    if (set_mask || check_mask) {
        Port_Fatal("MoveImage with mask bits isn't in the OpenGL renderer");
    }
    OpenGl_CheckInsideVram("a move from", from_x, from_y, width, height);
    OpenGl_CheckInsideVram("a move to", x, y, width, height);
    OpenGl_Flush();
    OpenGl_FreshenCopy(from_x, from_y, width, height);
    OpenGl_AimAt(x, y, width, height);
    OpenGl_DrawImage(&gCopy, gScale, from_x, from_y, x, y, width, height, FULL_OPACITY);
    OpenGl_MarkStale(x, y, x + width, y + height);
}

static void OpenGl_SetUpProgram(void) {
    gProgram = Gl_CreateProgram(gVertexShader, gGeometryShader, gFragmentShader);
    gGl.UseProgram(gProgram);
    /* Textures are read from texture unit 0, where the copy is bound. */
    gGl.Uniform1i(Gl_UniformLocation(gProgram, "vram"), 0);
    gGl.Uniform1iv(Gl_UniformLocation(gProgram, "dither"), sizeof(gGpuDither) / sizeof(gGpuDither[0][0]),
                   &gGpuDither[0][0]);
    gScaleLocation = Gl_UniformLocation(gProgram, "vram_scale");
    gTrueColorLocation = Gl_UniformLocation(gProgram, "true_color");
    gTexelsDrawnLocation = Gl_UniformLocation(gProgram, "texels_drawn");
    gMultisampledLocation = Gl_UniformLocation(gProgram, "multisampled");
    gTargetOriginLocation = Gl_UniformLocation(gProgram, "target_origin");
    gTargetSizeLocation = Gl_UniformLocation(gProgram, "target_size");
    gTakingPixelsLocation = Gl_UniformLocation(gProgram, "taking_pixels");
    gSilhouetteLocation = Gl_UniformLocation(gProgram, "silhouette");
    gPullLocation = Gl_UniformLocation(gProgram, "pull");
    gWithoutStripsLocation = Gl_UniformLocation(gProgram, "without_strips");
    gFractionLocation = Gl_UniformLocation(gProgram, "fraction");
    gCameraNowLocation = Gl_UniformLocation(gProgram, "camera_now");
    gCameraThenLocation = Gl_UniformLocation(gProgram, "camera_then");
    gCameraStepLocation = Gl_UniformLocation(gProgram, "camera_step");
    gFartherLocation = Gl_UniformLocation(gProgram, "farther");

    gImageProgram = Gl_CreateProgram(gImageVertexShader, NULL, gImageFragmentShader);
    gGl.UseProgram(gImageProgram);
    gGl.Uniform1i(Gl_UniformLocation(gImageProgram, "image"), 0);
    gImageScaleLocation = Gl_UniformLocation(gImageProgram, "image_scale");
    gImageVramScaleLocation = Gl_UniformLocation(gImageProgram, "vram_scale");
    gImageOriginLocation = Gl_UniformLocation(gImageProgram, "image_origin");
    gImageDrawnOriginLocation = Gl_UniformLocation(gImageProgram, "drawn_origin");
}

/* Has the vertex array bound take `count` inputs from the buffer bound, whose vertices are `stride` bytes apart. */
static void OpenGl_SetInputs(const VertexInput *inputs, u32 count, size_t stride) {
    u32 i;

    for (i = 0; i < count; i++) {
        const VertexInput *input = &inputs[i];
        GLint location = Gl_AttributeLocation(gProgram, input->name);
        const void *offset = (const void *)input->offset;

        gGl.EnableVertexAttribArray(location);
        if (input->integer) {
            gGl.VertexAttribIPointer(location, input->size, input->type, stride, offset);
        } else {
            /* Not normalized: colours reach the shader as 0 to 255, as the PS1 has them. */
            gGl.VertexAttribPointer(location, input->size, input->type, GL_FALSE, stride, offset);
        }
    }
}

/* Makes a vertex array with a buffer of its own, both left bound. */
static void OpenGl_MakeVertexArray(GLuint *vertex_array, GLuint *vertex_buffer) {
    gGl.GenVertexArrays(1, vertex_array);
    gGl.BindVertexArray(*vertex_array);
    gGl.GenBuffers(1, vertex_buffer);
    gGl.BindBuffer(GL_ARRAY_BUFFER, *vertex_buffer);
}

/*
 * The batch's vertex array gives the shaders no motion: an input a vertex
 * array doesn't take from a buffer is 0 for every vertex. A kept set's
 * vertices start with a vertex as the batch has it (KeptVertex).
 */
static void OpenGl_SetUpVertices(void) {
    u32 i;

    OpenGl_MakeVertexArray(&gVertexArray, &gVertexBuffer);
    OpenGl_SetInputs(gVertexInputs, sizeof(gVertexInputs) / sizeof(gVertexInputs[0]), sizeof(OpenGlVertex));
    for (i = 0; i < RENDERER_KEPT_SETS; i++) {
        OpenGl_MakeVertexArray(&gKeptSets[i].vertex_array, &gKeptSets[i].vertex_buffer);
        OpenGl_SetInputs(gVertexInputs, sizeof(gVertexInputs) / sizeof(gVertexInputs[0]), sizeof(KeptVertex));
        OpenGl_SetInputs(gMotionInputs, sizeof(gMotionInputs) / sizeof(gMotionInputs[0]), sizeof(KeptVertex));
    }
}

/* Makes video memory at the scale, and its copy, which has everything yet to be copied into it. */
static void OpenGl_CreateVram(void) {
    s32 width = VRAM_WIDTH * gScale;
    s32 height = VRAM_HEIGHT * gScale;

    gVram = Gl_CreateFramebuffer(width, height);
    gCopy = Gl_CreateFramebuffer(width, height);
    gGl.UseProgram(gProgram);
    gGl.Uniform1i(gScaleLocation, gScale);
    gGl.Uniform1i(gMultisampledLocation, gSamples > 1);
    OpenGl_SetTarget(&gVram, 0, 0, VRAM_WIDTH, VRAM_HEIGHT);
    gStale = gNothing;
    OpenGl_MarkStale(0, 0, VRAM_WIDTH, VRAM_HEIGHT);
}

/*
 * Video memory made again at a scale, holding what it did, with its copy,
 * and the canvas left to be made again with the samples. The copy has all
 * of video memory by then, so the old video memory and canvas are deleted
 * before the new are made: the graphics card never needs room for both.
 */
static void OpenGl_RemakeVram(u32 scale, u32 samples) {
    static const Canvas no_canvas = {0};
    GlFramebuffer old_copy = gCopy;
    u32 old_scale = gScale;

    OpenGl_FinishWorld();
    OpenGl_LiftCanvas();
    OpenGl_FreshenCopy(0, 0, VRAM_WIDTH, VRAM_HEIGHT);
    Gl_DeleteFramebuffer(&gCanvas.framebuffer);
    gCanvas = no_canvas;
    Gl_DeleteFramebuffer(&gVram);
    gScale = scale;
    gSamples = samples;
    OpenGl_CreateVram();
    OpenGl_DrawImage(&old_copy, old_scale, 0, 0, 0, 0, VRAM_WIDTH, VRAM_HEIGHT, FULL_OPACITY);
    Gl_DeleteFramebuffer(&old_copy);
}

static void OpenGl_Init(void) {
    GLint max_texture_size;
    GLint max_samples;

    gGl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    gMaxScale = max_texture_size / VRAM_WIDTH;
    gGl.GetIntegerv(GL_MAX_SAMPLES, &max_samples);
    gMaxSamples = max_samples;
    gTransfer = Gl_CreateFramebuffer(VRAM_WIDTH, VRAM_HEIGHT);
    OpenGl_SetUpProgram();
    OpenGl_SetUpVertices();
    /*
     * Everything drawn gives the pixels it draws its stencil value:
     * STENCIL_FLAT but while the world's primitives draw. Without a stencil
     * buffer, as the window's, the stencil test lets everything through.
     */
    gGl.Enable(GL_STENCIL_TEST);
    gGl.StencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    gGl.StencilFunc(GL_ALWAYS, STENCIL_FLAT, STENCIL_MASK);
    OpenGl_CreateVram();
    /* Video memory starts out black, as the software renderer's does. */
    OpenGl_Fill(0, 0, VRAM_WIDTH, VRAM_HEIGHT, 0);
}

void OpenGlRenderer_SetResolutionScale(u32 scale) {
    scale = MIN(scale, gMaxScale);
    if (scale != gScale) {
        OpenGl_RemakeVram(scale, gSamples);
    }
}

void OpenGlRenderer_SetMultisampling(u32 samples) {
    samples = MIN(samples, gMaxSamples);
    if (samples != gSamples) {
        OpenGl_RemakeVram(gScale, samples);
    }
}

/*
 * OpenGL shades each sample on its own with sample shading, for the whole
 * of every sample: a minimum fraction of 1. It does nothing for a
 * framebuffer of one sample, as the canvas without multisampling is.
 */
void OpenGlRenderer_SetSupersampling(s32 supersampling) {
    if (supersampling == gSupersampling) {
        return;
    }
    OpenGl_Flush();
    gSupersampling = supersampling;
    if (supersampling) {
        gGl.Enable(GL_SAMPLE_SHADING);
        gGl.MinSampleShading(1.0f);
    } else {
        gGl.Disable(GL_SAMPLE_SHADING);
    }
}

void OpenGlRenderer_SetTrueColor(s32 true_color) {
    if (true_color == gTrueColor) {
        return;
    }
    OpenGl_Flush();
    gTrueColor = true_color;
    gGl.UseProgram(gProgram);
    gGl.Uniform1i(gTrueColorLocation, gTrueColor);
}

/* Primitives already batched keep the geometry they were given. */
void OpenGlRenderer_SetPreciseGeometry(s32 precise_geometry) {
    gPreciseGeometry = precise_geometry;
}

/* Primitives already batched keep the filtering they were given. */
void OpenGlRenderer_SetBilinearFiltering(s32 bilinear_filtering) {
    gBilinearFiltering = bilinear_filtering;
}

/* Triangles already batched or kept are placed as they were. */
void OpenGlRenderer_SetSilhouette(s32 silhouette) {
    gSilhouette = silhouette;
}

void OpenGlRenderer_SetShadowsHidden(s32 shadows_hidden) {
    gShadowsHidden = shadows_hidden;
}

static u32 OpenGl_ResolutionScale(void) {
    return gScale;
}

/*
 * Keeps a rectangle of video memory, from the copy brought up to date for
 * it, at the scale video memory has then: one kept at another scale, or
 * size, is made again.
 */
static void OpenGl_Keep(KeptRectangle *kept, const char *what, s32 x, s32 y, s32 width, s32 height) {
    OpenGl_CheckInsideVram(what, x, y, width, height);
    OpenGl_FinishWorld();
    OpenGl_FreshenCopy(x, y, width, height);
    if (kept->width != width || kept->height != height || kept->scale != gScale) {
        Gl_DeleteFramebuffer(&kept->framebuffer);
        kept->framebuffer = Gl_CreateFramebuffer(width * gScale, height * gScale);
        kept->width = width;
        kept->height = height;
        kept->scale = gScale;
    }
    kept->x = x;
    kept->y = y;
    OpenGl_Blit(&gCopy, gScale, x, y, &kept->framebuffer, gScale, 0, 0, width, height);
}

/*
 * The window shows the display as it is now, kept apart from the copy,
 * which changes as the game draws on. A display of no size, as before the
 * game sets one, has nothing to keep, and the window shows nothing of it.
 */
static GpuFrame OpenGl_KeepDisplay(s32 x, s32 y, s32 width, s32 height) {
    GpuFrame frame;

    if (width > 0 && height > 0) {
        OpenGl_Keep(&gDisplayed, "a display of", x, y, width, height);
    }
    frame.texture = gDisplayed.framebuffer.texture;
    frame.scale = gDisplayed.scale;
    frame.x = 0;
    frame.y = 0;
    return frame;
}

static void OpenGl_KeepPictureStart(u32 slot, s32 x, s32 y, s32 width, s32 height) {
    OpenGl_Keep(&gPictureStarts[slot], "a picture of", x, y, width, height);
}

/*
 * Makes the picture drawn into again unless it is already the size, scale
 * and samples asked for. Without multisampling there is no second picture,
 * and no names left of one to delete again later: OpenGL may reuse them.
 */
static void OpenGl_MakePicture(s32 width, s32 height) {
    static const GlFramebuffer none = {0};

    if (gPictureWidth == width && gPictureHeight == height && gPictureScale == gScale && gPictureSamples == gSamples) {
        return;
    }
    Gl_DeleteFramebuffer(&gPicture);
    Gl_DeleteFramebuffer(&gPictureShown);
    gPictureShown = none;
    gPicture = OpenGl_CreateDrawnFramebuffer(width * gScale, height * gScale);
    if (gSamples > 1) {
        gPictureShown = Gl_CreateFramebuffer(width * gScale, height * gScale);
    }
    gPictureWidth = width;
    gPictureHeight = height;
    gPictureScale = gScale;
    gPictureSamples = gSamples;
}

/* Video memory has drawn all it has been given first, so that nothing meant for it goes into the picture. */
static void OpenGl_StartPicture(u32 slot) {
    const KeptRectangle *start = &gPictureStarts[slot];

    OpenGl_FinishWorld();
    OpenGl_MakePicture(start->width, start->height);
    OpenGl_SetTarget(&gPicture, start->x, start->y, start->width, start->height);
    OpenGl_DrawImage(&start->framebuffer, start->scale, 0, 0, start->x, start->y, start->width, start->height,
                     FULL_OPACITY);
    gPictureRead = gNothing;
}

static void OpenGl_DissolvePicture(double fraction) {
    OpenGl_DrawImage(&gDisplayed.framebuffer, gDisplayed.scale, 0, 0, gTarget.left, gTarget.top, gDisplayed.width,
                     gDisplayed.height, fraction);
}

/* A multisampled picture's samples are averaged into one that can be read as a texture. */
static GpuFrame OpenGl_FinishPicture(void) {
    GpuFrame picture;

    OpenGl_FinishWorld();
    OpenGl_TargetVram();
    OpenGl_MarkStale(gPictureRead.left, gPictureRead.top, gPictureRead.right, gPictureRead.bottom);
    gPictureRead = gNothing;
    if (gPictureSamples > 1) {
        OpenGl_Blit(&gPicture, gPictureScale, 0, 0, &gPictureShown, gPictureScale, 0, 0, gPictureWidth,
                    gPictureHeight);
        picture.texture = gPictureShown.texture;
    } else {
        picture.texture = gPicture.texture;
    }
    picture.scale = gPictureScale;
    picture.x = 0;
    picture.y = 0;
    return picture;
}

static void OpenGl_StartKeeping(u32 set) {
    gKeeping = &gKeptSets[set];
    gKeeping->count = 0;
    gKeeping->scale = gScale;
}

/*
 * Whether the vertex shader can move a kept corner as it would be drawn
 * moved. In the world or a view, a corner of a triangle in perspective: one
 * drawn flat moves a whole pixel at a time, with its triangle's others. On
 * the screen, one drawn at its exact position, or one that stays.
 */
static s32 OpenGl_CanMove(const GpuVertex *vertex, const KeptCorner *corner, Placement placement) {
    if (corner->motion != KEPT_ON_SCREEN) {
        return placement != PLACED_FLAT;
    }
    return (gPreciseGeometry && vertex->precise) || (corner->before[0] == 0 && corner->before[1] == 0);
}

/*
 * Writes a kept vertex that moves in the world or a view (see KeptVertex),
 * or on the screen, where the frame before drew it `drawn_across` from
 * where it is drawn. It is written where it is kept, a field at a time:
 * some twenty thousand are kept for a frame.
 */
static void OpenGl_SetKeptVertex(KeptVertex *kept, const OpenGlVertex *vertex, const KeptCorner *corner,
                                 const GpuStyle *style, float drawn_across) {
    kept->vertex = *vertex;
    if (corner->motion == KEPT_ON_SCREEN) {
        memset(kept->place_now, 0, sizeof(kept->place_now));
        kept->place_before[0] = drawn_across;
        kept->place_before[1] = corner->before[1];
        kept->place_before[2] = 0.0f;
        memset(kept->screen_scale, 0, sizeof(kept->screen_scale));
        kept->motion = MOTION_ON_SCREEN;
        return;
    }
    memcpy(kept->place_now, corner->now, sizeof(kept->place_now));
    memcpy(kept->place_before, corner->before, sizeof(kept->place_before));
    kept->screen_scale[0] = corner->screen_scale[0] * style->horizontal_scale;
    kept->screen_scale[1] = corner->screen_scale[1];
    kept->motion = corner->motion == KEPT_IN_VIEW ? MOTION_IN_VIEW : MOTION_IN_WORLD;
}

/*
 * How far across the frame before drew a corner that was `across` from
 * where it is: scaled as positions are (GpuStyle.horizontal_scale), about
 * a middle that was `middle_across` from where it is.
 */
static float OpenGl_DrawnAcross(float across, float middle_across, const GpuStyle *style) {
    return middle_across + (across - middle_across) * style->horizontal_scale;
}

/*
 * How far across the middle a triangle is scaled about was in the frame
 * before: one squeezed about its own middle takes the middle with it, as
 * far as its corners move on average (GpuStyle.own_middle).
 */
static float OpenGl_MiddleAcross(const KeptCorner corners[3], const GpuStyle *style) {
    if (!style->own_middle) {
        return 0.0f;
    }
    return (corners[0].before[0] + corners[1].before[0] + corners[2].before[0]) / 3;
}

static s32 OpenGl_KeepTriangle(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2,
                               const KeptCorner corners[3], const GpuStyle *style) {
    const GpuVertex *given[3] = {v0, v1, v2};
    KeptTriangle *triangle = &gKeeping->triangles[gKeeping->count];
    KeptVertex *kept = &gKeptVertices[gKeeping->count * 3];
    OpenGlVertex vertices[3];
    Placement placement = OpenGl_TriangleVertices(v0, v1, v2, style, vertices);
    float middle_across = OpenGl_MiddleAcross(corners, style);
    u32 i;

    if (gKeeping->count == RENDERER_KEPT_TRIANGLES) {
        return FALSE;
    }
    for (i = 0; i < 3; i++) {
        if (!OpenGl_CanMove(given[i], &corners[i], placement)) {
            return FALSE;
        }
    }
    triangle->state_count = OpenGl_PrimitiveStates(style, placement, triangle->states);
    for (i = 0; i < 3; i++) {
        OpenGl_SetKeptVertex(&kept[i], &vertices[i], &corners[i], style,
                             OpenGl_DrawnAcross(corners[i].before[0], middle_across, style));
    }
    gKeeping->count++;
    return TRUE;
}

static s32 OpenGl_KeepRectangle(const GpuVertex *corner, s32 width, s32 height, const KeptCorner *motion,
                                const GpuStyle *style) {
    KeptTriangle *triangles = &gKeeping->triangles[gKeeping->count];
    KeptVertex *kept = &gKeptVertices[gKeeping->count * 3];
    OpenGlVertex vertices[RECTANGLE_VERTICES];
    u32 i;

    if (gKeeping->count + RENDERER_RECTANGLE_TRIANGLES > RENDERER_KEPT_TRIANGLES || motion->motion != KEPT_ON_SCREEN
        || !OpenGl_CanMove(corner, motion, PLACED_FLAT)
        || !OpenGl_RectangleVertices(corner, width, height, style, vertices)) {
        return FALSE;
    }
    for (i = 0; i < RENDERER_RECTANGLE_TRIANGLES; i++) {
        triangles[i].state_count = OpenGl_PrimitiveStates(style, PLACED_FLAT, triangles[i].states);
    }
    for (i = 0; i < RECTANGLE_VERTICES; i++) {
        OpenGl_SetKeptVertex(&kept[i], &vertices[i], motion, style, OpenGl_DrawnAcross(motion->before[0], 0.0f, style));
    }
    gKeeping->count += RENDERER_RECTANGLE_TRIANGLES;
    return TRUE;
}

static void OpenGl_FinishKeeping(void) {
    gGl.BindBuffer(GL_ARRAY_BUFFER, gKeeping->vertex_buffer);
    gGl.BufferData(GL_ARRAY_BUFFER, gKeeping->count * 3 * sizeof(gKeptVertices[0]), gKeptVertices, GL_DYNAMIC_DRAW);
    gKeeping = NULL;
}

/* A batch's state as it is at the resolution scale now, kept at `scale`: its drawing area is in scaled pixels. */
static BatchState OpenGl_StateAtScale(const BatchState *state, u32 scale) {
    BatchState scaled = *state;

    scaled.area.left = state->area.left / (s32)scale * (s32)gScale;
    scaled.area.top = state->area.top / (s32)scale * (s32)gScale;
    scaled.area.right = state->area.right / (s32)scale * (s32)gScale;
    scaled.area.bottom = state->area.bottom / (s32)scale * (s32)gScale;
    return scaled;
}

/* How many of a set's triangles from `first`, of `count`, are drawn in the one batch that `first` is. */
static u32 OpenGl_KeptRun(const KeptSet *set, u32 first, u32 count) {
    const KeptTriangle *triangle = &set->triangles[first];
    u32 run = 1;

    if (triangle->state_count != 1) {
        return 1;
    }
    while (run < count && triangle[run].state_count == 1
           && OpenGl_SameBatchState(&triangle[run].states[0], &triangle->states[0])) {
        run++;
    }
    return run;
}

/*
 * The batch has drawn all it holds first, so that what was drawn before
 * these is under them, and the copy is brought up to date for whatever
 * their textures are: a picture, which these are drawn for, is no part of
 * video memory, so nothing they draw makes it out of date again.
 */
static void OpenGl_DrawKept(u32 set_index, u32 first, u32 count, const KeptMoment *moment) {
    const KeptSet *set = &gKeptSets[set_index];
    u32 run;
    u32 i;

    OpenGl_Flush();
    OpenGl_FreshenCopy(0, 0, VRAM_WIDTH, VRAM_HEIGHT);
    gGl.UseProgram(gProgram);
    OpenGl_SetMoment(moment);
    gGl.BindVertexArray(set->vertex_array);
    for (; count > 0; first += run, count -= run) {
        const KeptTriangle *triangle = &set->triangles[first];

        run = OpenGl_KeptRun(set, first, count);
        for (i = 0; i < triangle->state_count; i++) {
            BatchState state = OpenGl_StateAtScale(&triangle->states[i], set->scale);

            OpenGl_DrawBatch(&state, first * 3, run * 3);
            if (OpenGl_HasLaterPart(&state)) {
                OpenGl_NoteLater(set, moment, first * 3, run * 3, &state);
            }
        }
    }
}

const Renderer gOpenGlRenderer = {
    "OpenGL",
    OpenGl_Init,
    OpenGl_DrawTriangle,
    OpenGl_DrawRectangle,
    OpenGl_Fill,
    OpenGl_LoadImage,
    OpenGl_StoreImage,
    OpenGl_MoveImage,
    OpenGl_ResolutionScale,
    OpenGl_KeepDisplay,
    OpenGl_KeepPictureStart,
    OpenGl_StartPicture,
    OpenGl_DissolvePicture,
    OpenGl_FinishPicture,
    OpenGl_StartKeeping,
    OpenGl_KeepTriangle,
    OpenGl_KeepRectangle,
    OpenGl_FinishKeeping,
    OpenGl_DrawKept,
};
