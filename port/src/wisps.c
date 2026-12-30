#include "wisps.h"

#include "bridge.h"
#include "memory.h"
#include "native.h"
#include "ribbon.h"
#include "scratchpad.h"

/*
 * func_800D7938 of the game's module, which draws a wisp, and how it
 * starts, which tells the module is the one loaded there. Its second
 * argument is the wisp: how many points it has, and the places they come
 * from. It turns each point into the camera's view, then projects that
 * with a matrix of no turn or move, and draws each piece as a draw mode, a
 * quad left of the middle line, then a quad right of it.
 */
#define DRAW_WISP 0x800D7938

static const OverlayCode gDrawWispStart = {16, 0x7FF8AF77};

/* The matrix of no turn or move, which the game projects a wisp's points by, already in the camera's view. */
static const MATRIX gNoTurn = {{{ONE, 0, 0}, {0, ONE, 0}, {0, 0, ONE}}, {0, 0, 0}};

/*
 * Runs the game's routine, then places the edges of the quads it drew,
 * which it took from gNextPrimitive, and names their corners: the wisp is
 * known by where it is in the PS1's memory.
 */
static void Wisps_DrawWisp(const void *object, const void *wisp) {
    u32 *primitive = gNextPrimitive;

    (void)object;
    Bridge_CallReplaced(DRAW_WISP);
    Ribbon_PlaceEdges(primitive, gNextPrimitive, &gNoTurn);
    Ribbon_NameCorners(primitive, gNextPrimitive, Memory_GameAddress(wisp));
}

void Wisps_Init(void) {
    Native_RegisterInOverlay(DRAW_WISP, NATIVE_FUNCTION(Wisps_DrawWisp), gDrawWispStart);
}
