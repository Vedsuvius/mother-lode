#ifndef DISC_H
#define DISC_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"
#include "psyq/libds.h"
#include "psyq/libgpu.h"

#define DISC_READ_ARCHIVE 1
#define SECTOR_BUFFER_COUNT 20
#define READY_SYSTEM_RUNNING 2

typedef struct {
    u8 unk0[0x4];
    u32 unk4;
    u8 unk8[0x14];
} StreamEntry;

typedef struct {
    u8 step;
    u8 unk1[0x3];
    u8 command;
    u8 ready_system;
    u8 mode;
    u32 sector;
    u8 unkC[0xC];
    union { struct { RECT clut; RECT image; RECT chunk; u16 flag_bytes_left; u8 clut_destination; u8 unk33; } image; struct { u32 location; u16 flag_bytes_left; } compressed; struct { u8 *GAME_POINTER address; u16 flag_bytes_left; u16 pad1E; u16 slot; u16 id; u16 variant; } cached; struct { u16 slot; u16 bank_id; u32 spu_address; u32 header_bytes_left; u32 sample_bytes_left; u16 program_count; u8 unk2A; u8 unk2B; } sound; StreamEntry stream; u8 raw[0x1C]; } entry;
    u8 unk34[0xA];
    s16 frames;
    s32 position;
    u8 unk44[0x4];
    u8 status;
    u8 unk49[0x1F];
} DiscState;

#endif /* DISC_H */
