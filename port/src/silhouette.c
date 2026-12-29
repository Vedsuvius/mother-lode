#include "silhouette.h"

#include "camera.h"
#include "display.h"
#include "memory.h"
#include "scratchpad.h"
#include "symbols.h"

/*
 * In each of the four functions that draw a tile's finest mesh, the
 * comparison of a quad's farthest depth with the player's (the work area's
 * 0x108 and 0xFC): a quad that isn't nearer is never drawn see-through for
 * being over him.
 */
#define NEARER_TESTS 4
static const u32 gNearerTests[NEARER_TESTS] = {0x8003071C, 0x80033EBC, 0x80035FC0, 0x800381FC};
/* addu $v0, $zero, $zero: the quad is never nearer than the player. */
#define NEVER_NEARER 0x00001021

#define DISPLAY_BUFFERS 2

/*
 * The first byte of the game's D_80078D18, which a door or a message fills
 * in to change rooms: not zero from then until the room has loaded.
 */
#define ROOM_CHANGE_ASKED 0x80078D18

static const s8 *gGameRoomChangeAsked;
static const Fade *gGameFade;
static const Camera *gGameCamera;

/* The game's instructions at the tests, read from it the first time, to put back. */
static u32 gOriginals[NEARER_TESTS];
static s32 gOriginalsRead;
/* The packets of Mega Man's model in each display buffer's frame: from the first to before the end. */
static const u32 *gFirstPacket[DISPLAY_BUFFERS];
static const u32 *gPacketsEnd[DISPLAY_BUFFERS];

void Silhouette_Init(void) {
    gGameRoomChangeAsked = Memory_HostAddress(ROOM_CHANGE_ASKED);
    gGameFade = Memory_HostAddress(Symbols_AddressOf("gFade"));
    gGameCamera = Memory_HostAddress(Symbols_AddressOf("gCamera"));
}

/* Written every frame, as model_detail.c's are. */
void Silhouette_Set(s32 on) {
    u32 i;

    for (i = 0; i < NEARER_TESTS; i++) {
        u32 *instruction = Memory_HostAddress(gNearerTests[i]);

        if (!gOriginalsRead) {
            gOriginals[i] = *instruction;
        }
        *instruction = on ? NEVER_NEARER : gOriginals[i];
    }
    gOriginalsRead = TRUE;
}

void Silhouette_StartPlayer(void) {
    gFirstPacket[gBufferIndex] = gNextPrimitive;
    gPacketsEnd[gBufferIndex] = gNextPrimitive;
}

/*
 * Whether the game is showing a scene rather than being played: a
 * cutscene, where the game's code has the camera, or Mega Man leaving a
 * room or arriving in one. There he is meant to go out of sight, through a
 * door or behind what a scene puts in front of him, and his shape showing
 * on it looked odd to the owner.
 */
static s32 Silhouette_SceneIsShown(void) {
    return gGameCamera->mode != CAMERA_FOLLOW || *gGameRoomChangeAsked != 0 || gGameFade->direction != FADE_IDLE;
}

void Silhouette_EndPlayer(void) {
    if (Silhouette_SceneIsShown()) {
        return; /* none of the packets are held as his: the ground hides him */
    }
    gPacketsEnd[gBufferIndex] = gNextPrimitive;
}

s32 Silhouette_HoldsPlayer(const u32 *packet) {
    u32 i;

    for (i = 0; i < DISPLAY_BUFFERS; i++) {
        if (packet >= gFirstPacket[i] && packet < gPacketsEnd[i]) {
            return TRUE;
        }
    }
    return FALSE;
}
