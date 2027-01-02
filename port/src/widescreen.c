#include "widescreen.h"

#include <math.h>

#include "bridge.h"
#include "display.h"
#include "ground_view.h"
#include "gte.h"
#include "hud.h"
#include "memory.h"
#include "menu_background.h"
#include "native.h"
#include "symbols.h"

/* The game's two display buffers (display.h), in its memory. */
#define DISPLAY_BUFFERS 2

/*
 * A frame's picture in video memory: where a display buffer drew one, or a
 * copy of one, as the pause screen makes. Pictures are kept by where they
 * are: the display buffers' areas move, between the display's modes and in
 * the fades, and the pictures stay where they were.
 */
typedef struct {
    RECT area;
    s32 scene; /* whether it is a scene's */
    u32 made;  /* when it was last drawn into or copied, by gClock: 0 for none */
} Picture;

/* Which of a display buffer's layers is being drawn: behind the world, the world's, or in front (display.h). */
typedef enum {
    LAYER_BEHIND_WORLD,
    LAYER_WORLD,
    LAYER_IN_FRONT_OF_WORLD,
} Layer;

/* Enough for both display buffers' pictures and a copy, in one display mode and the next. */
#define PICTURES 6

/*
 * The scale video.c wants; the one the frame being made is shown at, which
 * a frame takes up as it starts; and the one the GTE projects it at, which
 * for the menu's frames is the TV's shape.
 */
static double gWantedScale = 1.0;
static double gScale = 1.0;
static double gProjectionScale = 1.0;
/* Whether Menu_Update has run the game's menu, and it is still open, since the last frame was drawn. */
static s32 gMenuRan;
/* Whether the frame being drawn has the menu's background, and is shown wide. */
static s32 gMenuFrame;
static u32 gMenuUpdateAddress;
static Picture gPictures[PICTURES];
static u32 gClock;
/* The display buffer whose table is being drawn, or -1 for another table or none. */
static s32 gDrawing = -1;
static Layer gLayer;
static u32 gPacket; /* the address of the table's entry being drawn: a packet of primitives */
static s32 gOverPicture; /* a picture has been drawn in the frame, which what follows is drawn over */

/* The game's display buffers, in its memory. Looked up once: a symbol's lookup by name reads the whole table. */
static DisplayBuffer *gGameDisplayBuffers;

/* The area of video memory the frame being drawn is drawn in. */
static const RECT *Widescreen_FrameArea(void) {
    return &gGameDisplayBuffers[gDrawing].draw.clip;
}

static s32 Widescreen_Inside(const RECT *area, s32 x, s32 y) {
    return x >= area->x && x < area->x + area->w && y >= area->y && y < area->y + area->h;
}

/* Whether a rectangle of video memory covers the whole of an area. */
static s32 Widescreen_Covers(s32 x, s32 y, s32 width, s32 height, const RECT *area) {
    return x <= area->x && y <= area->y && x + width >= area->x + area->w && y + height >= area->y + area->h;
}

/* The picture at (x, y), the one made last where two overlap, or NULL. */
static Picture *Widescreen_PictureAt(s32 x, s32 y) {
    Picture *found = NULL;
    s32 i;

    for (i = 0; i < PICTURES; i++) {
        Picture *picture = &gPictures[i];

        if (picture->made != 0 && Widescreen_Inside(&picture->area, x, y)
            && (found == NULL || picture->made > found->made)) {
            found = picture;
        }
    }
    return found;
}

/* The picture of the frame being drawn, which Widescreen_StartFrame made. */
static Picture *Widescreen_FramePicture(void) {
    return Widescreen_PictureAt(Widescreen_FrameArea()->x, Widescreen_FrameArea()->y);
}

/* Where a picture at (x, y) is kept: in place of the one already there, or else of the one made longest ago. */
static Picture *Widescreen_SlotFor(s32 x, s32 y) {
    Picture *oldest = &gPictures[0];
    s32 i;

    for (i = 0; i < PICTURES; i++) {
        if (gPictures[i].made != 0 && gPictures[i].area.x == x && gPictures[i].area.y == y) {
            return &gPictures[i];
        }
        if (gPictures[i].made < oldest->made) {
            oldest = &gPictures[i];
        }
    }
    return oldest;
}

static void Widescreen_MakePicture(s32 x, s32 y, s32 width, s32 height, s32 scene) {
    Picture *picture = Widescreen_SlotFor(x, y);

    picture->area.x = x;
    picture->area.y = y;
    picture->area.w = width;
    picture->area.h = height;
    picture->scene = scene;
    picture->made = ++gClock;
}

/* The pictures a rectangle of video memory covers are no longer any scene's. */
static void Widescreen_ClearCovered(s32 x, s32 y, s32 width, s32 height) {
    s32 i;

    for (i = 0; i < PICTURES; i++) {
        if (Widescreen_Covers(x, y, width, height, &gPictures[i].area)) {
            gPictures[i].scene = FALSE;
        }
    }
}

/* As Menu_Update, which runs the game's menu for a frame and returns TRUE once it has closed. */
static u32 Widescreen_UpdateMenu(void) {
    u32 closed = Bridge_CallReplaced(gMenuUpdateAddress);

    gMenuRan = !closed;
    return closed;
}

void Widescreen_Init(void) {
    gGameDisplayBuffers = Memory_HostAddress(Symbols_AddressOf("gDisplayBuffers"));
    gMenuUpdateAddress = Symbols_AddressOf("Menu_Update");
    Native_Register(gMenuUpdateAddress, NATIVE_FUNCTION(Widescreen_UpdateMenu));
}

void Widescreen_SetScale(double scale) {
    gWantedScale = scale;
}

/*
 * The game starts making a frame, having drawn the last: it is shown at the
 * scale wanted, and the GTE projects it at that scale, or at the TV's shape
 * if the menu made the last, as then it is making this one too. The
 * ground's view is in the game's code, rewritten only when the projection
 * changes.
 */
static void Widescreen_StartMaking(void) {
    double projection_scale = gMenuRan ? 1.0 : gWantedScale;

    gScale = gWantedScale;
    gMenuRan = FALSE;
    if (projection_scale == gProjectionScale) {
        return;
    }
    gProjectionScale = projection_scale;
    Gte_SetHorizontalScale(projection_scale);
    GroundView_Widen(1 / projection_scale);
}

double Widescreen_MakingScale(void) {
    return gScale;
}

/*
 * A frame is drawn over the picture already where it is drawn: the game
 * clears it first, but in its wipes and fades. A frame with the menu's
 * background is shown wide.
 */
void Widescreen_StartFrame(const u32 *last_entry) {
    const RECT *area;
    s32 i;

    gDrawing = -1;
    for (i = 0; i < DISPLAY_BUFFERS; i++) {
        if (last_entry == &gGameDisplayBuffers[i].ot[DISPLAY_LAYERS - 1]) {
            gDrawing = i;
        }
    }
    if (gDrawing >= 0) {
        gMenuFrame = gScale < 1 && MenuBackground_InFrame(gDrawing);
        area = Widescreen_FrameArea();
        Widescreen_MakePicture(area->x, area->y, area->w, area->h,
                               gMenuFrame || Widescreen_IsScene(area->x, area->y));
    }
    gLayer = LAYER_BEHIND_WORLD;
    gOverPicture = FALSE;
}

void Widescreen_FinishFrame(void) {
    if (gDrawing >= 0) {
        Hud_Forget(gDrawing);
        MenuBackground_Forget(gDrawing);
        Widescreen_StartMaking();
    }
    gDrawing = -1;
    gMenuFrame = FALSE;
    gLayer = LAYER_BEHIND_WORLD;
    gOverPicture = FALSE;
}

/* The world's own ordering table is drawn between its layer and the next, so its entries change nothing. */
void Widescreen_ReachEntry(const u32 *entry) {
    const u32 *layers;
    s32 layer;

    if (gDrawing < 0) {
        return;
    }
    gPacket = Memory_GameAddress(entry);
    layers = gGameDisplayBuffers[gDrawing].ot;
    if (entry < layers || entry >= layers + DISPLAY_LAYERS) {
        return;
    }
    layer = entry - layers;
    if (layer < DISPLAY_OT_WORLD) {
        gLayer = LAYER_IN_FRONT_OF_WORLD;
    } else if (layer == DISPLAY_OT_WORLD) {
        gLayer = LAYER_WORLD;
    } else {
        gLayer = LAYER_BEHIND_WORLD;
    }
}

/* Only what the GTE projected narrower is shown wider. */
void Widescreen_NoteProjected(void) {
    if (gDrawing >= 0 && gProjectionScale < 1) {
        Widescreen_FramePicture()->scene = TRUE;
    }
}

/* The menu's 3D, which the GTE projects at the TV's shape, is squeezed toward the middle as its 2D is. */
void Widescreen_SqueezeProjected(GpuStyle *style) {
    const RECT *frame;

    if (!gMenuFrame || gProjectionScale != 1.0) {
        return;
    }
    frame = Widescreen_FrameArea();
    style->horizontal_scale = gScale;
    style->horizontal_middle = frame->x + frame->w / 2.0f;
    style->squeeze_area = TRUE;
}

/* Outside a display buffer's table nothing is squeezed: the squeeze is measured by its frame. */
void Widescreen_NotePicture(s32 page_x, s32 page_y) {
    if (gDrawing >= 0 && Widescreen_IsScene(page_x, page_y)) {
        Widescreen_FramePicture()->scene = TRUE;
        gOverPicture = TRUE;
    }
}

void Widescreen_NoteFill(s32 x, s32 y, s32 width, s32 height) {
    Widescreen_ClearCovered(x, y, width, height);
}

void Widescreen_NoteLoad(s32 x, s32 y) {
    s32 i;

    for (i = 0; i < PICTURES; i++) {
        if (Widescreen_Inside(&gPictures[i].area, x, y)) {
            gPictures[i].scene = FALSE;
        }
    }
}

void Widescreen_NoteMove(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y) {
    const Picture *source = Widescreen_PictureAt(from_x, from_y);

    if (source != NULL && Widescreen_Covers(from_x, from_y, width, height, &source->area)) {
        Widescreen_MakePicture(x, y, width, height, source->scene);
    } else {
        Widescreen_ClearCovered(x, y, width, height);
    }
}

/*
 * Whether 2D drawn now is squeezed, as widescreen.h says: in front of a
 * scene, drawn from a layer in front of the world or over a picture, or in
 * a frame with the menu's background.
 */
static s32 Widescreen_Squeezed(void) {
    return (gLayer == LAYER_IN_FRONT_OF_WORLD && Widescreen_FramePicture()->scene) || gOverPicture || gMenuFrame;
}

/* What covers the frame across, as a fade does, isn't squeezed. */
static s32 Widescreen_SpansFrame(s32 left, s32 right) {
    const RECT *frame = Widescreen_FrameArea();

    return left <= frame->x && right >= frame->x + frame->w;
}

/*
 * What 2D in front of a scene, from the edge `left` to the edge `right`, is
 * squeezed toward: the HUD toward the side of the frame it is kept at, so
 * that it keeps to the sides of the wider picture, and the rest toward the
 * frame's middle. The area's part of the HUD is kept at the side it is
 * drawn on.
 */
static float Widescreen_SqueezedToward(s32 left, s32 right) {
    const RECT *frame = Widescreen_FrameArea();
    float middle = frame->x + frame->w / 2.0f;
    HudSide side = Hud_SideOf(gDrawing, gPacket);

    if (side == HUD_EITHER) {
        side = (left + right) / 2.0f < middle ? HUD_LEFT : HUD_RIGHT;
    }
    switch (side) {
    case HUD_LEFT:
        return frame->x;
    case HUD_RIGHT:
        return frame->x + frame->w;
    default:
        return middle;
    }
}

/* Whether a drawing area is as wide as the frame being drawn. */
static s32 Widescreen_AcrossFrame(const GpuStyle *style) {
    const RECT *frame = Widescreen_FrameArea();

    return style->area_left <= frame->x && style->area_right + 1 >= frame->x + frame->w;
}

/*
 * 2D is squeezed by as much of it as the drawing area shows: the game
 * draws some boxes as the whole width, kept inside a narrower drawing area,
 * which is squeezed with them. Only a display buffer's frame is shown wide,
 * so the frame is that buffer's. A drawing area as wide as the frame is
 * kept in a scene, so that what reaches past the frame's edges, as the
 * ring of the wipe after loading a save does, reaches the wider picture's.
 * The menu's background fills its frame, so its drawing area, the frame, is
 * kept; the menu's others are squeezed, as what they hide past the frame's
 * edges is better left hidden.
 */
void Widescreen_Squeeze(GpuStyle *style, s32 left, s32 right) {
    if (!Widescreen_Squeezed()) {
        return;
    }
    left = MAX(left, style->area_left);
    right = MIN(right, style->area_right + 1);
    if (Widescreen_SpansFrame(left, right)) {
        return;
    }
    style->horizontal_scale = gScale;
    style->horizontal_middle = Widescreen_SqueezedToward(left, right);
    style->squeeze_area = gMenuFrame ? !MenuBackground_Has(gDrawing, gPacket) : !Widescreen_AcrossFrame(style);
}

s32 Widescreen_ModelPictureShift(s32 page_x, s32 page_y, s32 left, s32 right) {
    float middle = (left + right) / 2.0f;

    if (gDrawing < 0 || gProjectionScale == 1.0 || gLayer != LAYER_IN_FRONT_OF_WORLD || !Widescreen_FramePicture()->scene
        || Widescreen_IsScene(page_x, page_y) || Widescreen_SpansFrame(left, right)) {
        return 0;
    }
    return lround((Widescreen_SqueezedToward(left, right) - middle) * (1 - gScale));
}

/*
 * What is drawn over a picture is in front of it, even when drawn from the
 * world's layer, and a frame with the menu's background has no world.
 */
s32 Widescreen_AmongScene(void) {
    return gLayer == LAYER_WORLD && !gOverPicture && !gMenuFrame && Widescreen_FramePicture()->scene;
}

s32 Widescreen_InWorldOrBehind(void) {
    return gDrawing >= 0 && gLayer != LAYER_IN_FRONT_OF_WORLD;
}

/* The world is drawn inside its frame's drawing area, so what covers that across covers the frame. */
void Widescreen_SqueezeAmongScene(GpuStyle *style, float left, float right) {
    if (left <= style->area_left && right > style->area_right) {
        return;
    }
    style->horizontal_scale = gScale;
    style->horizontal_middle = (left + right) / 2.0f;
    style->own_middle = TRUE;
}

s32 Widescreen_IsScene(s32 x, s32 y) {
    const Picture *picture = Widescreen_PictureAt(x, y);

    return picture != NULL && picture->scene;
}
