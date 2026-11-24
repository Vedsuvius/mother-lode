#include "save_files.h"

#include <stdio.h>

#include "platform.h"
#include "port.h"

/* A save is written beside its file under this name first, then put in its place. */
#define NEW_FILE_SUFFIX ".new"

static char gFolder[PLATFORM_PATH_SIZE];

static void SaveFiles_Path(u32 number, char *path) {
    snprintf(path, PLATFORM_PATH_SIZE, "%s%02u.sav", gFolder, number);
}

void SaveFiles_Init(const char *folder) {
    snprintf(gFolder, sizeof(gFolder), "%s", folder);
    if (!SDL_GetPathInfo(folder, NULL) && !SDL_CreateDirectory(folder)) {
        Port_Fatal("can't make a folder for the saves at %s (%s)", folder, SDL_GetError());
    }
}

s32 SaveFiles_Exists(u32 number) {
    char path[PLATFORM_PATH_SIZE];

    SaveFiles_Path(number, path);
    return SDL_GetPathInfo(path, NULL);
}

SDL_Time SaveFiles_WrittenAt(u32 number) {
    char path[PLATFORM_PATH_SIZE];
    SDL_PathInfo info;

    SaveFiles_Path(number, path);
    return SDL_GetPathInfo(path, &info) ? info.modify_time : 0;
}

s32 SaveFiles_Read(u32 number, u8 *data) {
    char path[PLATFORM_PATH_SIZE];
    FILE *file;
    s32 whole;

    SaveFiles_Path(number, path);
    file = Platform_OpenFile(path, "rb");
    if (file == NULL) {
        return FALSE;
    }
    whole = fread(data, SAVE_FILE_SIZE, 1, file) == 1;
    fclose(file);
    return whole;
}

/* Written beside its file and then put in its place, a save is never left half written. */
void SaveFiles_Write(u32 number, const u8 *data) {
    char path[PLATFORM_PATH_SIZE];
    char new_path[PLATFORM_PATH_SIZE + sizeof(NEW_FILE_SUFFIX)];
    FILE *file;

    SaveFiles_Path(number, path);
    snprintf(new_path, sizeof(new_path), "%s%s", path, NEW_FILE_SUFFIX);
    file = Platform_OpenFile(new_path, "wb");
    if (file == NULL || fwrite(data, SAVE_FILE_SIZE, 1, file) != 1 || fclose(file) != 0) {
        Port_Fatal("can't write the save to %s", new_path);
    }
    if (!SDL_RenamePath(new_path, path)) {
        Port_Fatal("can't put the save in %s (%s)", path, SDL_GetError());
    }
}
