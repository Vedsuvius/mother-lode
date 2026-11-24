#include "game_clock.h"

#include "common.h"
#include "platform.h"

/* The time paused for in all, up to the last resume. */
static double gPausedSeconds;
static s32 gPaused;
static double gPauseStartSeconds;

double GameClock_Seconds(void) {
    return (gPaused ? gPauseStartSeconds : Platform_Seconds()) - gPausedSeconds;
}

void GameClock_Pause(void) {
    gPauseStartSeconds = Platform_Seconds();
    gPaused = TRUE;
}

void GameClock_Resume(void) {
    gPausedSeconds += Platform_Seconds() - gPauseStartSeconds;
    gPaused = FALSE;
}
