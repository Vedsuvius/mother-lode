#include "corner_match.h"

#include <math.h>
#include <string.h>

/*
 * Each frame's corners, in a hash table, each in the first free slot from
 * where its vertex's hash points: a frame projects up to a few tens of
 * thousands. The corners of a vertex are in slots one after another, so all
 * of them come before a free slot.
 */
#define SLOT_BITS 17
#define SLOT_COUNT (1u << SLOT_BITS)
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
 * the one before it was going.
 */
#define NEW_DISTANCE 256.0f
#define PERCENT 100

typedef struct CornerSlot {
    u32 frame; /* the frame it was filled in: slots from other frames are free */
    u32 source_address;
    s16 source[3];
    CornerPlace place;
    float step[3]; /* how far it moved in the world since the frame before, if it was found there */
} CornerSlot;

typedef struct CornerTable {
    CornerSlot *slots;
    u32 frame; /* the frame its slots were filled in */
    u32 count; /* how many corners were drawn */
    u32 found; /* how many of those were in the frame before */
} CornerTable;

static CornerSlot gSlots[2][SLOT_COUNT];
/* Frames are numbered from 1, so the slots, starting at frame 0, start free. */
static CornerTable gTables[2] = {{gSlots[0], 1, 0, 0}, {gSlots[1], 2, 0, 0}};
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

static s32 CornerMatch_SameVertex(const CornerSlot *slot, const PreciseVertex *corner) {
    return slot->source_address == corner->source_address
        && memcmp(slot->source, corner->source, sizeof(slot->source)) == 0;
}

static CornerSlot *CornerMatch_Slot(const CornerTable *table, u32 hash, u32 probe) {
    return &table->slots[(hash + probe) % SLOT_COUNT];
}

/* Whether a slot has a corner from the same vertex at the same place in the world: it is that corner. */
static s32 CornerMatch_SameCorner(const CornerSlot *slot, const PreciseVertex *corner) {
    return CornerMatch_SameVertex(slot, corner)
        && memcmp(slot->place.world, corner->world, sizeof(slot->place.world)) == 0;
}

/*
 * Keeps a corner in this frame's table, unless it is there already: its
 * slot, or NULL if the table is too crowded for it.
 */
static CornerSlot *CornerMatch_Keep(const PreciseVertex *corner, u32 hash) {
    CornerSlot *slot;
    u32 probe;

    for (probe = 0; probe < MOST_PROBES; probe++) {
        slot = CornerMatch_Slot(gThisFrame, hash, probe);
        if (slot->frame != gThisFrame->frame) {
            slot->frame = gThisFrame->frame;
            slot->source_address = corner->source_address;
            memcpy(slot->source, corner->source, sizeof(slot->source));
            memcpy(slot->place.world, corner->world, sizeof(slot->place.world));
            memcpy(slot->place.view, corner->view, sizeof(slot->place.view));
            memset(slot->step, 0, sizeof(slot->step));
            return slot;
        }
        if (CornerMatch_SameCorner(slot, corner)) {
            return slot;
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
static void CornerMatch_Going(const CornerSlot *slot, float going[3]) {
    u32 i;

    for (i = 0; i < 3; i++) {
        going[i] = slot->place.world[i] + slot->step[i];
    }
}

/*
 * Whether `corner` is new, though a corner of the frame before is the
 * nearest it to where that was going, at `distance` squared: further than
 * NEW_DISTANCE, nothing goes on from where it was going, such as a shot
 * just fired, or its flash, near where the shot before it died. Taken as
 * that one, it flew in from there between the game's frames, the further
 * the more the camera turned. A corner the port gave what it is is found
 * however far it moved.
 */
static s32 CornerMatch_IsNew(const PreciseVertex *corner, float distance) {
    return !corner->unique && distance > NEW_DISTANCE * NEW_DISTANCE;
}

/*
 * The corner of the frame before from the same vertex, near enough to be
 * the same, or however far for the only one there is, whose place going on
 * as it was going is nearest, unless this corner is new. As it was going
 * tells a shot from the burst where the shot before it ended, still beside
 * it.
 */
static const CornerSlot *CornerMatch_Before(const PreciseVertex *corner, u32 hash) {
    const CornerSlot *nearest = NULL;
    float nearest_distance = INFINITY;
    const CornerSlot *slot;
    float going[3];
    float distance;
    u32 probe;

    for (probe = 0; probe < MOST_PROBES; probe++) {
        slot = CornerMatch_Slot(gFrameBefore, hash, probe);
        if (slot->frame != gFrameBefore->frame) {
            break;
        }
        if (!CornerMatch_SameVertex(slot, corner)
            || (!corner->unique
                && CornerMatch_SquaredDistance(slot->place.world, corner->world) > MOST_MOVEMENT * MOST_MOVEMENT)) {
            continue;
        }
        CornerMatch_Going(slot, going);
        distance = CornerMatch_SquaredDistance(going, corner->world);
        if (distance <= nearest_distance) {
            nearest = slot;
            nearest_distance = distance;
        }
    }
    if (nearest != NULL && CornerMatch_IsNew(corner, nearest_distance)) {
        return NULL;
    }
    return nearest;
}

/* The frame drawn is the frame before from now on. */
static void CornerMatch_NextFrame(void) {
    CornerTable *drawn = gThisFrame;

    gThisFrame = gFrameBefore;
    gFrameBefore = drawn;
    gThisFrame->frame = drawn->frame + 1;
    gThisFrame->count = 0;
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
    const CornerSlot *before = CornerMatch_Before(corner, hash);
    CornerSlot *kept = CornerMatch_Keep(corner, hash);
    u32 i;

    if (kept != NULL && before != NULL) {
        for (i = 0; i < 3; i++) {
            kept->step[i] = corner->world[i] - before->place.world[i];
        }
    }
    gDrawn = TRUE;
    gThisFrame->count++;
    gThisFrame->found += before != NULL;
    return before != NULL ? &before->place : NULL;
}

#ifdef DEVELOPMENT
u32 CornerMatch_FoundPercent(void) {
    return gFrameBefore->count == 0 ? 0 : gFrameBefore->found * PERCENT / gFrameBefore->count;
}
#endif
