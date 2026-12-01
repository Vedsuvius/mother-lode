#include "glow_strands.h"

#include <math.h>

#include "bridge.h"
#include "gte.h"
#include "native.h"
#include "precision.h"
#include "primitive.h"
#include "psyq/libgte.h"
#include "scratchpad.h"
#include "widescreen.h"

/*
 * The routine that draws a strand, in each overlay that has it, and how it
 * starts, before the first of the overlay's own addresses
 * (Native_RegisterInOverlay). It projects each of the strand's points with
 * the camera's matrix, D_1F800014, and draws each piece as a quad left of
 * the middle line, a quad right of it, then a texture page.
 */
#define STRAND_OVERLAYS 2

static const u32 gDrawStrandPlaces[STRAND_OVERLAYS] = {0x800FECCC, 0x800FCEB8};
static const OverlayCode gDrawStrandStart = {16, 0x698446C4};

/*
 * A piece's quad pairs its corners: the first two are at the piece's newest
 * point, the last two at the point before it. Each pair is a corner on the
 * middle line, which the GTE projected, and one at the edge, which the game
 * put across the screen from it in whole pixels: the left quad has its edge
 * first, the right quad its middle.
 */
#define NEWEST_PAIR 0
#define PAIR_BEFORE 1

enum { LEFT, RIGHT, SIDES };

/*
 * A pair of a quad's corners: the middle's record, NULL if it has none, and
 * how many pixels across the screen the edge is from the middle.
 */
typedef struct {
    const u32 *middle_point;
    const PreciseVertex *middle;
    u32 *edge_point;
    s32 across;
} CornerPair;

/*
 * How far across the screen a side's edge was from the newest point of the
 * piece drawn last. The game works a piece's width out from its newest
 * point alone, so the next piece, which reaches back to that point, often
 * gives it a pixel more or less, and the edges step at the joint; each
 * point is given the width it had as the newest instead.
 */
typedef struct {
    s32 kept;
    u32 middle_word;
    s32 across;
} PointWidth;

/* A screen position's x, in its word's low 16 bits. */
static s32 GlowStrands_X(u32 word) {
    return (s16)word;
}

/* One of a quad's pairs of corners, as the quad of its side has them. */
static CornerPair GlowStrands_ReadPair(ShadedQuad *quad, u32 side, u32 pair) {
    u32 middle = pair * 2 + (side == LEFT ? 1 : 0);
    u32 edge = pair * 2 + (side == LEFT ? 0 : 1);
    CornerPair corners;

    corners.middle_point = &quad->corners[middle].point;
    corners.middle = Precision_InMemory(corners.middle_point);
    corners.edge_point = &quad->corners[edge].point;
    corners.across = GlowStrands_X(*corners.edge_point) - GlowStrands_X(*corners.middle_point);
    return corners;
}

/*
 * The vertex the GTE projected a middle point from, moved through the world
 * so that the camera sees it `across` pixels across from where it was, at
 * the TV's shape: along the line the camera's matrix turns into its view's
 * across, as far as that many pixels make at the point's depth.
 */
static SVECTOR GlowStrands_MovedAcross(const PreciseVertex *middle, s32 across) {
    const MATRIX *camera = &D_1F800014;
    double view_across = (double)across * middle->point.depth / (u16)Gte_ReadControl(GTE_CONTROL_H);
    double row_length_squared = 0.0;
    double step;
    SVECTOR vertex;
    u32 i;

    for (i = 0; i < 3; i++) {
        row_length_squared += (double)camera->m[0][i] * camera->m[0][i];
    }
    step = view_across * ONE / row_length_squared;
    vertex.vx = middle->source[0] + lround(camera->m[0][0] * step);
    vertex.vy = middle->source[1] + lround(camera->m[0][1] * step);
    vertex.vz = middle->source[2] + lround(camera->m[0][2] * step);
    vertex.pad = 0;
    return vertex;
}

/*
 * Gives a pair's edge corner the exact place it is drawn at: `across`
 * pixels of the TV's shape from its middle point, in the world. In
 * widescreen, where the GTE projects narrower across, the edge's point
 * becomes the GTE's, as the game's is that many of the narrower pixels
 * across; at the TV's shape the game's point is kept, as the PS1 has it.
 * An edge whose middle has no exact place is left as the game put it, with
 * no record: the packet's memory is used again two frames on, where the
 * record kept for an edge then could still count for the word.
 */
static void GlowStrands_PlaceEdge(const CornerPair *corners) {
    SVECTOR vertex;
    const PreciseVertex *projected = NULL;
    PreciseVertex record;

    if (corners->middle != NULL && corners->middle->exact) {
        vertex = GlowStrands_MovedAcross(corners->middle, corners->across);
        projected = Gte_ProjectVertex(&vertex);
    }
    if (projected == NULL) {
        Precision_SetInMemory(corners->edge_point, NULL);
        return;
    }
    record = *projected;
    if (Widescreen_MakingScale() != 1.0) {
        *corners->edge_point = record.word;
    }
    record.word = *corners->edge_point;
    Precision_SetInMemory(corners->edge_point, &record);
}

/* Places a quad's two edge corners, the one at the point before at the width that point had as the newest. */
static void GlowStrands_PlaceQuad(ShadedQuad *quad, u32 side, PointWidth *width) {
    CornerPair newest = GlowStrands_ReadPair(quad, side, NEWEST_PAIR);
    CornerPair before = GlowStrands_ReadPair(quad, side, PAIR_BEFORE);

    if (width->kept && width->middle_word == *before.middle_point) {
        before.across = width->across;
    }
    GlowStrands_PlaceEdge(&newest);
    GlowStrands_PlaceEdge(&before);
    width->kept = TRUE;
    width->middle_word = *newest.middle_point;
    width->across = newest.across;
}

/* Runs the strand routine called, then places the edges of the quads it drew, which it took from gNextPrimitive. */
static void GlowStrands_DrawStrand(void) {
    u32 *primitive = gNextPrimitive;
    PointWidth widths[SIDES] = {{0}};
    u32 side = LEFT;

    Bridge_CallReplaced(Native_CalledAddress());
    Gte_SetMatrix(&D_1F800014);
    for (; primitive < (u32 *)gNextPrimitive; primitive += 1 + (*primitive >> TAG_LENGTH_SHIFT)) {
        if (*primitive >> TAG_LENGTH_SHIFT == SHADED_QUAD_WORDS - 1) {
            GlowStrands_PlaceQuad((ShadedQuad *)primitive, side, &widths[side]);
            side = side == LEFT ? RIGHT : LEFT;
        }
    }
}

void GlowStrands_Init(void) {
    u32 overlay;

    for (overlay = 0; overlay < STRAND_OVERLAYS; overlay++) {
        Native_RegisterInOverlay(gDrawStrandPlaces[overlay], NATIVE_FUNCTION(GlowStrands_DrawStrand),
                                 gDrawStrandStart);
    }
}
