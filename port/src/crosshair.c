#include "crosshair.h"

#include <math.h>
#include <stdint.h>

#include "bridge.h"
#include "collision.h"
#include "effects.h"
#include "gte.h"
#include "kernel_memory.h"
#include "memory.h"
#include "native.h"
#include "object.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "settings.h"
#include "symbols.h"

/* func_800CF440, in GAME.BIN: a weapon's range, by the parts the player has for it; for most, the frames its shots fly. */
#define WEAPON_RANGE 0x800CF440

/*
 * The front entry of the table the world is drawn in (world_table.h),
 * which is drawn from its last entry to its first: the second, as what is
 * at the first is dropped once the world is drawn, as the game's relink of
 * its own table drops it on the PS1 (world_table.c).
 */
#define FRONT_ENTRY 1

/* The buster's and the special weapon's places in Object00.buttons, and unk13C's bit while the special weapon is in use. */
#define BUTTON_BUSTER 9
#define BUTTON_SPECIAL_WEAPON 10
#define SPECIAL_WEAPON_IN_USE 0x40

/*
 * How a shot of the buster's flies (func_800D04FC and func_800D0850, in
 * GAME.BIN): it starts a frame's flight back from the bone of the buster's
 * hand, turned as the player is, then for each frame of its range but the
 * first moves two steps of 0x400 sixteenths of a unit ahead, stopping
 * where something stops it. With either of SHORT_RANGE's bits in the
 * player's unkB8, its range is SHORT_RANGE_FRAMES.
 *
 * A special weapon's shots are flown by the weapon's own file, loaded
 * with it, which the port doesn't read. The Machine Gun Arm's bullets
 * were measured: from the bone of the other hand, 288 units a frame for a
 * frame fewer than its range, 12 with no parts. That it tests its way in
 * two steps a frame, as the buster does, is a guess, and so is that the
 * other weapons' shots fly as its do; none of them has been seen.
 */
typedef struct {
    s32 bone;         /* of the player's, which a shot starts from */
    s32 step;         /* in sixteenths of a unit, along the way the player faces */
    s32 flights_back; /* how many frames' flights behind the bone it starts */
} Flight;

#define STEPS_PER_FRAME 2
static const Flight gBusterFlight = {7, -0x400, 1};
static const Flight gSpecialWeaponFlight = {4, -0x900, 0};

#define SHORT_RANGE 0x88
#define SHORT_RANGE_FRAMES 2

/*
 * The special weapons that put no shot out, by Object00.unk18C: the two
 * whose function in D_800DCD08 is theirs alone, one of which lunges the
 * player forward (func_800CEA04). Which weapons they are is a guess: the
 * Blade Arm and the Drill Arm. The Lifter is no special weapon in hand.
 */
#define WEAPON_NONE 0
#define WEAPON_LUNGING 4
#define WEAPON_OTHER_IN_HAND 11

/*
 * The most frames a special weapon's shot is flown. Some weapons' ranges
 * aren't in frames, and run to the thousands: this is as far as the
 * buster's longest range reaches, 47 flights of 128 units.
 */
#define SPECIAL_WEAPON_FRAMES_MOST 21

/* The arm whose shots the dot shows. */
typedef enum Arm {
    ARM_NEITHER,
    ARM_BUSTER,
    ARM_SPECIAL_WEAPON
} Arm;

/* How many times the step a shot is stopped in is halved, to find where along it, to a sixteenth of it. */
#define STOP_HALVINGS 4

/*
 * How far the dot goes each frame of the way to where a shot stops now: an
 * average over the last few frames, so that it holds steady as the
 * buster's arm sways with Mega Man's moves.
 */
#define STEADYING 0.35

/*
 * The dot is drawn as a PS1 game's small sprite would be: whole PS1 pixels
 * of a few flat colours, a blue ball lit from the top left in a dark ring,
 * DOT_SIZE pixels across:
 *
 *     . O O .
 *     O H L O
 *     O L S O
 *     . O O .
 *
 * Each piece is a rectangle of those pixels, given by the corners of the
 * pixel grid at its top left and bottom right, 0 to DOT_SIZE across and
 * down, and a colour as the GPU takes it, blue in the top byte.
 */
#define DOT_SIZE 4
#define DOT_MIDDLE (DOT_SIZE / 2)
#define OUTLINE_COLOR 0x301808
#define HIGHLIGHT_COLOR 0xFFF0E0
#define LIGHT_COLOR 0xF0B860
#define SHADE_COLOR 0xA86018

#define FIXED_FRACTION_BITS 16
#define FIXED_ONE 65536.0

/* Where the port's shot is as the game's code moves it, which has to be in the PS1's RAM. */
#define gShotPlace (*(WorldPosition *)KERNEL_SHOT_PLACE)

/*
 * What the dot's middle is known by from frame to frame (corner_match.h):
 * the address the shot's place is kept at, which no vertex of the game's
 * is loaded from.
 */
#define DOT_IDENTITY KERNEL_SHOT_PLACE

typedef s32 (*WeaponRange)(Object00 *player, s32 weapon);
typedef void (*MoveRotated)(WorldPosition *position, SVECTOR *angles, s32 x, s32 y, s32 z);

typedef struct {
    s8 left;
    s8 top;
    s8 right;
    s8 bottom;
    u32 color;
} DotPiece;

static const DotPiece gDotPieces[] = {
    {1, 0, 3, 1, OUTLINE_COLOR},
    {0, 1, 1, 3, OUTLINE_COLOR},
    {3, 1, 4, 3, OUTLINE_COLOR},
    {1, 3, 3, 4, OUTLINE_COLOR},
    {1, 1, 2, 2, HIGHLIGHT_COLOR},
    {2, 1, 3, 2, LIGHT_COLOR},
    {1, 2, 2, 3, LIGHT_COLOR},
    {2, 2, 3, 3, SHADE_COLOR},
};

#define DOT_PIECES (sizeof(gDotPieces) / sizeof(gDotPieces[0]))

typedef struct {
    u32 tag;
    u32 color;     /* with the command */
    u32 points[4]; /* top left, top right, bottom left, bottom right */
} FlatQuad;

static u32 gDrawPoolsAddress;
static MoveRotated gMoveRotated;
static Object00 *gPlayer;

/* Where the dot is, in whole units in the world, the game's frame it was there, and the arm it was shown for. */
static double gSteadied[3];
static u16 gSteadiedFrame;
static Arm gShown;

/* Whether the special weapon in the player's hands puts shots out. */
static s32 Crosshair_SpecialWeaponShoots(const Object00 *player) {
    return player->unk18C != WEAPON_NONE && player->unk18C != WEAPON_LUNGING
        && player->unk18C != WEAPON_OTHER_IN_HAND;
}

/*
 * The arm Mega Man is firing: his special weapon in use, if it shoots, or
 * a shot of his buster out, or either's button held since the dot was
 * shown for it. Where he can't fire, the buster's button has him kick,
 * which puts no shot out, so a kick doesn't show the dot.
 */
static Arm Crosshair_FiringArm(const Object00 *player) {
    s32 buster_held = (player->unk10E & player->buttons[BUTTON_BUSTER]) != 0;
    s32 special_held = (player->unk10E & player->buttons[BUTTON_SPECIAL_WEAPON]) != 0;

    if (Crosshair_SpecialWeaponShoots(player)
        && ((player->unk13C & SPECIAL_WEAPON_IN_USE) || (special_held && gShown == ARM_SPECIAL_WEAPON))) {
        return ARM_SPECIAL_WEAPON;
    }
    if (player->unk19C > 0 || (buster_held && gShown == ARM_BUSTER)) {
        return ARM_BUSTER;
    }
    return ARM_NEITHER;
}

/* How many frames a shot of an arm's flies, as the game's tables have it. */
static s32 Crosshair_RangeFrames(Object00 *player, Arm arm) {
    s32 frames;

    if (arm == ARM_SPECIAL_WEAPON) {
        frames = ((WeaponRange)(uintptr_t)WEAPON_RANGE)(player, player->unk18C);
        return frames < SPECIAL_WEAPON_FRAMES_MOST ? frames : SPECIAL_WEAPON_FRAMES_MOST;
    }
    if (player->unkB8 & SHORT_RANGE) {
        return SHORT_RANGE_FRAMES;
    }
    return ((WeaponRange)(uintptr_t)WEAPON_RANGE)(player, player->unk18D);
}

/* Narrows down where along a step from a place a shot reached something stops it. */
static WorldPosition Crosshair_StopAlong(Object00 *player, WorldPosition reached, s32 step) {
    u32 i;

    for (i = 0; i < STOP_HALVINGS; i++) {
        step /= 2;
        gShotPlace = reached;
        gMoveRotated(&gShotPlace, &player->object.rotation, 0, 0, step);
        if (!Collision_StopsShot(&reached, &gShotPlace)) {
            reached = gShotPlace;
        }
    }
    return reached;
}

/* Flies a shot as the game does, from the player's arm where he aims, and returns where it stops. */
static WorldPosition Crosshair_ShotEnd(Object00 *player, Arm arm) {
    const Flight *flight = arm == ARM_BUSTER ? &gBusterFlight : &gSpecialWeaponFlight;
    const SVECTOR *bone = &player->bone_positions[flight->bone];
    s32 to_fixed = 1 << (FIXED_FRACTION_BITS - D_1F8000B5);
    s32 frames = Crosshair_RangeFrames(player, arm);
    WorldPosition before;
    s32 frame;
    s32 step;

    gShotPlace.x = bone->vx * to_fixed;
    gShotPlace.y = bone->vy * to_fixed;
    gShotPlace.z = bone->vz * to_fixed;
    gMoveRotated(&gShotPlace, &player->object.rotation, 0, 0,
                 -flight->step * STEPS_PER_FRAME * flight->flights_back);
    for (frame = 1; frame < frames; frame++) {
        for (step = 0; step < STEPS_PER_FRAME; step++) {
            before = gShotPlace;
            gMoveRotated(&gShotPlace, &player->object.rotation, 0, 0, flight->step);
            if (Collision_StopsShot(&before, &gShotPlace)) {
                return Crosshair_StopAlong(player, before, flight->step);
            }
        }
    }
    return gShotPlace;
}

/*
 * Moves the dot part of the way to where a shot of an arm's stops now, or
 * puts it there if it wasn't shown for that arm in the frame before.
 */
static void Crosshair_Steady(const WorldPosition *end, Arm arm) {
    double now[3] = {end->x / FIXED_ONE, end->y / FIXED_ONE, end->z / FIXED_ONE};
    s32 continues = gShown == arm && gFrameCount == (u16)(gSteadiedFrame + 1);
    u32 i;

    for (i = 0; i < 3; i++) {
        gSteadied[i] = continues ? gSteadied[i] + (now[i] - gSteadied[i]) * STEADYING : now[i];
    }
    gSteadiedFrame = gFrameCount;
    gShown = arm;
}

/* The dot's middle is known by DOT_IDENTITY, the only point of its frame that is. */
static void Crosshair_Identify(PreciseVertex *vertex) {
    vertex->source_address = DOT_IDENTITY;
    vertex->source[0] = 0;
    vertex->source[1] = 0;
    vertex->source[2] = 0;
    vertex->unique = TRUE;
}

/* Whether a coordinate fits a GTE vertex's 16 bits. */
static s32 Crosshair_FitsVertex(double coordinate) {
    return coordinate >= INT16_MIN && coordinate <= INT16_MAX;
}

/*
 * Projects a place, in the GTE's units, with the game's camera, to a
 * position word, with its record (see precision.h); FALSE if it can't be,
 * far off the world's units.
 */
static s32 Crosshair_Project(const double place[3], u32 *word) {
    u32 vertex_xy;
    u32 vertex_z;

    if (!Crosshair_FitsVertex(place[0]) || !Crosshair_FitsVertex(place[1]) || !Crosshair_FitsVertex(place[2])) {
        return FALSE;
    }
    vertex_xy = ((u32)lround(place[1]) << 16) | ((u32)lround(place[0]) & 0xFFFF);
    vertex_z = (u32)lround(place[2]) & 0xFFFF;
    Gte_LoadData(GTE_DATA_VXY0, &vertex_xy);
    Gte_LoadData(GTE_DATA_VZ0, &vertex_z);
    Gte_Execute(GTE_RTPS);
    Gte_StoreData(GTE_DATA_SXY2, word);
    return TRUE;
}

/* A position word of a point on the screen, x in the low 16 bits and y in the high, as the GPU takes it. */
static u32 Crosshair_ScreenWord(s32 x, s32 y) {
    return ((u32)y << 16) | ((u32)x & 0xFFFF);
}

/* Puts a primitive at the front of an ordering table's entry. */
static void Crosshair_Link(u32 *entry, u32 *tag, u32 length) {
    *tag = length | (*entry & PRIMITIVE_ADDRESS);
    *entry = Memory_GameAddress(tag) & PRIMITIVE_ADDRESS;
}

/*
 * The dot, at the front of an ordering table's entry, about its middle,
 * which the GTE projected to `middle_word`. As the game places a glow's
 * corners about a shot, its corners are placed on the screen in whole PS1
 * pixels about the middle, drawn about it where precise geometry draws it
 * (gpu.c), and move with the middle between frames (screen_motion.h); not
 * projected, they are drawn flat.
 * Its pieces don't overlap, so their order doesn't matter.
 */
static void Crosshair_DrawDot(u32 *entry, u32 middle_word, const PreciseVertex *middle) {
    s32 left = (s16)middle_word - DOT_MIDDLE;
    s32 top = (s16)(middle_word >> 16) - DOT_MIDDLE;
    u32 middle_kept = ScreenMotion_KeepPoint(middle);
    FlatQuad *quads = gNextPrimitive;
    u32 i;
    u32 corner;

    for (i = 0; i < DOT_PIECES; i++) {
        const DotPiece *piece = &gDotPieces[i];
        FlatQuad *quad = &quads[i];

        quad->color = PRIMITIVE_FLAT_QUAD | piece->color;
        quad->points[0] = Crosshair_ScreenWord(left + piece->left, top + piece->top);
        quad->points[1] = Crosshair_ScreenWord(left + piece->right, top + piece->top);
        quad->points[2] = Crosshair_ScreenWord(left + piece->left, top + piece->bottom);
        quad->points[3] = Crosshair_ScreenWord(left + piece->right, top + piece->bottom);
        for (corner = 0; corner < 4; corner++) {
            ScreenMotion_KeepAbout(&quad->points[corner], middle_kept, 0, 0);
        }
        Crosshair_Link(entry, &quad->tag, PRIMITIVE_FIVE_WORDS);
    }
    gNextPrimitive = quads + DOT_PIECES;
}

/* Draws the dot where it is steadied to, if its middle can be shown, as it can't behind the camera. */
static void Crosshair_Draw(u32 *entry) {
    double scale = 1 << D_1F8000B5;
    double middle[3] = {gSteadied[0] * scale, gSteadied[1] * scale, gSteadied[2] * scale};
    const PreciseVertex *projected;
    u32 middle_word;

    Gte_SetMatrix(&D_1F800014);
    Gte_WatchProjections(Crosshair_Identify);
    if (Crosshair_Project(middle, &middle_word)) {
        projected = Gte_PreciseData(GTE_DATA_SXY2);
        if (projected != NULL && projected->exact) {
            Crosshair_DrawDot(entry, middle_word, projected);
        }
    }
    Gte_WatchProjections(NULL);
}

/* Object_DrawPools, the last of the world the game draws: then the dot, in front of the rest of the world. */
static void Crosshair_DrawPools(void) {
    u32 *front = gOrderingTable + FRONT_ENTRY;
    WorldPosition end;
    Arm arm;

    Bridge_CallReplaced(gDrawPoolsAddress);
    arm = gSettings.crosshair && Collision_InGame() && !Effects_ReticleShown() ? Crosshair_FiringArm(gPlayer)
                                                                               : ARM_NEITHER;
    if (arm == ARM_NEITHER) {
        gShown = ARM_NEITHER;
        return;
    }
    end = Crosshair_ShotEnd(gPlayer, arm);
    Crosshair_Steady(&end, arm);
    Crosshair_Draw(front);
}

void Crosshair_Init(void) {
    gDrawPoolsAddress = Symbols_AddressOf("Object_DrawPools");
    gMoveRotated = (MoveRotated)(uintptr_t)Symbols_AddressOf("Math_MoveRotated");
    gPlayer = Memory_HostAddress(Symbols_AddressOf("gPlayer"));
    Native_Register(gDrawPoolsAddress, NATIVE_FUNCTION(Crosshair_DrawPools));
}
