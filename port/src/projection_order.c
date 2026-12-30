#include "projection_order.h"

#include "bridge.h"
#include "gte.h"
#include "precision.h"

/* The routine that is running, the object it draws, and how many points it has projected. */
static u32 gRoutine;
static u32 gObject;
static u32 gProjected;

/* The routine is part of the name, in two halves: two routines may draw the same object. */
static void ProjectionOrder_Name(PreciseVertex *vertex) {
    vertex->source_address = gObject;
    vertex->source[0] = gProjected++;
    vertex->source[1] = (s16)gRoutine;
    vertex->source[2] = (s16)(gRoutine >> 16);
}

u32 ProjectionOrder_Call(u32 routine, u32 object) {
    u32 result;

    gRoutine = routine;
    gObject = object;
    gProjected = 0;
    Gte_WatchProjections(ProjectionOrder_Name);
    result = Bridge_CallReplaced(routine);
    Gte_WatchProjections(NULL);
    return result;
}
