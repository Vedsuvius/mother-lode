#include "glow_strands.h"

#include "bridge.h"
#include "native.h"
#include "ribbon.h"
#include "scratchpad.h"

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

/* Runs the strand routine called, then places the edges of the quads it drew, which it took from gNextPrimitive. */
static void GlowStrands_DrawStrand(void) {
    u32 *primitive = gNextPrimitive;

    Bridge_CallReplaced(Native_CalledAddress());
    Ribbon_PlaceEdges(primitive, gNextPrimitive, &D_1F800014);
}

void GlowStrands_Init(void) {
    u32 overlay;

    for (overlay = 0; overlay < STRAND_OVERLAYS; overlay++) {
        Native_RegisterInOverlay(gDrawStrandPlaces[overlay], NATIVE_FUNCTION(GlowStrands_DrawStrand),
                                 gDrawStrandStart);
    }
}
