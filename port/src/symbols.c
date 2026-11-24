#include "symbols.h"

#include <string.h>

#include "port.h"

const Symbol *Symbols_AtOrBefore(u32 address) {
    u32 low = 0;
    u32 high = gSymbolCount;

    /* Find the first symbol after the address; the one before it is the answer. */
    while (low < high) {
        u32 middle = (low + high) / 2;

        if (gSymbols[middle].address <= address) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low == 0 ? NULL : &gSymbols[low - 1];
}

u32 Symbols_AddressOf(const char *name) {
    u32 i;

    for (i = 0; i < gSymbolCount; i++) {
        if (strcmp(gSymbols[i].name, name) == 0) {
            return gSymbols[i].address;
        }
    }
    Port_Fatal("no symbol is named %s", name);
}
