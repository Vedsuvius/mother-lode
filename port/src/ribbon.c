#include "ribbon.h"

#include <math.h>

#include "gte.h"
#include "interpolation.h"
#include "precision.h"
#include "widescreen.h"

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

/* What a corner is of its point along the ribbon. */
enum { MIDDLE, LEFT_EDGE, RIGHT_EDGE };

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
static s32 Ribbon_X(u32 word) {
    return (s16)word;
}

/* One of a quad's pairs of corners, as the quad of its side has them. */
static CornerPair Ribbon_ReadPair(ShadedQuad *quad, u32 side, u32 pair) {
    u32 middle = pair * 2 + (side == LEFT ? 1 : 0);
    u32 edge = pair * 2 + (side == LEFT ? 0 : 1);
    CornerPair corners;

    corners.middle_point = &quad->corners[middle].point;
    corners.middle = Precision_InMemory(corners.middle_point);
    corners.edge_point = &quad->corners[edge].point;
    corners.across = Ribbon_X(*corners.edge_point) - Ribbon_X(*corners.middle_point);
    return corners;
}

/*
 * The vertex the GTE projected a middle point from, moved through the world
 * so that the camera sees it `across` pixels across from where it was, at
 * the TV's shape: along the line the matrix it was projected by turns into the view's
 * across, as far as that many pixels make at the point's depth.
 */
static SVECTOR Ribbon_MovedAcross(const PreciseVertex *middle, s32 across, const MATRIX *matrix) {
    double view_across = (double)across * middle->point.depth / (u16)Gte_ReadControl(GTE_CONTROL_H);
    double row_length_squared = 0.0;
    double step;
    SVECTOR vertex;
    u32 i;

    for (i = 0; i < 3; i++) {
        row_length_squared += (double)matrix->m[0][i] * matrix->m[0][i];
    }
    step = view_across * ONE / row_length_squared;
    vertex.vx = middle->source[0] + lround(matrix->m[0][0] * step);
    vertex.vy = middle->source[1] + lround(matrix->m[0][1] * step);
    vertex.vz = middle->source[2] + lround(matrix->m[0][2] * step);
    vertex.pad = 0;
    return vertex;
}

/*
 * Gives a pair's edge corner the exact place it is drawn at: `across`
 * pixels of the TV's shape from its middle point, in the world. In
 * widescreen, where the GTE projects narrower across, the edge's point
 * becomes the GTE's, as the game's is that many of the narrower pixels
 * across; at the TV's shape the game's point is kept, as the PS1 has it.
 * A middle nearer the camera than the GTE divides has its place beyond the
 * GTE's limits (PreciseVertex.beyond), and its edge is placed beside that.
 * An edge whose middle has no place is left as the game put it, with no
 * record: the packet's memory is used again two frames on, where the
 * record kept for an edge then could still count for the word.
 */
static void Ribbon_PlaceEdge(const CornerPair *corners, const MATRIX *matrix) {
    SVECTOR vertex;
    const PreciseVertex *projected = NULL;
    PreciseVertex record;

    if (corners->middle != NULL && (corners->middle->exact || corners->middle->beyond)) {
        vertex = Ribbon_MovedAcross(corners->middle, corners->across, matrix);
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
static void Ribbon_PlaceQuad(ShadedQuad *quad, u32 side, PointWidth *width, const MATRIX *matrix) {
    CornerPair newest = Ribbon_ReadPair(quad, side, NEWEST_PAIR);
    CornerPair before = Ribbon_ReadPair(quad, side, PAIR_BEFORE);

    if (width->kept && width->middle_word == *before.middle_point) {
        before.across = width->across;
    }
    Ribbon_PlaceEdge(&newest, matrix);
    Ribbon_PlaceEdge(&before, matrix);
    width->kept = TRUE;
    width->middle_word = *newest.middle_point;
    width->across = newest.across;
}


/* Whether a primitive is one of a ribbon's quads, by its tag's length. */
static s32 Ribbon_IsQuad(const u32 *primitive) {
    return *primitive >> TAG_LENGTH_SHIFT == SHADED_QUAD_WORDS - 1;
}

/* The primitive built after one, by its tag's length. */
static u32 *Ribbon_Next(u32 *primitive) {
    return primitive + 1 + (*primitive >> TAG_LENGTH_SHIFT);
}

void Ribbon_PlaceEdges(u32 *primitive, const u32 *end, const MATRIX *matrix) {
    PointWidth widths[SIDES] = {{0}};
    u32 side = LEFT;

    Gte_SetMatrix(matrix);
    for (; primitive < end; primitive = Ribbon_Next(primitive)) {
        if (Ribbon_IsQuad(primitive)) {
            Ribbon_PlaceQuad((ShadedQuad *)primitive, side, &widths[side], matrix);
            side = side == LEFT ? RIGHT : LEFT;
        }
    }
}

/* Keeps what a corner is in its record, if it has one: which ribbon's, which point along it, and which corner of that. */
static void Ribbon_NameCorner(const u32 *point, u32 ribbon, u32 along, u32 corner) {
    const PreciseVertex *kept = Precision_InMemory(point);
    PreciseVertex record;

    if (kept == NULL) {
        return;
    }
    record = *kept;
    record.source_address = ribbon;
    record.source[0] = along;
    record.source[1] = corner;
    record.source[2] = 0;
    Interpolation_NoteProjected(&record);
    Precision_SetInMemory(point, &record);
}

/* Names both corners of each of a quad's pairs, the quad of the piece `piece` along the ribbon. */
static void Ribbon_NameQuad(ShadedQuad *quad, u32 side, u32 ribbon, u32 piece) {
    u32 pair;

    for (pair = NEWEST_PAIR; pair <= PAIR_BEFORE; pair++) {
        CornerPair corners = Ribbon_ReadPair(quad, side, pair);

        Ribbon_NameCorner(corners.middle_point, ribbon, piece + pair, MIDDLE);
        Ribbon_NameCorner(corners.edge_point, ribbon, piece + pair, side == LEFT ? LEFT_EDGE : RIGHT_EDGE);
    }
}

void Ribbon_NameCorners(u32 *primitive, const u32 *end, u32 ribbon) {
    u32 side = LEFT;
    u32 piece = 0;

    for (; primitive < end; primitive = Ribbon_Next(primitive)) {
        if (Ribbon_IsQuad(primitive)) {
            Ribbon_NameQuad((ShadedQuad *)primitive, side, ribbon, piece);
            piece += side == RIGHT;
            side = side == LEFT ? RIGHT : LEFT;
        }
    }
}
