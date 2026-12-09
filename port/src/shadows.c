#include "shadows.h"

#include <string.h>

#include "bridge.h"
#include "interpolation.h"
#include "memory.h"
#include "native.h"
#include "pickups.h"
#include "precision.h"
#include "scratchpad.h"

/* func_8003B4F8, which draws the shadows of the frame's entries. */
#define DRAW_SHADOWS 0x8003B4F8

/*
 * func_8003B264 and func_8003B3E0, which add an object's shadow to the
 * list, the second at a point of the object's: their first argument is the
 * object.
 */
#define ADD_SHADOW 0x8003B264
#define ADD_SHADOW_AT_POINT 0x8003B3E0

/* The bits of an entry's unk0 with its shadow's size. */
#define SIZE_MASK 0x7FFF

/*
 * Each shadow's packet is a textured quad: its tag and colour, then each
 * corner's point and texel, in the order the game works the corners out.
 * The last is the first's opposite: twice the shadow's middle less the
 * first.
 */
#define QUAD_WORDS 10
#define FIRST_POINT_WORD 2
#define WORDS_PER_CORNER 2
#define CORNERS 4
#define OPPOSITE_CORNER 3

/* A shadow whose caster is known, as a frame drew it. */
typedef struct KeptShadow {
    u32 caster;
    u32 number; /* which of its caster's shadows it is */
    /* Where the corner found as its first lay from its middle, across and along the ground, in the GTE's units. */
    s32 first_across;
    s32 first_along;
} KeptShadow;

typedef struct KeptShadows {
    u32 count;
    KeptShadow shadows[SHADOW_ENTRIES_MOST];
} KeptShadows;

/* The frame's entries for shadows, which D_1F800070 is the end of. */
static const Unk80087DB0 *gEntries;
/* The address of what cast each entry's shadow, or 0 for an entry something else added. */
static u32 gCasters[SHADOW_ENTRIES_MOST];
/* The shadows of this frame and of the frame before. */
static KeptShadows gKeptShadows[2];
static KeptShadows *gShadowsNow = &gKeptShadows[0];
static KeptShadows *gShadowsBefore = &gKeptShadows[1];

/* The word of a quad with a corner's point. */
static const u32 *Shadows_Point(const u32 *quad, u32 corner) {
    return &quad[FIRST_POINT_WORD + corner * WORDS_PER_CORNER];
}

/* The entry whose shadow has its middle at `middle`, as the GTE was given it, or NULL. */
static const Unk80087DB0 *Shadows_EntryAt(const s16 middle[3], const Unk80087DB0 *end) {
    const Unk80087DB0 *entry;

    for (entry = gEntries; entry < end; entry++) {
        if ((s16)(entry->x << D_1F8000B5) == middle[0] && (s16)(entry->unk6 << D_1F8000B5) == middle[1]
            && (s16)(entry->z << D_1F8000B5) == middle[2]) {
            return entry;
        }
    }
    return NULL;
}

/* How many entries before an entry in the list have its caster: which of the caster's shadows it is. */
static u32 Shadows_CountEarlierOfCaster(const Unk80087DB0 *entry) {
    u32 caster = gCasters[entry - gEntries];
    const u32 *earlier;
    u32 number = 0;

    for (earlier = gCasters; earlier < &gCasters[entry - gEntries]; earlier++) {
        number += *earlier == caster;
    }
    return number;
}

/* The shadow the frame before drew for a caster, by which of the caster's it is, or NULL. */
static const KeptShadow *Shadows_Before(u32 caster, u32 number) {
    const KeptShadow *before;

    for (before = gShadowsBefore->shadows; before < gShadowsBefore->shadows + gShadowsBefore->count; before++) {
        if (before->caster == caster && before->number == number) {
            return before;
        }
    }
    return NULL;
}

/*
 * Whether a caster's shadow lies half a turn round from the way its
 * corners are found: its first corner, `across` and `along` from its
 * middle, lies nearer where the opposite of the corner found as its first
 * lay in the frame before. A shadow looks the same turned half round, and
 * the game turns one so in a frame, as its caster turns to face the other
 * way; found corner for corner, it spun about its middle between the
 * game's frames. Each corner is found as its opposite instead, from then
 * on, and the shadow stays as it is. The shadow is kept for the next frame.
 */
static s32 Shadows_TurnedHalfRound(u32 caster, u32 number, s32 across, s32 along) {
    const KeptShadow *before = Shadows_Before(caster, number);
    KeptShadow *now = &gShadowsNow->shadows[gShadowsNow->count++];
    s32 turned = before != NULL && across * before->first_across + along * before->first_along < 0;

    now->caster = caster;
    now->number = number;
    now->first_across = turned ? -across : across;
    now->first_along = turned ? -along : along;
    return turned;
}

/*
 * Gives a corner of an entry's shadow what it is: which corner of which of
 * its caster's shadows, and the caster's address in two halves. One whose
 * caster isn't known is a corner of a shadow of its size, which no address
 * in the PS1's memory or the port's can be taken for: their top halves
 * aren't 0.
 */
static void Shadows_IdentifyCorner(PreciseVertex *vertex, const Unk80087DB0 *entry, u32 corner, s32 turned) {
    u32 caster = gCasters[entry - gEntries];

    vertex->source_address = DRAW_SHADOWS;
    if (caster == 0) {
        vertex->source[0] = corner;
        vertex->source[1] = entry->unk0 & SIZE_MASK;
        vertex->source[2] = 0;
        return;
    }
    vertex->source[0] = (turned ? OPPOSITE_CORNER - corner : corner) + CORNERS * Shadows_CountEarlierOfCaster(entry);
    vertex->source[1] = caster;
    vertex->source[2] = caster >> 16;
}

/*
 * Has each corner of a quad be found in the frame before as that corner of
 * its caster's shadow. Each is kept as projected as what it is, among this
 * frame's corners, and as lying on the ground (see
 * PreciseVertex.on_surface).
 */
static void Shadows_Identify(const u32 *quad, const Unk80087DB0 *end) {
    const PreciseVertex *first = Precision_InMemory(Shadows_Point(quad, 0));
    const PreciseVertex *opposite = Precision_InMemory(Shadows_Point(quad, OPPOSITE_CORNER));
    const Unk80087DB0 *entry;
    const PreciseVertex *record;
    PreciseVertex identified;
    s16 middle[3];
    s32 turned;
    u32 corner;
    u32 i;

    if (first == NULL || opposite == NULL) {
        return;
    }
    for (i = 0; i < 3; i++) {
        middle[i] = (first->source[i] + opposite->source[i]) / 2;
    }
    entry = Shadows_EntryAt(middle, end);
    if (entry == NULL) {
        return;
    }
    turned = gCasters[entry - gEntries] != 0
          && Shadows_TurnedHalfRound(gCasters[entry - gEntries], Shadows_CountEarlierOfCaster(entry),
                                     first->source[0] - middle[0], first->source[2] - middle[2]);
    for (corner = 0; corner < CORNERS; corner++) {
        record = Precision_InMemory(Shadows_Point(quad, corner));
        if (record == NULL) {
            continue;
        }
        identified = *record;
        Shadows_IdentifyCorner(&identified, entry, corner, turned);
        identified.on_surface = TRUE;
        Precision_SetInMemory(Shadows_Point(quad, corner), &identified);
        Interpolation_NoteProjected(&identified);
    }
}

/*
 * As func_8003B4F8, which empties the list of entries, with the drops'
 * shadows added to it first, then gives each corner of the quads it made
 * what it is. The next frame's entries have no casters until they are
 * added.
 */
static void Shadows_Draw(void) {
    KeptShadows *before = gShadowsNow;
    const Unk80087DB0 *end;
    const u32 *quad = gNextPrimitive;
    const u32 *quads_end;

    gShadowsNow = gShadowsBefore;
    gShadowsBefore = before;
    gShadowsNow->count = 0;
    Pickups_AddShadows();
    end = D_1F800070;
    Bridge_CallReplaced(DRAW_SHADOWS);
    quads_end = gNextPrimitive;
    for (; quad < quads_end; quad += QUAD_WORDS) {
        Shadows_Identify(quad, end);
    }
    memset(gCasters, 0, sizeof(gCasters));
}

void Shadows_NoteCaster(const void *caster) {
    const Unk80087DB0 *entry = D_1F800070;

    if (entry < gEntries + SHADOW_ENTRIES_MOST) {
        gCasters[entry - gEntries] = Memory_GameAddress(caster);
    }
}

/* As func_8003B264 or func_8003B3E0: the entry it adds is the object's. */
static void Shadows_Add(const void *object) {
    u32 address = Native_CalledAddress();

    Shadows_NoteCaster(object);
    Bridge_CallReplaced(address);
}

void Shadows_Init(void) {
    gEntries = Memory_HostAddress(SHADOW_ENTRIES);
    Native_Register(DRAW_SHADOWS, NATIVE_FUNCTION(Shadows_Draw));
    Native_Register(ADD_SHADOW, NATIVE_FUNCTION(Shadows_Add));
    Native_Register(ADD_SHADOW_AT_POINT, NATIVE_FUNCTION(Shadows_Add));
}
