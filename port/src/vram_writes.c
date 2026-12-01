#include "vram_writes.h"

#include "gpu.h"

/* Writes are kept by cells of video memory this many pixels square, as fine as the button glyphs' rows need. */
#define CELL_SIZE 64
#define CELL_COLUMNS (VRAM_WIDTH / CELL_SIZE)
#define CELL_ROWS (VRAM_HEIGHT / CELL_SIZE)

static u32 gWriteCount;
/* The number of the last write to each cell. */
static u32 gCellWrites[CELL_ROWS][CELL_COLUMNS];

/*
 * The drawing area, and the number of the last primitive drawn in it since
 * its cells were last given one, or 0. A frame draws thousands of
 * primitives, so the area's cells are given the number only when the area
 * changes or a write is asked about.
 */
static s32 gAreaLeft;
static s32 gAreaTop;
static s32 gAreaRight;
static s32 gAreaBottom;
static u32 gAreaDrawnAt;

/* Gives the cells a rectangle touches a write's number, unless they have a later one. */
static void VramWrites_Mark(s32 x, s32 y, s32 width, s32 height, u32 number) {
    s32 row;
    s32 column;

    if (width <= 0 || height <= 0) {
        return;
    }
    for (row = y / CELL_SIZE; row <= (y + height - 1) / CELL_SIZE; row++) {
        for (column = x / CELL_SIZE; column <= (x + width - 1) / CELL_SIZE; column++) {
            u32 *cell = &gCellWrites[row % CELL_ROWS][column % CELL_COLUMNS];

            if (*cell < number) {
                *cell = number;
            }
        }
    }
}

/* Gives the drawing area's cells the number of the last primitive drawn in it. */
static void VramWrites_MarkDrawing(void) {
    if (gAreaDrawnAt != 0) {
        VramWrites_Mark(gAreaLeft, gAreaTop, gAreaRight - gAreaLeft + 1, gAreaBottom - gAreaTop + 1, gAreaDrawnAt);
        gAreaDrawnAt = 0;
    }
}

u32 VramWrites_Count(void) {
    return gWriteCount;
}

s32 VramWrites_Since(s32 x, s32 y, s32 width, s32 height, u32 count) {
    s32 row;
    s32 column;

    VramWrites_MarkDrawing();
    for (row = y / CELL_SIZE; row <= (y + height - 1) / CELL_SIZE; row++) {
        for (column = x / CELL_SIZE; column <= (x + width - 1) / CELL_SIZE; column++) {
            if (gCellWrites[row % CELL_ROWS][column % CELL_COLUMNS] > count) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

void VramWrites_Note(s32 x, s32 y, s32 width, s32 height) {
    VramWrites_Mark(x, y, width, height, ++gWriteCount);
}

void VramWrites_SetDrawingArea(s32 left, s32 top, s32 right, s32 bottom) {
    VramWrites_MarkDrawing();
    gAreaLeft = left;
    gAreaTop = top;
    gAreaRight = right;
    gAreaBottom = bottom;
}

void VramWrites_NoteDrawing(void) {
    gAreaDrawnAt = ++gWriteCount;
}
