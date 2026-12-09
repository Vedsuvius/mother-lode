#include "corner_match.h"

#include <math.h>
#include <string.h>

/*
 * Each frame's corners, kept one after another as they come, and found by a
 * hash table of where each is among them, each in the first free slot from
 * where its vertex's hash points: a frame projects up to a few tens of
 * thousands. The corners of a vertex are in slots one after another, so all
 * of them come before a free slot.
 *
 * The slots are small and the corners in the order the game projects them,
 * which is much the same from frame to frame, so the memory a frame's
 * corners are kept and found in mostly stays in the processor's caches.
 */
#define SLOT_BITS 17
#define SLOT_COUNT (1u << SLOT_BITS)
/* A slot holds 1 more than its corner's place among the frame's corners, or this. */
#define FREE_SLOT 0
/* The most corners a frame keeps, past which they are left out: with half the slots taken, probing stays short. */
#define MOST_CORNERS (SLOT_COUNT / 2)
/* How many slots to look through: past that, a crowded table leaves a corner out. */
#define MOST_PROBES 64
/* 2^32 over the golden ratio: multiplying by it spreads similar vertices across the table. */
#define FIBONACCI_HASH 2654435761u
/*
 * How far a corner can move in a frame, in the camera's units, and still be
 * the same corner. Running, Mega Man moves about 64; a warp moves him
 * thousands. A guess between the two.
 */
#define MOST_MOVEMENT 1024.0f
/*
 * How far a corner can be from where one of the frame before was going and
 * still have come from there. A guess: what moves goes on much as it was
 * going, a shot within a few units of it, and drops burst out together from
 * one place a few units a frame; a shot just fired is some 900 from where
 * the one before it was going. It doesn't hold for one that was new in the
 * frame before, as how that is going isn't known yet: a bullet of the
 * Machine Gun Arm's flies 288 in a frame from where it was fired.
 */
#define NEW_DISTANCE 256.0f
#define PERCENT 100

typedef struct Corner {
    u32 source_address;
    s16 source[3];
    CornerPlace place;
    s32 followed;  /* it was found in the frame before */
    float step[3]; /* how far it moved in the world since then, if it was */
} Corner;

typedef struct CornerTable {
    u32 slots[SLOT_COUNT];
    Corner corners[MOST_CORNERS];
    u32 kept;  /* how many corners are kept */
    u32 drawn; /* how many corners were drawn */
    u32 found; /* how many of those were in the frame before */
} CornerTable;

static CornerTable gTables[2];
static CornerTable *gFrameBefore = &gTables[0];
static CornerTable *gThisFrame = &gTables[1];
/* Whether this frame has been drawn: the GTE's next projection starts the next. */
static s32 gDrawn;

static u32 CornerMatch_Hash(const PreciseVertex *corner) {
    u32 hash = corner->source_address;
    u32 i;

    for (i = 0; i < 3; i++) {
        hash = (hash ^ (u16)corner->source[i]) * FIBONACCI_HASH;
    }
    return hash >> (32 - SLOT_BITS);
}

static s32 CornerMatch_SameVertex(const Corner *kept, const PreciseVertex *corner) {
    return kept->source_address == corner->source_address
        && memcmp(kept->source, corner->source, sizeof(kept->source)) == 0;
}

static u32 *CornerMatch_Slot(CornerTable *table, u32 hash, u32 probe) {
    return &table->slots[(hash + probe) % SLOT_COUNT];
}

/* The corner a slot that isn't free holds. */
static Corner *CornerMatch_InSlot(CornerTable *table, u32 slot) {
    return &table->corners[slot - 1];
}

/* Whether a kept corner is from the same vertex at the same place in the world: it is that corner. */
static s32 CornerMatch_SameCorner(const Corner *kept, const PreciseVertex *corner) {
    return CornerMatch_SameVertex(kept, corner)
        && memcmp(kept->place.world, corner->world, sizeof(kept->place.world)) == 0;
}

/* Keeps a corner after those this frame has, its slot `slot`: the corner kept, or NULL if there is no room. */
static Corner *CornerMatch_Add(const PreciseVertex *corner, u32 *slot) {
    Corner *kept;

    if (gThisFrame->kept == MOST_CORNERS) {
        return NULL;
    }
    kept = &gThisFrame->corners[gThisFrame->kept++];
    kept->source_address = corner->source_address;
    memcpy(kept->source, corner->source, sizeof(kept->source));
    memcpy(kept->place.world, corner->world, sizeof(kept->place.world));
    memcpy(kept->place.view, corner->view, sizeof(kept->place.view));
    kept->followed = FALSE;
    memset(kept->step, 0, sizeof(kept->step));
    *slot = gThisFrame->kept;
    return kept;
}

/*
 * Keeps a corner in this frame's table, unless it is there already: the
 * corner kept, or NULL if the table is too crowded for it.
 */
static Corner *CornerMatch_Keep(const PreciseVertex *corner, u32 hash) {
    u32 probe;

    for (probe = 0; probe < MOST_PROBES; probe++) {
        u32 *slot = CornerMatch_Slot(gThisFrame, hash, probe);
        Corner *kept;

        if (*slot == FREE_SLOT) {
            return CornerMatch_Add(corner, slot);
        }
        kept = CornerMatch_InSlot(gThisFrame, *slot);
        if (CornerMatch_SameCorner(kept, corner)) {
            return kept;
        }
    }
    return NULL;
}

static float CornerMatch_SquaredDistance(const float a[3], const float b[3]) {
    float across = a[0] - b[0];
    float up = a[1] - b[1];
    float along = a[2] - b[2];

    return across * across + up * up + along * along;
}

/* Where a corner of the frame before was going: as far again as it had moved then. */
static void CornerMatch_Going(const Corner *before, float going[3]) {
    u32 i;

    for (i = 0; i < 3; i++) {
        going[i] = before->place.world[i] + before->step[i];
    }
}

/*
 * Whether `corner` is new, though `before` is the nearest corner of the
 * frame before to where that was going, at `distance` squared: further than
 * NEW_DISTANCE, nothing goes on from where it was going, such as a shot
 * just fired, or its flash, near where the shot before it died. Taken as
 * that one, it flew in from there between the game's frames, the further
 * the more the camera turned. A corner the port gave what it is is found
 * however far it moved, and so is one that was new in the frame before,
 * whose first step tells how it is going.
 */
static s32 CornerMatch_IsNew(const PreciseVertex *corner, const Corner *before, float distance) {
    return !corner->unique && before->followed && distance > NEW_DISTANCE * NEW_DISTANCE;
}

/*
 * Whether a corner of the frame before, going to `going`, is another
 * corner's of this frame than `corner`, `distance` squared from there: one
 * from the same vertex is nearer. Objects of a kind draw the same vertices,
 * and one whose pose jumps to a pose its neighbour held, as a beak shuts
 * beside a shut one, has its neighbour's corners of the frame before for
 * the only ones from its vertices: taken as its own, it stretched from the
 * neighbour between the game's frames. This frame's corners are all kept by
 * the time one is drawn (see corner_match.h).
 */
static s32 CornerMatch_IsAnothers(const float going[3], const PreciseVertex *corner, u32 hash, float distance) {
    u32 probe;

    for (probe = 0; probe < MOST_PROBES; probe++) {
        u32 slot = *CornerMatch_Slot(gThisFrame, hash, probe);
        const Corner *other;

        if (slot == FREE_SLOT) {
            break;
        }
        other = CornerMatch_InSlot(gThisFrame, slot);
        if (CornerMatch_SameVertex(other, corner) && !CornerMatch_SameCorner(other, corner)
            && CornerMatch_SquaredDistance(going, other->place.world) < distance) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * The corner of the frame before from the same vertex, near enough to be
 * the same, or however far for the only one there is, whose place going on
 * as it was going is nearest, and nearer this corner than any other of
 * this frame from the vertex, unless this corner is new. As it was going
 * tells a shot from the burst where the shot before it ended, still beside
 * it.
 */
static const Corner *CornerMatch_Before(const PreciseVertex *corner, u32 hash) {
    const Corner *nearest = NULL;
    float nearest_distance = INFINITY;
    float going[3];
    float distance;
    u32 probe;

    for (probe = 0; probe < MOST_PROBES; probe++) {
        u32 slot = *CornerMatch_Slot(gFrameBefore, hash, probe);
        const Corner *before;

        if (slot == FREE_SLOT) {
            break;
        }
        before = CornerMatch_InSlot(gFrameBefore, slot);
        if (!CornerMatch_SameVertex(before, corner)
            || (!corner->unique
                && CornerMatch_SquaredDistance(before->place.world, corner->world) > MOST_MOVEMENT * MOST_MOVEMENT)) {
            continue;
        }
        CornerMatch_Going(before, going);
        distance = CornerMatch_SquaredDistance(going, corner->world);
        if (distance <= nearest_distance
            && (corner->unique || !CornerMatch_IsAnothers(going, corner, hash, distance))) {
            nearest = before;
            nearest_distance = distance;
        }
    }
    if (nearest != NULL && CornerMatch_IsNew(corner, nearest, nearest_distance)) {
        return NULL;
    }
    return nearest;
}

/* The frame drawn is the frame before from now on, and the next starts with no corners. */
static void CornerMatch_NextFrame(void) {
    CornerTable *drawn = gThisFrame;

    gThisFrame = gFrameBefore;
    gFrameBefore = drawn;
    memset(gThisFrame->slots, FREE_SLOT, sizeof(gThisFrame->slots));
    gThisFrame->kept = 0;
    gThisFrame->drawn = 0;
    gThisFrame->found = 0;
    gDrawn = FALSE;
}

void CornerMatch_Projected(const PreciseVertex *corner) {
    if (gDrawn) {
        CornerMatch_NextFrame();
    }
    CornerMatch_Keep(corner, CornerMatch_Hash(corner));
}

const CornerPlace *CornerMatch_Drawn(const PreciseVertex *corner) {
    u32 hash = CornerMatch_Hash(corner);
    const Corner *before = CornerMatch_Before(corner, hash);
    Corner *kept = CornerMatch_Keep(corner, hash);
    u32 i;

    if (kept != NULL && before != NULL) {
        kept->followed = TRUE;
        for (i = 0; i < 3; i++) {
            kept->step[i] = corner->world[i] - before->place.world[i];
        }
    }
    gDrawn = TRUE;
    gThisFrame->drawn++;
    gThisFrame->found += before != NULL;
    return before != NULL ? &before->place : NULL;
}

#ifdef DEVELOPMENT
u32 CornerMatch_FoundPercent(void) {
    return gFrameBefore->drawn == 0 ? 0 : gFrameBefore->found * PERCENT / gFrameBefore->drawn;
}
#endif
