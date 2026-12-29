#include "menu_font.h"

#include <string.h>

#include "menu_font_glyphs.h"
#include "port.h"

/* A glyph row's bits, and the most pixels one glyph has, which a glyph is drawn with in one call. */
#define GLYPH_ROW_BITS 16
#define GLYPH_PIXELS_MOST (MENU_FONT_ROWS * GLYPH_ROW_BITS)
/*
 * A label's pixels are a whole number of the window's: one more for each
 * this many of its rows, so that it keeps about its share of the window
 * at any size.
 */
#define LABEL_WINDOW_ROWS_PER_SCALE 480
/* The space around a label's text, in its pixels. */
#define LABEL_MARGIN 2

static const SDL_Color LABEL_BACKING_COLOR = {0, 0, 0, 160};
static const SDL_Color LABEL_TEXT_COLOR = {255, 255, 255, 255};

static const MenuGlyph *MenuFont_Glyph(char character) {
    unsigned char code = (unsigned char)character;

    if (code < MENU_FONT_FIRST_CHARACTER || code > MENU_FONT_LAST_CHARACTER) {
        code = '?';
    }
    return &gMenuGlyphs[code - MENU_FONT_FIRST_CHARACTER];
}

s32 MenuFont_WidthOf(const char *text, u32 length) {
    s32 width = 0;
    u32 i;

    for (i = 0; i < length && text[i] != '\0'; i++) {
        width += MenuFont_Glyph(text[i])->advance;
    }
    return width;
}

s32 MenuFont_Width(const char *text) {
    return MenuFont_WidthOf(text, strlen(text));
}

u32 MenuFont_FittingLength(const char *text, s32 width) {
    u32 length = strlen(text);

    while (length > 0 && MenuFont_WidthOf(text, length) > width) {
        length--;
    }
    return length;
}

u32 MenuFont_LineLength(const char *text, s32 width) {
    u32 fits = MenuFont_FittingLength(text, width);
    u32 length = fits;

    if (text[fits] == '\0') {
        return fits;
    }
    while (length > 0 && text[length] != ' ') {
        length--;
    }
    return length > 0 ? length : fits;
}

void MenuFont_DrawLength(SDL_Renderer *renderer, s32 x, s32 y, const char *text, u32 length) {
    SDL_FPoint pixels[GLYPH_PIXELS_MOST];
    u32 i;

    for (i = 0; i < length && text[i] != '\0'; i++) {
        const MenuGlyph *glyph = MenuFont_Glyph(text[i]);
        s32 count = 0;
        s32 row;
        s32 column;

        for (row = 0; row < MENU_FONT_ROWS; row++) {
            for (column = 0; column < glyph->advance; column++) {
                if (glyph->rows[row] & (1 << column)) {
                    pixels[count].x = x + column;
                    pixels[count].y = y + row;
                    count++;
                }
            }
        }
        SDL_RenderPoints(renderer, pixels, count);
        x += glyph->advance;
    }
}

void MenuFont_Draw(SDL_Renderer *renderer, s32 x, s32 y, const char *text) {
    MenuFont_DrawLength(renderer, x, y, text, strlen(text));
}

SDL_Surface *MenuFont_Label(const char *text) {
    SDL_Surface *label = SDL_CreateSurface(MenuFont_Width(text) + 2 * LABEL_MARGIN, MENU_FONT_ROWS + 2 * LABEL_MARGIN,
                                           SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer = label != NULL ? SDL_CreateSoftwareRenderer(label) : NULL;

    if (renderer == NULL) {
        Port_Fatal("can't draw a label (%s)", SDL_GetError());
    }
    SDL_SetRenderDrawColor(renderer, LABEL_BACKING_COLOR.r, LABEL_BACKING_COLOR.g, LABEL_BACKING_COLOR.b,
                           LABEL_BACKING_COLOR.a);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, LABEL_TEXT_COLOR.r, LABEL_TEXT_COLOR.g, LABEL_TEXT_COLOR.b, LABEL_TEXT_COLOR.a);
    MenuFont_Draw(renderer, LABEL_MARGIN, LABEL_MARGIN, text);
    SDL_FlushRenderer(renderer);
    SDL_DestroyRenderer(renderer);
    return label;
}

s32 MenuFont_LabelScale(s32 window_height) {
    return MAX(1, window_height / LABEL_WINDOW_ROWS_PER_SCALE);
}
