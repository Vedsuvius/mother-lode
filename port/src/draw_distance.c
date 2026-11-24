#include "draw_distance.h"

#include "gte.h"
#include "scratchpad.h"

/*
 * As far as the game draws when nothing sets it nearer, and past the
 * gallery's porch: in an ordering table's units, a quarter of the camera's
 * depth. The table has 4096 places, so a little further would run off it.
 */
#define FARTHEST 0xE00
#define TABLE_UNIT_SHIFT 2

/*
 * Depth cueing: MAC0 = DQA * H / SZ + DQB, with H / SZ in 65536ths, and IR0,
 * how much of the far colour things take in 4096ths, is MAC0 over 4096, all
 * of it at 0x1000.
 */
#define DIVIDE_ONE 0x10000
#define ALL_FAR_COLOR 0x1000000

/* A limit the game sets: what it last set, and what the port last left in its place. */
typedef struct Limit {
    u16 game;
    u16 left;
} Limit;

static Limit gDrawn;   /* D_1F800010 */
static Limit gEffects; /* D_1F800012 */

/*
 * Where the fog has things all the far colour, in an ordering table's
 * units, or FARTHEST if not by then: it never does if DQA doesn't bring the
 * far colour in with depth, or DQB doesn't reach all of it.
 */
static u16 DrawDistance_FogEnd(void) {
    s64 dqa = (s16)Gte_ReadControl(GTE_CONTROL_DQA);
    s64 dqb = (s32)Gte_ReadControl(GTE_CONTROL_DQB);
    s64 h = (u16)Gte_ReadControl(GTE_CONTROL_H);
    s64 depth;

    if (dqa >= 0 || dqb <= ALL_FAR_COLOR) {
        return FARTHEST;
    }
    depth = h * DIVIDE_ONE * dqa / (ALL_FAR_COLOR - dqb);
    return MIN(depth >> TABLE_UNIT_SHIFT, FARTHEST);
}

/*
 * Sets `variable`, a limit the game sets when it likes, to what the game
 * set, or `least` if that is further. Whatever it holds that isn't what the
 * port left there, the game has set since. The game setting it to just what
 * the port left goes unseen, which matters only if the limit is then put
 * back, until the game sets it again.
 */
static void DrawDistance_Extend(Limit *limit, u16 *variable, u16 least) {
    if (*variable != limit->left) {
        limit->game = *variable;
    }
    *variable = MAX(limit->game, least);
    limit->left = *variable;
}

void DrawDistance_SetExtended(s32 extended) {
    u16 least = extended ? DrawDistance_FogEnd() : 0;

    DrawDistance_Extend(&gDrawn, (u16 *)&D_1F800010, least);
    DrawDistance_Extend(&gEffects, &D_1F800012, least);
}
