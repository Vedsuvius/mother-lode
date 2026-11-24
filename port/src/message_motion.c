#include "message_motion.h"

#include <string.h>

#include "bridge.h"
#include "display.h"
#include "memory.h"
#include "message.h"
#include "native.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "symbols.h"

/*
 * D_8006B9A0: the functions that draw a window's box, one for each style,
 * which the top four bits of the window's unk4C choose.
 */
#define BOX_DRAWERS 0x8006B9A0
#define BOX_STYLE_SHIFT 4

/*
 * The most words a box's primitives take: a cut box's, a drawing area, a
 * texture page, 16 triangles and 12 lines, take 189.
 */
#define BOX_WORDS_MOST 256

/* The game's frames each window's drawing is kept for: this one and the one before. */
#define FRAMES_KEPT 2

/* The choice marker's sprite: its tag, its command and colour, its position, its texel and its size. */
#define MARKER_POSITION_WORD 2
#define COMMAND_MASK 0xFF000000

typedef void (*BoxDrawer)(MessageWindow *window);

/* How a window's box was in a frame of the game's. */
typedef enum BoxSeen {
    BOX_UNSEEN, /* it had none, or drew none */
    BOX_EMPTY,  /* it was about to grow from `box`, which has no size */
    BOX_DRAWN   /* it was drawn at `box` */
} BoxSeen;

/* What a window drew in a frame of the game's: its box and its choice marker's position, each if it was drawn. */
typedef struct {
    u16 frame;
    BoxSeen box_seen;
    RECT box;
    s32 box_shrinking; /* it was drawn shrinking */
    s32 marker_drawn;
    u32 marker_position;
} WindowDrawn;

/* What each window drew in this frame and in the one before, by the lowest bit of the frame's count. */
static WindowDrawn gDrawn[FRAMES_KEPT][MESSAGE_WINDOWS];
static MessageWindow *gGameWindows;
static const u32 *gBoxDrawers;
static DisplayBuffer *gGameDisplayBuffers;
static u32 gDrawBoxAddress;
static u32 gDrawMarkersAddress;
static u32 gDrawAllAddress;

/* What a window drew in a frame of the game's, this one or the one before, or NULL if it drew nothing then. */
static const WindowDrawn *MessageMotion_DrawnIn(const MessageWindow *window, u16 frame) {
    const WindowDrawn *drawn = &gDrawn[frame % FRAMES_KEPT][window->index];

    return drawn->frame == frame ? drawn : NULL;
}

/* Keeps what a window draws this frame, starting with nothing. */
static WindowDrawn *MessageMotion_DrawnNow(const MessageWindow *window) {
    WindowDrawn *drawn = &gDrawn[gFrameCount % FRAMES_KEPT][window->index];

    if (drawn->frame != gFrameCount) {
        drawn->frame = gFrameCount;
        drawn->box_seen = BOX_UNSEEN;
        drawn->marker_drawn = FALSE;
    }
    return drawn;
}

/* Keeps beside a position word where its corner was in the frame before, as the word `before` had it. */
static void MessageMotion_KeepBefore(const u32 *word, u32 before) {
    ScreenMotion_Keep(word, (s16)before, (s16)(before >> 16));
}

/* Has the game's function for the window's style draw its box at `rect`. */
static void MessageMotion_DrawBoxAt(MessageWindow *window, const RECT *rect) {
    RECT now = window->box.rect;

    window->box.rect = *rect;
    ((BoxDrawer)(uintptr_t)gBoxDrawers[window->unk4C >> BOX_STYLE_SHIFT])(window);
    window->box.rect = now;
}

/*
 * Draws a window's box at `rect`, then takes it back out of the frame:
 * returns how many words of primitives that took, which it copies to
 * `words`, or 0 if they don't fit there.
 */
static u32 MessageMotion_CopyBoxAt(MessageWindow *window, const RECT *rect, u32 words[BOX_WORDS_MOST]) {
    u32 *start = gNextPrimitive;
    u32 *entry = &gGameDisplayBuffers[gBufferIndex].ot[(s8)window->order];
    u32 entry_word = *entry;
    u32 count;

    MessageMotion_DrawBoxAt(window, rect);
    count = (u32 *)gNextPrimitive - start;
    if (count > BOX_WORDS_MOST) {
        count = 0;
    }
    memcpy(words, start, count * sizeof(u32));
    gNextPrimitive = start;
    *entry = entry_word;
    return count;
}

/*
 * Marks which of the `count` words of primitives a box drawn at `rect`
 * took are its corners' positions: those that change when it is drawn a
 * pixel across and down. FALSE if they can't be told.
 */
static s32 MessageMotion_FindCorners(MessageWindow *window, const RECT *rect, const u32 *words, u32 count,
                                     s32 corners[BOX_WORDS_MOST]) {
    RECT moved = *rect;
    u32 words_moved[BOX_WORDS_MOST];
    u32 i;

    moved.x++;
    moved.y++;
    if (count == 0 || MessageMotion_CopyBoxAt(window, &moved, words_moved) != count) {
        return FALSE;
    }
    for (i = 0; i < count; i++) {
        corners[i] = words[i] != words_moved[i];
    }
    return TRUE;
}

/* A position in a box at `from`, as a position word has it, at the same place in a box at `to`, stretched to fit. */
static u32 MessageMotion_Stretch(u32 position, const RECT *from, const RECT *to) {
    s32 x = to->x + ((s16)position - from->x) * to->w / from->w;
    s32 y = to->y + ((s16)(position >> 16) - from->y) * to->h / from->h;

    return (u16)x | (u32)(u16)y << 16;
}

/*
 * Keeps beside each corner of a box drawn now, which took `count` words
 * from `words`, where it was in the frame before, when the box was drawn at
 * `before`: the box is drawn as it was then, and its primitives are the same
 * but for its corners' positions, so the word then has where each corner
 * was. A corner that stayed put is kept too: one with nothing kept moves
 * with its triangle's others, as the middle of a box growing evenly would,
 * across the triangles beside it.
 */
static void MessageMotion_KeepDrawnBefore(MessageWindow *window, const RECT *before, const u32 *words, u32 count) {
    u32 words_before[BOX_WORDS_MOST];
    s32 corners[BOX_WORDS_MOST];
    u32 i;

    if (memcmp(before, &window->box.rect, sizeof(RECT)) == 0
        || MessageMotion_CopyBoxAt(window, before, words_before) != count
        || !MessageMotion_FindCorners(window, &window->box.rect, words, count, corners)) {
        return;
    }
    for (i = 0; i < count; i++) {
        if (corners[i]) {
            MessageMotion_KeepBefore(&words[i], words_before[i]);
        }
    }
}

/*
 * Keeps beside each corner of a box drawn now, which took `count` words
 * from `words`, where it was in the frame before, when the box was about to
 * grow from `from`, which has no size: at its place in the box now,
 * stretched into `from`.
 */
static void MessageMotion_KeepGrownFrom(MessageWindow *window, const RECT *from, const u32 *words, u32 count) {
    s32 corners[BOX_WORDS_MOST];
    u32 i;

    if (!MessageMotion_FindCorners(window, &window->box.rect, words, count, corners)) {
        return;
    }
    for (i = 0; i < count; i++) {
        if (corners[i]) {
            MessageMotion_KeepBefore(&words[i], MessageMotion_Stretch(words[i], &window->box.rect, from));
        }
    }
}

/*
 * Runs the game's Message_DrawBox, keeping beside each corner of the box it
 * drew where it was in the frame before. A box about to grow, which has no
 * size yet, isn't drawn, but is kept for the frame after to grow from.
 */
static void MessageMotion_DrawBox(MessageWindow *window) {
    const WindowDrawn *before = MessageMotion_DrawnIn(window, gFrameCount - 1);
    WindowDrawn *now = MessageMotion_DrawnNow(window);
    const u32 *words = gNextPrimitive;
    u32 count;

    Bridge_CallReplaced(gDrawBoxAddress);
    count = (const u32 *)gNextPrimitive - words;
    if (count == 0) {
        if ((window->flags & MESSAGE_BOX) && window->box_state == MESSAGE_BOX_GROW) {
            now->box_seen = BOX_EMPTY;
            now->box = window->box.rect;
        }
        return;
    }
    if (before != NULL && before->box_seen == BOX_DRAWN) {
        MessageMotion_KeepDrawnBefore(window, &before->box, words, count);
    } else if (before != NULL && before->box_seen == BOX_EMPTY) {
        MessageMotion_KeepGrownFrom(window, &before->box, words, count);
    }
    now->box_seen = BOX_DRAWN;
    now->box = window->box.rect;
    now->box_shrinking = window->box_state == MESSAGE_BOX_SHRINK;
}

/*
 * Draws a window's box that shrank away since the frame before, when it
 * was drawn at `before`, for frames drawn between the game's alone: as it
 * was drawn then, each corner going from there to its place in it
 * stretched into the rect the game has left the box, which has no size.
 */
static void MessageMotion_DrawGone(MessageWindow *window, const RECT *before) {
    u32 words_before[BOX_WORDS_MOST];
    s32 corners[BOX_WORDS_MOST];
    u32 *words;
    u32 count;
    u32 i;

    count = MessageMotion_CopyBoxAt(window, before, words_before);
    if (!MessageMotion_FindCorners(window, before, words_before, count, corners)) {
        return;
    }
    words = gNextPrimitive;
    MessageMotion_DrawBoxAt(window, before);
    for (i = 0; i < count; i++) {
        if (corners[i]) {
            words[i] = MessageMotion_Stretch(words_before[i], before, &window->box.rect);
            ScreenMotion_KeepGone(&words[i], (s16)words_before[i], (s16)(words_before[i] >> 16));
        }
    }
}

/* As Message_DrawAll, then draws each window's box that shrank away since the frame before as it goes. */
static void MessageMotion_DrawAll(void) {
    MessageWindow *window;
    const WindowDrawn *before;
    const WindowDrawn *now;

    Bridge_CallReplaced(gDrawAllAddress);
    for (window = gGameWindows; window < gGameWindows + MESSAGE_WINDOWS; window++) {
        before = MessageMotion_DrawnIn(window, gFrameCount - 1);
        now = MessageMotion_DrawnIn(window, gFrameCount);
        if (before != NULL && before->box_seen == BOX_DRAWN && before->box_shrinking
            && (now == NULL || now->box_seen != BOX_DRAWN)) {
            MessageMotion_DrawGone(window, &before->box);
        }
    }
}

/* As Message_DrawMarkers, keeping beside the choice marker's position where it was in the frame before. */
static void MessageMotion_DrawMarkers(MessageWindow *window) {
    const WindowDrawn *before = MessageMotion_DrawnIn(window, gFrameCount - 1);
    WindowDrawn *now = MessageMotion_DrawnNow(window);
    const u32 *start = gNextPrimitive;
    const u32 *marker;

    Bridge_CallReplaced(gDrawMarkersAddress);
    marker = (const u32 *)gNextPrimitive - SPRITE_WORDS;
    if (!(window->flags & MESSAGE_CHOOSING) || marker < start
        || (marker[1] & COMMAND_MASK) != (PRIMITIVE_SPRITE & COMMAND_MASK)) {
        return;
    }
    if (before != NULL && before->marker_drawn) {
        MessageMotion_KeepBefore(&marker[MARKER_POSITION_WORD], before->marker_position);
    }
    now->marker_drawn = TRUE;
    now->marker_position = marker[MARKER_POSITION_WORD];
}

void MessageMotion_Init(void) {
    gGameWindows = Memory_HostAddress(Symbols_AddressOf("gMessageWindows"));
    gBoxDrawers = Memory_HostAddress(BOX_DRAWERS);
    gGameDisplayBuffers = Memory_HostAddress(Symbols_AddressOf("gDisplayBuffers"));
    gDrawMarkersAddress = Symbols_AddressOf("Message_DrawMarkers");
    gDrawAllAddress = Symbols_AddressOf("Message_DrawAll");
    gDrawBoxAddress = Symbols_AddressOf("Message_DrawBox");
    Native_Register(gDrawBoxAddress, NATIVE_FUNCTION(MessageMotion_DrawBox));
    Native_Register(gDrawMarkersAddress, NATIVE_FUNCTION(MessageMotion_DrawMarkers));
    Native_Register(gDrawAllAddress, NATIVE_FUNCTION(MessageMotion_DrawAll));
}
