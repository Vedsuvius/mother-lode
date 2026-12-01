#include "draw_distance.h"

#include "gte.h"
#include "memory.h"
#include "scratchpad.h"

/*
 * The least each DrawDistance draws to, in an ordering table's units, a
 * quarter of the camera's depth: nothing past what the game sets; as far as
 * the game draws when nothing sets it nearer, and past the gallery's porch;
 * twice that; and nearly as far as the GTE's depth, 16 bits, reaches, short
 * of it by a few cells, as things are left out by one point's depth and
 * reach a little further. Past the first 0x1000, things have a place only
 * in the port's deeper ordering table (world_table.h).
 */
static const u16 gLeast[DRAW_DISTANCE_COUNT] = {0, 0xE00, 0x1C00, 0x3E00};

#define TABLE_UNIT_SHIFT 2

/*
 * Depth cueing: MAC0 = DQA * H / SZ + DQB, with H / SZ in 65536ths, and IR0,
 * how much of the far colour things take in 4096ths, is MAC0 over 4096, all
 * of it at 0x1000.
 */
#define DIVIDE_ONE 0x10000
#define ALL_FAR_COLOR 0x1000000

/* Where the fog ends, for fog that never has things all the far colour. */
#define FOG_NEVER_ENDS 0xFFFF

/*
 * Ground drawn cell by cell (ground_level.inc) is looked at only within
 * some cells of a middle ahead of the camera: each as far as 16 cells of
 * 512 units when the camera looks level, so up to 32 cells ahead, 0x1000 in
 * an ordering table's units. In each of the three copies of the function
 * that finds them, two shifts set how far ahead the middle is and three how
 * many cells about it are looked at, one for each sign of the cosine they
 * come from and one the compiler left for rounding, never reached: each
 * shift one place further doubles both.
 */
#define GAME_CELLS_REACH 0x1000
#define CELL_FINDERS 3
#define CELL_SHIFTS 5

static const u32 gCellFinders[CELL_FINDERS] = {0x800270C8, 0x80029E48, 0x8002C810};

/* A shift's offset in its function, and which way doubling moves it: left shifts go up, right shifts down. */
static const struct {
    u32 offset;
    s32 doubling;
} gCellShifts[CELL_SHIFTS] = {{0xCC, 1}, {0xD4, 1}, {0x170, -1}, {0x17C, -1}, {0x184, -1}};

/* A shift instruction's amount. */
#define SHIFT_AMOUNT_SHIFT 6
#define SHIFT_AMOUNT_MASK (0x1F << SHIFT_AMOUNT_SHIFT)

/* A limit the game sets: what it last set, and what the port last left in its place. */
typedef struct Limit {
    u16 game;
    u16 left;
} Limit;

static Limit gDrawn;   /* D_1F800010 */
static Limit gEffects; /* D_1F800012 */

/* The game's shift instructions, read from it the first time, to change from. */
static u32 gGameShifts[CELL_FINDERS][CELL_SHIFTS];
static s32 gGameShiftsRead;

/*
 * Where the fog has things all the far colour, in an ordering table's
 * units, or FOG_NEVER_ENDS: it never does if DQA doesn't bring the far
 * colour in with depth, or DQB doesn't reach all of it.
 */
static u16 DrawDistance_FogEnd(void) {
    s64 dqa = (s16)Gte_ReadControl(GTE_CONTROL_DQA);
    s64 dqb = (s32)Gte_ReadControl(GTE_CONTROL_DQB);
    s64 h = (u16)Gte_ReadControl(GTE_CONTROL_H);
    s64 depth;

    if (dqa >= 0 || dqb <= ALL_FAR_COLOR) {
        return FOG_NEVER_ENDS;
    }
    depth = h * DIVIDE_ONE * dqa / (ALL_FAR_COLOR - dqb);
    return MIN(depth >> TABLE_UNIT_SHIFT, FOG_NEVER_ENDS);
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

/* How many times the cells looked at have to be doubled to reach a limit. */
static u32 DrawDistance_CellDoublings(u16 limit) {
    u32 doublings = 0;

    while ((GAME_CELLS_REACH << doublings) < limit) {
        doublings++;
    }
    return doublings;
}

static void DrawDistance_ReadGameShifts(void) {
    u32 finder;
    u32 shift;

    for (finder = 0; finder < CELL_FINDERS; finder++) {
        for (shift = 0; shift < CELL_SHIFTS; shift++) {
            gGameShifts[finder][shift] = *(u32 *)Memory_HostAddress(gCellFinders[finder] + gCellShifts[shift].offset);
        }
    }
    gGameShiftsRead = TRUE;
}

/* Has the ground look at the cells the game would, doubled `doublings` times each way. Written every frame. */
static void DrawDistance_ReachCells(u32 doublings) {
    u32 finder;
    u32 shift;

    if (!gGameShiftsRead) {
        DrawDistance_ReadGameShifts();
    }
    for (finder = 0; finder < CELL_FINDERS; finder++) {
        for (shift = 0; shift < CELL_SHIFTS; shift++) {
            u32 game = gGameShifts[finder][shift];
            s32 amount = (s32)((game & SHIFT_AMOUNT_MASK) >> SHIFT_AMOUNT_SHIFT)
                       + gCellShifts[shift].doubling * (s32)doublings;

            *(u32 *)Memory_HostAddress(gCellFinders[finder] + gCellShifts[shift].offset) =
                (game & ~SHIFT_AMOUNT_MASK) | ((u32)amount << SHIFT_AMOUNT_SHIFT);
        }
    }
}

void DrawDistance_Set(DrawDistance distance, s32 fog, s32 haze) {
    u16 least;

    if (!fog || !haze) {
        distance = MAX(distance, DRAW_DISTANCE_EXTENDED);
    }
    least = gLeast[distance];
    if (fog) {
        least = MIN(least, DrawDistance_FogEnd());
    }
    DrawDistance_Extend(&gDrawn, (u16 *)&D_1F800010, least);
    DrawDistance_Extend(&gEffects, &D_1F800012, least);
    DrawDistance_ReachCells(DrawDistance_CellDoublings(gDrawn.left));
}
