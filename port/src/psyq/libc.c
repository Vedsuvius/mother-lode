/*
 * The port's replacements for the C library functions the BIOS provides that
 * the game's stage overlays call. They do what the BIOS's versions do,
 * including what those do with bad arguments.
 */
#include <string.h>

#include "psyq/replacements.h"

/* The BIOS's random numbers: a linear congruential generator, giving bits 16 to 30 of each new seed. */
#define RANDOM_MULTIPLIER 0x41C64E6D
#define RANDOM_INCREMENT 12345
#define RANDOM_RESULT_SHIFT 16
#define RANDOM_RESULT_MASK 0x7FFF

/*
 * The BIOS keeps the seed at 0x9010 in RAM. What it holds when the game
 * starts isn't documented, so 0 is a guess. The game can't set it: its
 * executable doesn't include srand.
 */
static u32 gRandomSeed;

void *Libc_Memset(u8 *destination, s32 fill_byte, s32 length) {
    if (destination == NULL || length <= 0) {
        return NULL;
    }
    memset(destination, fill_byte, length);
    return destination;
}

s32 Libc_Rand(void) {
    gRandomSeed = gRandomSeed * RANDOM_MULTIPLIER + RANDOM_INCREMENT;
    return (gRandomSeed >> RANDOM_RESULT_SHIFT) & RANDOM_RESULT_MASK;
}
