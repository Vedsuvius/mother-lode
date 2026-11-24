#include "precision.h"

#include <stdint.h>

#include "memory.h"

/* A record for each word of RAM and of the scratchpad. */
static PreciseVertex gRamRecords[RAM_SIZE / sizeof(u32)];
static PreciseVertex gScratchpadRecords[SCRATCHPAD_SIZE / sizeof(u32)];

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

/* Where the record beside a word of memory is kept, or NULL for an address outside RAM and the scratchpad. */
static PreciseVertex *Precision_Slot(const u32 *word) {
    uintptr_t address = (uintptr_t)word;

    if (Memory_IsRam(address)) {
        return &gRamRecords[(address - RAM_ADDRESS) / sizeof(u32)];
    }
    if (address - SCRATCHPAD_ADDRESS < SCRATCHPAD_SIZE) {
        return &gScratchpadRecords[(address - SCRATCHPAD_ADDRESS) / sizeof(u32)];
    }
    return NULL;
}

const PreciseVertex *Precision_InMemory(const u32 *word) {
    PreciseVertex *slot = Precision_Slot(word);

    return slot != NULL ? Precision_For(slot, *word) : NULL;
}

void Precision_SetInMemory(const u32 *word, const PreciseVertex *vertex) {
    PreciseVertex *slot = Precision_Slot(word);

    if (slot != NULL) {
        Precision_Copy(slot, vertex);
    }
}

/* As sw does, a record already beside `to` is left when `from` has none: it isn't for the new word. */
void Precision_CopyWord(u32 *to, const u32 *from) {
    const PreciseVertex *vertex = Precision_InMemory(from);

    *to = *from;
    if (vertex != NULL) {
        Precision_SetInMemory(to, vertex);
    }
}
