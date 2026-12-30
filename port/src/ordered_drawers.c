#include "ordered_drawers.h"

#include "memory.h"
#include "native.h"
#include "projection_order.h"

/* The most overlays one routine is in. */
#define DRAWER_PLACES_MAX 16

/* Which of a routine's arguments is the effect it draws. */
typedef enum {
    DRAWS_FIRST_ARGUMENT,
    DRAWS_SECOND_ARGUMENT,
} DrawnArgument;

/*
 * One of the routines: how it starts (Native_RegisterInOverlay), which
 * argument is its effect, and where it is in each overlay that has it,
 * with no place after the last.
 */
typedef struct {
    OverlayCode start;
    DrawnArgument drawn;
    u32 places[DRAWER_PLACES_MAX];
} OrderedDrawer;

/*
 * What each draws is read from its code: only the burst of 16 spikes that
 * 16 overlays share and the Blade Arm's trail have been seen drawing.
 */
static const OrderedDrawer gOrderedDrawers[] = {
    /* A fan of lines that droop: the game's own module. */
    {{16, 0x92F1F88D}, DRAWS_FIRST_ARGUMENT, {0x800D5668}},
    /* A burst of 16 rays about a point: the game's own module. */
    {{16, 0xCC510889}, DRAWS_FIRST_ARGUMENT, {0x800D8418}},
    /* Three tilted rings of 16 quads: PL00R02. */
    {{16, 0xD7C94FEE}, DRAWS_SECOND_ARGUMENT, {0x8010B8CC}},
    /* A burst of 8 rays about a point: PL00R03. */
    {{16, 0x1E98FA40}, DRAWS_FIRST_ARGUMENT, {0x8010AB94}},
    /* A cone of 8 bands of 16 quads: PL00R07. */
    {{16, 0x3D6216AB}, DRAWS_FIRST_ARGUMENT, {0x8010A438}},
    /*
     * The trail behind the Blade Arm's blade: PL00R0A. It is drawn through the blade's last 8 places,
     * newest first, so a point is known by how far back along the trail it is, not by where in the
     * world it was: between frames the whole trail sweeps on to its next shape.
     */
    {{16, 0xC664DA06}, DRAWS_SECOND_ARGUMENT, {0x8010A7B0}},
    /* A sphere of 8 bands of 16 quads about Mega Man: PL00R09. */
    {{16, 0xBD8B6A3B}, DRAWS_SECOND_ARGUMENT, {0x8010A1DC}},
    /* A dome of 2 bands of 16 quads, growing: PL00R09. */
    {{16, 0xEBA1FFE7}, DRAWS_SECOND_ARGUMENT, {0x8010B448}},
    /* A four-sided bolt with a glow: PL00R0C. */
    {{16, 0xBB1EE1D8}, DRAWS_FIRST_ARGUMENT, {0x8010AD0C}},
    /* A spike with two tips: PL00R0F. */
    {{16, 0xD7EF2424}, DRAWS_FIRST_ARGUMENT, {0x8010A878}},
    /* A disc of 16 triangles, one size on the screen: 4 overlays from ST02T. */
    {{16, 0xEF04788D}, DRAWS_FIRST_ARGUMENT, {0x800EEC58, 0x800F0A5C, 0x800F22B0, 0x800F4814}},
    /* A burst of 16 spikes about a point: 16 overlays from ST03T. */
    {{16, 0x1F33D318}, DRAWS_FIRST_ARGUMENT, {
         0x800EED5C, 0x800EF1E8, 0x800F00F4, 0x800F1734, 0x800F1A14, 0x800F3EC8, 0x800F3F9C, 0x800F5ED0,
         0x800F734C, 0x800F7AA4, 0x800F8534, 0x800F8DA8, 0x800FA19C, 0x800FA3CC, 0x800FB4B8, 0x800FD310,
     }},
    /* A pillar of 8 rings of 16 quads: 7 overlays from ST0FT. */
    {{16, 0xE254CDA7}, DRAWS_FIRST_ARGUMENT, {
         0x800EC8D0, 0x800EFE64, 0x800F28D0, 0x800F38A8, 0x800F5EAC, 0x800F8E98, 0x800F94DC,
     }},
    /* A streak between two points: ST12T and ST13T. */
    {{14, 0xCFF96381}, DRAWS_FIRST_ARGUMENT, {0x800FF254, 0x801012D4}},
    /* A piece of a four-sided tube: ST14T and ST43T. */
    {{16, 0x63A842D6}, DRAWS_FIRST_ARGUMENT, {0x800ECBD0, 0x800FB7BC}},
    /* A burst of 16 spikes about a point: ST1802T. */
    {{16, 0x9DCF4C43}, DRAWS_FIRST_ARGUMENT, {0x800F7344}},
    /* A burst of 8 spikes about a point: ST1802T. */
    {{16, 0x1D3CB0FC}, DRAWS_FIRST_ARGUMENT, {0x800F8B70}},
    /* A wall of rows of quads that wavers: ST3BT. */
    {{16, 0xD1187C55}, DRAWS_FIRST_ARGUMENT, {0x800F3EFC}},
    /* A quad that tumbles as it falls: ST3BT. */
    {{16, 0x46003EED}, DRAWS_FIRST_ARGUMENT, {0x800F7AA4}},
    /* A burst of 8 spikes about a point: ST4BT. */
    {{16, 0xE785E9A2}, DRAWS_FIRST_ARGUMENT, {0x800F3400}},
    /* A fan of lines out of a point: ST4CT. */
    {{16, 0x92F1F88D}, DRAWS_FIRST_ARGUMENT, {0x800EF280}},
    /* A band of 32 pieces round a point, growing: ST52T. */
    {{16, 0x2A276243}, DRAWS_FIRST_ARGUMENT, {0x800EBE0C}},
    /* A burst of 32 spikes about a point: ST5CT. */
    {{16, 0x4334C256}, DRAWS_SECOND_ARGUMENT, {0x800EE348}},
};
#define ORDERED_DRAWERS (sizeof(gOrderedDrawers) / sizeof(gOrderedDrawers[0]))

static u32 OrderedDrawers_DrawFirstArgument(const void *effect) {
    return ProjectionOrder_Call(Native_CalledAddress(), Memory_GameAddress(effect));
}

static u32 OrderedDrawers_DrawSecondArgument(uintptr_t first_argument, const void *effect) {
    (void)first_argument;
    return ProjectionOrder_Call(Native_CalledAddress(), Memory_GameAddress(effect));
}

static void OrderedDrawers_Register(const OrderedDrawer *drawer) {
    NativeFunction draw = drawer->drawn == DRAWS_FIRST_ARGUMENT ? NATIVE_FUNCTION(OrderedDrawers_DrawFirstArgument)
                                                                : NATIVE_FUNCTION(OrderedDrawers_DrawSecondArgument);
    u32 place;

    for (place = 0; place < DRAWER_PLACES_MAX && drawer->places[place] != 0; place++) {
        Native_RegisterInOverlay(drawer->places[place], draw, drawer->start);
    }
}

void OrderedDrawers_Init(void) {
    u32 drawer;

    for (drawer = 0; drawer < ORDERED_DRAWERS; drawer++) {
        OrderedDrawers_Register(&gOrderedDrawers[drawer]);
    }
}
