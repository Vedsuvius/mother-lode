#include "target_switch.h"

#include <math.h>

#include "bridge.h"
#include "camera.h"
#include "memory.h"
#include "native.h"
#include "symbols.h"

/* The game's func_8004356C(count, mask), which picks the target from the first `count` colliders. */
#define PICK_TARGET 0x8004356C

/* How far to a side the stick is nudged, and how near the middle it comes back before another nudge counts. */
#define NUDGE_PUSHED 0.6f
#define NUDGE_AT_REST 0.3f

/* An entry of the game's gColliders, as its Collider. */
typedef struct {
    s16 x;
    s16 y;
    s16 z;
    u16 shape;
    u32 unk8;
    u32 owner;
    s16 unk10;
    s16 unk12;
} Collider;

#define COLLIDER_CAPSULE 0x3000         /* in the shape: this entry and the next are the ends of one collider */
#define COLLIDER_NO_TARGET 0x00080000   /* in the owner: func_8004356C never picks it */
#define COLLIDER_GROUP_SHIFT 21         /* in the owner, under the mask the game passes: which group it is in */
#define COLLIDER_ID_SHIFT 24            /* in the owner: the owning object's id */
/* In gColliderGroupPairs, for a group: it can be locked on to. */
#define GROUP_IS_TARGET 0x40

/* The farthest from the player, squared and across the ground, that func_8004356C picks a target on screen. */
#define RANGE_SQUARED 0x0A8FFFFF

/* In the player's object: the id of the object locked on to, 0 for none; a pointer to it; and where it is. */
#define PLAYER_TARGET_ID 0xCC
#define PLAYER_TARGET 0x174
#define PLAYER_TARGET_PLACE 0x164
/* The whole part of the player's place across the ground, which is in 65536ths. */
#define PLAYER_X 0x12
#define PLAYER_Z 0x1A

/* A target to switch to is no more than this far round from the one locked on to, as the camera sees them. */
#define SIDE_MOST (M_PI / 2)

static u8 *gGamePlayer;
static const Camera *gGameCamera;
static const Collider *gGameColliders;
static const u8 *gGameGroupPairs;

/* The side a nudge not yet acted on asks for, -1 for left or 1 for right, or 0. */
static s32 gNudge;
static s32 gStickAtRest = TRUE;

void TargetSwitch_NoteStick(float right) {
    if (fabsf(right) < NUDGE_AT_REST) {
        gStickAtRest = TRUE;
    } else if (gStickAtRest && fabsf(right) > NUDGE_PUSHED) {
        gStickAtRest = FALSE;
        gNudge = right > 0.0f ? 1 : -1;
    }
}

/* How far round to the right of the camera's looking straight along z a place is, in radians. */
static double TargetSwitch_Bearing(double x, double z) {
    return atan2(x - gGameCamera->position.vx, z - gGameCamera->position.vz);
}

/* An angle's difference from another, from -pi to pi. */
static double TargetSwitch_Difference(double angle, double from) {
    return remainder(angle - from, 2 * M_PI);
}

static s32 TargetSwitch_InRange(double x, double z) {
    double across = x - *(s16 *)(gGamePlayer + PLAYER_X);
    double along = z - *(s16 *)(gGamePlayer + PLAYER_Z);

    return across * across + along * along <= RANGE_SQUARED;
}

/*
 * Moves the lock to the target nearest the one locked on to, on the side
 * asked for, among the colliders the game would pick from: of a group that
 * can be locked on to, within range, and another object's.
 */
static void TargetSwitch_Switch(u32 count, u32 group_mask, s32 side) {
    const s16 *place = (const s16 *)(gGamePlayer + PLAYER_TARGET_PLACE);
    u8 locked_id = gGamePlayer[PLAYER_TARGET_ID];
    double locked_bearing = TargetSwitch_Bearing(place[0], place[2]);
    double nearest = SIDE_MOST;
    u8 picked_id = locked_id;
    u32 i;

    for (i = 0; i < count; i++) {
        const Collider *collider = &gGameColliders[i];
        double x = collider->x;
        double z = collider->z;
        double round;
        u8 id = collider->owner >> COLLIDER_ID_SHIFT;

        if (collider->shape & COLLIDER_CAPSULE) {
            i++;
            x = (x + collider[1].x) / 2;
            z = (z + collider[1].z) / 2;
        }
        if (id == locked_id || (collider->owner & COLLIDER_NO_TARGET)
            || !(gGameGroupPairs[(collider->owner & group_mask) >> COLLIDER_GROUP_SHIFT] & GROUP_IS_TARGET)
            || !TargetSwitch_InRange(x, z)) {
            continue;
        }
        round = TargetSwitch_Difference(TargetSwitch_Bearing(x, z), locked_bearing) * side;
        if (round > 0.0 && round < nearest) {
            nearest = round;
            picked_id = id;
        }
    }
    gGamePlayer[PLAYER_TARGET_ID] = picked_id;
}

static s32 TargetSwitch_LockedOn(void) {
    return gGamePlayer[PLAYER_TARGET_ID] != 0 && *(u32 *)(gGamePlayer + PLAYER_TARGET) != 0;
}

/* The game's func_8004356C: a nudge switches the target first, and one made while not locked on is dropped. */
static void TargetSwitch_PickTarget(u32 count, u32 group_mask) {
    if (gNudge != 0 && TargetSwitch_LockedOn()) {
        TargetSwitch_Switch(count, group_mask, gNudge);
    }
    gNudge = 0;
    Bridge_CallReplaced(PICK_TARGET);
}

void TargetSwitch_Init(void) {
    gGamePlayer = Memory_HostAddress(Symbols_AddressOf("gPlayer"));
    gGameCamera = Memory_HostAddress(Symbols_AddressOf("gCamera"));
    gGameColliders = Memory_HostAddress(Symbols_AddressOf("gColliders"));
    gGameGroupPairs = Memory_HostAddress(Symbols_AddressOf("gColliderGroupPairs"));
    Native_Register(PICK_TARGET, NATIVE_FUNCTION(TargetSwitch_PickTarget));
}
