#include "hud.h"

#include "bridge.h"
#include "display.h"
#include "gauges.h"
#include "memory.h"
#include "native.h"
#include "part_motion.h"
#include "scratchpad.h"

/*
 * The game overlay's func_800BB390, which draws the HUD, and how it starts,
 * by which the overlay is known to be there.
 */
#define DRAW_HUD 0x800BB390
static const OverlayCode gDrawHudCode = {3, 0x544A6BD8};

/* The game overlay's gauges, D_800E0BD8, and the functions that draw each kind of them, D_800DC3F0. */
#define GAUGES        0x800E0BD8
#define GAUGE_DRAWERS 0x800DC3F0

/* D_80078EB8: what draws the area's part of the HUD, or NULL. */
#define AREA_DRAWER 0x80078EB8

/* Unk800E0BD8.unk0: the gauge is drawn, while its unk4 is set too. */
#define GAUGE_DRAWN 0x02

#define DISPLAY_BUFFERS 2
/* Each gauge, by its place among them, and the area's part after them. */
#define HUD_PARTS_MAX (UNK800E0BD8_COUNT + 1)
#define AREA_PART UNK800E0BD8_COUNT

/* A part of the HUD: the primitives it took, from `start` up to `end`, and the side it is kept at. */
typedef struct {
    u32 start;
    u32 end;
    HudSide side;
} HudPart;

static HudPart gParts[DISPLAY_BUFFERS][HUD_PARTS_MAX];
static u32 gPartCounts[DISPLAY_BUFFERS];
/* Each part as this frame drew it and as the one before did. */
static PartHistory gHistories[HUD_PARTS_MAX];

/* Where the next primitive is built, as the game's address. */
static u32 Hud_NextPrimitive(void) {
    return Memory_GameAddress(gNextPrimitive);
}

/* A part of the HUD starts being drawn into the frame being built. */
static HudPart *Hud_StartPart(HudSide side) {
    HudPart *part = &gParts[gBufferIndex][gPartCounts[gBufferIndex]++];

    part->start = Hud_NextPrimitive();
    part->side = side;
    return part;
}

/*
 * The `index`th part of the HUD is drawn, by `drawer`: if the frame before
 * drew it the same way, each of its places is kept with where it was then
 * (screen_motion.h), so that frames drawn between the game's move what
 * moved part of the way, as when a gauge slides in or out or its bar grows
 * or shrinks, or the town's minimap slides or scrolls.
 */
static void Hud_FinishPart(HudPart *part, u32 index, u32 drawer) {
    part->end = Hud_NextPrimitive();
    PartMotion_Follow(&gHistories[index], drawer, part->start, part->end);
}

/* The game's function for a gauge, which it calls with the gauge: follows what it draws. */
static void Hud_DrawGauge(Unk800E0BD8 *gauge) {
    u32 drawer = Native_CalledAddress();
    HudPart *part = Hud_StartPart(gauge->unkC < SCREEN_WIDTH / 2 ? HUD_LEFT : HUD_RIGHT);

    Bridge_CallReplaced(drawer);
    Hud_FinishPart(part, gauge - (Unk800E0BD8 *)Memory_HostAddress(GAUGES), drawer);
}

/* The game's function for the area's part of the HUD: follows what it draws. */
static void Hud_DrawArea(void) {
    u32 drawer = Native_CalledAddress();
    HudPart *part = Hud_StartPart(HUD_EITHER);

    Bridge_CallReplaced(drawer);
    Hud_FinishPart(part, AREA_PART, drawer);
}

/*
 * Has the functions that will draw this frame's gauges, and the area's
 * part, run through `gauge_function` and `area_function`, or as they are
 * with NULL: the same address holds other code in other overlays.
 */
static void Hud_FollowDrawers(NativeFunction gauge_function, NativeFunction area_function) {
    const Unk800E0BD8 *gauges = Memory_HostAddress(GAUGES);
    const u32 *gauge_drawers = Memory_HostAddress(GAUGE_DRAWERS);
    u32 area_drawer = *(const u32 *)Memory_HostAddress(AREA_DRAWER);
    u32 i;

    for (i = 0; i < UNK800E0BD8_COUNT; i++) {
        if ((gauges[i].unk0 & GAUGE_DRAWN) && gauges[i].unk4 != 0) {
            Native_Register(gauge_drawers[gauges[i].unk1], gauge_function);
        }
    }
    if (area_drawer != 0) {
        Native_Register(area_drawer, area_function);
    }
}

/* Runs the game's func_800BB390, which draws each gauge and then the area's part, following each. */
static void Hud_Draw(void) {
    gPartCounts[gBufferIndex] = 0;
    Hud_FollowDrawers(NATIVE_FUNCTION(Hud_DrawGauge), NATIVE_FUNCTION(Hud_DrawArea));
    Bridge_CallReplaced(DRAW_HUD);
    Hud_FollowDrawers(NULL, NULL);
}

void Hud_Init(void) {
    Native_RegisterInOverlay(DRAW_HUD, NATIVE_FUNCTION(Hud_Draw), gDrawHudCode);
}

HudSide Hud_SideOf(s32 buffer, u32 address) {
    u32 i;

    for (i = 0; i < gPartCounts[buffer]; i++) {
        if (address >= gParts[buffer][i].start && address < gParts[buffer][i].end) {
            return gParts[buffer][i].side;
        }
    }
    return HUD_NONE;
}

void Hud_Forget(s32 buffer) {
    gPartCounts[buffer] = 0;
}
