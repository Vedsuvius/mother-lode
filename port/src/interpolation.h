#ifndef INTERPOLATION_H
#define INTERPOLATION_H

#include "corner_match.h"
#include "gpu.h"
#include "precision.h"
#include "renderer.h"

/*
 * Smooth motion. The game moves everything a fixed step a frame, at 30
 * frames a second in the field, so between its frames the port draws
 * frames of its own, as often as the fps cap allows (window.h): each
 * corner part of the way from where it was in the game's frame before to
 * where it is, seen from a camera part of the way from where the game's
 * camera was to where it is.
 *
 * Each frame the game draws into a display buffer is kept as the GPU drew
 * it: its triangles, rectangles and fills, each 3D corner with where it is
 * in the world and where it was in the frame before (corner_match.h), and
 * the cameras. While the frame is shown, from the vblank that shows it to
 * the one that shows the next, it is drawn again into a picture apart from
 * video memory (renderer.h) for each picture the window presents, the
 * fraction of the way through it that the frame before took to show. So a
 * frame is shown from where the frame before had everything, a frame late,
 * to where it has it.
 *
 * What the exact camera sees moves in the world, and the exact camera moves
 * past it (exact_camera.h): a corner not in the frame before stays at its
 * place in the world, so the ground coming into view as the camera turns
 * meets the ground already in it. The ground is drawn wider than the view
 * (ground_view.h), for what the camera has turned away from, but the game
 * leaves out each face wholly off the screen, so while the camera moves,
 * the frame before's world that stands still past the frame's edges is
 * drawn under it. What only the game's camera
 * sees, such as a menu's models, which have cameras of their own, moves in
 * the game camera's view. Corners the GTE didn't project exactly, and those
 * the game placed itself, go with the corners of their triangle that it
 * did. Corners the port places on the screen itself, such as stage 17's sky
 * and the menu's background, move on the screen from where they were in the
 * frame before, and those the game placed about a point the GTE projected,
 * such as a glow's, as the point moves (screen_motion.h); a shape squeezed
 * about its own middle for widescreen takes its middle with it, and a
 * drawing area the port follows, such as the town minimap's, moves part of
 * the way from where it was too. Other 2D polygons and rectangles stay
 * where they are, and colours as they are but those the port follows, such
 * as the fade's, which change part of the way from the frame before's. A
 * frame that draws the picture the frame before left again over itself, as
 * the swirl of the reset does, which drawing again would draw from a
 * picture changed since, is shown dissolving from that picture into its
 * own.
 *
 * A frame is shown as the game drew it where it can't be drawn again: when
 * something besides its triangles, rectangles and fills went into its
 * buffer, or into video memory it reads texels from, as the pause screen
 * copies the frame over textures and loads them back as it ends; or nothing
 * in it moves or changes; after the exact camera cuts;
 * and when it has been shown longer than the frame before, or that one
 * longer than any frame should take, as across a pause.
 */

/* How a corner of a triangle moves between frames, to draw it part of the way. */
typedef struct CornerMotion {
    s32 known;             /* it can move: it has a place in the world (precision.h), or it moves on the screen alone */
    s32 flat;              /* it was placed on the screen, not projected: it is drawn flat, at its pixel */
    s32 on_screen;         /* it moves on the screen alone, from screen_before away from where it is */
    float screen_before[2];
    /*
     * One placed about a point: how far across and down it was, about the
     * point in the frame before, from its place about it now, as the shape
     * it is a corner of grew, shrank or turned.
     */
    float shape_before[2];
    s32 from_exact_camera; /* it was drawn from where the exact camera sees it, not the game's camera */
    s32 seen_before;       /* it was in the frame before, at `before` */
    CornerPlace now;
    CornerPlace before;
    float screen_scale[2]; /* see PreciseVertex */
} CornerMotion;

/* Finds the game's camera, whose aim tells a cut from a move. */
void Interpolation_Init(void);

/* Whether frames are drawn between the game's from now on, with an fps cap above 30, where the renderer can. */
void Interpolation_SetOn(s32 on);

/* A corner the GTE projected, drawn or not, to find in the next frame (corner_match.h). */
void Interpolation_NoteProjected(const PreciseVertex *corner);

/* How a corner drawn now moves, from its record, drawn from the exact camera's position or the game camera's. */
CornerMotion Interpolation_Motion(const PreciseVertex *corner, s32 from_exact_camera);

/* How a corner placed on the screen alone moves: it was `across` and `down` from here in the frame before. */
CornerMotion Interpolation_ScreenMotion(s32 across, s32 down);

/*
 * How a corner placed on the screen about a point the GTE projected moves:
 * as the point does, and as its shape changed since the frame before, from
 * `shape_across` and `shape_down` (see CornerMotion.shape_before).
 */
CornerMotion Interpolation_MotionAbout(const PreciseVertex *point, s32 from_exact_camera, s32 shape_across,
                                       s32 shape_down);

/* A textured triangle's corners' texels in the frame before, u and v, where its texture scrolled (texel_scroll.h). */
typedef struct TexelsBefore {
    s16 corners[3][2];
} TexelsBefore;

/*
 * Keeps what the GPU draws, as it draws it: a triangle with its corners'
 * colour before and texels before, a rectangle with its colour before, as
 * a colour word has it, and how its corner moves, each if known; a line,
 * which the GPU draws a pixel at a time, with how its ends move.
 */
void Interpolation_KeepTriangle(const GpuVertex *v0, const GpuVertex *v1, const GpuVertex *v2,
                                const CornerMotion *m0, const CornerMotion *m1, const CornerMotion *m2,
                                const GpuStyle *style, const u32 *color_before, const TexelsBefore *texels_before);
void Interpolation_KeepRectangle(const GpuVertex *corner, s32 width, s32 height, const GpuStyle *style,
                                 const u32 *color_before, const CornerMotion *motion);
void Interpolation_KeepLine(const GpuVertex *from, const GpuVertex *to, const CornerMotion motions[2],
                            const GpuStyle *style);
void Interpolation_KeepFill(s32 x, s32 y, s32 width, s32 height, u16 pixel);

/* How pixels get to a place in video memory: sent from RAM, or moved from elsewhere in it. */
typedef enum TransferKind {
    TRANSFER_LOAD,
    TRANSFER_MOVE,
} TransferKind;

/* Pixels sent to video memory, or moved within it, which a frame drawn again can't have, or read texels from. */
void Interpolation_NoteTransfer(TransferKind kind, s32 x, s32 y, s32 width, s32 height);

/*
 * A rectangle of the frame being drawn was copied from (from_x, from_y) to
 * (x, y), after Interpolation_NoteTransfer: where a rectangle then shows
 * all of the copy, frames between the game's draw what the copy is of
 * there instead, so that it moves in them. Roll's development screen shows
 * the turning weapon so.
 */
void Interpolation_NoteModelCopied(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y);

/*
 * A primitive kept of a frame that draws the picture the frame before left
 * again over itself (screen_motion.h): the frame is shown between the
 * game's dissolving from that picture into its own, rather than drawn again.
 */
void Interpolation_NoteDissolving(const GpuStyle *style);

/* The window shows the GPU's display from `seconds` on (game_clock.h), as it does from each vblank (video.h). */
void Interpolation_ShowDisplay(const GpuDisplay *display, double seconds);

/*
 * The picture to show at `seconds` in place of video memory's display, the
 * size of the display at the resolution scale; FALSE to show video memory.
 */
s32 Interpolation_Picture(double seconds, GpuFrame *picture);

#ifdef DEVELOPMENT
/*
 * Writes the triangles of the frame shown to the text file at `path`, one
 * a line in the order the GPU drew them, with each corner's pixel and,
 * where it has one, its exact position: FALSE, with SDL's error saying
 * why, if the file can't be written. Frames are kept only while they are
 * drawn between the game's (an fps cap above 30), else the file is empty.
 */
s32 Interpolation_WriteShown(const char *path);
#endif

#endif /* INTERPOLATION_H */
