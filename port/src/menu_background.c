#include "menu_background.h"

#include <math.h>

#include "bridge.h"
#include "display.h"
#include "memory.h"
#include "native.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "symbols.h"
#include "widescreen.h"

/* The game draws the background as rows of sprites 16 square, which repeat a picture 64 square. */
#define BACKGROUND_TILE 16
#define BACKGROUND_ROWS 16
#define BACKGROUND_COLUMNS 21
#define TILES_PER_PICTURE 4

/* The word of a tile's sprite that holds its position. */
#define TILE_POSITION 2

/*
 * The most columns of tiles drawn at each side beyond the game's: enough
 * for a picture three times as wide as the TV's, wider than any screen.
 * The background then takes 17 KB of the room the game has for a frame's
 * primitives (D_8006806C): 32 KB on the title's screens, which draw little
 * else, and 80 KB in the menu, whose other primitives were seen to take
 * 27 KB at most.
 */
#define EXTRA_COLUMNS_MOST 20

/*
 * The row and the column of tiles past the game's bottom and right edges
 * that a frame drawn between the game's brings into view, moving the tiles
 * back toward where they were in the frame before, up and to the left.
 */
#define MOVED_INTO_VIEW 1

/* How far the background scrolls in a frame, at most: further, it was drawn again after a while, not moved. */
#define SCROLL_MOST 1

#define DISPLAY_BUFFERS 2

/* The primitives a display buffer's background took, from `start` up to `end`. */
typedef struct {
    u32 start;
    u32 end;
} Taken;

static Taken gTaken[DISPLAY_BUFFERS];
/* The game's Menu_DrawBackground. */
static u32 gDrawAddress;
/* The game's frame the background was last drawn in, and how far along a tile it was moved then. */
static u16 gFrameDrawn;
static s32 gFineDrawn;

/* How many more columns of tiles each side of a picture shows, `scale` times as narrow across as the TV's. */
static s32 MenuBackground_ExtraColumns(double scale) {
    double beyond = (SCREEN_WIDTH / 2) / scale - SCREEN_WIDTH / 2;

    return MIN((s32)ceil(beyond / BACKGROUND_TILE), EXTRA_COLUMNS_MOST);
}

/* A sprite's position: y in the top half of the word, x in the bottom, either of them below 0 at an edge. */
static u32 MenuBackground_Position(s32 x, s32 y) {
    return ((u32)y << 16) | ((u32)x & 0xFFFF);
}

/*
 * How far the background scrolled since the game's frame before, from how
 * far it is moved along a tile now, or -1 if it wasn't drawn in that frame.
 */
static s32 MenuBackground_Scrolled(s32 fine) {
    s32 scrolled = (fine - gFineDrawn) & (BACKGROUND_TILE - 1);

    return (u16)(gFrameCount - gFrameDrawn) == 1 && scrolled <= SCROLL_MOST ? scrolled : -1;
}

/* The game's tile at a row and column of those it draws, row by row, after its texture page. */
static u32 *MenuBackground_GameTile(u32 *primitives, s32 row, s32 column) {
    return primitives + TEXTURE_PAGE_WORDS + (row * BACKGROUND_COLUMNS + column) * SPRITE_16_WORDS;
}

static void MenuBackground_KeepMotion(const u32 *tile, s32 scrolled) {
    if (scrolled >= 0) {
        ScreenMotion_Keep(&tile[TILE_POSITION], (s16)tile[TILE_POSITION] - scrolled,
                          (s16)(tile[TILE_POSITION] >> 16) - scrolled);
    }
}

static s32 MenuBackground_IsGameTile(s32 row, s32 column) {
    return row < BACKGROUND_ROWS && column >= 0 && column < BACKGROUND_COLUMNS;
}

/*
 * Adds the tiles past the game's to the chain after its last one, which
 * ends in `rest`: each a copy of a tile of the game's that shows the same
 * part of the picture, which repeats every TILES_PER_PICTURE tiles, moved
 * to its place from where the game's first tile is. Returns where the next
 * primitive goes.
 */
static u32 *MenuBackground_AddTiles(u32 *tile, u32 *primitives, s32 extra, s32 scrolled, u32 rest) {
    const u32 *first = MenuBackground_GameTile(primitives, 0, 0);
    s32 first_x = (s16)first[TILE_POSITION];
    s32 first_y = (s16)(first[TILE_POSITION] >> 16);
    s32 row;
    s32 column;

    for (row = 0; row < BACKGROUND_ROWS + MOVED_INTO_VIEW; row++) {
        for (column = -extra; column < BACKGROUND_COLUMNS + extra + MOVED_INTO_VIEW; column++) {
            const u32 *same = MenuBackground_GameTile(primitives, row % TILES_PER_PICTURE,
                                                      column & (TILES_PER_PICTURE - 1));

            if (MenuBackground_IsGameTile(row, column)) {
                continue;
            }
            tile[0] = (Memory_GameAddress(tile + SPRITE_16_WORDS) & PRIMITIVE_ADDRESS) | PRIMITIVE_THREE_WORDS;
            tile[1] = same[1];
            tile[TILE_POSITION] = MenuBackground_Position(first_x + column * BACKGROUND_TILE,
                                                          first_y + row * BACKGROUND_TILE);
            tile[3] = same[3];
            MenuBackground_KeepMotion(tile, scrolled);
            tile += SPRITE_16_WORDS;
        }
    }
    tile[-SPRITE_16_WORDS] = rest | PRIMITIVE_THREE_WORDS;
    return tile;
}

/*
 * Runs the game's Menu_DrawBackground, then adds the tiles a wider picture
 * shows and those a frame drawn between the game's brings into view, and
 * keeps beside each tile's position where it was in the frame before
 * (screen_motion.h), so that those frames move it part of the way.
 */
static void MenuBackground_Draw(void) {
    u32 *primitives = gNextPrimitive;
    u32 start = Memory_GameAddress(primitives);
    u32 *last_tile;
    u32 rest;
    s32 fine;
    s32 scrolled;
    s32 tile;

    Bridge_CallReplaced(gDrawAddress);
    last_tile = MenuBackground_GameTile(primitives, BACKGROUND_ROWS - 1, BACKGROUND_COLUMNS - 1);
    rest = last_tile[0] & PRIMITIVE_ADDRESS;
    fine = (s16)MenuBackground_GameTile(primitives, 0, 0)[TILE_POSITION] + BACKGROUND_TILE;
    scrolled = MenuBackground_Scrolled(fine);
    for (tile = 0; tile < BACKGROUND_ROWS * BACKGROUND_COLUMNS; tile++) {
        MenuBackground_KeepMotion(MenuBackground_GameTile(primitives, 0, tile), scrolled);
    }
    last_tile[0] = (Memory_GameAddress(gNextPrimitive) & PRIMITIVE_ADDRESS) | PRIMITIVE_THREE_WORDS;
    gNextPrimitive = MenuBackground_AddTiles(gNextPrimitive, primitives,
                                             MenuBackground_ExtraColumns(Widescreen_MakingScale()), scrolled, rest);
    gTaken[gBufferIndex].start = start;
    gTaken[gBufferIndex].end = Memory_GameAddress(gNextPrimitive);
    gFrameDrawn = gFrameCount;
    gFineDrawn = fine;
}

void MenuBackground_Init(void) {
    gDrawAddress = Symbols_AddressOf("Menu_DrawBackground");
    Native_Register(gDrawAddress, NATIVE_FUNCTION(MenuBackground_Draw));
}

s32 MenuBackground_InFrame(s32 buffer) {
    return gTaken[buffer].end != 0;
}

s32 MenuBackground_Has(s32 buffer, u32 address) {
    return address >= gTaken[buffer].start && address < gTaken[buffer].end;
}

void MenuBackground_Forget(s32 buffer) {
    gTaken[buffer].start = 0;
    gTaken[buffer].end = 0;
}
