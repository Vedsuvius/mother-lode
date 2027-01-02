#include "interpolation.h"

#include <math.h>
#include <string.h>

#ifdef DEVELOPMENT
#include <SDL3/SDL.h>
#endif

#include "camera.h"
#include "corner_match.h"
#include "exact_camera.h"
#include "geometry.h"
#include "gte.h"
#include "ground_view.h"
#include "memory.h"
#include "symbols.h"

/*
 * The most a frame keeps, as many triangles as the renderer keeps of one:
 * a frame with more is shown as the game drew it, with no pictures between
 * it and the next. At the maximum draw distance, Calbania's plains draw
 * about 22,000 triangles and rectangles a frame.
 */
#define OPERATIONS_MOST RENDERER_KEPT_TRIANGLES
/*
 * The longest a frame can have been shown, in seconds, for the next to be
 * drawn part of the way from it: the game's frames last 1 to 3 vblanks, and
 * one shown longer, as before a pause or a load, wasn't a step of motion.
 * A guess at more than any.
 */
#define LONGEST_FRAME 0.1
/*
 * Camera moves between frames that only a cut makes: further than this, in
 * the camera's units, or turning more than this, in radians. Guesses: the
 * camera follows Mega Man by about 64 units a frame running, and turns by
 * at most a few degrees, or tens with a fast flick of the mouse.
 */
#define MOST_CAMERA_STEP 2048.0
#define MOST_CAMERA_TURN (M_PI / 2)
/*
 * Smaller camera moves that only a cut makes. While the camera follows Mega
 * Man, what it looks at moves with him, about 50 units a frame running,
 * and a flick of the mouse turns the camera fast about it: the camera cut
 * if what it looks at moved further than FOLLOWED_STEP_MOST. While the
 * game aims the camera itself, as in cutscenes, a cut starts from a camera
 * standing still: the camera cut if it moved further than both
 * STEP_FROM_STILL_MOST and CAMERA_GROWTH times its move into the frame
 * before, or turned more than both TURN_FROM_STILL_MOST and CAMERA_GROWTH
 * times its turn then. Guesses from the cuts seen: what the camera looks
 * at moved 290 units or more, and the game's own aim moved the camera
 * 1,131 units or more from still, where its moves went 150 units a frame.
 */
#define FOLLOWED_STEP_MOST 256.0
#define STEP_FROM_STILL_MOST 256.0
#define TURN_FROM_STILL_MOST (M_PI / 12)
#define CAMERA_GROWTH 4
/*
 * How much further each side the ground is drawn, in radians: a little
 * more than Mega Man turns in a frame in place, 0x60 of the game's angles,
 * as the camera turns with him (ground_view.h).
 */
#define GROUND_MARGIN (0x80 * 2 * M_PI / ANGLES)

/*
 * The frames kept: one for each of the renderer's picture slots, and the
 * frame shown before the one shown, whose still world past its edges is
 * drawn under it while the camera moves (Interpolation_DrawBefore).
 */
#define FRAMES (RENDERER_PICTURE_SLOTS + 1)

/*
 * How far inside the frame shown's edge, in pixels, a corner can be and
 * still count as past it: the game leaves out what is off the screen as
 * its own camera sees it, in whole pixels, and the frame is drawn from the
 * exact camera, so a triangle that reaches a pixel inside may be missing.
 */
#define EDGE_SLACK 1.0f

/* The edges of the frame shown, as bits. */
#define EDGE_LEFT (1 << 0)
#define EDGE_RIGHT (1 << 1)
#define EDGE_TOP (1 << 2)
#define EDGE_BOTTOM (1 << 3)
#define EDGES (EDGE_LEFT | EDGE_RIGHT | EDGE_TOP | EDGE_BOTTOM)

/*
 * How far a corner can move in a frame, in the camera's units, and still
 * count as standing still: further than its place, worked back from the
 * exact camera each frame, wavers. A guess.
 */
#define STILL_MOST 0.5

typedef enum OperationKind {
    OPERATION_TRIANGLE,
    OPERATION_RECTANGLE,
    OPERATION_LINE,
    OPERATION_FILL
} OperationKind;

/*
 * How a textured triangle's texels moved since the frame before
 * (texel_scroll.h): not at all, or not as a scroll; by a step shorter than
 * half their reach across the triangle each way, a scroll; or by a longer
 * one, the texture going round to where it starts again, how far it
 * scrolled to be told by the other triangles with its texture.
 */
typedef enum TexelChange {
    TEXELS_KEPT,
    TEXELS_SCROLLED,
    TEXELS_WENT_ROUND
} TexelChange;

/*
 * The most textures and steps a frame's scrolls are counted for, to settle
 * how far the texels that went round scrolled. A guess at plenty: one
 * scrolling texture is drawn with one step.
 */
#define TEXTURE_STEPS_MOST 64

/*
 * Where a frame reads texels from is kept by cells of video memory this
 * many pixels across and down: a 4-bit texture page's width, and a
 * sixteenth of a page's height. A guess at small enough: on the bench's
 * tours, the palettes the game loads every frame, in the rows below each
 * display buffer, spoiled no frame.
 */
#define TEXEL_CELL_WIDTH 64
#define TEXEL_CELL_HEIGHT 16
#define TEXEL_CELL_COLUMNS (VRAM_WIDTH / TEXEL_CELL_WIDTH)
#define TEXEL_CELL_ROWS (VRAM_HEIGHT / TEXEL_CELL_HEIGHT)

/* A texture page's texels across and down. */
#define TEXTURE_PAGE_TEXELS 256

/* One of the renderer's calls, as the GPU made it. */
typedef struct Operation {
    OperationKind kind;
    GpuVertex vertices[3];   /* a triangle's, a rectangle's corner first, or a line's two ends */
    CornerMotion motions[3]; /* how each of those moves */
    u32 kept;                /* how many of the renderer's kept triangles it is, which the renderer moves itself */
    s32 left_out;            /* pictures between frames leave it out (Interpolation_SettleNear) */
    s32 reads_frame;         /* its texels are its own frame's pixels, as drawn before it (Interpolation_KeepTexelArea) */
    s32 see_through_before;  /* they draw it see-through, as the frame before did, with blend_before */
    u32 blend_before;
    s32 color_changes;       /* a triangle's or rectangle's colour changed since the frame before, from color_before */
    u32 color_before;
    TexelChange texels;      /* how a triangle's texels moved since the frame before */
    s16 texels_before[3][2]; /* each corner's u and v in the frame before, where they moved */
    s16 texel_step[2];       /* how far a scrolled triangle's texels scrolled */
    s16 texel_repeat[2];     /* if they went round, how far its texture goes before it repeats, or 0 each way */
    s16 texel_first[2];      /* and where along each it starts (TextureStart) */
    GpuStyle style;          /* a triangle's, a rectangle's or a line's */
    s32 x;                   /* a fill's corner */
    s32 y;
    s32 width;               /* a rectangle's or a fill's */
    s32 height;
    u16 pixel;               /* a fill's */
} Operation;

/* How far the triangles with a texture scrolled in a frame, and how many did. */
typedef struct TextureStep {
    const GpuStyle *style; /* one of the triangles', with the texture page and CLUT */
    s16 step[2];
    u32 count;
} TextureStep;

/*
 * The most textures that go round whose starts are kept. A guess at plenty:
 * the Abandoned Mine's column of light is the one known.
 */
#define TEXTURE_STARTS_KEPT 16

/* Further on than any texel: where a texture starts until a triangle of it shows where. */
#define START_UNKNOWN 0x7FFF

/* Where a texture that goes round starts its repeat along u and v, as far as its triangles showed it. */
typedef struct TextureStart {
    GpuStyle texture; /* a triangle's, with the texture page and CLUT */
    s16 first[2];
} TextureStart;

/*
 * A texture the game animates gets its next picture sent to the same place
 * in video memory every frame or every few, as the water in Calbania
 * island's tanks does, 16 by 32 pixels at (944, 416) every frame. Pixels
 * that go where the same rectangle of them went the same way (TransferKind)
 * this many frames ago or less are taken to be one, and don't stop a frame
 * that reads them as texels being drawn again (Interpolation_NoteTransfer):
 * they did, and wherever the water was in view no pictures were drawn
 * between the game's frames. A guess at how slow an animation can be; the
 * pause screen's transfers over textures, which must stop it, are a move
 * as it starts and a load as it ends.
 *
 * A texture the game scrolls by moving it is one too: each frame it goes
 * to its place in two pieces, split a pixel further along, as a strip 16
 * by 64 pixels at (560, 320) does in a ruin of Saul Kada's island, in
 * view from most of it. So the rectangle need only be as wide and as far
 * across as the one before and overlap it down, or the same the other way.
 */
#define ANIMATION_FRAMES_APART_MOST 8

/* How many of the latest transfers' places are kept to tell a repeated one by. */
#define TRANSFERS_KEPT 16

/* Where pixels went into video memory, and during which frame, as the frames started are counted. */
typedef struct Transfer {
    TransferKind kind;
    s32 x;
    s32 y;
    s32 width;
    s32 height;
    u32 frame_number;
} Transfer;

/*
 * The most of a frame's triangles with a corner near the camera that are
 * listed for the next frame to find its own among. A guess at plenty: a
 * turn through the houses of Calbania's village listed 43 at most.
 */
#define NEAR_TRIANGLES_MOST 1024

/* How far the exact camera moved from one frame to the next, in the camera's units, and turned, in radians. */
typedef struct CameraMove {
    double step;
    double turn;
} CameraMove;

/* A frame the game draws into a display buffer, kept to draw again. */
typedef struct Frame {
    u32 number;    /* counting the frames started, to tell which started first */
    u32 slot;      /* the renderer's picture slot it is drawn again into, while it is drawn into or shown */
    s32 recording; /* the game is drawing it, and it hasn't been shown */
    s32 drawable;  /* it can be drawn again: only what it keeps went into its buffer */
    s32 x;         /* its display buffer, in video memory */
    s32 y;
    s32 width;
    s32 height;
    s32 has_exact_camera; /* there was an exact camera when it was drawn */
    CameraPose exact_camera;
    CameraMove camera_move; /* from the frame shown before it, if both had an exact camera */
    s32 follows_player;     /* the game's camera followed Mega Man */
    VECTOR followed;        /* what it looked at */
    s32 dissolves;          /* it draws the picture the frame before left again (Interpolation_NoteDissolving) */
    /* the cells of video memory it reads texels from, a row of cells to each, a bit to each cell across */
    u16 texel_cells[TEXEL_CELL_ROWS];
    u32 count;
    Operation operations[OPERATIONS_MOST];
    /* which of its triangles have a corner near the camera, if no more than can be listed */
    u32 near_count;
    u32 near[NEAR_TRIANGLES_MOST];
} Frame;

/*
 * What was last copied from a frame being drawn (Interpolation_NoteModelCopied):
 * from which, 0 for none, after how many of its operations, and from where
 * to where in video memory.
 */
typedef struct ModelCopy {
    u32 frame_number;
    u32 operations;
    s32 from_x;
    s32 from_y;
    s32 x;
    s32 y;
    s32 width;
    s32 height;
} ModelCopy;

static ModelCopy gModelCopy;

/*
 * A fraction of the way from the frame before to the frame shown, and
 * where the exact camera is then and in the frame shown, if there is one
 * in both frames to move between.
 */
typedef struct Moment {
    double fraction;
    s32 exact_camera_moves;
    CameraPose exact_now;
    CameraPose exact_then;
} Moment;

/* A triangle of the frame before that the frame shown lacks past its edges (Interpolation_FindPastEdges). */
typedef struct PastEdge {
    u32 operation; /* which of the frame before's */
    s32 kept;      /* the renderer keeps it, and moves it itself (Interpolation_KeepPastEdges) */
} PastEdge;

/* A rotation as a unit quaternion: one turns smoothly into another by slerp. */
typedef struct Quaternion {
    double w;
    double x;
    double y;
    double z;
} Quaternion;

static s32 gOn;
static Frame gFrames[FRAMES];
static u32 gFramesStarted;
static Frame *gShown;        /* the frame shown, or NULL */
static Frame *gBefore;       /* the frame shown before it, if it was shown no longer than a frame takes, or NULL */
static s32 gShownMoves;      /* whether a corner of it can move, so that drawing it again changes it */
static double gShownSeconds; /* when it started to be shown */
/* How long the frame before it was shown, which it takes to show too; 0 to show it as it is. */
static double gShownLength;
/*
 * The triangles of the frame before that the frame shown lacks past its
 * edges, as indices into its operations (Interpolation_FindPastEdges).
 */
static PastEdge gPastEdges[OPERATIONS_MOST];
static u32 gPastEdgeCount;
static const Camera *gGameCamera;
static TextureStart gTextureStarts[TEXTURE_STARTS_KEPT];
static u32 gTextureStartCount;
static u32 gNextTextureStart; /* the one to make anew when they are all taken: the one made longest ago */
static Transfer gTransfers[TRANSFERS_KEPT];
static u32 gTransferCount;
static u32 gNextTransfer; /* the one to note anew when they are all taken: the one noted longest ago */

void Interpolation_Init(void) {
    gGameCamera = Memory_HostAddress(Symbols_AddressOf("gCamera"));
}

/* The renderer, if it can draw pictures. */
static const Renderer *Interpolation_Renderer(void) {
    const Renderer *renderer = Gpu_Renderer();

    return renderer->start_picture != NULL ? renderer : NULL;
}

void Interpolation_SetOn(s32 on) {
    u32 i;

    gOn = on && Interpolation_Renderer() != NULL;
    GroundView_SetMargin(gOn ? GROUND_MARGIN : 0);
    if (gOn) {
        return;
    }
    gShown = NULL;
    gBefore = NULL;
    for (i = 0; i < FRAMES; i++) {
        gFrames[i].recording = FALSE;
    }
}

/*
 * Whether a corner can be drawn part of the way from where it was: it has
 * a place in the world, projected exactly or beyond the GTE's limits.
 */
static s32 Interpolation_CanMove(const PreciseVertex *corner) {
    return gOn && corner->in_world && (corner->exact || corner->beyond);
}

void Interpolation_NoteProjected(const PreciseVertex *corner) {
    if (Interpolation_CanMove(corner)) {
        CornerMatch_Projected(corner);
    }
}

CornerMotion Interpolation_Motion(const PreciseVertex *corner, s32 from_exact_camera) {
    CornerMotion motion = {0};
    const CornerPlace *before;

    if (!Interpolation_CanMove(corner)) {
        return motion;
    }
    motion.known = TRUE;
    motion.from_exact_camera = from_exact_camera;
    memcpy(motion.now.world, corner->world, sizeof(motion.now.world));
    memcpy(motion.now.view, corner->view, sizeof(motion.now.view));
    memcpy(motion.screen_scale, corner->screen_scale, sizeof(motion.screen_scale));
    before = CornerMatch_Drawn(corner);
    if (before != NULL) {
        motion.seen_before = TRUE;
        motion.before = *before;
    }
    return motion;
}

CornerMotion Interpolation_ScreenMotion(s32 across, s32 down) {
    CornerMotion motion = {0};

    motion.known = gOn;
    motion.flat = TRUE;
    motion.on_screen = TRUE;
    motion.screen_before[0] = across;
    motion.screen_before[1] = down;
    return motion;
}

CornerMotion Interpolation_MotionAbout(const PreciseVertex *point, s32 from_exact_camera, s32 shape_across,
                                       s32 shape_down) {
    CornerMotion motion = Interpolation_Motion(point, from_exact_camera);

    motion.flat = TRUE;
    motion.shape_before[0] = shape_across;
    motion.shape_before[1] = shape_down;
    return motion;
}

/* Whether a frame's display buffer and a rectangle of video memory overlap. */
static s32 Interpolation_Overlap(const Frame *frame, s32 x, s32 y, s32 width, s32 height) {
    return x < frame->x + frame->width && x + width > frame->x && y < frame->y + frame->height
        && y + height > frame->y;
}

/* Whether a rectangle of video memory is inside a frame's display buffer. */
static s32 Interpolation_Inside(const Frame *frame, s32 x, s32 y, s32 width, s32 height) {
    return x >= frame->x && y >= frame->y && x + width <= frame->x + frame->width
        && y + height <= frame->y + frame->height;
}

/*
 * The cells across that video memory from `left` to `right`, inclusive, is
 * in, as the bits of a row of them: past the right edge, round from the
 * left, as the GPU reads it.
 */
static u16 Interpolation_CellColumns(s32 left, s32 right) {
    u16 columns = 0;
    s32 column;

    for (column = left / TEXEL_CELL_WIDTH;
         column <= right / TEXEL_CELL_WIDTH && column - left / TEXEL_CELL_WIDTH < TEXEL_CELL_COLUMNS; column++) {
        columns |= 1 << (column % TEXEL_CELL_COLUMNS);
    }
    return columns;
}

/* Whether a frame reads texels from anywhere in a rectangle of video memory. */
static s32 Interpolation_ReadsTexelsIn(const Frame *frame, s32 x, s32 y, s32 width, s32 height) {
    u16 columns = Interpolation_CellColumns(x, x + width - 1);
    s32 row;

    for (row = y / TEXEL_CELL_HEIGHT; row <= (y + height - 1) / TEXEL_CELL_HEIGHT && row < TEXEL_CELL_ROWS; row++) {
        if (frame->texel_cells[row] & columns) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * Something went into video memory that a frame drawn again over it
 * couldn't have, or where a frame reads texels from, which drawing it again
 * would read changed: as the pause screen starts, the game copies the frame
 * over textures, to draw it dimmed behind the pause, and as it ends it
 * loads the textures back over the copy.
 */
static void Interpolation_Spoil(s32 x, s32 y, s32 width, s32 height) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if (Interpolation_Overlap(&gFrames[i], x, y, width, height)
            || Interpolation_ReadsTexelsIn(&gFrames[i], x, y, width, height)) {
            gFrames[i].drawable = FALSE;
        }
    }
}

/*
 * The next picture of a texture the game animates went into video memory:
 * a frame that reads its texels can still be drawn again, and shows the
 * texture's next picture a moment early, which nothing gives away. Only a
 * frame it went over is spoiled.
 */
static void Interpolation_SpoilDrawnOver(s32 x, s32 y, s32 width, s32 height) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if (Interpolation_Overlap(&gFrames[i], x, y, width, height)) {
            gFrames[i].drawable = FALSE;
        }
    }
}

/* A display buffer is the size of the display; the game draws elsewhere only for its own uses. */
static s32 Interpolation_IsDisplayBuffer(s32 width, s32 height) {
    return (u32)width == gGpuDisplay.width && (u32)height == gGpuDisplay.height;
}

/* The frame being drawn into a display buffer that a rectangle of video memory is inside, if there is one. */
static Frame *Interpolation_Recording(s32 x, s32 y, s32 width, s32 height) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if (gFrames[i].recording && Interpolation_Inside(&gFrames[i], x, y, width, height)) {
            return &gFrames[i];
        }
    }
    return NULL;
}

/* A frame neither shown, nor the frame before, nor being drawn into, or NULL. */
static Frame *Interpolation_FreeFrame(void) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if (&gFrames[i] != gShown && &gFrames[i] != gBefore && !gFrames[i].recording) {
            return &gFrames[i];
        }
    }
    return NULL;
}

/* Whether a picture slot of the renderer is the frame shown's or a frame's being drawn into. */
static s32 Interpolation_SlotTaken(u32 slot) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if ((&gFrames[i] == gShown || gFrames[i].recording) && gFrames[i].slot == slot) {
            return TRUE;
        }
    }
    return FALSE;
}

/* A picture slot of the renderer no frame shown or drawn into has, which the frame before needs no more. */
static s32 Interpolation_FreeSlot(u32 *slot) {
    for (*slot = 0; *slot < RENDERER_PICTURE_SLOTS; (*slot)++) {
        if (!Interpolation_SlotTaken(*slot)) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Starts keeping a frame drawn into a display buffer, from what the buffer holds now, if a slot is free. */
static Frame *Interpolation_StartFrame(s32 x, s32 y, s32 width, s32 height) {
    Frame *frame = Interpolation_FreeFrame();
    u32 slot;

    if (frame == NULL || !Interpolation_FreeSlot(&slot)) {
        return NULL;
    }
    frame->slot = slot;
    frame->number = ++gFramesStarted;
    frame->recording = TRUE;
    frame->drawable = TRUE;
    frame->x = x;
    frame->y = y;
    frame->width = width;
    frame->height = height;
    frame->has_exact_camera = ExactCamera_Pose(&frame->exact_camera);
    frame->follows_player = gGameCamera->mode == CAMERA_FOLLOW;
    frame->followed = gGameCamera->target;
    frame->dissolves = FALSE;
    memset(frame->texel_cells, 0, sizeof(frame->texel_cells));
    frame->count = 0;
    Interpolation_Renderer()->keep_picture_start(slot, x, y, width, height);
    return frame;
}

/*
 * Starts keeping a frame drawn into the display buffer a rectangle of video
 * memory is part of: one a frame was drawn into before, at the display's
 * size now. NULL if it is part of none.
 */
static Frame *Interpolation_StartFrameAround(s32 x, s32 y, s32 width, s32 height) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        const Frame *drawn = &gFrames[i];

        if (Interpolation_IsDisplayBuffer(drawn->width, drawn->height)
            && Interpolation_Inside(drawn, x, y, width, height)) {
            return Interpolation_StartFrame(drawn->x, drawn->y, drawn->width, drawn->height);
        }
    }
    return NULL;
}

/*
 * Where to keep an operation that draws into a rectangle of video memory:
 * the next of the frame being drawn into the display buffer it is inside,
 * as the game draws parts of a frame, such as its minimap, with a drawing
 * area of their own; or of a new frame, if it is a display buffer, as the
 * game clears one to start a frame, or part of one, as a wipe's frames
 * start in a strip of it (screen_fade.h). NULL if it can't be kept, which spoils
 * whatever the operation draws over, or if it draws nothing, as the fill
 * the game clears all of video memory with does: the PS1 takes its width
 * of 1024 as none.
 */
static Operation *Interpolation_Add(OperationKind kind, s32 x, s32 y, s32 width, s32 height) {
    Frame *frame;
    Operation *operation;

    if (!gOn || width <= 0 || height <= 0) {
        return NULL;
    }
    frame = Interpolation_Recording(x, y, width, height);
    if (frame == NULL && Interpolation_IsDisplayBuffer(width, height)) {
        frame = Interpolation_StartFrame(x, y, width, height);
    } else if (frame == NULL) {
        frame = Interpolation_StartFrameAround(x, y, width, height);
    }
    if (frame == NULL || frame->count == OPERATIONS_MOST) {
        Interpolation_Spoil(x, y, width, height);
        return NULL;
    }
    operation = &frame->operations[frame->count++];
    operation->kind = kind;
    operation->color_changes = FALSE;
    operation->reads_frame = FALSE;
    operation->texels = TEXELS_KEPT;
    return operation;
}

/* Keeps a primitive that draws inside `drawn`. */
static Operation *Interpolation_AddDrawnIn(OperationKind kind, const GpuStyle *style, GpuBounds drawn) {
    Operation *operation = Interpolation_Add(kind, drawn.left, drawn.top, drawn.right - drawn.left + 1,
                                             drawn.bottom - drawn.top + 1);

    if (operation != NULL) {
        operation->style = *style;
    }
    return operation;
}

static GpuBounds Interpolation_DrawingArea(const GpuStyle *style) {
    GpuBounds area = {style->area_left, style->area_top, style->area_right, style->area_bottom};

    return area;
}

/* A primitive draws into its drawing area. */
static Operation *Interpolation_AddPrimitive(OperationKind kind, const GpuStyle *style) {
    return Interpolation_AddDrawnIn(kind, style, Interpolation_DrawingArea(style));
}

/*
 * Where a rectangle draws: in its drawing area, or, where that is wider
 * than any display buffer, in the part of it the rectangle covers. The
 * description at the bottom of Roll's development screen is letters well
 * inside the frame, with a drawing area that runs from its box to video
 * memory's right edge.
 */
static GpuBounds Interpolation_RectangleDrawnIn(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style) {
    GpuBounds area = Interpolation_DrawingArea(style);

    if (area.right - area.left < (s32)gGpuDisplay.width) {
        return area;
    }
    area.left = MAX(area.left, corner->x);
    area.top = MAX(area.top, corner->y);
    area.right = MIN(area.right, corner->x + width - 1);
    area.bottom = MIN(area.bottom, corner->y + height - 1);
    return area;
}

/* A vertex's texel along u, axis 0, or v, axis 1. */
static s32 Interpolation_Texel(const GpuVertex *vertex, u32 axis) {
    return axis == 0 ? vertex->u : vertex->v;
}

/* A triangle's least texel along an axis. */
static s32 Interpolation_LeastTexel(const Operation *operation, u32 axis) {
    s32 least = Interpolation_Texel(&operation->vertices[0], axis);
    u32 corner;

    for (corner = 1; corner < 3; corner++) {
        least = MIN(least, Interpolation_Texel(&operation->vertices[corner], axis));
    }
    return least;
}

/* How far a triangle's texels reach along an axis: from its corners' least to their most. */
static s32 Interpolation_TexelReach(const Operation *operation, u32 axis) {
    s32 most = Interpolation_Texel(&operation->vertices[0], axis);
    u32 corner;

    for (corner = 1; corner < 3; corner++) {
        most = MAX(most, Interpolation_Texel(&operation->vertices[corner], axis));
    }
    return most - Interpolation_LeastTexel(operation, axis);
}

/* The texels a triangle's corners reach, in its texture page. */
static GpuBounds Interpolation_TriangleTexels(const Operation *operation) {
    GpuBounds texels;

    texels.left = Interpolation_LeastTexel(operation, 0);
    texels.right = texels.left + Interpolation_TexelReach(operation, 0);
    texels.top = Interpolation_LeastTexel(operation, 1);
    texels.bottom = texels.top + Interpolation_TexelReach(operation, 1);
    return texels;
}

/* The texels a rectangle reads, in its texture page, from its corner's on. */
static GpuBounds Interpolation_RectangleTexels(const GpuVertex *corner, s32 width, s32 height) {
    GpuBounds texels;

    texels.left = corner->u;
    texels.top = corner->v;
    texels.right = corner->u + width - 1;
    texels.bottom = corner->v + height - 1;
    return texels;
}

/* The frame whose operations an operation kept is among. */
static Frame *Interpolation_FrameOf(const Operation *operation) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if (operation >= gFrames[i].operations && operation < gFrames[i].operations + OPERATIONS_MOST) {
            return &gFrames[i];
        }
    }
    return NULL;
}

/* How many texels a pixel of video memory holds at a texture depth. */
static s32 Interpolation_TexelsPerPixel(u32 depth) {
    switch (depth) {
    case DEPTH_4_BIT:
        return 4;
    case DEPTH_8_BIT:
        return 2;
    default:
        return 1;
    }
}

/*
 * The video memory, inclusive, that a primitive reads texels from, from
 * those it reaches in its texture page; with a texture window, which
 * repeats a part of the page, from anywhere in the page.
 */
static GpuBounds Interpolation_TexelArea(const GpuStyle *style, GpuBounds texels) {
    s32 per_pixel = Interpolation_TexelsPerPixel(style->texture_depth);
    GpuBounds area;

    if (style->window_mask_x != 0 || style->window_mask_y != 0) {
        texels.left = 0;
        texels.top = 0;
        texels.right = TEXTURE_PAGE_TEXELS - 1;
        texels.bottom = TEXTURE_PAGE_TEXELS - 1;
    }
    area.left = style->page_x + texels.left / per_pixel;
    area.top = style->page_y + texels.top;
    area.right = style->page_x + texels.right / per_pixel;
    area.bottom = style->page_y + texels.bottom;
    return area;
}

/*
 * Keeps where in video memory a primitive kept reads texels from, if it is
 * textured: its frame can't be drawn again once something else goes there
 * (Interpolation_Spoil). Its palette isn't kept: the game loads some every
 * frame, such as Mega Man's at (0, 240), which would spoil every frame.
 *
 * A primitive can read the buffer its own frame is drawn into, as the
 * strips do that the game draws a hot desert's or the sea bed's wavering
 * picture with, each a row of the picture drawn so far put back a little
 * to one side. Such a one is noted: a picture between frames must draw it
 * from what that picture holds by then, which the renderer can't do for a
 * triangle it keeps (Interpolation_KeepShown).
 */
static void Interpolation_KeepTexelArea(Operation *operation, GpuBounds texels) {
    Frame *frame;
    GpuBounds area;
    u16 columns;
    s32 row;

    if (!operation->style.textured) {
        return;
    }
    frame = Interpolation_FrameOf(operation);
    area = Interpolation_TexelArea(&operation->style, texels);
    operation->reads_frame = Interpolation_Overlap(frame, area.left, area.top, area.right - area.left + 1,
                                                   area.bottom - area.top + 1);
    columns = Interpolation_CellColumns(area.left, area.right);
    for (row = area.top / TEXEL_CELL_HEIGHT; row <= area.bottom / TEXEL_CELL_HEIGHT && row < TEXEL_CELL_ROWS; row++) {
        frame->texel_cells[row] |= columns;
    }
}

/* Keeps how a triangle's texels moved since the frame before, from its corners' texels then (see TexelChange). */
static void Interpolation_KeepTexels(Operation *operation, const TexelsBefore *texels_before) {
    u32 corner;
    u32 axis;

    if (texels_before == NULL) {
        return;
    }
    operation->texels = TEXELS_SCROLLED;
    for (axis = 0; axis < 2; axis++) {
        operation->texel_repeat[axis] = 0;
        operation->texel_first[axis] = 0;
        for (corner = 0; corner < 3; corner++) {
            operation->texels_before[corner][axis] = texels_before->corners[corner][axis];
        }
        operation->texel_step[axis] = Interpolation_Texel(&operation->vertices[0], axis)
                                    - texels_before->corners[0][axis];
        if (operation->texel_step[axis] != 0
            && ABS(operation->texel_step[axis]) * 2 >= Interpolation_TexelReach(operation, axis)) {
            operation->texels = TEXELS_WENT_ROUND;
        }
    }
}

void Interpolation_KeepTriangle(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2,
                                const CornerMotion *m0, const CornerMotion *m1, const CornerMotion *m2,
                                const GpuStyle *style, const u32 *color_before, const TexelsBefore *texels_before) {
    Operation *operation = Interpolation_AddPrimitive(OPERATION_TRIANGLE, style);

    if (operation == NULL) {
        return;
    }
    operation->vertices[0] = *v0;
    operation->vertices[1] = *v1;
    operation->vertices[2] = *v2;
    operation->motions[0] = *m0;
    operation->motions[1] = *m1;
    operation->motions[2] = *m2;
    operation->color_changes = color_before != NULL;
    if (color_before != NULL) {
        operation->color_before = *color_before;
    }
    Interpolation_KeepTexels(operation, texels_before);
    Interpolation_KeepTexelArea(operation, Interpolation_TriangleTexels(operation));
}

void Interpolation_NoteModelCopied(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y) {
    const Frame *frame = Interpolation_Recording(from_x, from_y, width, height);

    gModelCopy.frame_number = 0;
    if (frame == NULL) {
        return;
    }
    gModelCopy.frame_number = frame->number;
    gModelCopy.operations = frame->count;
    gModelCopy.from_x = from_x;
    gModelCopy.from_y = from_y;
    gModelCopy.x = x;
    gModelCopy.y = y;
    gModelCopy.width = width;
    gModelCopy.height = height;
}

/* The frame being drawn, if a rectangle drawn in it shows all of what was last copied from it, or NULL. */
static Frame *Interpolation_FrameOfCopy(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style) {
    Frame *frame = Interpolation_Recording(corner->x, corner->y, width, height);

    if (frame == NULL || frame->number != gModelCopy.frame_number || !style->textured
        || style->texture_depth != DEPTH_15_BIT || (s32)style->page_x + corner->u != gModelCopy.x
        || (s32)style->page_y + corner->v != gModelCopy.y || width != gModelCopy.width
        || height != gModelCopy.height) {
        return NULL;
    }
    return frame;
}

/*
 * Keeps what was copied from a frame where a rectangle shows the copy: the
 * triangles drawn before it was made, moved there and drawn inside it, in
 * front of the world and the box it is in.
 */
static void Interpolation_KeepModel(Frame *frame, const GpuVertex *corner) {
    GpuBounds shown = {corner->x, corner->y, corner->x + gModelCopy.width - 1, corner->y + gModelCopy.height - 1};
    s32 across = corner->x - gModelCopy.from_x;
    s32 down = corner->y - gModelCopy.from_y;
    u32 i;
    u32 vertex;

    for (i = 0; i < gModelCopy.operations && frame->count < OPERATIONS_MOST; i++) {
        Operation *moved;

        if (frame->operations[i].kind != OPERATION_TRIANGLE) {
            continue;
        }
        moved = &frame->operations[frame->count++];
        *moved = frame->operations[i];
        for (vertex = 0; vertex < 3; vertex++) {
            moved->vertices[vertex].x += across;
            moved->vertices[vertex].y += down;
            moved->vertices[vertex].precise_x += across;
            moved->vertices[vertex].precise_y += down;
        }
        moved->style.area_left = shown.left;
        moved->style.area_top = shown.top;
        moved->style.area_right = shown.right;
        moved->style.area_bottom = shown.bottom;
        moved->style.area_before = shown;
        moved->style.in_front = TRUE;
    }
}

void Interpolation_KeepRectangle(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style,
                                 const u32 *color_before, const CornerMotion *motion) {
    Frame *copied = Interpolation_FrameOfCopy(corner, width, height, style);
    Operation *operation;

    if (copied != NULL) {
        Interpolation_KeepModel(copied, corner);
        return;
    }
    operation = Interpolation_AddDrawnIn(OPERATION_RECTANGLE, style,
                                         Interpolation_RectangleDrawnIn(corner, width, height, style));
    if (operation == NULL) {
        return;
    }
    operation->vertices[0] = *corner;
    operation->width = width;
    operation->height = height;
    operation->color_changes = color_before != NULL;
    if (color_before != NULL) {
        operation->color_before = *color_before;
    }
    operation->motions[0].known = FALSE;
    if (motion != NULL) {
        operation->motions[0] = *motion;
    }
    Interpolation_KeepTexelArea(operation, Interpolation_RectangleTexels(corner, width, height));
}

void Interpolation_KeepLine(const GpuVertex *from, const GpuVertex *to, const CornerMotion motions[2],
                            const GpuStyle *style) {
    Operation *operation = Interpolation_AddPrimitive(OPERATION_LINE, style);

    if (operation == NULL) {
        return;
    }
    operation->vertices[0] = *from;
    operation->vertices[1] = *to;
    operation->motions[0] = motions[0];
    operation->motions[1] = motions[1];
}

void Interpolation_KeepFill(s32 x, s32 y, s32 width, s32 height, u16 pixel) {
    Operation *operation = Interpolation_Add(OPERATION_FILL, x, y, width, height);

    if (operation == NULL) {
        return;
    }
    operation->x = x;
    operation->y = y;
    operation->width = width;
    operation->height = height;
    operation->pixel = pixel;
}

/* Whether a length from `start` and another overlap. */
static s32 Interpolation_LengthsOverlap(s32 start, s32 length, s32 other_start, s32 other_length) {
    return start < other_start + other_length && other_start < start + length;
}

/* Whether a rectangle is a transfer's own, or a piece of the same strip that overlaps it along the strip. */
static s32 Interpolation_IsTransferAgain(const Transfer *transfer, s32 x, s32 y, s32 width, s32 height) {
    s32 same_across = transfer->x == x && transfer->width == width;
    s32 same_down = transfer->y == y && transfer->height == height;

    return (same_across && Interpolation_LengthsOverlap(y, height, transfer->y, transfer->height))
        || (same_down && Interpolation_LengthsOverlap(x, width, transfer->x, transfer->width));
}

/* The latest transfer kept that a rectangle of pixels going the same way repeats, or NULL. */
static Transfer *Interpolation_TransferBefore(TransferKind kind, s32 x, s32 y, s32 width, s32 height) {
    Transfer *latest = NULL;
    u32 i;

    for (i = 0; i < gTransferCount; i++) {
        Transfer *transfer = &gTransfers[i];

        if (transfer->kind == kind && Interpolation_IsTransferAgain(transfer, x, y, width, height)
            && (latest == NULL || transfer->frame_number > latest->frame_number)) {
            latest = transfer;
        }
    }
    return latest;
}

/* Room for one more transfer: the oldest kept, once there is none left. */
static Transfer *Interpolation_NewTransfer(void) {
    Transfer *transfer;

    if (gTransferCount < TRANSFERS_KEPT) {
        return &gTransfers[gTransferCount++];
    }
    transfer = &gTransfers[gNextTransfer];
    gNextTransfer = (gNextTransfer + 1) % TRANSFERS_KEPT;
    return transfer;
}

/*
 * Whether pixels went the same way to this place a few frames ago or less;
 * either way, notes that they go there now, in place of the transfer they
 * repeat if there is one.
 */
static s32 Interpolation_IsRepeatedTransfer(TransferKind kind, s32 x, s32 y, s32 width, s32 height) {
    Transfer *transfer = Interpolation_TransferBefore(kind, x, y, width, height);
    s32 repeated = FALSE;

    if (transfer != NULL) {
        repeated = gFramesStarted - transfer->frame_number <= ANIMATION_FRAMES_APART_MOST;
    } else {
        transfer = Interpolation_NewTransfer();
    }
    transfer->kind = kind;
    transfer->x = x;
    transfer->y = y;
    transfer->width = width;
    transfer->height = height;
    transfer->frame_number = gFramesStarted;
    return repeated;
}

void Interpolation_NoteTransfer(TransferKind kind, s32 x, s32 y, s32 width, s32 height) {
    if (Interpolation_IsRepeatedTransfer(kind, x, y, width, height)) {
        Interpolation_SpoilDrawnOver(x, y, width, height);
    } else {
        Interpolation_Spoil(x, y, width, height);
    }
}

void Interpolation_NoteDissolving(const GpuStyle *style) {
    Frame *frame = Interpolation_Recording(style->area_left, style->area_top, style->area_right - style->area_left + 1,
                                           style->area_bottom - style->area_top + 1);

    if (frame != NULL) {
        frame->dissolves = TRUE;
    }
}

/* How many of an operation's vertices can move: a triangle's corners, a rectangle's first, a line's ends. */
static u32 Interpolation_MovingVertices(OperationKind kind) {
    switch (kind) {
    case OPERATION_TRIANGLE:
        return 3;
    case OPERATION_RECTANGLE:
        return 1;
    case OPERATION_LINE:
        return 2;
    default:
        return 0;
    }
}

static s32 Interpolation_SameTexture(const GpuStyle *a, const GpuStyle *b) {
    return a->page_x == b->page_x && a->page_y == b->page_y && a->clut_x == b->clut_x && a->clut_y == b->clut_y;
}

/* Counts by texture and step the triangles of a frame whose texels scrolled, as far as there is room. */
static u32 Interpolation_CountTextureSteps(const Frame *frame, TextureStep steps[TEXTURE_STEPS_MOST]) {
    u32 count = 0;
    u32 i;
    u32 j;

    for (i = 0; i < frame->count; i++) {
        const Operation *operation = &frame->operations[i];

        if (operation->texels != TEXELS_SCROLLED) {
            continue;
        }
        for (j = 0; j < count; j++) {
            if (Interpolation_SameTexture(steps[j].style, &operation->style)
                && memcmp(steps[j].step, operation->texel_step, sizeof(steps[j].step)) == 0) {
                break;
            }
        }
        if (j < count) {
            steps[j].count++;
        } else if (count < TEXTURE_STEPS_MOST) {
            steps[count].style = &operation->style;
            memcpy(steps[count].step, operation->texel_step, sizeof(steps[count].step));
            steps[count].count = 1;
            count++;
        }
    }
    return count;
}

/*
 * Whether texels that went round, by `jump`, were a texture scrolling by
 * `step` going round: they went back against the scroll, and stayed put
 * along an axis it doesn't scroll along, as a ring of light about the
 * Abandoned Mine's pedestal, turning, steps its texels across its texture,
 * which the column of light it is about scrolls down.
 */
static s32 Interpolation_WentRoundWith(const s16 jump[2], const s16 step[2]) {
    u32 axis;

    for (axis = 0; axis < 2; axis++) {
        if (step[axis] == 0 ? jump[axis] != 0 : (jump[axis] < 0) == (step[axis] < 0)) {
            return FALSE;
        }
    }
    return TRUE;
}

/* The kept start of a texture, made anew if there is none, in place of the one made longest ago if need be. */
static TextureStart *Interpolation_TextureStart(const GpuStyle *texture) {
    TextureStart *start;
    u32 i;

    for (i = 0; i < gTextureStartCount; i++) {
        if (Interpolation_SameTexture(&gTextureStarts[i].texture, texture)) {
            return &gTextureStarts[i];
        }
    }
    if (gTextureStartCount < TEXTURE_STARTS_KEPT) {
        start = &gTextureStarts[gTextureStartCount++];
    } else {
        start = &gTextureStarts[gNextTextureStart];
        gNextTextureStart = (gNextTextureStart + 1) % TEXTURE_STARTS_KEPT;
    }
    start->texture = *texture;
    start->first[0] = START_UNKNOWN;
    start->first[1] = START_UNKNOWN;
    return start;
}

/*
 * Notes where a texture starts along an axis, `first`, from a triangle of it
 * that went round, by `step` and `repeat`. The game keeps each triangle's
 * least texel within a repeat from the start, taking it round as it would
 * leave, so one that just went round is less than a step on from the start,
 * or scrolling back, less than a step back from the repeat's end: the start
 * is no further on than `furthest`, and less than a step before it. A
 * texture drawn in rows of triangles that go round in frames of their own
 * needn't show its start in any one frame, so what they show is kept from
 * frame to frame: the start is moved to the furthest a triangle shows it can
 * be when it is further on than that, or a step or more before it, as no
 * triangle of the texture it was noted for would show.
 */
static void Interpolation_NoteTextureStart(s16 *first, const Operation *went_round, u32 axis, s32 step, s32 repeat) {
    s32 least = Interpolation_LeastTexel(went_round, axis);
    s32 furthest = step > 0 ? least : least - repeat - step;

    if (*first > furthest || *first <= furthest - ABS(step)) {
        *first = furthest;
    }
}

/* Gives each triangle of a frame whose texels went round where its texture starts, as noted from them all. */
static void Interpolation_GiveTextureStarts(Frame *frame) {
    u32 i;

    for (i = 0; i < frame->count; i++) {
        Operation *operation = &frame->operations[i];
        s32 went_round = operation->texel_repeat[0] != 0 || operation->texel_repeat[1] != 0;

        if (operation->texels == TEXELS_SCROLLED && went_round) {
            memcpy(operation->texel_first, Interpolation_TextureStart(&operation->style)->first,
                   sizeof(operation->texel_first));
        }
    }
}

/*
 * The triangles of a frame whose texels went round take the step most of
 * those with their texture that scrolled took, from where their texels were,
 * if they went round with it: a scrolling texture is drawn with the same
 * step all over, and goes round where the next row or column would be its
 * first again. That step and the one they went back by add up to how far
 * the texture goes before it repeats. Otherwise, they are drawn as they are.
 */
static void Interpolation_SettleTexelsRound(Frame *frame) {
    TextureStep steps[TEXTURE_STEPS_MOST];
    u32 step_count = Interpolation_CountTextureSteps(frame, steps);
    const TextureStep *most;
    TextureStart *start;
    u32 axis;
    u32 i;
    u32 j;

    for (i = 0; i < frame->count; i++) {
        Operation *operation = &frame->operations[i];

        if (operation->texels != TEXELS_WENT_ROUND) {
            continue;
        }
        most = NULL;
        for (j = 0; j < step_count; j++) {
            if (Interpolation_SameTexture(steps[j].style, &operation->style)
                && (most == NULL || steps[j].count > most->count)) {
                most = &steps[j];
            }
        }
        if (most != NULL && Interpolation_WentRoundWith(operation->texel_step, most->step)) {
            start = Interpolation_TextureStart(&operation->style);
            for (axis = 0; axis < 2; axis++) {
                operation->texel_repeat[axis] = ABS(most->step[axis] - operation->texel_step[axis]);
                if (most->step[axis] != 0) {
                    Interpolation_NoteTextureStart(&start->first[axis], operation, axis, most->step[axis],
                                                   operation->texel_repeat[axis]);
                }
            }
            memcpy(operation->texel_step, most->step, sizeof(operation->texel_step));
            operation->texels = TEXELS_SCROLLED;
        } else {
            operation->texels = TEXELS_KEPT;
        }
    }
    Interpolation_GiveTextureStarts(frame);
}

/* Whether the drawing area an operation is drawn within isn't where it was in the frame before. Fills have none. */
static s32 Interpolation_AreaMoves(const Operation *operation) {
    const GpuStyle *style = &operation->style;

    return operation->kind != OPERATION_FILL
        && (style->area_before.left != style->area_left || style->area_before.top != style->area_top
            || style->area_before.right != style->area_right || style->area_before.bottom != style->area_bottom);
}

/*
 * Whether drawing a frame again changes it: it dissolves, or a vertex of a
 * triangle, rectangle or line can move, or a colour change, a texture
 * scroll or a drawing area that moves.
 */
static s32 Interpolation_Moves(const Frame *frame) {
    u32 i;
    u32 vertex;

    if (frame->dissolves) {
        return TRUE;
    }
    for (i = 0; i < frame->count; i++) {
        const Operation *operation = &frame->operations[i];

        if (operation->color_changes || operation->texels == TEXELS_SCROLLED || Interpolation_AreaMoves(operation)) {
            return TRUE;
        }
        for (vertex = 0; vertex < Interpolation_MovingVertices(operation->kind); vertex++) {
            if (operation->motions[vertex].known) {
                return TRUE;
            }
        }
    }
    return FALSE;
}

/*
 * Frames started before one now shown never will be, as one drawn into a
 * buffer that is never displayed: their slots are free.
 */
static void Interpolation_DropOlder(const Frame *shown) {
    u32 i;

    for (i = 0; i < FRAMES; i++) {
        if (gFrames[i].recording && gFrames[i].number < shown->number) {
            gFrames[i].recording = FALSE;
        }
    }
}

/* The quaternion of a rotation matrix, from whichever of its four parts is largest, which divides best. */
static Quaternion Interpolation_Quaternion(const double r[3][3]) {
    double trace = r[0][0] + r[1][1] + r[2][2];
    Quaternion q;
    double s;

    if (trace > 0) {
        s = sqrt(trace + 1.0) * 2;
        q.w = s / 4;
        q.x = (r[2][1] - r[1][2]) / s;
        q.y = (r[0][2] - r[2][0]) / s;
        q.z = (r[1][0] - r[0][1]) / s;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        s = sqrt(1.0 + r[0][0] - r[1][1] - r[2][2]) * 2;
        q.w = (r[2][1] - r[1][2]) / s;
        q.x = s / 4;
        q.y = (r[0][1] + r[1][0]) / s;
        q.z = (r[0][2] + r[2][0]) / s;
    } else if (r[1][1] > r[2][2]) {
        s = sqrt(1.0 + r[1][1] - r[0][0] - r[2][2]) * 2;
        q.w = (r[0][2] - r[2][0]) / s;
        q.x = (r[0][1] + r[1][0]) / s;
        q.y = s / 4;
        q.z = (r[1][2] + r[2][1]) / s;
    } else {
        s = sqrt(1.0 + r[2][2] - r[0][0] - r[1][1]) * 2;
        q.w = (r[1][0] - r[0][1]) / s;
        q.x = (r[0][2] + r[2][0]) / s;
        q.y = (r[1][2] + r[2][1]) / s;
        q.z = s / 4;
    }
    return q;
}

static void Interpolation_RotationOf(Quaternion q, double r[3][3]) {
    r[0][0] = 1 - 2 * (q.y * q.y + q.z * q.z);
    r[0][1] = 2 * (q.x * q.y - q.z * q.w);
    r[0][2] = 2 * (q.x * q.z + q.y * q.w);
    r[1][0] = 2 * (q.x * q.y + q.z * q.w);
    r[1][1] = 1 - 2 * (q.x * q.x + q.z * q.z);
    r[1][2] = 2 * (q.y * q.z - q.x * q.w);
    r[2][0] = 2 * (q.x * q.z - q.y * q.w);
    r[2][1] = 2 * (q.y * q.z + q.x * q.w);
    r[2][2] = 1 - 2 * (q.x * q.x + q.y * q.y);
}

static double Interpolation_Dot(Quaternion a, Quaternion b) {
    return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
}

/* How far apart two rotations are, in radians. A quaternion and its negative are the same rotation. */
static double Interpolation_Turn(Quaternion a, Quaternion b) {
    return 2 * acos(fmin(fabs(Interpolation_Dot(a, b)), 1.0));
}

/* The rotation `fraction` of the way from one to another, turning at an even rate the shorter way round. */
static Quaternion Interpolation_Slerp(Quaternion from, Quaternion to, double fraction) {
    double dot = Interpolation_Dot(from, to);
    double angle;
    double from_weight;
    double to_weight;
    Quaternion between;

    if (dot < 0) {
        to.w = -to.w;
        to.x = -to.x;
        to.y = -to.y;
        to.z = -to.z;
        dot = -dot;
    }
    angle = acos(fmin(dot, 1.0));
    if (angle == 0) {
        return to;
    }
    from_weight = sin((1 - fraction) * angle) / sin(angle);
    to_weight = sin(fraction * angle) / sin(angle);
    between.w = from.w * from_weight + to.w * to_weight;
    between.x = from.x * from_weight + to.x * to_weight;
    between.y = from.y * from_weight + to.y * to_weight;
    between.z = from.z * from_weight + to.z * to_weight;
    return between;
}

static double Interpolation_Distance(const double a[3], const double b[3]) {
    return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* How the exact camera moved from one frame to the next; not at all if there was none before, or either had none. */
static CameraMove Interpolation_CameraMove(const Frame *from, const Frame *to) {
    CameraMove move = {0};

    if (from != NULL && from->has_exact_camera && to->has_exact_camera) {
        move.step = Interpolation_Distance(from->exact_camera.place, to->exact_camera.place);
        move.turn = Interpolation_Turn(Interpolation_Quaternion(from->exact_camera.rotation),
                                       Interpolation_Quaternion(to->exact_camera.rotation));
    }
    return move;
}

/* How far what the game's camera looks at moved from one frame to the next. */
static double Interpolation_FollowedStep(const Frame *from, const Frame *to) {
    double followed_from[3] = {from->followed.vx, from->followed.vy, from->followed.vz};
    double followed_to[3] = {to->followed.vx, to->followed.vy, to->followed.vz};

    return Interpolation_Distance(followed_from, followed_to);
}

/* Whether the camera cut from the frame before to the frame shown, rather than moved (see FOLLOWED_STEP_MOST). */
static s32 Interpolation_CameraCut(void) {
    const CameraMove *move = &gShown->camera_move;
    const CameraMove *move_before = &gBefore->camera_move;

    if (move->step > MOST_CAMERA_STEP || move->turn > MOST_CAMERA_TURN) {
        return TRUE;
    }
    if (gBefore->follows_player && gShown->follows_player) {
        return Interpolation_FollowedStep(gBefore, gShown) > FOLLOWED_STEP_MOST;
    }
    return move->step > fmax(move_before->step * CAMERA_GROWTH, STEP_FROM_STILL_MOST)
        || move->turn > fmax(move_before->turn * CAMERA_GROWTH, TURN_FROM_STILL_MOST);
}

/* The camera `fraction` of the way from one to another. */
static void Interpolation_PoseBetween(const CameraPose *from, const CameraPose *to, double fraction,
                                      CameraPose *between) {
    Quaternion from_turn = Interpolation_Quaternion(from->rotation);
    Quaternion to_turn = Interpolation_Quaternion(to->rotation);
    u32 i;

    Interpolation_RotationOf(Interpolation_Slerp(from_turn, to_turn, fraction), between->rotation);
    for (i = 0; i < 3; i++) {
        between->place[i] = from->place[i] + (to->place[i] - from->place[i]) * fraction;
    }
}

/*
 * The moment `fraction` of the way through the frame shown: FALSE if the
 * exact camera cut from where it was in the frame before.
 */
static s32 Interpolation_MomentAt(double fraction, Moment *moment) {
    moment->fraction = fraction;
    moment->exact_camera_moves = gBefore->has_exact_camera && gShown->has_exact_camera;
    if (!moment->exact_camera_moves) {
        return TRUE;
    }
    if (Interpolation_CameraCut()) {
        return FALSE;
    }
    moment->exact_now = gShown->exact_camera;
    Interpolation_PoseBetween(&gBefore->exact_camera, &moment->exact_now, fraction, &moment->exact_then);
    return TRUE;
}

/* Where a camera sees a point of the world. */
static void Interpolation_See(const CameraPose *camera, const double world[3], double view[3]) {
    double from_camera[3];
    u32 row;

    for (row = 0; row < 3; row++) {
        from_camera[row] = world[row] - camera->place[row];
    }
    for (row = 0; row < 3; row++) {
        view[row] = camera->rotation[row][0] * from_camera[0] + camera->rotation[row][1] * from_camera[1]
                  + camera->rotation[row][2] * from_camera[2];
    }
}

/* A place, kept in floats, to work with in doubles. */
static void Interpolation_Widen(const float place[3], double widened[3]) {
    u32 i;

    for (i = 0; i < 3; i++) {
        widened[i] = place[i];
    }
}

/* A place `fraction` of the way from one to another. */
static void Interpolation_Between(const float from[3], const float to[3], double fraction, double between[3]) {
    u32 i;

    for (i = 0; i < 3; i++) {
        between[i] = from[i] + (to[i] - from[i]) * fraction;
    }
}

/*
 * Where a corner is seen now, in the frame shown, and at the moment: from
 * the exact camera as it moves past the corner's places in the world, or in
 * the game camera's view.
 */
static void Interpolation_Views(const CornerMotion *motion, const Moment *moment, double view_now[3],
                                double view_then[3]) {
    const CornerPlace *before = motion->seen_before ? &motion->before : &motion->now;
    double world_now[3];
    double world_then[3];

    if (motion->from_exact_camera && moment->exact_camera_moves) {
        Interpolation_Widen(motion->now.world, world_now);
        Interpolation_Between(before->world, motion->now.world, moment->fraction, world_then);
        Interpolation_See(&moment->exact_now, world_now, view_now);
        Interpolation_See(&moment->exact_then, world_then, view_then);
    } else {
        Interpolation_Widen(motion->now.view, view_now);
        Interpolation_Between(before->view, motion->now.view, moment->fraction, view_then);
    }
}

/*
 * How far a corner seen at `view_now`, projected at `depth_now`, moves on
 * the screen, across and down, and in depth, to be seen at `view_then`,
 * projected at `depth_then`. A flat corner keeps its depth.
 */
static void Interpolation_ScreenOffset(const CornerMotion *motion, const double view_now[3], double depth_now,
                                       const double view_then[3], double depth_then, float offset[3]) {
    offset[0] = motion->screen_scale[0] * (view_then[0] / depth_then - view_now[0] / depth_now);
    offset[1] = motion->screen_scale[1] * (view_then[1] / depth_then - view_now[1] / depth_now);
    offset[2] = motion->flat ? 0 : depth_then - depth_now;
}

/*
 * How far a corner moves, to be where it is at the moment rather than where
 * the frame has it: FALSE, for none, if it is nearer the camera either way
 * than the GTE projects exactly, half its distance to the screen, where the
 * PS1's pixel for it is wherever the GTE saturated it.
 */
static s32 Interpolation_Offset(const CornerMotion *motion, const Moment *moment, float offset[3]) {
    float screen_distance = motion->screen_scale[1];
    double view_now[3];
    double view_then[3];

    if (motion->on_screen) {
        offset[0] = motion->screen_before[0] * (1 - moment->fraction);
        offset[1] = motion->screen_before[1] * (1 - moment->fraction);
        offset[2] = 0;
        return TRUE;
    }
    Interpolation_Views(motion, moment, view_now, view_then);
    if (view_now[2] * 2 <= screen_distance || view_then[2] * 2 <= screen_distance) {
        return FALSE;
    }
    Interpolation_ScreenOffset(motion, view_now, view_now[2], view_then, view_then[2], offset);
    return TRUE;
}

/*
 * How far the exact position of a corner in the world moves where
 * Interpolation_Offset leaves it, nearer the camera either way than the GTE
 * projects exactly: as the GTE would project it but for its limits, however
 * near the camera, or behind it (precision.h).
 */
static void Interpolation_OffsetBeyond(const CornerMotion *motion, const Moment *moment, float offset[3]) {
    double view_now[3];
    double view_then[3];

    Interpolation_Views(motion, moment, view_now, view_then);
    Interpolation_ScreenOffset(motion, view_now, Gte_DepthBeyond(view_now[2]), view_then,
                               Gte_DepthBeyond(view_then[2]), offset);
}

/* Moves a vertex: its whole pixel, for drawing as the PS1, by `whole`, and its exact position and depth by `exact`. */
static void Interpolation_Move(GpuVertex *vertex, const float whole[3], const float exact[3]) {
    vertex->x += lroundf(whole[0]);
    vertex->y += lroundf(whole[1]);
    vertex->precise_x += exact[0];
    vertex->precise_y += exact[1];
    vertex->depth += exact[2];
}

/*
 * A corner placed on the screen is given an exact position, its pixel's,
 * unless it has one about the point it was placed about (gpu.c), at the
 * same depth as its triangle's others, so that it moves a fraction of a
 * pixel at a time, drawn flat.
 */
static void Interpolation_PlaceOnScreen(GpuVertex *vertex) {
    if (!vertex->precise) {
        vertex->precise = TRUE;
        vertex->precise_x = vertex->x;
        vertex->precise_y = vertex->y;
    }
    vertex->depth = 1.0f;
}

/* A channel of a colour, the 8 bits at `shift` in a colour word, `fraction` of the way from `before` to `now`. */
static s32 Interpolation_Channel(u32 before, s32 now, u32 shift, double fraction) {
    s32 from = (before >> shift) & 0xFF;

    return lround(from + (now - from) * fraction);
}

/* A vertex's colour at the moment: part of the way from its operation's colour before, if that changed. */
static void Interpolation_ColorAt(const Operation *operation, const Moment *moment, GpuVertex *vertex) {
    if (operation->color_changes) {
        vertex->r = Interpolation_Channel(operation->color_before, vertex->r, 0, moment->fraction);
        vertex->g = Interpolation_Channel(operation->color_before, vertex->g, 8, moment->fraction);
        vertex->b = Interpolation_Channel(operation->color_before, vertex->b, 16, moment->fraction);
    }
}

/* Sets a vertex's texel along u, axis 0, or v, axis 1. */
static void Interpolation_SetTexel(GpuVertex *vertex, u32 axis, s32 texel) {
    if (axis == 0) {
        vertex->u = texel;
    } else {
        vertex->v = texel;
    }
}

/* How far to move texels whose least is `least` into the repeat of `repeat` from `first`, if there is one. */
static s32 Interpolation_IntoRepeat(s32 least, s32 first, s32 repeat) {
    if (repeat != 0 && least >= first + repeat) {
        return -repeat;
    }
    if (repeat != 0 && least < first) {
        return repeat;
    }
    return 0;
}

/*
 * A triangle's corners' texels at the moment: part of the way along its
 * texture's scroll since the frame before. A texture that goes round
 * repeats, and is kept in video memory with its first rows or columns again
 * after it, for the triangles that reach past its end: the game keeps each
 * triangle's least texel within one repeat from its start, and so must the
 * texels between, or they show what lies past those rows or columns.
 */
static void Interpolation_TexelsAt(const Operation *operation, const Moment *moment, GpuVertex moved[3]) {
    s32 texels[3];
    s32 shift;
    u32 corner;
    u32 axis;

    if (operation->texels != TEXELS_SCROLLED) {
        return;
    }
    for (axis = 0; axis < 2; axis++) {
        for (corner = 0; corner < 3; corner++) {
            texels[corner] = operation->texels_before[corner][axis]
                           + lround(operation->texel_step[axis] * moment->fraction);
        }
        shift = Interpolation_IntoRepeat(MIN(texels[0], MIN(texels[1], texels[2])), operation->texel_first[axis],
                                         operation->texel_repeat[axis]);
        for (corner = 0; corner < 3; corner++) {
            Interpolation_SetTexel(&moved[corner], axis, texels[corner] + shift);
        }
    }
}

/* A side of a drawing area at the moment, part of the way from where it was in the frame before, `before`. */
static s32 Interpolation_AreaSide(s32 before, s32 now, double fraction) {
    return lround(before + (now - before) * fraction);
}

/* An operation's style in pictures between frames: see-through if the frame before drew it so (Interpolation_SettleNear). */
static GpuStyle Interpolation_StyleBetween(const Operation *operation) {
    GpuStyle style = operation->style;

    if (operation->see_through_before) {
        style.semi_transparent = TRUE;
        style.semi_mode = operation->blend_before;
    }
    return style;
}

/* An operation's style at the moment: its drawing area part of the way from where it was, if it moved. */
static GpuStyle Interpolation_StyleAt(const Operation *operation, const Moment *moment) {
    GpuStyle style = Interpolation_StyleBetween(operation);

    style.area_left = Interpolation_AreaSide(style.area_before.left, style.area_left, moment->fraction);
    style.area_top = Interpolation_AreaSide(style.area_before.top, style.area_top, moment->fraction);
    style.area_right = Interpolation_AreaSide(style.area_before.right, style.area_right, moment->fraction);
    style.area_bottom = Interpolation_AreaSide(style.area_before.bottom, style.area_bottom, moment->fraction);
    return style;
}

/* How far a corner placed about a point moves too, as the shape it is a corner of changed since the frame before. */
static void Interpolation_AddShapeChange(const CornerMotion *motion, const Moment *moment, float offset[3]) {
    offset[0] += motion->shape_before[0] * (1 - moment->fraction);
    offset[1] += motion->shape_before[1] * (1 - moment->fraction);
}

/*
 * A triangle's corners where they are at the moment, their colours too,
 * and its style. A corner that isn't in the world, such as one the game
 * placed itself beside a projected one, moves as its triangle's corners in
 * the world do on average. So does the PS1's pixel for one in the world
 * nearer the camera than the GTE projects exactly, but its exact position
 * moves on its own (Interpolation_OffsetBeyond). One placed about a point
 * moves with it, and as its shape grew, shrank or turned. A triangle placed
 * on the screen takes the middle it is squeezed about for widescreen with
 * it, if that is its shape's (widescreen.h): as its corners move together,
 * not as its shape changed.
 */
static void Interpolation_MoveTriangle(const Operation *operation, const Moment *moment, GpuVertex moved[3],
                                       GpuStyle *style) {
    s32 flat = operation->motions[0].flat && operation->motions[1].flat && operation->motions[2].flat;
    float offsets[3][3];
    s32 placed[3];
    float average[3] = {0.0f, 0.0f, 0.0f};
    u32 placed_count = 0;
    u32 corner;
    u32 i;

    *style = Interpolation_StyleAt(operation, moment);
    for (corner = 0; corner < 3; corner++) {
        moved[corner] = operation->vertices[corner];
        Interpolation_ColorAt(operation, moment, &moved[corner]);
        if (flat) {
            Interpolation_PlaceOnScreen(&moved[corner]);
        }
        placed[corner] = operation->motions[corner].known
                      && Interpolation_Offset(&operation->motions[corner], moment, offsets[corner]);
        if (placed[corner]) {
            for (i = 0; i < 3; i++) {
                average[i] += offsets[corner][i];
            }
            placed_count++;
        }
    }
    Interpolation_TexelsAt(operation, moment, moved);
    if (placed_count > 0) {
        for (i = 0; i < 3; i++) {
            average[i] /= placed_count;
        }
    }
    for (corner = 0; corner < 3; corner++) {
        const CornerMotion *motion = &operation->motions[corner];

        if (placed[corner]) {
            Interpolation_AddShapeChange(motion, moment, offsets[corner]);
            Interpolation_Move(&moved[corner], offsets[corner], offsets[corner]);
        } else if (motion->known && !motion->flat) {
            Interpolation_OffsetBeyond(motion, moment, offsets[corner]);
            Interpolation_Move(&moved[corner], average, offsets[corner]);
        } else {
            Interpolation_Move(&moved[corner], average, average);
        }
    }
    if (flat && style->own_middle) {
        style->horizontal_middle += average[0];
    }
}

/*
 * A rectangle's corner at the moment: its colour part of the way from the
 * frame before's, if that changed, and its place, if it moves, to a
 * fraction of a pixel.
 */
static GpuVertex Interpolation_RectangleCorner(const Operation *operation, const Moment *moment) {
    GpuVertex corner = operation->vertices[0];
    float offset[3];

    Interpolation_ColorAt(operation, moment, &corner);
    if (operation->motions[0].known && Interpolation_Offset(&operation->motions[0], moment, offset)) {
        Interpolation_PlaceOnScreen(&corner);
        Interpolation_Move(&corner, offset, offset);
    }
    return corner;
}

/* How many steps the GPU takes along a line: one for each pixel along its longer side, after the first. */
static s32 Interpolation_LineSteps(const GpuVertex *from, const GpuVertex *to) {
    return MAX(ABS(to->x - from->x), ABS(to->y - from->y));
}

/*
 * A line at the moment: as the GPU drew it, if its ends stay where they
 * are; otherwise between its ends where they are then, each pixel to a
 * fraction of one, and as many as the line is long then or now, whichever
 * is longer, so that a line longer then has no gaps. It takes the middle it
 * is squeezed about for widescreen with it, if that is its own.
 */
static void Interpolation_DrawLine(const Renderer *renderer, const Operation *operation, const Moment *moment) {
    GpuStyle style = Interpolation_StyleAt(operation, moment);
    GpuVertex ends[2];
    GpuVertex pixel;
    float offsets[2][3] = {{0.0f}};
    s32 moves = FALSE;
    s32 steps;
    s32 step;
    float along;
    u32 end;

    for (end = 0; end < 2; end++) {
        ends[end] = operation->vertices[end];
        Interpolation_PlaceOnScreen(&ends[end]);
        if (operation->motions[end].known && Interpolation_Offset(&operation->motions[end], moment, offsets[end])) {
            Interpolation_Move(&ends[end], offsets[end], offsets[end]);
            moves = TRUE;
        }
    }
    if (!moves) {
        Gpu_DrawLinePixels(renderer, &operation->vertices[0], &operation->vertices[1], &style);
        return;
    }
    if (style.own_middle) {
        style.horizontal_middle += (offsets[0][0] + offsets[1][0]) / 2;
    }
    steps = MAX(Interpolation_LineSteps(&operation->vertices[0], &operation->vertices[1]),
                (s32)ceilf(fmaxf(fabsf(ends[1].precise_x - ends[0].precise_x),
                                 fabsf(ends[1].precise_y - ends[0].precise_y))));
    for (step = 0; step <= steps; step++) {
        along = steps == 0 ? 0.0f : (float)step / steps;
        pixel = ends[0];
        pixel.precise_x += (ends[1].precise_x - ends[0].precise_x) * along;
        pixel.precise_y += (ends[1].precise_y - ends[0].precise_y) * along;
        pixel.x = lroundf(pixel.precise_x);
        pixel.y = lroundf(pixel.precise_y);
        pixel.r = lroundf(ends[0].r + (ends[1].r - ends[0].r) * along);
        pixel.g = lroundf(ends[0].g + (ends[1].g - ends[0].g) * along);
        pixel.b = lroundf(ends[0].b + (ends[1].b - ends[0].b) * along);
        renderer->draw_rectangle(&pixel, 1, 1, &style);
    }
}

/*
 * Whether a corner of a triangle of the frame before stands still in the
 * world: the ground's, which never moves, even where the frame before it
 * didn't have it yet, as at the edge of a view the camera moves into; or
 * any other that stood still since that frame.
 */
static s32 Interpolation_StandsStill(const Operation *operation, const CornerMotion *motion) {
    double before[3];
    double now[3];

    if (!motion->known || motion->flat || !motion->from_exact_camera) {
        return FALSE;
    }
    if (operation->style.of_ground) {
        return TRUE;
    }
    if (!motion->seen_before) {
        return FALSE;
    }
    Interpolation_Widen(motion->before.world, before);
    Interpolation_Widen(motion->now.world, now);
    return Interpolation_Distance(before, now) <= STILL_MOST;
}

/* What sees the frame before's corners from `camera`, rather than from its own camera, which they were drawn from. */
static Moment Interpolation_SeenFrom(const CameraPose *camera) {
    Moment moment;

    moment.fraction = 1;
    moment.exact_camera_moves = TRUE;
    moment.exact_now = gBefore->exact_camera;
    moment.exact_then = *camera;
    return moment;
}

/* Moves a vertex across and down video memory, from the frame before's display buffer to the frame shown's. */
static void Interpolation_ToShown(GpuVertex *vertex) {
    vertex->x += gShown->x - gBefore->x;
    vertex->y += gShown->y - gBefore->y;
    vertex->precise_x += gShown->x - gBefore->x;
    vertex->precise_y += gShown->y - gBefore->y;
}

/*
 * A corner of a triangle of the frame before, as the frame shown's picture
 * has it, where `moment` sees it: FALSE if it doesn't stand still. One
 * nearer the camera than the GTE projects exactly, or behind it, as a
 * corner of a hillside beside the camera is once the camera has turned
 * from it, is put where the GTE would but for its limits, for the renderer
 * to cut its triangle off near the camera (Interpolation_OffsetBeyond).
 */
static s32 Interpolation_MoveCornerBefore(const Operation *operation, u32 corner, const Moment *moment,
                                          GpuVertex *moved) {
    const CornerMotion *motion = &operation->motions[corner];
    float offset[3];

    if (!Interpolation_StandsStill(operation, motion)) {
        return FALSE;
    }
    if (!Interpolation_Offset(motion, moment, offset)) {
        Interpolation_OffsetBeyond(motion, moment, offset);
    }
    *moved = operation->vertices[corner];
    Interpolation_ToShown(moved);
    Interpolation_Move(moved, offset, offset);
    return TRUE;
}

/* A triangle of the frame before, its corners where `moment` sees them: FALSE if one can't be moved there. */
static s32 Interpolation_MoveBefore(const Operation *operation, const Moment *moment, GpuVertex moved[3]) {
    u32 corner;

    for (corner = 0; corner < 3; corner++) {
        if (!Interpolation_MoveCornerBefore(operation, corner, moment, &moved[corner])) {
            return FALSE;
        }
    }
    return TRUE;
}

/*
 * The edges of the frame shown that a corner lies past, or no further
 * inside than EDGE_SLACK. Behind the camera, at a negative depth, a
 * corner's place on the screen is mirrored through the screen's middle: it
 * is past an edge when that place is on the screen's side of the edge, so
 * past both of two opposite edges when it is between them.
 */
static u32 Interpolation_EdgesPast(const GpuVertex *corner) {
    s32 behind = corner->depth < 0;
    s32 before_left = corner->precise_x < gShown->x + EDGE_SLACK;
    s32 after_right = corner->precise_x > gShown->x + gShown->width - EDGE_SLACK;
    s32 above_top = corner->precise_y < gShown->y + EDGE_SLACK;
    s32 below_bottom = corner->precise_y > gShown->y + gShown->height - EDGE_SLACK;
    u32 edges = 0;

    if (before_left != behind) {
        edges |= EDGE_LEFT;
    }
    if (after_right != behind) {
        edges |= EDGE_RIGHT;
    }
    if (above_top != behind) {
        edges |= EDGE_TOP;
    }
    if (below_bottom != behind) {
        edges |= EDGE_BOTTOM;
    }
    return edges;
}

/*
 * Whether a triangle of the frame before is one the frame shown lacks past
 * its edges: it isn't translucent, and its corners stand still in the
 * world and lie past the same edge of the frame shown, seen from its
 * camera, as what the game leaves out does.
 */
static s32 Interpolation_PastAnEdge(const Operation *operation, const Moment *shown) {
    u32 edges = EDGES;
    GpuVertex moved;
    u32 corner;

    if (operation->kind != OPERATION_TRIANGLE || operation->style.semi_transparent) {
        return FALSE;
    }
    for (corner = 0; corner < 3 && edges != 0; corner++) {
        if (!Interpolation_MoveCornerBefore(operation, corner, shown, &moved)) {
            return FALSE;
        }
        edges &= Interpolation_EdgesPast(&moved);
    }
    return edges != 0;
}

/*
 * Whether pictures drawn between the frame before and the frame shown can
 * see, past the frame shown's edges, what only the frame before has: the
 * exact camera moved from one to the other, without cutting, and both are
 * the same size.
 */
static s32 Interpolation_SeesPastEdges(void) {
    return gBefore != NULL && gBefore->has_exact_camera && gShown->has_exact_camera
        && gBefore->width == gShown->width && gBefore->height == gShown->height
        && (gShown->camera_move.step > 0 || gShown->camera_move.turn > 0) && !Interpolation_CameraCut();
}

/*
 * Finds the triangles of the frame before that the frame shown lacks past
 * its edges. The game leaves out whatever its camera sees wholly off the
 * screen, so a picture drawn from where the camera was on the way, as it
 * moves or turns, would show nothing past the edge it moved away from:
 * black, underground.
 */
static void Interpolation_FindPastEdges(void) {
    Moment shown;
    u32 i;

    gPastEdgeCount = 0;
    if (!Interpolation_SeesPastEdges()) {
        return;
    }
    shown = Interpolation_SeenFrom(&gShown->exact_camera);
    for (i = 0; i < gBefore->count; i++) {
        if (Interpolation_PastAnEdge(&gBefore->operations[i], &shown)) {
            gPastEdges[gPastEdgeCount].operation = i;
            gPastEdges[gPastEdgeCount].kept = FALSE;
            gPastEdgeCount++;
        }
    }
}

/*
 * Whether nothing about an operation changes between frames but where it
 * is: not its colour, its texels or its drawing area. The renderer can
 * keep such a triangle or rectangle and move it itself
 * (Renderer.keep_triangle), if its corners move in a way it knows.
 */
static s32 Interpolation_OnlyMoves(const Operation *operation) {
    return !operation->color_changes && operation->texels != TEXELS_SCROLLED && !Interpolation_AreaMoves(operation);
}

/* Whether an operation is a triangle whose every corner moves between places in the world or a view. */
static s32 Interpolation_IsOfWorld(const Operation *operation) {
    u32 corner;

    if (operation->kind != OPERATION_TRIANGLE) {
        return FALSE;
    }
    for (corner = 0; corner < 3; corner++) {
        const CornerMotion *motion = &operation->motions[corner];

        if (!motion->known || motion->flat || motion->on_screen) {
            return FALSE;
        }
    }
    return TRUE;
}

/* Whether a triangle is plain: it only moves, each corner between places in the world or a view. */
static s32 Interpolation_IsPlain(const Operation *operation) {
    return Interpolation_IsOfWorld(operation) && Interpolation_OnlyMoves(operation);
}

/*
 * How a plain triangle's corner moves, for the renderer: between its
 * places in the world, measured from the frame shown's exact camera, so
 * that the numbers are small enough for the GPU's floats, if the exact
 * camera sees it and moves (see Interpolation_Views); else between its
 * places in the game camera's view.
 */
static KeptCorner Interpolation_KeptCorner(const CornerMotion *motion, s32 exact_camera_moves) {
    const CornerPlace *before = motion->seen_before ? &motion->before : &motion->now;
    s32 in_view = !(motion->from_exact_camera && exact_camera_moves);
    KeptCorner corner;
    u32 i;

    corner.motion = in_view ? KEPT_IN_VIEW : KEPT_IN_WORLD;
    for (i = 0; i < 3; i++) {
        double camera = in_view ? 0.0 : gShown->exact_camera.place[i];

        corner.now[i] = (in_view ? motion->now.view[i] : motion->now.world[i]) - camera;
        corner.before[i] = (in_view ? before->view[i] : before->world[i]) - camera;
    }
    memcpy(corner.screen_scale, motion->screen_scale, sizeof(corner.screen_scale));
    return corner;
}

/* Which of the renderer's sets of kept triangles is a frame's. */
static u32 Interpolation_KeptSet(const Frame *frame) {
    return frame - gFrames;
}

/*
 * How much farther from the camera than they are, as a part of their
 * distance, the renderer draws the frame before's triangles it keeps. A
 * surface that both frames have is worked out from each frame's own
 * corners, and comes out a hair apart, in depth too. Whichever was nearer
 * at a pixel won it, and the frame before's, drawn by depth alone, showed
 * pieces of the ground that the game's order covers: a speckle on the
 * cliffs of Calbania's plains. This far back, the frame shown's is always
 * the nearer. A guess, more than the ground's own pieces are allowed (the
 * OpenGL renderer's GROUND_TIE).
 */
#define BEFORE_FARTHER (1.0f / 256)

/* The renderer's set for the frame before's triangles that fill past the frame shown's edges: the one after the frames'. */
#define PAST_EDGE_SET FRAMES

/*
 * How a corner of the frame before that stands still is seen from another
 * camera, for the renderer: at its one place in the world, measured from
 * the frame before's exact camera.
 */
static KeptCorner Interpolation_StillCorner(const CornerMotion *motion) {
    KeptCorner corner;
    u32 i;

    corner.motion = KEPT_IN_WORLD;
    for (i = 0; i < 3; i++) {
        corner.now[i] = motion->now.world[i] - gBefore->exact_camera.place[i];
        corner.before[i] = corner.now[i];
    }
    memcpy(corner.screen_scale, motion->screen_scale, sizeof(corner.screen_scale));
    return corner;
}

/*
 * How a triangle of the frame before is drawn in the frame shown's
 * picture, past its edges: in that frame's display buffer, as a thing of
 * the world (see Interpolation_DrawBefore).
 */
static GpuStyle Interpolation_StyleBefore(const Operation *operation) {
    GpuStyle style = operation->style;

    style.of_ground = FALSE;
    style.area_left += gShown->x - gBefore->x;
    style.area_right += gShown->x - gBefore->x;
    style.area_top += gShown->y - gBefore->y;
    style.area_bottom += gShown->y - gBefore->y;
    return style;
}

/*
 * Has the renderer keep the triangles of the frame before that fill past
 * the frame shown's edges, as the frame before drew them: each picture
 * then has the renderer see them from its moment's camera, as it does the
 * frame shown's own (Interpolation_KeepShown), so that the two are worked
 * out alike where one lies on the other. One the renderer doesn't keep is
 * made again for each picture.
 */
static void Interpolation_KeepPastEdges(void) {
    const Renderer *renderer = Interpolation_Renderer();
    GpuVertex vertices[3];
    KeptCorner corners[3];
    GpuStyle style;
    u32 i;
    u32 corner;

    if (renderer == NULL || gPastEdgeCount == 0) {
        return;
    }
    renderer->start_keeping(PAST_EDGE_SET);
    for (i = 0; i < gPastEdgeCount; i++) {
        const Operation *operation = &gBefore->operations[gPastEdges[i].operation];

        for (corner = 0; corner < 3; corner++) {
            vertices[corner] = operation->vertices[corner];
            Interpolation_ToShown(&vertices[corner]);
            corners[corner] = Interpolation_StillCorner(&operation->motions[corner]);
        }
        style = Interpolation_StyleBefore(operation);
        gPastEdges[i].kept = renderer->keep_triangle(&vertices[0], &vertices[1], &vertices[2], corners, &style);
    }
    renderer->finish_keeping();
}

/*
 * Whether a triangle or rectangle is placed on the screen and only moves
 * there, or stays: every corner moves on the screen alone, as the snow's
 * and a sky's do, or none can move, as the HUD's.
 */
static s32 Interpolation_IsOnScreen(const Operation *operation) {
    u32 corners = operation->kind == OPERATION_TRIANGLE ? 3 : 1;
    u32 known = 0;
    u32 on_screen = 0;
    u32 corner;

    if ((operation->kind != OPERATION_TRIANGLE && operation->kind != OPERATION_RECTANGLE)
        || !Interpolation_OnlyMoves(operation)) {
        return FALSE;
    }
    for (corner = 0; corner < corners; corner++) {
        known += operation->motions[corner].known != 0;
        on_screen += operation->motions[corner].known && operation->motions[corner].on_screen;
    }
    return known == 0 || on_screen == corners;
}

/* How a corner that moves on the screen alone, or can't move, moves, for the renderer. */
static KeptCorner Interpolation_ScreenCorner(const CornerMotion *motion) {
    KeptCorner corner = {0};

    corner.motion = KEPT_ON_SCREEN;
    if (motion->known) {
        corner.before[0] = motion->screen_before[0];
        corner.before[1] = motion->screen_before[1];
    }
    return corner;
}

/* Has the renderer keep a plain triangle: how many of its kept triangles that is, 0 if it doesn't. */
static u32 Interpolation_KeepPlain(const Renderer *renderer, const Operation *operation, s32 exact_camera_moves) {
    KeptCorner corners[3];
    GpuStyle style = Interpolation_StyleBetween(operation);
    u32 corner;

    for (corner = 0; corner < 3; corner++) {
        corners[corner] = Interpolation_KeptCorner(&operation->motions[corner], exact_camera_moves);
    }
    return renderer->keep_triangle(&operation->vertices[0], &operation->vertices[1], &operation->vertices[2], corners,
                                   &style)
               ? 1
               : 0;
}

/*
 * Has the renderer keep a triangle or rectangle placed on the screen, as
 * a picture at the frame shown's own moment would draw it, where it has
 * nothing left to move: how many of the renderer's kept triangles that
 * is, 0 if it doesn't.
 */
static u32 Interpolation_KeepOnScreen(const Renderer *renderer, const Operation *operation) {
    Moment shown = {0};
    GpuVertex vertices[3];
    KeptCorner corners[3];
    GpuStyle style;
    u32 corner;

    shown.fraction = 1;
    if (operation->kind == OPERATION_RECTANGLE) {
        vertices[0] = Interpolation_RectangleCorner(operation, &shown);
        corners[0] = Interpolation_ScreenCorner(&operation->motions[0]);
        return renderer->keep_rectangle(&vertices[0], operation->width, operation->height, &corners[0],
                                        &operation->style)
                   ? RENDERER_RECTANGLE_TRIANGLES
                   : 0;
    }
    Interpolation_MoveTriangle(operation, &shown, vertices, &style);
    for (corner = 0; corner < 3; corner++) {
        corners[corner] = Interpolation_ScreenCorner(&operation->motions[corner]);
    }
    return renderer->keep_triangle(&vertices[0], &vertices[1], &vertices[2], corners, &style) ? 1 : 0;
}

/*
 * Whether a corner at a depth is near the camera: nearer than the GTE
 * projects exactly, half its distance to the screen. So near, a wall can
 * cover the screen.
 */
static s32 Interpolation_IsNear(const CornerMotion *motion, double depth) {
    return depth * 2 <= motion->screen_scale[1];
}

/*
 * Which side of a triangle a camera is on, from where it sees the three
 * corners: above 0 on one side, below on the other.
 */
static double Interpolation_Side(double views[3][3]) {
    const double *a = views[0];
    const double *b = views[1];
    const double *c = views[2];

    return a[0] * (b[1] * c[2] - b[2] * c[1]) + a[1] * (b[2] * c[0] - b[0] * c[2])
         + a[2] * (b[0] * c[1] - b[1] * c[0]);
}

/* Whether an operation is a triangle of the world with a corner near the camera in its own frame. */
static s32 Interpolation_HasNearCorner(const Operation *operation) {
    u32 corner;

    if (!Interpolation_IsOfWorld(operation)) {
        return FALSE;
    }
    for (corner = 0; corner < 3; corner++) {
        if (Interpolation_IsNear(&operation->motions[corner], operation->motions[corner].now.view[2])) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Lists the frame shown's triangles with a corner near the camera, for the next frame to find its own among. */
static void Interpolation_ListNear(void) {
    u32 i;

    gShown->near_count = 0;
    for (i = 0; i < gShown->count && gShown->near_count < NEAR_TRIANGLES_MOST; i++) {
        if (Interpolation_HasNearCorner(&gShown->operations[i])) {
            gShown->near[gShown->near_count++] = i;
        }
    }
}

/* Whether a triangle of the frame before is one of the frame shown as it was then: its corners were at the same places. */
static s32 Interpolation_IsTwin(const Operation *before, const Operation *shown) {
    u32 corner;

    for (corner = 0; corner < 3; corner++) {
        if (!shown->motions[corner].seen_before
            || memcmp(shown->motions[corner].before.world, before->motions[corner].now.world,
                      sizeof(before->motions[corner].now.world)) != 0) {
            return FALSE;
        }
    }
    return TRUE;
}

/* The triangle near the camera in the frame before that one of the frame shown was then, or NULL. */
static const Operation *Interpolation_TwinBefore(const Operation *shown) {
    u32 i;

    for (i = 0; i < gBefore->near_count; i++) {
        const Operation *before = &gBefore->operations[gBefore->near[i]];

        if (Interpolation_IsTwin(before, shown)) {
            return before;
        }
    }
    return NULL;
}

/*
 * Settles how pictures between frames draw a triangle of the frame shown
 * that is near the camera now or was in the frame before, where it can
 * cover much of the screen. The camera swings through the houses of
 * Calbania's village as Mega Man turns beside them, and a wall it passed
 * flashed across the screen for a picture:
 *
 * - One the camera is on the other side of than it was is left out. The
 *   game draws a wall from its front alone, so the frame before didn't
 *   draw it, and moved back to where it was then it showed from behind.
 * - One the frame before drew see-through is drawn so. The game fades a
 *   wall the camera comes close to, and draws it solid again once it is
 *   past, at the screen's edge: solid, moved back across the screen, it
 *   hid what the frame before showed through it.
 */
static void Interpolation_SettleNear(Operation *operation, const Moment *start) {
    double views_now[3][3];
    double views_before[3][3];
    const Operation *twin;
    s32 near = FALSE;
    u32 corner;

    if (!Interpolation_IsOfWorld(operation)) {
        return;
    }
    for (corner = 0; corner < 3; corner++) {
        const CornerMotion *motion = &operation->motions[corner];

        Interpolation_Views(motion, start, views_now[corner], views_before[corner]);
        near |= Interpolation_IsNear(motion, views_now[corner][2])
             || Interpolation_IsNear(motion, views_before[corner][2]);
    }
    if (!near) {
        return;
    }
    if (Interpolation_Side(views_now) * Interpolation_Side(views_before) < 0) {
        operation->left_out = TRUE;
        return;
    }
    twin = Interpolation_TwinBefore(operation);
    if (twin != NULL && twin->style.semi_transparent && !operation->style.semi_transparent) {
        operation->see_through_before = TRUE;
        operation->blend_before = twin->style.semi_mode;
    }
}

/*
 * Has the renderer keep what of the frame shown it can move itself, its
 * plain triangles and what is placed on the screen, if pictures are to be
 * drawn between it and the frame before: each such picture then draws
 * those where they are at its moment from what the renderer keeps, rather
 * than make each again (Interpolation_MoveTriangle), which took most of a
 * picture's time.
 */
static void Interpolation_KeepShown(void) {
    const Renderer *renderer = Interpolation_Renderer();
    s32 exact_camera_moves = gBefore != NULL && gBefore->has_exact_camera && gShown->has_exact_camera;
    s32 keeps = renderer != NULL && gBefore != NULL && gShownMoves && !gShown->dissolves
             && !(exact_camera_moves && Interpolation_CameraCut());
    Moment start;
    u32 i;

    Interpolation_ListNear();
    if (keeps) {
        Interpolation_MomentAt(0.0, &start);
        renderer->start_keeping(Interpolation_KeptSet(gShown));
    }
    for (i = 0; i < gShown->count; i++) {
        Operation *operation = &gShown->operations[i];

        operation->kept = 0;
        operation->left_out = FALSE;
        operation->see_through_before = FALSE;
        if (keeps) {
            Interpolation_SettleNear(operation, &start);
        }
        if (operation->left_out || operation->reads_frame) {
            continue;
        }
        if (keeps && Interpolation_IsPlain(operation)) {
            operation->kept = Interpolation_KeepPlain(renderer, operation, exact_camera_moves);
        } else if (keeps && Interpolation_IsOnScreen(operation)) {
            operation->kept = Interpolation_KeepOnScreen(renderer, operation);
        }
    }
    if (keeps) {
        renderer->finish_keeping();
    }
}

/*
 * A frame drawn into the buffer displayed now is shown from now on; the
 * one shown before, if it was shown no longer than a frame takes, is the
 * frame before. While the game draws nothing new into the buffer
 * displayed, its frame goes on being shown.
 */
void Interpolation_ShowDisplay(const GpuDisplay *display, double seconds) {
    Frame *frame = Interpolation_Recording(display->x, display->y, display->width, display->height);

    if (frame == NULL) {
        if (gShown != NULL && ((u32)gShown->x != display->x || (u32)gShown->y != display->y)) {
            gShown = NULL;
            gBefore = NULL;
        }
        return;
    }
    frame->recording = FALSE;
    Interpolation_DropOlder(frame);
    gShownLength = 0;
    gBefore = NULL;
    if (gShown != NULL && seconds - gShownSeconds <= LONGEST_FRAME) {
        gShownLength = seconds - gShownSeconds;
        gBefore = gShown;
    }
    frame->camera_move = Interpolation_CameraMove(gBefore, frame);
    Interpolation_SettleTexelsRound(frame);
    gShown = frame;
    gShownMoves = Interpolation_Moves(frame);
    gShownSeconds = seconds;
    Interpolation_FindPastEdges();
    Interpolation_KeepPastEdges();
    Interpolation_KeepShown();
}

/* A moment as the renderer takes it, for the triangles it keeps. */
static KeptMoment Interpolation_KeptMoment(const Moment *moment) {
    KeptMoment kept = {0};
    u32 row;
    u32 column;

    kept.fraction = moment->fraction;
    if (!moment->exact_camera_moves) {
        return kept;
    }
    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            kept.rotation_now[row * 3 + column] = moment->exact_now.rotation[row][column];
            kept.rotation_then[row * 3 + column] = moment->exact_then.rotation[row][column];
        }
        kept.camera_step[row] = moment->exact_then.place[row] - moment->exact_now.place[row];
    }
    return kept;
}

/* Whether an operation draws the world: a triangle with a corner in the world. */
static s32 Interpolation_InWorld(const Operation *operation) {
    u32 corner;

    for (corner = 0; corner < 3 && operation->kind == OPERATION_TRIANGLE; corner++) {
        if (operation->motions[corner].known && operation->motions[corner].from_exact_camera
            && !operation->motions[corner].flat) {
            return TRUE;
        }
    }
    return FALSE;
}

/* The triangles the renderer keeps that are next to draw: a run of a set's, one after another in the frame. */
typedef struct KeptRun {
    u32 set;
    u32 first;
    u32 count;
} KeptRun;

/* Draws a run of kept triangles, if there are any in it, and starts the next after it. */
static void Interpolation_DrawKeptRun(const Renderer *renderer, KeptRun *run, const KeptMoment *moment) {
    if (run->count > 0) {
        renderer->draw_kept(run->set, run->first, run->count, moment);
        run->first += run->count;
        run->count = 0;
    }
}

/*
 * Draws the triangles of the frame before that the frame shown lacks past
 * its edges, where the camera sees them at the moment, as things of the
 * world: the frame shown's world, its ground included, is drawn over them
 * only where it is nearer, so they show where it has nothing, such as the
 * ground and the buildings the camera moved away from. Drawn as ground,
 * the frame shown's ground would cover them in the game's order, however
 * far behind them it is. Those the renderer keeps are drawn from there, a
 * run at a time, among the others, in the frame before's order.
 */
static void Interpolation_DrawBefore(const Renderer *renderer, const Moment *moment) {
    Moment then = Interpolation_SeenFrom(&moment->exact_then);
    KeptMoment kept_then = Interpolation_KeptMoment(&then);
    KeptRun kept = {PAST_EDGE_SET, 0, 0};
    GpuVertex moved[3];
    GpuStyle style;
    u32 i;

    kept_then.farther = BEFORE_FARTHER;
    for (i = 0; i < gPastEdgeCount; i++) {
        const Operation *operation = &gBefore->operations[gPastEdges[i].operation];

        if (gPastEdges[i].kept) {
            kept.count++;
            continue;
        }
        Interpolation_DrawKeptRun(renderer, &kept, &kept_then);
        if (Interpolation_MoveBefore(operation, &then, moved)) {
            style = Interpolation_StyleBefore(operation);
            renderer->draw_triangle(&moved[0], &moved[1], &moved[2], &style);
        }
    }
    Interpolation_DrawKeptRun(renderer, &kept, &kept_then);
}

/*
 * Draws the frame shown again, into its picture, at the moment, with the
 * frame before's world under its own; or, if it dissolves, the picture it
 * started from that much of the way to its own. The triangles the renderer
 * keeps are drawn from there, a run at a time, between the operations
 * drawn here, in the frame's order.
 */
static void Interpolation_Draw(const Renderer *renderer, const Moment *moment) {
    KeptMoment kept_moment = Interpolation_KeptMoment(moment);
    KeptRun kept = {Interpolation_KeptSet(gShown), 0, 0};
    s32 before_drawn = gPastEdgeCount == 0;
    GpuVertex moved[3];
    GpuVertex corner;
    GpuStyle style;
    u32 i;

    renderer->start_picture(gShown->slot);
    if (gShown->dissolves) {
        renderer->dissolve_picture(moment->fraction);
        return;
    }
    for (i = 0; i < gShown->count; i++) {
        const Operation *operation = &gShown->operations[i];

        if (!before_drawn && Interpolation_InWorld(operation)) {
            Interpolation_DrawKeptRun(renderer, &kept, &kept_moment);
            Interpolation_DrawBefore(renderer, moment);
            before_drawn = TRUE;
        }
        if (operation->kept > 0) {
            kept.count += operation->kept;
            continue;
        }
        if (operation->left_out) {
            continue;
        }
        Interpolation_DrawKeptRun(renderer, &kept, &kept_moment);
        switch (operation->kind) {
        case OPERATION_TRIANGLE:
            Interpolation_MoveTriangle(operation, moment, moved, &style);
            renderer->draw_triangle(&moved[0], &moved[1], &moved[2], &style);
            break;
        case OPERATION_RECTANGLE:
            corner = Interpolation_RectangleCorner(operation, moment);
            style = Interpolation_StyleAt(operation, moment);
            renderer->draw_rectangle(&corner, operation->width, operation->height, &style);
            break;
        case OPERATION_LINE:
            Interpolation_DrawLine(renderer, operation, moment);
            break;
        case OPERATION_FILL:
            renderer->fill(operation->x, operation->y, operation->width, operation->height, operation->pixel);
            break;
        }
    }
    Interpolation_DrawKeptRun(renderer, &kept, &kept_moment);
}

s32 Interpolation_Picture(double seconds, GpuFrame *picture) {
    const Renderer *renderer = Interpolation_Renderer();
    double fraction;
    Moment moment;

    if (!gOn || renderer == NULL || gShown == NULL || !gShown->drawable || !gShownMoves || gShownLength == 0) {
        return FALSE;
    }
    fraction = (seconds - gShownSeconds) / gShownLength;
    if (fraction >= 1 || !Interpolation_MomentAt(fmax(fraction, 0.0), &moment)) {
        return FALSE;
    }
    Interpolation_Draw(renderer, &moment);
    *picture = renderer->finish_picture();
    return TRUE;
}

#ifdef DEVELOPMENT
/* Writes a corner of a triangle: its pixel, its exact position and depth if it has one, its colour and texel. */
static void Interpolation_WriteCorner(SDL_IOStream *file, const GpuVertex *corner) {
    SDL_IOprintf(file, " | %d %d", corner->x, corner->y);
    if (corner->precise) {
        SDL_IOprintf(file, " exact %.3f %.3f depth %.1f", corner->precise_x, corner->precise_y, corner->depth);
    }
    SDL_IOprintf(file, " rgb %02X%02X%02X uv %d %d%s", corner->r, corner->g, corner->b, corner->u, corner->v,
                 corner->projected ? " projected" : "");
}

/* Writes how a triangle is drawn: textured from which page and CLUT, and blended how. */
static void Interpolation_WriteStyle(SDL_IOStream *file, const GpuStyle *style) {
    if (style->textured) {
        SDL_IOprintf(file, " page %u,%u clut %u,%u", style->page_x, style->page_y, style->clut_x, style->clut_y);
    }
    if (style->semi_transparent) {
        SDL_IOprintf(file, " blend %u", style->semi_mode);
    }
    if (style->of_ground) {
        SDL_IOprintf(file, " ground");
    }
}

s32 Interpolation_WriteShown(const char *path) {
    SDL_IOStream *file = SDL_IOFromFile(path, "w");
    u32 i;
    u32 corner;

    if (file == NULL) {
        return FALSE;
    }
    for (i = 0; gShown != NULL && i < gShown->count; i++) {
        const Operation *operation = &gShown->operations[i];

        if (operation->kind != OPERATION_TRIANGLE) {
            continue;
        }
        SDL_IOprintf(file, "%u", i);
        Interpolation_WriteStyle(file, &operation->style);
        for (corner = 0; corner < 3; corner++) {
            Interpolation_WriteCorner(file, &operation->vertices[corner]);
        }
        SDL_IOprintf(file, "\n");
    }
    return SDL_CloseIO(file);
}
#endif
