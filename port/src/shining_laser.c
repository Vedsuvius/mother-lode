#include "shining_laser.h"

#include <SDL3/SDL.h>
#include <stddef.h>
#include <string.h>

#include "bridge.h"
#include "effects.h"
#include "gte.h"
#include "interpolation.h"
#include "memory.h"
#include "native.h"
#include "precision.h"
#include "primitive.h"
#include "projection_order.h"
#include "scratchpad.h"
#include "screen_motion.h"

/* The overlay's routines that draw the beam, the muzzle and an impact, and how they start (Native_RegisterInOverlay). */
#define DRAW_BEAM 0x8010B110
#define DRAW_MUZZLE 0x8010A8B8
#define DRAW_IMPACT 0x8010BC1C

static const OverlayCode gDrawBeamStart = {16, 0x0BA8D319};
static const OverlayCode gDrawMuzzleStart = {16, 0x6AE919D6};
static const OverlayCode gDrawImpactStart = {16, 0x78765160};

/*
 * The beam is a tube of sections, end to end, with pulses of light round
 * it: every PULSE_SPACING sections, a flared ring that moves one section
 * along each frame. Sections and pulses are each BEAM_SIDES quads round,
 * and turn by 1 of TURN_FRAMES parts of a side each frame.
 */
#define BEAM_SIDES 8
#define TURN_FRAMES 8
#define PULSE_SPACING 4

/*
 * How the game projects a section's or a pulse's points, in order: the near
 * and far point of the edge its first quad starts at, which is the last
 * side's, then those of each side's.
 */
#define POINTS_PER_EDGE 2
#define POINTS_PER_RING (POINTS_PER_EDGE * (1 + BEAM_SIDES))

/* A bit of what a beam's point is known by: it is a pulse's, not a section's. */
#define PULSE_POINT 2

/* The muzzle's spikes, the first shaded quads its routine draws: 4, each from the middle out to a tip. */
#define SPIKES 4
#define SPIKE_CORNERS 4
/* Each spike's points are projected as the near side of its foot, its tip, the middle, then the foot's far side. */
#define SPIKE_MIDDLE 2

/* The beam's part the game's code reads here. */
typedef struct {
    u16 reach; /* how many sections it goes looking for something to hit: it is drawn with one more at most */
    u8 unk2[4];
    u16 section_count;
} LaserBeam;

/*
 * An impact: the glow the game leaves where the beam hits, a new one each
 * frame it hits something, which stays there as it shrinks away.
 */
typedef struct {
    u8 unk0[0xA];
    u8 stage; /* IMPACT_NEW until it is first drawn */
    u8 unkB[0x11];
    u8 frames_left; /* to be drawn in, counted down as it is drawn */
} LaserImpact;

SDL_COMPILE_TIME_ASSERT(laser_impact_frames_left, offsetof(LaserImpact, frames_left) == 0x1C);

#define IMPACT_NEW 0

/* An impact is drawn as two glows about its place, entries of the effects' (effects.c). */
#define IMPACT_GLOWS 2
/* More than the 7 frames an impact is drawn in, a new one a frame. */
#define IMPACTS_MOST 16

/* An impact drawn this frame: its glows' places on the screen, each with its record. */
typedef struct {
    u32 *places[IMPACT_GLOWS];
    s32 is_new;
    u32 frames_left;
} DrawnImpact;

/* What an impact's place is known by, in source[0], with DRAW_IMPACT for its address. */
typedef enum {
    IMPACT_IN_TRAIL, /* source[1] is how many impacts of the frame are newer */
    IMPACT_ON_BEAM,  /* source[1] is how many sections the beam that made it has */
} ImpactPlace;

/* The points of the first section that tell which way the beam goes, by their order: its near end is a single point. */
#define BEAM_START 0
#define FIRST_SECTION_END 1
#define FIRST_SECTION_END_OPPOSITE (FIRST_SECTION_END + BEAM_SIDES / 2 * POINTS_PER_EDGE)

/* The beam being drawn, how many points of it have been projected, and those of its first section and its last. */
static const LaserBeam *gBeam;
static u32 gBeamPoints;
static PreciseVertex gFirstSection[POINTS_PER_RING];
static PreciseVertex gLastSection[POINTS_PER_RING];
/* The middle of the beam's far end, and whether the beam was drawn this frame, with a place in the world. */
static PreciseVertex gBeamEnd;
static s32 gBeamEndKnown;
/* The impacts drawn this frame. */
static DrawnImpact gImpacts[IMPACTS_MOST];
static u32 gImpactCount;

/* Moves a place along the beam by `sections`, as the same kind of place of the first section's points has it. */
static void ShiningLaser_MoveAlong(float place[3], const float start[3], const float end[3],
                                   const float end_opposite[3], s32 sections) {
    u32 i;

    for (i = 0; i < 3; i++) {
        place[i] += ((end[i] + end_opposite[i]) / 2 - start[i]) * sections;
    }
}

/* Whether the beam's first section has its place in the world, which tells the way the beam goes. */
static s32 ShiningLaser_KnowsWay(void) {
    return gFirstSection[BEAM_START].in_world && gFirstSection[FIRST_SECTION_END].in_world
        && gFirstSection[FIRST_SECTION_END_OPPOSITE].in_world;
}

/*
 * Keeps where a point of the beam would be now `sections` further along it,
 * for the point of the next frame known as it is to be found at.
 */
static void ShiningLaser_KeepAlong(PreciseVertex point, s32 sections) {
    const PreciseVertex *start = &gFirstSection[BEAM_START];
    const PreciseVertex *end = &gFirstSection[FIRST_SECTION_END];
    const PreciseVertex *opposite = &gFirstSection[FIRST_SECTION_END_OPPOSITE];

    ShiningLaser_MoveAlong(point.world, start->world, end->world, opposite->world, sections);
    ShiningLaser_MoveAlong(point.view, start->view, end->view, opposite->view, sections);
    Interpolation_NoteProjected(&point);
}

/* The section a pulse is on next: the one after, or the first of the PULSE_SPACING it goes along, where it starts over. */
static s32 ShiningLaser_NextPulseSection(u32 section) {
    return section % PULSE_SPACING == PULSE_SPACING - 1 ? section + 1 - PULSE_SPACING : section + 1;
}

/*
 * Keeps where a pulse's point, now on `section`, would be on the section
 * the pulse on section `pulse` is on next, for the next frame's to be found
 * at.
 *
 * So between frames a pulse stays on its section of the beam, rather than
 * going on to the next. Going straight there as the beam swings round, it
 * left the beam, and the hole in its middle showed beside it as a notch.
 */
static void ShiningLaser_KeepNextPulse(const PreciseVertex *point, u32 section, u32 pulse) {
    PreciseVertex next = *point;

    next.source[0] = ShiningLaser_NextPulseSection(pulse);
    ShiningLaser_KeepAlong(next, next.source[0] - (s32)section);
}

/*
 * Keeps a pulse's point for the next frame's, and, for the beam's last
 * pulse, the same point of those there would be past it, for the next
 * frame's beam, should it be longer. The furthest pulse that can be drawn
 * then may be one starting over, from as many as PULSE_SPACING - 1 sections
 * past the beam's reach.
 */
static void ShiningLaser_KeepNextPulses(const PreciseVertex *point, u32 section) {
    u32 past;

    ShiningLaser_KeepNextPulse(point, section, section);
    if (section + PULSE_SPACING < gBeam->section_count) {
        return;
    }
    for (past = section + PULSE_SPACING; past < gBeam->reach + PULSE_SPACING; past += PULSE_SPACING) {
        ShiningLaser_KeepNextPulse(point, section, past);
    }
}

/*
 * Says what a point of the beam is: which section it is on, whether it is
 * that section's or a pulse's there, which edge, and which end of it.
 *
 * Every TURN_FRAMES frames the turn starts over, a side back, which looks
 * the same: the edge that was the first is then the second. So edges are
 * counted back by a side each time, to go on turning the one way.
 */
static void ShiningLaser_NameBeamPoint(PreciseVertex *vertex) {
    u32 section = gBeamPoints / POINTS_PER_RING;
    u32 place = gBeamPoints % POINTS_PER_RING;
    /* The edge come to first is the last side's. */
    u32 side = (place / POINTS_PER_EDGE + BEAM_SIDES - 1) % BEAM_SIDES;
    s32 of_pulse = section >= gBeam->section_count;

    gBeamPoints++;
    if (of_pulse) {
        section = (section - gBeam->section_count) * PULSE_SPACING + gFrameCount % PULSE_SPACING;
    }
    vertex->source_address = Memory_GameAddress(gBeam);
    vertex->source[0] = section;
    vertex->source[1] = (side - gFrameCount / TURN_FRAMES) % BEAM_SIDES;
    vertex->source[2] = place % POINTS_PER_EDGE + (of_pulse ? PULSE_POINT : 0);
    vertex->unique = TRUE;
    if (of_pulse) {
        if (ShiningLaser_KnowsWay()) {
            ShiningLaser_KeepNextPulses(vertex, section);
        }
        return;
    }
    if (section == 0) {
        gFirstSection[place] = *vertex;
    }
    gLastSection[place] = *vertex;
}

/* The middle of the beam's far end: halfway between two points across it from each other. */
static void ShiningLaser_FindEnd(void) {
    const PreciseVertex *end = &gLastSection[FIRST_SECTION_END];
    const PreciseVertex *opposite = &gLastSection[FIRST_SECTION_END_OPPOSITE];
    u32 i;

    gBeamEnd = *end;
    for (i = 0; i < 3; i++) {
        gBeamEnd.world[i] = (end->world[i] + opposite->world[i]) / 2;
        gBeamEnd.view[i] = (end->view[i] + opposite->view[i]) / 2;
    }
    gBeamEnd.source_address = DRAW_IMPACT;
    gBeamEnd.source[0] = IMPACT_ON_BEAM;
    gBeamEnd.source[1] = gBeam->section_count;
    gBeamEnd.source[2] = 0;
}

/*
 * Keeps where the beam's end would be now with each count of sections it
 * can have, for an impact of the next frame's beam to be found at.
 */
static void ShiningLaser_KeepEnds(void) {
    s32 sections;

    for (sections = 1; sections <= gBeam->reach + 1; sections++) {
        PreciseVertex end = gBeamEnd;

        end.source[1] = sections;
        ShiningLaser_KeepAlong(end, sections - gBeam->section_count);
    }
}

/*
 * Keeps where the sections past the beam's end would be now, for those of
 * the next frame's beam, should it be longer, to be found at. Not found,
 * they stood still between frames while the rest of the beam swung.
 */
static void ShiningLaser_KeepSectionsPastEnd(void) {
    s32 section;
    u32 place;

    for (section = gBeam->section_count; section <= gBeam->reach; section++) {
        for (place = 0; place < POINTS_PER_RING; place++) {
            PreciseVertex point = gLastSection[place];

            point.source[0] = section;
            ShiningLaser_KeepAlong(point, section - (gBeam->section_count - 1));
        }
    }
}

static void ShiningLaser_DrawBeam(uintptr_t object, const LaserBeam *beam) {
    (void)object;
    gBeam = beam;
    gBeamPoints = 0;
    Gte_WatchProjections(ShiningLaser_NameBeamPoint);
    Bridge_CallReplaced(DRAW_BEAM);
    Gte_WatchProjections(NULL);
    gBeamEndKnown = beam->section_count > 0 && ShiningLaser_KnowsWay() && gLastSection[FIRST_SECTION_END].in_world
                 && gLastSection[FIRST_SECTION_END_OPPOSITE].in_world;
    if (gBeamEndKnown) {
        ShiningLaser_FindEnd();
        ShiningLaser_KeepEnds();
        ShiningLaser_KeepSectionsPastEnd();
    }
}

/* Runs an impact's routine, which adds its glows to the effects' entries if it is in view, and notes them. */
static void ShiningLaser_DrawImpact(LaserImpact *impact) {
    GlowEntry *glows = (GlowEntry *)gPacketBuffer;
    DrawnImpact *drawn;
    s32 is_new = impact->stage == IMPACT_NEW;
    u32 i;

    Bridge_CallReplaced(DRAW_IMPACT);
    if ((GlowEntry *)gPacketBuffer != glows + IMPACT_GLOWS || gImpactCount == IMPACTS_MOST) {
        return;
    }
    drawn = &gImpacts[gImpactCount++];
    drawn->is_new = is_new;
    drawn->frames_left = impact->frames_left;
    for (i = 0; i < IMPACT_GLOWS; i++) {
        drawn->places[i] = &glows[i].place_xy;
    }
}

/* How many of the frame's impacts are newer than one: its place in the trail they leave as the beam swings. */
static u32 ShiningLaser_TrailPlace(const DrawnImpact *impact) {
    u32 newer = 0;
    u32 i;

    for (i = 0; i < gImpactCount; i++) {
        newer += gImpacts[i].frames_left > impact->frames_left;
    }
    return newer;
}

/*
 * Says what an impact's place is. A new one moves as the beam's end does.
 * It is kept by its place in the trail as well, for the next frame's.
 */
static void ShiningLaser_NameImpact(const DrawnImpact *impact) {
    const PreciseVertex *record = Precision_InMemory(impact->places[0]);
    PreciseVertex named;
    u32 i;

    if (record == NULL || !record->in_world) {
        return;
    }
    named = *record;
    named.source_address = DRAW_IMPACT;
    named.source[0] = IMPACT_IN_TRAIL;
    named.source[1] = ShiningLaser_TrailPlace(impact);
    named.source[2] = 0;
    named.unique = TRUE;
    if (impact->is_new && gBeamEndKnown) {
        Interpolation_NoteProjected(&named);
        memcpy(named.source, gBeamEnd.source, sizeof(named.source));
        memcpy(named.world, gBeamEnd.world, sizeof(named.world));
        memcpy(named.view, gBeamEnd.view, sizeof(named.view));
    }
    for (i = 0; i < IMPACT_GLOWS; i++) {
        Precision_SetInMemory(impact->places[i], &named);
    }
}

void ShiningLaser_NameImpacts(void) {
    u32 i;

    for (i = 0; i < gImpactCount; i++) {
        ShiningLaser_NameImpact(&gImpacts[i]);
    }
    gImpactCount = 0;
    gBeamEndKnown = FALSE;
}

/*
 * Runs the muzzle's routine, its points known by their order
 * (projection_order.h), as the streaks that close in on it while it
 * charges are. The spikes it draws first point in new directions each
 * frame, at random, so no corner of one was anywhere in the frame before:
 * they are kept about their middle, to move as it does and keep their
 * shape.
 */
static void ShiningLaser_DrawMuzzle(uintptr_t object, const void *muzzle) {
    const u32 *primitive = gNextPrimitive;
    const PreciseVertex *points;
    u32 point_count;
    u32 middle;
    u32 spike = 0;
    u32 corner;

    (void)object;
    ProjectionOrder_Call(DRAW_MUZZLE, Memory_GameAddress(muzzle));
    points = ProjectionOrder_Points(&point_count);
    if (point_count <= SPIKE_MIDDLE) {
        return;
    }
    middle = ScreenMotion_KeepPoint(&points[SPIKE_MIDDLE]);
    if (middle == 0) {
        return;
    }
    for (; spike < SPIKES && primitive < (const u32 *)gNextPrimitive; primitive += 1 + (*primitive >> TAG_LENGTH_SHIFT)) {
        const ShadedQuad *quad = (const ShadedQuad *)primitive;

        if (*primitive >> TAG_LENGTH_SHIFT != SHADED_QUAD_WORDS - 1) {
            continue;
        }
        for (corner = 0; corner < SPIKE_CORNERS; corner++) {
            ScreenMotion_KeepAbout(&quad->corners[corner].point, middle, 0, 0);
        }
        spike++;
    }
}

void ShiningLaser_Init(void) {
    Native_RegisterInOverlay(DRAW_BEAM, NATIVE_FUNCTION(ShiningLaser_DrawBeam), gDrawBeamStart);
    Native_RegisterInOverlay(DRAW_MUZZLE, NATIVE_FUNCTION(ShiningLaser_DrawMuzzle), gDrawMuzzleStart);
    Native_RegisterInOverlay(DRAW_IMPACT, NATIVE_FUNCTION(ShiningLaser_DrawImpact), gDrawImpactStart);
}
