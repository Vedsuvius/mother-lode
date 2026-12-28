#include "fps_counter.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "menu_font.h"
#include "platform.h"
#include "window.h"

/* How long a count runs, at least, in seconds. */
#define COUNT_SECONDS 1.0
#define TEXT_SIZE 32

/* The pictures of the count running, its first the one it started with, and when that was shown. */
static u32 gPictures;
static double gCountStart;
/* Whether a count has ended, the last one's pictures a second, and the label with the text it shows. */
static s32 gCounted;
static u32 gRate;
static SDL_Surface *gLabel;
static char gLabelText[TEXT_SIZE];
#ifdef DEVELOPMENT
/* The count running's idle time, and the share of the last count the main thread was busy for. */
static double gIdleSeconds;
static u32 gBusyPercent;

void FpsCounter_NoteIdle(double seconds) {
    gIdleSeconds += seconds;
}

/* Ends a count's idle time: what of the count's length wasn't idle is the share the thread was busy for. */
static void FpsCounter_CountBusy(double count_seconds) {
    gBusyPercent = (u32)lround(100 * fmax(1 - gIdleSeconds / count_seconds, 0.0));
    gIdleSeconds = 0;
}
#endif

/*
 * Each picture after a count's first ends a gap between two, so a count's
 * gaps over its time are its pictures a second. The picture that ends a
 * count starts the next.
 */
void FpsCounter_NotePicture(void) {
    double now = Platform_Seconds();

    if (gPictures == 0) {
        gCountStart = now;
    }
    gPictures++;
    if (now - gCountStart >= COUNT_SECONDS) {
        gRate = (u32)lround((gPictures - 1) / (now - gCountStart));
#ifdef DEVELOPMENT
        FpsCounter_CountBusy(now - gCountStart);
#endif
        gCounted = TRUE;
        gPictures = 1;
        gCountStart = now;
    }
}

/*
 * The label's text. With the monitor's refresh rate beside the count, a low
 * count tells whether the port took the monitor for slow.
 */
static void FpsCounter_WriteText(char text[TEXT_SIZE]) {
    u32 refresh_rate = (u32)lround(Window_RefreshRate());

#ifdef DEVELOPMENT
    snprintf(text, TEXT_SIZE, "%u fps (%u Hz), %u%% busy", gRate, refresh_rate, gBusyPercent);
#else
    snprintf(text, TEXT_SIZE, "%u fps (%u Hz)", gRate, refresh_rate);
#endif
}

/* The label is made again when its text changes. */
SDL_Surface *FpsCounter_Label(void) {
    char text[TEXT_SIZE];

    if (!gCounted) {
        return NULL;
    }
    FpsCounter_WriteText(text);
    if (gLabel == NULL || strcmp(text, gLabelText) != 0) {
        SDL_DestroySurface(gLabel);
        gLabel = MenuFont_Label(text);
        strcpy(gLabelText, text);
    }
    return gLabel;
}
