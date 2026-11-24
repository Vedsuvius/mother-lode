/*
 * The port's replacements for libcard and the BIOS's memory card device,
 * on the cards in memory_card.c. Operations report how they ended with the
 * card events, from the card's interrupt as on the PS1: the "software"
 * events for the BIOS's operations, the "hardware" ones for the card's own.
 *
 * Starting the card system only sets up the card hardware's interrupt
 * handling on the PS1, which the port has no need of.
 */
#include "psyq/libapi.h"

#include <string.h>

#include "interrupts.h"
#include "memory_card.h"
#include "port.h"
#include "psyq/replacements.h"

/* The card events waiting for the card's interrupt. */
#define PENDING_EVENTS_MAX 4

/* A file on a card is named "buPS:NAME", P the port's digit and S the slot's. */
#define DEVICE_PREFIX "bu"
#define DEVICE_PORT_OFFSET 2
#define DEVICE_NAME_LENGTH 5
#define DEVICE_SEPARATOR ':'

/* libcard's channels have the port in their high nibble. */
#define CHANNEL_PORT_SHIFT 4

/* open's modes: with O_CREAT, the new file's size in blocks is above this. */
#define CREATE_BLOCKS_SHIFT 16

/* The BIOS's file numbers for cards come after its own; what its file functions return when they fail. */
#define FIRST_FILE 2
#define FILE_COUNT 4
#define FAILED -1

typedef struct OpenFile {
    s32 in_use;
    u32 port;
    MemoryCardFile file;
    u32 position;
    s32 no_wait;
} OpenFile;

typedef struct PendingEvent {
    u32 descriptor;
    s32 spec;
} PendingEvent;

/* A card is new until something clears it: the hardware has a flag for a card just put in. */
static s32 gCardIsNew[2] = {TRUE, TRUE};
static OpenFile gFiles[FILE_COUNT];
static PendingEvent gPendingEvents[PENDING_EVENTS_MAX];
static u32 gPendingEventCount;

/* The search firstfile starts and nextfile carries on. */
static char gSearchPattern[MEMORY_CARD_NAME_SIZE];
static u32 gSearchPort;
static u32 gSearchEntry;

static void Libcard_OnInterrupt(void) {
    u32 i;

    for (i = 0; i < gPendingEventCount; i++) {
        DeliverEvent(gPendingEvents[i].descriptor, gPendingEvents[i].spec);
    }
    gPendingEventCount = 0;
}

static void Libcard_Report(u32 descriptor, s32 spec) {
    if (gPendingEventCount == PENDING_EVENTS_MAX) {
        Port_Fatal("more card events at once than the port keeps");
    }
    gPendingEvents[gPendingEventCount].descriptor = descriptor;
    gPendingEvents[gPendingEventCount].spec = spec;
    gPendingEventCount++;
    Interrupts_Request(INTERRUPT_MEMORY_CARD);
}

void Libcard_Init(void) {
    MemoryCard_Init();
    Interrupts_SetHandler(INTERRUPT_MEMORY_CARD, Libcard_OnInterrupt);
}

void InitCARD(s32 shared) {
}

s32 StartCARD(void) {
    return 1;
}

void _bu_init(void) {
}

/* Reads the card's state: whether it is there, and whether it is new. */
s32 _card_info(s32 channel) {
    u32 port = channel >> CHANNEL_PORT_SHIFT;

    if (!MemoryCard_IsPresent(port)) {
        Libcard_Report(SwCARD, EvSpTIMOUT);
    } else if (gCardIsNew[port]) {
        Libcard_Report(SwCARD, EvSpNEW);
    } else {
        Libcard_Report(SwCARD, EvSpIOE);
    }
    return 1;
}

/*
 * Reads the card's directory, for the BIOS's file functions. Which event an
 * unformatted card gives here isn't known: the port guesses an error.
 */
s32 _card_load(s32 channel) {
    u32 port = channel >> CHANNEL_PORT_SHIFT;

    if (!MemoryCard_IsPresent(port)) {
        Libcard_Report(SwCARD, EvSpTIMOUT);
    } else if (gCardIsNew[port]) {
        Libcard_Report(SwCARD, EvSpNEW);
    } else if (!MemoryCard_IsFormatted(port)) {
        Libcard_Report(SwCARD, EvSpERROR);
    } else {
        Libcard_Report(SwCARD, EvSpIOE);
    }
    return 1;
}

/* Clears the flag that says the card is new. */
s32 _card_clear(s32 channel) {
    u32 port = channel >> CHANNEL_PORT_SHIFT;

    if (!MemoryCard_IsPresent(port)) {
        Libcard_Report(HwCARD, EvSpTIMOUT);
    } else {
        gCardIsNew[port] = FALSE;
        Libcard_Report(HwCARD, EvSpIOE);
    }
    return 1;
}

s32 _card_format(s32 channel) {
    u32 port = channel >> CHANNEL_PORT_SHIFT;

    if (!MemoryCard_IsPresent(port)) {
        return 0;
    }
    MemoryCard_Format(port);
    gCardIsNew[port] = FALSE;
    return 1;
}

/* The port a "buPS:NAME" path names, and its name; FALSE if it isn't one. */
static s32 Libcard_ParsePath(const char *path, u32 *port, const char **name) {
    if (strncmp(path, DEVICE_PREFIX, strlen(DEVICE_PREFIX)) != 0 || path[DEVICE_NAME_LENGTH - 1] != DEVICE_SEPARATOR) {
        return FALSE;
    }
    *port = path[DEVICE_PORT_OFFSET] - '0';
    *name = &path[DEVICE_NAME_LENGTH];
    return *port <= MEMORY_CARD_PORT_2 && MemoryCard_IsPresent(*port) && MemoryCard_IsFormatted(*port);
}

static s32 Libcard_FreeFile(void) {
    s32 i;

    for (i = 0; i < FILE_COUNT; i++) {
        if (!gFiles[i].in_use) {
            return i;
        }
    }
    return FAILED;
}

static OpenFile *Libcard_File(s32 fd) {
    u32 index = fd - FIRST_FILE;

    if (index >= FILE_COUNT || !gFiles[index].in_use) {
        return NULL;
    }
    return &gFiles[index];
}

s32 Libcard_Open(char *name, s32 mode) {
    u32 port;
    const char *file_name;
    s32 index = Libcard_FreeFile();
    OpenFile *file;
    u32 entry = 0;

    if (!Libcard_ParsePath(name, &port, &file_name) || index == FAILED) {
        return FAILED;
    }
    if ((mode & O_CREAT) && !MemoryCard_CreateFile(port, file_name, (u32)mode >> CREATE_BLOCKS_SHIFT)) {
        return FAILED;
    }
    file = &gFiles[index];
    if (!MemoryCard_FindFile(port, file_name, &entry, &file->file)) {
        return FAILED;
    }
    file->in_use = TRUE;
    file->port = port;
    file->position = 0;
    file->no_wait = mode & O_NOWAIT;
    return FIRST_FILE + index;
}

/* Reads or writes at once; with O_NOWAIT the card's interrupt then reports it done. */
s32 Libcard_Read(s32 fd, void *buffer, s32 size) {
    OpenFile *file = Libcard_File(fd);
    u32 count;

    if (file == NULL) {
        return FAILED;
    }
    count = MemoryCard_Read(file->port, &file->file, file->position, buffer, size);
    file->position += count;
    if (file->no_wait) {
        Libcard_Report(SwCARD, EvSpIOE);
    }
    return count;
}

s32 Libcard_Write(s32 fd, void *buffer, s32 size) {
    OpenFile *file = Libcard_File(fd);
    u32 count;

    if (file == NULL) {
        return FAILED;
    }
    count = MemoryCard_Write(file->port, &file->file, file->position, buffer, size);
    file->position += count;
    if (file->no_wait) {
        Libcard_Report(SwCARD, EvSpIOE);
    }
    return count;
}

s32 Libcard_Close(s32 fd) {
    OpenFile *file = Libcard_File(fd);

    if (file == NULL) {
        return FAILED;
    }
    file->in_use = FALSE;
    return fd;
}

/* Fills in a directory entry; the game reads only the name and size. */
static struct DIRENTRY *Libcard_NextMatch(struct DIRENTRY *entry) {
    MemoryCardFile file;

    if (!MemoryCard_FindFile(gSearchPort, gSearchPattern, &gSearchEntry, &file)) {
        return NULL;
    }
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->name, file.name, sizeof(entry->name));
    entry->size = file.size;
    entry->head = file.first_block;
    return entry;
}

struct DIRENTRY *firstfile(char *name, struct DIRENTRY *entry) {
    const char *pattern;

    if (!Libcard_ParsePath(name, &gSearchPort, &pattern)) {
        return NULL;
    }
    strncpy(gSearchPattern, pattern, sizeof(gSearchPattern) - 1);
    gSearchEntry = 0;
    return Libcard_NextMatch(entry);
}

struct DIRENTRY *nextfile(struct DIRENTRY *entry) {
    return Libcard_NextMatch(entry);
}
