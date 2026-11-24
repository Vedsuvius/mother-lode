#ifndef CHECKSUM_H
#define CHECKSUM_H

#include "common.h"

/*
 * A 32-bit FNV-1a checksum, by which the port knows the game's code and
 * pictures when it sees them without holding a copy of them.
 */
#define CHECKSUM_START 0x811C9DC5u
#define CHECKSUM_PRIME 0x01000193u

static inline u32 Checksum_Add(u32 checksum, u8 byte) {
    return (checksum ^ byte) * CHECKSUM_PRIME;
}

#endif /* CHECKSUM_H */
