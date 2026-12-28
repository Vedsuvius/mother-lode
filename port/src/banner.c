#include "banner.h"

#include "bridge.h"
#include "memory.h"
#include "native.h"
#include "part_motion.h"
#include "scratchpad.h"

/* The game's func_8003B9CC, which moves the banner's letters and draws them. */
#define DRAW_BANNER 0x8003B9CC

/* The most letters a banner has: the room the game's D_8009DF50 has for them. */
#define LETTERS_MOST 32

/* What the game draws before the letters: a primitive that sets their texture page. */
#define TEXTURE_PAGE_BYTES (2 * sizeof(u32))

/* A letter as drawn: a sprite's tag, colour, position, texture corner and size. */
#define LETTER_BYTES (5 * sizeof(u32))

/*
 * Each letter is followed by itself: one becomes solid as it lands, which
 * changes its command, and the others still flying are to be followed
 * through that frame.
 */
static PartHistory gLetters[LETTERS_MOST];

static void Banner_Draw(void) {
    u32 start = Memory_GameAddress(gNextPrimitive);
    u32 end;
    u32 letter;
    u32 index = 0;

    Bridge_CallReplaced(DRAW_BANNER);
    end = Memory_GameAddress(gNextPrimitive);
    for (letter = start + TEXTURE_PAGE_BYTES; letter < end && index < LETTERS_MOST; letter += LETTER_BYTES) {
        PartMotion_Follow(&gLetters[index++], DRAW_BANNER, letter, letter + LETTER_BYTES);
    }
}

void Banner_Init(void) {
    Native_Register(DRAW_BANNER, NATIVE_FUNCTION(Banner_Draw));
}
