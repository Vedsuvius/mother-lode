#ifndef CHEATS_H
#define CHEATS_H

#include "common.h"

/*
 * Cheats, on the settings menu's Cheats tab: for getting through the game
 * quickly, as when testing from a fresh save. They are off whenever the
 * port starts and are never saved, so that none is on by accident.
 */
typedef struct {
    s32 infinite_life;   /* Mega Man's life stays at the most it can be */
    s32 infinite_energy; /* and so does his special weapon's energy */
    s32 infinite_money;  /* zenny stay at the most the game counts */
} Cheats;

extern Cheats gCheats;

/* Finds the game's values the cheats change. */
void Cheats_Init(void);

/* Keeps up the cheats that are on: once a frame. */
void Cheats_Apply(void);

/* Gives the most zenny the game counts, once. */
void Cheats_MaxMoney(void);

#ifdef DEVELOPMENT
/*
 * Development builds only: the warp skips whatever the story does on the
 * way to a room, which can leave a save in a state the game never expects,
 * and a room entered where it has no floor stops the game.
 */
#define WARP_STAGES 0x40
#define WARP_ROOMS 0x10

/* The stage and room the warp goes to, and `step` places on among them. */
u32 Cheats_WarpStage(void);
u32 Cheats_WarpRoom(void);
void Cheats_StepWarpStage(s32 step);
void Cheats_StepWarpRoom(s32 step);

/* Asks the game for the stage and room chosen, as a door does, entering at the room's middle. */
void Cheats_Warp(void);
#endif

#endif /* CHEATS_H */
