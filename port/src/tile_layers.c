#include "tile_layers.h"

#include <stdlib.h>
#include <string.h>

#include "bridge.h"
#include "display.h"
#include "memory.h"
#include "native.h"
#include "primitive.h"
#include "scratchpad.h"
#include "screen_motion.h"
#include "unk800966D0.h"

/*
 * func_800BEB94, which draws a layer bent towards the horizon, and
 * func_800BE954, which draws one flat, as the trees past the walls of
 * Calbania's village; and how each starts, by which the overlay is there.
 */
#define DRAW_BENT 0x800BEB94
#define DRAW_FLAT 0x800BE954
static const OverlayCode gDrawBentCode = {4, 0xCC46E8F3};
static const OverlayCode gDrawFlatCode = {4, 0xADC866FC};

/* The tiles are TILE_SIZE pixels square. */
#define TILE_SIZE 32

/*
 * A tile's packet starts with its tag, then its color with the code, then
 * a point and a texel for each corner it places: a bent layer's tile is a
 * textured quad, a flat layer's a sprite, placed by its top left alone.
 */
#define PACKET_TAG 0
#define PACKET_FIRST_POINT 2
#define PACKET_WORDS_PER_CORNER 2
#define QUAD_CORNERS 4
#define SPRITE_CORNERS 1

/* How a drawer draws its layer's tiles. */
typedef struct TileShape {
    u32 packet_words; /* a tile's packet */
    u32 corners;      /* the points it places */
    u32 tag_length;   /* its tag, less the next packet's address */
    u32 words_before; /* what the drawer writes ahead of its first tile */
} TileShape;

static const TileShape gBentShape = {TEXTURED_QUAD_WORDS, QUAD_CORNERS, PRIMITIVE_NINE_WORDS, 0};
/* The flat drawer leaves a sprite's room for its texture page, ahead of its tiles. */
static const TileShape gFlatShape = {SPRITE_WORDS, SPRITE_CORNERS, PRIMITIVE_FOUR_WORDS, SPRITE_WORDS};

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

/* A layer as it was last drawn: by which drawer, where it was scrolled to, and the game's packets for its tiles. */
typedef struct KeptLayer {
    const Unk800966D0 *layer;
    const TileShape *shape;
    s32 across;
    s32 down;
    u32 tile_count;
    u32 tiles[TILES_KEPT * TEXTURED_QUAD_WORDS];
} KeptLayer;

/* How far a layer's tiles moved since the frame before: how far it scrolled, now's less then's. */
typedef struct LayerMove {
    s32 across;
    s32 down;
} LayerMove;

static KeptLayer gKeptLayers[LAYERS_KEPT];
/* Which of them to replace with the next layer not among them. */
static u32 gNextKept;

static KeptLayer *TileLayers_Kept(const Unk800966D0 *layer, const TileShape *shape) {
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

static u32 *TileLayers_Corner(u32 *packet, u32 corner) {
    return &packet[PACKET_FIRST_POINT + corner * PACKET_WORDS_PER_CORNER];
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
        u32 point = *TileLayers_Corner(packet, 0);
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
    u32 i;
    u32 corner;

    for (i = 0; i < count; i++) {
        u32 *packet = packets + i * kept->shape->packet_words;
        u32 first = *TileLayers_Corner(packet, 0);
        u32 *before = TileLayers_TileAt(kept->shape, kept->tiles, kept->tile_count,
                                        TileLayers_X(first) + move->across, TileLayers_Y(first) + move->down);

        for (corner = 0; corner < kept->shape->corners; corner++) {
            u32 point = before != NULL ? *TileLayers_Corner(before, corner) : *TileLayers_Corner(packet, corner);
            s32 shift_x = before != NULL ? 0 : move->across;
            s32 shift_y = before != NULL ? 0 : move->down;

            ScreenMotion_Keep(TileLayers_Corner(packet, corner), TileLayers_X(point) + shift_x,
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
        u32 point = *TileLayers_Corner(before, corner);
        s32 x = TileLayers_X(point);
        s32 y = TileLayers_Y(point);

        *TileLayers_Corner(packet, corner) = (u16)(x - move->across) | (u32)(u16)(y - move->down) << 16;
        ScreenMotion_KeepGone(TileLayers_Corner(packet, corner), x, y);
    }
}

/*
 * Adds the tiles the frame before drew that have scrolled off the screen,
 * after the game's last: frames drawn between the game's, showing the layer
 * part of the way back, need them at its edges. Only those frames draw a
 * bent layer's (ScreenMotion_KeepGone); a flat layer's sprite is drawn in
 * the game's frame too, where it is past the screen's edge.
 */
static void TileLayers_AddGoneTiles(KeptLayer *kept, u32 *packets, u32 count, const LayerMove *move) {
    const TileShape *shape = kept->shape;
    u32 *last = packets + (count - 1) * shape->packet_words;
    u32 rest = last[PACKET_TAG] & PRIMITIVE_ADDRESS;
    u32 *start = gNextPrimitive;
    u32 *packet = start;
    u32 i;

    for (i = 0; i < kept->tile_count; i++) {
        u32 *before = &kept->tiles[i * shape->packet_words];
        u32 first = *TileLayers_Corner(before, 0);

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
 * Runs the game's drawer, which draws the tiles of the layer's map that
 * the screen shows. If the layer only scrolled since the frame before, each
 * tile is followed from where it was then, to move it between frames.
 */
static void TileLayers_Draw(const Unk800966D0 *layer, u32 drawer, const TileShape *shape) {
    u32 *written = gNextPrimitive;
    u32 *packets = written + shape->words_before;
    KeptLayer *kept = TileLayers_Kept(layer, shape);
    s32 across = layer->unk4 >> 16;
    s32 down = layer->unk8 >> 16;
    LayerMove move;
    u32 count;

    move.across = TileLayers_Step(kept->across, across, layer->unk1C * TILE_SIZE);
    move.down = TileLayers_Step(kept->down, down, layer->unk1E * TILE_SIZE);
    Bridge_CallReplaced(drawer);
    count = TileLayers_CountDrawn(shape, written);
    if (count != 0 && kept->tile_count != 0 && abs(move.across) <= LONGEST_SCROLL_STEP
        && abs(move.down) <= LONGEST_SCROLL_STEP) {
        TileLayers_FollowTiles(kept, packets, count, &move);
        TileLayers_AddGoneTiles(kept, packets, count, &move);
    }
    TileLayers_KeepTiles(kept, packets, count);
    kept->across = across;
    kept->down = down;
}

static void TileLayers_DrawBent(const Unk800966D0 *layer) {
    TileLayers_Draw(layer, DRAW_BENT, &gBentShape);
}

static void TileLayers_DrawFlat(const Unk800966D0 *layer) {
    TileLayers_Draw(layer, DRAW_FLAT, &gFlatShape);
}

void TileLayers_Init(void) {
    Native_RegisterInOverlay(DRAW_BENT, NATIVE_FUNCTION(TileLayers_DrawBent), gDrawBentCode);
    Native_RegisterInOverlay(DRAW_FLAT, NATIVE_FUNCTION(TileLayers_DrawFlat), gDrawFlatCode);
}
