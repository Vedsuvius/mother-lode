#ifndef DISC_CHOICE_H
#define DISC_CHOICE_H

#include "common.h"

/*
 * Opens Mega Man Legends 2's disc image (disc_image.h): the one given on
 * the command line, for this run alone; or else the one chosen before,
 * which the settings remember; or else one the player chooses now, in a
 * file dialog, asked for again until it is the game's. Cancelling the
 * dialog ends the port.
 */
void DiscChoice_Open(const char *argument);

/*
 * Asks the player for another disc image, for the settings to remember,
 * again until it is the game's. Cancelling the dialog keeps the one they
 * had. No image is left open.
 */
void DiscChoice_Change(void);

#endif /* DISC_CHOICE_H */
