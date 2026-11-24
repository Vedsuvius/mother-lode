#ifndef SCREEN_MOTION_H
#define SCREEN_MOTION_H

#include "common.h"
#include "precision.h"

/*
 * How a corner placed on the screen, rather than projected by the GTE,
 * moves between frames, so that frames drawn between the game's move it
 * part of the way (interpolation.h): one the port places itself, natively,
 * such as a tile of stage 17's sky, from where it was in the frame before;
 * one the game placed about a point the GTE projected, such as a corner of
 * the glow about a buster shot, as that point moves, and as the shape it
 * is a corner of grew, shrank or turned, if the port knows. A corner can be
 * gone from the frame, as those of a message window's box that shrank away
 * are: the port puts them in the frame, going from where they were in the
 * frame before, but only frames drawn between the game's draw them. A
 * corner of the drawing area, which moves the same way, as the town
 * minimap's does as it slides in (hud.h). How the colour of a rectangle or
 * polygon the port follows, such as the fade's, changed since the frame
 * before. And which primitives are of a frame that draws the picture the
 * frame before left again over itself, as the swirl does (screen_fade.h),
 * which frames drawn between the game's show dissolving from that picture
 * into this frame's. Records are kept beside the word of a packet that
 * holds the corner's position, the command that sets the area's corner,
 * the colour, or the primitive's command, as precision.h keeps a projected
 * corner's, and count only for that word, and for the ordering table being
 * built when they were kept: packets' memory is used again frame after
 * frame.
 */

/* Keeps a record beside a packet's word holding a corner's position, or setting one of the drawing area's, now. */
void ScreenMotion_Keep(const u32 *word, s32 before_x, s32 before_y);

/* As ScreenMotion_Keep, for a corner gone from the frame since, which goes to where the word has it. */
void ScreenMotion_KeepGone(const u32 *word, s32 before_x, s32 before_y);

/* Where the corner whose position is in a packet's word was in the frame before, if a record is beside it. */
s32 ScreenMotion_Before(const u32 *word, s32 *before_x, s32 *before_y);

/* Whether the corner whose position is in a packet's word is gone from the frame, if a record is beside it. */
s32 ScreenMotion_Gone(const u32 *word);

/*
 * Keeps the record of a point the GTE projected, which corners are placed
 * about: returns what ScreenMotion_KeepAbout knows it by, or 0 if there is
 * no room for it.
 */
u32 ScreenMotion_KeepPoint(const PreciseVertex *point);

/*
 * Keeps a record beside a packet's position word, which was placed about a
 * point kept with ScreenMotion_KeepPoint: in the frame before, about the
 * point then, it was `shape_across` and `shape_down` from its place about
 * the point now, as its shape changed; 0 for a shape that didn't.
 */
void ScreenMotion_KeepAbout(const u32 *word, u32 point, s32 shape_across, s32 shape_down);

/*
 * The record of the point the corner whose position is in a packet's word
 * was placed about, if one is beside it, and how its shape changed.
 */
const PreciseVertex *ScreenMotion_About(const u32 *word, s32 *shape_across, s32 *shape_down);

/* Keeps a record beside a packet's colour word, which already holds its colour now, of its colour before. */
void ScreenMotion_KeepColorBefore(const u32 *word, u32 before);

/* The colour the packet whose colour word this is had in the frame before, if a record is beside it. */
s32 ScreenMotion_ColorBefore(const u32 *word, u32 *before);

/*
 * Keeps a record beside a primitive's command word: it is of a frame that
 * draws the picture the frame before left again over itself.
 */
void ScreenMotion_KeepDissolving(const u32 *word);

/* Whether the primitive whose command word this is has such a record beside it. */
s32 ScreenMotion_Dissolves(const u32 *word);

/* An ordering table has been drawn: the records kept since are for the next. */
void ScreenMotion_FinishFrame(void);

#endif /* SCREEN_MOTION_H */
