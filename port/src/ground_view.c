#include "ground_view.h"

#include <math.h>

#include "cpu.h"
#include "memory.h"

/*
 * The ground is drawn at one of three levels of detail, each with its own
 * copy of the ground's functions. Each copy's top function walks the cells between the view's two sides, which it
 * turns VIEW_HALF_ANGLE from where the camera faces, and its
 * GROUND_VISIT_CELL leaves out a cell further to a side than
 * VIEW_HALF_WIDTH at its depth. The instructions that hold the two are at
 * the same places in each copy.
 */
#define GROUND_LEVELS 3

static const u32 gDrawLevels[GROUND_LEVELS] = {0x800270C8, 0x80029E48, 0x8002C810};
static const u32 gVisitCells[GROUND_LEVELS] = {0x80027D3C, 0x8002AABC, 0x8002D484};
static const u32 gWalkColumns[GROUND_LEVELS] = {0x80027708, 0x8002A488, 0x8002CE50};
static const u32 gWalkRows[GROUND_LEVELS] = {0x80027A20, 0x8002A7A0, 0x8002D168};

/* In GROUND_DRAW_LEVEL: addiu $v0, $v1, -VIEW_HALF_ANGLE, and addiu $v0, $v1, VIEW_HALF_ANGLE. */
#define LEFT_SIDE_OFFSET  0x37C
#define RIGHT_SIDE_OFFSET 0x384

/*
 * In GROUND_VISIT_CELL: four instructions that multiply the depth in $a2 by
 * VIEW_HALF_WIDTH's 106 into $v0, by shifts and adds through $v1, which the
 * instruction after them loads afresh.
 */
#define HALF_WIDTH_OFFSET 0x110

/* The 4:3 view's VIEW_HALF_ANGLE, in the game's 4096ths of a turn. */
#define ANGLES            0x1000
#define VIEW_HALF_ANGLE   0x100
#define RADIANS_PER_ANGLE (2 * M_PI / ANGLES)

/*
 * The walkers bound each column or row of cells by the view's sides, each
 * held as a slope: how many cells it goes along for each cell across, in
 * 16 bits. The game's unit is a 4096th (VIEW_SLOPE_ONE), which holds up to
 * 8 cells: enough for the 4:3 view, whose sides are never steeper than
 * 2.5, but not for the wider view the port draws. Facing nearly along a
 * diagonal of the cells, in widescreen with the margin, a side reached 10.5:
 * the slope wrapped round to the other sign, and the walker left out the
 * cells of a wedge of ground in the middle distance, which showed the sky
 * for as long as the camera faced that way. So the port has the game hold
 * the slopes in 1024ths, which holds up to 32 cells. That is coarser by
 * an eighth of a cell at most, across the 128 cells the furthest draw
 * distance looks at, where the walkers allow two cells to spare.
 *
 * In GROUND_DRAW_LEVEL, the four shifts that make a slope from a cosine
 * over a sine. In each walker, the two divisions of a slope's product by
 * VIEW_SLOPE_ONE, each an addiu of one less than it for a product below 0
 * and a shift after.
 */
#define SLOPE_SHIFT        10
#define SLOPES_MADE        4
#define SLOPES_USED        2
#define ROUNDING_TO_SHIFT  4 /* from a division's addiu to its shift */

static const u32 gSlopeMakeOffsets[SLOPES_MADE] = {0x3D4, 0x408, 0x464, 0x498};
static const u32 gColumnsDivideOffsets[SLOPES_USED] = {0x15C, 0x174};
static const u32 gRowsDivideOffsets[SLOPES_USED] = {0x160, 0x178};

/* A shift instruction's amount. */
#define SHIFT_AMOUNT_SHIFT 6
#define SHIFT_AMOUNT_MASK  (0x1F << SHIFT_AMOUNT_SHIFT)

/*
 * A side is as steep as the tangent of how far it is from the way the
 * walker goes, which is up to an eighth of a turn from where the camera
 * faces, and the side this much more. At this, a little under 43 degrees,
 * the slope is 21 cells, well within what 16 bits hold in 1024ths: wider
 * still, the ground ends at that.
 */
#define WIDEST_HALF_ANGLE 480

/*
 * VIEW_HALF_WIDTH multiplies a depth that is the view's z over 4 by 106,
 * and divides by 64: 106 is 256 times the tangent of VIEW_HALF_ANGLE.
 */
#define HALF_WIDTH_PER_TANGENT 256

/* VIEW_HALF_WIDTH's, for the 4:3 view. */
#define HALF_WIDTH_4_3 106

/* The fields of the instructions written in place of the multiply. */
#define OPCODE_SHIFT   26
#define RS_SHIFT       21
#define RT_SHIFT       16
#define RD_SHIFT       11
#define IMMEDIATE_MASK 0xFFFF
#define OPCODE_ADDIU   0x09
#define FUNCTION_MULT  0x18
#define FUNCTION_MFLO  0x12
#define NOP            0

static s32 gHalfWidth = HALF_WIDTH_4_3;
static double gWidening = 1.0;
static double gMargin;

/* Sets the immediate of the instruction at `address`. */
static void GroundView_SetImmediate(u32 address, s32 immediate) {
    u32 *instruction = Memory_HostAddress(address);

    *instruction = (*instruction & ~IMMEDIATE_MASK) | (immediate & IMMEDIATE_MASK);
}

/* Sets the amount of the shift instruction at `address`. */
static void GroundView_SetShiftAmount(u32 address, u32 amount) {
    u32 *instruction = Memory_HostAddress(address);

    *instruction = (*instruction & ~SHIFT_AMOUNT_MASK) | (amount << SHIFT_AMOUNT_SHIFT);
}

/* Has a walker divide the two slopes' products by the slopes' unit. */
static void GroundView_SetSlopeDivides(u32 walker, const u32 *offsets) {
    u32 i;

    for (i = 0; i < SLOPES_USED; i++) {
        GroundView_SetImmediate(walker + offsets[i], (1 << SLOPE_SHIFT) - 1);
        GroundView_SetShiftAmount(walker + offsets[i] + ROUNDING_TO_SHIFT, SLOPE_SHIFT);
    }
}

/* Has a level's copy of the ground's functions hold the view's sides' slopes in the port's unit. */
static void GroundView_SetSlopeUnit(u32 level) {
    u32 i;

    for (i = 0; i < SLOPES_MADE; i++) {
        GroundView_SetShiftAmount(gDrawLevels[level] + gSlopeMakeOffsets[i], SLOPE_SHIFT);
    }
    GroundView_SetSlopeDivides(gWalkColumns[level], gColumnsDivideOffsets);
    GroundView_SetSlopeDivides(gWalkRows[level], gRowsDivideOffsets);
}

/* Has a copy of GROUND_VISIT_CELL multiply the depth by `half_width` in place of 106. */
static void GroundView_SetHalfWidth(u32 visit_cell, s32 half_width) {
    u32 *code = Memory_HostAddress(visit_cell + HALF_WIDTH_OFFSET);

    code[0] = OPCODE_ADDIU << OPCODE_SHIFT | REGISTER_ZERO << RS_SHIFT | REGISTER_V0 << RT_SHIFT
            | half_width;                                                        /* addiu $v0, $zero, half_width */
    code[1] = REGISTER_A2 << RS_SHIFT | REGISTER_V0 << RT_SHIFT | FUNCTION_MULT; /* mult $a2, $v0 */
    code[2] = REGISTER_V0 << RD_SHIFT | FUNCTION_MFLO;                          /* mflo $v0 */
    code[3] = NOP;
}

/*
 * Rewrites the view's sides in each copy of the ground's functions, for the
 * widening and margin, and the unit their slopes are held in, which a view
 * wider than the game's needs.
 */
static void GroundView_Rewrite(void) {
    /* How far the sides are from where the camera faces, in radians. */
    double side = MIN(atan(tan(VIEW_HALF_ANGLE * RADIANS_PER_ANGLE) * gWidening) + gMargin,
                      WIDEST_HALF_ANGLE * RADIANS_PER_ANGLE);
    s32 half_angle = lround(side / RADIANS_PER_ANGLE);
    s32 half_width = lround(tan(side) * HALF_WIDTH_PER_TANGENT);
    u32 i;

    for (i = 0; i < GROUND_LEVELS; i++) {
        GroundView_SetImmediate(gDrawLevels[i] + LEFT_SIDE_OFFSET, -half_angle);
        GroundView_SetImmediate(gDrawLevels[i] + RIGHT_SIDE_OFFSET, half_angle);
        GroundView_SetHalfWidth(gVisitCells[i], half_width);
        GroundView_SetSlopeUnit(i);
    }
    gHalfWidth = half_width;
}

void GroundView_Widen(double widening) {
    gWidening = widening;
    GroundView_Rewrite();
}

/* The instructions are rewritten only when the margin changes, as it seldom does. */
void GroundView_SetMargin(double margin) {
    if (margin != gMargin) {
        gMargin = margin;
        GroundView_Rewrite();
    }
}

s32 GroundView_HalfWidth(void) {
    return gHalfWidth;
}
