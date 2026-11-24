/*
 * The port's replacements for libetc: the vblank count, VSync, and the
 * callbacks interrupts call. Each vblank also shows the picture, plays the
 * sound made since the last, and reads the controllers.
 */
#include "psyq/libetc.h"

#include "audio.h"
#include "game_clock.h"
#include "interrupts.h"
#include "port.h"
#include "psyq/replacements.h"
#include "video.h"

/*
 * NTSC video: the GPU's 53.693182 MHz clock, 3413 of its cycles to a line
 * and 263 lines to a field, so about 15734 lines and 59.83 fields a second.
 */
#define LINE_FREQUENCY (53693182.0 / 3413)
#define VBLANK_FREQUENCY (LINE_FREQUENCY / 263)

/* VSync's modes besides counts of vblanks to wait for. */
#define VSYNC_COUNT_VBLANKS -1
#define VSYNC_WAIT_FOR_NEXT 0
#define VSYNC_DONT_WAIT 1

/* The DMA channel that moves data to and from the SPU. */
#define DMA_CHANNEL_SPU 4
/* The SPU's interrupt line, which libspu has called back from when it reaches its interrupt's address. */
#define INTERRUPT_LINE_SPU 9

static volatile u32 gVBlanks;
static s32 gCallbacksOn;
static void (*gVSyncCallback)(void);
static void (*gSpuDmaCallback)(void);
static void (*gSpuCallback)(void);
/* When VSync last returned from waiting, and the vblank count then. */
static double gLastVSyncSeconds;
static u32 gLastVSyncVBlanks;

static void Libetc_OnVBlank(void) {
    Video_VBlank();
    Audio_Update();
    Libpad_Update();
    gVBlanks++;
    if (gCallbacksOn && gVSyncCallback != NULL) {
        gVSyncCallback();
    }
}

static void Libetc_OnSpuDma(void) {
    if (gCallbacksOn && gSpuDmaCallback != NULL) {
        gSpuDmaCallback();
    }
}

static void Libetc_OnSpu(void) {
    if (gCallbacksOn && gSpuCallback != NULL) {
        gSpuCallback();
    }
}

void Libetc_Init(void) {
    Interrupts_SetHandler(INTERRUPT_VBLANK, Libetc_OnVBlank);
    Interrupts_StartTimer(INTERRUPT_VBLANK, VBLANK_FREQUENCY);
    Interrupts_SetHandler(INTERRUPT_SPU_DMA, Libetc_OnSpuDma);
    Interrupts_SetHandler(INTERRUPT_SPU, Libetc_OnSpu);
    gLastVSyncSeconds = GameClock_Seconds();
}

s32 ResetCallback(void) {
    gVSyncCallback = NULL;
    gCallbacksOn = TRUE;
    return 0;
}

s32 StopCallback(void) {
    gCallbacksOn = FALSE;
    return 0;
}

s32 VSyncCallback(void (*callback)(void)) {
    gVSyncCallback = callback;
    return 0;
}

void *DMACallback(s32 channel, void (*callback)(void)) {
    void (*replaced)(void) = gSpuDmaCallback;

    if (channel != DMA_CHANNEL_SPU) {
        Port_Fatal("a callback for DMA channel %d, which only the libraries the port replaces use", channel);
    }
    gSpuDmaCallback = callback;
    return replaced;
}

void *InterruptCallback(s32 line, void (*callback)(void)) {
    void (*replaced)(void) = gSpuCallback;

    if (line != INTERRUPT_LINE_SPU) {
        Port_Fatal("a callback for interrupt %d, which only the libraries the port replaces use", line);
    }
    gSpuCallback = callback;
    return replaced;
}

static void Libetc_WaitForVBlankCount(u32 count) {
    while ((s32)(gVBlanks - count) < 0) {
        Port_Wait();
    }
}

/*
 * Waits for the next vblank, or until `mode` vblanks have passed since it
 * last waited, or doesn't wait with VSYNC_DONT_WAIT; returns how many lines'
 * time has passed since it last waited. VSYNC_COUNT_VBLANKS returns the
 * number of vblanks so far instead.
 */
s32 VSync(s32 mode) {
    double now;
    s32 lines;

    if (mode == VSYNC_COUNT_VBLANKS) {
        return gVBlanks;
    }
    if (mode == VSYNC_WAIT_FOR_NEXT) {
        Libetc_WaitForVBlankCount(gVBlanks + 1);
    } else if (mode != VSYNC_DONT_WAIT) {
        Libetc_WaitForVBlankCount(gLastVSyncVBlanks + mode);
    }

    now = GameClock_Seconds();
    lines = (now - gLastVSyncSeconds) * LINE_FREQUENCY;
    if (mode != VSYNC_DONT_WAIT) {
        gLastVSyncSeconds = now;
        gLastVSyncVBlanks = gVBlanks;
    }
    return lines;
}
