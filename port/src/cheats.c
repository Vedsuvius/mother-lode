#include "cheats.h"

#include "memory.h"
#include "symbols.h"

/* In the player's object: its life and the most that can be (the game's OBJECT_LIFE and OBJECT_LIFE_AT_FIRST). */
#define PLAYER_LIFE 0x70
#define PLAYER_LIFE_MOST 0x72
/*
 * In the player's object, its unk190 and unk192, which func_80044118 adds
 * to up to the first: the most energy the special weapon has, and what is
 * left, which firing the Machine Gun Arm takes from.
 */
#define PLAYER_ENERGY_MOST 0x190
#define PLAYER_ENERGY 0x192

/* The game's D_8009C7F8, its state, and where in it the zenny are (its `money`). */
#define GAME_STATE 0x8009C7F8
#define GAME_STATE_MONEY 0x28
/* The most zenny the game counts: its MONEY_MOST. */
#define MONEY_MOST 9999999

Cheats gCheats;

static u8 *gGamePlayer;
static s32 *gGameMoney;

static s16 *Cheats_PlayerValue(u32 offset) {
    return (s16 *)(gGamePlayer + offset);
}

void Cheats_Init(void) {
    gGamePlayer = Memory_HostAddress(Symbols_AddressOf("gPlayer"));
    gGameMoney = Memory_HostAddress(GAME_STATE + GAME_STATE_MONEY);
}

/* Raises a value of the player's to the most it can be, unless it has run out: a dead Mega Man stays dead. */
static void Cheats_Refill(u32 value_offset, u32 most_offset) {
    s16 *value = Cheats_PlayerValue(value_offset);
    s16 most = *Cheats_PlayerValue(most_offset);

    if (*value > 0 && *value < most) {
        *value = most;
    }
}

void Cheats_MaxMoney(void) {
    *gGameMoney = MONEY_MOST;
}

void Cheats_Apply(void) {
    if (gCheats.infinite_life) {
        Cheats_Refill(PLAYER_LIFE, PLAYER_LIFE_MOST);
    }
    if (gCheats.infinite_energy) {
        Cheats_Refill(PLAYER_ENERGY, PLAYER_ENERGY_MOST);
    }
    if (gCheats.infinite_money) {
        Cheats_MaxMoney();
    }
}

#ifdef DEVELOPMENT

/*
 * The game's D_80078D18, which a door fills in to change rooms: its first
 * byte asks, the stage and room follow three bytes of zero, then the door's
 * ten bytes and where Mega Man enters, and two bytes a door sets so.
 */
#define ROOM_CHANGE 0x80078D18
#define ROOM_CHANGE_SIZE 0x1A
#define ROOM_CHANGE_ASKED 0
#define ROOM_CHANGE_STAGE 4
#define ROOM_CHANGE_ROOM 5
#define ROOM_CHANGE_UNK18 0x18
#define ROOM_CHANGE_UNK19 0x19
#define ASKED_BY_DOOR 2
#define UNK18_BY_DOOR 2
#define UNK19_BY_DOOR 0xFF

static u32 gWarpStage;
static u32 gWarpRoom;

u32 Cheats_WarpStage(void) {
    return gWarpStage;
}

u32 Cheats_WarpRoom(void) {
    return gWarpRoom;
}

void Cheats_StepWarpStage(s32 step) {
    gWarpStage = (gWarpStage + WARP_STAGES + step) % WARP_STAGES;
}

void Cheats_StepWarpRoom(s32 step) {
    gWarpRoom = (gWarpRoom + WARP_ROOMS + step) % WARP_ROOMS;
}

void Cheats_Warp(void) {
    u8 *change = Memory_HostAddress(ROOM_CHANGE);
    u32 i;

    for (i = 0; i < ROOM_CHANGE_SIZE; i++) {
        change[i] = 0;
    }
    change[ROOM_CHANGE_STAGE] = gWarpStage;
    change[ROOM_CHANGE_ROOM] = gWarpRoom;
    change[ROOM_CHANGE_UNK18] = UNK18_BY_DOOR;
    change[ROOM_CHANGE_UNK19] = UNK19_BY_DOOR;
    change[ROOM_CHANGE_ASKED] = ASKED_BY_DOOR;
}

#endif /* DEVELOPMENT */
