#include "cloud_rings.h"

#include "bridge.h"
#include "interpolation.h"
#include "native.h"
#include "precision.h"
#include "primitive.h"
#include "scratchpad.h"
#include "turned_quad.h"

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
 * Keeps a corner's record beside its point in the puff's quad, knowing it
 * by what it is: its ring's routine, the puff's colour table and first
 * texel, which pick which picture of a puff it shows, and which corner it
 * is. A puff's points are worked out afresh each frame, so it is found in
 * the frame before by that (corner_match.h).
 */
static void CloudRings_KeepCorner(TurnedQuad *quad, u32 corner, PreciseVertex *record, u32 routine) {
    record->source_address = routine;
    record->source[0] = quad->corners[0].texel >> 16;
    record->source[1] = (s16)quad->corners[0].texel;
    record->source[2] = corner;
    Interpolation_NoteProjected(record);
    Precision_SetInMemory(&quad->corners[corner].point, record);
}

/* Gives all four corners of a puff, a turned quad, their exact places, known by what each is. */
static void CloudRings_PlacePuff(TurnedQuad *quad, u32 routine) {
    PreciseVertex records[TURNED_QUAD_CORNERS];
    u32 corner;

    if (!TurnedQuad_Project(quad, records)) {
        return;
    }
    for (corner = 0; corner < TURNED_QUAD_CORNERS; corner++) {
        CloudRings_KeepCorner(quad, corner, &records[corner], routine);
    }
}

/* Runs the ring's routine called, then places the puffs it drew, the quads it took from gNextPrimitive. */
static void CloudRings_DrawRing(void) {
    u32 routine = Native_CalledAddress();
    TurnedQuad *quad = gNextPrimitive;

    Bridge_CallReplaced(routine);
    for (; quad < (TurnedQuad *)gNextPrimitive; quad++) {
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
