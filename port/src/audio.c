#include "audio.h"

#include <string.h>

#include "audio_output.h"
#include "game_clock.h"
#include "player_input.h"
#include "spu.h"

/* The mix waiting to be played: enough for about a fifth of a second. */
#define PENDING_FRAMES_MAX 8192
#define CHANNELS 2

static s16 gPending[PENDING_FRAMES_MAX * CHANNELS];
static u32 gPendingFrames;
static double gStartSeconds;
static u64 gFramesMixed;

void Audio_Init(void) {
    AudioOutput_Open(SPU_SAMPLE_RATE);
    gStartSeconds = GameClock_Seconds();
}

void Audio_Update(void) {
    Audio_CatchUp();
    AudioOutput_Write(gPending, gPendingFrames);
    gPendingFrames = 0;
}

void Audio_CatchUp(void) {
    u64 frames_due = (u64)((GameClock_Seconds() - gStartSeconds) * SPU_SAMPLE_RATE);
    u32 space = PENDING_FRAMES_MAX - gPendingFrames;
    u32 frames;

    if (gFramesMixed >= frames_due) {
        return;
    }
    /*
     * If the port stalled, as it does while the window is being dragged, the
     * sound it missed is skipped: by now it is too late to play.
     */
    if (frames_due - gFramesMixed > space) {
        gFramesMixed = frames_due - space;
    }
    frames = frames_due - gFramesMixed;
    Spu_Mix(&gPending[gPendingFrames * CHANNELS], frames);
    /* A skipped opening is mixed as ever, so that the SPU goes on as the game expects, and not heard. */
    if (PlayerInput_OpeningIsHidden()) {
        memset(&gPending[gPendingFrames * CHANNELS], 0, frames * CHANNELS * sizeof(gPending[0]));
    }
    gPendingFrames += frames;
    gFramesMixed = frames_due;
}
