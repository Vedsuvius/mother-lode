#include "disc_image.h"

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "cd_drive.h"
#include "chd_image.h"
#include "platform.h"
#include "port.h"

/*
 * A raw sector holds 12 bytes of sync, a 4-byte header and an 8-byte
 * subheader before its data. The header is where the sector is, in
 * minutes, seconds and sectors, then its mode; the subheader's submode
 * marks a Form 2 sector, whose data is 2324 bytes, as XA audio's is.
 */
#define HEADER_OFFSET_IN_SECTOR 12
#define SUBMODE_OFFSET_IN_SECTOR 18
#define DATA_OFFSET_IN_SECTOR 24
#define SUBMODE_FORM_2 0x20

/*
 * ISO 9660: the primary volume descriptor, which starts with its type, 1,
 * and "CD001", the mark of a CD-ROM's filesystem, and the root directory's
 * record in it.
 */
#define PRIMARY_VOLUME_DESCRIPTOR_LBA 16
#define PRIMARY_VOLUME_DESCRIPTOR_START "\001CD001"
#define VOLUME_SECTORS_OFFSET 80
#define ROOT_RECORD_OFFSET 156

/* What a CHD starts with, MAME's mark for compressed hunks of data. */
#define CHD_MARK "MComprHD"
#define CHD_MARK_SIZE (sizeof(CHD_MARK) - 1)

/*
 * A CUE sheet: each track's file, FILE "name" BINARY, then its number and
 * kind, TRACK 01 MODE2/2352, and where in the file it starts, INDEX 01
 * mm:ss:ff, in minutes, seconds and 75ths of a second, each a sector.
 */
#define CUE_LINE_SIZE 512
#define CUE_WORD_SIZE 32
#define CUE_FIRST_TRACK 1
#define CUE_TRACK_START_INDEX 1
#define CUE_DATA_TRACK "MODE2/2352"
#define SECTORS_PER_SECOND 75
#define SECONDS_PER_MINUTE 60

/*
 * A directory record's fields. Numbers are stored twice, little-endian then
 * big-endian; these are the little-endian copies. Records never cross a
 * sector boundary, and a length of 0 means the rest of the sector is padding.
 */
#define RECORD_LENGTH_OFFSET 0
#define RECORD_LBA_OFFSET 2
#define RECORD_SIZE_OFFSET 10
#define RECORD_NAME_LENGTH_OFFSET 32
#define RECORD_NAME_OFFSET 33
/* What separates a file's name from its version number, and a path's directories. */
#define VERSION_SEPARATOR ';'
#define PATH_SEPARATOR '\\'

/* A file put past the end of the disc, in place of one of the disc's (DiscImage_ReplaceFile). */
typedef struct ReplacingFile {
    u32 replaced_lba; /* where the disc's file starts */
    u32 lba;
    u32 size;
    u8 *data;
    u8 sector_start[DATA_OFFSET_IN_SECTOR]; /* the sync, header and subheader of the disc file's first sector */
} ReplacingFile;

static FILE *gRawImage;  /* the open raw image, if one is */
static long gRawStart;   /* where its first track starts, in bytes */
static s32 gChdOpen;
static ReplacingFile *gReplacingFiles;
static u32 gReplacingFileCount;
static u32 gNextReplacingLba; /* where the next replacing file goes */

static u32 DiscImage_Sectors(u32 size) {
    return (size + DISC_SECTOR_SIZE - 1) / DISC_SECTOR_SIZE;
}

/* Whether sector `lba` is past the disc's files, where the replacing files are. */
static s32 DiscImage_IsReplacingSector(u32 lba) {
    return gReplacingFileCount > 0 && lba >= gReplacingFiles[0].lba;
}

/*
 * A sector past the disc's files: the sync and subheader of a disc file's
 * first sector, a header with its own place, and the data of the replacing
 * file that holds it, if one does, the rest zeroes. Past a file's end the
 * drive reads on until the game stops it, as it would on the disc. The
 * error correction codes are left out, as the game doesn't check them.
 */
static void DiscImage_ReplacingSector(u32 lba, u8 *buffer) {
    const ReplacingFile *file = &gReplacingFiles[0];
    u32 offset;
    u32 i;

    /* The files are in the order they were put past the disc's: this is the last that starts by `lba`. */
    for (i = 1; i < gReplacingFileCount && gReplacingFiles[i].lba <= lba; i++) {
        file = &gReplacingFiles[i];
    }
    offset = (lba - file->lba) * DISC_SECTOR_SIZE;
    memset(buffer, 0, DISC_RAW_SECTOR_SIZE);
    memcpy(buffer, file->sector_start, DATA_OFFSET_IN_SECTOR);
    CdDrive_LbaToPosition(lba, &buffer[HEADER_OFFSET_IN_SECTOR]);
    if (offset < file->size) {
        memcpy(&buffer[DATA_OFFSET_IN_SECTOR], &file->data[offset], MIN(file->size - offset, DISC_SECTOR_SIZE));
    }
}

static s32 DiscImage_OpenRaw(const char *path, u32 first_sector, char *problem, u32 problem_size) {
    gRawImage = Platform_OpenFile(path, "rb");
    if (gRawImage == NULL) {
        snprintf(problem, problem_size, "%s can't be opened.", path);
        return FALSE;
    }
    gRawStart = (long)first_sector * DISC_RAW_SECTOR_SIZE;
    return TRUE;
}

/*
 * Opens a CHD, known by its mark, or else a raw image of the whole disc,
 * whatever either is named: raw images are often named .iso or .img.
 */
static s32 DiscImage_OpenImage(const char *path, char *problem, u32 problem_size) {
    FILE *file = Platform_OpenFile(path, "rb");
    char start[CHD_MARK_SIZE];

    if (file == NULL) {
        snprintf(problem, problem_size, "%s can't be opened.", path);
        return FALSE;
    }
    if (fread(start, sizeof(start), 1, file) == 1 && memcmp(start, CHD_MARK, sizeof(start)) == 0) {
        gChdOpen = ChdImage_Open(file, problem, problem_size);
        return gChdOpen;
    }
    gRawImage = file;
    gRawStart = 0;
    return TRUE;
}

/* The path of a file a CUE sheet names: as it is if whole, or else beside the sheet. */
static void DiscImage_PathBeside(const char *sheet_path, const char *name, char *path) {
    const char *slash = strrchr(sheet_path, '/');
    const char *backslash = strrchr(sheet_path, '\\');
    const char *directory_end = slash > backslash ? slash : backslash;
    u32 directory_length = directory_end != NULL ? directory_end + 1 - sheet_path : 0;

    if (name[0] == '/' || name[0] == '\\' || (name[0] != '\0' && name[1] == ':')) {
        directory_length = 0;
    }
    snprintf(path, PLATFORM_PATH_SIZE, "%.*s%s", (int)directory_length, sheet_path, name);
}

/* Reads a line's next word into `word`, and returns what follows it. */
static const char *DiscImage_CueWord(const char *line, char *word) {
    u32 length;

    line += strspn(line, " \t");
    length = strcspn(line, " \t\r\n");
    snprintf(word, CUE_WORD_SIZE, "%.*s", (int)length, line);
    return line + length;
}

/* A FILE line's file name: in quotes, or else up to the next space. */
static void DiscImage_CueFileName(const char *rest, char *name) {
    rest += strspn(rest, " \t");
    if (*rest == '"') {
        rest++;
        snprintf(name, PLATFORM_PATH_SIZE, "%.*s", (int)strcspn(rest, "\""), rest);
    } else {
        snprintf(name, PLATFORM_PATH_SIZE, "%.*s", (int)strcspn(rest, " \t\r\n"), rest);
    }
}

/*
 * Finds the first track in a CUE sheet: the file it is in, and the sector
 * it starts at there. Returns FALSE, with the reason in `problem`, if the
 * sheet has none, or it isn't a PS1 disc's data.
 */
static s32 DiscImage_ReadCueSheet(FILE *sheet, char *file_name, u32 *first_sector, char *problem, u32 problem_size) {
    char line[CUE_LINE_SIZE];
    char keyword[CUE_WORD_SIZE];
    char track_type[CUE_WORD_SIZE];
    char current_file[PLATFORM_PATH_SIZE] = "";
    s32 in_first_track = FALSE;
    u32 number;
    u32 minutes;
    u32 seconds;
    u32 sectors;

    while (fgets(line, sizeof(line), sheet) != NULL) {
        const char *rest = DiscImage_CueWord(line, keyword);

        if (strcmp(keyword, "FILE") == 0) {
            DiscImage_CueFileName(rest, current_file);
        } else if (strcmp(keyword, "TRACK") == 0 && sscanf(rest, "%u", &number) == 1) {
            in_first_track = number == CUE_FIRST_TRACK;
            rest = DiscImage_CueWord(rest, track_type); /* the number, read already */
            DiscImage_CueWord(rest, track_type);
            if (in_first_track && strcmp(track_type, CUE_DATA_TRACK) != 0) {
                snprintf(problem, problem_size, "The CUE sheet's first track is %s, not a PS1 disc's data (%s).",
                         track_type, CUE_DATA_TRACK);
                return FALSE;
            }
        } else if (strcmp(keyword, "INDEX") == 0 && in_first_track
                   && sscanf(rest, "%u %u:%u:%u", &number, &minutes, &seconds, &sectors) == 4
                   && number == CUE_TRACK_START_INDEX) {
            strcpy(file_name, current_file);
            *first_sector = (minutes * SECONDS_PER_MINUTE + seconds) * SECTORS_PER_SECOND + sectors;
            return TRUE;
        }
    }
    snprintf(problem, problem_size, "The CUE sheet has no first track.");
    return FALSE;
}

static s32 DiscImage_OpenCueSheet(const char *path, char *problem, u32 problem_size) {
    FILE *sheet = Platform_OpenFile(path, "r");
    char file_name[PLATFORM_PATH_SIZE];
    char file_path[PLATFORM_PATH_SIZE];
    u32 first_sector;
    s32 found;

    if (sheet == NULL) {
        snprintf(problem, problem_size, "%s can't be opened.", path);
        return FALSE;
    }
    found = DiscImage_ReadCueSheet(sheet, file_name, &first_sector, problem, problem_size);
    fclose(sheet);
    if (!found) {
        return FALSE;
    }
    DiscImage_PathBeside(path, file_name, file_path);
    return DiscImage_OpenRaw(file_path, first_sector, problem, problem_size);
}

static s32 DiscImage_ReadRawSectorIfThere(u32 lba, u8 *buffer) {
    if (DiscImage_IsReplacingSector(lba)) {
        DiscImage_ReplacingSector(lba, buffer);
        return TRUE;
    }
    if (gChdOpen) {
        return ChdImage_ReadRawSector(lba, buffer);
    }
    return fseek(gRawImage, gRawStart + (long)lba * DISC_RAW_SECTOR_SIZE, SEEK_SET) == 0
        && fread(buffer, DISC_RAW_SECTOR_SIZE, 1, gRawImage) == 1;
}

/* Whether the image holds a CD-ROM's raw sectors: whether its volume descriptor is where a raw sector's data is. */
static s32 DiscImage_HoldsRawCdRom(void) {
    u8 sector[DISC_RAW_SECTOR_SIZE];
    const char *mark = PRIMARY_VOLUME_DESCRIPTOR_START;

    return DiscImage_ReadRawSectorIfThere(PRIMARY_VOLUME_DESCRIPTOR_LBA, sector)
        && memcmp(&sector[DATA_OFFSET_IN_SECTOR], mark, strlen(mark)) == 0;
}

/* Whether the image is an ISO, of 2048-byte sectors: whether its volume descriptor is where an ISO's is. */
static s32 DiscImage_HoldsIso(void) {
    u8 sector[DISC_SECTOR_SIZE];
    const char *mark = PRIMARY_VOLUME_DESCRIPTOR_START;

    return gRawImage != NULL
        && fseek(gRawImage, gRawStart + (long)PRIMARY_VOLUME_DESCRIPTOR_LBA * DISC_SECTOR_SIZE, SEEK_SET) == 0
        && fread(sector, DISC_SECTOR_SIZE, 1, gRawImage) == 1 && memcmp(sector, mark, strlen(mark)) == 0;
}

/* The path's extension, with its dot, or an empty string if it has none. */
static const char *DiscImage_Extension(const char *path) {
    const char *dot = strrchr(path, '.');

    return dot != NULL && strpbrk(dot, "/\\") == NULL ? dot : "";
}

s32 DiscImage_Open(const char *path, char *problem, u32 problem_size) {
    s32 opened;

    if (SDL_strcasecmp(DiscImage_Extension(path), ".cue") == 0) {
        opened = DiscImage_OpenCueSheet(path, problem, problem_size);
    } else {
        opened = DiscImage_OpenImage(path, problem, problem_size);
    }
    if (opened && !DiscImage_HoldsRawCdRom()) {
        if (DiscImage_HoldsIso()) {
            snprintf(problem, problem_size,
                     "That is an ISO image, which keeps only 2048 bytes of each sector and so loses the spoken "
                     "lines and other XA audio. Use a BIN and CUE or a CHD image of the disc.");
        } else {
            snprintf(problem, problem_size, "That isn't an image of a CD's raw 2352-byte sectors.");
        }
        DiscImage_Close();
        return FALSE;
    }
    return opened;
}

void DiscImage_Close(void) {
    u32 i;

    if (gChdOpen) {
        ChdImage_Close();
    }
    if (gRawImage != NULL) {
        fclose(gRawImage);
    }
    for (i = 0; i < gReplacingFileCount; i++) {
        SDL_free(gReplacingFiles[i].data);
    }
    SDL_free(gReplacingFiles);
    gChdOpen = FALSE;
    gRawImage = NULL;
    gReplacingFiles = NULL;
    gReplacingFileCount = 0;
}

void DiscImage_ReadRawSector(u32 lba, u8 *buffer) {
    if (!DiscImage_ReadRawSectorIfThere(lba, buffer)) {
        Port_Fatal("can't read sector %u of the disc image", lba);
    }
}

void DiscImage_ReadSector(u32 lba, void *buffer) {
    u8 raw[DISC_RAW_SECTOR_SIZE];

    DiscImage_ReadRawSector(lba, raw);
    memcpy(buffer, &raw[DATA_OFFSET_IN_SECTOR], DISC_SECTOR_SIZE);
}

void DiscImage_ReadFile(u32 lba, u32 size, void *destination) {
    u8 sector[DISC_SECTOR_SIZE];
    u8 *output = destination;

    while (size > 0) {
        u32 count = MIN(size, DISC_SECTOR_SIZE);

        DiscImage_ReadSector(lba, sector);
        memcpy(output, sector, count);
        output += count;
        size -= count;
        lba++;
    }
}

static u32 DiscImage_ReadNumber(const u8 *bytes) {
    return bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (u32)bytes[3] << 24;
}

/* Whether a record is for `name`, `length` characters long, ignoring the record's version suffix. */
static s32 DiscImage_RecordHasName(const u8 *record, const char *name, u32 length) {
    const char *record_name = (const char *)&record[RECORD_NAME_OFFSET];
    u32 record_name_length = record[RECORD_NAME_LENGTH_OFFSET];

    return (record_name_length == length || (record_name_length > length && record_name[length] == VERSION_SEPARATOR))
        && memcmp(record_name, name, length) == 0;
}

/* Finds an entry of a directory by name; its record's LBA and size replace the directory's. */
static s32 DiscImage_FindInDirectory(const char *name, u32 length, u32 *lba, u32 *size) {
    u8 sector[DISC_SECTOR_SIZE];
    u32 sectors = DiscImage_Sectors(*size);
    u32 i;

    for (i = 0; i < sectors; i++) {
        u32 position = 0;

        DiscImage_ReadSector(*lba + i, sector);
        while (position < DISC_SECTOR_SIZE && sector[position + RECORD_LENGTH_OFFSET] != 0) {
            const u8 *record = &sector[position];

            if (DiscImage_RecordHasName(record, name, length)) {
                *lba = DiscImage_ReadNumber(&record[RECORD_LBA_OFFSET]);
                *size = DiscImage_ReadNumber(&record[RECORD_SIZE_OFFSET]);
                return TRUE;
            }
            position += record[RECORD_LENGTH_OFFSET];
        }
    }
    return FALSE;
}

/* Finds a file of the disc itself, not one replacing it, as DiscImage_FindFile describes. */
static s32 DiscImage_FindOnDisc(const char *path, u32 *lba, u32 *size) {
    u8 descriptor[DISC_SECTOR_SIZE];

    DiscImage_ReadSector(PRIMARY_VOLUME_DESCRIPTOR_LBA, descriptor);
    *lba = DiscImage_ReadNumber(&descriptor[ROOT_RECORD_OFFSET + RECORD_LBA_OFFSET]);
    *size = DiscImage_ReadNumber(&descriptor[ROOT_RECORD_OFFSET + RECORD_SIZE_OFFSET]);

    while (*path != '\0') {
        u32 length;

        if (*path == PATH_SEPARATOR) {
            path++;
            continue;
        }
        length = strcspn(path, "\\;");
        if (!DiscImage_FindInDirectory(path, length, lba, size)) {
            return FALSE;
        }
        path += length;
        if (*path == VERSION_SEPARATOR) {
            break;
        }
    }
    return TRUE;
}

/* The file replacing the disc's that starts at `lba`, if one does. */
static const ReplacingFile *DiscImage_ReplacementOf(u32 lba) {
    u32 i;

    for (i = 0; i < gReplacingFileCount; i++) {
        if (gReplacingFiles[i].replaced_lba == lba) {
            return &gReplacingFiles[i];
        }
    }
    return NULL;
}

s32 DiscImage_FindFile(const char *path, u32 *lba, u32 *size) {
    const ReplacingFile *replacing;

    if (!DiscImage_FindOnDisc(path, lba, size)) {
        return FALSE;
    }
    replacing = DiscImage_ReplacementOf(*lba);
    if (replacing != NULL) {
        *lba = replacing->lba;
        *size = replacing->size;
    }
    return TRUE;
}

/* How many sectors the disc's files take, as its primary volume descriptor says. */
static u32 DiscImage_VolumeSectors(void) {
    u8 descriptor[DISC_SECTOR_SIZE];

    DiscImage_ReadSector(PRIMARY_VOLUME_DESCRIPTOR_LBA, descriptor);
    return DiscImage_ReadNumber(&descriptor[VOLUME_SECTORS_OFFSET]);
}

s32 DiscImage_ReplaceFile(const char *path, u8 *data, u32 size, u32 *replaced_lba, u32 *lba, char *problem,
                          u32 problem_size) {
    u8 sector[DISC_RAW_SECTOR_SIZE];
    u32 disc_size;
    ReplacingFile *file;

    if (!DiscImage_FindOnDisc(path, replaced_lba, &disc_size)) {
        snprintf(problem, problem_size, "The disc has no %s.", path);
        return FALSE;
    }
    if (DiscImage_ReplacementOf(*replaced_lba) != NULL) {
        snprintf(problem, problem_size, "Another file already replaces %s.", path);
        return FALSE;
    }
    DiscImage_ReadRawSector(*replaced_lba, sector);
    if (sector[SUBMODE_OFFSET_IN_SECTOR] & SUBMODE_FORM_2) {
        snprintf(problem, problem_size, "%s is XA audio, which plays from sectors larger than a file's.", path);
        return FALSE;
    }
    if (gReplacingFileCount == 0) {
        gNextReplacingLba = DiscImage_VolumeSectors();
    }
    gReplacingFiles = SDL_realloc(gReplacingFiles, (gReplacingFileCount + 1) * sizeof(*gReplacingFiles));
    if (gReplacingFiles == NULL) {
        Port_Fatal("out of memory for the files replacing the disc's");
    }
    file = &gReplacingFiles[gReplacingFileCount++];
    file->replaced_lba = *replaced_lba;
    file->lba = gNextReplacingLba;
    file->size = size;
    file->data = data;
    memcpy(file->sector_start, sector, DATA_OFFSET_IN_SECTOR);
    gNextReplacingLba += DiscImage_Sectors(size);
    *lba = file->lba;
    return TRUE;
}
