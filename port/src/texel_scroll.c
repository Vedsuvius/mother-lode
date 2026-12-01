#include "texel_scroll.h"

#include <string.h>

#include "memory.h"
#include "packet_areas.h"
#include "precision.h"
#include "scratchpad.h"

/*
 * D_8006806C: in each row, where each display buffer's area of primitives
 * starts, which main starts each frame's gNextPrimitive at, by D_1F80000B's
 * row and gBufferIndex. Each row's second area follows its first.
 */
#define PRIMITIVE_AREAS 0x8006806C
#define PRIMITIVE_AREA_ROWS 4

/* A packet's word's top byte: a command, or a texel word's texture page or CLUT in its top half. */
#define COMMAND_SHIFT 24
#define TEXEL_SETTING_SHIFT 16

/* The bytes of a texel word with a corner's u and v. */
#define TEXEL_U(word) ((word) & 0xFF)
#define TEXEL_V(word) (((word) >> 8) & 0xFF)

/*
 * The packet at the same place as `packet` in the other display buffer's
 * area of primitives, the game's or the port's (packet_areas.h), or NULL.
 */
static const u32 *TexelScroll_Twin(const u32 *packet) {
    const u32 (*areas)[2] = Memory_HostAddress(PRIMITIVE_AREAS);
    const u32 *port_twin = PacketAreas_Twin(packet);
    u32 row = D_1F80000B;
    u32 address;
    u32 area_size;
    u32 offset;

    if (port_twin != NULL) {
        return port_twin;
    }
    if (row >= PRIMITIVE_AREA_ROWS || !Memory_HasHostAddress(packet)) {
        return NULL;
    }
    address = Memory_GameAddress(packet);
    area_size = areas[row][1] - areas[row][0];
    offset = address - areas[row][gBufferIndex];
    if (offset >= area_size) {
        return NULL;
    }
    return Memory_HostAddress(areas[row][gBufferIndex ^ 1] + offset);
}

/*
 * Whether two position words hold corners the GTE projected from the same
 * vertex, as their records have it (precision.h): a record stays beside its
 * word while the word is left, as the frame before's packets are.
 */
static s32 TexelScroll_SameVertex(const u32 *a, const u32 *b) {
    const PreciseVertex *record_a = Precision_InMemory(a);
    const PreciseVertex *record_b = Precision_InMemory(b);

    return record_a != NULL && record_b != NULL && record_a->source_address == record_b->source_address
        && memcmp(record_a->source, record_b->source, sizeof(record_a->source)) == 0;
}

/*
 * Whether a packet's twin is the same polygon: the same command, CLUT and
 * texture page, with each corner from the same vertex. The twin can be
 * another polygon when the packets before it changed in number since, as
 * those of a turning ring of light do as its spokes turn away.
 */
static s32 TexelScroll_SamePolygon(const u32 *command, const u32 *twin, const u32 position_at[4],
                                   const u32 texel_at[4], u32 count) {
    u32 i;

    if (twin[0] >> COMMAND_SHIFT != command[0] >> COMMAND_SHIFT
        || twin[texel_at[0]] >> TEXEL_SETTING_SHIFT != command[texel_at[0]] >> TEXEL_SETTING_SHIFT
        || twin[texel_at[1]] >> TEXEL_SETTING_SHIFT != command[texel_at[1]] >> TEXEL_SETTING_SHIFT) {
        return FALSE;
    }
    for (i = 0; i < count; i++) {
        if (!TexelScroll_SameVertex(&twin[position_at[i]], &command[position_at[i]])) {
            return FALSE;
        }
    }
    return TRUE;
}

s32 TexelScroll_Before(const u32 *command, const u32 position_at[4], const u32 texel_at[4], u32 count,
                       s16 before[4][2]) {
    const u32 *twin = TexelScroll_Twin(command);
    s32 step_u;
    s32 step_v;
    u32 i;

    if (twin == NULL || !TexelScroll_SamePolygon(command, twin, position_at, texel_at, count)) {
        return FALSE;
    }
    step_u = TEXEL_U(command[texel_at[0]]) - TEXEL_U(twin[texel_at[0]]);
    step_v = TEXEL_V(command[texel_at[0]]) - TEXEL_V(twin[texel_at[0]]);
    if (step_u == 0 && step_v == 0) {
        return FALSE;
    }
    for (i = 0; i < count; i++) {
        before[i][0] = TEXEL_U(twin[texel_at[i]]);
        before[i][1] = TEXEL_V(twin[texel_at[i]]);
        if (TEXEL_U(command[texel_at[i]]) - before[i][0] != step_u
            || TEXEL_V(command[texel_at[i]]) - before[i][1] != step_v) {
            return FALSE;
        }
    }
    return TRUE;
}
