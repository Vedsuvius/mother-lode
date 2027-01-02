#include "tile_layers.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bridge.h"
#include "camera.h"
#include "display.h"
#include "geometry.h"
#include "gte.h"
#include "memory.h"
#include "native.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "symbols.h"
#include "unk800966D0.h"
#include "widescreen.h"

/*
 * func_800BEB94, which draws a layer bent towards the horizon, and
 * func_800BE954, which draws one flat, as the trees past the walls of
 * Calbania's village; and how each starts, by which the overlay is there.
 */
#define DRAW_BENT 0x800BEB94
#define DRAW_FLAT 0x800BE954
static const OverlayCode gDrawBentCode = {4, 0xCC46E8F3};
static const OverlayCode gDrawFlatCode = {4, 0xADC866FC};

/*
 * The drawer of a see-through sheet of tiles that blows over the whole
 * screen, as the blizzard does: where the overlays that have it do, ST02T,
 * ST03T, ST1001T, ST1101T, ST1D01T and ST49T, and how it starts, before the
 * first of the overlay's own addresses. Only the blizzard, ST1D01T's, has
 * been seen.
 */
static const u32 gDrawSheet[] = {0x800EDFE4, 0x800EF4B4, 0x800F36E8, 0x800ED70C, 0x800F8E7C, 0x800EB2B0};
static const OverlayCode gDrawSheetCode = {15, 0xE4248AB0};

/* The tiles are TILE_SIZE pixels square. */
#define TILE_SIZE 32

/*
 * A tile's packet starts with its tag, then its color with the code, then
 * a point and a texel for each corner it places: a bent layer's tile is a
 * textured quad, a flat layer's a sprite, placed by its top left alone. A
 * sheet's is a shaded textured quad, with a color ahead of each other
 * corner's point too.
 */
#define PACKET_TAG 0
#define PACKET_FIRST_POINT 2
#define POINT_AND_TEXEL_WORDS 2
#define COLOR_POINT_AND_TEXEL_WORDS 3
#define QUAD_CORNERS 4
#define SPRITE_CORNERS 1

/* How a drawer draws its layer's tiles. */
typedef struct TileShape {
    u32 packet_words;   /* a tile's packet */
    u32 corners;        /* the points it places */
    u32 corner_words;   /* from one of them to the next */
    u32 tag_length;     /* its tag, less the next packet's address */
    u32 words_before;   /* what the drawer writes ahead of its first tile */
    s32 drawn_backward; /* each tile is drawn before the one written ahead of it, the first written last */
} TileShape;

static const TileShape gBentShape = {
    .packet_words = TEXTURED_QUAD_WORDS,
    .corners = QUAD_CORNERS,
    .corner_words = POINT_AND_TEXEL_WORDS,
    .tag_length = PRIMITIVE_NINE_WORDS,
};
/* The flat drawer leaves a sprite's room for its texture page, ahead of its tiles. */
static const TileShape gFlatShape = {
    .packet_words = SPRITE_WORDS,
    .corners = SPRITE_CORNERS,
    .corner_words = POINT_AND_TEXEL_WORDS,
    .tag_length = PRIMITIVE_FOUR_WORDS,
    .words_before = SPRITE_WORDS,
};
static const TileShape gSheetShape = {
    .packet_words = SHADED_TEXTURED_QUAD_WORDS,
    .corners = QUAD_CORNERS,
    .corner_words = COLOR_POINT_AND_TEXEL_WORDS,
    .tag_length = PRIMITIVE_TWELVE_WORDS,
    .drawn_backward = TRUE,
};

/* The object of a sheet of tiles, as far as the port reads it: how far the wind has blown it, in 16ths of a pixel. */
typedef struct TileSheet {
    u8 unk0[0x10];
    s16 blown_across;
    u8 unk12[2];
    s16 blown_down;
} TileSheet;

#define BLOWN_SHIFT 4
/* How far a sheet scrolls before it is back where it was, across or down: by a whole turn, or its wind's whole range. */
#define SHEET_SIZE 4096

/* How far the camera's turns have scrolled the sheets, in pixels, and its angles when they last did. */
typedef struct SheetTurn {
    double across;
    double down;
    SVECTOR angles;
} SheetTurn;

/*
 * A layer scrolled further than this in a frame, across or down, in
 * pixels, was cut to rather than turned to: its tiles aren't moved from
 * where they were between frames (screen_motion.h). A screen's width is
 * an eighth of the way round Calbania's sky, 1350 degrees a second: more
 * than a flick of the mouse turns. A quarter of that, as it was, a quick
 * turn with the mouse passed, and the sky then stepped with the game's
 * frames. A cut to a view less than this far round slides the sky there
 * over one frame, which is hard to see.
 */
#define LONGEST_SCROLL_STEP SCREEN_WIDTH

/* How many layers are kept from frame to frame, and tiles of each: more than an area draws, or a screen holds. */
#define LAYERS_KEPT 4
#define TILES_KEPT 128

/* Where a layer is scrolled to, and how far it scrolls before it is back where it was, in pixels. */
typedef struct LayerScroll {
    s32 across;
    s32 down;
    s32 width;
    s32 height;
} LayerScroll;

/* A layer as it was last drawn: by which drawer, where it was scrolled to, and the game's packets for its tiles. */
typedef struct KeptLayer {
    const void *layer; /* what the game keeps of it */
    const TileShape *shape;
    s32 across;
    s32 down;
    u32 tile_count;
    u32 tiles[TILES_KEPT * SHADED_TEXTURED_QUAD_WORDS];
} KeptLayer;

/* How far a layer's tiles moved since the frame before: how far it scrolled, now's less then's. */
typedef struct LayerMove {
    s32 across;
    s32 down;
} LayerMove;

/* The game's camera, in its memory. */
static Camera *gGameCamera;
static SheetTurn gSheetTurn;

static KeptLayer gKeptLayers[LAYERS_KEPT];
/* Which of them to replace with the next layer not among them. */
static u32 gNextKept;

static KeptLayer *TileLayers_Kept(const void *layer, const TileShape *shape) {
    KeptLayer *kept;
    u32 i;

    for (i = 0; i < LAYERS_KEPT; i++) {
        if (gKeptLayers[i].layer == layer && gKeptLayers[i].shape == shape) {
            return &gKeptLayers[i];
        }
    }
    kept = &gKeptLayers[gNextKept];
    gNextKept = (gNextKept + 1) % LAYERS_KEPT;
    kept->layer = layer;
    kept->shape = shape;
    kept->tile_count = 0;
    return kept;
}

/* How far a scroll moved from one place to another, the shorter way round a map `size` pixels long. */
static s32 TileLayers_Step(s32 from, s32 to, s32 size) {
    s32 step = (to - from) % size;

    if (step > size / 2) {
        step -= size;
    } else if (step < -size / 2) {
        step += size;
    }
    return step;
}

static s32 TileLayers_X(u32 point) {
    return (s16)point;
}

static s32 TileLayers_Y(u32 point) {
    return (s16)(point >> 16);
}

static u32 *TileLayers_Corner(const TileShape *shape, u32 *packet, u32 corner) {
    return &packet[PACKET_FIRST_POINT + corner * shape->corner_words];
}

/*
 * The tile among `count` packets whose first corner is at x, and nearest
 * to y, less than a tile away, or NULL. The game bends each row of a bent
 * layer by how far across it is, so a tile's height changes a little as it
 * scrolls across, but never as far as the next row's.
 */
static u32 *TileLayers_TileAt(const TileShape *shape, u32 *packets, u32 count, s32 x, s32 y) {
    u32 *nearest = NULL;
    s32 nearest_distance = TILE_SIZE;
    u32 i;

    for (i = 0; i < count; i++) {
        u32 *packet = packets + i * shape->packet_words;
        u32 point = *TileLayers_Corner(shape, packet, 0);
        s32 distance = abs(TileLayers_Y(point) - y);

        if (TileLayers_X(point) == x && distance < nearest_distance) {
            nearest = packet;
            nearest_distance = distance;
        }
    }
    return nearest;
}

/*
 * Keeps where each of the game's tiles was in the frame before: as that
 * frame drew it, or for one new to the screen, moved back by the scroll.
 */
static void TileLayers_FollowTiles(KeptLayer *kept, u32 *packets, u32 count, const LayerMove *move) {
    const TileShape *shape = kept->shape;
    u32 i;
    u32 corner;

    for (i = 0; i < count; i++) {
        u32 *packet = packets + i * shape->packet_words;
        u32 first = *TileLayers_Corner(shape, packet, 0);
        u32 *before = TileLayers_TileAt(shape, kept->tiles, kept->tile_count, TileLayers_X(first) + move->across,
                                        TileLayers_Y(first) + move->down);

        for (corner = 0; corner < shape->corners; corner++) {
            u32 point = *TileLayers_Corner(shape, before != NULL ? before : packet, corner);
            s32 shift_x = before != NULL ? 0 : move->across;
            s32 shift_y = before != NULL ? 0 : move->down;

            ScreenMotion_Keep(TileLayers_Corner(shape, packet, corner), TileLayers_X(point) + shift_x,
                              TileLayers_Y(point) + shift_y);
        }
    }
}

/* Puts a copy of a tile of the frame before where the scroll took it, going there from where it was. */
static void TileLayers_FillGoneTile(const TileShape *shape, u32 *packet, u32 *before, const LayerMove *move) {
    u32 corner;

    memcpy(packet, before, shape->packet_words * sizeof(u32));
    packet[PACKET_TAG] = shape->tag_length | (Memory_GameAddress(packet + shape->packet_words) & PRIMITIVE_ADDRESS);
    for (corner = 0; corner < shape->corners; corner++) {
        u32 point = *TileLayers_Corner(shape, before, corner);
        s32 x = TileLayers_X(point);
        s32 y = TileLayers_Y(point);

        *TileLayers_Corner(shape, packet, corner) = (u16)(x - move->across) | (u32)(u16)(y - move->down) << 16;
        ScreenMotion_KeepGone(TileLayers_Corner(shape, packet, corner), x, y);
    }
}

/*
 * Adds the tiles the frame before drew that have scrolled off the screen,
 * after the last the game draws: frames drawn between the game's, showing the layer
 * part of the way back, need them at its edges. Only those frames draw a
 * bent layer's or a sheet's (ScreenMotion_KeepGone); a flat layer's sprite is drawn in
 * the game's frame too, where it is past the screen's edge.
 */
static void TileLayers_AddGoneTiles(KeptLayer *kept, u32 *packets, u32 count, const LayerMove *move) {
    const TileShape *shape = kept->shape;
    u32 *last = shape->drawn_backward ? packets : packets + (count - 1) * shape->packet_words;
    u32 rest = last[PACKET_TAG] & PRIMITIVE_ADDRESS;
    u32 *start = gNextPrimitive;
    u32 *packet = start;
    u32 i;

    for (i = 0; i < kept->tile_count; i++) {
        u32 *before = &kept->tiles[i * shape->packet_words];
        u32 first = *TileLayers_Corner(shape, before, 0);

        if (TileLayers_TileAt(shape, packets, count, TileLayers_X(first) - move->across,
                              TileLayers_Y(first) - move->down) == NULL) {
            TileLayers_FillGoneTile(shape, packet, before, move);
            packet += shape->packet_words;
        }
    }
    if (packet == start) {
        return;
    }
    last[PACKET_TAG] = (last[PACKET_TAG] & ~PRIMITIVE_ADDRESS) | (Memory_GameAddress(start) & PRIMITIVE_ADDRESS);
    packet[PACKET_TAG - (s32)shape->packet_words] = shape->tag_length | rest;
    gNextPrimitive = packet;
}

static void TileLayers_KeepTiles(KeptLayer *kept, const u32 *packets, u32 count) {
    kept->tile_count = count < TILES_KEPT ? count : TILES_KEPT;
    memcpy(kept->tiles, packets, kept->tile_count * kept->shape->packet_words * sizeof(u32));
}

/* How many tiles a drawer wrote from `written` on: none, if it left the next primitive's place where it was. */
static u32 TileLayers_CountDrawn(const TileShape *shape, const u32 *written) {
    u32 words = (const u32 *)gNextPrimitive - written;

    return words > shape->words_before ? (words - shape->words_before) / shape->packet_words : 0;
}

/*
 * Follows the tiles of a layer the game's drawer has just written, from
 * `written` on: if it only scrolled since the frame before, each tile from
 * where it was then, to move it between frames.
 */
static void TileLayers_Follow(const void *layer, const TileShape *shape, u32 *written, const LayerScroll *scroll) {
    u32 *packets = written + shape->words_before;
    u32 count = TileLayers_CountDrawn(shape, written);
    KeptLayer *kept = TileLayers_Kept(layer, shape);
    LayerMove move;

    move.across = TileLayers_Step(kept->across, scroll->across, scroll->width);
    move.down = TileLayers_Step(kept->down, scroll->down, scroll->height);
    if (count != 0 && kept->tile_count != 0 && abs(move.across) <= LONGEST_SCROLL_STEP
        && abs(move.down) <= LONGEST_SCROLL_STEP) {
        TileLayers_FollowTiles(kept, packets, count, &move);
        TileLayers_AddGoneTiles(kept, packets, count, &move);
    }
    TileLayers_KeepTiles(kept, packets, count);
    kept->across = scroll->across;
    kept->down = scroll->down;
}

/* Runs the game's drawer, which draws the tiles of the layer's map that the screen shows, and follows them. */
static void TileLayers_Draw(const Unk800966D0 *layer, u32 drawer, const TileShape *shape) {
    u32 *written = gNextPrimitive;
    LayerScroll scroll = {
        .across = layer->unk4 >> 16,
        .down = layer->unk8 >> 16,
        .width = layer->unk1C * TILE_SIZE,
        .height = layer->unk1E * TILE_SIZE,
    };

    Bridge_CallReplaced(drawer);
    TileLayers_Follow(layer, shape, written, &scroll);
}

static void TileLayers_DrawBent(const Unk800966D0 *layer) {
    TileLayers_Draw(layer, DRAW_BENT, &gBentShape);
}

static void TileLayers_DrawFlat(const Unk800966D0 *layer) {
    TileLayers_Draw(layer, DRAW_FLAT, &gFlatShape);
}

/*
 * Scrolls the sheets by the camera's turn since they were last drawn, as
 * far as the middle of the world moves on the screen: across as its yaw
 * grows, and back up as its pitch does.
 */
static void TileLayers_TurnSheets(const SVECTOR *angles) {
    s32 yaw = TileLayers_Step(gSheetTurn.angles.vy, angles->vy, ANGLES);
    s32 pitch = TileLayers_Step(gSheetTurn.angles.vx, angles->vx, ANGLES);
    double pixels = (u16)Gte_ReadControl(GTE_CONTROL_H) * 2 * M_PI / ANGLES;

    gSheetTurn.across = fmod(gSheetTurn.across + yaw * pixels * Widescreen_MakingScale(), SHEET_SIZE);
    gSheetTurn.down = fmod(gSheetTurn.down - pitch * pixels, SHEET_SIZE);
    gSheetTurn.angles = *angles;
}

/*
 * Runs the game's drawer, which blows the sheet on by a frame's wind and
 * draws it over the screen, scrolled by the camera's angles too, a pixel
 * for each. That is about twice as far as the world moves, and the other
 * way as the camera tilts: a blur at the game's frame rate, but drawn
 * between its frames too, the sheet was seen to race past the world, which
 * was sickening. So the drawer is given, for the angles, how far the sheet
 * scrolls to turn with the world.
 */
static void TileLayers_DrawSheet(const TileSheet *sheet) {
    u32 *written = gNextPrimitive;
    SVECTOR angles = gGameCamera->angles;
    LayerScroll scroll = {.width = SHEET_SIZE, .height = SHEET_SIZE};

    TileLayers_TurnSheets(&angles);
    gGameCamera->angles.vy = lround(gSheetTurn.across);
    gGameCamera->angles.vx = lround(gSheetTurn.down);
    Bridge_CallReplaced(Native_CalledAddress());
    scroll.across = (sheet->blown_across >> BLOWN_SHIFT) + gGameCamera->angles.vy;
    scroll.down = (sheet->blown_down >> BLOWN_SHIFT) + gGameCamera->angles.vx;
    gGameCamera->angles = angles;
    TileLayers_Follow(sheet, &gSheetShape, written, &scroll);
}

void TileLayers_Init(void) {
    u32 i;

    gGameCamera = Memory_HostAddress(Symbols_AddressOf("gCamera"));
    Native_RegisterInOverlay(DRAW_BENT, NATIVE_FUNCTION(TileLayers_DrawBent), gDrawBentCode);
    Native_RegisterInOverlay(DRAW_FLAT, NATIVE_FUNCTION(TileLayers_DrawFlat), gDrawFlatCode);
    for (i = 0; i < sizeof(gDrawSheet) / sizeof(gDrawSheet[0]); i++) {
        Native_RegisterInOverlay(gDrawSheet[i], NATIVE_FUNCTION(TileLayers_DrawSheet), gDrawSheetCode);
    }
}
