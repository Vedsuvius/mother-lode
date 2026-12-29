#ifndef MENU_FONT_H
#define MENU_FONT_H

#include <SDL3/SDL.h>

#include "common.h"

/*
 * The menu's font: Pixel Operator, by Jayvee Enaguas, released under CC0
 * 1.0 (port/fonts), kept as pixels by tools/make_menu_font.py. Its letters
 * are as wide as their shapes, and each glyph's pixels lie on
 * MENU_FONT_ROWS rows from the top of its line. Characters it hasn't, past
 * printable ASCII, are drawn as question marks.
 */
#define MENU_FONT_ROWS 13

/* How far a glyph moves the pen on, and its rows of pixels, the lowest bit the leftmost. */
typedef struct MenuGlyph {
    u8 advance;
    u16 rows[MENU_FONT_ROWS];
} MenuGlyph;

/* How wide text is, in the font's pixels, or the first `length` characters of it. */
s32 MenuFont_Width(const char *text);
s32 MenuFont_WidthOf(const char *text, u32 length);

/* How many of text's characters, from its start, fit in `width` of the font's pixels. */
u32 MenuFont_FittingLength(const char *text, s32 width);

/*
 * How many of text's characters go on a line `width` wide, for text
 * written over several: as many whole words as fit, or of a word longer
 * than the line, as much as fits.
 */
u32 MenuFont_LineLength(const char *text, s32 width);

/* Draws text, or the first `length` characters of it, in the renderer's draw colour, from the top left of its line. */
void MenuFont_Draw(SDL_Renderer *renderer, s32 x, s32 y, const char *text);
void MenuFont_DrawLength(SDL_Renderer *renderer, s32 x, s32 y, const char *text, u32 length);

/*
 * A label: a line of text on a dark backing that keeps it readable over the
 * game, as a new surface in SDL_PIXELFORMAT_RGBA32, for the caller to
 * destroy, to show in a corner of the window with each of its pixels
 * MenuFont_LabelScale of the window's each way.
 */
SDL_Surface *MenuFont_Label(const char *text);
s32 MenuFont_LabelScale(s32 window_height);

#endif /* MENU_FONT_H */
