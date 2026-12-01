/*
 * The game's screens show the PS1 controller's buttons in pictures in
 * their 4-bit textures: the bar along the foot of the Options screen and
 * the in-game menu, "< (cross) Confirm (triangle) Cancel >", each button a
 * 9-texel disc; the in-game menu's circle before "Spec.Weapon <-> Lifter",
 * which swaps the special weapon, a 14-texel disc whose top and bottom
 * halves the texture keeps apart; and the tabs naming L2 and R2 at the top
 * of its pages. As textures load into video memory (LoadImage), the port
 * finds the pictures in them by their texels, keeps a copy of each as it
 * was, and draws over it the glyph of what its control is bound to on the
 * device the player is using, in the picture's own colours: a controller's
 * face button as its letter on the picture, or for a PlayStation
 * controller its symbol; the picture as it was where that is the button
 * bound; a mouse with the button lit; or anything else, a key above all,
 * as a keycap with the first two letters of its name's last word, or the
 * name if it is one letter, in tiny letters. It keeps where it drew them,
 * and draws them again when they would show something else.
 */
#include "button_pictures.h"

#include "checksum.h"

#include <ctype.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "controls.h"
#include "gpu.h"
#include "input.h"
#include "port.h"

#define TEXELS_PER_PIXEL 4
#define TEXEL_BITS 4
#define TEXEL_MASK 0xF
/* A texel a glyph leaves as it is. */
#define TEXEL_KEPT 0xFF
/* The largest picture, and the 16-bit pixels a line of it can span. */
#define CANVAS_WIDTH_MOST 19
#define CANVAS_HEIGHT_MOST 16
#define CANVAS_PIXELS_MOST (CANVAS_WIDTH_MOST / TEXELS_PER_PIXEL + 2)
#define PARTS_MOST 2
/* Places of the game's pictures kept track of: a screen's texture has a few, and few are loaded at once. */
#define PLACES_MOST 16
#define FACE_BUTTONS 4

/* A picture's texels, or a glyph's, TEXEL_KEPT where it leaves the picture's. */
typedef u8 Canvas[CANVAS_HEIGHT_MOST][CANVAS_WIDTH_MOST];

/* Lines of a picture kept together in its texture: from canvas_v, `height` of them, `texture_dv` below its top. */
typedef struct PicturePart {
    s32 canvas_v;
    s32 height;
    s32 texture_dv;
} PicturePart;

/* The colours of a picture's colour table a glyph is drawn in, by their numbers. */
typedef struct PictureColors {
    u8 face;  /* a disc's or a keycap's face */
    u8 edge;  /* a keycap's and a mouse's edge */
    u8 text;  /* letters, and a PlayStation controller's symbols */
    u8 lit;   /* the mouse's button bound */
    u8 xbox[FACE_BUTTONS]; /* an Xbox controller's A, B, X and Y, as near as the table has */
} PictureColors;

/*
 * A picture is known in the game's texture by its signature, without the
 * port holding a copy of it: some of its lines, which of each line's
 * columns count, and one checksum of all their texels. Each of those lines
 * begins and ends with a texel of the picture's outline colour, which
 * rules out most places before the checksum is worked out.
 */
typedef struct PictureKind {
    Control control;
    Binding playstation; /* the PS1 button it shows, on a PlayStation controller */
    s32 width;
    s32 height;
    PicturePart parts[PARTS_MOST];
    u32 part_count;
    /* Where on it a glyph goes: the picture's own face. */
    s32 face_u;
    s32 face_v;
    s32 face_width;
    s32 face_height;
    /* Lines of the canvas, from signature_v; which columns of each count, a bit each from the lowest. */
    s32 signature_v;
    const u32 *signature_columns;
    s32 signature_height;
    u32 signature_checksum;
    u8 outline_texel;
    const PictureColors *colors;
} PictureKind;

/* The bar's colour table: a dark slate, greys, a white, and the colours of the buttons. */
static const PictureColors gBarColors = {0x2, 0x5, 0x6, 0x8, {0xF, 0xE, 0xD, 0x8}};
/* The in-game menu's: a dark grey, light greys, a white, and a red, a green and a blue. */
static const PictureColors gMenuColors = {0xA, 0xC, 0x6, 0x6, {0xF, 0xE, 0x2, 0x6}};

/* A 9-texel disc's lines, without the corners around it. */
static const u32 gDiscColumns[] = {0x0007C, 0x000FE, 0x001FF, 0x001FF, 0x001FF, 0x001FF, 0x001FF, 0x000FE, 0x0007C};
/* The circle's top half, from its third line: the lines above take in a neighbouring picture's texels. */
static const u32 gCircleColumns[] = {0x007F0, 0x00FF8, 0x01FFC, 0x03FFE, 0x03FFE, 0x03FFE};
static const u32 gTabColumns[] = {0x7FFFF, 0x7FFFF, 0x7FFFF, 0x7FFFF, 0x7FFFF,
                                  0x7FFFF, 0x7FFFF, 0x7FFFF, 0x7FFFF, 0x7FFFF};

#define BUTTON(code) {BINDING_GAMEPAD_BUTTON, code}
#define TRIGGER(axis) {BINDING_GAMEPAD_TRIGGER, axis}
#define WHOLE(width, height) {{0, height, 0}}, 1, 0, 0, width, height
#define SIGNATURE(first_line, columns) first_line, columns, SDL_arraysize(columns)

static const PictureKind gKinds[] = {
    {CONTROL_CONFIRM, BUTTON(SDL_GAMEPAD_BUTTON_SOUTH), 9, 9, WHOLE(9, 9), SIGNATURE(0, gDiscColumns), 0x384A67A4,
     0x2, &gBarColors},
    {CONTROL_CANCEL, BUTTON(SDL_GAMEPAD_BUTTON_NORTH), 9, 9, WHOLE(9, 9), SIGNATURE(0, gDiscColumns), 0xA5725177,
     0x2, &gBarColors},
    /* Its bottom half is 24 lines below its top in the texture. */
    {CONTROL_CIRCLE, BUTTON(SDL_GAMEPAD_BUTTON_EAST), 16, 16, {{0, 8, 0}, {8, 8, 24}}, 2, 1, 2, 14, 12,
     SIGNATURE(2, gCircleColumns), 0x4099A5AE, 0xA, &gMenuColors},
    {CONTROL_PREVIOUS_PAGE, TRIGGER(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 19, 10, WHOLE(19, 10), SIGNATURE(0, gTabColumns),
     0xC29E0C2A, 0x2, &gBarColors},
    {CONTROL_NEXT_PAGE, TRIGGER(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 19, 10, WHOLE(19, 10), SIGNATURE(0, gTabColumns),
     0xC5C5F2AC, 0x2, &gBarColors},
};

/* Letters and digits three texels wide and five high, for a glyph to name a button or key by. */
#define TINY_WIDTH 3
#define TINY_HEIGHT 5
#define TINY_GAP 1
#define TINY_TEXT_MOST 2
typedef struct TinyCharacter {
    char character;
    const char *lines[TINY_HEIGHT];
} TinyCharacter;

static const TinyCharacter gTinyCharacters[] = {
    {'A', {".#.", "#.#", "###", "#.#", "#.#"}}, {'B', {"##.", "#.#", "##.", "#.#", "##."}},
    {'C', {".##", "#..", "#..", "#..", ".##"}}, {'D', {"##.", "#.#", "#.#", "#.#", "##."}},
    {'E', {"###", "#..", "##.", "#..", "###"}}, {'F', {"###", "#..", "##.", "#..", "#.."}},
    {'G', {".##", "#..", "#.#", "#.#", ".##"}}, {'H', {"#.#", "#.#", "###", "#.#", "#.#"}},
    {'I', {"###", ".#.", ".#.", ".#.", "###"}}, {'J', {"..#", "..#", "..#", "#.#", ".#."}},
    {'K', {"#.#", "#.#", "##.", "#.#", "#.#"}}, {'L', {"#..", "#..", "#..", "#..", "###"}},
    {'M', {"#.#", "###", "###", "#.#", "#.#"}}, {'N', {"##.", "#.#", "#.#", "#.#", "#.#"}},
    {'O', {".#.", "#.#", "#.#", "#.#", ".#."}}, {'P', {"##.", "#.#", "##.", "#..", "#.."}},
    {'Q', {".#.", "#.#", "#.#", "##.", ".##"}}, {'R', {"##.", "#.#", "##.", "#.#", "#.#"}},
    {'S', {".##", "#..", ".#.", "..#", "##."}}, {'T', {"###", ".#.", ".#.", ".#.", ".#."}},
    {'U', {"#.#", "#.#", "#.#", "#.#", "###"}}, {'V', {"#.#", "#.#", "#.#", "#.#", ".#."}},
    {'W', {"#.#", "#.#", "###", "###", "#.#"}}, {'X', {"#.#", "#.#", ".#.", "#.#", "#.#"}},
    {'Y', {"#.#", "#.#", ".#.", ".#.", ".#."}}, {'Z', {"###", "..#", ".#.", "#..", "###"}},
    {'0', {"###", "#.#", "#.#", "#.#", "###"}}, {'1', {".#.", "##.", ".#.", ".#.", "###"}},
    {'2', {"##.", "..#", ".#.", "#..", "###"}}, {'3', {"##.", "..#", ".#.", "..#", "##."}},
    {'4', {"#.#", "#.#", "###", "..#", "..#"}}, {'5', {"###", "#..", "##.", "..#", "##."}},
    {'6', {".##", "#..", "###", "#.#", "###"}}, {'7', {"###", "..#", ".#.", ".#.", ".#."}},
    {'8', {"###", "#.#", "###", "#.#", "###"}}, {'9', {"###", "#.#", "###", "..#", "##."}},
};

/* A PlayStation controller's symbols, for a face button other than the one a picture shows. */
#define SHAPE_SIZE 5
static const char *const gPlayStationShapes[FACE_BUTTONS][SHAPE_SIZE] = {
    {"#...#", ".#.#.", "..#..", ".#.#.", "#...#"}, /* cross */
    {".###.", "#...#", "#...#", "#...#", ".###."}, /* circle */
    {"#####", "#...#", "#...#", "#...#", "#####"}, /* square */
    {"..#..", ".#.#.", ".#.#.", "#...#", "#####"}, /* triangle */
};

/* A mouse: its edge, its body, and its left, middle and right buttons, the one bound lit. */
#define MOUSE_WIDTH 7
#define MOUSE_HEIGHT 9
static const char *const gMouse[MOUSE_HEIGHT] = {".eeeee.", "ellmrre", "ellmrre", "eeeeeee", "eddddde",
                                                 "eddddde", "eddddde", "eddddde", ".eeeee."};

/* A face button's letter on an Xbox controller or a Steam Deck, and on a Nintendo one, in PictureColors's order. */
typedef struct FaceButton {
    SDL_GamepadButton button;
    char xbox;
    char nintendo;
} FaceButton;

static const FaceButton gFaceButtons[FACE_BUTTONS] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, 'A', 'B'},
    {SDL_GAMEPAD_BUTTON_EAST, 'B', 'A'},
    {SDL_GAMEPAD_BUTTON_WEST, 'X', 'Y'},
    {SDL_GAMEPAD_BUTTON_NORTH, 'Y', 'X'},
};

/* Where a picture is in video memory, its canvas's top left in texels across and lines down, and as it was. */
typedef struct Place {
    const PictureKind *kind;
    s32 u;
    s32 v;
    Canvas original;
    Canvas shown;
} Place;

static Place gPlaces[PLACES_MOST];
static u32 gPlaceCount;
/* A copy of pixels being loaded, for the glyphs to be drawn on. */
static u16 *gCopy;
static size_t gCopySize;

static const TinyCharacter *ButtonPictures_TinyCharacter(char character) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gTinyCharacters); i++) {
        if (gTinyCharacters[i].character == character) {
            return &gTinyCharacters[i];
        }
    }
    return NULL;
}

/* Tiny letters, centred on the picture's face; nothing for a character there is no tiny letter for. */
static void ButtonPictures_DrawText(Canvas glyph, const PictureKind *kind, const char *text, u8 color) {
    s32 length = strlen(text);
    s32 left = kind->face_u + (kind->face_width - (length * (TINY_WIDTH + TINY_GAP) - TINY_GAP)) / 2;
    s32 top = kind->face_v + (kind->face_height - TINY_HEIGHT) / 2;
    s32 i;
    s32 u;
    s32 v;

    for (i = 0; i < length; i++) {
        const TinyCharacter *tiny = ButtonPictures_TinyCharacter(toupper((unsigned char)text[i]));

        for (v = 0; tiny != NULL && v < TINY_HEIGHT; v++) {
            for (u = 0; u < TINY_WIDTH; u++) {
                if (tiny->lines[v][u] == '#') {
                    glyph[top + v][left + i * (TINY_WIDTH + TINY_GAP) + u] = color;
                }
            }
        }
    }
}

/* The picture's face, its texels as it was, filled with one colour: the disc or box without its symbol. */
static void ButtonPictures_DrawFace(Canvas glyph, const Place *place) {
    const PictureKind *kind = place->kind;
    s32 u;
    s32 v;

    for (v = kind->face_v; v < kind->face_v + kind->face_height; v++) {
        for (u = kind->face_u; u < kind->face_u + kind->face_width; u++) {
            if (place->original[v][u] != 0) {
                glyph[v][u] = kind->colors->face;
            }
        }
    }
}

static void ButtonPictures_DrawShape(Canvas glyph, const Place *place, const char *const *shape) {
    const PictureKind *kind = place->kind;
    s32 left = kind->face_u + (kind->face_width - SHAPE_SIZE) / 2;
    s32 top = kind->face_v + (kind->face_height - SHAPE_SIZE) / 2;
    s32 u;
    s32 v;

    ButtonPictures_DrawFace(glyph, place);
    for (v = 0; v < SHAPE_SIZE; v++) {
        for (u = 0; u < SHAPE_SIZE; u++) {
            if (shape[v][u] == '#') {
                glyph[top + v][left + u] = kind->colors->text;
            }
        }
    }
}

static void ButtonPictures_DrawMouse(Canvas glyph, const PictureKind *kind, s32 button) {
    s32 left = kind->face_u + (kind->face_width - MOUSE_WIDTH) / 2;
    s32 top = kind->face_v + (kind->face_height - MOUSE_HEIGHT) / 2;
    s32 u;
    s32 v;

    for (v = 0; v < MOUSE_HEIGHT; v++) {
        for (u = 0; u < MOUSE_WIDTH; u++) {
            char part = gMouse[v][u];
            s32 lit = (part == 'l' && button == SDL_BUTTON_LEFT) || (part == 'r' && button == SDL_BUTTON_RIGHT) ||
                      (part == 'm' && button == SDL_BUTTON_MIDDLE);

            if (lit) {
                glyph[top + v][left + u] = kind->colors->lit;
            } else if (part == 'e' || part == 'm') {
                glyph[top + v][left + u] = kind->colors->edge;
            } else if (part != '.') {
                glyph[top + v][left + u] = kind->colors->face;
            }
        }
    }
}

/* A keycap over the picture's face, its corners left out, with the text on it. */
static void ButtonPictures_DrawKeycap(Canvas glyph, const PictureKind *kind, const char *text) {
    s32 right = kind->face_u + kind->face_width - 1;
    s32 bottom = kind->face_v + kind->face_height - 1;
    s32 u;
    s32 v;

    for (v = kind->face_v; v <= bottom; v++) {
        for (u = kind->face_u; u <= right; u++) {
            s32 on_side = u == kind->face_u || u == right;
            s32 on_end = v == kind->face_v || v == bottom;

            if (!(on_side && on_end)) {
                glyph[v][u] = on_side || on_end ? kind->colors->edge : kind->colors->face;
            }
        }
    }
    ButtonPictures_DrawText(glyph, kind, text, kind->colors->text);
}

/* What a keycap shows for a name: the name, if it is one character, or the first two of its last word. */
static void ButtonPictures_Abbreviate(const char *name, char text[TINY_TEXT_MOST + 1]) {
    const char *last_word = strrchr(name, ' ');

    last_word = last_word != NULL ? last_word + 1 : name;
    text[0] = last_word[0];
    text[1] = strlen(name) > 1 ? last_word[1] : '\0';
    text[2] = '\0';
}

static s32 ButtonPictures_FaceButton(Binding binding) {
    s32 i;

    for (i = 0; binding.kind == BINDING_GAMEPAD_BUTTON && i < FACE_BUTTONS; i++) {
        if (gFaceButtons[i].button == (SDL_GamepadButton)binding.code) {
            return i;
        }
    }
    return -1;
}

static s32 ButtonPictures_IsPlayStation(ControllerStyle style) {
    return style == CONTROLLER_PS3 || style == CONTROLLER_PS4 || style == CONTROLLER_PS5;
}

/* A face button: on a PlayStation controller its symbol, or its letter on the face. */
static void ButtonPictures_DrawFaceButton(Canvas glyph, const Place *place, s32 face, ControllerStyle style) {
    const PictureColors *colors = place->kind->colors;
    char letter[2] = {gFaceButtons[face].xbox, '\0'};

    if (ButtonPictures_IsPlayStation(style)) {
        ButtonPictures_DrawShape(glyph, place, gPlayStationShapes[face]);
        return;
    }
    ButtonPictures_DrawFace(glyph, place);
    if (style == CONTROLLER_NINTENDO) {
        letter[0] = gFaceButtons[face].nintendo;
    }
    ButtonPictures_DrawText(glyph, place->kind, letter,
                            style == CONTROLLER_XBOX_360 || style == CONTROLLER_XBOX_ONE ? colors->xbox[face]
                                                                                         : colors->text);
}

/* The glyph of what a place's control is bound to now, as the screens it is on name it. */
static void ButtonPictures_MakeGlyph(const Place *place, Canvas glyph) {
    const PictureKind *kind = place->kind;
    Binding binding = Input_MenuControlBinding(kind->control);
    ControllerStyle style = Input_ControllerStyle();
    s32 face = ButtonPictures_FaceButton(binding);
    char name[BINDING_NAME_SIZE];
    char text[TINY_TEXT_MOST + 1];

    memset(glyph, TEXEL_KEPT, sizeof(Canvas));
    if (ButtonPictures_IsPlayStation(style) && binding.kind == kind->playstation.kind &&
        binding.code == kind->playstation.code) {
        memcpy(glyph, place->original, sizeof(Canvas));
        return;
    }
    if (face >= 0) {
        ButtonPictures_DrawFaceButton(glyph, place, face, style);
        return;
    }
    if (binding.kind == BINDING_MOUSE_BUTTON && binding.code <= SDL_BUTTON_RIGHT) {
        ButtonPictures_DrawMouse(glyph, kind, binding.code);
        return;
    }
    if (binding.kind == BINDING_GAMEPAD_BUTTON || binding.kind == BINDING_GAMEPAD_TRIGGER) {
        Controls_StyledBindingName(binding, style, name, sizeof(name));
    } else {
        Controls_BindingName(binding, name, sizeof(name));
    }
    ButtonPictures_Abbreviate(name, text);
    ButtonPictures_DrawKeycap(glyph, kind, text);
}

static u8 ButtonPictures_Texel(const u16 *pixels, s32 width, s32 u, s32 v) {
    return pixels[v * width + u / TEXELS_PER_PIXEL] >> (u % TEXELS_PER_PIXEL * TEXEL_BITS) & TEXEL_MASK;
}

static void ButtonPictures_SetTexel(u16 *pixels, s32 width, s32 u, s32 v, u8 texel) {
    u16 *pixel = &pixels[v * width + u / TEXELS_PER_PIXEL];
    u32 shift = u % TEXELS_PER_PIXEL * TEXEL_BITS;

    *pixel = (*pixel & ~(TEXEL_MASK << shift)) | texel << shift;
}

/* Where a line of a picture's canvas is in its texture, below the canvas's top. */
static s32 ButtonPictures_TextureDv(const PictureKind *kind, s32 canvas_v) {
    u32 i;

    for (i = 0; i < kind->part_count; i++) {
        const PicturePart *part = &kind->parts[i];

        if (canvas_v >= part->canvas_v && canvas_v < part->canvas_v + part->height) {
            return part->texture_dv + canvas_v - part->canvas_v;
        }
    }
    return 0;
}

/* The lines below a picture's top its texture spans. */
static s32 ButtonPictures_TextureHeight(const PictureKind *kind) {
    return ButtonPictures_TextureDv(kind, kind->height - 1) + 1;
}

/*
 * Whether each line of a picture's signature begins and ends with its
 * outline colour, its canvas's top left at a place in pixels `width` wide.
 */
static s32 ButtonPictures_OutlineIsAt(const u16 *pixels, s32 width, s32 u, s32 v, const PictureKind *kind) {
    s32 y;

    for (y = 0; y < kind->signature_height; y++) {
        u32 columns = kind->signature_columns[y];
        s32 first_column = __builtin_ctz(columns);
        s32 last_column = 31 - __builtin_clz(columns);
        s32 texture_v = v + ButtonPictures_TextureDv(kind, kind->signature_v + y);

        if (ButtonPictures_Texel(pixels, width, u + first_column, texture_v) != kind->outline_texel
            || ButtonPictures_Texel(pixels, width, u + last_column, texture_v) != kind->outline_texel) {
            return FALSE;
        }
    }
    return TRUE;
}

/* The checksum of a picture's signature's texels, its canvas's top left at a place in pixels `width` wide. */
static u32 ButtonPictures_SignatureChecksum(const u16 *pixels, s32 width, s32 u, s32 v, const PictureKind *kind) {
    u32 checksum = CHECKSUM_START;
    s32 x;
    s32 y;

    for (y = 0; y < kind->signature_height; y++) {
        s32 texture_v = v + ButtonPictures_TextureDv(kind, kind->signature_v + y);

        for (x = 0; x < kind->width; x++) {
            if ((kind->signature_columns[y] >> x) & 1) {
                checksum = Checksum_Add(checksum, ButtonPictures_Texel(pixels, width, u + x, texture_v));
            }
        }
    }
    return checksum;
}

/*
 * Whether a picture is at a place in pixels `width` wide and `height` high:
 * there is room for all its lines, and its signature is there.
 */
static s32 ButtonPictures_IsAt(const u16 *pixels, s32 width, s32 height, s32 u, s32 v, const PictureKind *kind) {
    if (u + kind->width > width * TEXELS_PER_PIXEL || v + ButtonPictures_TextureHeight(kind) > height) {
        return FALSE;
    }
    return ButtonPictures_OutlineIsAt(pixels, width, u, v, kind)
           && ButtonPictures_SignatureChecksum(pixels, width, u, v, kind) == kind->signature_checksum;
}

/* Reads a picture's canvas from pixels `width` wide, its top left at a place in them. */
static void ButtonPictures_ReadCanvas(const u16 *pixels, s32 width, s32 u, s32 v, const PictureKind *kind,
                                      Canvas canvas) {
    s32 x;
    s32 y;

    memset(canvas, 0, sizeof(Canvas));
    for (y = 0; y < kind->height; y++) {
        for (x = 0; x < kind->width; x++) {
            canvas[y][x] = ButtonPictures_Texel(pixels, width, u + x, v + ButtonPictures_TextureDv(kind, y));
        }
    }
}

/*
 * Draws a glyph's texels into pixels `width` wide holding `line_count`
 * lines from `first_line`, its canvas's top left at (u, v) in the lines'
 * reckoning: those of its lines that fall among them.
 */
static void ButtonPictures_DrawGlyph(u16 *pixels, s32 width, s32 u, s32 v, const PictureKind *kind,
                                     const Canvas glyph, s32 first_line, s32 line_count) {
    s32 x;
    s32 y;

    for (y = 0; y < kind->height; y++) {
        s32 texture_v = v + ButtonPictures_TextureDv(kind, y);

        if (texture_v < first_line || texture_v >= first_line + line_count) {
            continue;
        }
        for (x = 0; x < kind->width; x++) {
            if (glyph[y][x] != TEXEL_KEPT) {
                ButtonPictures_SetTexel(pixels, width, u + x, texture_v - first_line, glyph[y][x]);
            }
        }
    }
}

/* Draws a place's glyph where it is in video memory: each line's pixels, read, changed and written back. */
static void ButtonPictures_DrawInMemory(const Place *place) {
    const PictureKind *kind = place->kind;
    u16 pixels[CANVAS_PIXELS_MOST];
    s32 first = place->u / TEXELS_PER_PIXEL;
    s32 width = (place->u + kind->width - 1) / TEXELS_PER_PIXEL - first + 1;
    s32 y;

    for (y = 0; y < kind->height; y++) {
        s32 line = place->v + ButtonPictures_TextureDv(kind, y);

        Gpu_StoreImage(first, line, width, 1, pixels);
        ButtonPictures_DrawGlyph(pixels, width, place->u - first * TEXELS_PER_PIXEL, place->v, kind, place->shown,
                                 line, 1);
        Gpu_LoadImage(first, line, width, 1, pixels);
    }
}

void ButtonPictures_Update(void) {
    Canvas glyph;
    u32 i;

    for (i = 0; i < gPlaceCount; i++) {
        Place *place = &gPlaces[i];

        ButtonPictures_MakeGlyph(place, glyph);
        if (memcmp(glyph, place->shown, sizeof(Canvas)) != 0) {
            memcpy(place->shown, glyph, sizeof(Canvas));
            ButtonPictures_DrawInMemory(place);
        }
    }
}

/* Forgets the places a load into video memory covers: what was there is gone. */
static void ButtonPictures_ForgetCovered(s32 x, s32 y, s32 width, s32 height) {
    u32 kept = 0;
    u32 i;

    for (i = 0; i < gPlaceCount; i++) {
        const Place *place = &gPlaces[i];
        s32 covered = place->u + place->kind->width > x * TEXELS_PER_PIXEL &&
                      place->u < (x + width) * TEXELS_PER_PIXEL &&
                      place->v + ButtonPictures_TextureHeight(place->kind) > y && place->v < y + height;

        if (!covered) {
            gPlaces[kept++] = *place;
        }
    }
    gPlaceCount = kept;
}

/* Keeps a place, forgetting the one kept longest if there are as many as are kept. */
static Place *ButtonPictures_Keep(void) {
    if (gPlaceCount == PLACES_MOST) {
        memmove(gPlaces, gPlaces + 1, (PLACES_MOST - 1) * sizeof(Place));
        gPlaceCount--;
    }
    return &gPlaces[gPlaceCount++];
}

/* The copy of the pixels being loaded, made the first time a picture is found in them. */
static u16 *ButtonPictures_Copy(const u16 *pixels, s32 width, s32 height) {
    size_t size = (size_t)width * height * sizeof(u16);

    if (size > gCopySize) {
        gCopy = SDL_realloc(gCopy, size);
        if (gCopy == NULL) {
            Port_Fatal("can't copy %d by %d pixels to load", width, height);
        }
        gCopySize = size;
    }
    memcpy(gCopy, pixels, size);
    return gCopy;
}

/*
 * Whether pixels `width` by `height` have room for any picture. Most loads
 * have none, such as the two strips 8 lines high the game loads every
 * frame, and looking at each of their texels for each picture took a few
 * percent of the game's work.
 */
static s32 ButtonPictures_RoomForAny(s32 width, s32 height) {
    u32 i;

    for (i = 0; i < SDL_arraysize(gKinds); i++) {
        if (gKinds[i].width <= width * TEXELS_PER_PIXEL && ButtonPictures_TextureHeight(&gKinds[i]) <= height) {
            return TRUE;
        }
    }
    return FALSE;
}

const u16 *ButtonPictures_Loading(s32 x, s32 y, s32 width, s32 height, const u16 *pixels) {
    u16 *copy = NULL;
    u32 i;
    s32 u;
    s32 v;

    ButtonPictures_ForgetCovered(x, y, width, height);
    if (!ButtonPictures_RoomForAny(width, height)) {
        return pixels;
    }
    for (v = 0; v < height; v++) {
        for (u = 0; u < width * TEXELS_PER_PIXEL; u++) {
            for (i = 0; i < SDL_arraysize(gKinds); i++) {
                Place *place;

                if (!ButtonPictures_IsAt(pixels, width, height, u, v, &gKinds[i])) {
                    continue;
                }
                copy = copy != NULL ? copy : ButtonPictures_Copy(pixels, width, height);
                place = ButtonPictures_Keep();
                place->kind = &gKinds[i];
                place->u = x * TEXELS_PER_PIXEL + u;
                place->v = y + v;
                ButtonPictures_ReadCanvas(pixels, width, u, v, &gKinds[i], place->original);
                ButtonPictures_MakeGlyph(place, place->shown);
                ButtonPictures_DrawGlyph(copy, width, u, v, &gKinds[i], place->shown, 0, height);
            }
        }
    }
    return copy != NULL ? copy : pixels;
}
