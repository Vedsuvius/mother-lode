#ifndef PSYQ_LIBAPI_H
#define PSYQ_LIBAPI_H

/*
 * What the port reads and writes of the game's data, laid out as it is in
 * the PS1's memory. A part the port has no use for is unkXX, by its offset.
 */

#include "common.h"

#define RCntCNT2 0xF2000002
#define RCntMdINTR 0x1000
#define HwCARD 0xF0000011
#define SwCARD 0xF4000001
#define EvSpINT 0x0002
#define EvSpIOE 0x0004
#define EvSpTIMOUT 0x0100
#define EvSpNEW 0x2000
#define EvSpERROR 0x8000
#define EvMdINTR 0x1000
#define O_CREAT 0x0200
#define O_NOWAIT 0x8000

struct DIRENTRY {
    char name[20];
    u8 unk14[0x4];
    s32 size;
    u8 unk1C[0x4];
    s32 head;
    u8 unk24[0x4];
};

void InitHeap(u32 *heap, u32 size);

void EnterCriticalSection(void);

void ExitCriticalSection(void);

s32 OpenTh(void (*entry)(void), u32 stack_pointer, u32 global_pointer);

s32 ChangeTh(s32 thread);

s32 CloseTh(s32 thread);

s32 OpenEvent(u32 descriptor, s32 spec, s32 mode, void (*handler)(void));

void DeliverEvent(u32 descriptor, s32 spec);

s32 EnableEvent(s32 event);

s32 DisableEvent(s32 event);

s32 SetRCnt(u32 counter, u16 target, s32 mode);

s32 StartRCnt(u32 counter);

s32 StopRCnt(u32 counter);

s32 TestEvent(s32 event);

s32 WaitEvent(s32 event);

s32 open(char *name, s32 mode);

s32 read(s32 fd, void *buffer, s32 size);

s32 write(s32 fd, void *buffer, s32 size);

s32 close(s32 fd);

struct DIRENTRY *firstfile(char *name, struct DIRENTRY *entry);

struct DIRENTRY *nextfile(struct DIRENTRY *entry);

void InitCARD(s32 shared);

s32 StartCARD(void);

void _bu_init(void);

s32 _card_info(s32 channel);

s32 _card_load(s32 channel);

s32 _card_clear(s32 channel);

s32 _card_format(s32 channel);

#endif /* PSYQ_LIBAPI_H */
