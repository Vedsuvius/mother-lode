#ifndef WIDESCREEN_H
#define WIDESCREEN_H

#include "common.h"
#include "renderer.h"

/*
 * Widescreen: the game's 3D scenes fill a window wider than the TV's 4:3.
 * The GTE projects them narrower across, so that more of each fits in the
 * PS1's picture, which the window shows that much wider (video.c), and the
 * ground is drawn for the wider view (ground_view.h).
 *
 * The game's menu is shown wide too, as are the other screens that draw
 * its background, with all of a frame of theirs squeezed toward the middle
 * to keep its shape, the 3D the menu shows included, such as the equipment
 * page's special weapon: the GTE projects the frames the menu makes at the
 * TV's shape, as it would squeeze about its screen offset, which need not
 * be the frame's middle. The background is drawn wider to fill the
 * picture (menu_background.h). The GTE's scale changes only as the game
 * starts making a frame, so that each frame is drawn knowing the scale it
 * was projected at.
 *
 * Only what the GTE projects narrower belongs stretched, and the menu's
 * screens, so, frame by frame, as DrawOTagEnv draws the game's ordering
 * table:
 * - a frame's picture in video memory, or a copy of one, is a scene's,
 *   shown wide, once a frame draws a projected polygon into it, or a 15-bit
 *   picture of a scene: an earlier frame shown again, as the pause screen
 *   and the swirl between areas show one. It is one until it is cleared or
 *   loaded into. Frames are drawn over the picture already where they are
 *   drawn: the game clears it first, but for its wipes and fades between
 *   areas, which draw over the last frame or a copy of it. A frame with the
 *   menu's background is shown wide as a scene is. Any other, such as the
 *   title's, keeps the TV's shape, with black bars beside it.
 * - In a frame with the menu's background, everything is squeezed toward
 *   the frame's middle by as much as the picture is stretched, with the
 *   drawing area it is kept inside, but for the background, which fills
 *   the frame.
 * - In a scene, 2D in front of it is squeezed toward the frame's middle by
 *   as much as the picture is stretched, so that it keeps its shape, and so
 *   is the drawing area it is kept inside, as the minimap is kept inside
 *   its box; but a drawing area as wide as the frame is kept, so that what
 *   reaches past the frame's edges, as a wipe's ring does, reaches the
 *   wider picture's. The HUD is squeezed toward the side of the frame it is
 *   on instead (hud.h), so that it keeps to the sides of the wider picture.
 *   In front is drawn from the layers of a display buffer's table in front
 *   of the world (display.h), as the HUD, text and windows are, or drawn
 *   over a picture, as the pause screen's box is. What covers the frame
 *   across, as a fade does, isn't squeezed.
 * - A 15-bit picture in front of a scene that isn't a scene's is a model's:
 *   Roll's development screen draws the turning weapon in the middle of the
 *   frame, before the world covers it, and copies it into its box. The GTE
 *   projected it narrower already, so it is only moved, as the middle of
 *   its box is.
 * - 2D among the world, such as candle flames and an effect's ring, is
 *   drawn about a point the GTE projected, already squeezed toward the
 *   middle with the rest of the scene, so it is squeezed only about its
 *   own middle: each shape's, which gpu.c finds as the polygons and
 *   rectangles that share edges, or the point itself where the port knows
 *   it (screen_motion.h), as for a glow that is part of a ring. A shape as
 *   wide as the frame isn't squeezed. The drawing area, the frame's edge,
 *   is kept.
 */

/* Finds the game's display buffers in its memory, and has Menu_Update say when the menu makes a frame. */
void Widescreen_Init(void);

/*
 * How much narrower scenes are to be projected across, and 2D in front of
 * them squeezed, from the next frame the game starts making: 1 for no
 * widescreen.
 */
void Widescreen_SetScale(double scale);

/* How much narrower across than the TV's shape the frame being made is shown, if it is shown wide. */
double Widescreen_MakingScale(void);

/*
 * DrawOTagEnv starts drawing an ordering table, given its last entry, and
 * finishes it. A display buffer's is the frame the game made last, and the
 * game starts making the next as it finishes.
 */
void Widescreen_StartFrame(const u32 *last_entry);
void Widescreen_FinishFrame(void);

/* DrawOTagEnv reaches an entry of the table. */
void Widescreen_ReachEntry(const u32 *entry);

/* The GPU drew a projected polygon: if the GTE projected it narrower, the frame's picture is a scene's. */
void Widescreen_NoteProjected(void);

/* Has a projected polygon drawn now squeezed across in its style if it is the menu's, in its frame shown wide. */
void Widescreen_SqueezeProjected(GpuStyle *style);

/*
 * The GPU drew a 15-bit picture from the texture page at (page_x, page_y):
 * if it is a scene's, so is the frame's, and what follows is over it.
 */
void Widescreen_NotePicture(s32 page_x, s32 page_y);

/* The GPU filled a rectangle of video memory: a picture it covers is cleared. */
void Widescreen_NoteFill(s32 x, s32 y, s32 width, s32 height);

/* The GPU loaded an image into video memory at (x, y), as a movie's frames are: a picture it lands in is no scene's. */
void Widescreen_NoteLoad(s32 x, s32 y);

/*
 * The GPU copied a rectangle of video memory from (from_x, from_y) to
 * (x, y): a whole picture copied is a picture where it lands, as a wipe
 * and the pause screen copy the frame shown, and other copies clear the
 * pictures they cover.
 */
void Widescreen_NoteMove(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y);

/*
 * Has 2D drawn now, from the edge `left` to the edge `right` in video
 * memory, squeezed across in its style if it is in front of a scene.
 */
void Widescreen_Squeeze(GpuStyle *style, s32 left, s32 right);

/*
 * How far across a 15-bit picture drawn now from the texture page at
 * (page_x, page_y), from the edge `left` to the edge `right`, is moved to
 * keep its place among the 2D squeezed about it, in whole pixels: 0 unless
 * it is a picture of a model in front of a scene.
 */
s32 Widescreen_ModelPictureShift(s32 page_x, s32 page_y, s32 left, s32 right);

/* Whether 2D drawn now is among a scene's world, to be squeezed by Widescreen_SqueezeAmongScene. */
s32 Widescreen_AmongScene(void);

/* Whether what is drawn now is from a display buffer's table, in the world's layer or behind it. */
s32 Widescreen_InWorldOrBehind(void);

/*
 * Has a shape among a scene's world, from the edge `left` to the edge
 * `right`, to a fraction of a pixel, squeezed across about its middle in
 * its style. It depends only on the style, so a shape can be drawn after
 * the layer it was drawn from.
 */
void Widescreen_SqueezeAmongScene(GpuStyle *style, float left, float right);

/* Whether the picture at (x, y) in video memory is a scene's. */
s32 Widescreen_IsScene(s32 x, s32 y);

#endif /* WIDESCREEN_H */
