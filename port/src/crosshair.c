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

/* func_800CF440, in GAME.BIN: how many frames a weapon's shots fly, by the parts the player has for it. */
#define WEAPON_RANGE 0x800CF440

/*
 * The front entry of the table the world is drawn in (world_table.h),
 * which is drawn from its last entry to its first: the second, as what is
 * at the first is dropped once the world is drawn, as the game's relink of
 * its own table drops it on the PS1 (world_table.c).
 */
#define FRONT_ENTRY 1

/* The buster's place in Object00.buttons, and the player's bone its shots start from. */
#define BUTTON_BUSTER 9
#define BUSTER_BONE 7

/*
 * How a shot flies (func_800D04FC and func_800D0850, in GAME.BIN): it
 * starts a frame's flight back from the buster's bone, turned as the
 * player is, then for each frame of its range but the first moves two
 * steps of 0x400 sixteenths of a unit ahead, stopping where something
 * stops it. With either of SHORT_RANGE's bits in the player's unkB8, its
 * range is SHORT_RANGE_FRAMES.
 */
#define SHOT_STEP (-0x400)
#define SHOT_STEPS_PER_FRAME 2
#define SHORT_RANGE 0x88
#define SHORT_RANGE_FRAMES 2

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

/* Where the dot is, in whole units in the world, and the game's frame it was there, if it was shown. */
static double gSteadied[3];
static u16 gSteadiedFrame;
static s32 gShown;

/*
 * Whether Mega Man is firing: a shot of his buster out, or his buster held
 * since one was. Where he can't fire, the buster's button has him kick,
 * which puts no shot out, so a kick doesn't show the dot.
 */
static s32 Crosshair_Firing(const Object00 *player) {
    s32 held = (player->unk10E & player->buttons[BUTTON_BUSTER]) != 0;

    return player->unk19C > 0 || (held && gShown);
}

/* A shot's range, in frames, as a shot of the player's gets it. */
static s32 Crosshair_RangeFrames(Object00 *player) {
    if (player->unkB8 & SHORT_RANGE) {
        return SHORT_RANGE_FRAMES;
    }
    return ((WeaponRange)(uintptr_t)WEAPON_RANGE)(player, player->unk18D);
}

/* Narrows down where along a step from a place a shot reached something stops it. */
static WorldPosition Crosshair_StopAlong(Object00 *player, WorldPosition reached) {
    s32 step = SHOT_STEP;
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

/* Flies a shot as the game does, from the player's buster where he aims, and returns where it stops. */
static WorldPosition Crosshair_ShotEnd(Object00 *player) {
    const SVECTOR *bone = &player->bone_positions[BUSTER_BONE];
    s32 to_fixed = 1 << (FIXED_FRACTION_BITS - D_1F8000B5);
    s32 frames = Crosshair_RangeFrames(player);
    WorldPosition before;
    s32 frame;
    s32 step;

    gShotPlace.x = bone->vx * to_fixed;
    gShotPlace.y = bone->vy * to_fixed;
    gShotPlace.z = bone->vz * to_fixed;
    gMoveRotated(&gShotPlace, &player->object.rotation, 0, 0, -SHOT_STEP * SHOT_STEPS_PER_FRAME);
    for (frame = 1; frame < frames; frame++) {
        for (step = 0; step < SHOT_STEPS_PER_FRAME; step++) {
            before = gShotPlace;
            gMoveRotated(&gShotPlace, &player->object.rotation, 0, 0, SHOT_STEP);
            if (Collision_StopsShot(&before, &gShotPlace)) {
                return Crosshair_StopAlong(player, before);
            }
        }
    }
    return gShotPlace;
}

/* Moves the dot part of the way to where a shot stops now, or puts it there if it wasn't shown in the frame before. */
static void Crosshair_Steady(const WorldPosition *end) {
    double now[3] = {end->x / FIXED_ONE, end->y / FIXED_ONE, end->z / FIXED_ONE};
    s32 continues = gShown && gFrameCount == (u16)(gSteadiedFrame + 1);
    u32 i;

    for (i = 0; i < 3; i++) {
        gSteadied[i] = continues ? gSteadied[i] + (now[i] - gSteadied[i]) * STEADYING : now[i];
    }
    gSteadiedFrame = gFrameCount;
    gShown = TRUE;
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

    Bridge_CallReplaced(gDrawPoolsAddress);
    if (!gSettings.crosshair || !Collision_InGame() || !Crosshair_Firing(gPlayer) || Effects_ReticleShown()) {
        gShown = FALSE;
        return;
    }
    end = Crosshair_ShotEnd(gPlayer);
    Crosshair_Steady(&end);
    Crosshair_Draw(front);
}

void Crosshair_Init(void) {
    gDrawPoolsAddress = Symbols_AddressOf("Object_DrawPools");
    gMoveRotated = (MoveRotated)(uintptr_t)Symbols_AddressOf("Math_MoveRotated");
    gPlayer = Memory_HostAddress(Symbols_AddressOf("gPlayer"));
    Native_Register(gDrawPoolsAddress, NATIVE_FUNCTION(Crosshair_DrawPools));
}
