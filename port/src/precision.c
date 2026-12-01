#include "precision.h"

#include <stdint.h>

#include "memory.h"

/* The words records can be kept beside: RAM's, then the scratchpad's, then those of the port's own memory. */
#define RAM_WORDS (RAM_SIZE / sizeof(u32))
#define SCRATCHPAD_WORDS (SCRATCHPAD_SIZE / sizeof(u32))
#define PORT_MEMORY_WORDS (PORT_MEMORY_SIZE / sizeof(u32))
#define WORD_COUNT (RAM_WORDS + SCRATCHPAD_WORDS + PORT_MEMORY_WORDS)
/* Where no record can be kept. */
#define NO_WORD UINT32_MAX

static PreciseVertex gRecords[WORD_COUNT];
/*
 * A bit for each word, set once a record has been kept beside it. Most
 * words never have one, and this is much quicker to read than their
 * records, which are large and far apart.
 */
static u8 gWordsKept[WORD_COUNT / 8];

const PreciseVertex *Precision_For(const PreciseVertex *vertex, u32 word) {
    return vertex != NULL && vertex->valid && vertex->word == word ? vertex : NULL;
}

void Precision_Copy(PreciseVertex *to, const PreciseVertex *from) {
    if (from != NULL) {
        *to = *from;
    } else {
        to->valid = FALSE;
    }
}

/* Which word of the PS1's memory a host address is, or NO_WORD for one outside it. */
static u32 Precision_WordIndex(const u32 *word) {
    uintptr_t address = (uintptr_t)word;

    if (Memory_IsRam(address)) {
        return (address - RAM_ADDRESS) / sizeof(u32);
    }
    if (address - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE) {
        return RAM_WORDS + (address - SCRATCHPAD_ADDRESS) / sizeof(u32);
    }
    if (Memory_IsPortMemory(address)) {
        return RAM_WORDS + SCRATCHPAD_WORDS + (address - PORT_MEMORY_ADDRESS) / sizeof(u32);
    }
    return NO_WORD;
}

static s32 Precision_WasKept(u32 index) {
    return (gWordsKept[index / 8] >> (index % 8)) & 1;
}

static void Precision_MarkKept(u32 index) {
    gWordsKept[index / 8] |= 1 << (index % 8);
}

const PreciseVertex *Precision_InMemory(const u32 *word) {
    u32 index = Precision_WordIndex(word);

    if (index == NO_WORD || !Precision_WasKept(index)) {
        return NULL;
    }
    return Precision_For(&gRecords[index], *word);
}

void Precision_SetInMemory(const u32 *word, const PreciseVertex *vertex) {
    u32 index = Precision_WordIndex(word);

    if (index == NO_WORD) {
        return;
    }
    if (vertex != NULL) {
        Precision_MarkKept(index);
    } else if (!Precision_WasKept(index)) {
        /* There is no record to forget. */
        return;
    }
    Precision_Copy(&gRecords[index], vertex);
}

const u8 *Precision_WordsKept(void) {
    return gWordsKept;
}

/* As sw does, a record already beside `to` is left when `from` has none: it isn't for the new word. */
void Precision_CopyWord(u32 *to, const u32 *from) {
    const PreciseVertex *vertex = Precision_InMemory(from);

    *to = *from;
    if (vertex != NULL) {
        Precision_SetInMemory(to, vertex);
    }
}
