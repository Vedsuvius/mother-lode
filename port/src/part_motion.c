#include "part_motion.h"

#include "display.h"
#include "memory.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "symbols.h"

/* A primitive's tag has how many words follow it in its top byte, as a command's first word has the command. */
#define TOP_BYTE_SHIFT 24

static const DisplayBuffer *gGameDisplayBuffers;

/*
 * Measures the point a word of a part holds from the frame's corner: a
 * vertex's from the drawing offset the part set last, `offset_x` and
 * `offset_y`, which an offset word sets, measured from the frame's own.
 */
static void PartMotion_MeasurePoint(PartWord *word, const DRAWENV *frame, s32 *offset_x, s32 *offset_y) {
    s32 x;
    s32 y;

    if (word->kind == GPU_WORD_COMMAND || word->kind == GPU_WORD_OTHER) {
        return;
    }
    Gpu_PointOf(word->word, word->kind, &x, &y);
    if (word->kind == GPU_WORD_OFFSET) {
        *offset_x = x - frame->ofs[0];
        *offset_y = y - frame->ofs[1];
    } else if (word->kind == GPU_WORD_AREA_CORNER) {
        word->x = x - frame->clip.x;
        word->y = y - frame->clip.y;
    } else {
        word->x = x + *offset_x;
        word->y = y + *offset_y;
    }
}

/*
 * Reads a part drawn into the frame being built into `drawn`: the words of
 * its packets' commands, in the order they are linked from the first, and
 * where each word is into `where`. FALSE if they don't fit.
 */
static s32 PartMotion_Read(u32 start, u32 end, PartDrawn *drawn, u32 *where[PART_WORDS_MOST]) {
    const DRAWENV *frame = &gGameDisplayBuffers[gBufferIndex].draw;
    GpuWord kinds[PART_WORDS_MOST];
    s32 offset_x = 0;
    s32 offset_y = 0;
    u32 address = start;
    u32 *packet;
    u32 length;
    u32 i;

    drawn->count = 0;
    while (address >= start && address < end) {
        packet = Memory_HostAddress(address);
        length = *packet >> TOP_BYTE_SHIFT;
        if (drawn->count + length > PART_WORDS_MOST) {
            return FALSE;
        }
        Gpu_KindsOfWords(packet + 1, length, kinds);
        for (i = 0; i < length; i++) {
            PartWord *word = &drawn->words[drawn->count];

            word->kind = kinds[i];
            word->word = packet[1 + i];
            PartMotion_MeasurePoint(word, frame, &offset_x, &offset_y);
            where[drawn->count++] = &packet[1 + i];
        }
        address = RAM_ADDRESS | (*packet & PRIMITIVE_ADDRESS);
    }
    return TRUE;
}

/* Whether a word holds a place on the screen: a vertex's position, or a corner of the drawing area. */
static s32 PartMotion_IsPlace(GpuWord kind) {
    return kind == GPU_WORD_POSITION || kind == GPU_WORD_AREA_CORNER;
}

/* Whether a part was drawn with the same commands in two frames, which only their points tell apart. */
static s32 PartMotion_SameCommands(const PartDrawn *before, const PartDrawn *now) {
    u32 i;

    if (before->drawer != now->drawer || before->count != now->count) {
        return FALSE;
    }
    for (i = 0; i < now->count; i++) {
        if (before->words[i].kind != now->words[i].kind
            || (now->words[i].kind == GPU_WORD_COMMAND
                && before->words[i].word >> TOP_BYTE_SHIFT != now->words[i].word >> TOP_BYTE_SHIFT)) {
            return FALSE;
        }
    }
    return TRUE;
}

/*
 * Keeps beside each word of a part drawn now that holds a place, at
 * `where`, where it was in the frame before, in the word's own terms: as
 * far from where it is as it moved. Places that stayed are kept too: a
 * triangle's corner with none kept would move as its others do.
 */
static void PartMotion_KeepBefore(const PartDrawn *before, const PartDrawn *now, u32 *const where[PART_WORDS_MOST]) {
    s32 x;
    s32 y;
    u32 i;

    for (i = 0; i < now->count; i++) {
        const PartWord *then = &before->words[i];
        const PartWord *word = &now->words[i];

        if (PartMotion_IsPlace(word->kind)) {
            Gpu_PointOf(word->word, word->kind, &x, &y);
            ScreenMotion_Keep(where[i], x + then->x - word->x, y + then->y - word->y);
        }
    }
}

void PartMotion_Init(void) {
    gGameDisplayBuffers = Memory_HostAddress(Symbols_AddressOf("gDisplayBuffers"));
}

void PartMotion_Follow(PartHistory *history, u32 drawer, u32 start, u32 end) {
    PartDrawn *now = &history->frames[gFrameCount % PART_FRAMES_KEPT];
    const PartDrawn *before = &history->frames[(u16)(gFrameCount - 1) % PART_FRAMES_KEPT];
    u32 *where[PART_WORDS_MOST];

    now->frame = gFrameCount;
    now->drawer = drawer;
    if (!PartMotion_Read(start, end, now, where)) {
        now->drawer = 0; /* by no function: the frame after doesn't follow it */
        return;
    }
    if (before->frame == (u16)(gFrameCount - 1) && PartMotion_SameCommands(before, now)) {
        PartMotion_KeepBefore(before, now, where);
    }
}
