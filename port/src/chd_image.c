#include "chd_image.h"

#include <stdlib.h>
#include <string.h>

#include <libchdr/cdrom.h>
#include <libchdr/chd.h>

#include "disc_image.h"

/*
 * Each track's metadata is a line of text, in one of two versions: chdman
 * writes the second, older ones the first. In the second, PGTYPE starting
 * with V means the track's pregap is kept in the image, ahead of its data.
 */
#define TRACK_METADATA_SIZE 256
#define TRACK_TYPE_SIZE 32
/* sscanf's conversion for a word of the metadata into TRACK_TYPE_SIZE bytes, its terminating zero among them. */
#define TRACK_TYPE_SCAN "%31s"
#define FIRST_TRACK_INDEX 0
#define PREGAP_IN_IMAGE 'V'
/* chdman's name for a track of raw 2352-byte Mode 2 sectors, a PS1 data track's kind. */
#define RAW_MODE_2_TRACK "MODE2_RAW"
/* No hunk is held yet. */
#define NO_HUNK UINT32_MAX

static chd_file *gChd;
static FILE *gFile;
static u8 *gHunk;           /* the hunk last read, decompressed */
static u32 gHunkNumber;     /* which hunk gHunk holds, or NO_HUNK */
static u32 gFramesPerHunk;
static u32 gFirstFrame;     /* the first track's first sector, after its pregap if the image keeps that */
static u32 gFrames;         /* how many sectors the first track has */

/* Reads the first track's metadata: its kind, how many sectors it has, and where its data starts. */
static s32 ChdImage_ReadFirstTrack(char *type) {
    char metadata[TRACK_METADATA_SIZE];
    char pregap_type[TRACK_TYPE_SIZE] = "";
    char subtype[TRACK_TYPE_SIZE];
    int track;
    int frames;
    int pregap = 0;

    if (chd_get_metadata(gChd, CDROM_TRACK_METADATA2_TAG, FIRST_TRACK_INDEX, metadata, sizeof(metadata), NULL, NULL,
                         NULL) == CHDERR_NONE) {
        if (sscanf(metadata,
                   "TRACK:%d TYPE:" TRACK_TYPE_SCAN " SUBTYPE:" TRACK_TYPE_SCAN " FRAMES:%d PREGAP:%d PGTYPE:" TRACK_TYPE_SCAN,
                   &track, type, subtype, &frames, &pregap, pregap_type) != 6) {
            return FALSE;
        }
    } else if (chd_get_metadata(gChd, CDROM_TRACK_METADATA_TAG, FIRST_TRACK_INDEX, metadata, sizeof(metadata), NULL,
                                NULL, NULL) == CHDERR_NONE) {
        if (sscanf(metadata, "TRACK:%d TYPE:" TRACK_TYPE_SCAN " SUBTYPE:" TRACK_TYPE_SCAN " FRAMES:%d", &track, type,
                   subtype, &frames) != 4) {
            return FALSE;
        }
    } else {
        return FALSE;
    }
    gFirstFrame = pregap_type[0] == PREGAP_IN_IMAGE ? pregap : 0;
    gFrames = frames;
    return TRUE;
}

s32 ChdImage_Open(FILE *file, char *problem, u32 problem_size) {
    const chd_header *header;
    char type[TRACK_TYPE_SIZE];
    chd_error error = chd_open_file(file, CHD_OPEN_READ, NULL, &gChd);

    if (error != CHDERR_NONE) {
        snprintf(problem, problem_size, "The CHD image can't be read: %s.", chd_error_string(error));
        fclose(file);
        return FALSE;
    }
    gFile = file;
    header = chd_get_header(gChd);
    if (header->unitbytes != CD_FRAME_SIZE || !ChdImage_ReadFirstTrack(type)) {
        snprintf(problem, problem_size, "The CHD image isn't a CD's.");
        ChdImage_Close();
        return FALSE;
    }
    if (strcmp(type, RAW_MODE_2_TRACK) != 0) {
        snprintf(problem, problem_size, "The CHD image's first track is %s, not a PS1 disc's data (%s).", type,
                 RAW_MODE_2_TRACK);
        ChdImage_Close();
        return FALSE;
    }
    gFramesPerHunk = header->hunkbytes / CD_FRAME_SIZE;
    gHunk = malloc(header->hunkbytes);
    gHunkNumber = NO_HUNK;
    return TRUE;
}

void ChdImage_Close(void) {
    if (gChd != NULL) {
        chd_close(gChd);
        fclose(gFile);
    }
    free(gHunk);
    gChd = NULL;
    gFile = NULL;
    gHunk = NULL;
}

/* Frames are read a hunk at a time, and the game reads sectors in order, so the hunk last read is kept. */
s32 ChdImage_ReadRawSector(u32 lba, u8 *buffer) {
    u32 frame = gFirstFrame + lba;
    u32 hunk = frame / gFramesPerHunk;

    if (lba >= gFrames) {
        return FALSE;
    }
    if (hunk != gHunkNumber) {
        if (chd_read(gChd, hunk, gHunk) != CHDERR_NONE) {
            gHunkNumber = NO_HUNK;
            return FALSE;
        }
        gHunkNumber = hunk;
    }
    memcpy(buffer, &gHunk[(frame % gFramesPerHunk) * CD_FRAME_SIZE], DISC_RAW_SECTOR_SIZE);
    return TRUE;
}
