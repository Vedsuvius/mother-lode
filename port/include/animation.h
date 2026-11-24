#ifndef ANIMATION_H
#define ANIMATION_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "object.h"
#include "psyq/libgte.h"

#define GROUP_BONES 4
#define BONE_GROUPS 32

typedef struct {
    MATRIX matrices[GROUP_BONES];
    SVECTOR positions[GROUP_BONES];
    u8 unkA0[0x10];
} BoneGroup;

#endif /* ANIMATION_H */
