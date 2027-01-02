#include "effects.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include "bridge.h"
#include "geometry.h"
#include "gte.h"
#include "memory.h"
#include "native.h"
#include "point_tracks.h"
#include "precision.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "shining_laser.h"
#include "turned_quad.h"

/* func_800390E8, which draws the effects' entries. */
#define DRAW_EFFECTS 0x800390E8

/* func_80039DB8, which it calls for each entry with a place in the world: non-zero if it isn't to be drawn. */
#define SEE_ENTRY 0x80039DB8

/*
 * func_8003BC68, which draws the lock-on reticle about what Mega Man locks
 * on to: it adds glows to the effects' entries, and draws its triangles.
 */
#define DRAW_RETICLE 0x8003BC68
#define RETICLE_TRIANGLES 4

/* One of the reticle's triangles, as the game builds it: the draw mode for its blend, then a shaded quad. */
typedef struct {
    u32 mode[TEXTURE_PAGE_WORDS];
    ShadedQuad quad;
} ReticleTriangle;

/* Where each display buffer's packets are built, the effects' entries first. */
#define PACKET_BUFFERS 0x801F2800
#define PACKET_BUFFER_SIZE 0x6000

/* How many words a glow's entry and a ring's take; a sprite's is a textured quad. */
#define GLOW_ENTRY_WORDS 6
#define RING_ENTRY_WORDS 8

/* The most entries a packet buffer can hold, all of the smallest kind. */
#define ENTRIES_MOST (PACKET_BUFFER_SIZE / (GLOW_ENTRY_WORDS * sizeof(u32)))

/*
 * An entry's kind is the top byte of its second word, but for the low two
 * bits: a sprite's is the command of the textured quad it becomes. A glow
 * is about a place in the world if its byte is KIND_GLOW exactly, and about
 * a point on the screen otherwise.
 */
#define KIND_MASK 0xFC
#define KIND_SPRITE 0x2C
#define KIND_GLOW 0xF0
#define KIND_GLOW_ON_SCREEN 0xF4
#define KIND_RING 0xF8

/* A glow's spokes' numbers are kept SPOKE_BIAS more than they are. */
#define SPOKE_BIAS 0x10

/* A drawn glow's second word becomes this command, which sets its blend. */
#define GLOW_DRAWN_COMMAND (PRIMITIVE_TEXTURE_PAGE >> 24)

/*
 * The game projects a sprite's or a glow's three points together, after
 * seeing the entry: the third is its middle. A ring's points are projected
 * a pair at a time, a spoke's inner point and then its outer.
 */
#define MIDDLE_PROJECTION 2
#define RING_PROJECTIONS_PER_SPOKE 2

/*
 * The glows kept from a frame for the next to find each in, and the most
 * corners kept of each: a quad's for each spoke all round. How far a glow's
 * middle can move on the screen in a frame, in pixels, and still be the
 * same glow: a guess, as the lock-on reticle's middle, which comes from
 * near the camera along the way it looks, moves a pixel or so.
 */
#define GLOW_FRAMES_KEPT 2
#define GLOWS_KEPT 128
#define GLOW_CORNERS_KEPT (COARSE_ANGLES * 4)
#define GLOW_MOST_STEP 64

/*
 * How much farther, in pixels, the glow at a glow's place in the order
 * among the frame before's can have been going from it than the nearest,
 * and still be taken for it (Effects_UnplacedGlowBefore). A guess: more
 * than a boss's eyes, a few pixels apart, can move in a frame where how
 * they were moving isn't known yet, as they start to; less than enemies'
 * eyes and their shots lie apart.
 */
#define GLOW_ORDER_SLACK 16

/* A ring's entry, as far as the port reads it. */
typedef struct {
    u8 unk0[0x10];
    u32 place_z;  /* with how many places its spokes' step is shifted left, in the third byte */
    u8 unk14[6];
    u16 clut;
    u8 unk1C[4];
} RingEntry;

SDL_COMPILE_TIME_ASSERT(glow_entry_size, sizeof(GlowEntry) == GLOW_ENTRY_WORDS * sizeof(u32));
SDL_COMPILE_TIME_ASSERT(ring_entry_size, sizeof(RingEntry) == RING_ENTRY_WORDS * sizeof(u32));
SDL_COMPILE_TIME_ASSERT(shaded_quad_size, sizeof(ShadedQuad) == SHADED_QUAD_WORDS * sizeof(u32));

/* What a glow is but for its size and its turn, which can change from one frame to the next. */
typedef struct {
    u8 kind;
    u8 first_spoke;
    u8 last_spoke;
    u8 step_shift;
    s8 squash;
    u8 outer_larger; /* its outer radius is larger than its inner */
} GlowShape;

/* What the port says a glow's middle is, where no other of its frame is the same (PreciseVertex.unique). */
typedef struct {
    s32 known;
    u32 source_address;
    s16 source[3];
} GlowName;

/* A glow drawn in a frame of the game's, kept for the next. */
typedef struct {
    GlowShape shape;
    GlowName name;
    s32 middle_x; /* its middle on the screen */
    s32 middle_y;
    u32 corner_count;
    s16 corners[GLOW_CORNERS_KEPT][2]; /* each across and down from its middle on the screen, in the order drawn */
    s32 found;                         /* a glow of the next frame was found to be it */
    s32 placed;                        /* its middle is a point the GTE projected, with its record */
    /*
     * One placed on the screen without a record: how far its middle moved
     * since the glow of the frame before it was found to be, or 0.
     */
    s32 step_x;
    s32 step_y;
} KeptGlow;

/* The glows a frame of the game's drew. */
typedef struct {
    u16 frame;
    u32 count;
    KeptGlow glows[GLOWS_KEPT];
} KeptGlows;

/* An entry as it was before the game drew it, which writes over a glow's, and what was seen of it as it did. */
typedef struct {
    u8 *entry;
    u8 kind;       /* its whole byte */
    u8 first_spoke; /* a glow's */
    u8 last_spoke;
    s8 squash;
    s32 has_middle; /* the GTE projected its middle */
    PreciseVertex middle;
    u32 track_place; /* its middle's place among the frame's tracked points, if it has one in the world */
} ListedEntry;

/* This frame's glows and the frame before's, by the lowest bit of the frame's count. */
static KeptGlows gKeptGlows[GLOW_FRAMES_KEPT];
/* The entries being drawn, in order; none outside the game's drawing of them. */
static ListedEntry gEntries[ENTRIES_MOST];
static u32 gEntryCount;
/* The next entry the game will see, and the one whose points the GTE is projecting, with how many it has. */
static u32 gNextSeen;
static ListedEntry *gProjecting;
static u32 gProjections;

static s16 Effects_X(u32 point) {
    return (s16)point;
}

static s16 Effects_Y(u32 point) {
    return (s16)(point >> 16);
}

/* An entry's kind: the top byte of its second word. */
static u32 Effects_Kind(const u8 *entry) {
    return ((const u32 *)entry)[1] >> 24;
}

/* How many bytes an entry takes, by its kind; 0 for no kind, which ends the entries. */
static u32 Effects_EntrySize(u32 kind) {
    switch (kind & KIND_MASK) {
    case KIND_SPRITE:
        return sizeof(TurnedQuad);
    case KIND_GLOW:
    case KIND_GLOW_ON_SCREEN:
        return sizeof(GlowEntry);
    case KIND_RING:
        return sizeof(RingEntry);
    }
    return 0;
}

/* Notes this frame's entries, as the game will go through them, before it draws them. */
static void Effects_ListEntries(void) {
    u8 *entry = Memory_HostAddress(PACKET_BUFFERS + gBufferIndex * PACKET_BUFFER_SIZE);

    gEntryCount = 0;
    gNextSeen = 0;
    gProjecting = NULL;
    while (entry < (u8 *)gPacketBuffer && gEntryCount < ENTRIES_MOST) {
        u32 size = Effects_EntrySize(Effects_Kind(entry));
        ListedEntry *listed = &gEntries[gEntryCount];

        if (size == 0) {
            return;
        }
        listed->entry = entry;
        listed->kind = Effects_Kind(entry);
        listed->first_spoke = ((const GlowEntry *)entry)->first_spoke;
        listed->last_spoke = ((const GlowEntry *)entry)->last_spoke;
        listed->squash = ((const GlowEntry *)entry)->squash;
        listed->has_middle = FALSE;
        gEntryCount++;
        entry += size;
    }
}

/* Gives a position the GTE projected what it is, as its look and role among the effect's points. */
static void Effects_Identify(PreciseVertex *vertex, u32 kind, u32 look, u32 role) {
    vertex->source_address = DRAW_EFFECTS;
    vertex->source[0] = kind;
    vertex->source[1] = look;
    vertex->source[2] = role;
}

/*
 * A ring's point. Points are known by their spokes' numbers counted from
 * the ring's first, not by their angles: a ring that turns as it is drawn,
 * as each band of light about the Abandoned Mine's pedestal does, starts a
 * spoke further round each frame, its spokes two apart, so no angle of one
 * frame was one of the frame before's, and none of its points were found.
 */
static void Effects_IdentifyRingPoint(PreciseVertex *vertex, const RingEntry *ring, u32 projection) {
    u32 step = 1 << ((ring->place_z >> 16) & 0xFF);
    u32 number = (projection / RING_PROJECTIONS_PER_SPOKE) % (COARSE_ANGLES / step);
    u32 outer = projection % RING_PROJECTIONS_PER_SPOKE;

    Effects_Identify(vertex, KIND_RING, ring->clut, outer ? COARSE_ANGLES + number : number);
}

/*
 * The GTE projected a point of the entry being drawn. The game works an
 * effect's points out afresh each frame, so each is found in the frame
 * before (corner_match.h) by what it is instead: its kind, its look and
 * which point of it it is. A sprite's or a glow's middle is one of many of
 * its look, told apart once the frame's are all known
 * (Effects_TrackMiddles).
 */
static void Effects_WatchProjection(PreciseVertex *vertex) {
    ListedEntry *listed = gProjecting;
    u32 projection = gProjections++;

    if ((listed->kind & KIND_MASK) == KIND_RING) {
        Effects_IdentifyRingPoint(vertex, (const RingEntry *)listed->entry, projection);
    } else if (projection == MIDDLE_PROJECTION) {
        if (listed->kind == KIND_GLOW) {
            Effects_Identify(vertex, KIND_GLOW, 0, 0);
        } else {
            Effects_Identify(vertex, KIND_SPRITE, ((const TurnedQuad *)listed->entry)->corners[0].texel >> 16, 0);
        }
        listed->middle = *vertex;
        listed->has_middle = TRUE;
    }
}

/* Whether the lock-on reticle was drawn in the frame the game last drew. */
static s32 gReticleShown;

/* The next listed entry with a place in the world, which is what the game sees; NULL with none left. */
static ListedEntry *Effects_NextSeen(void) {
    while (gNextSeen < gEntryCount) {
        ListedEntry *listed = &gEntries[gNextSeen++];

        if (listed->kind == KIND_GLOW || (listed->kind & KIND_MASK) == KIND_SPRITE
            || (listed->kind & KIND_MASK) == KIND_RING) {
            return listed;
        }
    }
    return NULL;
}

/* Runs the game's function that sees an entry, then watches the points it projects if it is to be drawn. */
static u32 Effects_SeeEntry(void) {
    ListedEntry *listed = Effects_NextSeen();
    u32 hidden;

    Gte_WatchProjections(NULL);
    hidden = Bridge_CallReplaced(SEE_ENTRY);
    if (listed != NULL && hidden == 0) {
        gProjecting = listed;
        gProjections = 0;
        Gte_WatchProjections(Effects_WatchProjection);
    }
    return hidden;
}

/* This frame's glows are kept from now on, for the next frame to find them in. */
static void Effects_StartKeepingGlows(void) {
    KeptGlows *kept = &gKeptGlows[gFrameCount % GLOW_FRAMES_KEPT];

    kept->frame = gFrameCount;
    kept->count = 0;
}

/* A corner of a glow's quads, in the order drawn. */
static u32 *Effects_GlowCorner(ShadedQuad *quads, u32 corner) {
    return &quads[corner / 4].corners[corner % 4].point;
}

/* How far a glow's corners on the screen are from a kept glow's, in all: the sum of each one's squared distance. */
static s64 Effects_GlowDistance(const KeptGlow *glow, ShadedQuad *quads) {
    s64 distance = 0;
    s32 across;
    s32 down;
    u32 i;

    for (i = 0; i < glow->corner_count; i++) {
        across = glow->middle_x + glow->corners[i][0] - Effects_X(*Effects_GlowCorner(quads, i));
        down = glow->middle_y + glow->corners[i][1] - Effects_Y(*Effects_GlowCorner(quads, i));
        distance += across * across + down * down;
    }
    return distance;
}

/* Whether a kept glow has a shape and as many corners. */
static s32 Effects_SameGlowShape(const KeptGlow *glow, const GlowShape *shape, u32 corner_count) {
    return glow->corner_count == corner_count && memcmp(&glow->shape, shape, sizeof(*shape)) == 0;
}

static GlowName Effects_GlowName(const PreciseVertex *middle) {
    GlowName name = {middle->unique, middle->source_address, {middle->source[0], middle->source[1], middle->source[2]}};

    return name;
}

/* Whether a kept glow can be the one named so: a glow with a name is only ever found by it. */
static s32 Effects_SameGlowName(const GlowName *kept, const GlowName *name) {
    if (!kept->known && !name->known) {
        return TRUE;
    }
    return kept->known && name->known && kept->source_address == name->source_address
        && memcmp(kept->source, name->source, sizeof(kept->source)) == 0;
}

/*
 * The glow of the frame before of the same shape and name and as many corners,
 * whose middle was near enough a glow's middle on the screen now to be the
 * same glow, not found already, and whose corners were nearest; NULL if
 * there is none. A shot's ripple is glows of a shape about one middle, a
 * ring about a disc, so their middles alone can't tell them apart.
 */
static KeptGlow *Effects_GlowBefore(const GlowShape *shape, const GlowName *name, s32 middle_x, s32 middle_y,
                                    ShadedQuad *quads, u32 corner_count) {
    u16 frame = gFrameCount - 1;
    KeptGlows *kept = &gKeptGlows[frame % GLOW_FRAMES_KEPT];
    KeptGlow *nearest = NULL;
    s64 nearest_distance = 0;
    s64 distance;
    s32 middle_step;
    u32 i;

    if (kept->frame != frame) {
        return NULL;
    }
    for (i = 0; i < kept->count; i++) {
        KeptGlow *glow = &kept->glows[i];

        if (!glow->placed || glow->found || !Effects_SameGlowShape(glow, shape, corner_count)
            || !Effects_SameGlowName(&glow->name, name)) {
            continue;
        }
        middle_step = (glow->middle_x - middle_x) * (glow->middle_x - middle_x)
                    + (glow->middle_y - middle_y) * (glow->middle_y - middle_y);
        if (middle_step > GLOW_MOST_STEP * GLOW_MOST_STEP) {
            continue;
        }
        distance = Effects_GlowDistance(glow, quads);
        if (nearest == NULL || distance < nearest_distance) {
            nearest = glow;
            nearest_distance = distance;
        }
    }
    if (nearest != NULL) {
        nearest->found = TRUE;
    }
    return nearest;
}

/* How far a kept glow's middle was going from a middle now, in pixels: on from where it was, by as far as it last moved. */
static double Effects_DistanceFromGoing(const KeptGlow *glow, s32 middle_x, s32 middle_y) {
    s32 across = glow->middle_x + glow->step_x - middle_x;
    s32 down = glow->middle_y + glow->step_y - middle_y;

    return sqrt((double)across * across + (double)down * down);
}

/*
 * The glow of the frame before that a glow placed on the screen without a
 * projected point's record is: of its shape and as many corners, not found
 * already, and going nearest its middle now, within GLOW_MOST_STEP, as a
 * shot's corners are found (corner_match.h). Enemies' eyes and their shots,
 * alike, change places in the game's order from frame to frame, so a glow
 * found by its place in the order took another's and flew in from it. But
 * the game draws a boss's four eyes, alike and a few pixels apart, in the
 * same order each frame, which tells them apart where nearness can't: the
 * glow at the same place in the order among the frame before's, if it was
 * going nearly as near, within GLOW_ORDER_SLACK, is the one. NULL if none
 * is.
 */
static KeptGlow *Effects_UnplacedGlowBefore(const GlowShape *shape, u32 corner_count, s32 middle_x, s32 middle_y) {
    const KeptGlows *now = &gKeptGlows[gFrameCount % GLOW_FRAMES_KEPT];
    u16 frame = gFrameCount - 1;
    KeptGlows *kept = &gKeptGlows[frame % GLOW_FRAMES_KEPT];
    KeptGlow *glow;
    KeptGlow *nearest = NULL;
    KeptGlow *in_order = NULL;
    double nearest_distance = 0.0;
    double distance;
    u32 before_it = 0;
    u32 i;

    if (now->frame == gFrameCount) {
        for (i = 0; i < now->count; i++) {
            before_it += !now->glows[i].placed && Effects_SameGlowShape(&now->glows[i], shape, corner_count);
        }
    }
    if (kept->frame != frame) {
        return NULL;
    }
    for (i = 0; i < kept->count; i++) {
        glow = &kept->glows[i];
        if (glow->placed || !Effects_SameGlowShape(glow, shape, corner_count)) {
            continue;
        }
        if (before_it-- == 0) {
            in_order = glow;
        }
        distance = Effects_DistanceFromGoing(glow, middle_x, middle_y);
        if (!glow->found && (nearest == NULL || distance < nearest_distance)) {
            nearest = glow;
            nearest_distance = distance;
        }
    }
    if (nearest == NULL || nearest_distance > GLOW_MOST_STEP) {
        return NULL;
    }
    if (in_order != NULL && !in_order->found
        && Effects_DistanceFromGoing(in_order, middle_x, middle_y)
               <= MIN(nearest_distance + GLOW_ORDER_SLACK, GLOW_MOST_STEP)) {
        nearest = in_order;
    }
    nearest->found = TRUE;
    return nearest;
}

/* Keeps a glow drawn in this frame for the next, its corners still to fill in; NULL if there is no room. */
static KeptGlow *Effects_KeepGlow(const GlowShape *shape, u32 corner_count, s32 middle_x, s32 middle_y,
                                  s32 placed) {
    KeptGlows *kept = &gKeptGlows[gFrameCount % GLOW_FRAMES_KEPT];
    KeptGlow *glow;

    if (kept->count == GLOWS_KEPT || corner_count > GLOW_CORNERS_KEPT) {
        return NULL;
    }
    glow = &kept->glows[kept->count++];
    glow->shape = *shape;
    glow->middle_x = middle_x;
    glow->middle_y = middle_y;
    glow->corner_count = corner_count;
    glow->found = FALSE;
    glow->placed = placed;
    glow->step_x = 0;
    glow->step_y = 0;
    return glow;
}

/*
 * Keeps beside each corner of a glow placed on the screen without a
 * projected point's record where it was in the frame before, if the glow
 * was drawn then (Effects_UnplacedGlowBefore), so that it moves part of the
 * way between the game's frames, as what it is on does, rather than
 * standing still until the next. A boss's eyes are such glows: the game
 * places them from a projected point it changed. The glow is kept for the
 * next frame to find.
 */
static void Effects_KeepUnplacedGlowCorners(const GlowShape *shape, s32 middle_x, s32 middle_y, ShadedQuad *quads,
                                            u32 corner_count) {
    const KeptGlow *before = Effects_UnplacedGlowBefore(shape, corner_count, middle_x, middle_y);
    KeptGlow *now = Effects_KeepGlow(shape, corner_count, middle_x, middle_y, FALSE);
    u32 *word;
    u32 i;

    if (before != NULL && now != NULL) {
        now->step_x = middle_x - before->middle_x;
        now->step_y = middle_y - before->middle_y;
    }
    for (i = 0; i < corner_count; i++) {
        word = Effects_GlowCorner(quads, i);
        if (before != NULL) {
            ScreenMotion_Keep(word, before->middle_x + before->corners[i][0], before->middle_y + before->corners[i][1]);
        }
        if (now != NULL) {
            now->corners[i][0] = Effects_X(*word) - middle_x;
            now->corners[i][1] = Effects_Y(*word) - middle_y;
        }
    }
}

/*
 * Keeps beside each corner of a glow's quads the point it was placed about,
 * its middle, whose record is `middle`; and, if the glow is found in the
 * frame before, how its place about the middle changed since, as the glow
 * grew, shrank or turned. The glow is kept for the next frame to find. A
 * glow whose middle has no record, or no room for it, is followed on the
 * screen instead.
 */
static void Effects_KeepGlowCorners(const GlowShape *shape, const PreciseVertex *middle, s32 middle_x, s32 middle_y,
                                    ShadedQuad *quads, u32 quad_count) {
    u32 middle_kept = middle != NULL ? ScreenMotion_KeepPoint(middle) : 0;
    u32 corner_count = quad_count * 4;
    GlowName name;
    const KeptGlow *before;
    KeptGlow *now;
    u32 *word;
    s32 across;
    s32 down;
    u32 i;

    if (middle_kept == 0) {
        Effects_KeepUnplacedGlowCorners(shape, middle_x, middle_y, quads, corner_count);
        return;
    }
    name = Effects_GlowName(middle);
    before = Effects_GlowBefore(shape, &name, middle_x, middle_y, quads, corner_count);
    now = Effects_KeepGlow(shape, corner_count, middle_x, middle_y, TRUE);
    if (now != NULL) {
        now->name = name;
    }
    for (i = 0; i < corner_count; i++) {
        word = Effects_GlowCorner(quads, i);
        across = Effects_X(*word) - middle_x;
        down = Effects_Y(*word) - middle_y;
        if (before != NULL) {
            ScreenMotion_KeepAbout(word, middle_kept, before->corners[i][0] - across, before->corners[i][1] - down);
        } else {
            ScreenMotion_KeepAbout(word, middle_kept, 0, 0);
        }
        if (now != NULL) {
            now->corners[i][0] = across;
            now->corners[i][1] = down;
        }
    }
}

/*
 * A drawn sprite is a turned quad (turned_quad.h), as the core of a crystal
 * drop is: the two corners the game worked out on the screen are given
 * their exact places too. All four move between frames as its middle does,
 * the one point of a sprite known by what it is (Effects_WatchProjection).
 */
static void Effects_FollowSprite(const ListedEntry *listed) {
    TurnedQuad *sprite = (TurnedQuad *)listed->entry;
    PreciseVertex records[TURNED_QUAD_CORNERS];
    u32 middle_kept;
    u32 i;

    if (!listed->has_middle) {
        return;
    }
    if (TurnedQuad_Project(sprite, records)) {
        Precision_SetInMemory(&sprite->corners[FIRST_TURNED].point, &records[FIRST_TURNED]);
        Precision_SetInMemory(&sprite->corners[OPPOSITE_TURNED].point, &records[OPPOSITE_TURNED]);
    }
    middle_kept = ScreenMotion_KeepPoint(&listed->middle);
    for (i = 0; i < TURNED_QUAD_CORNERS; i++) {
        ScreenMotion_KeepAbout(&sprite->corners[i].point, middle_kept, 0, 0);
    }
}

/* Whether a glow's outer corners are further from its middle than its inner, by its first quad. */
static s32 Effects_OuterIsLarger(const ShadedQuad *quad, s32 middle_x, s32 middle_y) {
    s32 inner_x = Effects_X(quad->corners[0].point) - middle_x;
    s32 inner_y = Effects_Y(quad->corners[0].point) - middle_y;
    s32 outer_x = Effects_X(quad->corners[2].point) - middle_x;
    s32 outer_y = Effects_Y(quad->corners[2].point) - middle_y;

    return outer_x * outer_x + outer_y * outer_y > inner_x * inner_x + inner_y * inner_y;
}

/*
 * A drawn glow: the game made its entry the draw mode for its blend, which
 * leads to its quads, a quad between each spoke and the next. It is about
 * the middle the GTE projected or, on the screen, a point the GTE projected
 * if its place's word has a record.
 */
static void Effects_FollowGlow(const ListedEntry *listed) {
    GlowEntry *glow = (GlowEntry *)listed->entry;
    u32 step_shift = (glow->place_z >> 16) & 0xFF;
    u32 quad_count = ((listed->last_spoke - SPOKE_BIAS) >> step_shift) - ((listed->first_spoke - SPOKE_BIAS) >> step_shift);
    const PreciseVertex *middle = listed->kind == KIND_GLOW ? (listed->has_middle ? &listed->middle : NULL)
                                                            : Precision_InMemory(&glow->place_xy);
    u32 middle_word = listed->kind == KIND_GLOW ? listed->middle.word : glow->place_xy;
    s32 middle_x = Effects_X(middle_word);
    s32 middle_y = Effects_Y(middle_word);
    ShadedQuad *quads;
    GlowShape shape;

    if (glow->command >> 24 != GLOW_DRAWN_COMMAND || quad_count == 0 || (listed->kind == KIND_GLOW && middle == NULL)) {
        return;
    }
    quads = Memory_HostAddress(RAM_ADDRESS | (*(const u32 *)glow & PRIMITIVE_ADDRESS));
    shape.kind = listed->kind;
    shape.first_spoke = listed->first_spoke;
    shape.last_spoke = listed->last_spoke;
    shape.step_shift = step_shift;
    shape.squash = listed->squash;
    shape.outer_larger = Effects_OuterIsLarger(quads, middle_x, middle_y);
    Effects_KeepGlowCorners(&shape, middle, middle_x, middle_y, quads, quad_count);
}

/* What a middle looks like, which the one it is found as in the frame before shares: its kind and its look. */
static u32 Effects_MiddleLook(const PreciseVertex *middle) {
    return (u32)(u16)middle->source[0] << 16 | (u16)middle->source[1];
}

/*
 * Tells the frame's middles of a look apart: each is a point of the list
 * the game drew, followed from the frame before by its place in the list's
 * order (point_tracks.h), and known by its track's number from then on. By
 * its look alone, a puff of a cloud that moves along with an enemy was
 * taken for the puff nearest where it was, another one, and the cloud
 * jittered between the game's frames.
 */
static void Effects_TrackMiddles(void) {
    ListedEntry *listed;

    PointTracks_StartFrame(gFrameCount);
    for (listed = gEntries; listed < gEntries + gEntryCount; listed++) {
        if (listed->has_middle && listed->middle.in_world) {
            listed->track_place = PointTracks_Add(Effects_MiddleLook(&listed->middle), listed->middle.world);
        }
    }
    PointTracks_Find();
    for (listed = gEntries; listed < gEntries + gEntryCount; listed++) {
        if (listed->has_middle && listed->middle.in_world) {
            listed->middle.source[2] = PointTracks_Track(listed->track_place);
        }
    }
}

/*
 * Runs the game's func_800390E8, which turns the entries into packets,
 * watching what it projects, then keeps what frames drawn between the
 * game's need to move what it drew.
 */
static void Effects_DrawAll(void) {
    u32 i;

    ShiningLaser_NameImpacts();
    Effects_ListEntries();
    Effects_StartKeepingGlows();
    Bridge_CallReplaced(DRAW_EFFECTS);
    Gte_WatchProjections(NULL);
    Effects_TrackMiddles();
    for (i = 0; i < gEntryCount; i++) {
        if ((gEntries[i].kind & KIND_MASK) == KIND_SPRITE) {
            Effects_FollowSprite(&gEntries[i]);
        } else if ((gEntries[i].kind & KIND_MASK) != KIND_RING) {
            Effects_FollowGlow(&gEntries[i]);
        }
    }
    gEntryCount = 0;
}

/*
 * Gives a corner of the reticle's triangles that the GTE projected what it
 * is, its triangle and which corner, as no other corner of the frame is.
 */
static void Effects_IdentifyReticleCorner(u32 *word, u32 triangle, u32 corner) {
    const PreciseVertex *record = Precision_InMemory(word);
    PreciseVertex identified;

    if (record == NULL) {
        return;
    }
    identified = *record;
    identified.source_address = DRAW_RETICLE;
    identified.source[0] = triangle;
    identified.source[1] = corner;
    identified.source[2] = 0;
    identified.unique = TRUE;
    Precision_SetInMemory(word, &identified);
}

/*
 * Runs the game's func_8003BC68, the lock-on reticle, which adds glows to
 * the effects' entries and draws its triangles at the next primitive. The
 * triangles' corners are projected from points about the reticle worked
 * out afresh each frame, so each is given what it is, to be found in the
 * frame before (corner_match.h).
 */
static void Effects_DrawReticle(void) {
    ReticleTriangle *triangles = gNextPrimitive;
    u32 triangle;
    u32 corner;

    Bridge_CallReplaced(DRAW_RETICLE);
    gReticleShown = (ReticleTriangle *)gNextPrimitive == triangles + RETICLE_TRIANGLES;
    if (!gReticleShown) {
        return;
    }
    for (triangle = 0; triangle < RETICLE_TRIANGLES; triangle++) {
        for (corner = 0; corner < 4; corner++) {
            Effects_IdentifyReticleCorner(&triangles[triangle].quad.corners[corner].point, triangle, corner);
        }
    }
}

s32 Effects_ReticleShown(void) {
    return gReticleShown;
}

void Effects_Init(void) {
    Native_Register(DRAW_EFFECTS, NATIVE_FUNCTION(Effects_DrawAll));
    Native_Register(SEE_ENTRY, NATIVE_FUNCTION(Effects_SeeEntry));
    Native_Register(DRAW_RETICLE, NATIVE_FUNCTION(Effects_DrawReticle));
}
