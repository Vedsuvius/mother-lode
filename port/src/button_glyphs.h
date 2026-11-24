#ifndef BUTTON_GLYPHS_H
#define BUTTON_GLYPHS_H

#include "common.h"
#include "controls.h"

/*
 * Glyphs for keys and buttons in the game's own text, drawn in the style
 * of the font's PS1 buttons: a key is its name on a keycap, and a
 * controller's button its symbol on a disc, or the font's own for a
 * PlayStation controller. Each is one or more characters (message.h) of
 * codes the game's text never uses.
 */

/* Glyphs a caller asks for by name rather than by binding. */
typedef enum ButtonGlyph {
    BUTTON_GLYPH_LEFT_STICK,
    BUTTON_GLYPH_RIGHT_STICK,
    BUTTON_GLYPH_MOUSE, /* moved, rather than a button of it pressed */
} ButtonGlyph;

void ButtonGlyphs_Init(void);

/* Writes the glyphs' pictures into the font's texture page if they aren't there: before a message opens. */
void ButtonGlyphs_Install(void);

/*
 * Writes the characters for a binding, at most `room` of them: the glyph
 * for a controller's button as the controller connected labels it, or a
 * mouse button's, or else its name on a keycap, cut short to fit. Returns
 * how many it wrote.
 */
u32 ButtonGlyphs_Write(Binding binding, u8 *text, u32 room);

/* The character for a glyph named above. */
u8 ButtonGlyphs_Character(ButtonGlyph glyph);

/* How wide characters and pen moves are drawn, in pixels, glyphs among them. */
s32 ButtonGlyphs_Width(const u8 *text, u32 length);

/* The character drawn as a control's glyph followed by " button", or " key" for a key. */
u8 ButtonGlyphs_WordCharacter(Control control);

/* A character drawn as nothing, taking no room. */
u8 ButtonGlyphs_NothingCharacter(void);

#endif /* BUTTON_GLYPHS_H */
