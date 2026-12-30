#include "beams.h"

#include "memory.h"
#include "native.h"
#include "precision.h"
#include "primitive.h"
#include "projection_order.h"
#include "scratchpad.h"
#include "screen_motion.h"

/*
 * The routine that draws a beam, in each overlay that has it (ST0E01T,
 * ST3501T, ST41T and ST42T), and how it starts (Native_RegisterInOverlay).
 * Only ST41T's has been seen drawing.
 */
#define BEAM_OVERLAYS 4

static const u32 gDrawBeamPlaces[BEAM_OVERLAYS] = {0x800F8EA0, 0x800F1270, 0x800F3ED4, 0x800F7178};
static const OverlayCode gDrawBeamStart = {16, 0x3000D3AD};

#define QUAD_CORNERS 4

static s32 Beams_X(u32 place) {
    return (s16)place;
}

static s32 Beams_Y(u32 place) {
    return (s16)(place >> 16);
}

/*
 * Whether a point is one along the beam: projected where the routine's
 * first was. The routine projects each again, and one beside it, to work
 * out how wide the beam is there; a corner kept by one of those is drawn a
 * fraction of a pixel off its neighbours, and in widescreen its quad is
 * squeezed about another middle than the quad beside it, which left a seam
 * down the beam.
 */
static s32 Beams_IsAlongBeam(const PreciseVertex *point, const PreciseVertex *first) {
    return point->source[1] == first->source[1] && point->source[2] == first->source[2];
}

/*
 * Which of the points along the beam is nearest a corner on the screen:
 * the one the game placed it by. The first of points at one place, as the
 * end of one piece and the start of the next are.
 */
static u32 Beams_NearestPoint(u32 corner, const PreciseVertex *points, u32 point_count) {
    u32 nearest = 0;
    s32 nearest_distance = 0;
    u32 i;

    for (i = 0; i < point_count; i++) {
        s32 across = Beams_X(points[i].word) - Beams_X(corner);
        s32 down = Beams_Y(points[i].word) - Beams_Y(corner);
        s32 distance = across * across + down * down;

        if (Beams_IsAlongBeam(&points[i], &points[0]) && (i == 0 || distance < nearest_distance)) {
            nearest = i;
            nearest_distance = distance;
        }
    }
    return nearest;
}

/*
 * Runs the beam routine called, with its points known as the beam's
 * (projection_order.h), then goes through the quads it drew, which it took
 * from gNextPrimitive, keeping beside each corner the point it was placed by. A
 * point is kept once, when the first corner by it is come to; with no room
 * for it, its corners are left as they were.
 */
static void Beams_DrawBeam(const void *beam) {
    const u32 *primitive = gNextPrimitive;
    u32 kept[PROJECTION_ORDER_POINTS_KEPT] = {0};
    const PreciseVertex *points;
    u32 point_count;
    u32 corner;

    ProjectionOrder_Call(Native_CalledAddress(), Memory_GameAddress(beam));
    points = ProjectionOrder_Points(&point_count);
    if (point_count == 0) {
        return;
    }
    for (; primitive < (const u32 *)gNextPrimitive; primitive += 1 + (*primitive >> TAG_LENGTH_SHIFT)) {
        const ShadedQuad *quad = (const ShadedQuad *)primitive;

        if (*primitive >> TAG_LENGTH_SHIFT != SHADED_QUAD_WORDS - 1) {
            continue;
        }
        for (corner = 0; corner < QUAD_CORNERS; corner++) {
            u32 nearest = Beams_NearestPoint(quad->corners[corner].point, points, point_count);

            if (kept[nearest] == 0) {
                kept[nearest] = ScreenMotion_KeepPoint(&points[nearest]);
            }
            if (kept[nearest] != 0) {
                ScreenMotion_KeepAbout(&quad->corners[corner].point, kept[nearest], 0, 0);
            }
        }
    }
}

void Beams_Init(void) {
    u32 overlay;

    for (overlay = 0; overlay < BEAM_OVERLAYS; overlay++) {
        Native_RegisterInOverlay(gDrawBeamPlaces[overlay], NATIVE_FUNCTION(Beams_DrawBeam), gDrawBeamStart);
    }
}
