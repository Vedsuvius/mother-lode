/*
 * The port's replacements for libds, Sony's CD library. Commands wait in a
 * queue and run one at a time from the CD interrupt, each calling its
 * callback when done, as libds runs them; the "ready system" passes each
 * sector the drive reads to a callback, which takes it with DsGetSector.
 */
#include "psyq/libds.h"

#include <stdio.h>
#include <string.h>

#include "cd_audio.h"
#include "cd_drive.h"
#include "disc_image.h"
#include "interrupts.h"
#include "kernel_memory.h"

/* libds keeps up to 8 commands waiting. */
#define QUEUE_LENGTH 8
/* How many parameter bytes each command takes: a position for Setloc, two for Setfilter, one for Setmode. */
#define POSITION_SIZE 3
#define FILTER_SIZE 2
#define MODE_SIZE 1
#define PARAMETERS_MAX 4
/* A sector's header and subheader, which the drive can send before its data. */
#define SECTOR_HEADER_SIZE 12
/* DsMix's full volume. */
#define FULL_MIX 0x80

/* What DsSync and DsSystemStatus give while commands are waiting; the game only tests for the others. */
#define SYNC_BUSY 0
#define SYSTEM_BUSY 2

typedef struct QueuedCommand {
    u8 command;
    u8 parameters[PARAMETERS_MAX];
    DslCB callback; /* NULL for the commands a packet sets up its last one with */
} QueuedCommand;

/* The callbacks are given the results in RAM, where they can reach them. */
#define COMMAND_RESULT ((u8 *)KERNEL_CD_COMMAND_RESULT)
#define SECTOR_RESULT ((u8 *)KERNEL_CD_SECTOR_RESULT)

static QueuedCommand gQueue[QUEUE_LENGTH];
static u32 gQueueCount;
static s32 gLastId;
static DslCB gReadyCallback;

static u32 Libds_ParameterCount(u8 command) {
    switch (command) {
    case DslSetloc:
        return POSITION_SIZE;
    case DslSetfilter:
        return FILTER_SIZE;
    case DslSetmode:
        return MODE_SIZE;
    }
    return 0;
}

/* The CD interrupt: runs the first command waiting, and asks for itself again while more wait. */
static void Libds_OnCommand(void) {
    QueuedCommand command;
    u8 interrupt;

    if (gQueueCount == 0) {
        return;
    }
    command = gQueue[0];
    memmove(&gQueue[0], &gQueue[1], --gQueueCount * sizeof(gQueue[0]));
    interrupt = CdDrive_Run(command.command, command.parameters, COMMAND_RESULT);
    if (command.callback != NULL) {
        command.callback(interrupt, COMMAND_RESULT);
    }
    if (gQueueCount > 0) {
        Interrupts_Request(INTERRUPT_CD_COMMAND);
    }
}

static void Libds_Enqueue(u8 command, const u8 *parameters, DslCB callback) {
    QueuedCommand *queued = &gQueue[gQueueCount++];

    queued->command = command;
    memset(queued->parameters, 0, sizeof(queued->parameters));
    if (parameters != NULL) {
        memcpy(queued->parameters, parameters, Libds_ParameterCount(command));
    }
    queued->callback = callback;
    Interrupts_Request(INTERRUPT_CD_COMMAND);
}

/*
 * The ready system's part of the drive's interrupt: tells the callback a
 * sector has arrived. When the drive sends headers, libds reads the header
 * first, to know where the sector is (DsLastPos), so the callback reads only
 * the data.
 */
static void Libds_OnSector(void) {
    u8 header[SECTOR_HEADER_SIZE];

    if (CdDrive_SendsHeaders()) {
        CdDrive_ReadSector(header, sizeof(header));
    }
    if (gReadyCallback != NULL) {
        memset(SECTOR_RESULT, 0, CD_RESULT_SIZE);
        SECTOR_RESULT[0] = CdDrive_Status();
        gReadyCallback(DslDataReady, SECTOR_RESULT);
    }
}

s32 DsInit(void) {
    CdDrive_Init();
    /* As libcd's initialisation sets it: each channel to its own speaker, at full volume. */
    CdAudio_SetMix(FULL_MIX, 0, FULL_MIX, 0);
    CdDrive_SetSectorHandler(Libds_OnSector);
    Interrupts_SetHandler(INTERRUPT_CD_COMMAND, Libds_OnCommand);
    gQueueCount = 0;
    gReadyCallback = NULL;
    return 1;
}

s32 DsReadySystemMode(s32 mode) {
    /* The mode chooses how libds itself takes sectors from the drive, which the port does its own way. */
    return 0;
}

/* Queues a command; returns its ID, or 0 if the queue is full. `count` is how often to retry it, and the port's commands don't fail. */
s32 DsCommand(u8 command, u8 *parameters, DslCB callback, s32 count) {
    if (gQueueCount == QUEUE_LENGTH) {
        return 0;
    }
    Libds_Enqueue(command, parameters, callback);
    return ++gLastId;
}

/* Queues setting the mode and position, then a command, as one; the callback is the last command's. */
s32 DsPacket(u8 mode, DslLOC *position, u8 command, DslCB callback, s32 count) {
    if (gQueueCount + 3 > QUEUE_LENGTH) {
        return 0;
    }
    Libds_Enqueue(DslSetmode, &mode, NULL);
    Libds_Enqueue(DslSetloc, (u8 *)position, NULL);
    Libds_Enqueue(command, NULL, callback);
    return ++gLastId;
}

/* Whether every command queued has run; `id` picks one, but the game only asks after them all. */
s32 DsSync(s32 id, u8 *result) {
    if (gQueueCount > 0) {
        return SYNC_BUSY;
    }
    if (result != NULL) {
        memcpy(result, COMMAND_RESULT, CD_RESULT_SIZE);
    }
    return DslComplete;
}

/* Runs a command at once, if none is waiting; returns 0 if it couldn't. */
s32 DsControl(u8 command, u8 *parameters, u8 *result) {
    u8 own_result[CD_RESULT_SIZE];

    if (gQueueCount > 0) {
        return 0;
    }
    CdDrive_Run(command, parameters, result != NULL ? result : own_result);
    return 1;
}

s32 DsControlB(u8 command, u8 *parameters, u8 *result) {
    return DsControl(command, parameters, result);
}

void DsFlush(void) {
    gQueueCount = 0;
}

u8 DsStatus(void) {
    return CdDrive_Status();
}

s32 DsSystemStatus(void) {
    return gQueueCount == 0 ? DslReady : SYSTEM_BUSY;
}

s32 DsGetDiskType(void) {
    return DslCdromFormat;
}

DslFILE *DsSearchFile(DslFILE *file, char *name) {
    u32 lba;
    u32 size;

    if (!DiscImage_FindFile(name, &lba, &size)) {
        return NULL;
    }
    CdDrive_LbaToPosition(lba, (u8 *)&file->pos);
    file->size = size;
    snprintf(file->name, sizeof(file->name), "%s", name);
    return file;
}

/* Sets how loud each of the disc's audio channels is in each speaker. */
s32 DsMix(DslATV *volume) {
    CdAudio_SetMix(volume->val0, volume->val1, volume->val2, volume->val3);
    return 0;
}

void DsGetSector(void *destination, s32 words) {
    CdDrive_ReadSector(destination, words * sizeof(u32));
}

s32 DsStartReadySystem(DslCB callback, s32 count) {
    gReadyCallback = callback;
    return 1;
}

void DsEndReadySystem(void) {
    gReadyCallback = NULL;
}
