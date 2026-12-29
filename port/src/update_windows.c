/*
 * Updating on Windows (see update_platform.h). Windows won't write over a
 * program that is running, or the libraries it has loaded, but lets them
 * be moved: each file the release replaces is moved into the work folder,
 * out of the new one's way, and the port deletes it there when it next
 * starts. The zip is unpacked by tar, which Windows has had since 2018.
 */
#include "update_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "platform.h"
#include "product.h"
#include "program.h"

#define ZIP_EXTENSION ".zip"
/* Where in the work folder the files the release replaces are moved to. */
#define REPLACED_FOLDER_NAME "replaced"

/* A folder's files being moved into another, and where any file already there goes first, or NULL to write over it. */
typedef struct Move {
    const char *to;
    const char *replaced;
} Move;

static s32 Update_MoveFolder(const char *from, const char *to, const char *replaced);

/* The folder of that name in another, ending with a separator as SDL's folders do, or NULL in none. */
static const char *Update_FolderIn(const char *parent, const char *name, char *folder, u32 size) {
    if (parent == NULL) {
        return NULL;
    }
    snprintf(folder, size, "%s%s\\", parent, name);
    return folder;
}

static SDL_EnumerationResult SDLCALL Update_MoveEntry(void *userdata, const char *folder, const char *name) {
    const Move *move = userdata;
    char source[PLATFORM_PATH_SIZE];
    char target[PLATFORM_PATH_SIZE];
    char replaced[PLATFORM_PATH_SIZE];
    SDL_PathInfo info;
    s32 moved;

    snprintf(source, sizeof(source), "%s%s", folder, name);
    if (!SDL_GetPathInfo(source, &info)) {
        return SDL_ENUM_FAILURE;
    }
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        moved = Update_MoveFolder(Update_FolderIn(folder, name, source, sizeof(source)),
                                  Update_FolderIn(move->to, name, target, sizeof(target)),
                                  Update_FolderIn(move->replaced, name, replaced, sizeof(replaced)));
        return moved ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
    }
    snprintf(target, sizeof(target), "%s%s", move->to, name);
    if (move->replaced != NULL && SDL_GetPathInfo(target, NULL)) {
        snprintf(replaced, sizeof(replaced), "%s%s", move->replaced, name);
        if (!SDL_RenamePath(target, replaced)) {
            return SDL_ENUM_FAILURE;
        }
    }
    return SDL_RenamePath(source, target) ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
}

/* Moves a folder's files, and its folders' files, into another. Returns FALSE at the first that can't be moved. */
static s32 Update_MoveFolder(const char *from, const char *to, const char *replaced) {
    Move move = {to, replaced};

    if (!SDL_CreateDirectory(to) || (replaced != NULL && !SDL_CreateDirectory(replaced))) {
        return FALSE;
    }
    return SDL_EnumerateDirectory(from, Update_MoveEntry, &move);
}

void UpdatePlatform_ReleaseName(const char *version, char *name, u32 size) {
    snprintf(name, size, PRODUCT_NAME "-%s-windows" ZIP_EXTENSION, version);
}

const char *UpdatePlatform_NullDevice(void) {
    return "NUL";
}

s32 UpdatePlatform_WorkFolder(char *folder, u32 size) {
    snprintf(folder, size, "%s" PRODUCT_NAME "-update\\", SDL_GetBasePath());
    return TRUE;
}

/* The zip holds one folder, named as the zip is, with the program's files in it. */
s32 UpdatePlatform_Install(const char *work_folder, const char *release_name) {
    const char *program_folder = SDL_GetBasePath();
    s32 folder_name_length = strlen(release_name) - strlen(ZIP_EXTENSION);
    char zip[PLATFORM_PATH_SIZE];
    char unpacked[PLATFORM_PATH_SIZE];
    char replaced[PLATFORM_PATH_SIZE];
    const char *unpack[] = {"tar", "-xf", zip, "-C", work_folder, NULL};

    snprintf(zip, sizeof(zip), "%s%s", work_folder, release_name);
    snprintf(unpacked, sizeof(unpacked), "%s%.*s\\", work_folder, folder_name_length, release_name);
    snprintf(replaced, sizeof(replaced), "%s" REPLACED_FOLDER_NAME "\\", work_folder);
    if (!Program_Run(unpack) || !SDL_GetPathInfo(unpacked, NULL)) {
        return FALSE;
    }
    if (Update_MoveFolder(unpacked, program_folder, replaced)) {
        return TRUE;
    }
    /* The files moved out of the way go back over whatever of the release took their places. */
    Update_MoveFolder(replaced, program_folder, NULL);
    return FALSE;
}

void UpdatePlatform_Restart(void) {
    char program[PLATFORM_PATH_SIZE];
    const char *arguments[] = {program, NULL};

    snprintf(program, sizeof(program), "%s" PRODUCT_NAME ".exe", SDL_GetBasePath());
    SDL_DestroyProcess(Program_Start(arguments, FALSE));
    exit(EXIT_SUCCESS);
}
