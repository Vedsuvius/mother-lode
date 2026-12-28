#include "model_detail.h"

#include "memory.h"

/* An instruction of the game's, and what the port writes in its place. */
typedef struct Rewrite {
    u32 address;
    u32 replacement;
} Rewrite;

/* addu $v0, $zero, $zero: the limit is never nearer than the depth. */
#define LIMIT_NEVER_NEARER 0x00001021
/* addiu $v1, $zero, 1: the depth is always nearer than the limit. */
#define DEPTH_ALWAYS_NEARER 0x24030001
/* addiu $v0, $zero, 1: the cell's depth is always nearer than the limit. */
#define CELL_ALWAYS_NEARER 0x24020001
/* addu $v0, $zero, $zero: the cell is never too small on the screen to split. */
#define NEVER_TOO_SMALL 0x00001021
/* beq $zero, $zero past working out the sides to leave out, which leaves them none, as D_8007CED0 does. */
#define NO_SIDE_LEFT_OUT 0x10000025

/* addu $v0, $zero, $zero: the quad is never near enough to draw in smaller pieces. */
#define NEVER_NEAR_ENOUGH 0x00001021

#define FULL_DETAIL_REWRITES 18
#define WHOLE_QUAD_REWRITES 4

/*
 * Object_DrawRigid and Object_DrawBoned, for models without and with
 * bones, each take the coarsest mesh if the model's far limit is nearer
 * than its depth, else the middle one if its near limit is, else the
 * finest: the first four are those comparisons.
 *
 * The ground's tiles are marked near, middle or far each frame, and the
 * functions in D_80078BA0 draw each at that mesh. Each of the three copies
 * of the ground's cell visitor, and func_8002C760, marks a tile near if its
 * depth is nearer than D_1F80009E: the next four are those comparisons.
 *
 * A cell without a tile is drawn whole, with a coarse texture for the
 * whole cell, unless it is near: each of the three copies of the visitor
 * has a cell drawn by its near drawer if its depth is nearer than
 * D_1F80009C, and each near drawer splits a cell in four, each quarter with
 * its own finer texture, unless it is smaller on the screen than 0x800
 * square pixels. Where a cell went from one to the other, as the camera
 * moved, its texture changed, and on uneven ground its shape too, as the
 * middle of a split cell is worked out from averages of its corners, not
 * taken from the diagonal a whole cell is folded along. The next six are
 * those comparisons: every cell is split. Their packets take up to four
 * times the room, which ground_packets.c gives them.
 *
 * Each of the four ways of drawing the tiles leaves out the sides of a tile
 * whose data asks it that the camera's yaw says face away: a side while the
 * yaw, in 32 steps, is within about 50 degrees either way of looking
 * straight along it. That is safe only while every line of sight on the
 * screen is within 40 degrees of the yaw, as at the TV's shape with the
 * camera near level. Looking down, the screen's lower corners are seen
 * further round, and in widescreen its sides are, so a side left out could
 * face the camera, and the background showed through where it belonged (a
 * guess at the black wedges in the sides of Manda Ruins' tree roots seen
 * from above). Each face of a side drawn still goes through the drawer's
 * NCLIP test: facing away, it is left out, or drawn black where the tile's
 * data asks it. The last four are each drawer's branch past working out
 * the sides to leave out, which it takes where D_8007CED0 is set: taken
 * always, no side is left out.
 */
static const Rewrite gFullDetailRewrites[FULL_DETAIL_REWRITES] = {
    {0x80025754, LIMIT_NEVER_NEARER},
    {0x8002577C, LIMIT_NEVER_NEARER},
    {0x80024760, LIMIT_NEVER_NEARER},
    {0x8002478C, LIMIT_NEVER_NEARER},
    {0x80027F9C, DEPTH_ALWAYS_NEARER},
    {0x8002AD1C, DEPTH_ALWAYS_NEARER},
    {0x8002D6E4, DEPTH_ALWAYS_NEARER},
    {0x8002C7BC, DEPTH_ALWAYS_NEARER},
    {0x80027F18, CELL_ALWAYS_NEARER},
    {0x8002AC98, CELL_ALWAYS_NEARER},
    {0x8002D660, CELL_ALWAYS_NEARER},
    {0x80029558, NEVER_TOO_SMALL},
    {0x8002C394, NEVER_TOO_SMALL},
    {0x8002ED9C, NEVER_TOO_SMALL},
    {0x8002F024, NO_SIDE_LEFT_OUT},
    {0x800325D4, NO_SIDE_LEFT_OUT},
    {0x800348A8, NO_SIDE_LEFT_OUT},
    {0x80036900, NO_SIDE_LEFT_OUT},
};

/*
 * Each of the four functions that draw a tile's finest mesh draws a quad in
 * smaller pieces, to lessen the PS1's warping of textures, while it is
 * nearer than D_1F8000A2 and covers more than 0xD00 square pixels of the
 * screen. The pieces' corners are averages, texels in whole numbers, and a
 * quad's four texels needn't lie flat across it, so the texture sits a
 * little differently on a quad drawn in pieces: as the camera moved, a wall
 * went from one to the other and its texture shifted. Drawn in perspective
 * a texture doesn't warp, so the pieces aren't needed: these are each
 * function's comparison of the depth, and no quad is near enough.
 */
static const Rewrite gWholeQuadRewrites[WHOLE_QUAD_REWRITES] = {
    {0x80030DE0, NEVER_NEAR_ENOUGH},
    {0x800345BC, NEVER_NEAR_ENOUGH},
    {0x80036624, NEVER_NEAR_ENOUGH},
    {0x80038910, NEVER_NEAR_ENOUGH},
};

/* The game's instructions at those addresses, read from it the first time, to put back. */
static u32 gFullDetailOriginals[FULL_DETAIL_REWRITES];
static u32 gWholeQuadOriginals[WHOLE_QUAD_REWRITES];
static s32 gOriginalsRead;

static void ModelDetail_ReadOriginals(const Rewrite *rewrites, u32 *originals, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) {
        originals[i] = *(u32 *)Memory_HostAddress(rewrites[i].address);
    }
}

/* Written every frame, which costs next to nothing, so that it holds from when the game's code is loaded. */
static void ModelDetail_Write(const Rewrite *rewrites, const u32 *originals, u32 count, s32 replaced) {
    u32 i;

    for (i = 0; i < count; i++) {
        *(u32 *)Memory_HostAddress(rewrites[i].address) = replaced ? rewrites[i].replacement : originals[i];
    }
}

void ModelDetail_Set(s32 full, s32 whole_quads) {
    if (!gOriginalsRead) {
        ModelDetail_ReadOriginals(gFullDetailRewrites, gFullDetailOriginals, FULL_DETAIL_REWRITES);
        ModelDetail_ReadOriginals(gWholeQuadRewrites, gWholeQuadOriginals, WHOLE_QUAD_REWRITES);
        gOriginalsRead = TRUE;
    }
    ModelDetail_Write(gFullDetailRewrites, gFullDetailOriginals, FULL_DETAIL_REWRITES, full);
    ModelDetail_Write(gWholeQuadRewrites, gWholeQuadOriginals, WHOLE_QUAD_REWRITES, whole_quads);
}
