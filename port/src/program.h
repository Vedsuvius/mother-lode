#ifndef PROGRAM_H
#define PROGRAM_H

#include <SDL3/SDL.h>

#include "common.h"

/*
 * Other programs the port runs, as the update does the system's curl
 * (update.h): in the background, so that on Windows none opens a console
 * window of its own. SDL can't tell how such a program ended, only that it
 * has, so each is judged by what it leaves behind.
 */

/*
 * Starts a program, found as the system finds one by name, with its
 * arguments, the first its name and the last NULL. With `read_output`,
 * what it writes can be read once it ends (SDL_ReadProcess). Returns NULL
 * if it can't be started; otherwise the caller destroys the process.
 */
SDL_Process *Program_Start(const char *const *arguments, s32 read_output);

/* Starts a program and waits for it to end. Returns FALSE if it can't be started. */
s32 Program_Run(const char *const *arguments);

#endif /* PROGRAM_H */
