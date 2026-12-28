#include "screen_fade.h"

#include "bridge.h"
#include "display.h"
#include "memory.h"
#include "native.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "symbols.h"

/* func_80013610, which has the fade drawn over the frame made last. */
#define DRAW_FADE 0x80013610

/* The word of a fade's rectangle with its colour, after its tag, and the colour's bits there. */
#define TILE_COLOR_WORD 1
#define COLOR_BITS 0xFFFFFF

/* The kinds of GPU command that draw, in a command's top three bits, as an effect's primitives have them. */
#define COMMAND_KIND_SHIFT 29
#define COMMAND_KIND_POLYGON 1
#define COMMAND_KIND_RECTANGLE 3

/* The colour that adds nothing to the picture, and takes nothing from it. */
#define NO_COLOR 0

/* D_80078C88: what each display buffer's drawing is kept within during a wipe, a RECT for each. */
#define WIPE_AREAS 0x80078C88
/* How many rows of video memory the second display buffer is below the first. */
#define BUFFER_ROWS 256
/* The words of the primitive that sets the drawing area, after its tag: its top left, then its bottom right. */
#define AREA_TOP_LEFT_WORD 1
#define AREA_BOTTOM_RIGHT_WORD 2

static const Fade *gGameFade;
static TILE *gGameFadeTiles;
/* Whether the fade's rectangle was drawn over the frame before, and its colour then. */
static s32 gDrawnBefore;
static u32 gColorBefore;
static u32 gFloodFrameAddress;
static u32 gSwirlFrameAddress;
static u32 gRingInFrameAddress;
static u32 gWipeFrameAddress;
static const RECT *gWipeAreas;

/* As func_80013610, keeping beside the rectangle it puts over the frame its colour before, if it had one. */
static void ScreenFade_Draw(void) {
    const u32 *color;

    Bridge_CallReplaced(DRAW_FADE);
    if (!gGameFade->drawn) {
        gDrawnBefore = FALSE;
        return;
    }
    color = (const u32 *)&gGameFadeTiles[gBufferIndex] + TILE_COLOR_WORD;
    if (gDrawnBefore) {
        ScreenMotion_KeepColorBefore(color, gColorBefore);
    }
    gDrawnBefore = TRUE;
    gColorBefore = *color & COLOR_BITS;
}

/*
 * As the function at `address` that draws a frame of an effect, keeping
 * beside each primitive it draws that its colour was none in the frame
 * before: the picture it is drawn over has the frame before's already.
 */
static void ScreenFade_DrawEffectFrame(u32 address) {
    u32 *primitive = gNextPrimitive;
    u32 kind;

    Bridge_CallReplaced(address);
    for (; primitive < (u32 *)gNextPrimitive; primitive += 1 + (*primitive >> TAG_LENGTH_SHIFT)) {
        kind = primitive[1] >> COMMAND_KIND_SHIFT;
        if (kind == COMMAND_KIND_POLYGON || kind == COMMAND_KIND_RECTANGLE) {
            ScreenMotion_KeepColorBefore(&primitive[1], NO_COLOR);
        }
    }
}

static void ScreenFade_DrawFloodFrame(void) {
    ScreenFade_DrawEffectFrame(gFloodFrameAddress);
}

/*
 * As Fade_SwirlFrame, keeping beside each quad it draws that it is of a
 * frame that draws the picture the frame before left again over itself.
 */
static void ScreenFade_DrawSwirlFrame(void) {
    u32 *primitive = gNextPrimitive;

    Bridge_CallReplaced(gSwirlFrameAddress);
    for (; primitive < (u32 *)gNextPrimitive; primitive += 1 + (*primitive >> TAG_LENGTH_SHIFT)) {
        ScreenMotion_KeepDissolving(&primitive[1]);
    }
}

static void ScreenFade_DrawRingInFrame(void) {
    ScreenFade_DrawEffectFrame(gRingInFrameAddress);
}

/*
 * As Fade_WipeFrame, keeping beside the primitive it builds first, which
 * sets the drawing area, where the area was in the frame before: the other
 * display buffer's, at this buffer's rows.
 */
static void ScreenFade_DrawWipeFrame(void) {
    const u32 *area = gNextPrimitive;
    u32 other = !gBufferIndex;
    const RECT *before = &gWipeAreas[other];
    s32 top = before->y + ((s32)gBufferIndex - (s32)other) * BUFFER_ROWS;

    Bridge_CallReplaced(gWipeFrameAddress);
    ScreenMotion_Keep(&area[AREA_TOP_LEFT_WORD], before->x, top);
    ScreenMotion_Keep(&area[AREA_BOTTOM_RIGHT_WORD], before->x + before->w - 1, top + before->h - 1);
}

void ScreenFade_Init(void) {
    gGameFade = Memory_HostAddress(Symbols_AddressOf("gFade"));
    gGameFadeTiles = Memory_HostAddress(Symbols_AddressOf("gFadeTiles"));
    gFloodFrameAddress = Symbols_AddressOf("Fade_FloodFrame");
    gSwirlFrameAddress = Symbols_AddressOf("Fade_SwirlFrame");
    gRingInFrameAddress = Symbols_AddressOf("Fade_RingInFrame");
    gWipeFrameAddress = Symbols_AddressOf("Fade_WipeFrame");
    gWipeAreas = Memory_HostAddress(WIPE_AREAS);
    Native_Register(DRAW_FADE, NATIVE_FUNCTION(ScreenFade_Draw));
    Native_Register(gFloodFrameAddress, NATIVE_FUNCTION(ScreenFade_DrawFloodFrame));
    Native_Register(gSwirlFrameAddress, NATIVE_FUNCTION(ScreenFade_DrawSwirlFrame));
    Native_Register(gRingInFrameAddress, NATIVE_FUNCTION(ScreenFade_DrawRingInFrame));
    Native_Register(gWipeFrameAddress, NATIVE_FUNCTION(ScreenFade_DrawWipeFrame));
}
