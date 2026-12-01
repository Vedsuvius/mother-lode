#include "pickups.h"

#include <SDL3/SDL.h>
#include <string.h>

#include "bridge.h"
#include "gte.h"
#include "memory.h"
#include "native.h"
#include "object.h"
#include "packet_areas.h"
#include "scratchpad.h"
#include "settings.h"
#include "symbols.h"

/* func_800390C0, which points D_1F80006C at the start of the list of pickups to draw, at the field's start. */
#define START_LIST 0x800390C0

/* func_8003A2D0, which draws each pickup in the list as a gem, then points D_1F80006C at its start again. */
#define DRAW_PICKUPS 0x8003A2D0

/* D_8009C2F8: the game's list, which func_8003A2D0 draws from, with room for one entry a gObjects60 object. */
#define GAME_LIST 0x8009C2F8

/* An entry of the list: five words, what a pickup writes of itself to be drawn. */
#define ENTRY_SIZE 20

/*
 * func_800D16C8, in GAME.BIN, which writes a pickup's entry, each frame it
 * is shown; and how it starts, by which GAME.BIN is known to be in.
 */
#define WRITE_ENTRY 0x800D16C8
static const OverlayCode gWriteEntryCode = {7, 0xAD70E705};

/* D_8006B3F8: the handlers of gObjects60's common types, by type. */
#define COMMON_HANDLERS 0x8006B3F8

/* func_800B9CE4, in GAME.BIN: what Object_SetPoolStates has others forget an object with, before destroying it. */
#define FORGET_OBJECT 0x800B9CE4

/* Object_SetPoolStates's and Object_ChangeArea's bits for gObjects60's three categories of object. */
#define POOLS_60_CATEGORY_0 0x20
#define POOLS_60_CATEGORY_1 0x40
#define POOLS_60_CATEGORY_2 0x80
#define POOLS_60 (POOLS_60_CATEGORY_0 | POOLS_60_CATEGORY_1 | POOLS_60_CATEGORY_2)

/* Object_SetPoolStates's change that destroys the objects, rather than changing their states. */
#define STATES_DESTROY 0x80

/* The one category Object_ChangeArea leaves alone, when it is given all three of gObjects60's. */
#define CATEGORY_LEFT_IN_PLACE 3

/*
 * A pickup's common type, and the groups func_80039EA4 makes pickups in,
 * the first byte of its unkC: refractor crystals, whose gem goes by the
 * second byte, and two of refills, whose gems are the life and the energy
 * refill's (func_800D0F68), which being which isn't known.
 */
#define PICKUP_TYPE 0
#define GROUP_CRYSTALS 0
#define GROUP_LAST_REFILLS 2

/* A pickup's first state, which sets it up, and its last, in which it flies to Mega Man and is picked up. */
#define STATE_SETTING_UP 0
#define STATE_PICKED_UP 3

/*
 * How many of the game's frames a pickup lies there, as its setting up has
 * it, and for how many of the last it blinks. A gem's spin is the low byte
 * of its count of frames left, so a count kept from running out goes on
 * by whole lifetimes, leaving the byte as it was.
 */
#define GAME_LIFETIME 0x100
#define BLINKING_FRAMES 0x40

/* Ten times as many as gObjects60 has room for. */
#define PICKUPS_KEPT 640

/* An entry for each pickup there can be at once: one for each object of gObjects60, and each kept. */
#define ENTRIES_MOST (OBJECTS60_COUNT + PICKUPS_KEPT)

/* Room for the packets func_8003A2D0 builds for a gem: at most 464 bytes were measured, for gems up close. */
#define GEM_PACKET_BYTES 0x200

#define OBJECT60_SIZE 0xCC
#define IN_USE_BITS 32

/* A pickup: an object of gObjects60 of common type PICKUP_TYPE, as far as the port reads it. */
typedef struct {
    Object object;
    u8 unk64[0x64];
    s16 frames_left; /* while it lies there, counted down; for the last 64 it blinks, and at 0 it is gone */
    u8 unkCA[0x2];
} Pickup;

SDL_COMPILE_TIME_ASSERT(pickup_size, sizeof(Pickup) == OBJECT60_SIZE);

/* func_800B13B4, in GAME.BIN: a guess, how high the ground is under an object. */
#define GROUND_HEIGHT 0x800B13B4
typedef s32 (*GroundHeight)(const Pickup *pickup);

/* D_80087DB0, the frame's list of shadows (scratchpad.h), with room for 64. */
#define SHADOW_ENTRIES 0x80087DB0
#define SHADOW_ENTRIES_MOST 64

/*
 * A drop's shadow's size, and the number func_8003B264 is given with it,
 * picked by eye; the game's objects have 0x30 and 0x160 for Mega Man, and
 * 0x50 to 0x68 and 0x100 or 0x180 for others (D_800DCED4). The number's
 * bits from SHADOW_SCALE_SHIFT on go in the top bits of the entry's angle.
 */
#define DROP_SHADOW_SIZE 0x18
#define DROP_SHADOW_SCALE 0x100
#define SHADOW_SCALE_SHIFT 5
#define SHADOW_SCALE_BITS 12
#define ANGLE_MASK 0xFFF

typedef void (*PickupFunction)(Pickup *pickup);
typedef void (*SetState)(ObjectHeader *header, u32 changes);
typedef void (*Shift)(Object *object, s16 *offset);

/* The store, in the port's memory, and which of its places hold a pickup. */
static Pickup *gKept;
static s32 gKeptInUse[PICKUPS_KEPT];

/*
 * The list pickups are drawn from, in the port's memory, where D_1F80006C
 * points instead of the game's, and the PS1 address of the pickup each
 * entry is for.
 */
static u8 *gEntries;
static u32 gEntryOwners[ENTRIES_MOST];

/* The PS1 address of the pickup whose gem the game's function is drawing, while it does. */
static u32 gDrawingOwner;

/* Where the gems' packets are built. */
static PacketAreas gGemPackets;

/* The game's functions this wraps. */
static u32 gUpdateSecondPassAddress;
static u32 gReleaseAddress;
static u32 gClearPoolsAddress;
static u32 gSetPoolStatesAddress;
static u32 gChangeAreaAddress;

/* The game's own, that this calls. */
static PickupFunction gRelease;
static SetState gSetState;
static Shift gShift;
static PickupFunction gForget;

static Pickup *gObjects60;
static const u32 *gObjectsInUse60;
static const Unk80087DB0 *gShadowEntries;

static s32 Pickups_IsKept(const Pickup *pickup) {
    return pickup >= gKept && pickup < gKept + PICKUPS_KEPT;
}

static void Pickups_Free(Pickup *pickup) {
    pickup->object.header.flags = 0;
    gKeptInUse[pickup - gKept] = FALSE;
}

/* How long a pickup of PICKUP_TYPE lasts: crystals_last says for refractor crystals, refills_last for refills. */
static DropsLast Pickups_HowLong(const Pickup *pickup) {
    return pickup->object.header.unkC.bytes[0] == GROUP_CRYSTALS ? gSettings.crystals_last : gSettings.refills_last;
}

/* How many of the game's frames more than the game has a pickup lie there, DROPS_LAST_ROOM's aside. */
static s16 Pickups_ExtraFrames(const Pickup *pickup) {
    switch (Pickups_HowLong(pickup)) {
    case DROPS_LAST_DOUBLE:
        return GAME_LIFETIME;
    case DROPS_LAST_TRIPLE:
        return 2 * GAME_LIFETIME;
    default:
        return 0;
    }
}

/* Runs each pickup kept that updates, as gObjects60's second pass runs its objects, by its type's handler. */
static void Pickups_UpdateKept(void) {
    const u32 *handlers = Memory_HostAddress(COMMON_HANDLERS);
    void *GAME_POINTER after_pool = gCurrentObject60;
    u32 i;

    for (i = 0; i < PICKUPS_KEPT; i++) {
        Pickup *pickup = &gKept[i];

        if (!gKeptInUse[i] || !(pickup->object.header.flags & pickup->object.header.state & OBJECT_UPDATES)) {
            continue;
        }
        if (Pickups_HowLong(pickup) == DROPS_LAST_ROOM && pickup->frames_left <= BLINKING_FRAMES + 1) {
            pickup->frames_left += GAME_LIFETIME;
        }
        gCurrentObject60 = pickup;
        ((PickupFunction)(uintptr_t)handlers[pickup->object.header.type])(pickup);
    }
    gCurrentObject60 = after_pool;
}

/* Whether an object of gObjects60 or the store is a refractor crystal or a refill that has been set up and lies there. */
static s32 Pickups_LiesThere(const Pickup *object) {
    const ObjectHeader *header = &object->object.header;
    u8 state = header->unk8.bytes[0];

    return header->flags != 0 && !(header->kind & OBJECT_AREA_HANDLERS) && header->type == PICKUP_TYPE
        && header->unkC.bytes[0] <= GROUP_LAST_REFILLS && state != STATE_SETTING_UP && state != STATE_PICKED_UP;
}

/* Whether a pickup of gObjects60 lies there, and is to last longer than the game has it. */
static s32 Pickups_LastsLonger(const Pickup *object) {
    return Pickups_LiesThere(object) && Pickups_HowLong(object) != DROPS_LAST_NORMAL;
}

/* Moves a pickup of gObjects60 into the store, if there is room, to last as long as its setting says. */
static void Pickups_Keep(Pickup *pickup) {
    u32 i;

    for (i = 0; i < PICKUPS_KEPT; i++) {
        if (!gKeptInUse[i]) {
            gKept[i] = *pickup;
            gKept[i].frames_left += Pickups_ExtraFrames(pickup);
            gKeptInUse[i] = TRUE;
            gRelease(pickup);
            return;
        }
    }
}

/* Whether an object of gObjects60 is in use: gObjectsInUse60 has a bit for each, from the top bit of its first word. */
static s32 Pickups_InUse(u32 index) {
    return (gObjectsInUse60[index / IN_USE_BITS] >> (IN_USE_BITS - 1 - index % IN_USE_BITS)) & 1;
}

static void Pickups_KeepLonger(void) {
    u32 i;

    for (i = 0; i < OBJECTS60_COUNT; i++) {
        if (Pickups_InUse(i) && Pickups_LastsLonger(&gObjects60[i])) {
            Pickups_Keep(&gObjects60[i]);
        }
    }
}

/*
 * Adds a shadow under a pickup to the frame's list, as func_8003B264 adds
 * an object's, if the list has room: on the ground under it, or at its
 * feet if that is lower.
 */
static void Pickups_AddShadow(const Pickup *pickup) {
    Unk80087DB0 *entry = D_1F800070;
    s32 feet;
    s32 ground;

    if (entry >= gShadowEntries + SHADOW_ENTRIES_MOST) {
        return;
    }
    feet = FIXED_WHOLE(pickup->object.position.y);
    ground = MAX(((GroundHeight)(uintptr_t)GROUND_HEIGHT)(pickup), feet);
    entry->unk0 = DROP_SHADOW_SIZE;
    entry->unk2 = ground - feet;
    entry->x = FIXED_WHOLE(pickup->object.position.x);
    entry->unk6 = ground;
    entry->z = FIXED_WHOLE(pickup->object.position.z);
    entry->unkA = (pickup->object.rotation.vy & ANGLE_MASK) | (DROP_SHADOW_SCALE >> SHADOW_SCALE_SHIFT)
                                                                   << SHADOW_SCALE_BITS;
    D_1F800070 = entry + 1;
}

void Pickups_AddShadows(void) {
    u32 i;

    if (!gSettings.drop_shadows) {
        return;
    }
    for (i = 0; i < OBJECTS60_COUNT; i++) {
        if (Pickups_InUse(i) && Pickups_LiesThere(&gObjects60[i])) {
            Pickups_AddShadow(&gObjects60[i]);
        }
    }
    for (i = 0; i < PICKUPS_KEPT; i++) {
        if (gKeptInUse[i] && Pickups_LiesThere(&gKept[i])) {
            Pickups_AddShadow(&gKept[i]);
        }
    }
}

/* Object_Update60Second: then the store's pickups are run as well, and those to last longer moved into it. */
static void Pickups_UpdateSecondPass(void) {
    Bridge_CallReplaced(gUpdateSecondPassAddress);
    Pickups_UpdateKept();
    Pickups_KeepLonger();
}

/* Object_Release60: a pickup kept is freed at once, as the store's places aren't gObjects60's. */
static void Pickups_Release(Pickup *object) {
    if (!Pickups_IsKept(object)) {
        Bridge_CallReplaced(gReleaseAddress);
        return;
    }
    Pickups_Free(object);
}

/* Object_ClearPools: the store is emptied with gObjects60. */
static void Pickups_ClearPools(void) {
    Bridge_CallReplaced(gClearPoolsAddress);
    memset(gKeptInUse, 0, sizeof(gKeptInUse));
}

/* Whether `pools` selects a pickup's category, as Object_SetPoolStates selects gObjects60's objects. */
static s32 Pickups_Selected(const Pickup *pickup, u32 pools) {
    u32 category = pickup->object.header.kind & OBJECT_CATEGORY;

    return ((pools & POOLS_60_CATEGORY_0) && category == 0) || ((pools & POOLS_60_CATEGORY_1) && category == 1)
        || ((pools & POOLS_60_CATEGORY_2) && category == 2);
}

/* Object_SetPoolStates: the store's pickups change, or are destroyed, as gObjects60's objects of their category. */
static void Pickups_SetPoolStates(u32 pools, u32 changes) {
    u32 i;

    Bridge_CallReplaced(gSetPoolStatesAddress);
    for (i = 0; i < PICKUPS_KEPT; i++) {
        if (!gKeptInUse[i] || !Pickups_Selected(&gKept[i], pools)) {
            continue;
        }
        if (changes & STATES_DESTROY) {
            gForget(&gKept[i]);
            Pickups_Free(&gKept[i]);
        } else {
            gSetState(&gKept[i].object.header, changes);
        }
    }
}

/*
 * Object_ChangeArea: the store's pickups are moved with the area, or freed,
 * as gObjects60's objects. The game's test of gObjects60's categories only
 * leaves out category 3, and only when all three categories are selected.
 */
static void Pickups_ChangeArea(u32 pools, s16 *offset) {
    u32 i;

    Bridge_CallReplaced(gChangeAreaAddress);
    if (!(pools & POOLS_60)) {
        return;
    }
    for (i = 0; i < PICKUPS_KEPT; i++) {
        Pickup *pickup = &gKept[i];

        if (!gKeptInUse[i]
            || ((pools & POOLS_60) == POOLS_60
                && (pickup->object.header.kind & OBJECT_CATEGORY) == CATEGORY_LEFT_IN_PLACE)) {
            continue;
        }
        if (!(pickup->object.header.state & OBJECT_KEEP)) {
            Pickups_Free(pickup);
        } else if (offset != NULL) {
            gShift(&pickup->object, offset);
        }
    }
}

/* func_800390C0: pickups write themselves to the port's list instead of the game's, which has room for 64. */
static void Pickups_StartList(void) {
    Bridge_CallReplaced(START_LIST);
    D_1F80006C = gEntries;
}

/* func_800D16C8: notes which pickup the entry it writes is for. */
static void Pickups_WriteEntry(Pickup *pickup) {
    gEntryOwners[(D_1F80006C - gEntries) / ENTRY_SIZE] = Memory_GameAddress(pickup);
    Bridge_CallReplaced(WRITE_ENTRY);
}

/*
 * The GTE projected a point of the gem being drawn. Every gem is drawn from
 * the same model's vertices, so its corners are known by its pickup as well
 * as by their vertices (corner_match.h); else, between the game's frames,
 * a corner could be taken for the same vertex of another gem near it, as
 * when gems burst out together, and its polygons drawn stretched across to
 * that one.
 */
static void Pickups_IdentifyCorner(PreciseVertex *vertex) {
    vertex->source_address = gDrawingOwner;
}

/*
 * func_8003A2D0: draws the pickups in the port's list, one at a time, by
 * copying each into the game's and having the game's function draw it,
 * with its packets built in the port's memory (packet_areas.h). With none
 * to draw, the game's function is still run, as it sets the GTE to the
 * camera, which what is drawn after may count on.
 */
static void Pickups_Draw(void) {
    u8 *game_list = Memory_HostAddress(GAME_LIST);
    u32 count = (u32)(D_1F80006C - gEntries) / ENTRY_SIZE;
    u32 i;

    PacketAreas_Enter(&gGemPackets);
    if (count == 0) {
        D_1F80006C = game_list;
        Bridge_CallReplaced(DRAW_PICKUPS);
    }
    Gte_WatchProjections(Pickups_IdentifyCorner);
    for (i = 0; i < count; i++) {
        memcpy(game_list, gEntries + i * ENTRY_SIZE, ENTRY_SIZE);
        D_1F80006C = game_list + ENTRY_SIZE;
        gDrawingOwner = gEntryOwners[i];
        Bridge_CallReplaced(DRAW_PICKUPS);
    }
    Gte_WatchProjections(NULL);
    PacketAreas_Leave(&gGemPackets);
    D_1F80006C = gEntries;
}

void Pickups_Init(void) {
    gKept = Memory_TakePortMemory(PICKUPS_KEPT * sizeof(Pickup));
    gEntries = Memory_TakePortMemory(ENTRIES_MOST * ENTRY_SIZE);
    PacketAreas_Take(&gGemPackets, "the pickups' gems", ENTRIES_MOST * GEM_PACKET_BYTES);
    gObjects60 = Memory_HostAddress(Symbols_AddressOf("gObjects60"));
    gObjectsInUse60 = Memory_HostAddress(Symbols_AddressOf("gObjectsInUse60"));
    gShadowEntries = Memory_HostAddress(SHADOW_ENTRIES);
    gUpdateSecondPassAddress = Symbols_AddressOf("Object_Update60Second");
    gReleaseAddress = Symbols_AddressOf("Object_Release60");
    gClearPoolsAddress = Symbols_AddressOf("Object_ClearPools");
    gSetPoolStatesAddress = Symbols_AddressOf("Object_SetPoolStates");
    gChangeAreaAddress = Symbols_AddressOf("Object_ChangeArea");
    gRelease = (PickupFunction)(uintptr_t)gReleaseAddress;
    gSetState = (SetState)(uintptr_t)Symbols_AddressOf("Object_SetState");
    gShift = (Shift)(uintptr_t)Symbols_AddressOf("Object_Shift");
    gForget = (PickupFunction)(uintptr_t)FORGET_OBJECT;
    Native_Register(gUpdateSecondPassAddress, NATIVE_FUNCTION(Pickups_UpdateSecondPass));
    Native_Register(gReleaseAddress, NATIVE_FUNCTION(Pickups_Release));
    Native_Register(gClearPoolsAddress, NATIVE_FUNCTION(Pickups_ClearPools));
    Native_Register(gSetPoolStatesAddress, NATIVE_FUNCTION(Pickups_SetPoolStates));
    Native_Register(gChangeAreaAddress, NATIVE_FUNCTION(Pickups_ChangeArea));
    Native_Register(START_LIST, NATIVE_FUNCTION(Pickups_StartList));
    Native_Register(DRAW_PICKUPS, NATIVE_FUNCTION(Pickups_Draw));
    Native_RegisterInOverlay(WRITE_ENTRY, NATIVE_FUNCTION(Pickups_WriteEntry), gWriteEntryCode);
}
