#include "projection_order.h"

#include "bridge.h"
#include "cpu.h"
#include "gte.h"
#include "precision.h"

/* The most places in the game's code one routine's points are projected at, its helpers' among them. A guess at plenty. */
#define SITES_MOST 16

/* A place in the game's code that projects points, and how many the routine running has projected there. */
typedef struct {
    u32 address;
    u32 projected;
} Site;

/* The object the routine running draws, and the places it has projected points at. */
static u32 gObject;
static Site gSites[SITES_MOST];
static u32 gSiteCount;
/* The points the routine last run projected, as far as they are kept, in order. */
static PreciseVertex gPoints[PROJECTION_ORDER_POINTS_KEPT];
static u32 gPointCount;

/* The place the point being projected is projected at, or NULL past the most kept. */
static Site *ProjectionOrder_Site(void) {
    u32 i;

    for (i = 0; i < gSiteCount; i++) {
        if (gSites[i].address == gCpu->pc) {
            return &gSites[i];
        }
    }
    if (gSiteCount == SITES_MOST) {
        return NULL;
    }
    gSites[gSiteCount].address = gCpu->pc;
    gSites[gSiteCount].projected = 0;
    return &gSites[gSiteCount++];
}

/*
 * A point is known by its object, where in the code it is projected, in
 * two halves, and its order among the points projected there: a routine
 * that projects a point or not by what is in view, as the Blade Arm's
 * does for the glow at the blade's tip, keeps the order of the points of
 * its other loops.
 *
 * No other point of the frame has the name, so the point is found in the
 * frame before however far it moved (corner_match.h): the blade swings
 * further in a frame than anything is taken to move, and the points that
 * went too far stood still between frames while the rest moved.
 */
static void ProjectionOrder_Name(PreciseVertex *vertex) {
    Site *site = ProjectionOrder_Site();

    if (site == NULL) {
        return;
    }
    vertex->source_address = gObject;
    vertex->source[0] = site->projected++;
    vertex->source[1] = (s16)site->address;
    vertex->source[2] = (s16)(site->address >> 16);
    vertex->unique = TRUE;
    if (gPointCount < PROJECTION_ORDER_POINTS_KEPT) {
        gPoints[gPointCount++] = *vertex;
    }
}

u32 ProjectionOrder_Call(u32 routine, u32 object) {
    u32 result;

    gObject = object;
    gSiteCount = 0;
    gPointCount = 0;
    Gte_WatchProjections(ProjectionOrder_Name);
    result = Bridge_CallReplaced(routine);
    Gte_WatchProjections(NULL);
    return result;
}

const PreciseVertex *ProjectionOrder_Points(u32 *count) {
    *count = gPointCount;
    return gPoints;
}
