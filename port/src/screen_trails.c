#include "screen_trails.h"

#include "memory.h"
#include "native.h"
#include "precision.h"
#include "primitive.h"
#include "projection_order.h"
#include "scratchpad.h"
#include "screen_motion.h"

/*
 * The routine that draws a trail, in each overlay that has it, and how it
 * starts, before the first of the overlay's own addresses
 * (Native_RegisterInOverlay). It projects the point, puts its place on the
 * screen first among the trail's, each of the others moving one back, and
 * draws a draw mode, then each piece from the last to the first: a quad
 * one side of the line through two places, and a quad the other side.
 */
#define TRAIL_OVERLAYS 2

static const u32 gDrawTrailPlaces[TRAIL_OVERLAYS] = {0x800FE04C, 0x800FC238};
static const OverlayCode gDrawTrailStart = {16, 0xD777688D};

#define TRAIL_PLACES 4
#define QUADS_PER_PIECE 2
#define QUAD_CORNERS 4
/* A quad's first two corners are at its piece's newer place, and its last two at the older. */
#define CORNERS_PER_PLACE 2

/*
 * How far a place can move on the screen in a frame, in pixels, and still
 * be followed. A guess: further, the trail was left undrawn for a while,
 * or its object is another's now.
 */
#define LONGEST_STEP 64

/* The object the routine is called with, as far as the port reads it. */
typedef struct {
    u8 unk0[9];
    u8 places_kept; /* how many of `places` hold a place, which the routine counts up to TRAIL_PLACES */
    u8 unkA[0xE];
    u32 places[TRAIL_PLACES]; /* where the point was on the screen, as a primitive's position word, newest first */
} Trail;

static s32 ScreenTrails_X(u32 place) {
    return (s16)place;
}

static s32 ScreenTrails_Y(u32 place) {
    return (s16)(place >> 16);
}

/*
 * Keeps where a corner was in the frame before: as far from where its
 * place was then as it is from its place now. A place the GTE projected
 * has a record of that beside it, which would move it through the world;
 * the trail is on the screen, so the record goes.
 */
static void ScreenTrails_FollowCorner(const u32 *corner, u32 place, u32 place_before) {
    s32 across = ScreenTrails_X(place_before) - ScreenTrails_X(place);
    s32 down = ScreenTrails_Y(place_before) - ScreenTrails_Y(place);

    Precision_SetInMemory(corner, NULL);
    if (ABS(across) <= LONGEST_STEP && ABS(down) <= LONGEST_STEP) {
        ScreenMotion_Keep(corner, ScreenTrails_X(*corner) + across, ScreenTrails_Y(*corner) + down);
    }
}

/* Follows the corners of a quad of the piece from the trail's place `newer` to the next, where they had places before. */
static void ScreenTrails_FollowQuad(const ShadedQuad *quad, const Trail *trail, const u32 *places_before,
                                    u32 kept_before, u32 newer) {
    u32 corner;

    for (corner = 0; corner < QUAD_CORNERS; corner++) {
        u32 place = newer + corner / CORNERS_PER_PLACE;

        if (place < kept_before) {
            ScreenTrails_FollowCorner(&quad->corners[corner].point, trail->places[place], places_before[place]);
        }
    }
}

/*
 * Runs the trail routine called, then follows the quads it drew, which it
 * took from gNextPrimitive: the place that is now a trail's first, second
 * and so on was where the first, second and so on was in the frame before.
 * The point the routine projects is known as the trail's
 * (projection_order.h): the game puts a glow about it, which stood still
 * between the game's frames.
 */
static void ScreenTrails_DrawTrail(const Trail *trail) {
    const u32 *primitive = gNextPrimitive;
    u32 kept_before = trail->places_kept;
    u32 places_before[TRAIL_PLACES];
    u32 quads = 0;
    u32 i;

    for (i = 0; i < TRAIL_PLACES; i++) {
        places_before[i] = trail->places[i];
    }
    ProjectionOrder_Call(Native_CalledAddress(), Memory_GameAddress(trail));
    for (; primitive < (const u32 *)gNextPrimitive; primitive += 1 + (*primitive >> TAG_LENGTH_SHIFT)) {
        u32 piece = quads / QUADS_PER_PIECE;

        if (*primitive >> TAG_LENGTH_SHIFT != SHADED_QUAD_WORDS - 1 || piece + 2 > trail->places_kept) {
            continue;
        }
        ScreenTrails_FollowQuad((const ShadedQuad *)primitive, trail, places_before, kept_before,
                                trail->places_kept - 2 - piece);
        quads++;
    }
}

void ScreenTrails_Init(void) {
    u32 overlay;

    for (overlay = 0; overlay < TRAIL_OVERLAYS; overlay++) {
        Native_RegisterInOverlay(gDrawTrailPlaces[overlay], NATIVE_FUNCTION(ScreenTrails_DrawTrail),
                                 gDrawTrailStart);
    }
}
