/*
 * The settings menu: a panel of tabs, Display, Graphics, Game and
 * Controls, each listing its settings one to a line, with the one chosen
 * highlighted and what it does written below. Up and down choose one;
 * left and right, or cross, change it, and cross on Quit asks where to
 * (quit.h).
 * The menu's tab buttons (input.h), Tab and Shift+Tab or a controller's
 * shoulder buttons, go to the next tab or the one before, going round;
 * circle or the menu button closes the menu. A direction held repeats. A
 * tab with more items than fit scrolls, with an arrow above or below them
 * while there are more that way. The menu moves with its own keys and
 * buttons, which no binding changes, so that no binding can lock the
 * player out of it; Interact's and Confirm's keys choose too, as they do
 * in the game.
 *
 * On the Controls tab, left and right choose a column: a key, another key,
 * or a controller's button. Cross waits for the key or button to bind; the
 * menu's key (input.h) cancels that, and Delete leaves the control
 * unbound. Headings between the controls are passed over.
 *
 * It is drawn in its own pixel font (menu_font.h), at a whole number of
 * the window's pixels to each of the font's so that it stays sharp, as
 * large as lets the panel fit. Each setting's value is written in a column
 * of its own. Other parts of the port show lists on the same panel,
 * without tabs, for the player to pick from (Menu_Pick), as the save
 * screens do (saves.h).
 */
#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "cheats.h"
#include "controls.h"
#include "game_clock.h"
#include "gpu.h"
#include "menu_font.h"
#include "pad.h"
#include "platform.h"
#include "port.h"
#include "product.h"
#include "quit.h"
#include "settings.h"
#include "window.h"

/* The panel's text, in the font's pixels: lines LINE_HEIGHT apart, TEXT_WIDTH wide, inside a margin. */
#define LINE_HEIGHT 15
#define TEXT_WIDTH 400
#define PANEL_MARGIN 8
#define DESCRIPTION_LINES MENU_DESCRIPTION_LINES
/*
 * A tab shows this many of its items at most, scrolling through the rest:
 * few enough that the panel fits at three times the font's size on a
 * 1080p screen, and twice on a Steam Deck's 800 lines.
 */
#define SHOWN_ITEMS_MOST 13
/*
 * A page's lines: the tabs, or Menu_Pick's title; the Controls tab's
 * column headings; a gap; the items shown; a gap; the chosen one's
 * description; a gap; and the line saying what the buttons do. The gaps
 * either side of the items show an arrow while there are more items that
 * way.
 */
#define TABS_LINE 0
#define HEADINGS_LINE 1
#define FIRST_ITEM_LINE 3
#define PANEL_LINES(shown_count) (FIRST_ITEM_LINE + (shown_count) + DESCRIPTION_LINES + 3)
#define PANEL_WIDTH (TEXT_WIDTH + 2 * PANEL_MARGIN)
#define PANEL_HEIGHT(shown_count) (PANEL_LINES(shown_count) * LINE_HEIGHT + 2 * PANEL_MARGIN)
/* A highlight starts this far above its line's text, and reaches the next line. */
#define HIGHLIGHT_ABOVE 1
/* The arrows are triangles this many pixels tall, each row a pixel wider each side than the one before. */
#define ARROW_HEIGHT 4
/* A tab's name, in a box this much wider each side, with a gap between boxes. */
#define TAB_PADDING 6
#define TAB_GAP 4
/*
 * A setting's value, written from VALUE_X; while it is chosen, between
 * arrows VALUE_ARROW_GAP from it.
 */
#define VALUE_X 200
#define VALUE_ARROW_GAP 4
#define VALUE_SIZE 32
/*
 * Where the Controls tab writes a control's bindings, each name cut short
 * to fit BINDING_TEXT_WIDTH, in a cell CELL_PADDING wider each side, under
 * its column's heading.
 */
static const s32 gBindingColumnX[COLUMN_COUNT] = {112, 208, 304};
static const char *const gBindingColumnHeadings[COLUMN_COUNT] = {"Key", "Alt key", "Controller"};
#define BINDING_TEXT_WIDTH 88
#define CELL_PADDING 2
/* While the game is paused, the menu is shown and the controls read this often. */
#define FRAMES_PER_SECOND 60.0
/* A direction held repeats after this many frames, a third of a second, then every this many, 15 times a second. */
#define REPEAT_DELAY_FRAMES 20
#define REPEAT_INTERVAL_FRAMES 4
#define DIRECTION_BUTTONS (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)
#define TAB_BUTTONS (PAD_L1 | PAD_R1)
#define UNBIND_KEY SDL_SCANCODE_DELETE
#define LISTENING_TEXT_SIZE 96
/* The line saying what the buttons do, and the gap between each button's. */
#define PROMPTS_SIZE 128
#define PROMPT_GAP "   "
#define VERSION_TEXT "Version " PRODUCT_VERSION

typedef enum MenuItemKind {
    MENU_ITEM_YES_NO,
    MENU_ITEM_RESOLUTION_SCALE,
    MENU_ITEM_MSAA,
    MENU_ITEM_FPS_CAP,
    MENU_ITEM_CRYSTALS_LAST,
    MENU_ITEM_REFILLS_LAST,
    MENU_ITEM_DRAW_DISTANCE,
    MENU_ITEM_QUIT,
    MENU_ITEM_BINDING,
    MENU_ITEM_CONTROL_SCHEME,
    MENU_ITEM_MOUSE_SENSITIVITY,
    MENU_ITEM_STICK_TURN_SPEED,
    MENU_ITEM_RESET_CONTROLS,
    MENU_ITEM_MAX_MONEY,
#ifdef DEVELOPMENT
    MENU_ITEM_WARP_STAGE,
    MENU_ITEM_WARP_ROOM,
    MENU_ITEM_WARP,
#endif
    MENU_ITEM_HEADING,
    MENU_ITEM_CHOICE, /* one of Menu_Pick's */
} MenuItemKind;

typedef struct MenuItem {
    const char *label;       /* a binding item's is its control's */
    const char *description; /* and so is its description */
    MenuItemKind kind;
    s32 *yes_no;       /* the setting, for MENU_ITEM_YES_NO */
    Control control;   /* for MENU_ITEM_BINDING */
    const char *value; /* a choice's, for MENU_ITEM_CHOICE, or NULL */
} MenuItem;

typedef struct MenuPage {
    const char *title;
    const MenuItem *items;
    s32 item_count;
    const MenuPrompts *prompts;
} MenuPage;

#define ITEM(label, description, kind) {label, description, kind, NULL, CONTROL_COUNT, NULL}
#define YES_NO_ITEM(label, description, setting) \
    {label, description, MENU_ITEM_YES_NO, setting, CONTROL_COUNT, NULL}
#define BINDING_ITEM(control) {NULL, NULL, MENU_ITEM_BINDING, NULL, control, NULL}
#define HEADING_ITEM(label) {label, NULL, MENU_ITEM_HEADING, NULL, CONTROL_COUNT, NULL}

static const MenuItem gDisplayItems[] = {
    YES_NO_ITEM("Fullscreen", "Fills the whole screen, rather than a window.", &gSettings.fullscreen),
    YES_NO_ITEM("Widescreen", "Fills a screen or window wider than a TV's 4:3, showing more of each scene.",
                &gSettings.widescreen),
    ITEM("Resolution", "How many times the PS1's resolution to draw at. Auto draws enough for the window.",
         MENU_ITEM_RESOLUTION_SCALE),
    ITEM("Anti-aliasing", "How many samples to keep of each pixel, which smooths the edges of polygons.",
         MENU_ITEM_MSAA),
    YES_NO_ITEM("Supersampling",
                "Works out each of anti-aliasing's samples on its own, smoothing textures too, for that many times "
                "the work.",
                &gSettings.supersampling),
    ITEM("FPS cap",
         "The most pictures to show a second. Above 30, frames are drawn between the game's own, so that "
         "everything moves smoothly, a frame late. Unlimited turns vsync off.",
         MENU_ITEM_FPS_CAP),
    YES_NO_ITEM("Show FPS",
                "Shows how many pictures the window shows a second, in its top left corner, and how many times a "
                "second the display refreshes.",
                &gSettings.show_fps),
};

static const char *const gFpsCapLabels[FPS_CAP_COUNT] = {"30", "60", "144", "165", "Match display", "Unlimited"};

static const MenuItem gGraphicsItems[] = {
    YES_NO_ITEM("Remove dithering",
                "Keeps colours at 8 bits a channel, without the PS1's fine pattern of dots that stands in for the "
                "shades its 5 bits can't show.",
                &gSettings.true_color),
    YES_NO_ITEM("Precise geometry",
                "Draws polygons where the GTE really put them, without wobbling, with their textures in perspective "
                "and whatever is nearer always in front.",
                &gSettings.precise_geometry),
    YES_NO_ITEM("Texture filtering",
                "Smooths the textures of 3D polygons up close, rather than showing the PS1's sharp texels.",
                &gSettings.bilinear_filtering),
    YES_NO_ITEM("Full-detail models",
                "Draws everything at its finest model however far away, rather than the coarser ones the game swaps "
                "in.",
                &gSettings.full_detail_models),
    ITEM("Draw distance",
         "How far off the ground and everything on it are drawn, short of the ruins' fog: as far as each area "
         "says, as far as the game draws anywhere, twice that, or as far as the PS1's depth reaches, the whole of "
         "most areas.",
         MENU_ITEM_DRAW_DISTANCE),
    YES_NO_ITEM("Distance haze",
                "Fades what is far off above ground paler, as the game does. Off keeps its colours, drawn as far off "
                "as the game draws anywhere. The ruins' darkness stays.",
                &gSettings.haze),
    YES_NO_ITEM("Drop shadows",
                "Gives the crystals and refills enemies leave a round shadow, as Mega Man and the enemies have. The "
                "game has none under them.",
                &gSettings.drop_shadows),
    YES_NO_ITEM("Hidden shadows",
                "A shadow is hidden by a wall or block in front of it and by the feet standing on it, rather than "
                "drawn over them whenever the game's order has it later. Needs precise geometry.",
                &gSettings.hidden_shadows),
    YES_NO_ITEM("Silhouette behind terrain",
                "The ground between Mega Man and the camera stays solid, and what it hides of him shows over it as "
                "a tinted shape, rather than whole pieces of it turning see-through. Needs precise geometry.",
                &gSettings.terrain_silhouette),
};

static const MenuItem gGameItems[] = {
    YES_NO_ITEM("Fast loading",
                "Loads as fast as the game takes its files in, not at the PS1's disc speed, and fades out faster "
                "between areas. Voices keep their pace.",
                &gSettings.fast_loading),
    YES_NO_ITEM("Skip opening",
                "Goes from the logos the game starts with straight to the title, without the opening. The opening "
                "New Game plays still plays.",
                &gSettings.skip_opening),
    YES_NO_ITEM("Camera collision",
                "The camera stops at walls, nearer Mega Man. The original game lets it go through them and look in "
                "from outside the room, where nothing is drawn.",
                &gSettings.camera_collision),
    ITEM("Crystals last",
         "How long the refractor crystals enemies leave lie there before they vanish. Past Normal, up to 640 can "
         "lie about at once, taking none of the room the game's other objects share.",
         MENU_ITEM_CRYSTALS_LAST),
    ITEM("Refills last",
         "How long the life and energy refills enemies leave lie there before they vanish. Longer makes the game "
         "easier. Past Normal, they share the crystals' room.",
         MENU_ITEM_REFILLS_LAST),
    YES_NO_ITEM("Crosshair",
                "While Mega Man fires, a dot shows where his shots go, unless he is locked on, as the reticle shows "
                "that.",
                &gSettings.crosshair),
    YES_NO_ITEM("Check for updates",
                "Asks github.com for the latest version each time Mother Lode starts, for its first screen to "
                "offer.",
                &gSettings.check_for_updates),
    ITEM("Quit", "Goes back to the title screen or ends the game, asking first. What was done since the game "
                 "was last saved is lost.",
         MENU_ITEM_QUIT),
};

static const char *const gDropsLastLabels[DROPS_LAST_COUNT] = {"Normal", "Twice as long", "Three times as long",
                                                                     "Until you leave"};

static const char *const gDrawDistanceLabels[DRAW_DISTANCE_COUNT] = {"Original", "Far", "Very far", "Maximum"};

static const MenuItem gControlsItems[] = {
    ITEM("Control scheme", "The keyboard's bindings, for playing with the mouse or without. A change puts them back as "
         "the scheme has them, and Use mouse.", MENU_ITEM_CONTROL_SCHEME),
    YES_NO_ITEM("Use mouse", "A click in the window gives the game the mouse, to turn with. The game lets go of it in "
                "menus and when a controller is used.", &gSettings.use_mouse),
    ITEM("Mouse sensitivity", "How fast moving the mouse turns.", MENU_ITEM_MOUSE_SENSITIVITY),
    ITEM("Stick turn speed", "How fast a controller's right stick turns Mega Man, against the game's own speed.",
         MENU_ITEM_STICK_TURN_SPEED),
    YES_NO_ITEM("Jump and move dodges", "Jumping while moving sideways hops sideways, the game's own dodge. Off, "
                "only Dodge left, Dodge right and Strafe do. The mouse never does.", &gSettings.jump_and_move_dodge),
    ITEM("Reset controls", "Puts every binding back as the control scheme and a controller first have them, and "
         "the mouse's, the stick's and the dodge's settings.",
         MENU_ITEM_RESET_CONTROLS),
    HEADING_ITEM("Everywhere"),
    BINDING_ITEM(CONTROL_MENU),
    BINDING_ITEM(CONTROL_PAUSE),
    HEADING_ITEM("Field: Mega Man"),
    BINDING_ITEM(CONTROL_MOVE_FORWARD),
    BINDING_ITEM(CONTROL_MOVE_BACK),
    BINDING_ITEM(CONTROL_MOVE_LEFT),
    BINDING_ITEM(CONTROL_MOVE_RIGHT),
    BINDING_ITEM(CONTROL_WALK),
    BINDING_ITEM(CONTROL_LOOK_UP),
    BINDING_ITEM(CONTROL_LOOK_DOWN),
    BINDING_ITEM(CONTROL_TURN_LEFT),
    BINDING_ITEM(CONTROL_TURN_RIGHT),
    BINDING_ITEM(CONTROL_STRAFE_LEFT),
    BINDING_ITEM(CONTROL_STRAFE_RIGHT),
    BINDING_ITEM(CONTROL_DODGE_LEFT),
    BINDING_ITEM(CONTROL_DODGE_RIGHT),
    BINDING_ITEM(CONTROL_INTERACT),
    BINDING_ITEM(CONTROL_SKATE),
    BINDING_ITEM(CONTROL_JUMP),
    BINDING_ITEM(CONTROL_BUSTER),
    BINDING_ITEM(CONTROL_SPECIAL_WEAPON),
    BINDING_ITEM(CONTROL_LOCK_ON),
    BINDING_ITEM(CONTROL_STAND_STILL),
    HEADING_ITEM("Menus, dialogue and the rest"),
    BINDING_ITEM(CONTROL_CONFIRM),
    BINDING_ITEM(CONTROL_CANCEL),
    BINDING_ITEM(CONTROL_CIRCLE),
    BINDING_ITEM(CONTROL_SQUARE),
    BINDING_ITEM(CONTROL_L1),
    BINDING_ITEM(CONTROL_R1),
    BINDING_ITEM(CONTROL_PREVIOUS_PAGE),
    BINDING_ITEM(CONTROL_NEXT_PAGE),
    BINDING_ITEM(CONTROL_MENU_UP),
    BINDING_ITEM(CONTROL_MENU_DOWN),
    BINDING_ITEM(CONTROL_MENU_LEFT),
    BINDING_ITEM(CONTROL_MENU_RIGHT),
};

static const MenuItem gCheatsItems[] = {
    YES_NO_ITEM("Infinite life", "Mega Man's life stays full. Cheats are off again each time Mother Lode starts.",
                &gCheats.infinite_life),
    YES_NO_ITEM("Infinite energy", "The special weapon's energy stays full.", &gCheats.infinite_energy),
    YES_NO_ITEM("Infinite zenny", "Zenny stay at the most the game counts, whatever is spent.",
                &gCheats.infinite_money),
    ITEM("Max zenny", "Gives the most zenny the game counts, once.", MENU_ITEM_MAX_MONEY),
#ifdef DEVELOPMENT
    HEADING_ITEM("Development: warp"),
    ITEM("Stage", "The stage to warp to. A warp skips the story on the way and can break a save.",
         MENU_ITEM_WARP_STAGE),
    ITEM("Room", "The room of the stage. One with no floor at its middle stops the game.", MENU_ITEM_WARP_ROOM),
    ITEM("Warp", "Goes to the stage and room, as through a door, and closes the menu.", MENU_ITEM_WARP),
#endif
};

static const MenuPrompts gSettingsPrompts = {"change", NULL, "close"};
static const MenuPrompts gControlsPrompts = {"column", "bind", "close"};

/* The tabs, in the order the tab buttons go through them. */
typedef enum MenuTab {
    TAB_DISPLAY,
    TAB_GRAPHICS,
    TAB_GAME,
    TAB_CONTROLS,
    TAB_CHEATS,
    TAB_COUNT
} MenuTab;

static const MenuPage gTabs[TAB_COUNT] = {
    [TAB_DISPLAY] = {"Display", gDisplayItems, SDL_arraysize(gDisplayItems), &gSettingsPrompts},
    [TAB_GRAPHICS] = {"Graphics", gGraphicsItems, SDL_arraysize(gGraphicsItems), &gSettingsPrompts},
    [TAB_GAME] = {"Game", gGameItems, SDL_arraysize(gGameItems), &gSettingsPrompts},
    [TAB_CONTROLS] = {"Controls", gControlsItems, SDL_arraysize(gControlsItems), &gControlsPrompts},
    [TAB_CHEATS] = {"Cheats", gCheatsItems, SDL_arraysize(gCheatsItems), &gSettingsPrompts},
};

/* The whole window is darkened behind the panel, so that the menu stands out from the game. */
static const SDL_Color SHADE_COLOR = {0, 0, 0, 128};
static const SDL_Color PANEL_COLOR = {16, 24, 48, 232};
static const SDL_Color BORDER_COLOR = {160, 176, 208, 255};
static const SDL_Color CHOSEN_COLOR = {56, 88, 152, 255};
static const SDL_Color TEXT_COLOR = {255, 255, 255, 255};
static const SDL_Color VALUE_COLOR = {168, 216, 255, 255};
static const SDL_Color DESCRIPTION_COLOR = {176, 192, 216, 255};
static const SDL_Color HEADING_COLOR = {255, 208, 96, 255};
/*
 * The tabs' boxes and the Controls tab's cells, and the tab shown and the
 * chosen binding's cell, which its column's heading matches, with dark
 * text: the cell in the headings' colour while waiting for a key or button
 * to bind.
 */
static const SDL_Color CELL_COLOR = {32, 46, 84, 255};
static const SDL_Color CHOSEN_CELL_COLOR = {224, 232, 248, 255};
static const SDL_Color CHOSEN_CELL_TEXT_COLOR = {16, 24, 48, 255};

static s32 gOpen;
static const MenuPage *gPage = &gTabs[TAB_DISPLAY];
/* The tab shown, while the menu shows its tabs rather than one of Menu_Pick's lists. */
static MenuTab gTab;
static s32 gShowingTabs = TRUE;
static s32 gChosen;
/* The choice of Menu_Pick's list cross picked, or MENU_CANCELLED. */
static s32 gPicked;
/* Quit closed the menu, which asks where to before it ends the game. */
static s32 gQuitPicked;
/* The first of the page's items shown. */
static s32 gFirstShown;
static BindingColumn gColumn;
/* Waiting for the key or button to bind to the chosen control. */
static s32 gListening;
/* The last controls read, to tell when a button is first pressed. */
static u16 gHeldButtons;
static s32 gMenuButtonHeld;
/* The directions held, and for how many of the menu's frames, to repeat them. */
static u16 gHeldDirections;
static s32 gDirectionFrames;
/* Buttons held in each reading of the controls as the menu closed, which the game doesn't get until let go of. */
static u16 gFieldButtonsKept;
static u16 gMenusButtonsKept;
static SDL_Surface *gSurface;
static SDL_Renderer *gRenderer;
/* Where the panel is on gSurface. */
static s32 gPanelX;
static s32 gPanelY;

static void Menu_Close(const InputState *input) {
    gOpen = FALSE;
    gFieldButtonsKept = input->field.buttons;
    gMenusButtonsKept = input->menus.buttons;
}

static s32 Menu_IsHeading(s32 index) {
    return gPage->items[index].kind == MENU_ITEM_HEADING;
}

/* Scrolls the page only as far as shows the chosen item, and the heading just above it. */
static void Menu_ScrollToChosen(void) {
    s32 top = gChosen > 0 && Menu_IsHeading(gChosen - 1) ? gChosen - 1 : gChosen;

    if (top < gFirstShown) {
        gFirstShown = top;
    }
    if (gChosen >= gFirstShown + SHOWN_ITEMS_MOST) {
        gFirstShown = gChosen - SHOWN_ITEMS_MOST + 1;
    }
}

/* Chooses the item `step` away, going round from the last to the first, past headings. */
static void Menu_MoveChosen(s32 step) {
    do {
        gChosen = (gChosen + gPage->item_count + step) % gPage->item_count;
    } while (Menu_IsHeading(gChosen));
    Menu_ScrollToChosen();
}

static void Menu_ShowPage(const MenuPage *page) {
    gPage = page;
    gChosen = 0;
    gFirstShown = 0;
}

static void Menu_ShowTab(MenuTab tab) {
    gTab = tab;
    gShowingTabs = TRUE;
    Menu_ShowPage(&gTabs[tab]);
}

static s32 Menu_ShownCount(void) {
    return MIN(gPage->item_count, SHOWN_ITEMS_MOST);
}

/* The lines the items take: on the tabs, as many as the most shown, so that the panel is one size on every tab. */
static s32 Menu_ItemLines(void) {
    return gShowingTabs ? SHOWN_ITEMS_MOST : Menu_ShownCount();
}

static void Menu_Change(const MenuItem *item, s32 step) {
    switch (item->kind) {
    case MENU_ITEM_YES_NO:
        Settings_Toggle(item->yes_no);
        break;
    case MENU_ITEM_RESOLUTION_SCALE:
        Settings_StepResolutionScale(step);
        break;
    case MENU_ITEM_MSAA:
        Settings_StepMsaa(step);
        break;
    case MENU_ITEM_FPS_CAP:
        Settings_StepFpsCap(step);
        break;
    case MENU_ITEM_CRYSTALS_LAST:
        Settings_StepCrystalsLast(step);
        break;
    case MENU_ITEM_REFILLS_LAST:
        Settings_StepRefillsLast(step);
        break;
    case MENU_ITEM_DRAW_DISTANCE:
        Settings_StepDrawDistance(step);
        break;
    case MENU_ITEM_BINDING:
        gColumn = (gColumn + COLUMN_COUNT + step) % COLUMN_COUNT;
        break;
    case MENU_ITEM_CONTROL_SCHEME:
        Settings_StepControlScheme(step);
        break;
    case MENU_ITEM_MOUSE_SENSITIVITY:
        Settings_StepMouseSensitivity(step);
        break;
    case MENU_ITEM_STICK_TURN_SPEED:
        Settings_StepStickTurnSpeed(step);
        break;
#ifdef DEVELOPMENT
    case MENU_ITEM_WARP_STAGE:
        Cheats_StepWarpStage(step);
        break;
    case MENU_ITEM_WARP_ROOM:
        Cheats_StepWarpRoom(step);
        break;
    case MENU_ITEM_WARP:
#endif
    case MENU_ITEM_QUIT:
    case MENU_ITEM_RESET_CONTROLS:
    case MENU_ITEM_MAX_MONEY:
    case MENU_ITEM_HEADING:
    case MENU_ITEM_CHOICE:
        break;
    }
}

/* Cross changes a setting as right does, binds a control, on Quit closes the menu to ask, or picks a choice. */
static void Menu_Choose(const MenuItem *item, const InputState *input) {
    switch (item->kind) {
    case MENU_ITEM_CHOICE:
        gPicked = gChosen;
        Menu_Close(input);
        break;
    case MENU_ITEM_QUIT:
        gQuitPicked = TRUE;
        Menu_Close(input);
        break;
    case MENU_ITEM_BINDING:
        gListening = TRUE;
        Input_StartListening();
        break;
    case MENU_ITEM_RESET_CONTROLS:
        Settings_ResetControls();
        break;
    case MENU_ITEM_MAX_MONEY:
        Cheats_MaxMoney();
        break;
#ifdef DEVELOPMENT
    case MENU_ITEM_WARP:
        Cheats_Warp();
        Menu_Close(input);
        break;
#endif
    default:
        Menu_Change(item, 1);
        break;
    }
}

/*
 * While waiting for a binding: binds the first key or button pressed that
 * belongs in the column chosen, a key or mouse button for the keyboard's
 * two and a controller's button or trigger for a controller's.
 */
static void Menu_Listen(void) {
    Control control = gPage->items[gChosen].control;
    Binding binding;
    s32 keyboard_binding;

    if (!Input_NextPressed(&binding)) {
        return;
    }
    if (binding.kind == BINDING_KEY && binding.code == MENU_KEY) {
        gListening = FALSE;
        return;
    }
    if (binding.kind == BINDING_KEY && binding.code == CAPTURE_KEY) {
        return;
    }
    if (binding.kind == BINDING_KEY && binding.code == UNBIND_KEY) {
        binding.kind = BINDING_NONE;
        Settings_Bind(control, gColumn, binding);
        gListening = FALSE;
        return;
    }
    keyboard_binding = binding.kind == BINDING_KEY || binding.kind == BINDING_MOUSE_BUTTON ||
                       binding.kind == BINDING_MOUSE_WHEEL;
    if (keyboard_binding == (gColumn != COLUMN_CONTROLLER)) {
        Settings_Bind(control, gColumn, binding);
        gListening = FALSE;
    }
}

/* The directions held long enough to repeat this frame. */
static u16 Menu_RepeatedDirections(u16 held) {
    u16 directions = held & DIRECTION_BUTTONS;

    if (directions != gHeldDirections) {
        gHeldDirections = directions;
        gDirectionFrames = 0;
        return 0;
    }
    gDirectionFrames++;
    if (gDirectionFrames >= REPEAT_DELAY_FRAMES && (gDirectionFrames - REPEAT_DELAY_FRAMES) % REPEAT_INTERVAL_FRAMES == 0) {
        return directions;
    }
    return 0;
}

/* The tab buttons go to the next tab, or the one before, going round. */
static void Menu_ChangeTab(u16 pressed) {
    if (!gShowingTabs) {
        return;
    }
    if (pressed & PAD_R1) {
        Menu_ShowTab((gTab + 1) % TAB_COUNT);
    }
    if (pressed & PAD_L1) {
        Menu_ShowTab((gTab + TAB_COUNT - 1) % TAB_COUNT);
    }
}

static void Menu_HandleInput(const InputState *input) {
    u16 pressed = (input->menu_buttons & ~gHeldButtons) | Menu_RepeatedDirections(input->menu_buttons);
    s32 menu_button_pressed = input->menu && !gMenuButtonHeld;
    const MenuItem *chosen;

    gHeldButtons = input->menu_buttons;
    gMenuButtonHeld = input->menu;
    if (gListening) {
        Menu_Listen();
        return;
    }
    if (pressed & TAB_BUTTONS) {
        Menu_ChangeTab(pressed);
        return;
    }
    if (pressed & PAD_UP) {
        Menu_MoveChosen(-1);
    }
    if (pressed & PAD_DOWN) {
        Menu_MoveChosen(1);
    }
    chosen = &gPage->items[gChosen];
    if (pressed & PAD_LEFT) {
        Menu_Change(chosen, -1);
    }
    if (pressed & PAD_RIGHT) {
        Menu_Change(chosen, 1);
    }
    if (pressed & PAD_CROSS) {
        Menu_Choose(chosen, input);
    }
    if ((pressed & PAD_CIRCLE) || menu_button_pressed) {
        Menu_Close(input);
    }
}

static void Menu_WaitUntil(double seconds) {
    double wait = seconds - Platform_Seconds();

    if (wait > 0) {
        SDL_DelayNS(wait * SDL_NS_PER_SECOND);
    }
}

/*
 * Shows the menu over the game's last picture, with the game paused, until
 * the menu is closed. The buttons held as it opens are taken as already
 * seen, so that the press that opened it, as the launcher's cross does
 * (launcher.h), isn't a press in it as well.
 */
static void Menu_Run(void) {
    InputState input;
    double next_frame = Platform_Seconds();

    GameClock_Pause();
    Input_SetMenuOpen(TRUE);
    Input_Read(&input);
    gHeldButtons = input.menu_buttons;
    gMenuButtonHeld = input.menu;
    gOpen = TRUE;
    while (gOpen) {
        Window_Present();
        next_frame += 1.0 / FRAMES_PER_SECOND;
        Menu_WaitUntil(next_frame);
        Input_Read(&input);
        Menu_HandleInput(&input);
    }
    Input_SetMenuOpen(FALSE);
    GameClock_Resume();
}

/*
 * Runs the menu on a tab until it is closed. Closed by Quit, it asks where
 * to, and opens again where it was if the player stays.
 */
static void Menu_RunTabs(MenuTab tab) {
    s32 chosen;

    Menu_ShowTab(tab);
    while (TRUE) {
        gQuitPicked = FALSE;
        Menu_Run();
        if (!gQuitPicked) {
            return;
        }
        tab = gTab;
        chosen = gChosen;
        if (Quit_Ask("Goes back to the settings.")) {
            return;
        }
        Menu_ShowTab(tab);
        gChosen = chosen;
        Menu_ScrollToChosen();
    }
}

void Menu_ShowSettings(void) {
    Menu_RunTabs(TAB_DISPLAY);
}

void Menu_ShowControls(void) {
    Menu_RunTabs(TAB_CONTROLS);
}

void Menu_Update(InputState *input) {
    s32 menu_button_pressed = input->menu && !gMenuButtonHeld;

    gHeldButtons = input->menu_buttons;
    gMenuButtonHeld = input->menu;
    if (menu_button_pressed) {
        Menu_ShowSettings();
        Input_Read(input);
    }
    gFieldButtonsKept &= input->field.buttons;
    input->field.buttons &= ~gFieldButtonsKept;
    gMenusButtonsKept &= input->menus.buttons;
    input->menus.buttons &= ~gMenusButtonsKept;
}

s32 Menu_Pick(const char *title, const MenuPrompts *prompts, const MenuChoice *choices, s32 count, s32 first) {
    MenuItem *items = SDL_calloc(count, sizeof(MenuItem));
    MenuPage page = {title, items, count, prompts};
    s32 i;

    if (items == NULL) {
        Port_Fatal("can't make a list of %d choices", count);
    }
    for (i = 0; i < count; i++) {
        items[i].label = choices[i].label;
        items[i].description = choices[i].description;
        items[i].kind = MENU_ITEM_CHOICE;
        items[i].value = choices[i].value;
    }
    gShowingTabs = FALSE;
    Menu_ShowPage(&page);
    gChosen = first;
    Menu_ScrollToChosen();
    gPicked = MENU_CANCELLED;
    Menu_Run();
    /* The page goes with the list. */
    Menu_ShowTab(TAB_DISPLAY);
    SDL_free(items);
    return gPicked;
}

/* Draws on a surface of the given size, making a new one if the last was another size. */
static void Menu_PrepareSurface(s32 width, s32 height) {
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
        Port_Fatal("can't draw the settings menu (%s)", SDL_GetError());
    }
}

static void Menu_SetColor(SDL_Color color) {
    SDL_SetRenderDrawColor(gRenderer, color.r, color.g, color.b, color.a);
}

/* Fills a rectangle of the panel, measured from its top left, with the colour as it is, not blended. */
static void Menu_Fill(s32 x, s32 y, s32 width, s32 height, SDL_Color color) {
    SDL_FRect rect = {gPanelX + x, gPanelY + y, width, height};

    Menu_SetColor(color);
    SDL_SetRenderDrawBlendMode(gRenderer, SDL_BLENDMODE_NONE);
    SDL_RenderFillRect(gRenderer, &rect);
}

/* Highlights `width` of a line's text from `x`, `padding` wider each side. */
static void Menu_Highlight(s32 x, s32 line, s32 width, s32 padding, SDL_Color color) {
    Menu_Fill(PANEL_MARGIN + x - padding, PANEL_MARGIN + line * LINE_HEIGHT - HIGHLIGHT_ABOVE, width + 2 * padding,
              LINE_HEIGHT, color);
}

/* Fills a binding column's cell on a line. */
static void Menu_FillCell(BindingColumn column, s32 line, SDL_Color color) {
    Menu_Highlight(gBindingColumnX[column], line, BINDING_TEXT_WIDTH, CELL_PADDING, color);
}

/* The colour of the chosen binding's cell, and of its column's heading. */
static SDL_Color Menu_ChosenCellColor(void) {
    return gListening ? HEADING_COLOR : CHOSEN_CELL_COLOR;
}

/* Writes text on a line, from `x` of the font's pixels in from the panel's margin. */
static void Menu_Text(s32 x, s32 line, const char *text, SDL_Color color) {
    Menu_SetColor(color);
    MenuFont_Draw(gRenderer, gPanelX + PANEL_MARGIN + x, gPanelY + PANEL_MARGIN + line * LINE_HEIGHT, text);
}

/* Writes as much of text as fits in `width` on a line, from `x`. */
static void Menu_TextCut(s32 x, s32 line, const char *text, s32 width, SDL_Color color) {
    Menu_SetColor(color);
    MenuFont_DrawLength(gRenderer, gPanelX + PANEL_MARGIN + x, gPanelY + PANEL_MARGIN + line * LINE_HEIGHT, text,
                        MenuFont_FittingLength(text, width));
}

/* Writes text on the panel's lines from `line`, at most `line_count` of them, breaking it between words. */
static void Menu_WrappedText(const char *text, s32 line, s32 line_count, SDL_Color color) {
    for (; *text != '\0' && line_count > 0; line++, line_count--) {
        u32 length = MenuFont_LineLength(text, TEXT_WIDTH);

        Menu_TextCut(0, line, text, MenuFont_WidthOf(text, length), color);
        text += length;
        while (*text == ' ') {
            text++;
        }
    }
}

static void Menu_DescribeValue(const MenuItem *item, char *text, u32 size) {
    switch (item->kind) {
    case MENU_ITEM_YES_NO:
        snprintf(text, size, "%s", *item->yes_no ? "On" : "Off");
        break;
    case MENU_ITEM_RESOLUTION_SCALE:
        if (gSettings.resolution_scale == RESOLUTION_SCALE_AUTOMATIC) {
            snprintf(text, size, "Auto (%ux)", Gpu_ResolutionScale());
        } else {
            snprintf(text, size, "%ux", gSettings.resolution_scale);
        }
        break;
    case MENU_ITEM_MSAA:
        if (gSettings.msaa == 1) {
            snprintf(text, size, "Off");
        } else {
            snprintf(text, size, "%ux", gSettings.msaa);
        }
        break;
    case MENU_ITEM_FPS_CAP:
        snprintf(text, size, "%s", gFpsCapLabels[gSettings.fps_cap]);
        break;
    case MENU_ITEM_CRYSTALS_LAST:
        snprintf(text, size, "%s", gDropsLastLabels[gSettings.crystals_last]);
        break;
    case MENU_ITEM_REFILLS_LAST:
        snprintf(text, size, "%s", gDropsLastLabels[gSettings.refills_last]);
        break;
    case MENU_ITEM_DRAW_DISTANCE:
        snprintf(text, size, "%s", gDrawDistanceLabels[gSettings.draw_distance]);
        break;
    case MENU_ITEM_CONTROL_SCHEME:
        snprintf(text, size, "%s", Controls_SchemeLabel(gSettings.control_scheme));
        break;
    case MENU_ITEM_MOUSE_SENSITIVITY:
        snprintf(text, size, "%u", gSettings.mouse_sensitivity);
        break;
#ifdef DEVELOPMENT
    case MENU_ITEM_WARP_STAGE:
        snprintf(text, size, "%02X", Cheats_WarpStage());
        break;
    case MENU_ITEM_WARP_ROOM:
        snprintf(text, size, "%u", Cheats_WarpRoom());
        break;
#endif
    case MENU_ITEM_STICK_TURN_SPEED:
        snprintf(text, size, "%u%%", gSettings.stick_turn_speed);
        break;
    case MENU_ITEM_CHOICE:
        snprintf(text, size, "%s", item->value != NULL ? item->value : "");
        break;
    default:
        text[0] = '\0';
        break;
    }
}

/* Whether left and right change an item, which the chosen one's arrows say. */
static s32 Menu_HasSteps(const MenuItem *item) {
    return item->kind != MENU_ITEM_CHOICE;
}

/*
 * A binding's name, a controller's as the one connected labels it, cut
 * short to fit its column, or a dash for none, dimmer than a name unless
 * on the chosen binding's cell.
 */
static void Menu_DrawBinding(BindingColumn column, s32 line, Binding binding, s32 chosen) {
    char name[BINDING_NAME_SIZE];

    if (binding.kind == BINDING_NONE) {
        Menu_Text(gBindingColumnX[column], line, "-", chosen ? CHOSEN_CELL_TEXT_COLOR : DESCRIPTION_COLOR);
        return;
    }
    if (column == COLUMN_CONTROLLER) {
        Input_ControllerBindingName(binding, name, sizeof(name));
    } else {
        Controls_BindingName(binding, name, sizeof(name));
    }
    Menu_TextCut(gBindingColumnX[column], line, name, BINDING_TEXT_WIDTH,
                 chosen ? CHOSEN_CELL_TEXT_COLOR : TEXT_COLOR);
}

/*
 * A control's line: its name, then its bindings, each in its column's
 * cell. On the chosen line, already highlighted, only the chosen
 * binding's cell is filled.
 */
static void Menu_DrawBindingItem(const MenuItem *item, s32 line, s32 chosen_line) {
    BindingColumn column;

    Menu_TextCut(0, line, Controls_Label(item->control), gBindingColumnX[0] - CELL_PADDING, TEXT_COLOR);
    for (column = 0; column < COLUMN_COUNT; column++) {
        s32 chosen = chosen_line && column == gColumn;

        if (chosen) {
            Menu_FillCell(column, line, Menu_ChosenCellColor());
        } else if (!chosen_line) {
            Menu_FillCell(column, line, CELL_COLOR);
        }
        Menu_DrawBinding(column, line, gSettings.bindings[item->control][column], chosen);
    }
}

/* The binding columns' headings, the chosen binding's column's filled as its cell is. */
static void Menu_DrawColumnHeadings(void) {
    s32 binding_chosen = gPage->items[gChosen].kind == MENU_ITEM_BINDING;
    BindingColumn column;

    for (column = 0; column < COLUMN_COUNT; column++) {
        if (binding_chosen && column == gColumn) {
            Menu_FillCell(column, HEADINGS_LINE, Menu_ChosenCellColor());
            Menu_Text(gBindingColumnX[column], HEADINGS_LINE, gBindingColumnHeadings[column], CHOSEN_CELL_TEXT_COLOR);
        } else {
            Menu_Text(gBindingColumnX[column], HEADINGS_LINE, gBindingColumnHeadings[column], DESCRIPTION_COLOR);
        }
    }
}

/*
 * An item's line: its label at the left, and any value in the values'
 * column, between arrows if it is the one chosen and left and right change
 * it.
 */
static void Menu_DrawItem(s32 index) {
    const MenuItem *item = &gPage->items[index];
    s32 line = FIRST_ITEM_LINE + index - gFirstShown;
    char value[VALUE_SIZE];

    if (item->kind == MENU_ITEM_HEADING) {
        Menu_Text(0, line, item->label, HEADING_COLOR);
        return;
    }
    if (index == gChosen) {
        Menu_Highlight(0, line, TEXT_WIDTH, PANEL_MARGIN / 2, CHOSEN_COLOR);
    }
    if (item->kind == MENU_ITEM_BINDING) {
        Menu_DrawBindingItem(item, line, index == gChosen);
        return;
    }
    Menu_DescribeValue(item, value, sizeof(value));
    Menu_TextCut(0, line, item->label, VALUE_X - MenuFont_Width("< "), TEXT_COLOR);
    if (value[0] == '\0') {
        return;
    }
    Menu_Text(VALUE_X, line, value, VALUE_COLOR);
    if (index == gChosen && Menu_HasSteps(item)) {
        Menu_Text(VALUE_X - VALUE_ARROW_GAP - MenuFont_Width("<"), line, "<", VALUE_COLOR);
        Menu_Text(VALUE_X + MenuFont_Width(value) + VALUE_ARROW_GAP, line, ">", VALUE_COLOR);
    }
}

/* What the chosen item does, or while listening, what to press. */
static void Menu_DrawDescription(s32 line) {
    const MenuItem *item = &gPage->items[gChosen];
    char listening[LISTENING_TEXT_SIZE];

    if (gListening) {
        snprintf(listening, sizeof(listening), "Press a %s for %s. F1: cancel, Delete: none.",
                 gColumn == COLUMN_CONTROLLER ? "controller button" : "key or mouse button",
                 Controls_Label(item->control));
        Menu_WrappedText(listening, line, DESCRIPTION_LINES, TEXT_COLOR);
    } else if (item->kind == MENU_ITEM_BINDING) {
        Menu_WrappedText(Controls_Description(item->control), line, DESCRIPTION_LINES, DESCRIPTION_COLOR);
    } else {
        Menu_WrappedText(item->description, line, DESCRIPTION_LINES, DESCRIPTION_COLOR);
    }
}

/* A triangle in the middle of a line, pointing up or down. */
static void Menu_DrawArrow(s32 line, s32 pointing_up) {
    s32 top = PANEL_MARGIN + line * LINE_HEIGHT + (MENU_FONT_ROWS - ARROW_HEIGHT) / 2;
    s32 row;

    for (row = 0; row < ARROW_HEIGHT; row++) {
        s32 half_width = pointing_up ? row : ARROW_HEIGHT - 1 - row;

        Menu_Fill(PANEL_WIDTH / 2 - half_width, top + row, 2 * half_width + 1, 1, TEXT_COLOR);
    }
}

/*
 * The tabs' names in boxes along the top, the one shown filled, with the
 * port's version at the right, for a player to quote; or Menu_Pick's title.
 */
static void Menu_DrawTabs(void) {
    s32 x = 0;
    MenuTab tab;

    if (!gShowingTabs) {
        Menu_Text(0, TABS_LINE, gPage->title, TEXT_COLOR);
        return;
    }
    for (tab = 0; tab < TAB_COUNT; tab++) {
        s32 width = MenuFont_Width(gTabs[tab].title);

        Menu_Highlight(x + TAB_PADDING, TABS_LINE, width, TAB_PADDING, tab == gTab ? CHOSEN_CELL_COLOR : CELL_COLOR);
        Menu_Text(x + TAB_PADDING, TABS_LINE, gTabs[tab].title, tab == gTab ? CHOSEN_CELL_TEXT_COLOR : TEXT_COLOR);
        x += width + 2 * TAB_PADDING + TAB_GAP;
    }
    Menu_Text(TEXT_WIDTH - MenuFont_Width(VERSION_TEXT), TABS_LINE, VERSION_TEXT, DESCRIPTION_COLOR);
}

/* Adds what a button does to the line of them, after a gap if it isn't the first. */
static void Menu_AddPrompt(char *text, const char *button, const char *action) {
    u32 length = strlen(text);

    snprintf(text + length, PROMPTS_SIZE - length, "%s%s: %s", length > 0 ? PROMPT_GAP : "", button, action);
}

/* The tab buttons' names: a controller's two shoulder buttons, or the keyboard's one key, Tab. */
static void Menu_TabButtonsName(char *name, u32 size) {
    char previous[BINDING_NAME_SIZE];
    char next[BINDING_NAME_SIZE];

    Input_MenuButtonName(PAD_R1, next, sizeof(next));
    if (Input_UsingController()) {
        Input_MenuButtonName(PAD_L1, previous, sizeof(previous));
        snprintf(name, size, "%s/%s", previous, next);
    } else {
        snprintf(name, size, "%s", next);
    }
}

static void Menu_DrawPrompts(s32 line) {
    const MenuPrompts *prompts = gPage->prompts;
    char text[PROMPTS_SIZE] = "";
    char name[2 * BINDING_NAME_SIZE];

    if (gShowingTabs) {
        Menu_TabButtonsName(name, sizeof(name));
        Menu_AddPrompt(text, name, "switch tab");
    }
    if (prompts->left_right != NULL) {
        Menu_AddPrompt(text, "Left/Right", prompts->left_right);
    }
    if (prompts->choose != NULL) {
        Input_MenuButtonName(PAD_CROSS, name, sizeof(name));
        Menu_AddPrompt(text, name, prompts->choose);
    }
    if (prompts->back != NULL) {
        Input_MenuButtonName(PAD_CIRCLE, name, sizeof(name));
        Menu_AddPrompt(text, name, prompts->back);
    }
    Menu_TextCut(0, line, text, TEXT_WIDTH, DESCRIPTION_COLOR);
}

static void Menu_DrawPanel(void) {
    s32 shown_count = Menu_ShownCount();
    s32 description_line = FIRST_ITEM_LINE + Menu_ItemLines() + 1;
    s32 i;

    Menu_Fill(0, 0, PANEL_WIDTH, PANEL_HEIGHT(Menu_ItemLines()), BORDER_COLOR);
    Menu_Fill(1, 1, PANEL_WIDTH - 2, PANEL_HEIGHT(Menu_ItemLines()) - 2, PANEL_COLOR);
    Menu_DrawTabs();
    if (gShowingTabs && gTab == TAB_CONTROLS) {
        Menu_DrawColumnHeadings();
    }
    for (i = gFirstShown; i < gFirstShown + shown_count; i++) {
        Menu_DrawItem(i);
    }
    if (gFirstShown > 0) {
        Menu_DrawArrow(FIRST_ITEM_LINE - 1, TRUE);
    }
    if (gFirstShown + shown_count < gPage->item_count) {
        Menu_DrawArrow(FIRST_ITEM_LINE + shown_count, FALSE);
    }
    Menu_DrawDescription(description_line);
    Menu_DrawPrompts(description_line + DESCRIPTION_LINES + 1);
}

/* Every page is drawn at the scale that fits the tallest a page can be, so that the text stays one size. */
SDL_Surface *Menu_Draw(s32 window_width, s32 window_height, s32 *scale) {
    s32 panel_height = PANEL_HEIGHT(Menu_ItemLines());
    s32 tallest = PANEL_HEIGHT(SHOWN_ITEMS_MOST);

    if (!gOpen) {
        return NULL;
    }
    *scale = MAX(1, MIN(window_width / PANEL_WIDTH, window_height / tallest));
    Menu_PrepareSurface(window_width / *scale, window_height / *scale);
    gPanelX = (gSurface->w - PANEL_WIDTH) / 2;
    gPanelY = (gSurface->h - panel_height) / 2;

    Menu_SetColor(SHADE_COLOR);
    SDL_RenderClear(gRenderer);
    Menu_DrawPanel();
    SDL_FlushRenderer(gRenderer);
    return gSurface;
}
