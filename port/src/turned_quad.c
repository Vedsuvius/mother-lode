#include "turned_quad.h"

#include <SDL3/SDL.h>

#include "gte.h"
#include "primitive.h"
#include "psyq/libgte.h"
#include "widescreen.h"

SDL_COMPILE_TIME_ASSERT(turned_quad_size, sizeof(TurnedQuad) == TEXTURED_QUAD_WORDS * sizeof(u32));

/* The GTE's matrix as the game projects a turned quad's points with it: no turn or move. */
static const MATRIX gUnturned = {{{ONE, 0, 0}, {0, ONE, 0}, {0, 0, ONE}}, {0, 0, 0}};

/*
 * The vertex the GTE projected a corner from, turned a quarter turn about
 * the quad's middle in the camera's view, as the game turns the projected
 * corners on the screen. The middle is halfway between the first and
 * opposite corners' vertices.
 */
static SVECTOR TurnedQuad_TurnedVertex(const PreciseVertex *corner, const PreciseVertex *first,
                                       const PreciseVertex *opposite) {
    s32 middle_x = (first->source[0] + opposite->source[0]) / 2;
    s32 middle_y = (first->source[1] + opposite->source[1]) / 2;
    SVECTOR vertex;

    vertex.vx = middle_x + (corner->source[1] - middle_y);
    vertex.vy = middle_y - (corner->source[0] - middle_x);
    vertex.vz = corner->source[2];
    vertex.pad = 0;
    return vertex;
}

/* A turned corner's record as the GTE projects it from its vertex: FALSE if the GTE kept none. */
static s32 TurnedQuad_ProjectCorner(const SVECTOR *vertex, PreciseVertex *record) {
    const PreciseVertex *projected = Gte_ProjectVertex(vertex);

    if (projected == NULL) {
        return FALSE;
    }
    *record = *projected;
    return TRUE;
}

/* Puts a turned corner's point in the quad as projected, in widescreen, and has its record be for the point. */
static void TurnedQuad_SetPoint(TurnedQuad *quad, u32 corner, PreciseVertex *record) {
    if (Widescreen_MakingScale() != 1.0) {
        quad->corners[corner].point = record->word;
    }
    record->word = quad->corners[corner].point;
}

s32 TurnedQuad_Project(TurnedQuad *quad, PreciseVertex records[TURNED_QUAD_CORNERS]) {
    const PreciseVertex *first = Precision_InMemory(&quad->corners[FIRST_CORNER].point);
    const PreciseVertex *opposite = Precision_InMemory(&quad->corners[OPPOSITE_CORNER].point);
    SVECTOR first_turned;
    SVECTOR opposite_turned;

    if (first == NULL || opposite == NULL) {
        return FALSE;
    }
    records[FIRST_CORNER] = *first;
    records[OPPOSITE_CORNER] = *opposite;
    first_turned = TurnedQuad_TurnedVertex(first, first, opposite);
    opposite_turned = TurnedQuad_TurnedVertex(opposite, first, opposite);
    Gte_SetMatrix(&gUnturned);
    if (!TurnedQuad_ProjectCorner(&first_turned, &records[FIRST_TURNED])
        || !TurnedQuad_ProjectCorner(&opposite_turned, &records[OPPOSITE_TURNED])) {
        return FALSE;
    }
    TurnedQuad_SetPoint(quad, FIRST_TURNED, &records[FIRST_TURNED]);
    TurnedQuad_SetPoint(quad, OPPOSITE_TURNED, &records[OPPOSITE_TURNED]);
    return TRUE;
}
