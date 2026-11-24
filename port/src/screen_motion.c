#include "screen_motion.h"

#include <stdint.h>

#include "memory.h"

/*
 * The most points corners are placed about in a frame: a glow has one, and
 * the busiest fights show a few dozen. A guess at more than enough.
 */
#define POINTS_MOST 1024

typedef enum RecordKind {
    RECORD_MOVED,    /* a corner that was at `before` in the frame before */
    RECORD_GONE,     /* the same, gone from this frame: it is only drawn between frames, as it goes */
    RECORD_ABOUT,    /* a corner placed about a point, `about`, which was `before` from its place about it now */
    RECORD_COLOR,    /* a packet's colour, which was color_before in the frame before */
    RECORD_DISSOLVES /* a primitive of a frame that draws the picture the frame before left again over itself */
} RecordKind;

typedef struct ScreenMotionRecord {
    u32 word;  /* the word it was kept for */
    u32 frame; /* the ordering table it was kept for, counting from 1 */
    u8 kind;   /* a RecordKind */
    u16 about; /* the point, counting from 1 */
    union {
        struct {
            s16 x;
            s16 y;
        } before;
        u32 color_before;
    };
} ScreenMotionRecord;

/* A record for each word of RAM, where the game builds its packets. */
static ScreenMotionRecord gRecords[RAM_SIZE / sizeof(u32)];
/* The ordering table being built, counting from 1, so that no record starts out counting. */
static u32 gFrame = 1;
/* The points corners of the ordering table being built are placed about. */
static PreciseVertex gPoints[POINTS_MOST];
static u32 gPointCount;

/* The record beside a word of RAM, or NULL for a word outside it. */
static ScreenMotionRecord *ScreenMotion_Slot(const u32 *word) {
    uintptr_t address = (uintptr_t)word;

    return Memory_IsRam(address) ? &gRecords[(address - RAM_ADDRESS) / sizeof(u32)] : NULL;
}

/* The record beside a word, if it was kept for the word there now and the ordering table being built. */
static const ScreenMotionRecord *ScreenMotion_Find(const u32 *word) {
    const ScreenMotionRecord *record = ScreenMotion_Slot(word);

    return record != NULL && record->frame == gFrame && record->word == *word ? record : NULL;
}

/* Starts a record of a kind beside a word, for the word there now; NULL for a word outside RAM. */
static ScreenMotionRecord *ScreenMotion_Start(const u32 *word, RecordKind kind) {
    ScreenMotionRecord *record = ScreenMotion_Slot(word);

    if (record != NULL) {
        record->word = *word;
        record->frame = gFrame;
        record->kind = kind;
    }
    return record;
}

static void ScreenMotion_KeepMoved(const u32 *word, RecordKind kind, s32 before_x, s32 before_y) {
    ScreenMotionRecord *record = ScreenMotion_Start(word, kind);

    if (record != NULL) {
        record->before.x = before_x;
        record->before.y = before_y;
    }
}

void ScreenMotion_Keep(const u32 *word, s32 before_x, s32 before_y) {
    ScreenMotion_KeepMoved(word, RECORD_MOVED, before_x, before_y);
}

void ScreenMotion_KeepGone(const u32 *word, s32 before_x, s32 before_y) {
    ScreenMotion_KeepMoved(word, RECORD_GONE, before_x, before_y);
}

s32 ScreenMotion_Before(const u32 *word, s32 *before_x, s32 *before_y) {
    const ScreenMotionRecord *record = ScreenMotion_Find(word);

    if (record == NULL || (record->kind != RECORD_MOVED && record->kind != RECORD_GONE)) {
        return FALSE;
    }
    *before_x = record->before.x;
    *before_y = record->before.y;
    return TRUE;
}

s32 ScreenMotion_Gone(const u32 *word) {
    const ScreenMotionRecord *record = ScreenMotion_Find(word);

    return record != NULL && record->kind == RECORD_GONE;
}

u32 ScreenMotion_KeepPoint(const PreciseVertex *point) {
    if (gPointCount == POINTS_MOST) {
        return 0;
    }
    gPoints[gPointCount++] = *point;
    return gPointCount;
}

void ScreenMotion_KeepAbout(const u32 *word, u32 point, s32 shape_across, s32 shape_down) {
    ScreenMotionRecord *record;

    if (point == 0) {
        return;
    }
    record = ScreenMotion_Start(word, RECORD_ABOUT);
    if (record != NULL) {
        record->about = point;
        record->before.x = shape_across;
        record->before.y = shape_down;
    }
}

const PreciseVertex *ScreenMotion_About(const u32 *word, s32 *shape_across, s32 *shape_down) {
    const ScreenMotionRecord *record = ScreenMotion_Find(word);

    if (record == NULL || record->kind != RECORD_ABOUT) {
        return NULL;
    }
    *shape_across = record->before.x;
    *shape_down = record->before.y;
    return &gPoints[record->about - 1];
}

void ScreenMotion_KeepColorBefore(const u32 *word, u32 before) {
    ScreenMotionRecord *record = ScreenMotion_Start(word, RECORD_COLOR);

    if (record != NULL) {
        record->color_before = before;
    }
}

s32 ScreenMotion_ColorBefore(const u32 *word, u32 *before) {
    const ScreenMotionRecord *record = ScreenMotion_Find(word);

    if (record == NULL || record->kind != RECORD_COLOR) {
        return FALSE;
    }
    *before = record->color_before;
    return TRUE;
}

void ScreenMotion_KeepDissolving(const u32 *word) {
    ScreenMotion_Start(word, RECORD_DISSOLVES);
}

s32 ScreenMotion_Dissolves(const u32 *word) {
    const ScreenMotionRecord *record = ScreenMotion_Find(word);

    return record != NULL && record->kind == RECORD_DISSOLVES;
}

void ScreenMotion_FinishFrame(void) {
    gFrame++;
    gPointCount = 0;
}
