#include "mods.h"

#include <ctype.h>
#include <stdio.h>

#include <SDL3/SDL.h>

#include "disc_image.h"
#include "file.h"
#include "memory.h"
#include "platform.h"
#include "port.h"
#include "symbols.h"

/*
 * gFileTables has two groups, which in this executable are the same table,
 * of this many files; what follows it is other data. ZNULL.DAT, the disc's
 * padding, is the one file the table leaves out.
 */
#define FILE_TABLE_GROUPS 2
#define FILE_TABLE_LENGTH 350

#define DISC_PATH_SEPARATOR '\\'
#define PROBLEM_SIZE 256

typedef struct Mod {
    u32 replaced_lba; /* where the disc's file starts */
    u32 lba;          /* where the mod's does, past the end of the disc */
    u32 size;
    u32 first_word; /* which the game checks a file it reads starts with (FileEntry.check) */
} Mod;

static Mod gMods[FILE_TABLE_LENGTH];
static u32 gModCount;

/*
 * The path on the disc of a file of the mods folder, given from the folder
 * with the host's separators: in capitals, with backslashes.
 */
static void Mods_DiscPath(const char *relative, char *disc_path, u32 size) {
    u32 i;

    snprintf(disc_path, size, "%c%s", DISC_PATH_SEPARATOR, relative);
    for (i = 0; disc_path[i] != '\0'; i++) {
        disc_path[i] = disc_path[i] == '/' ? DISC_PATH_SEPARATOR : toupper((unsigned char)disc_path[i]);
    }
}

/* A file's first word, little-endian as the PS1's are, with zeroes past a file shorter than a word. */
static u32 Mods_FirstWord(const u8 *data, u32 size) {
    u32 word = 0;
    u32 i;

    for (i = 0; i < sizeof(word) && i < size; i++) {
        word |= (u32)data[i] << (8 * i);
    }
    return word;
}

/* Puts the file at `relative` in the mods folder in place of the disc's, if it is a file rather than a folder. */
static void Mods_LoadFile(const char *folder, const char *relative) {
    char path[PLATFORM_PATH_SIZE];
    char disc_path[PLATFORM_PATH_SIZE];
    char problem[PROBLEM_SIZE];
    SDL_PathInfo info;
    Mod *mod = &gMods[gModCount];
    size_t size;
    u8 *data;

    snprintf(path, sizeof(path), "%s%s", folder, relative);
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) {
        return;
    }
    if (gModCount == FILE_TABLE_LENGTH) {
        Port_Fatal("the mods folder has more files than the game, %u", FILE_TABLE_LENGTH);
    }
    data = SDL_LoadFile(path, &size);
    if (data == NULL) {
        Port_Fatal("can't read the mod %s (%s)", path, SDL_GetError());
    }
    Mods_DiscPath(relative, disc_path, sizeof(disc_path));
    if (!DiscImage_ReplaceFile(disc_path, data, size, &mod->replaced_lba, &mod->lba, problem, sizeof(problem))) {
        Port_Fatal("%s can't be a mod. %s Each file in the mods folder replaces the disc's at the same path, such "
                   "as DAT\\ST00T.BIN.", path, problem);
    }
    mod->size = size;
    mod->first_word = Mods_FirstWord(data, size);
    gModCount++;
}

void Mods_Load(const char *folder) {
    char **paths;
    int count;
    int i;

    if (!SDL_GetPathInfo(folder, NULL)) {
        return;
    }
    paths = SDL_GlobDirectory(folder, NULL, 0, &count);
    if (paths == NULL) {
        Port_Fatal("can't look in the mods folder, %s (%s)", folder, SDL_GetError());
    }
    for (i = 0; i < count; i++) {
        Mods_LoadFile(folder, paths[i]);
    }
    SDL_free(paths);
}

/*
 * Points a file table entry at the mod replacing its file, if one does. An
 * entry already pointed, as in a second group that is the same table, starts
 * past the end of the disc, where no file of the disc does, and is left.
 */
static void Mods_PointEntry(FileEntry *entry) {
    u32 i;

    for (i = 0; i < gModCount; i++) {
        const Mod *mod = &gMods[i];

        if (entry->sector == mod->replaced_lba) {
            entry->sector = mod->lba;
            entry->size = (mod->size + DISC_SECTOR_SIZE - 1) / DISC_SECTOR_SIZE * DISC_SECTOR_SIZE;
            entry->check = mod->first_word;
            return;
        }
    }
}

void Mods_PointFileTable(void) {
    const u32 *groups = Memory_HostAddress(Symbols_AddressOf("gFileTables"));
    u32 group;
    u32 i;

    for (group = 0; group < FILE_TABLE_GROUPS; group++) {
        FileEntry *entries = Memory_HostAddress(groups[group]);

        for (i = 0; i < FILE_TABLE_LENGTH; i++) {
            Mods_PointEntry(&entries[i]);
        }
    }
}
