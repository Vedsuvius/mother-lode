#include "fps_counter.h"

#include <math.h>
#include <stdio.h>

#include "menu_font.h"
#include "platform.h"
#include "window.h"

/* How long a count runs, at least, in seconds. */
#define COUNT_SECONDS 1.0
#define TEXT_SIZE 32

/* The pictures of the count running, its first the one it started with, and when that was shown. */
static u32 gPictures;
static double gCountStart;
/*
 * Whether a count has ended, the last one's pictures a second, and those
 * and the monitor's refresh rate the label shows, so that it is made again
 * when either changes.
 */
static s32 gCounted;
static u32 gRate;
static u32 gLabelRate;
static u32 gLabelRefreshRate;
static SDL_Surface *gLabel;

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
        gCounted = TRUE;
        gPictures = 1;
        gCountStart = now;
    }
}

/* With the monitor's refresh rate beside the count, a low count tells whether the port took the monitor for slow. */
SDL_Surface *FpsCounter_Label(void) {
    u32 refresh_rate = (u32)lround(Window_RefreshRate());
    char text[TEXT_SIZE];

    if (!gCounted) {
        return NULL;
    }
    if (gLabel == NULL || gRate != gLabelRate || refresh_rate != gLabelRefreshRate) {
        snprintf(text, sizeof(text), "%u fps (%u Hz)", gRate, refresh_rate);
        SDL_DestroySurface(gLabel);
        gLabel = MenuFont_Label(text);
        gLabelRate = gRate;
        gLabelRefreshRate = refresh_rate;
    }
    return gLabel;
}
