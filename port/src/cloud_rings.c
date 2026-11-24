#include "cloud_rings.h"

#include "bridge.h"
#include "gte.h"
#include "interpolation.h"
#include "native.h"
#include "precision.h"
#include "primitive.h"
#include "psyq/libgte.h"
#include "scratchpad.h"
#include "widescreen.h"

/*
 * Each of the three area overlays draws its rings with three routines, the
 * same in each overlay but for the overlay's own addresses: here are their
 * places in ST02T, ST3AT and ST49T, and how each starts, before the first
 * of those addresses (Native_RegisterInOverlay). Each makes room on the
 * stack, keeps the registers it uses and its first argument (a guess: the
 * object it draws), sets a register to 0x1F800100, where it keeps its
 * matrix of no turn or move, and starts that matrix with ONE.
 */
#define RING_ROUTINES 3
#define RING_OVERLAYS 3

static const u32 gRoutinePlaces[RING_ROUTINES][RING_OVERLAYS] = {
    {0x800EAD98, 0x800EC0EC, 0x800E8E7C},
    {0x800EB3E0, 0x800EC734, 0x800E94C4},
    {0x800EBA50, 0x800ECDA4, 0x800E9B34},
};

static const OverlayCode gRoutineStarts[RING_ROUTINES] = {
    {7, 0xBA3610BA},
    {7, 0x40165793},
    {7, 0x4DFAE530},
};

/*
 * A puff is a square facing the camera, turned to an angle of its own, and
 * drawn as a textured quad. Its routine projects three points in the
 * camera's view, with no turn or move: a corner, the opposite one and the
 * middle. It puts the first two in the quad as the GTE gave them, and works
 * the other two out on the screen, turning those a quarter turn about the
 * middle. The port has no record of where the two worked out really are
 * (precision.h), so the puffs went a whole pixel at a time, each as its
 * corners rounded on, and grew and shrank by a pixel: the ring shook as it
 * turned, and frames drawn between the game's couldn't move them.
 */
typedef struct {
    u32 tag;
    u32 code; /* and its colour */
    struct {
        u32 point;
        u32 texel; /* the first's has the colour table above it */
    } corners[4];
} PuffQuad;

/* A puff's corners in its quad: the projected first and opposite, and each turned a quarter turn. */
enum {
    FIRST_CORNER,
    FIRST_TURNED,
    OPPOSITE_TURNED,
    OPPOSITE_CORNER,
    PUFF_CORNERS
};

/* The GTE's matrix as the routines project a puff's points with it: no turn or move. */
static const MATRIX gUnturned = {{{ONE, 0, 0}, {0, ONE, 0}, {0, 0, ONE}}, {0, 0, 0}};

/* Projects a vertex in the camera's view as the routines project a puff's points; the result is in SXY2. */
static void CloudRings_Project(const SVECTOR *vertex) {
    const u32 *words = (const u32 *)vertex;

    Gte_LoadData(GTE_DATA_VXY0, &words[0]);
    Gte_LoadData(GTE_DATA_VZ0, &words[1]);
    Gte_Execute(GTE_RTPS);
}

/*
 * The vertex the GTE projected a corner from, turned a quarter turn about
 * the puff's middle in the camera's view, as the routine turns the
 * projected corners on the screen. The middle is halfway between the first
 * and opposite corners' vertices.
 */
static SVECTOR CloudRings_TurnedVertex(const PreciseVertex *corner, const PreciseVertex *first,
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

/*
 * A turned corner's record as the GTE projects it from its vertex: FALSE
 * if the GTE kept none. In widescreen the GTE projects the puffs narrower
 * across, so that turning the projected corners a quarter turn on the
 * screen no longer makes a square: the corner's point goes in the quad as
 * projected. At the TV's shape the two are the same but for rounding, and
 * the routine's point is kept, as the PS1 has it.
 */
static s32 CloudRings_ProjectCorner(PuffQuad *quad, u32 corner, const SVECTOR *vertex, PreciseVertex *record) {
    const PreciseVertex *projected;

    CloudRings_Project(vertex);
    projected = Gte_PreciseData(GTE_DATA_SXY2);
    if (projected == NULL) {
        return FALSE;
    }
    *record = *projected;
    if (Widescreen_MakingScale() != 1.0) {
        quad->corners[corner].point = record->word;
    }
    record->word = quad->corners[corner].point;
    return TRUE;
}

/*
 * Keeps a corner's record beside its point in the quad, knowing it by what
 * it is: its ring's routine, the puff's colour table and first texel, which
 * pick which picture of a puff it shows, and which corner it is. A puff's
 * points are worked out afresh each frame, so it is found in the frame
 * before by that (corner_match.h).
 */
static void CloudRings_KeepCorner(PuffQuad *quad, u32 corner, PreciseVertex *record, u32 routine) {
    record->source_address = routine;
    record->source[0] = quad->corners[0].texel >> 16;
    record->source[1] = (s16)quad->corners[0].texel;
    record->source[2] = corner;
    Interpolation_NoteProjected(record);
    Precision_SetInMemory(&quad->corners[corner].point, record);
}

/*
 * Gives a puff its two turned corners as the GTE projects them, from the
 * first and opposite corners' vertices turned, so that all four have their
 * exact places.
 */
static void CloudRings_PlacePuff(PuffQuad *quad, u32 routine) {
    const PreciseVertex *first = Precision_InMemory(&quad->corners[FIRST_CORNER].point);
    const PreciseVertex *opposite = Precision_InMemory(&quad->corners[OPPOSITE_CORNER].point);
    PreciseVertex records[PUFF_CORNERS];
    SVECTOR first_turned;
    SVECTOR opposite_turned;
    u32 corner;

    if (first == NULL || opposite == NULL) {
        return;
    }
    records[FIRST_CORNER] = *first;
    records[OPPOSITE_CORNER] = *opposite;
    first_turned = CloudRings_TurnedVertex(first, first, opposite);
    opposite_turned = CloudRings_TurnedVertex(opposite, first, opposite);
    if (!CloudRings_ProjectCorner(quad, FIRST_TURNED, &first_turned, &records[FIRST_TURNED])
        || !CloudRings_ProjectCorner(quad, OPPOSITE_TURNED, &opposite_turned, &records[OPPOSITE_TURNED])) {
        return;
    }
    for (corner = 0; corner < PUFF_CORNERS; corner++) {
        CloudRings_KeepCorner(quad, corner, &records[corner], routine);
    }
}

/*
 * Runs the ring's routine called, then places the puffs it drew, the quads
 * it took from gNextPrimitive, with the GTE's matrix as the routine has it
 * for each puff it draws.
 */
static void CloudRings_DrawRing(void) {
    u32 routine = Native_CalledAddress();
    PuffQuad *quad = gNextPrimitive;

    Bridge_CallReplaced(routine);
    Gte_SetMatrix(&gUnturned);
    for (; quad < (PuffQuad *)gNextPrimitive; quad++) {
        if ((quad->code & ~PRIMITIVE_ADDRESS) != PRIMITIVE_TEXTURED_QUAD) {
            return;
        }
        CloudRings_PlacePuff(quad, routine);
    }
}

void CloudRings_Init(void) {
    u32 routine;
    u32 overlay;

    for (routine = 0; routine < RING_ROUTINES; routine++) {
        for (overlay = 0; overlay < RING_OVERLAYS; overlay++) {
            Native_RegisterInOverlay(gRoutinePlaces[routine][overlay], NATIVE_FUNCTION(CloudRings_DrawRing),
                                     gRoutineStarts[routine]);
        }
    }
}
