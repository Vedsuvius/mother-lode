/* Memory card images, in the format psx-spx documents. */
#include "memory_card.h"

#include <stdio.h>
#include <string.h>

#include "platform.h"

#define CARD_SIZE 0x20000
#define BLOCK_COUNT 16
/* Block 0 is the directory; the files have the other 15. */
#define FILE_BLOCK_COUNT (BLOCK_COUNT - 1)

/* The directory block's frames: a header, an entry for each file block, then a list of broken sectors. */
#define HEADER_FRAME 0
#define FIRST_ENTRY_FRAME 1
#define FIRST_BROKEN_SECTOR_FRAME 16
#define BROKEN_SECTOR_FRAMES 20
#define WRITE_TEST_FRAME 63
#define HEADER_MAGIC "MC"
/* Each frame of the directory ends in the XOR of its other bytes. */
#define CHECKSUM_OFFSET (MEMORY_CARD_FRAME_SIZE - 1)

/* A directory entry: its state, the file's size (in its first entry), the next block's entry, the name. */
#define ENTRY_STATE 0x00
#define ENTRY_SIZE 0x04
#define ENTRY_NEXT 0x08
#define ENTRY_NAME 0x0A
#define STATE_FIRST 0x51
#define STATE_MIDDLE 0x52
#define STATE_LAST 0x53
#define STATE_FREE 0xA0
#define NO_NEXT_BLOCK 0xFFFF
/* A broken sector entry with no sector in it. */
#define NO_BROKEN_SECTOR 0xFFFFFFFF

#define NAME_ANY_CHARACTER '?'
#define NAME_ANY_REST '*'

typedef struct Card {
    s32 present;
    u8 data[CARD_SIZE];
} Card;

static Card gCards[2];

static u8 *MemoryCard_Frame(Card *card, u32 frame) {
    return &card->data[frame * MEMORY_CARD_FRAME_SIZE];
}

static u8 *MemoryCard_Entry(Card *card, u32 entry) {
    return MemoryCard_Frame(card, FIRST_ENTRY_FRAME + entry);
}

static u32 MemoryCard_Read32(const u8 *bytes) {
    return bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (u32)bytes[3] << 24;
}

static void MemoryCard_Write32(u8 *bytes, u32 value) {
    bytes[0] = value;
    bytes[1] = value >> 8;
    bytes[2] = value >> 16;
    bytes[3] = value >> 24;
}

static u32 MemoryCard_Read16(const u8 *bytes) {
    return bytes[0] | bytes[1] << 8;
}

static void MemoryCard_Write16(u8 *bytes, u32 value) {
    bytes[0] = value;
    bytes[1] = value >> 8;
}

static void MemoryCard_SetChecksum(u8 *frame) {
    u8 checksum = 0;
    u32 i;

    for (i = 0; i < CHECKSUM_OFFSET; i++) {
        checksum ^= frame[i];
    }
    frame[CHECKSUM_OFFSET] = checksum;
}

static void MemoryCard_FormatCard(Card *card) {
    u32 i;

    memset(card->data, 0, CARD_SIZE);
    memcpy(MemoryCard_Frame(card, HEADER_FRAME), HEADER_MAGIC, strlen(HEADER_MAGIC));
    MemoryCard_SetChecksum(MemoryCard_Frame(card, HEADER_FRAME));
    for (i = 0; i < FILE_BLOCK_COUNT; i++) {
        u8 *entry = MemoryCard_Entry(card, i);

        entry[ENTRY_STATE] = STATE_FREE;
        MemoryCard_Write16(&entry[ENTRY_NEXT], NO_NEXT_BLOCK);
        MemoryCard_SetChecksum(entry);
    }
    for (i = 0; i < BROKEN_SECTOR_FRAMES; i++) {
        u8 *frame = MemoryCard_Frame(card, FIRST_BROKEN_SECTOR_FRAME + i);

        MemoryCard_Write32(&frame[ENTRY_STATE], NO_BROKEN_SECTOR);
        MemoryCard_Write16(&frame[ENTRY_NEXT], NO_NEXT_BLOCK);
        MemoryCard_SetChecksum(frame);
    }
    memcpy(MemoryCard_Frame(card, WRITE_TEST_FRAME), MemoryCard_Frame(card, HEADER_FRAME), MEMORY_CARD_FRAME_SIZE);
}

void MemoryCard_Init(void) {
    Card *card = &gCards[MEMORY_CARD_PORT_1];

    card->present = TRUE;
    MemoryCard_FormatCard(card);
}

s32 MemoryCard_LoadImage(u32 port, const char *path) {
    FILE *file = Platform_OpenFile(path, "rb");
    s32 loaded;

    if (file == NULL) {
        return FALSE;
    }
    loaded = fread(gCards[port].data, CARD_SIZE, 1, file) == 1;
    fclose(file);
    return loaded;
}

s32 MemoryCard_IsPresent(u32 port) {
    return gCards[port].present;
}

s32 MemoryCard_IsFormatted(u32 port) {
    return memcmp(MemoryCard_Frame(&gCards[port], HEADER_FRAME), HEADER_MAGIC, strlen(HEADER_MAGIC)) == 0;
}

void MemoryCard_Format(u32 port) {
    MemoryCard_FormatCard(&gCards[port]);
}

static s32 MemoryCard_NameMatches(const char *name, const char *pattern) {
    u32 i;

    for (i = 0; i < MEMORY_CARD_NAME_SIZE; i++) {
        if (pattern[i] == NAME_ANY_REST) {
            return TRUE;
        }
        if (pattern[i] != NAME_ANY_CHARACTER && pattern[i] != name[i]) {
            return FALSE;
        }
        if (pattern[i] == '\0') {
            return TRUE;
        }
    }
    return TRUE;
}

s32 MemoryCard_FindFile(u32 port, const char *pattern, u32 *entry, MemoryCardFile *file) {
    Card *card = &gCards[port];

    for (; *entry < FILE_BLOCK_COUNT; (*entry)++) {
        const u8 *found = MemoryCard_Entry(card, *entry);

        if (found[ENTRY_STATE] != STATE_FIRST) {
            continue;
        }
        memcpy(file->name, &found[ENTRY_NAME], MEMORY_CARD_NAME_SIZE - 1);
        file->name[MEMORY_CARD_NAME_SIZE - 1] = '\0';
        if (MemoryCard_NameMatches(file->name, pattern)) {
            file->size = MemoryCard_Read32(&found[ENTRY_SIZE]);
            file->first_block = *entry;
            (*entry)++;
            return TRUE;
        }
    }
    return FALSE;
}

/* The state of block `index` of a file of `blocks` blocks: its first, its last, or one between. */
static u8 MemoryCard_ChainState(u32 index, u32 blocks) {
    if (index == 0) {
        return STATE_FIRST;
    }
    return index == blocks - 1 ? STATE_LAST : STATE_MIDDLE;
}

s32 MemoryCard_CreateFile(u32 port, const char *name, u32 blocks) {
    Card *card = &gCards[port];
    u32 free_entries[FILE_BLOCK_COUNT];
    u32 free_count = 0;
    u32 entry = 0;
    MemoryCardFile existing;
    u32 i;

    if (blocks == 0 || MemoryCard_FindFile(port, name, &entry, &existing)) {
        return FALSE;
    }
    for (i = 0; i < FILE_BLOCK_COUNT && free_count < blocks; i++) {
        if (MemoryCard_Entry(card, i)[ENTRY_STATE] == STATE_FREE) {
            free_entries[free_count++] = i;
        }
    }
    if (free_count < blocks) {
        return FALSE;
    }

    for (i = 0; i < blocks; i++) {
        u8 *used = MemoryCard_Entry(card, free_entries[i]);

        memset(used, 0, MEMORY_CARD_FRAME_SIZE);
        used[ENTRY_STATE] = MemoryCard_ChainState(i, blocks);
        MemoryCard_Write16(&used[ENTRY_NEXT], i == blocks - 1 ? NO_NEXT_BLOCK : free_entries[i + 1]);
        if (i == 0) {
            MemoryCard_Write32(&used[ENTRY_SIZE], blocks * MEMORY_CARD_BLOCK_SIZE);
            strncpy((char *)&used[ENTRY_NAME], name, MEMORY_CARD_NAME_SIZE - 1);
        }
        MemoryCard_SetChecksum(used);
        /* Entry n is for block n + 1. Its data starts empty, so that a file made where one was deleted holds none of it. */
        memset(&card->data[(free_entries[i] + 1) * MEMORY_CARD_BLOCK_SIZE], 0, MEMORY_CARD_BLOCK_SIZE);
    }
    return TRUE;
}

void MemoryCard_DeleteFile(u32 port, const char *name) {
    Card *card = &gCards[port];
    u32 entry = 0;
    MemoryCardFile file;

    if (!MemoryCard_FindFile(port, name, &entry, &file)) {
        return;
    }
    for (entry = file.first_block; entry < FILE_BLOCK_COUNT;) {
        u8 *freed = MemoryCard_Entry(card, entry);

        entry = MemoryCard_Read16(&freed[ENTRY_NEXT]);
        memset(freed, 0, MEMORY_CARD_FRAME_SIZE);
        freed[ENTRY_STATE] = STATE_FREE;
        MemoryCard_Write16(&freed[ENTRY_NEXT], NO_NEXT_BLOCK);
        MemoryCard_SetChecksum(freed);
    }
}

/*
 * Where in the card a byte of a file is: through the chain of its blocks'
 * entries to the block it is in. Returns NULL past the file's end.
 */
static u8 *MemoryCard_FileByte(Card *card, const MemoryCardFile *file, u32 offset) {
    u32 entry = file->first_block;
    u32 i;

    if (offset >= file->size) {
        return NULL;
    }
    for (i = 0; i < offset / MEMORY_CARD_BLOCK_SIZE; i++) {
        entry = MemoryCard_Read16(&MemoryCard_Entry(card, entry)[ENTRY_NEXT]);
        if (entry >= FILE_BLOCK_COUNT) {
            return NULL;
        }
    }
    /* Entry n is for block n + 1. */
    return &card->data[(entry + 1) * MEMORY_CARD_BLOCK_SIZE + offset % MEMORY_CARD_BLOCK_SIZE];
}

u32 MemoryCard_Read(u32 port, const MemoryCardFile *file, u32 offset, void *buffer, u32 size) {
    u8 *output = buffer;
    u32 done;

    for (done = 0; done < size; done++) {
        const u8 *byte = MemoryCard_FileByte(&gCards[port], file, offset + done);

        if (byte == NULL) {
            break;
        }
        output[done] = *byte;
    }
    return done;
}

u32 MemoryCard_Write(u32 port, const MemoryCardFile *file, u32 offset, const void *buffer, u32 size) {
    const u8 *input = buffer;
    u32 done;

    for (done = 0; done < size; done++) {
        u8 *byte = MemoryCard_FileByte(&gCards[port], file, offset + done);

        if (byte == NULL) {
            break;
        }
        *byte = input[done];
    }
    return done;
}
