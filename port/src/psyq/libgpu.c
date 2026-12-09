/*
 * The port's replacements for libgpu. The port's GPU finishes drawing
 * whatever it is given before anything can read what it drew, so nothing is
 * ever waited for.
 */
#include "psyq/libgpu.h"

#include "button_pictures.h"
#include "gpu.h"
#include "memory.h"
#include "port.h"
#include "screen_motion.h"
#include "symbols.h"
#include "video.h"
#include "widescreen.h"
#include "window.h"

/* ResetGraph's modes. */
#define RESET_EVERYTHING 0
#define RESET_CANCEL_DRAWING 1

/*
 * Each ordering table entry and primitive starts with a tag: the address of
 * the next one in its low 24 bits and, in its top 8, how many words of GPU
 * commands follow it.
 */
#define TAG_ADDRESS_MASK 0xFFFFFF
#define TAG_LENGTH_SHIFT 24
/* The last one's next address. */
#define TAG_END 0xFFFFFF

/* The GP0 commands that set up drawing, as PutDrawEnv sends them. */
#define COMMAND_SHIFT 24
#define DRAWING_AREA_TOP_LEFT 0xE3u
#define DRAWING_AREA_BOTTOM_RIGHT 0xE4u
#define DRAWING_OFFSET 0xE5u
#define TEXTURE_WINDOW 0xE2u
#define AREA_Y_SHIFT 10
#define OFFSET_FIELD_MASK 0x7FF
#define OFFSET_Y_SHIFT 11
/* The texture window's fields are in units of 8 pixels, 5 bits each. */
#define WINDOW_UNIT_SHIFT 3
#define WINDOW_COORDINATE_MASK 0xFF
#define WINDOW_MASK_Y_SHIFT 5
#define WINDOW_OFFSET_X_SHIFT 10
#define WINDOW_OFFSET_Y_SHIFT 15
/*
 * The draw mode's command: the texture page's fields from a tpage value
 * (its base, blending, colour depth and the bit that turns texturing off),
 * with dithering and drawing into the displayed area as two flags.
 */
#define DRAW_MODE 0xE1u
#define DRAW_MODE_TEXTURE_PAGE_MASK 0x9FF
#define DRAW_MODE_DITHER 0x200
#define DRAW_MODE_DRAW_TO_DISPLAY 0x400

/* A colour as GPU commands take it: red in the low byte, then green and blue. */
static u32 Libgpu_Color(u8 r, u8 g, u8 b) {
    return r | g << 8 | b << 16;
}

/*
 * libgpu's record of video memory's size, which ResetGraph sets. SetDrawArea,
 * which runs interpreted, keeps the areas it makes inside it: left at 0,
 * every area it makes shuts out all drawing.
 */
static void Libgpu_SetVramSize(void) {
    *(s16 *)Memory_HostAddress(Symbols_AddressOf("gGpuVramWidth")) = VRAM_WIDTH;
    *(s16 *)Memory_HostAddress(Symbols_AddressOf("gGpuVramHeight")) = VRAM_HEIGHT;
}

s32 ResetGraph(s32 mode) {
    switch (mode) {
    case RESET_EVERYTHING:
        Gpu_Reset();
        Libgpu_SetVramSize();
        break;
    case RESET_CANCEL_DRAWING:
        break;
    default:
        Port_Fatal("ResetGraph mode %d isn't in the port", mode);
    }
    return 0;
}

void SetDispMask(s32 mask) {
    gGpuDisplay.enabled = mask;
}

s32 DrawSync(s32 mode) {
    /* Nothing is ever left to draw, whether the caller waits for it (mode 0) or asks how much there is. */
    return 0;
}

s32 ClearImage(RECT *rect, u8 r, u8 g, u8 b) {
    Gpu_Fill(rect->x, rect->y, rect->w, rect->h, Libgpu_Color(r, g, b));
    return 0;
}

s32 ClearImage2(RECT *rect, u8 r, u8 g, u8 b) {
    return ClearImage(rect, r, g, b);
}

s32 LoadImage(RECT *rect, u32 *pixels) {
    const u16 *loaded = ButtonPictures_Loading(rect->x, rect->y, rect->w, rect->h, (const u16 *)pixels);

    Gpu_LoadImage(rect->x, rect->y, rect->w, rect->h, loaded);
    return 0;
}

s32 LoadImage2(RECT *rect, u32 *pixels) {
    return LoadImage(rect, pixels);
}

s32 StoreImage2(RECT *rect, u32 *pixels) {
    Gpu_StoreImage(rect->x, rect->y, rect->w, rect->h, (u16 *)pixels);
    return 0;
}

s32 MoveImage(RECT *rect, s32 x, s32 y) {
    Gpu_MoveImage(rect->x, rect->y, rect->w, rect->h, x, y);
    return 0;
}

s32 MoveImage2(RECT *rect, s32 x, s32 y) {
    return MoveImage(rect, x, y);
}

/* Links each entry to the one before it, so that drawing from the last entry goes through them all, back to the first. */
u32 *ClearOTagR(u32 *ot, s32 length) {
    s32 i;

    ot[0] = TAG_END;
    for (i = 1; i < length; i++) {
        ot[i] = Memory_GameAddress(&ot[i - 1]) & TAG_ADDRESS_MASK;
    }
    return ot;
}

/* The entry an ordering table's entry links to, or NULL after the last. */
static u32 *Libgpu_NextEntry(const u32 *entry) {
    u32 address = *entry & TAG_ADDRESS_MASK;

    return address == TAG_END ? NULL : Memory_HostAddress(address);
}

/*
 * Widescreen learns which of the game's layers each primitive is drawn from
 * (see widescreen.h). The window is polled at each entry, as it is between
 * the game's instructions: a table of a wide view's ground takes most of a
 * fast monitor's refresh to draw, and with what else a frame does unpolled
 * the window's next picture came a refresh late, once every frame of the
 * game's.
 */
static void Libgpu_DrawOrderingTable(u32 *entry) {
    for (; entry != NULL; entry = Libgpu_NextEntry(entry)) {
        Widescreen_ReachEntry(entry);
        Gpu_RunCommands(entry + 1, *entry >> TAG_LENGTH_SHIFT);
        Window_Poll();
    }
}

/* The GPU finds the shapes among the table's 2D before any of it is drawn (see gpu.c). */
static void Libgpu_FindShapes(u32 *entry) {
    Gpu_StartFindingShapes();
    for (; entry != NULL; entry = Libgpu_NextEntry(entry)) {
        Gpu_FindShapesIn(entry + 1, *entry >> TAG_LENGTH_SHIFT);
    }
    Gpu_FinishFindingShapes();
}

/* The texture window's command: what part of a texture page repeats, in units of 8 pixels. */
static u32 Libgpu_TextureWindow(const RECT *window) {
    u32 mask_x = (-window->w & WINDOW_COORDINATE_MASK) >> WINDOW_UNIT_SHIFT;
    u32 mask_y = (-window->h & WINDOW_COORDINATE_MASK) >> WINDOW_UNIT_SHIFT;
    u32 offset_x = (window->x & WINDOW_COORDINATE_MASK) >> WINDOW_UNIT_SHIFT;
    u32 offset_y = (window->y & WINDOW_COORDINATE_MASK) >> WINDOW_UNIT_SHIFT;

    return TEXTURE_WINDOW << COMMAND_SHIFT | offset_y << WINDOW_OFFSET_Y_SHIFT | offset_x << WINDOW_OFFSET_X_SHIFT
         | mask_y << WINDOW_MASK_Y_SHIFT | mask_x;
}

static u32 Libgpu_DrawMode(const DRAWENV *env) {
    u32 command = DRAW_MODE << COMMAND_SHIFT | (env->tpage & DRAW_MODE_TEXTURE_PAGE_MASK);

    if (env->dtd) {
        command |= DRAW_MODE_DITHER;
    }
    if (env->dfe) {
        command |= DRAW_MODE_DRAW_TO_DISPLAY;
    }
    return command;
}

/* As PutDrawEnv: sets the drawing area, offset, texture window and mode, and clears the area if asked. */
static void Libgpu_PutDrawEnv(const DRAWENV *env) {
    const RECT *clip = &env->clip;
    u32 commands[] = {
        Libgpu_DrawMode(env),
        Libgpu_TextureWindow(&env->tw),
        DRAWING_AREA_TOP_LEFT << COMMAND_SHIFT | clip->y << AREA_Y_SHIFT | clip->x,
        DRAWING_AREA_BOTTOM_RIGHT << COMMAND_SHIFT | (clip->y + clip->h - 1) << AREA_Y_SHIFT | (clip->x + clip->w - 1),
        DRAWING_OFFSET << COMMAND_SHIFT | (env->ofs[1] & OFFSET_FIELD_MASK) << OFFSET_Y_SHIFT
            | (env->ofs[0] & OFFSET_FIELD_MASK),
    };

    Gpu_RunCommands(commands, sizeof(commands) / sizeof(commands[0]));
    if (env->isbg) {
        Gpu_Fill(clip->x, clip->y, clip->w, clip->h, Libgpu_Color(env->r0, env->g0, env->b0));
    }
}

void DrawOTagEnv(u32 *ot, DRAWENV *env) {
    Libgpu_PutDrawEnv(env);
    Libgpu_FindShapes(ot);
    Widescreen_StartFrame(ot);
    Libgpu_DrawOrderingTable(ot);
    Widescreen_FinishFrame();
    ScreenMotion_FinishFrame();
}

DISPENV *PutDispEnv(DISPENV *env) {
    gGpuDisplay.x = env->disp.x;
    gGpuDisplay.y = env->disp.y;
    gGpuDisplay.width = env->disp.w;
    gGpuDisplay.height = env->disp.h;
    gGpuDisplay.is_24_bit = env->isrgb24;
    Video_DisplaySet();
    return env;
}
