/*
 * The launcher is drawn in the menu's font and colours (menu.c), at a whole
 * number of the window's pixels to each of the font's, as large as lets
 * its picture fit: the port's badge and title, the items one to a row with
 * the chosen one highlighted, what the chosen one does below them, and
 * along the bottom what button chooses, and the version.
 *
 * Up and down choose an item, going round, and cross takes it; so does a
 * click on one, and the pointer moving over one chooses it. While an
 * update downloads, nothing can be chosen.
 */
#include "launcher.h"

#include <stdio.h>
#include <stdlib.h>

#include "disc_choice.h"
#include "input.h"
#include "menu.h"
#include "menu_font.h"
#include "pad.h"
#include "platform.h"
#include "port.h"
#include "product.h"
#include "settings.h"
#include "update.h"
#include "window.h"

/* A development build isn't a release: it offers no update, which would put a release in its place. */
#ifdef DEVELOPMENT
#define OFFERS_UPDATES FALSE
#else
#define OFFERS_UPDATES TRUE
#endif

/* The least the picture is, in the font's pixels: the scale is the largest at which a window holds this. */
#define PICTURE_WIDTH 440
#define PICTURE_HEIGHT 270
/* Everything but the bottom line is in a block this wide, in the middle of what is above that line. */
#define BLOCK_WIDTH 300
/* The badge, the port's icon: a bordered square with the game's initial and number, as port/icon has it. */
#define BADGE_SIZE 48
#define BADGE_BORDER 3
#define BADGE_TEXT "L2"
#define BADGE_TEXT_SCALE 2
/* The title, right of the badge, at this many times the font's size, with a line about the port under it. */
#define TITLE_X (BADGE_SIZE + 14)
#define TITLE_SCALE 3
#define SUBTITLE_Y (TITLE_SCALE * MENU_FONT_ROWS - 1)
#define SUBTITLE_TEXT "Unofficial port of Mega Man Legends 2"
/* The items' rows start this far below the block's top, each ITEM_PITCH below the last. */
#define ITEMS_Y (BADGE_SIZE + 16)
#define ITEM_HEIGHT 18
#define ITEM_PITCH 20
/* A row's text starts this far in, and the chosen row has a bar this wide at its left edge. */
#define ITEM_TEXT_X 12
#define ITEM_TEXT_Y ((ITEM_HEIGHT - MENU_FONT_ROWS) / 2)
#define CHOSEN_BAR_WIDTH 3
/* A row's value, such as the disc image's name, ends this far from the row's right edge, and is at most this wide. */
#define VALUE_MARGIN 8
#define VALUE_WIDTH 150
/* What the chosen item does, on lines LINE_HEIGHT apart below the rows. */
#define DESCRIPTION_Y (ITEMS_Y + ITEM_COUNT * ITEM_PITCH + 6)
#define DESCRIPTION_LINES 2
#define LINE_HEIGHT 15
#define BLOCK_HEIGHT (DESCRIPTION_Y + DESCRIPTION_LINES * LINE_HEIGHT)
/* The bottom line's text is this far from the picture's edges. */
#define FOOTER_MARGIN 8
#define FOOTER_HEIGHT (MENU_FONT_ROWS + 2 * FOOTER_MARGIN)
#define VERSION_TEXT "Version " PRODUCT_VERSION
/* The launcher is shown and the controls read this often. */
#define FRAMES_PER_SECOND 60.0
#define TEXT_SIZE 128
#define BYTES_PER_MEGABYTE 1000000.0

/* The items, in the order they are listed. */
typedef enum LauncherItem {
    ITEM_PLAY,
    ITEM_UPDATE,
    ITEM_DISC_IMAGE,
    ITEM_SETTINGS,
    ITEM_FILES,
    ITEM_QUIT,
    ITEM_COUNT
} LauncherItem;

/* The picture's background, from its top row's colour to its bottom row's. */
static const SDL_Color BACKGROUND_TOP_COLOR = {24, 36, 72, 255};
static const SDL_Color BACKGROUND_BOTTOM_COLOR = {6, 9, 20, 255};
/* The menu's colours, so that the two look of a piece. */
static const SDL_Color PANEL_COLOR = {16, 24, 48, 255};
static const SDL_Color BORDER_COLOR = {160, 176, 208, 255};
static const SDL_Color ROW_COLOR = {32, 46, 84, 255};
static const SDL_Color CHOSEN_COLOR = {56, 88, 152, 255};
static const SDL_Color TEXT_COLOR = {255, 255, 255, 255};
static const SDL_Color VALUE_COLOR = {168, 216, 255, 255};
static const SDL_Color DIM_COLOR = {176, 192, 216, 255};
static const SDL_Color GOLD_COLOR = {255, 208, 96, 255};

static s32 gOpen;
static const char *gUserFolder;
static LauncherItem gChosen = ITEM_PLAY;
/* The menu's buttons held at the last reading, to tell when one is first pressed. */
static u16 gHeldButtons;
/* Where the pointer was at the last reading, and whether the mouse's button was held, to tell a move and a click. */
static s32 gPointerX;
static s32 gPointerY;
static s32 gPointerHeld;
static SDL_Surface *gSurface;
static SDL_Renderer *gRenderer;
/* How many of the window's pixels each of the picture's is, and where the block is in the picture, as last drawn. */
static s32 gScale = 1;
static s32 gBlockX;
static s32 gBlockY;

static s32 Launcher_ItemIsListed(LauncherItem item) {
    return item != ITEM_UPDATE || OFFERS_UPDATES;
}

/* The row an item is listed on, counting from 0: its place among the items listed. */
static s32 Launcher_ItemRow(LauncherItem item) {
    s32 row = 0;
    LauncherItem before;

    for (before = 0; before < item; before++) {
        row += Launcher_ItemIsListed(before);
    }
    return row;
}

/* Chooses the item listed `step` after the chosen one, going round. */
static void Launcher_MoveChosen(s32 step) {
    do {
        gChosen = (gChosen + ITEM_COUNT + step) % ITEM_COUNT;
    } while (!Launcher_ItemIsListed(gChosen));
}

/* The buttons held are taken as already seen, so that one held through something else isn't a press here. */
static void Launcher_ForgetPresses(void) {
    InputState input;

    Input_Read(&input);
    gHeldButtons = input.menu_buttons;
    gPointerHeld = Window_ReadPointer(&gPointerX, &gPointerY);
}

/* Opens the folder of the player's files in the system's file manager. */
static void Launcher_OpenFiles(void) {
    SDL_OpenURL(gUserFolder);
}

/* The update item checks again after a check that failed, or with none made, and downloads what a check found. */
static void Launcher_ChooseUpdate(void) {
    switch (Update_State()) {
    case UPDATE_NOT_CHECKED:
    case UPDATE_CHECK_FAILED:
        Update_StartCheck();
        break;
    case UPDATE_AVAILABLE:
    case UPDATE_FAILED:
        Update_StartDownload();
        break;
    case UPDATE_CHECKING:
    case UPDATE_UP_TO_DATE:
    case UPDATE_DOWNLOADING:
        break;
    }
}

static void Launcher_Choose(void) {
    switch (gChosen) {
    case ITEM_PLAY:
        gOpen = FALSE;
        break;
    case ITEM_UPDATE:
        Launcher_ChooseUpdate();
        break;
    case ITEM_DISC_IMAGE:
        DiscChoice_Change();
        break;
    case ITEM_SETTINGS:
        Menu_ShowSettings();
        break;
    case ITEM_FILES:
        Launcher_OpenFiles();
        break;
    case ITEM_QUIT:
        exit(EXIT_SUCCESS);
    case ITEM_COUNT:
        break;
    }
    Launcher_ForgetPresses();
}

/* The item whose row a point of the picture is on, or ITEM_COUNT for none. */
static LauncherItem Launcher_ItemAt(s32 x, s32 y) {
    s32 row_x = x - gBlockX;
    s32 row_y = y - gBlockY - ITEMS_Y;
    LauncherItem item;

    if (row_x < 0 || row_x >= BLOCK_WIDTH || row_y < 0 || row_y % ITEM_PITCH >= ITEM_HEIGHT) {
        return ITEM_COUNT;
    }
    for (item = 0; item < ITEM_COUNT; item++) {
        if (Launcher_ItemIsListed(item) && Launcher_ItemRow(item) == row_y / ITEM_PITCH) {
            return item;
        }
    }
    return ITEM_COUNT;
}

/*
 * The pointer chooses the item it moves onto or clicks. A pointer lying
 * still over one doesn't, so that it leaves the buttons' choice alone.
 * Returns whether the item chosen was clicked.
 */
static s32 Launcher_ReadPointer(void) {
    s32 x;
    s32 y;
    s32 held = Window_ReadPointer(&x, &y);
    s32 moved = x != gPointerX || y != gPointerY;
    s32 clicked = held && !gPointerHeld;
    LauncherItem item = Launcher_ItemAt(x / gScale, y / gScale);

    gPointerX = x;
    gPointerY = y;
    gPointerHeld = held;
    if (item == ITEM_COUNT || !(moved || clicked)) {
        return FALSE;
    }
    gChosen = item;
    return clicked;
}

static void Launcher_HandleInput(void) {
    InputState input;
    u16 pressed;
    s32 clicked = Launcher_ReadPointer();

    Input_Read(&input);
    pressed = input.menu_buttons & ~gHeldButtons;
    gHeldButtons = input.menu_buttons;
    if (Update_State() == UPDATE_DOWNLOADING) {
        return;
    }
    if (pressed & PAD_UP) {
        Launcher_MoveChosen(-1);
    }
    if (pressed & PAD_DOWN) {
        Launcher_MoveChosen(1);
    }
    if (clicked || (pressed & PAD_CROSS)) {
        Launcher_Choose();
    }
}

static void Launcher_WaitUntil(double seconds) {
    double wait = seconds - Platform_Seconds();

    if (wait > 0) {
        SDL_DelayNS(wait * SDL_NS_PER_SECOND);
    }
}

void Launcher_Run(const char *user_folder) {
    double next_frame = Platform_Seconds();

    gUserFolder = user_folder;
    gOpen = TRUE;
    Window_KeepPointer(TRUE);
    Input_SetMenuOpen(TRUE);
    Launcher_ForgetPresses();
    Update_Init();
    if (OFFERS_UPDATES && gSettings.check_for_updates) {
        Update_StartCheck();
    }
    while (gOpen) {
        Window_Present();
        next_frame += 1.0 / FRAMES_PER_SECOND;
        Launcher_WaitUntil(next_frame);
        Update_Poll();
        Launcher_HandleInput();
    }
    Input_SetMenuOpen(FALSE);
    Window_KeepPointer(FALSE);
}

/* Draws on a surface of the given size, making a new one if the last was another size. */
static void Launcher_PrepareSurface(s32 width, s32 height) {
    if (gSurface != NULL && gSurface->w == width && gSurface->h == height) {
        return;
    }
    if (gSurface != NULL) {
        SDL_DestroyRenderer(gRenderer);
        SDL_DestroySurface(gSurface);
    }
    gSurface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    gRenderer = gSurface != NULL ? SDL_CreateSoftwareRenderer(gSurface) : NULL;
    if (gRenderer == NULL) {
        Port_Fatal("can't draw the launcher (%s)", SDL_GetError());
    }
}

static void Launcher_SetColor(SDL_Color color) {
    SDL_SetRenderDrawColor(gRenderer, color.r, color.g, color.b, color.a);
}

/* Fills a rectangle of the block, measured from its top left. */
static void Launcher_Fill(s32 x, s32 y, s32 width, s32 height, SDL_Color color) {
    SDL_FRect rect = {gBlockX + x, gBlockY + y, width, height};

    Launcher_SetColor(color);
    SDL_RenderFillRect(gRenderer, &rect);
}

/* Writes text in the block, from its top left, or as much of it as fits in `width`. */
static void Launcher_TextCut(s32 x, s32 y, const char *text, s32 width, SDL_Color color) {
    Launcher_SetColor(color);
    MenuFont_DrawLength(gRenderer, gBlockX + x, gBlockY + y, text, MenuFont_FittingLength(text, width));
}

static void Launcher_Text(s32 x, s32 y, const char *text, SDL_Color color) {
    Launcher_TextCut(x, y, text, BLOCK_WIDTH - x, color);
}

/*
 * Writes text at `scale` times the font's size. The renderer draws each of
 * the font's pixels as a square that size, from a whole number of them, so
 * the text starts at the multiple of `scale` at or before (x, y) in the
 * picture.
 */
static void Launcher_LargeText(s32 x, s32 y, const char *text, s32 scale, SDL_Color color) {
    Launcher_SetColor(color);
    SDL_SetRenderScale(gRenderer, scale, scale);
    MenuFont_Draw(gRenderer, (gBlockX + x) / scale, (gBlockY + y) / scale, text);
    SDL_SetRenderScale(gRenderer, 1.0f, 1.0f);
}

/* Each row of the picture is a step further from the top's colour to the bottom's. */
static void Launcher_DrawBackground(void) {
    s32 last_row = gSurface->h - 1;
    s32 row;

    for (row = 0; row <= last_row; row++) {
        SDL_Color color = {
            BACKGROUND_TOP_COLOR.r + (BACKGROUND_BOTTOM_COLOR.r - BACKGROUND_TOP_COLOR.r) * row / last_row,
            BACKGROUND_TOP_COLOR.g + (BACKGROUND_BOTTOM_COLOR.g - BACKGROUND_TOP_COLOR.g) * row / last_row,
            BACKGROUND_TOP_COLOR.b + (BACKGROUND_BOTTOM_COLOR.b - BACKGROUND_TOP_COLOR.b) * row / last_row,
            255,
        };
        SDL_FRect line = {0, row, gSurface->w, 1};

        Launcher_SetColor(color);
        SDL_RenderFillRect(gRenderer, &line);
    }
}

static void Launcher_DrawHeader(void) {
    s32 badge_inside = BADGE_SIZE - 2 * BADGE_BORDER;
    s32 badge_text_width = MenuFont_Width(BADGE_TEXT) * BADGE_TEXT_SCALE;
    s32 badge_text_height = MENU_FONT_ROWS * BADGE_TEXT_SCALE;

    Launcher_Fill(0, 0, BADGE_SIZE, BADGE_SIZE, BORDER_COLOR);
    Launcher_Fill(BADGE_BORDER, BADGE_BORDER, badge_inside, badge_inside, PANEL_COLOR);
    Launcher_LargeText((BADGE_SIZE - badge_text_width) / 2, (BADGE_SIZE - badge_text_height) / 2, BADGE_TEXT,
                       BADGE_TEXT_SCALE, GOLD_COLOR);
    Launcher_LargeText(TITLE_X, 0, PRODUCT_TITLE, TITLE_SCALE, TEXT_COLOR);
    Launcher_Text(TITLE_X, SUBTITLE_Y, SUBTITLE_TEXT, DIM_COLOR);
}

/* A path's last part: the file's name, after the host's last separator. */
static const char *Launcher_FileName(const char *path) {
    const char *name = path;

    for (; *path != '\0'; path++) {
        if (*path == '/' || *path == '\\') {
            name = path + 1;
        }
    }
    return name;
}

static void Launcher_UpdateLabel(char *label, u32 size) {
    switch (Update_State()) {
    case UPDATE_NOT_CHECKED:
    case UPDATE_CHECK_FAILED:
        snprintf(label, size, "Check for updates");
        break;
    case UPDATE_CHECKING:
        snprintf(label, size, "Checking for updates...");
        break;
    case UPDATE_UP_TO_DATE:
        snprintf(label, size, "Up to date");
        break;
    case UPDATE_AVAILABLE:
    case UPDATE_FAILED:
        snprintf(label, size, "Update to %s", Update_Version());
        break;
    case UPDATE_DOWNLOADING:
        snprintf(label, size, "Downloading %s: %.1f MB", Update_Version(),
                 Update_DownloadedBytes() / BYTES_PER_MEGABYTE);
        break;
    }
}

static void Launcher_ItemLabel(LauncherItem item, char *label, u32 size) {
    static const char *const labels[ITEM_COUNT] = {
        [ITEM_PLAY] = "Play",
        [ITEM_DISC_IMAGE] = "Disc image",
        [ITEM_SETTINGS] = "Settings",
        [ITEM_FILES] = "Open files folder",
        [ITEM_QUIT] = "Quit",
    };

    if (item == ITEM_UPDATE) {
        Launcher_UpdateLabel(label, size);
    } else {
        snprintf(label, size, "%s", labels[item]);
    }
}

/* The update item is gold while there is a version to get, and dim while choosing it does nothing. */
static SDL_Color Launcher_UpdateColor(void) {
    switch (Update_State()) {
    case UPDATE_AVAILABLE:
    case UPDATE_FAILED:
    case UPDATE_DOWNLOADING:
        return GOLD_COLOR;
    case UPDATE_CHECKING:
    case UPDATE_UP_TO_DATE:
        return DIM_COLOR;
    case UPDATE_NOT_CHECKED:
    case UPDATE_CHECK_FAILED:
        break;
    }
    return TEXT_COLOR;
}

static void Launcher_UpdateDescription(char *text, u32 size) {
    switch (Update_State()) {
    case UPDATE_NOT_CHECKED:
        snprintf(text, size, "Asks github.com whether a newer version of " PRODUCT_TITLE " is out.");
        break;
    case UPDATE_CHECKING:
        snprintf(text, size, "Asking github.com for the latest version.");
        break;
    case UPDATE_CHECK_FAILED:
        snprintf(text, size, "Couldn't reach github.com. Choose this to try again.");
        break;
    case UPDATE_UP_TO_DATE:
        snprintf(text, size, "This is the latest version.");
        break;
    case UPDATE_AVAILABLE:
        snprintf(text, size, "Downloads version %s and starts it. Your saves and settings stay as they are.",
                 Update_Version());
        break;
    case UPDATE_DOWNLOADING:
        snprintf(text, size, PRODUCT_TITLE " starts again once the new version is in place.");
        break;
    case UPDATE_FAILED:
        snprintf(text, size, "%s", Update_Problem());
        break;
    }
}

static void Launcher_ItemDescription(LauncherItem item, char *text, u32 size) {
    static const char *const descriptions[ITEM_COUNT] = {
        [ITEM_PLAY] = "Starts Mega Man Legends 2, asking for its disc image if none is chosen.",
        [ITEM_DISC_IMAGE] = "Chooses the image of the game's disc to play from: the North American release, "
                            "SLUS-01140.",
        [ITEM_SETTINGS] = "Display, graphics, game and controls. In the game, F1 or both sticks pressed in opens "
                          "them.",
        [ITEM_FILES] = "Opens the folder your saves, settings, captures and mods are kept in.",
        [ITEM_QUIT] = "Closes " PRODUCT_TITLE ".",
    };

    if (item == ITEM_UPDATE) {
        Launcher_UpdateDescription(text, size);
    } else {
        snprintf(text, size, "%s", descriptions[item]);
    }
}

/* The disc image's row says which is chosen, by its file's name, at the row's right. */
static void Launcher_DrawDiscImageName(s32 y) {
    const char *name = gSettings.disc_image[0] != '\0' ? Launcher_FileName(gSettings.disc_image) : "None chosen";
    s32 width = MIN(MenuFont_Width(name), VALUE_WIDTH);

    Launcher_TextCut(BLOCK_WIDTH - VALUE_MARGIN - width, y, name, width, VALUE_COLOR);
}

static void Launcher_DrawItem(LauncherItem item) {
    s32 y = ITEMS_Y + Launcher_ItemRow(item) * ITEM_PITCH;
    char label[TEXT_SIZE];

    Launcher_Fill(0, y, BLOCK_WIDTH, ITEM_HEIGHT, item == gChosen ? CHOSEN_COLOR : ROW_COLOR);
    if (item == gChosen) {
        Launcher_Fill(0, y, CHOSEN_BAR_WIDTH, ITEM_HEIGHT, GOLD_COLOR);
    }
    Launcher_ItemLabel(item, label, sizeof(label));
    Launcher_Text(ITEM_TEXT_X, y + ITEM_TEXT_Y, label, item == ITEM_UPDATE ? Launcher_UpdateColor() : TEXT_COLOR);
    if (item == ITEM_DISC_IMAGE) {
        Launcher_DrawDiscImageName(y + ITEM_TEXT_Y);
    }
}

static void Launcher_DrawItems(void) {
    LauncherItem item;

    for (item = 0; item < ITEM_COUNT; item++) {
        if (Launcher_ItemIsListed(item)) {
            Launcher_DrawItem(item);
        }
    }
}

/* What the chosen item does, broken between words over the description's lines. */
static void Launcher_DrawDescription(void) {
    char description[2 * TEXT_SIZE];
    const char *text = description;
    s32 line;

    Launcher_ItemDescription(gChosen, description, sizeof(description));
    for (line = 0; line < DESCRIPTION_LINES && *text != '\0'; line++) {
        u32 length = MenuFont_LineLength(text, BLOCK_WIDTH);

        Launcher_TextCut(0, DESCRIPTION_Y + line * LINE_HEIGHT, text, MenuFont_WidthOf(text, length), DIM_COLOR);
        text += length;
        while (*text == ' ') {
            text++;
        }
    }
}

/* Along the picture's bottom: which key or button chooses, at the left, and the port's version, at the right. */
static void Launcher_DrawFooter(void) {
    s32 y = gSurface->h - FOOTER_MARGIN - MENU_FONT_ROWS;
    char button[BINDING_NAME_SIZE];
    char prompt[TEXT_SIZE];

    Input_MenuButtonName(PAD_CROSS, button, sizeof(button));
    snprintf(prompt, sizeof(prompt), "%s: choose", button);
    Launcher_SetColor(DIM_COLOR);
    MenuFont_Draw(gRenderer, FOOTER_MARGIN, y, prompt);
    MenuFont_Draw(gRenderer, gSurface->w - FOOTER_MARGIN - MenuFont_Width(VERSION_TEXT), y, VERSION_TEXT);
}

/* The surface is as many of its pixels as cover the window, the last of them perhaps in part. */
SDL_Surface *Launcher_Draw(s32 window_width, s32 window_height, s32 *scale) {
    if (!gOpen) {
        return NULL;
    }
    gScale = MAX(1, MIN(window_width / PICTURE_WIDTH, window_height / PICTURE_HEIGHT));
    Launcher_PrepareSurface((window_width + gScale - 1) / gScale, (window_height + gScale - 1) / gScale);
    gBlockX = (gSurface->w - BLOCK_WIDTH) / 2;
    gBlockY = (gSurface->h - FOOTER_HEIGHT - BLOCK_HEIGHT) / 2;

    Launcher_DrawBackground();
    Launcher_DrawHeader();
    Launcher_DrawItems();
    Launcher_DrawDescription();
    Launcher_DrawFooter();
    SDL_FlushRenderer(gRenderer);
    *scale = gScale;
    return gSurface;
}
