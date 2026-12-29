/*
 * Updating on Linux (see update_platform.h). The AppImage's runtime, which
 * starts the port, says where the AppImage is in APPIMAGE, and where it has
 * mounted what is inside in APPDIR. A file can be renamed over one that is
 * running: the running program keeps the old file until it ends.
 */
#include "update_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <SDL3/SDL.h>

#include "platform.h"
#include "product.h"
#include "program.h"

/* An AppImage is a program: its owner reads, writes and runs it, and anyone else reads and runs it. */
#define PROGRAM_MODE 0755

/*
 * The AppImage the port was started from, or NULL if it wasn't. A program
 * that some other AppImage started has that one's APPIMAGE, which mustn't
 * be taken for the port's own: its own is the one the port's program is
 * inside.
 */
static const char *Update_AppImage(void) {
    const char *app_image = getenv("APPIMAGE");
    const char *mounted_at = getenv("APPDIR");
    const char *program_folder = SDL_GetBasePath();

    if (app_image == NULL || mounted_at == NULL || program_folder == NULL) {
        return NULL;
    }
    return strncmp(program_folder, mounted_at, strlen(mounted_at)) == 0 ? app_image : NULL;
}

void UpdatePlatform_ReleaseName(const char *version, char *name, u32 size) {
    snprintf(name, size, PRODUCT_NAME "-%s-x86_64.AppImage", version);
}

const char *UpdatePlatform_NullDevice(void) {
    return "/dev/null";
}

s32 UpdatePlatform_WorkFolder(char *folder, u32 size) {
    const char *app_image = Update_AppImage();
    const char *name;

    if (app_image == NULL) {
        return FALSE;
    }
    name = strrchr(app_image, '/') + 1;
    snprintf(folder, size, "%.*s" PRODUCT_NAME "-update/", (int)(name - app_image), app_image);
    return TRUE;
}

/* The AppImage keeps its file's name, which whatever starts it, such as a Steam shortcut, knows it by. */
s32 UpdatePlatform_Install(const char *work_folder, const char *release_name) {
    char downloaded[PLATFORM_PATH_SIZE];

    snprintf(downloaded, sizeof(downloaded), "%s%s", work_folder, release_name);
    return chmod(downloaded, PROGRAM_MODE) == 0 && rename(downloaded, Update_AppImage()) == 0;
}

void UpdatePlatform_Restart(void) {
    const char *arguments[] = {Update_AppImage(), NULL};

    SDL_DestroyProcess(Program_Start(arguments, FALSE));
    exit(EXIT_SUCCESS);
}
