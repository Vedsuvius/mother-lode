#ifndef PSYQ_LIBDS_H
#define PSYQ_LIBDS_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

#define DslSetloc 0x02
#define DslStop 0x08
#define DslPause 0x09
#define DslSetmode 0x0E
#define DslGetlocP 0x11
#define DslSeekL 0x15
#define DslReadN 0x06
#define DslSetfilter 0x0D
#define DslReadS 0x1B
#define DslModeSF 0x08
#define DslModeSize1 0x20
#define DslModeRT 0x40
#define DslModeSpeed 0x80
#define DslDataReady 1
#define DslComplete 2
#define DslReady 1
#define DslCdromFormat 4

typedef struct {
    u8 minute;
    u8 second;
    u8 sector;
    u8 unk3[0x1];
} DslLOC;

typedef struct {
    u8 val0;
    u8 val1;
    u8 val2;
    u8 val3;
} DslATV;

typedef struct {
    DslLOC pos;
    u32 size;
    char name[16];
} DslFILE;

typedef void (*DslCB)(u8 interrupt, u8 *result);

s32 DsInit(void);

s32 DsReadySystemMode(s32 mode);

s32 DsCommand(u8 command, u8 *parameters, DslCB callback, s32 count);

s32 DsPacket(u8 mode, DslLOC *position, u8 command, DslCB callback, s32 count);

s32 DsSync(s32 id, u8 *result);

s32 DsControl(u8 command, u8 *parameters, u8 *result);

s32 DsControlB(u8 command, u8 *parameters, u8 *result);

void DsFlush(void);

u8 DsStatus(void);

s32 DsSystemStatus(void);

s32 DsGetDiskType(void);

DslFILE *DsSearchFile(DslFILE *file, char *name);

s32 DsMix(DslATV *volume);

void DsGetSector(void *destination, s32 words);

s32 DsStartReadySystem(DslCB callback, s32 count);

void DsEndReadySystem(void);

#endif /* PSYQ_LIBDS_H */
