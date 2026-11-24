#include "model_detail.h"

#include "memory.h"

/* An instruction that picks a coarser mesh by distance, and what the port writes in its place. */
typedef struct Comparison {
    u32 address;
    u32 full_detail;
} Comparison;

/* addu $v0, $zero, $zero: the limit is never nearer than the depth. */
#define LIMIT_NEVER_NEARER 0x00001021
/* addiu $v1, $zero, 1: the depth is always nearer than the limit. */
#define DEPTH_ALWAYS_NEARER 0x24030001

#define COMPARISONS 8

/*
 * Object_DrawRigid and Object_DrawBoned, for models without and with
 * bones, each take the coarsest mesh if the model's far limit is nearer
 * than its depth, else the middle one if its near limit is, else the
 * finest: the first four are those comparisons.
 *
 * The ground's tiles are marked near, middle or far each frame, and the
 * functions in D_80078BA0 draw each at that mesh. Each of the three copies
 * of the ground's cell visitor, and func_8002C760, marks a tile near if its
 * depth is nearer than D_1F80009E: the last four are those comparisons.
 */
static const Comparison gComparisons[COMPARISONS] = {
    {0x80025754, LIMIT_NEVER_NEARER},
    {0x8002577C, LIMIT_NEVER_NEARER},
    {0x80024760, LIMIT_NEVER_NEARER},
    {0x8002478C, LIMIT_NEVER_NEARER},
    {0x80027F9C, DEPTH_ALWAYS_NEARER},
    {0x8002AD1C, DEPTH_ALWAYS_NEARER},
    {0x8002D6E4, DEPTH_ALWAYS_NEARER},
    {0x8002C7BC, DEPTH_ALWAYS_NEARER},
};

/* The game's instructions at those addresses, read from it the first time, to put back. */
static u32 gOriginals[COMPARISONS];
static s32 gOriginalsRead;

static void ModelDetail_ReadOriginals(void) {
    u32 i;

    for (i = 0; i < COMPARISONS; i++) {
        gOriginals[i] = *(u32 *)Memory_HostAddress(gComparisons[i].address);
    }
    gOriginalsRead = TRUE;
}

/* Written every frame, which costs next to nothing, so that it holds from when the game's code is loaded. */
void ModelDetail_SetFull(s32 full) {
    u32 i;

    if (!gOriginalsRead) {
        ModelDetail_ReadOriginals();
    }
    for (i = 0; i < COMPARISONS; i++) {
        *(u32 *)Memory_HostAddress(gComparisons[i].address) = full ? gComparisons[i].full_detail : gOriginals[i];
    }
}
