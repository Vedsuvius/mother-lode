#ifndef UPDATE_PLATFORM_H
#define UPDATE_PLATFORM_H

#include "common.h"

/*
 * What updating the port (update.h) does differently on each platform: a
 * release is a zip of the program's folder for Windows, and an AppImage,
 * one file, for Linux.
 */

/* The name of a version's release for this platform, as it is on the releases' page. */
void UpdatePlatform_ReleaseName(const char *version, char *name, u32 size);

/* The file that takes whatever is written to it and keeps nothing. */
const char *UpdatePlatform_NullDevice(void);

/*
 * The folder an update is downloaded to, beside the program so that the
 * new one can be moved into its place, ending with the host's separator.
 * The folder is the update's alone: all of it is deleted when the port
 * next starts. Returns FALSE if this copy can't replace itself: on Linux,
 * one that isn't an AppImage.
 */
s32 UpdatePlatform_WorkFolder(char *folder, u32 size);

/*
 * Puts a downloaded release, in the work folder under its release's name,
 * in the running program's place, keeping the program as it was if it
 * can't. Returns whether it did.
 */
s32 UpdatePlatform_Install(const char *work_folder, const char *release_name);

/* Starts the program again, the new one once installed, and ends this one. */
__attribute__((noreturn)) void UpdatePlatform_Restart(void);

#endif /* UPDATE_PLATFORM_H */
