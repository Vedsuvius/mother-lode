#include "fast_loading.h"

#include <stdint.h>

#include <SDL3/SDL.h>

#include "bridge.h"
#include "cd_drive.h"
#include "disc.h"
#include "display.h"
#include "game_clock.h"
#include "game_state.h"
#include "memory.h"
#include "native.h"
#include "settings.h"
#include "symbols.h"

/* Disc_ReadArchive's step that empties the ring as sectors arrive, until the archive's end. */
/* Its step before, which waits to see that the read has started: sectors go to the ring. */
#define READ_ARCHIVE_STEP_STARTING 2
#define READ_ARCHIVE_STEP_READING 3

/*
 * How long a frame may spend reading ahead, so that a load while the game
 * plays, as when the menu turns a page, holds its frame up little.
 */
#define READING_SECONDS_PER_FRAME 0.010

/* The game overlay's mode 1, func_800AE848, which loads an area, and how it starts. */
#define LOAD_AREA 0x800AE848
static const OverlayCode gLoadAreaCode = {3, 0xE8EAABB9};

/*
 * func_800AE848's step that fades out the music, the sound groups that
 * play sequences, by MUSIC_FADE_STEP of SPU_MAX_VOLUME a frame, as the
 * area's files start loading: two seconds at the 30 frames a second it
 * loads at. A later step waits for that, the files, and the fade of the
 * screen to black that came before the load; after loading a save, the
 * ring of Fade_RingIn, which takes as long.
 */
#define LOAD_AREA_MODE 1
#define LOAD_AREA_STEP_FADING_MUSIC 2
#define MUSIC_GROUPS 0xF
#define MUSIC_FADE_STEP 0x111

/*
 * With fast loading, how many times as fast the fades a load waits for go
 * once its files start to load, which then take less time than the fades.
 */
#define FAST_FADE_PACE 5

/* The function that draws a frame of each effect, from FADE_KIND_FLOOD to FADE_KIND_BANDS. */
static const char *const gEffectFrameNames[] = {
    "Fade_FloodFrame", "Fade_SwirlFrame", "Fade_RingOutFrame", "Fade_RingInFrame", "Fade_BandsFrame",
};
#define EFFECT_KINDS SDL_arraysize(gEffectFrameNames)

typedef void (*DiscCommand)(DiscState *disc);
typedef s32 (*FadeOutGroups)(u32 groups, s32 step, s32 delay);
typedef void (*EffectFrame)(void);

static u32 gUpdateAddress;
static DiscCommand gReadArchive;
static FadeOutGroups gFadeOutGroups;
static EffectFrame gEffectFrames[EFFECT_KINDS];
static Fade *gGameFade;
/* The game's disc state, and the ring's flags of which places hold a sector and the place the next goes. */
static DiscState *gGameDisc;
static const u8 *gGameSectorFull;
static const u32 *gGameSectorWriteIndex;

/*
 * Whether the archive reader has yet to see that its read started. It
 * waits for sectors to be going to the ring, and takes anything else for
 * the read not having started: with the last sector, they stop going. A
 * PS1's drive takes longer to seek than a frame lasts, so the reader
 * always sees it; the port's drive has the first sector in 1/150 of a
 * second, and an archive of two sectors had all arrived before the reader
 * looked. It then waited for a read that was over, gave up after 150
 * frames and tried again, the same way, for ever: skipping the cutscene
 * after the last boss loads such an archive, and the game stayed on the
 * white screen.
 */
static s32 FastLoading_AwaitsReadStart(void) {
    return gGameDisc->command == DISC_READ_ARCHIVE && gGameDisc->step == READ_ARCHIVE_STEP_STARTING
        && gGameDisc->ready_system == READY_SYSTEM_RUNNING;
}

/*
 * Whether the game can take a sector. Never before the archive reader has
 * seen its read start. With fast loading, not while sectors go to the ring
 * (the ready system runs Disc_SectorCallback) and its next place still
 * holds one, either.
 */
static s32 FastLoading_GameCanTake(void) {
    if (FastLoading_AwaitsReadStart()) {
        return FALSE;
    }
    if (!gSettings.fast_loading) {
        return TRUE;
    }
    return gGameDisc->ready_system != READY_SYSTEM_RUNNING || !gGameSectorFull[*gGameSectorWriteIndex];
}

/* Whether the archive reader is reading, with sectors still to come from the drive. */
static s32 FastLoading_Reading(void) {
    return gGameDisc->command == DISC_READ_ARCHIVE && gGameDisc->step == READ_ARCHIVE_STEP_READING
        && gGameDisc->ready_system == READY_SYSTEM_RUNNING;
}

/*
 * The drive reads sectors into the ring until the game can take no more,
 * or the read has all arrived; returns how many it read. A sector the
 * callback refuses, as the first of the wrong file, leaves its place
 * empty, so a ring's worth is the most it reads.
 */
static s32 FastLoading_FillRing(void) {
    s32 read;

    for (read = 0; read < SECTOR_BUFFER_COUNT; read++) {
        if (gGameDisc->ready_system != READY_SYSTEM_RUNNING || !CdDrive_ReadNextSectorNow()) {
            break;
        }
    }
    return read;
}

/* As Disc_Update, then, while the archive reader reads and the frame has time, reads ahead. */
static void FastLoading_UpdateDisc(void) {
    double start = GameClock_Seconds();

    Bridge_CallReplaced(gUpdateAddress);
    CdDrive_SetDataGate(FastLoading_GameCanTake);
    if (!gSettings.fast_loading) {
        return;
    }
    while (FastLoading_Reading() && GameClock_Seconds() - start < READING_SECONDS_PER_FRAME
           && FastLoading_FillRing() > 0) {
        gReadArchive(gGameDisc);
    }
}

/* Quickens a plain fade of the screen to black, if one is under way. */
static void FastLoading_QuickenPlainFade(void) {
    s32 plain = gGameFade->kind == FADE_KIND_PLAIN_SUBTRACTED || gGameFade->kind == FADE_KIND_PLAIN_ADDED;

    if (plain && gGameFade->direction == FADE_OUT && gGameFade->step == PLAIN_FADE_OUT) {
        gGameFade->speed *= FAST_FADE_PACE;
    }
}

/*
 * Draws more frames of an effect taking the picture away, if one is under
 * way, besides the one the fade's task draws, for FAST_FADE_PACE this
 * frame. Each frame of an effect darkens the picture kept from the last, so
 * the picture comes out the same, only sooner.
 */
static void FastLoading_QuickenEffect(void) {
    s32 kind = gGameFade->kind;
    s32 i;

    if (kind < FADE_KIND_FLOOD || kind > FADE_KIND_BANDS) {
        return;
    }
    for (i = 1; i < FAST_FADE_PACE && gGameFade->step == EFFECT_STEP_FRAME && gGameFade->stage == EFFECT_RUN; i++) {
        gEffectFrames[kind - FADE_KIND_FLOOD]();
    }
}

/*
 * As func_800AE848; with fast loading, from when its step has started the
 * music fading out, the music and the screen fade FAST_FADE_PACE times as
 * fast: the music's fade is started again, faster.
 */
static void FastLoading_LoadArea(Unk8009C7F8 *game) {
    s32 step = game->unk0.bytes[1];

    Bridge_CallReplaced(LOAD_AREA);
    if (!gSettings.fast_loading) {
        return;
    }
    if (step == LOAD_AREA_STEP_FADING_MUSIC && game->unk0.bytes[1] != step) {
        gFadeOutGroups(MUSIC_GROUPS, MUSIC_FADE_STEP * FAST_FADE_PACE, 0);
        FastLoading_QuickenPlainFade();
    }
    if (game->unk0.bytes[0] == LOAD_AREA_MODE && game->unk0.bytes[1] > LOAD_AREA_STEP_FADING_MUSIC) {
        FastLoading_QuickenEffect();
    }
}

void FastLoading_Init(void) {
    u32 i;

    gUpdateAddress = Symbols_AddressOf("Disc_Update");
    gReadArchive = (DiscCommand)(uintptr_t)Symbols_AddressOf("Disc_ReadArchive");
    gFadeOutGroups = (FadeOutGroups)(uintptr_t)Symbols_AddressOf("Sound_FadeOutGroups");
    for (i = 0; i < EFFECT_KINDS; i++) {
        gEffectFrames[i] = (EffectFrame)(uintptr_t)Symbols_AddressOf(gEffectFrameNames[i]);
    }
    gGameFade = Memory_HostAddress(Symbols_AddressOf("gFade"));
    gGameDisc = Memory_HostAddress(Symbols_AddressOf("gDisc"));
    gGameSectorFull = Memory_HostAddress(Symbols_AddressOf("gSectorFull"));
    gGameSectorWriteIndex = Memory_HostAddress(Symbols_AddressOf("gSectorWriteIndex"));
    Native_Register(gUpdateAddress, NATIVE_FUNCTION(FastLoading_UpdateDisc));
    Native_RegisterInOverlay(LOAD_AREA, NATIVE_FUNCTION(FastLoading_LoadArea), gLoadAreaCode);
}
