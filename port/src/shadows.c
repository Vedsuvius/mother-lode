#include "shadows.h"

#include "bridge.h"
#include "interpolation.h"
#include "memory.h"
#include "native.h"
#include "pickups.h"
#include "precision.h"
#include "scratchpad.h"

/* func_8003B4F8, which draws the shadows of the frame's entries. */
#define DRAW_SHADOWS 0x8003B4F8

/* D_80087DB0, the frame's entries for shadows, which D_1F800070 is the end of. */
#define SHADOW_ENTRIES 0x80087DB0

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

static const Unk80087DB0 *gEntries;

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

/*
 * Has each corner of a quad be found in the frame before as that corner of
 * a shadow of its size: one of another size, as an object of another kind
 * casts, is never taken for it. Each is kept as projected as what it is,
 * among this frame's corners, and as lying on the ground (see
 * PreciseVertex.on_surface).
 */
static void Shadows_Identify(const u32 *quad, const Unk80087DB0 *end) {
    const PreciseVertex *first = Precision_InMemory(Shadows_Point(quad, 0));
    const PreciseVertex *opposite = Precision_InMemory(Shadows_Point(quad, OPPOSITE_CORNER));
    const Unk80087DB0 *entry;
    const PreciseVertex *record;
    PreciseVertex identified;
    s16 middle[3];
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
    for (corner = 0; corner < CORNERS; corner++) {
        record = Precision_InMemory(Shadows_Point(quad, corner));
        if (record == NULL) {
            continue;
        }
        identified = *record;
        identified.source_address = DRAW_SHADOWS;
        identified.source[0] = corner;
        identified.source[1] = entry->unk0 & SIZE_MASK;
        identified.source[2] = 0;
        identified.on_surface = TRUE;
        Precision_SetInMemory(Shadows_Point(quad, corner), &identified);
        Interpolation_NoteProjected(&identified);
    }
}

/*
 * As func_8003B4F8, which empties the list of entries, with the drops'
 * shadows added to it first, then gives each corner of the quads it made
 * what it is.
 */
static void Shadows_Draw(void) {
    const Unk80087DB0 *end;
    const u32 *quad = gNextPrimitive;
    const u32 *quads_end;

    Pickups_AddShadows();
    end = D_1F800070;
    Bridge_CallReplaced(DRAW_SHADOWS);
    quads_end = gNextPrimitive;
    for (; quad < quads_end; quad += QUAD_WORDS) {
        Shadows_Identify(quad, end);
    }
}

void Shadows_Init(void) {
    gEntries = Memory_HostAddress(SHADOW_ENTRIES);
    Native_Register(DRAW_SHADOWS, NATIVE_FUNCTION(Shadows_Draw));
}
