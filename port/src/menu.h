#ifndef MENU_H
#define MENU_H

#include <SDL3/SDL.h>

#include "common.h"
#include "input.h"

/*
 * The settings menu, which the menu button (input.h) opens and closes. The
 * game carries on underneath, so that what a setting changes shows at
 * once, but has no controls while the menu is open.
 */

/* About how many characters a line of the menu's panel holds, for text made for it, and a description's lines. */
#define MENU_COLUMNS 51
#define MENU_DESCRIPTION_LINES 3

/* A choice Menu_Pick offers: its line, what is written below while it is chosen, and any value to show beside it. */
typedef struct MenuChoice {
    const char *label;
    const char *description;
    const char *value; /* or NULL */
} MenuChoice;

/*
 * What the menu's buttons do on a page, for the line along its bottom,
 * which names their keys or a controller's buttons as the player is using
 * (Input_MenuButtonName): NULL for one with nothing worth saying.
 */
typedef struct MenuPrompts {
    const char *left_right; /* such as "change" */
    const char *choose;     /* cross: such as "load" */
    const char *back;       /* circle: such as "cancel" */
} MenuPrompts;

/* What Menu_Pick returns when none is picked. */
#define MENU_CANCELLED (-1)

/* Takes the controls for the menu while it is open, leaving the game's at rest. Called once a vblank. */
void Menu_Update(InputState *input);

/* Shows the menu on its first tab, or its Controls tab, with the game paused, until it is closed. */
void Menu_ShowSettings(void);
void Menu_ShowControls(void);

/*
 * Shows `count` choices, at least one, on the menu's panel, from choice
 * `first`, under a title and over a line saying what the buttons do, with
 * the game paused as the menu pauses it. Returns the choice cross picks,
 * or MENU_CANCELLED if circle or the menu button backs out.
 */
s32 Menu_Pick(const char *title, const MenuPrompts *prompts, const MenuChoice *choices, s32 count, s32 first);

/*
 * The menu's picture for a window of the given size, in SDL_PIXELFORMAT_RGBA32,
 * to show over the game's with each of its pixels `scale` of the window's
 * each way, or NULL while the menu is closed.
 */
SDL_Surface *Menu_Draw(s32 window_width, s32 window_height, s32 *scale);

#endif /* MENU_H */
