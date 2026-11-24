#include "snow.h"

#include <string.h>

#include "bridge.h"
#include "common.h"
#include "memory.h"
#include "native.h"
#include "scratchpad.h"
#include "screen_motion.h"

/*
 * How each overlay's update starts, by which the overlay is known to be
 * there: the same in all five, which have it at different places.
 */
static const OverlayCode gUpdateCode = {7, 0xA07BADEC};

/* Where each overlay has the update. */
static const u32 gUpdates[] = {0x800EDD3C, 0x800ED27C, 0x800EBE1C, 0x800EE058, 0x800E7A4C};

#define FLAKES_MOST 32
#define QUAD_CORNERS 4

/* How far into the snow's box a flake is, in the bits of its word from this one. */
#define FLAKE_DEPTH_SHIFT 18
#define FLAKE_DEPTH_MASK 0x3FF

/* The game draws no flake nearer than this. */
#define FLAKE_NEAREST 100

/*
 * A corner that went further than this in a frame is taken to be a flake
 * the game put back somewhere else in its box, which jumps there. A guess,
 * a little more than the furthest a flake goes as the camera turns.
 */
#define LONGEST_MOVE 96

/* How many snow objects are followed from frame to frame: more than an area was seen to have. */
#define SNOWS_FOLLOWED 16

/* The game's snow object, as far as the port reads it. */
typedef struct {
    u8 unk0[0x28];
    u32 falling;             /* a bit for each flake that falls */
    u32 flakes[FLAKES_MOST];
} Snow;

/* A flake as the GPU draws it: a textured quad, each corner a point and a texel. */
typedef struct {
    u32 tag;
    u32 color;
    struct {
        u32 point;
        u32 texel;
    } corners[QUAD_CORNERS];
} FlakeQuad;

/* Where a flake's corners were on the screen in the frame before, if it was drawn. */
typedef struct {
    u32 points[QUAD_CORNERS];
    s32 drawn;
} DrawnFlake;

/* A snow object's flakes as the game's frame `frame` drew them. */
typedef struct {
    const Snow *snow;
    u16 frame;
    DrawnFlake flakes[FLAKES_MOST];
} FollowedSnow;

static FollowedSnow gFollowed[SNOWS_FOLLOWED];
/* Which of them to replace with the next object not among them. */
static u32 gNextFollowed;

/* What is kept of a snow object, the oldest's room if it has none yet, which then has no flakes drawn. */
static FollowedSnow *Snow_Followed(const Snow *snow) {
    FollowedSnow *followed;
    u32 i;

    for (i = 0; i < SNOWS_FOLLOWED; i++) {
        if (gFollowed[i].snow == snow) {
            return &gFollowed[i];
        }
    }
    followed = &gFollowed[gNextFollowed];
    gNextFollowed = (gNextFollowed + 1) % SNOWS_FOLLOWED;
    memset(followed, 0, sizeof(*followed));
    followed->snow = snow;
    return followed;
}

static s32 Snow_MovedOnly(u32 before, u32 now) {
    s32 across = (s16)now - (s16)before;
    s32 down = (s16)(now >> 16) - (s16)(before >> 16);

    return ABS(across) <= LONGEST_MOVE && ABS(down) <= LONGEST_MOVE;
}

/* Keeps where a flake's corners were beside its quad, if it only moved, and where they are for the next frame. */
static void Snow_FollowFlake(DrawnFlake *drawn, const FlakeQuad *quad, s32 continues) {
    s32 moved_only = continues && drawn->drawn && Snow_MovedOnly(drawn->points[0], quad->corners[0].point);
    u32 corner;

    for (corner = 0; corner < QUAD_CORNERS; corner++) {
        if (moved_only) {
            ScreenMotion_Keep(&quad->corners[corner].point, (s16)drawn->points[corner],
                              (s16)(drawn->points[corner] >> 16));
        }
        drawn->points[corner] = quad->corners[corner].point;
    }
    drawn->drawn = TRUE;
}

/*
 * Runs the game's update, which draws each falling flake that isn't too
 * near as a quad, from the last flake to the first, then follows each from
 * the frame before, to move it between frames.
 */
static void Snow_Update(Snow *snow) {
    const FlakeQuad *quad = gNextPrimitive;
    u32 falling = snow->falling;
    FollowedSnow *followed = Snow_Followed(snow);
    s32 continues = gFrameCount == (u16)(followed->frame + 1);
    s32 i;

    Bridge_CallReplaced(Native_CalledAddress());
    for (i = FLAKES_MOST - 1; i >= 0; i--) {
        if (((falling >> i) & 1) && ((snow->flakes[i] >> FLAKE_DEPTH_SHIFT) & FLAKE_DEPTH_MASK) >= FLAKE_NEAREST) {
            Snow_FollowFlake(&followed->flakes[i], quad++, continues);
        } else {
            followed->flakes[i].drawn = FALSE;
        }
    }
    followed->frame = gFrameCount;
}

void Snow_Init(void) {
    u32 i;

    for (i = 0; i < sizeof(gUpdates) / sizeof(gUpdates[0]); i++) {
        Native_RegisterInOverlay(gUpdates[i], NATIVE_FUNCTION(Snow_Update), gUpdateCode);
    }
}
