#ifndef OBJECT_H
#define OBJECT_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "psyq/libgte.h"

typedef struct {
    s8 flags;
    u8 state;
    u8 unk2[0x1];
    u8 kind;
    u8 type;
    u8 unk5[0x1];
    u8 unk6[2];
    union { u32 word; u8 bytes[4]; s16 halves[2]; } unk8;
    union { void *GAME_POINTER pointer; u8 bytes[4]; s16 halves[2]; } unkC;
} ObjectHeader;

typedef struct {
    s32 x;
    s32 y;
    s32 z;
} WorldPosition;

#define FIXED_WHOLE(value) (((s16 *)&(value))[1])

/* ObjectHeader's flags and state: both have this for the object to be run each frame. */
#define OBJECT_UPDATES 0x01
/* ObjectHeader's state: the object survives a change of area, moved with it. */
#define OBJECT_KEEP 0x08
/* ObjectHeader's kind: its category, 0 to 3, by which the game selects objects for changes to whole pools. */
#define OBJECT_CATEGORY 0x3
/* ObjectHeader's kind: the object is run from the area's table of handlers rather than the common one. */
#define OBJECT_AREA_HANDLERS 0x8

#define OBJECTS60_COUNT 64

typedef struct {
    ObjectHeader header;
    WorldPosition position;
    WorldPosition unk1C;
    SVECTOR rotation;
    u8 unk30[0x18];
    s16 unk48;
    s16 unk4A;
    s16 unk4C;
    u8 unk4E[0x16];
} Object;

#define PLAYER_BONES 15

typedef struct {
    Object object;
    u8 unk64[0x54];
    u16 unkB8;
    u8 unkBA[6];
    u8 unkC0[2];
    u8 unkC2; /* with 0x80 or 0x40 set, func_800C3CB4 gives the player no stick */
    u8 unkC3[0x4B];
    u16 unk10E; /* guess: the controller's buttons that are held, as it is tested against `buttons` */
    u8 unk110[0x8];
    s8 unk118[4];
    u16 buttons[16];
    u16 unk13C; /* with 0x40 the special weapon is in use, and with 0x80 the buster (func_800CBE04) */
    u8 unk13E[0x4E];
    s8 unk18C; /* the special weapon in his hands, or 0 with none, as with the Lifter */
    s8 unk18D; /* the buster he has, by which the game's tables are read */
    u8 unk18E[0xE];
    s16 unk19C; /* how many of the buster's shots are out */
    u8 unk19E[0x5];
    s8 unk1A3;
    u8 unk1A4[0x10C];
    MATRIX bone_matrices[PLAYER_BONES];
    SVECTOR bone_positions[PLAYER_BONES];
    u8 unk508[0x8];
} Object00;

typedef struct {
    u8 index;
    u8 parent;
    u8 joint;
    u8 unk3[0x1];
} Bone;

#define OBJECT_BONES 24

typedef struct {
    union { u32 word; u8 bytes[4]; } unk0;
    u8 unk4[0xC];
    s32 skeleton;
    s32 bone_table;
    u8 unk18[0x4];
    s32 unk1C;
    u8 unk20[0x10];
    u16 scale[3];
    u8 unk36[0x6];
} Model;

typedef struct {
    Object object;
    u8 unk64[0x40];
    Model *GAME_POINTER model;
    u8 unkA8[0x8];
    s16 (*GAME_POINTER skeleton)[3];
    u8 unkB4[0x17];
    u8 bones;
    u32 bone_groups;
    u8 unkD0[0x10];
    SVECTOR scale;
    u8 unkE8[0x4];
    Bone bone_table[OBJECT_BONES];
    u8 unk14C[0x20];
} Object20;

#endif /* OBJECT_H */
